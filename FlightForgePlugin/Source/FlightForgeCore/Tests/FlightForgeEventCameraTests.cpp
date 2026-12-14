#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "FlightForgeCore/RobotPawn.h"
#include "FlightForgeCore/Sensors/EventCamera.h"

/* propeller substep count //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeEventPropSubstepCountTest, "FlightForge.Math.EventPropSubstepCount",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeEventPropSubstepCountTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("730 rad/s over 2 ms at 6 deg"), UEventCamera::PropSubstepCount(730.0, 0.002, 6.0, 16), 14);
	TestEqual(TEXT("10 ms clamps to the cap"), UEventCamera::PropSubstepCount(730.0, 0.010, 6.0, 16), 16);
	TestEqual(TEXT("cap 1 is off"), UEventCamera::PropSubstepCount(730.0, 0.002, 6.0, 1), 1);
	TestEqual(TEXT("cap 0 is off"), UEventCamera::PropSubstepCount(730.0, 0.002, 6.0, 0), 1);
	TestEqual(TEXT("no spin"), UEventCamera::PropSubstepCount(0.0, 0.002, 6.0, 16), 1);
	TestEqual(TEXT("slow spin"), UEventCamera::PropSubstepCount(10.0, 0.002, 6.0, 16), 1);
	return true;
}

//}

/* sub-frame params //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeEventSubFrameParamsTest, "FlightForge.Math.EventSubFrameParams",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeEventSubFrameParamsTest::RunTest(const FString& Parameters)
{
	const double Epoch = 3.0;
	const double TPrev = 4.25;
	const double TCur  = 4.26;

	FEventGenParams Tick;
	Tick.BaseUs     = 1250000;
	Tick.DtUs       = 10000;
	Tick.Dt         = 0.01f;
	Tick.FrameIndex     = 77;
	Tick.Budget         = 100003;
	Tick.FlowMaxSamples = 32;

	const FEventGenParams One = UEventCamera::SubFrameParams(Tick, TPrev, TCur, Epoch, 0, 1);
	TestEqual(TEXT("N=1 base"), One.BaseUs, Tick.BaseUs);
	TestEqual(TEXT("N=1 span"), One.DtUs, Tick.DtUs);
	TestEqual(TEXT("N=1 offset"), One.SubOffsetUs, 0u);
	TestEqual(TEXT("N=1 key"), One.FrameIndex, Tick.FrameIndex);
	TestEqual(TEXT("N=1 budget"), One.Budget, Tick.Budget);

	const int32 N      = 7;
	uint32      Budget = 0;
	uint32      Next   = 0;
	for (int32 K = 0; K < N; ++K)
	{
		const FEventGenParams P = UEventCamera::SubFrameParams(Tick, TPrev, TCur, Epoch, K, N);
		TestEqual(TEXT("sub-frames tile the tick"), P.SubOffsetUs, Next);
		TestTrue(TEXT("distinct noise key"), K == 0 || P.FrameIndex != Tick.FrameIndex);
		TestEqual(TEXT("only the first sub-frame carries the camera's motion"), P.FlowMaxSamples, K == 0 ? 32u : 0u);
		Next = P.SubOffsetUs + P.DtUs;
		Budget += P.Budget;
	}
	TestEqual(TEXT("last sub-frame ends with the tick"), Next, Tick.DtUs);
	TestEqual(TEXT("budgets sum to the tick's"), Budget, Tick.Budget);
	TestEqual(TEXT("last stamp is exact"), UEventCamera::SubStamp(TPrev, TCur, N, N), TCur);
	return true;
}

//}

/* propeller sub-pose //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeEventPropellerSubPoseTest, "FlightForge.Math.EventPropellerSubPose",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeEventPropellerSubPoseTest::RunTest(const FString& Parameters)
{
	const FTransform Parent(FRotator(12.0, -40.0, 7.0), FVector(100.0, -20.0, 300.0));
	const double     Dt = 0.002;

	// the x500 mirrors two of its propellers with each sign of sx * sy
	for (const FVector Scale : {FVector(-0.85, 0.85, -0.8), FVector(-0.85, -0.85, -0.8)})
	{
		const FTransform RelStart(FRotator(0.0, 33.0, 0.0), FVector(-18.8, -18.8, 6.5), Scale);

		// what ARobotPawn::Tick does to the relative rotation for a wire speed of 730 rad/s
		const FQuat      Turn = FRotator(0.0, -FMath::RadiansToDegrees(730.0) * Dt, 0.0).Quaternion();
		const FTransform RelEnd(RelStart.GetRotation() * Turn, RelStart.GetLocation(), Scale);

		const FTransform Start = RelStart * Parent;
		const FTransform End   = RelEnd * Parent;

		FPropellerSpin Spin;
		Spin.RateRadS = -730.0;
		Spin.End      = End;

		const FTransform AtEnd = ARobotPawn::PropellerSubPose(Spin, 0.0);
		TestTrue(TEXT("0 s restores bit-exactly"), AtEnd.GetRotation() == End.GetRotation() && AtEnd.GetLocation() == End.GetLocation() &&
		                                               AtEnd.GetScale3D() == End.GetScale3D());

		const FTransform AtStart = ARobotPawn::PropellerSubPose(Spin, Dt);
		TestTrue(TEXT("a tick back is the start pose"), AtStart.ToMatrixWithScale().Equals(Start.ToMatrixWithScale(), 1e-6));

		const FTransform Half     = ARobotPawn::PropellerSubPose(Spin, Dt * 0.5);
		const FTransform RelHalf(RelStart.GetRotation() * FRotator(0.0, -FMath::RadiansToDegrees(730.0) * Dt * 0.5, 0.0).Quaternion(), RelStart.GetLocation(), Scale);
		TestTrue(TEXT("half a tick is half the turn"), Half.ToMatrixWithScale().Equals((RelHalf * Parent).ToMatrixWithScale(), 1e-6));
	}
	return true;
}

//}

/* ego-motion flow //{ */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightForgeEventEgoFlowTest, "FlightForge.Math.EventEgoFlow",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FFlightForgeEventEgoFlowTest::RunTest(const FString& Parameters)
{
	FEventGenParams P;
	P.Size = FIntPoint(1280, 720);

	// where the centre ray (1, 0, 0) at inverse depth InvZ sat in the previous image
	const auto PrevPixel = [&P](float InvZ) {
		const FVector3f Q = FVector3f(P.FlowRowX.X, P.FlowRowY.X, P.FlowRowZ.X) + P.FlowT * InvZ;
		return FVector2f(P.Principal.X + P.FocalPx * Q.Y / Q.X, P.Principal.Y - P.FocalPx * Q.Z / Q.X);
	};

	const FTransform Prev(FRotator(0.0, 30.0, 0.0), FVector(100.0, 200.0, 300.0));
	const double     Focal = 640.0 / FMath::Tan(FMath::DegreesToRadians(35.0));

	UEventCamera::EgoFlow(P, Prev, Prev, 70.0, 32);
	TestTrue(TEXT("no motion, no flow"), PrevPixel(0.01f).Equals(FVector2f(640.0f, 360.0f), 1e-3f));
	TestEqual(TEXT("focal from the horizontal fov"), (double)P.FocalPx, Focal, 1e-3);

	const FTransform Yawed(FRotator(0.0, 31.0, 0.0), Prev.GetLocation());
	UEventCamera::EgoFlow(P, Prev, Yawed, 70.0, 32);
	TestEqual(TEXT("turning right, the scene came from the right"), (double)PrevPixel(0.0f).X, 640.0 + Focal * FMath::Tan(FMath::DegreesToRadians(1.0)), 0.05);

	const FTransform Moved(Prev.GetRotation(), Prev.GetLocation() + Prev.GetRotation().RotateVector(FVector(0.0, 10.0, 0.0)));
	UEventCamera::EgoFlow(P, Prev, Moved, 70.0, 32);
	TestEqual(TEXT("10 cm right at 1 m: parallax 0.1 focal"), (double)PrevPixel(0.01f).X, 640.0 + 0.1 * Focal, 0.05);
	TestEqual(TEXT("no parallax at infinity"), (double)PrevPixel(0.0f).X, 640.0, 1e-3);

	TestEqual(TEXT("supersample default"), UEventCamera::SupersampleFor(1280, 720, 2), 2);
	TestEqual(TEXT("supersample capped at 4"), UEventCamera::SupersampleFor(640, 480, 9), 4);
	TestEqual(TEXT("supersample within the target limit"), UEventCamera::SupersampleFor(4096, 2048, 4), 2);
	TestEqual(TEXT("supersample off"), UEventCamera::SupersampleFor(1280, 720, 0), 1);
	return true;
}

//}

#endif  // WITH_DEV_AUTOMATION_TESTS
