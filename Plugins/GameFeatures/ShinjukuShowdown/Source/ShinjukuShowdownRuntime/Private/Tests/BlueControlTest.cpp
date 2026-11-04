#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/AimControlComponent.h"
#include "MoverMode/Attraction/ChaosAttractionMode.h"
#include "MoverMode/Attraction/YanAttractionState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Components/AimControlInputs.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueAimProjectionTest, "YanGame.ShinjukuShowdown.Blue.AimProjection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueAimProjectionTest::RunTest(const FString& Parameters)
{
	float           Distance = 200.0f;
	const FVector   Origin(10.0, 20.0, 30.0);
	const FVector   Actor(310.0, 150.0, 90.0);
	const FVector2D Range(0.0, 1000.0);
	FVector         Target = UAimControlComponent::ComputeTarget(Origin, FVector::XAxisVector, Actor, 0, 0.1f, 600.0f, Range, Distance);
	TestEqual(TEXT("回中采用射线投影而非 Actor 世界位置"), Target, FVector(310.0, 20.0, 30.0));
	Target = UAimControlComponent::ComputeTarget(Origin, FVector::XAxisVector, Actor, 1, 0.1f, 600.0f, Range, Distance);
	TestEqual(TEXT("推远接续上次投影纵深"), Target, FVector(370.0, 20.0, 30.0));
	Target = UAimControlComponent::ComputeTarget(Origin, FVector::XAxisVector, Actor, -1, 10.0f, 600.0f, Range, Distance);
	TestEqual(TEXT("拉近不会穿过射线原点"), Target, Origin);
	Target = UAimControlComponent::ComputeTarget(Origin, FVector::YAxisVector, Actor, 0, 0.1f, 600.0f, Range, Distance);
	TestEqual(TEXT("转动视角后立即重算投影"), Target, FVector(10.0, 150.0, 30.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueAutonomousTest, "YanGame.ShinjukuShowdown.Blue.AutonomousVelocity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueAutonomousTest::RunTest(const FString& Parameters)
{
	FYanAttractionSettings Settings;
	Settings.bDirectControl    = true;
	Settings.bAutonomous       = true;
	Settings.DirectVelocity    = FVector(0.0, 200.0, 0.0);
	Settings.CenterVelocity    = FVector::YAxisVector;
	Settings.Acceleration      = 1000.0f;
	Settings.PullSpeed         = 600.0f;
	Settings.SnapshotSimTimeMs = 1000.0;
	FMoverTimeStep Time;
	Time.BaseSimTimeMs  = 1000.0;
	Time.StepMs         = 100.0f;
	const FVector First = UChaosAttractionMode::ComputeDirectVelocity(Settings, FVector::ZeroVector, FVector::ZeroVector, Time);
	TestEqual(TEXT("保留脱手速度并沿原方向加速"), First, FVector(0.0, 300.0, 0.0));
	TestEqual(TEXT("重模拟结果不依赖游戏线程缓存"), First, UChaosAttractionMode::ComputeDirectVelocity(Settings, FVector(999.0), FVector(800.0), Time));
	Time.BaseSimTimeMs = 2000.0;
	TestEqual(TEXT("加速封顶"), UChaosAttractionMode::ComputeDirectVelocity(Settings, FVector::ZeroVector, FVector::ZeroVector, Time), FVector(0.0, 600.0, 0.0));
	Settings.DirectVelocity = FVector::ZeroVector;
	Time.BaseSimTimeMs      = 1000.0;
	TestEqual(TEXT("静止脱手仍有确定的加速方向"), UChaosAttractionMode::ComputeDirectVelocity(Settings, FVector::ZeroVector, FVector::ZeroVector, Time), FVector(0.0, 100.0, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueControlStateTest, "YanGame.ShinjukuShowdown.Blue.ControlState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueControlStateTest::RunTest(const FString& Parameters)
{
	FYanAttractionState    State;
	FYanAttractionSettings Settings;
	Settings.SourceId       = 17;
	Settings.UpdateSequence = 1;
	Settings.bDirectControl = true;
	Settings.bAutonomous    = true;
	Settings.DirectVelocity = FVector(0.0, 200.0, 0.0);
	Settings.Acceleration   = 321.0f;
	Settings.DurationMs     = 5000.0f;
	Settings.Radius         = 1.0f;
	State.Refresh(Settings, 0.0);
	TestNotNull(TEXT("直接操控不要求 Pawn 位于球心半径内"), State.SelectSource(FVector(10000.0), 10.0));
	State.UpdateCapture(FVector::ZeroVector, 10.0);
	TestFalse(TEXT("直接操控不变成无限期径向捕获"), State.Sources[0].bCaptured);
	TestNull(TEXT("租期结束后释放直接操控"), State.SelectSource(FVector::ZeroVector, 5001.0));
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Settings.NetSerialize(Writer);
	FYanAttractionSettings Restored;
	FMemoryReader          Reader(Bytes);
	Restored.NetSerialize(Reader);
	TestTrue(TEXT("直接操控参数完整序列化"), Restored == Settings);
	Settings.UpdateSequence = 2;
	Settings.Radius         = 0.0f;
	State.Refresh(Settings, 100.0);
	TestEqual(TEXT("销毁来源明确释放 Pawn"), State.Sources.Num(), 0);

	FAimControlInputs Input;
	Input.bHasAimControl     = true;
	Input.AimControlThrottle = -1;
	Input.AimCameraOffset    = FVector(-200.0, 20.0, 30.0);
	Input.AimCameraRotation  = FRotator(-15.0, 75.0, 0.0);
	Bytes.Reset();
	FMemoryWriter InputWriter(Bytes);
	bool          bSuccess = false;
	Input.NetSerialize(InputWriter, nullptr, bSuccess);
	FAimControlInputs Copy;
	FMemoryReader     InputReader(Bytes);
	Copy.NetSerialize(InputReader, nullptr, bSuccess);
	TestTrue(TEXT("操控输入往返无差异"), bSuccess && !Input.ShouldReconcile(Copy));
	Copy.AimCameraRotation.Yaw += 10.0;
	TestTrue(TEXT("相机独立转向触发输入校正"), Input.ShouldReconcile(Copy));
	Copy                    = Input;
	Copy.AimControlThrottle = 1;
	TestTrue(TEXT("推拉变化触发输入校正"), Input.ShouldReconcile(Copy));
	return true;
}

#endif
