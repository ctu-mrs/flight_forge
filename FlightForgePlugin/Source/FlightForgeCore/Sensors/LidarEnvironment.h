#pragma once

#include "CoreMinimal.h"

struct FLidarScan;

// ClassId and Intensity of the points the environment adds; InstanceId 0
constexpr int32 LidarClassParticle = 250;  // rain, snow, fog or dust
constexpr int32 LidarClassSolar    = 251;

// numbered as the wire's Weather
enum class ELidarWeather : int32
{
	Sunny,
	Cloudy,
	Foggy,
	Rain,
	RainLight,
	RainThunderstorm,
	SandDustCalm,
	SandDustStorm,
	Snow,
	SnowBlizzards,
	Overcast,
	Count
};

struct FLidarEnvironmentConfig
{
	bool   bWeather     = true;
	bool   bSun         = true;
	uint32 Seed         = 0;
	double VisibilityM  = 0.0;  // 0 takes it from the weather
	double ClutterScale = 1.0;
	double SunScale     = 1.0;
};

struct FWeatherOptics
{
	double VisibilityM     = 0.0;  // 0 for clear air
	double RainMmH         = 0.0;  // replaces VisibilityM when set
	double ClutterPerM     = 0.0;  // particle returns per metre of beam
	double ClutterRangeM   = 0.0;
	double RangeSigmaM     = 0.0;
	double SunDirect       = 1.0;  // share of the sun disc that gets through the clouds
	double SunDiffuse      = 1.0;
};

const FWeatherOptics& WeatherOptics(int32 Weather);

// 1/m, Koschmieder for visibility, Wojtanowski's 905 nm fit for rain
double LidarExtinction(const FLidarEnvironmentConfig& Config, const FWeatherOptics& Optics);

struct FLidarConditions
{
	int32     Weather         = 0;
	FVector3f ToSun           = FVector3f::ZeroVector;  // sensor frame (REP-103), unit, zero without a lit sun
	double    SunElevationSin = 0.0;
	bool      bSunShadowed    = false;
	bool      bSkyShadowed    = false;
	double    MinRangeM       = 0.3;
	double    MaxRangeM       = 10.0;
	uint32    Key             = 0;  // seed, sensor and scan, so a scan's noise is its own and repeatable
};

// false when nothing in the scan can change, so it stays bit-identical
bool LidarEnvironmentActive(const FLidarEnvironmentConfig& Config, const FLidarConditions& Conditions);

// RayDir(i) is ray i's unit direction in the sensor frame (REP-103), read only for rays without a return
void ApplyLidarEnvironment(FLidarScan& Scan, const FLidarEnvironmentConfig& Config, const FLidarConditions& Conditions,
                           TFunctionRef<FVector3f(int32)> RayDir);
