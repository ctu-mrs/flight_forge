// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include <atomic>
#include <memory>

#include "Instruction.h"
#include "Sensors/Sensor.h"
#include "Sensors/Lidar.h"
#include "Sensors/Camera.h"
#include "Sensors/RgbCamera.h"
#include "Sensors/StereoCamera.h"
#include "Sensors/RangeFinder.h"
#include "Sensors/LidarLivox.h"
#include "Sensors/EventCamera.h"
#include "Sensors/FisheyeCamera.h"
#include "Sensors/SegIdCamera.h"
#include "Sensors/DepthCamera.h"

#include "GameFramework/Pawn.h"

#include "GameFramework/Actor.h"

#include "Utils/AssetResolver.h"
#include "Utils/ExternalModelConfig.h"

#include "RobotPawn.generated.h"

class USpringArmComponent;
class UCameraComponent;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UMaterialInterface;
class UMaterialInstanceDynamic;

enum DroneFrame
{
  X500,
  T650,
  Agile,
  Robofly
};

/* FPropellerSpin //{ */

struct FPropellerSpin
{
  UStaticMeshComponent* Component = nullptr;
  FVector               Axis      = FVector::UpVector;  // local, as Tick's AddLocalRotation turns it
  double                RateRadS  = 0.0;
  FTransform            End;                            // component-to-world at the end of the tick
};

/* //} */

class FramePropellersTransform
{
public:
  FramePropellersTransform(const FString& FrameName, const FString& PropellerType, const FTransform& RearLeft, const FTransform& RearRight, const FTransform& FrontLeft,
    const FTransform& FrontRight)
    : FrameName(FrameName),
      PropellerType(PropellerType),
      RearLeft(RearLeft),
      RearRight(RearRight),
      FrontLeft(FrontLeft),
      FrontRight(FrontRight)
  {
  }

  FString FrameName;
  FString PropellerType;
  FTransform RearLeft;
  FTransform RearRight;
  FTransform FrontLeft;
  FTransform FrontRight;
};

UCLASS()
class FLIGHTFORGECORE_API ARobotPawn : public APawn {
  GENERATED_BODY()

public:

  /**
   * Every propeller in one order - rear-left, rear-right, front-left, front-right, then
   * an external model's own - so a client can address them by index without caring which
   * of them the frame declared and which came from a .glb.
   */
  TArray<UStaticMeshComponent*> AllPropellers() const;

  // the wire's joint order
  TArray<FString> PropellerLinkNames() const;

  // rad/s about each link's +z in AllPropellers() order; empty restores the default spin
  bool SetPropellerSpeeds(const std::vector<double>& Speeds, int32& OutCount);

  // about an x500's hover: without a dynamics client the true rate is unknown
  static constexpr double DefaultSpinRadS = 450.0;

  // the wire's rates: a client's, else the default once the spawn delay is over, else none
  TArray<double> ActivePropellerSpeeds() const;

  // returns how many propellers only the Blueprint knows the rate of
  int32 GetSpinningPropellers(TArray<FPropellerSpin>& Out) const;

  static FTransform PropellerSubPose(const FPropellerSpin& Spin, double SecondsBeforeEnd);

  // render-only, so physics keeps the end pose; 0 s restores it bit-exactly
  static void PosePropeller(const FPropellerSpin& Spin, double SecondsBeforeEnd);

  /* propeller colour //{ */

  // linear RGB
  static constexpr FLinearColor DefaultPropellerColor{1.0f, 0.6f, 0.0f};

  // game thread; survives frame and model changes
  void SetPropellerColor(const FLinearColor& Color);

  FLinearColor PropellerColor = DefaultPropellerColor;

  UPROPERTY()
  TObjectPtr<UMaterialInterface> PropellerBaseMaterial;

  // one instance for every propeller, so a recolour is one parameter write
  UPROPERTY()
  TObjectPtr<UMaterialInstanceDynamic> PropellerMaterial;

  void ApplyPropellerColor();

  /* //} */

  ARobotPawn();

  /* identity on the wire //{ */

  // assigned by the server at spawn, -1 for a pooled or unregistered pawn
  int32 RobotId = -1;

  FString Label;

  // the frame or model the pawn was spawned as
  FString RobotName;

  // flightforge.wire.RobotKind
  uint8 WireKind = 0;

  // set once by the game mode at spawn, so server threads read it without the world
  FVector GroundOrigin = FVector::ZeroVector;

  FVector GroundOriginCm() const { return GroundOrigin; }

  // as last set by a client: m/s in the ground frame, rad/s in the body frame
  FVector BaseLinearVelocity  = FVector::ZeroVector;
  FVector BaseAngularVelocity = FVector::ZeroVector;

  FVector LastImpactPoint = FVector::ZeroVector;

  /* //} */

  UPROPERTY(VisibleAnywhere, Category = "Sensors")
  TMap<int, TObjectPtr<USensor>> Sensors;
  
  UPROPERTY(VisibleAnywhere, BlueprintReadWrite ,Category = "Components")
  USpringArmComponent* ThirdPersonCameraSpringArm;
  
  UPROPERTY(VisibleAnywhere, Category = "Components", BlueprintReadWrite)
  UCameraComponent* ThirdPersonCamera;

  UPROPERTY(VisibleAnywhere, Category = "Components", BlueprintReadWrite)
  UCameraComponent* DroneCamera;

  UPROPERTY(VisibleAnywhere, Category = "Rigid Body", BlueprintReadWrite)
  UStaticMeshComponent* RootMeshComponent;

  UPROPERTY(VisibleAnywhere, Category = "Rigid Body", BlueprintReadWrite)
  UStaticMeshComponent* PropellerRearLeft;

  UPROPERTY(VisibleAnywhere, Category = "Rigid Body", BlueprintReadWrite)
  UStaticMeshComponent* PropellerRearRight;

  UPROPERTY(VisibleAnywhere, Category = "Rigid Body", BlueprintReadWrite)
  UStaticMeshComponent* PropellerFrontLeft;

  UPROPERTY(VisibleAnywhere, Category = "Rigid Body", BlueprintReadWrite)
  UStaticMeshComponent* PropellerFrontRight;

  std::unique_ptr<TInstructionQueue<ARobotPawn>> InstructionQueue;

protected:
  virtual void BeginPlay() override;
  //virtual void PostInitializeComponents() override;
  virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

public:
  // Called to bind functionality to input
  virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

  void SetCameraCaptureMode(CameraCaptureModeEnum CaptureMode);

  CameraCaptureModeEnum GetCameraCaptureMode();
  
  // bool SetRgbCameraConfig(const FRgbCameraConfig& Config, int ID);
  //
  // bool SetStereoCameraConfig(const FStereoCameraConfig& Config, int ID);

  void SetLocation(FVector& Location, FVector& TeleportedToLocation, bool CheckCollisions, FHitResult& HitResult);

  /* pose trajectory //{ */

  struct FPoseSample
  {
    double  T;
    FVector Location;
    FQuat   Rotation;
  };

  // any thread; empty detaches the pawn again
  void SetPoseTrajectory(TArray<FPoseSample>&& Samples);

  //}

  bool GetCrashState(void);

  bool DrawMovementLine = false;

  std::atomic<bool> uav_crashed_{false};

  // BP_DronePawn's own spin, cleared whenever C++ spins the propellers
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FlightForge|Drone")
  bool propellers_rotate = false;

  // rad/s per propeller once a client has taken control; empty means the default spin
  TArray<double> PropellerSpeeds;

  bool bDefaultSpin = false;

  FTimerHandle TimerHandle_Disabled_Physics;

  void SetStaticMesh(const std::string &frame_name);

  /** Directories searched for user models that are not cooked into the build. */
  UPROPERTY(EditAnywhere, Category = "FlightForge|External Model")
  TArray<FString> ExternalModelPaths;

  void Simulate_UE_Physics(const float &stop_simulation_delay);

  void SetVisibilityOtherDrones(bool bEnable);
  
  bool GetVisibilityOtherDrones();

  //void UpdateCamera(int ID, bool isExternallyLocked, double stamp);

  void UpdateCameraSensorsMutualVisibility(TArray<AActor*>& DronesToBeHidden);

  //should be called from game thread
  int AddSensor(int SensorTypeNum);
  bool RemoveSensor(int sensorID);

  USensor* FindSensorById(int SensorID);

  // server thread: id of the sensor a request addresses; RequestedID < 0 means
  // the default instance of Type, created lazily on first use. Returns -1 when
  // RequestedID does not exist or is of an incompatible type.
  int ResolveSensorId(SensorType Type, int RequestedID);

  // the slot requests to SensorID queue on; null once the sensor is gone
  std::shared_ptr<FSensorSlot> FindSensorSlot(int SensorID);

  void GetSensorList(std::vector<int>& OutIds, std::vector<int>& OutTypes);

  // server-thread wrappers; the actual component work hops to the game thread
  int  AddSensorFromServerThread(int SensorTypeNum);
  bool RemoveSensorFromServerThread(int SensorID);

  // game thread: instantiates a device preset at a mount pose; returns the
  // created sensor ids/types, optionally attaching a debug mesh
  bool AddDevice(const FString& DeviceName, const FVector& MountOffset, const FRotator& MountRotation, bool bShowMesh, std::vector<int>& OutIds,
                 std::vector<int>& OutTypes);

  bool AddDeviceFromServerThread(const FString& DeviceName, const FVector& MountOffset, const FRotator& MountRotation, bool bShowMesh, std::vector<int>& OutIds,
                                 std::vector<int>& OutTypes);
  
private:

  int nextSensorID;

  // guards Sensors and DefaultSensorOfType; sensors are created/destroyed on
  // the game thread but resolved from server threads
  std::unique_ptr<FCriticalSection> SensorsCriticalSection;

  TMap<SensorType, int> DefaultSensorOfType;

  TMap<int, std::shared_ptr<FSensorSlot>> SensorSlots;

  bool bCanSeeOtherDrone = true;

  std::unique_ptr<FCriticalSection> TrajectoryCriticalSection;
  TArray<FPoseSample>               Trajectory;

  void ApplyTrajectory(double SimTime);

  void Tick(float DeltaSeconds) override;

  // runs the pawn's and every sensor's queued server-thread instructions
  void DrainInstructions();

  void SetPropellersTransform(const std::string &frame_name);

  /* external models //{ */

  /** Imports a user model from disk and rebuilds the propellers from its sidecar. */
  bool LoadExternalModel(const FString &ModelName);

  void ApplyExternalPropellers(const FExternalModelConfig &Config);

  void ClearDynamicPropellers();

  /** Propellers built at runtime for an external model, which has an arbitrary number of them. */
  UPROPERTY()
  TArray<TObjectPtr<UStaticMeshComponent>> DynamicPropellers;

  UPROPERTY()
  TObjectPtr<UAssetResolver> ExternalModelResolver;

  FString DeviceMeshPath(const struct FSensorDeviceSpec& Device) const;

  /* //} */
  
  void DisabledPhysics_StartRotatePropellers();

  CameraCaptureModeEnum CameraCaptureMode = CameraCaptureModeEnum::CAPTURE_ON_DEMAND; //initialized by GameModeBase

  TArray<FramePropellersTransform> FramePropellersTransforms;
};
