#include "LidarEnvironment.h"

#include <cmath>
#include <limits>

#include "Async/ParallelFor.h"

#include "Lidar.h"

namespace
{

/* model constants //{ */

constexpr double DetectionGamma      = 2.0;
constexpr double DiffuseNoise        = 0.4;  // clear noon sky: the far ~15 % of the range is lost
constexpr double GlareNoise          = 60.0;
constexpr double GlareWidthDeg       = 8.0;
constexpr double GlareReachDeg       = 30.0;
constexpr double BlindDeg            = 2.0;
constexpr double BlindSunMin         = 0.1;
constexpr double SolarPointsPerNoise = 0.003;  // a clear noon sky: ~0.1 % of the rays float
constexpr double SolarPointsMax      = 0.3;
constexpr int32  ChunkRays           = 4096;

// visibility m, rain mm/h, clutter 1/m, clutter range m, range sigma m, sun direct, sun diffuse
const FWeatherOptics WeatherOpticsTable[] = {
    {0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0},           // SUNNY
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.4, 0.8},           // CLOUDY
    {150.0, 0.0, 0.002, 20.0, 0.02, 0.05, 0.6},    // FOGGY
    {0.0, 10.0, 0.001, 12.0, 0.02, 0.0, 0.35},     // RAIN
    {0.0, 2.5, 0.0003, 10.0, 0.01, 0.15, 0.55},    // RAIN_LIGHT
    {0.0, 50.0, 0.004, 15.0, 0.03, 0.0, 0.15},     // RAIN_THUNDERSTORM
    {2000.0, 0.0, 0.0005, 20.0, 0.01, 0.6, 0.9},   // SAND_DUST_CALM
    {50.0, 0.0, 0.04, 40.0, 0.05, 0.0, 0.3},       // SAND_DUST_STORM
    {1000.0, 0.0, 0.008, 20.0, 0.02, 0.1, 0.5},    // SNOW
    {150.0, 0.0, 0.025, 25.0, 0.04, 0.0, 0.3},     // SNOW_BLIZZARDS
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.4},           // OVERCAST
};
static_assert(UE_ARRAY_COUNT(WeatherOpticsTable) == static_cast<int32>(ELidarWeather::Count));

//}

/* hash rng //{ */

uint32 EnvPcg(uint32 v)
{
	const uint32 state = v * 747796405u + 2891336453u;
	const uint32 word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

double EnvHash01(uint32 a, uint32 b, uint32 c)
{
	const uint32 h = EnvPcg(a ^ EnvPcg(b ^ EnvPcg(c)));
	return (h & 0xFFFFFFu) / 16777216.0;
}

double EnvGaussian(uint32 a, uint32 b, uint32 c)
{
	const double Sum = EnvHash01(a, b, c) + EnvHash01(a, b, c + 0x9E3779B9u) + EnvHash01(a, b, c + 0x3C6EF372u) + EnvHash01(a, b, c + 0xDAA66D2Bu);
	return (Sum - 2.0) * 1.73205081;
}

constexpr uint32 StreamDetect     = 0;
constexpr uint32 StreamClutter    = 1;
constexpr uint32 StreamSolar      = 2;
constexpr uint32 StreamSolarRange = 3;
constexpr uint32 StreamJitter     = 4;

//}

// Meinel's direct normal irradiance, 1 with the sun overhead
double DirectSun(const double SinElevation)
{
	if (SinElevation <= 0.0)
	{
		return 0.0;
	}
	const double AirMass = 1.0 / FMath::Max(SinElevation, 0.02);
	return FMath::Pow(0.7, FMath::Pow(AirMass, 0.678)) / 0.7;
}

struct FSunTerms
{
	double Diffuse = 0.0;  // background noise every ray sees
	double Direct  = 0.0;  // disc brightness after clouds and shadow, scaled
};

FSunTerms SunTerms(const FLidarEnvironmentConfig& Config, const FLidarConditions& Conditions, const FWeatherOptics& Optics)
{
	FSunTerms Out;
	if (!Config.bSun || Config.SunScale <= 0.0 || Conditions.SunElevationSin <= 0.0 || Conditions.ToSun.IsNearlyZero())
	{
		return Out;
	}
	if (!Conditions.bSkyShadowed)
	{
		Out.Diffuse = Config.SunScale * DiffuseNoise * Conditions.SunElevationSin * Optics.SunDiffuse;
	}
	if (!Conditions.bSunShadowed)
	{
		Out.Direct = Config.SunScale * DirectSun(Conditions.SunElevationSin) * Optics.SunDirect;
	}
	return Out;
}

}  // namespace

/* WeatherOptics() //{ */

const FWeatherOptics& WeatherOptics(const int32 Weather)
{
	return WeatherOpticsTable[Weather >= 0 && Weather < static_cast<int32>(ELidarWeather::Count) ? Weather : 0];
}

double LidarExtinction(const FLidarEnvironmentConfig& Config, const FWeatherOptics& Optics)
{
	if (Config.VisibilityM > 0.0)
	{
		return 3.912 / Config.VisibilityM;
	}
	if (Optics.RainMmH > 0.0)
	{
		return 0.365e-3 * FMath::Pow(Optics.RainMmH, 0.63);
	}
	return Optics.VisibilityM > 0.0 ? 3.912 / Optics.VisibilityM : 0.0;
}

//}

/* LidarEnvironmentActive() //{ */

bool LidarEnvironmentActive(const FLidarEnvironmentConfig& Config, const FLidarConditions& Conditions)
{
	const FWeatherOptics& Optics = WeatherOptics(Conditions.Weather);
	const bool bWeather = Config.bWeather && (LidarExtinction(Config, Optics) > 0.0 || Optics.ClutterPerM * Config.ClutterScale > 0.0 || Optics.RangeSigmaM > 0.0);
	const FSunTerms Sun = SunTerms(Config, Conditions, Optics);
	return bWeather || Sun.Diffuse > 0.0 || Sun.Direct > 0.0;
}

//}

/* ApplyLidarEnvironment() //{ */

void ApplyLidarEnvironment(FLidarScan& Scan, const FLidarEnvironmentConfig& Config, const FLidarConditions& Conditions, TFunctionRef<FVector3f(int32)> RayDir)
{
	if (!LidarEnvironmentActive(Config, Conditions))
	{
		return;
	}

	const FWeatherOptics& Optics  = WeatherOptics(Conditions.Weather);
	const double          Alpha   = Config.bWeather ? LidarExtinction(Config, Optics) : 0.0;
	const double          Clutter = Config.bWeather ? Optics.ClutterPerM * Config.ClutterScale : 0.0;
	const double          Sigma   = Config.bWeather ? Optics.RangeSigmaM : 0.0;
	const FSunTerms       Sun     = SunTerms(Config, Conditions, Optics);
	const bool            bBlind  = Sun.Direct >= BlindSunMin;
	const double          CosReach = FMath::Cos(FMath::DegreesToRadians(GlareReachDeg));
	const double          RMax    = Conditions.MaxRangeM;
	const double          RMin    = FMath::Min(Conditions.MinRangeM, RMax);
	const uint32          Key     = Conditions.Key;

	const int32 Count = static_cast<int32>(Scan.Points.size());
	const bool  bIntensity = Scan.Intensity.size() == Scan.Points.size();
	const bool  bLabels    = Scan.ClassId.size() == Scan.Points.size() && Scan.InstanceId.size() == Scan.Points.size();
	const float NaN        = std::numeric_limits<float>::quiet_NaN();

	const auto Mark = [&](const int32 i, const int32 Class) {
		if (bIntensity)
		{
			Scan.Intensity[i] = Class;
		}
		if (bLabels)
		{
			Scan.ClassId[i]    = Class;
			Scan.InstanceId[i] = 0u;
		}
	};

	ParallelFor(FMath::DivideAndRoundUp(Count, ChunkRays), [&](const int32 Chunk) {
		const int32 Last = FMath::Min(Count, (Chunk + 1) * ChunkRays);
		for (int32 i = Chunk * ChunkRays; i < Last; ++i)
		{
			FVector3f&     P    = Scan.Points[i];
			bool           bHit = !FMath::IsNaN(P.X);
			double         R    = bHit ? P.Length() : 0.0;
			bHit                = bHit && R > 0.0;
			const FVector3f Dir = bHit ? P / R : RayDir(i);
			if (Dir.IsNearlyZero())
			{
				continue;
			}

			double Glare = 0.0;
			if (Sun.Direct > 0.0)
			{
				const double CosTheta = FVector3f::DotProduct(Dir, Conditions.ToSun);
				if (CosTheta > CosReach)
				{
					const double ThetaDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Min(CosTheta, 1.0)));
					if (bBlind && ThetaDeg < BlindDeg)
					{
						P = FVector3f(NaN);
						Mark(i, -1);
						continue;
					}
					Glare = GlareNoise * Sun.Direct * FMath::Exp(-FMath::Square(ThetaDeg / GlareWidthDeg));
				}
			}

			const double Noise = Sun.Diffuse + Glare;
			if (bHit)
			{
				const double Rc     = FMath::Min(R, RMax);
				const double Margin = FMath::Square(RMax / Rc) * FMath::Exp(-2.0 * Alpha * Rc) / (1.0 + Noise);
				if (Margin < 1.0 && EnvHash01(Key, i, StreamDetect) >= FMath::Pow(Margin, DetectionGamma))
				{
					bHit = false;
					P    = FVector3f(NaN);
					Mark(i, -1);
				}
				else if (Sigma > 0.0)
				{
					R = FMath::Max(R + Sigma * EnvGaussian(Key, i, StreamJitter), 0.01);
					P = Dir * R;
				}
			}

			bool bAdded = false;
			if (Clutter > 0.0)
			{
				const double Limit = FMath::Min(Optics.ClutterRangeM, bHit ? R : RMax);
				const double D     = -std::log(1.0 - EnvHash01(Key, i, StreamClutter)) / Clutter;
				if (D < Limit && D >= RMin)
				{
					P      = Dir * D;
					R      = D;
					bAdded = true;
					Mark(i, LidarClassParticle);
				}
			}

			if (Noise > 0.0 && EnvHash01(Key, i, StreamSolar) < FMath::Min(SolarPointsMax, SolarPointsPerNoise * Noise))
			{
				const double D = RMin + EnvHash01(Key, i, StreamSolarRange) * (RMax - RMin);
				if ((!bHit && !bAdded) || D < R)
				{
					P = Dir * D;
					Mark(i, LidarClassSolar);
				}
			}
		}
	});
}

//}
