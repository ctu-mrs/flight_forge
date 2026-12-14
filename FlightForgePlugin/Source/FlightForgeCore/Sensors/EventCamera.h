#pragma once

#include <atomic>

#include "CoreMinimal.h"
#include "Camera.h"
#include "EventGen.h"
#include "EventCamera.generated.h"

struct FPropellerSpin;

/* FEventCameraConfig //{ */

struct FEventCameraConfig
{
	bool ShowCameraComponent;

	FVector  Offset;
	FRotator Orientation;
	double   FOVAngle;
	int      Width;
	int      Height;

	// log-intensity contrast thresholds; an event fires each time a pixel's log
	// intensity moves by one threshold since its last event
	double ContrastThresholdPos;
	double ContrastThresholdNeg;

	// stamp events with sim time instead of wall clock; with a fixed engine
	// timestep this yields an exact-rate stream regardless of GPU load
	bool UseSimTime;

	double ThresholdSigma;
	double RefractoryPeriod;
	double CutoffHz;
	double LeakRateHz;
	double ShotNoiseRateHz;
	double HotPixelFraction;

	double MaxEventRateHz;     // readout ceiling, 0 = unlimited
	int    MaxEventsPerFrame;  // 0 = the buffer grows with the scene up to ff.EventCamera.MaxBufferMB

	bool   UseGpu;
	uint32 Seed;
};

//}

// event camera on linear scene radiance: each capture runs the pixel model (EventGen.usf or its CPU port)
UCLASS()
class FLIGHTFORGECORE_API UEventCamera : public UCamera
{
	GENERATED_BODY()

public:
	UEventCamera();

	std::unique_ptr<TInstructionQueue<UEventCamera>> InstructionQueue;

	bool SetEventCameraConfig(const FEventCameraConfig& Config);

	FEventCameraConfig GetEventCameraConfig() const { return event_camera_config_; }

	virtual void DescribeCameras(std::vector<flightforge::wire::CameraInfoT>& Out) override
	{
		const FEventCameraConfig& C = event_camera_config_;
		Out.push_back(PinholeInfo(GetSensorID(), GetSensorType(), FCameraIntrinsics{}, FCameraDistortion{}, C.FOVAngle, C.Width, C.Height, C.Offset, C.Orientation));
	}

	virtual void DrainInstructions() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
	                           FActorComponentTickFunction* ThisTickFunction) override;

	virtual void UpdateCamera(bool isExternallyLocked, double stamp) override;

	virtual void GetConfig(FWireReply& Reply) override;
	virtual void SetConfig(const flightforge::wire::Request& Request, FWireReply& Reply) override;
	virtual void GetData(const flightforge::wire::Request& Request, FWireReply& Reply) override;
	virtual void SetMount(const FVector& OffsetCm, const FRotator& Rotation) override;

	virtual void BeginDestroy() override;

	virtual void DrainReadback() override;

	double SuggestedTimestep(double CurrentDt, double MinDt) const;

	static int32           PropSubstepCount(double MaxRateRadS, double Dt, double MaxAngleDeg, int32 MaxSubsteps);
	static double          SubStamp(double TPrev, double TCur, int32 K, int32 N);
	static FEventGenParams SubFrameParams(const FEventGenParams& Tick, double TPrev, double TCur, double Epoch, int32 K, int32 N);
	static void            EgoFlow(FEventGenParams& P, const FTransform& Prev, const FTransform& Cur, double FovDeg, int32 MaxSamples);
	static int32           SupersampleFor(int32 Width, int32 Height, int32 Wanted);

	static constexpr int32 MaxTargetSide = 8192;

protected:
	virtual void BeginPlay() override;

	FEventCameraConfig event_camera_config_;

	/* capture pipeline //{ */

	static constexpr int32 MaxInflight = 3;

	bool   bStreaming    = false;
	bool   bNeedsSeed    = true;
	uint32 FrameIndex    = 0;
	uint32 FramesFolded  = 0;
	uint32 LastCount     = 0;
	uint32 EventCapacity = 0;
	bool   bGuardLogged  = false;
	int64  PropLogKey    = -1;  // known and unknown propeller counts last logged
	double LastCaptureStamp = 0.0;
	double TimeEpoch     = 0.0;  // origin of the wrapping microsecond clock
	FTransform LastCaptureTransform;
	int32  Supersample   = 1;  // the target is the config's size times this

	bool EnsureTargetSize();

	bool  PoseJumped(const FTransform& Now) const;
	int32 InflightFrames(bool bParity) const;
	void  WaitForSlot(bool bParity);

	struct FCpuFrame
	{
		TArray<TSharedPtr<FCameraReadback, ESPMode::ThreadSafe>> Slots;   // one per sub-frame
		TArray<FEventGenParams>                                  Params;  // as the GPU got them, or parity drifts with the budget
		double                                                   TPrev      = 0.0;
		double                                                   TCur       = 0.0;
		bool                                                     bCompare   = false;
		uint32                                                   FrameIndex = 0;
	};

	TMap<uint32, TArray<uint64>> ParityPending;
	void                         CompareParity(uint32 Frame, TArray<uint64> Packed, bool bFromGpu);

	TSharedPtr<FEventGpuState, ESPMode::ThreadSafe>          GpuState;
	TArray<TSharedPtr<FEventReadback, ESPMode::ThreadSafe>>  GpuInflight;
	TArray<FCpuFrame>                                        CpuInflight;

	TArray<FVector4f> CpuState;
	TArray<uint32>    CpuLastEvent;
	FIntPoint         CpuStateSize = FIntPoint::ZeroValue;

	FEventGenParams BuildParams(double TPrev, double TCur);

	int32 PropSubsteps(double Dt, TArray<FPropellerSpin>& OutSpins);

	void EnqueueGpuFrame(const FEventGenParams& Params, TSharedPtr<FEventReadback, ESPMode::ThreadSafe>& Slot, double TPrev, double TCur);
	void PumpInflight();
	void RunCpuModel(const FCameraReadback& Frame, const FEventGenParams& Params, TArray<uint64>& OutPacked, uint32& OutCount, float& OutMaxLogChange);

	void PublishFrame(TArray<uint64>& Packed, uint32 Count, float MaxLogChange, double TPrev, double TCur, bool bBudgetIsGuard, uint32 SubCount);

	//}

	/* output stream //{ */

	struct FStreamEvent
	{
		uint32 XYP;
		double Stamp;
	};

	std::unique_ptr<FCriticalSection> EventsCriticalSection;
	TArray<FStreamEvent>              EventBuffer;
	uint32                            Dropped        = 0;
	double                            LastFrameStamp = 0.0;

	std::atomic<double> LastFrameDt{0.0};
	std::atomic<double> LastChangeDt{0.0};  // the sub-frame's, which LastMaxLogChange spans
	std::atomic<float>  LastMaxLogChange{0.0f};

	//}
};
