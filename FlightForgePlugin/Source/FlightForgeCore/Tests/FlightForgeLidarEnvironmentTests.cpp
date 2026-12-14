#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "FlightForgeCore/Sensors/Lidar.h"
#include "FlightForgeCore/Sensors/LidarEnvironment.h"

namespace
{

/* fixtures //{ */

constexpr int32 Rays = 20000;

FVector3f Direction(const int32 i)
{
	const double Azimuth = 2.0 * PI * i / Rays;
	return FVector3f(FMath::Cos(Azimuth), FMath::Sin(Azimuth), 0.0f);
}

// every ray hits, from 2 m to 98 m; a fifth of them return nothing
FLidarScan MakeScan()
{
	FLidarScan Scan;
	Scan.Points.resize(Rays);
	Scan.Intensity.assign(Rays, 3);
	Scan.ClassId.assign(Rays, 7);
	Scan.InstanceId.assign(Rays, 11u);
	for (int32 i = 0; i < Rays; ++i)
	{
		const bool bHit = i % 5 != 0;
		Scan.Points[i]  = bHit ? Direction(i) * (2.0f + 96.0f * ((i * 7919) % 1000) / 1000.0f) : FVector3f(NAN);
		if (!bHit)
		{
			Scan.Intensity[i]  = -1;
			Scan.ClassId[i]    = -1;
			Scan.InstanceId[i] = 0u;
		}
	}
	return Scan;
}

FLidarConditions Conditions(const ELidarWeather Weather)
{
	FLidarConditions Out;
	Out.Weather   = static_cast<int32>(Weather);
	Out.MaxRangeM = 100.0;
	Out.Key       = 1234u;
	return Out;
}

struct FCounts
{
	int32 Returns  = 0;
	int32 Particle = 0;
	int32 Solar    = 0;
};

FCounts Count(const FLidarScan& Scan)
{
	FCounts Out;
	for (int32 i = 0; i < Rays; ++i)
	{
		Out.Returns += !FMath::IsNaN(Scan.Points[i].X);
		Out.Particle += Scan.ClassId[i] == LidarClassParticle;
		Out.Solar += Scan.ClassId[i] == LidarClassSolar;
	}
	return Out;
}

bool Identical(const FLidarScan& A, const FLidarScan& B)
{
	return FMemory::Memcmp(A.Points.data(), B.Points.data(), A.Points.size() * sizeof(FVector3f)) == 0 && A.ClassId == B.ClassId &&
	       A.Intensity == B.Intensity && A.InstanceId == B.InstanceId;
}

FLidarScan Apply(const FLidarEnvironmentConfig& Config, const FLidarConditions& In)
{
	FLidarScan Scan = MakeScan();
	ApplyLidarEnvironment(Scan, Config, In, [](const int32 i) { return Direction(i); });
	return Scan;
}

/* //} */

}  // namespace

/* clear and determinism //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeLidarEnvironmentClearTest, "FlightForge.Math.LidarEnvironmentClear",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeLidarEnvironmentClearTest::RunTest(const FString& Parameters)
{
	const FLidarEnvironmentConfig Defaults;
	const FLidarScan              Reference = MakeScan();

	TestFalse(TEXT("sunny night is inactive"), LidarEnvironmentActive(Defaults, Conditions(ELidarWeather::Sunny)));
	TestTrue(TEXT("sunny night leaves the scan bit-identical"), Identical(Apply(Defaults, Conditions(ELidarWeather::Sunny)), Reference));

	FLidarEnvironmentConfig Off;
	Off.bWeather = false;
	Off.bSun     = false;
	FLidarConditions Storm = Conditions(ELidarWeather::SandDustStorm);
	Storm.ToSun            = FVector3f(1.0f, 0.0f, 0.0f);
	Storm.SunElevationSin  = 0.5;
	TestTrue(TEXT("effects off leave a storm scan bit-identical"), Identical(Apply(Off, Storm), Reference));

	const FLidarConditions Snow = Conditions(ELidarWeather::Snow);
	TestTrue(TEXT("same key, same noise"), Identical(Apply(Defaults, Snow), Apply(Defaults, Snow)));
	FLidarConditions Other = Snow;
	Other.Key              = 4321u;
	TestFalse(TEXT("another key, other noise"), Identical(Apply(Defaults, Snow), Apply(Defaults, Other)));
	return true;
}

/* //} */

/* weather //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeLidarEnvironmentWeatherTest, "FlightForge.Math.LidarEnvironmentWeather",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeLidarEnvironmentWeatherTest::RunTest(const FString& Parameters)
{
	const FLidarEnvironmentConfig Defaults;
	const int32                   Clear = Count(MakeScan()).Returns;

	const FCounts Fog  = Count(Apply(Defaults, Conditions(ELidarWeather::Foggy)));
	const FCounts Dust = Count(Apply(Defaults, Conditions(ELidarWeather::SandDustStorm)));
	const FCounts Rain = Count(Apply(Defaults, Conditions(ELidarWeather::RainLight)));

	TestTrue(TEXT("fog loses far returns"), Fog.Returns - Fog.Particle < Clear * 9 / 10);
	TestTrue(TEXT("a dust storm is a wall of particle returns"), Dust.Particle > Rays / 2);
	TestTrue(TEXT("light rain barely matters"), Rain.Returns - Rain.Particle > Clear * 95 / 100);

	FLidarEnvironmentConfig Scaled;
	Scaled.ClutterScale = 0.0;
	TestEqual(TEXT("clutter scale 0 adds no particles"), Count(Apply(Scaled, Conditions(ELidarWeather::SnowBlizzards))).Particle, 0);

	FLidarEnvironmentConfig Visibility;
	Visibility.VisibilityM = 30.0;
	TestTrue(TEXT("a visibility override acts in sunny weather"), Count(Apply(Visibility, Conditions(ELidarWeather::Sunny))).Returns < Clear / 2);
	return true;
}

/* //} */

/* sun //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeLidarEnvironmentSunTest, "FlightForge.Math.LidarEnvironmentSun",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeLidarEnvironmentSunTest::RunTest(const FString& Parameters)
{
	const FLidarEnvironmentConfig Defaults;

	// a sun 5 degrees up, along ray 0 of a sensor pitched up as much
	FLidarConditions Low   = Conditions(ELidarWeather::Sunny);
	Low.SunElevationSin    = FMath::Sin(FMath::DegreesToRadians(5.0));
	Low.ToSun              = FVector3f(1.0f, 0.0f, 0.0f);
	const FLidarScan Glare = Apply(Defaults, Low);

	int32 Blinded = 0;
	for (int32 i = 0; i < Rays; ++i)
	{
		const double Deg = FMath::RadiansToDegrees(FMath::Acos(FVector3f::DotProduct(Direction(i), Low.ToSun)));
		Blinded += Deg < 2.0 && FMath::IsNaN(Glare.Points[i].X);
	}
	TestTrue(TEXT("rays at the sun are blinded"), Blinded > 0);
	TestTrue(TEXT("a low sun adds solar points"), Count(Glare).Solar > 0);

	// overhead, out of every horizontal beam's glare: only the sky's floaters
	FLidarConditions Noon  = Conditions(ELidarWeather::Sunny);
	Noon.SunElevationSin   = 1.0;
	Noon.ToSun             = FVector3f(0.0f, 0.0f, 1.0f);
	const FLidarScan Sky   = Apply(Defaults, Noon);
	TSet<int32>      Quadrants;
	int32            OnHits = 0, OnMisses = 0;
	for (int32 i = 0; i < Rays; ++i)
	{
		if (Sky.ClassId[i] == LidarClassSolar)
		{
			Quadrants.Add(i * 4 / Rays);
			(i % 5 != 0 ? OnHits : OnMisses)++;
			TestTrue(TEXT("a floater on a hit stands in front of the surface"), i % 5 == 0 || Sky.Points[i].Length() < MakeScan().Points[i].Length());
		}
	}
	TestTrue(TEXT("floaters land on rays with a return and on rays without"), OnHits > 0 && OnMisses > 0);
	const int32 Floaters = Count(Sky).Solar;
	TestTrue(TEXT("a clear noon sky floats ~0.1 % of the rays"), Floaters > Rays / 4000 && Floaters < Rays / 400);
	TestTrue(TEXT("the floaters are all around, not only near the sun"), Quadrants.Num() >= 3);

	FLidarConditions Shade = Noon;
	Shade.bSunShadowed     = true;
	TestTrue(TEXT("a sensor in shade still sees the sky"), Count(Apply(Defaults, Shade)).Solar > 0);

	FLidarConditions Night = Noon;
	Night.SunElevationSin  = -0.2;
	Night.ToSun            = FVector3f(0.0f, 0.0f, -1.0f);
	TestEqual(TEXT("no floaters at night"), Count(Apply(Defaults, Night)).Solar, 0);

	FLidarConditions Shadowed = Low;
	Shadowed.bSunShadowed     = true;
	Shadowed.bSkyShadowed     = true;
	TestFalse(TEXT("an indoor sensor sees no sun"), LidarEnvironmentActive(Defaults, Shadowed));

	FLidarConditions Overcast = Low;
	Overcast.Weather          = static_cast<int32>(ELidarWeather::Overcast);
	TestTrue(TEXT("overcast hides the disc"), Count(Apply(Defaults, Overcast)).Solar < Count(Glare).Solar);
	return true;
}

/* //} */

#endif
