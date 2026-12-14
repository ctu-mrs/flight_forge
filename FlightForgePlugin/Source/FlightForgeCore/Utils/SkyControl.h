#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Subsystems/WorldSubsystem.h"

#include "SkyControl.generated.h"

class UDirectionalLightComponent;
class USkyLightComponent;

/* FSkySnapshot //{ */

struct FSkySnapshot
{
	int32   Weather = 0;                    // flightforge.wire.Weather
	FVector ToSun   = FVector::ZeroVector;  // world, unit; zero without a lit sun
};

/* //} */

/* USkyControl //{ */

/**
 * Time of day and weather for whatever sky the loaded world has, found at runtime by class name and driven
 * through reflection: Ultra Dynamic Sky and Weather, the SunPosition plugin's SunSky, or else the level's own
 * directional and sky lights. Game thread only, except Snapshot.
 */
UCLASS()
class FLIGHTFORGECORE_API USkyControl : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void    OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void    Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool    IsTickable() const override { return bStarted; }

	// any thread; as of the last tick
	FSkySnapshot Snapshot() const;

	// clients match this phrase to tell a world without a sky from a failure
	static constexpr const TCHAR* NoSkySystem = TEXT("has no sky system");

	UFUNCTION(BlueprintCallable, Category = "FlightForge|Environment")
	bool SetDaytime(int32 Hour, int32 Minute, FString& Error);

	// runs or stops the sky's own day cycle at the level's day length; only Ultra Dynamic Sky has one
	UFUNCTION(BlueprintCallable, Category = "FlightForge|Environment")
	bool SetDaytimeAnimated(bool bAnimate, FString& Error);

	// Hours is NaN on a world lit by its own lights until SetDaytime
	UFUNCTION(BlueprintCallable, Category = "FlightForge|Environment")
	bool GetDaytime(double& Hours, bool& bAnimated, FString& Sky, FString& Error);

	// Weather is a flightforge.wire.Weather value
	UFUNCTION(BlueprintCallable, Category = "FlightForge|Environment")
	bool SetWeather(int32 Weather, FString& Error);

private:
	bool SetLightsDaytime(double Hours, FString& Error);
	bool LightsReachCameras(FString& Error);

	// the atmosphere's first sun, else the brightest directional light
	UDirectionalLightComponent* FindSun() const;

	struct FLightBaseline
	{
		TWeakObjectPtr<UDirectionalLightComponent> Sun;
		FRotator                                   SunRotation;
		float                                      SunIntensity = 0.0f;
		TArray<TPair<TWeakObjectPtr<USkyLightComponent>, float>> SkyLights;
		bool bTaken = false;
	};

	FLightBaseline Baseline;
	double         LightsHours = std::numeric_limits<double>::quiet_NaN();

	bool                                        bStarted = false;
	TWeakObjectPtr<UDirectionalLightComponent> SnapshotSun;
	double                                      NextSunSearch = 0.0;

	mutable FCriticalSection SnapshotLock;
	FSkySnapshot             Current;
};

/* //} */
