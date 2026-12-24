#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimInstance.h"
#include "Camera/CameraStateComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "GameFramework/Pawn.h"
#include "Hero/HeroCamera.h"
#include "Hero/YanHealthComponent.h"
#include "Misc/ScopeExit.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "PairedMovement/GameplayAbility_PairedActionBase.h"
#include "PairedMovement/GameplayAbility_PairedImpact.h"
#include "PairedMovement/GameplayAbility_PairedMovement.h"
#include "PairedMovement/PairedMovementModes.h"
#include "PairedMovement/PairedMovementSimulation.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "PairedMovement/PairedSceneActorComponent.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	UWorld* CreatePairedMovementTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes = true;
		IVS.bCreatePhysicsScene = true;
		IVS.bEnableTraceCollision = true;
		IVS.bAllowAudioPlayback = false;
		IVS.bRequiresHitProxies = false;
		IVS.bTransactional = false;

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, NAME_None, nullptr, true, EShaderPlatform::SP_NumPlatforms, &IVS);
		if (World)
		{
			World->AddToRoot();
			World->InitializeActorsForPlay(FURL());
		}
		return World;
	}

	void DestroyPairedMovementTestWorld(UWorld* World)
	{
		if (World)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}

	APawn* SpawnPairedMovementTestPawn(UWorld& World, const FVector& Location, const FRotator& Rotation)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		APawn* Pawn = World.SpawnActor<APawn>(Location, Rotation, SpawnParams);
		if (!Pawn)
		{
			return nullptr;
		}

		UCapsuleComponent* Capsule = NewObject<UCapsuleComponent>(Pawn, TEXT("TestCapsule"));
		Capsule->InitCapsuleSize(34.0f, 90.0f);
		Capsule->SetCollisionObjectType(ECC_Pawn);
		Capsule->SetCollisionResponseToAllChannels(ECR_Block);
		Pawn->SetRootComponent(Capsule);
		Capsule->RegisterComponent();
		Pawn->SetActorLocationAndRotation(Location, Rotation);

		UYanHealthComponent* Health = NewObject<UYanHealthComponent>(Pawn, TEXT("TestHealth"));
		Health->RegisterComponent();

		UPairedSceneActorComponent* SceneComp = NewObject<UPairedSceneActorComponent>(Pawn, TEXT("TestPairedSceneComp"));
		SceneComp->RegisterComponent();

		return Pawn;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementControlledHorizontalStepTest,
	"YanGame.ShinjukuShowdown.PairedMovement.ControlledHorizontalStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementControlledHorizontalStepTest::RunTest(const FString& Parameters)
{
	FPairedMovementMotionParams Params;
	Params.GroundMinSpeed = 1200.0f;
	Params.GroundMaxSpeed = 1200.0f;
	Params.GroundAcceleration = 0.0f;
	Params.PlayerControlRatio = 0.2f;
	Params.ControlAcceleration = 5000.0f;
	Params.bAllowBackwardSlowdown = false;

	const FVector InitialDir = FVector::ForwardVector;
	const float Dt = 0.05f;
	float NextSpeed = 0.0f;

	// 1. 无输入：保持 A 的水平朝向直线推进，Z 分量严格为 0。
	FVector NoInputDir = FVector::ZeroVector;
	FVector NoInputVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, FVector::ZeroVector, Params, Dt, NoInputDir, NoInputVel, NextSpeed);
	TestTrue(TEXT("无输入保持原水平航向"), NoInputDir.Equals(InitialDir, 1e-4));
	TestTrue(TEXT("无输入保持基础推进速度"), NoInputVel.Equals(InitialDir * 1200.0, 1e-2));
	TestEqual(TEXT("空中/水平推进 Z 速度必须为 0"), NoInputVel.Z, 0.0);

	// 2. 右侧输入：0.2 控制权应产生适度右偏，且幅度严格介于 0 与 1.0 控制权之间。
	FVector RightDir02 = FVector::ZeroVector;
	FVector RightVel02 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, FVector::RightVector, Params, Dt, RightDir02, RightVel02, NextSpeed);
	TestTrue(TEXT("0.2 控制权向右偏转"), RightDir02.Y > 0.01 && RightDir02.X > 0.9);
	TestTrue(TEXT("偏转后维持水平单位航向"), FMath::IsNearlyEqual(RightDir02.Size2D(), 1.0, 1e-4) && FMath::IsNearlyZero(RightDir02.Z));
	TestTrue(TEXT("偏转后维持推进总速率"), FMath::IsNearlyEqual(RightVel02.Size2D(), 1200.0, 1e-1));

	FPairedMovementMotionParams FullControlParams = Params;
	FullControlParams.PlayerControlRatio = 1.0f;
	FVector RightDir10 = FVector::ZeroVector;
	FVector RightVel10 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, FVector::RightVector, FullControlParams, Dt, RightDir10, RightVel10, NextSpeed);
	TestTrue(TEXT("0.2 控制权偏转量显著小于 1.0 全控制"), RightDir02.Y < RightDir10.Y * 0.4);

	FPairedMovementMotionParams ZeroControlParams = Params;
	ZeroControlParams.PlayerControlRatio = 0.0f;
	FVector RightDir00 = FVector::ZeroVector;
	FVector RightVel00 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, FVector::RightVector, ZeroControlParams, Dt, RightDir00, RightVel00, NextSpeed);
	TestTrue(TEXT("0.0 控制权完全忽略横向输入"), RightDir00.Equals(InitialDir, 1e-4));

	// 3. 反向输入：默认不允许刹车或掉头。
	FVector BackDir = FVector::ZeroVector;
	FVector BackVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, -FVector::ForwardVector, Params, Dt, BackDir, BackVel, NextSpeed);
	TestTrue(TEXT("反向输入不改变前进方向"), BackDir.Equals(InitialDir, 1e-4));
	TestTrue(TEXT("默认不因反向输入减速"), FMath::IsNearlyEqual(BackVel.Size2D(), 1200.0, 1e-1));

	// 4. 允许反向减速开关开启时，按 0.2 权重适度减速且不低于 MinForwardSpeedRatio。
	FPairedMovementMotionParams SlowdownParams = Params;
	SlowdownParams.bAllowBackwardSlowdown = true;
	SlowdownParams.MinForwardSpeedRatio = 0.7f;
	FVector SlowDir = FVector::ZeroVector;
	FVector SlowVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, 1200.0f, -FVector::ForwardVector, SlowdownParams, Dt, SlowDir, SlowVel, NextSpeed);
	TestTrue(TEXT("开启减速后速度小于基础速度且不低于下限"), SlowVel.Size2D() < 1200.0 && SlowVel.Size2D() >= 1200.0 * 0.7 - 1e-2);
	TestTrue(TEXT("减速过程不反向掉头"), FVector::DotProduct(SlowDir, InitialDir) > 0.99);

	// 5. 平地渐进加速：从 GroundMinSpeed 按 GroundAcceleration 递增并在 GroundMaxSpeed 处钳制。
	FPairedMovementMotionParams RampParams = Params;
	RampParams.GroundMinSpeed = 600.0f;
	RampParams.GroundMaxSpeed = 1500.0f;
	RampParams.GroundAcceleration = 600.0f;
	float RampSpeed = RampParams.GroundMinSpeed;
	FVector RampDir = InitialDir;
	FVector RampVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(RampDir, RampSpeed, FVector::ZeroVector, RampParams, 0.5f, RampDir, RampVel, RampSpeed);
	TestTrue(TEXT("平地推进 0.5s 后从 600 加速至 900"), FMath::IsNearlyEqual(RampSpeed, 900.0f, 1e-2f) && FMath::IsNearlyEqual(RampVel.Size2D(), 900.0, 1e-1));
	PairedMovementMath::ComputeControlledHorizontalStep(RampDir, RampSpeed, FVector::ZeroVector, RampParams, 2.0f, RampDir, RampVel, RampSpeed);
	TestTrue(TEXT("平地持续加速严格钳制在 GroundMaxSpeed=1500"), FMath::IsNearlyEqual(RampSpeed, 1500.0f, 1e-2f) && FMath::IsNearlyEqual(RampVel.Size2D(), 1500.0, 1e-1));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementFollowerAnchorAndCasOffsetTest,
	"YanGame.ShinjukuShowdown.PairedMovement.FollowerAnchorAndCasOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementFollowerAnchorAndCasOffsetTest::RunTest(const FString& Parameters)
{
	// 1. 验证由 CAS 首帧变换自动推导 B 相对 A 偏移（对齐 CAS_WallDrag_DragStart：MeshToScene(7,76,0), Yaw=180 + MeshToRoot Yaw=-90）。
	const FTransform MeshToRoot(FRotator(0.0, -90.0, 0.0), FVector(0.0, 0.0, -90.0));
	const FTransform LeaderTrackRoot(FRotator(0.0, 0.0, 0.0), FVector::ZeroVector);
	const FTransform FollowerTrackRoot(FRotator(0.0, 180.0, 0.0), FVector(7.0, 76.0, 0.0));
	const FTransform LeaderInScene = MeshToRoot.Inverse() * LeaderTrackRoot;
	const FTransform FollowerInScene = MeshToRoot.Inverse() * FollowerTrackRoot;

	FVector DerivedOffset = FVector::ZeroVector;
	float DerivedRelativeYaw = 0.0f;
	const bool bDerived = UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneTransforms(
		LeaderInScene, FollowerInScene, DerivedOffset, DerivedRelativeYaw);
	TestTrue(TEXT("成功从 CAS 首帧变换推导相对偏移"), bDerived);
	TestTrue(TEXT("推导偏移精确匹配 (76, -7, 0)"), DerivedOffset.Equals(FVector(76.0, -7.0, 0.0), 0.1));
	TestTrue(TEXT("推导相对偏角精确匹配 180 度"), FMath::IsNearlyEqual(FMath::Abs(DerivedRelativeYaw), 180.0f, 0.1f));

	// 2. 验证 Follower 锚点在 Leader 已 Tick 与未 Tick 两种顺序下的补偿一致性。
	FPairedMovementMotionParams Params;
	Params.GroundMinSpeed = 1200.0f;
	Params.GroundMaxSpeed = 1200.0f;
	Params.GroundAcceleration = 0.0f;
	Params.FollowerRelativeOffset = DerivedOffset;
	Params.FollowerRelativeYawDegrees = DerivedRelativeYaw;

	const float Dt = 1.0f / 60.0f;
	const FVector LeaderStartLoc(100.0, 200.0, 300.0);
	const FVector LeaderDir = FVector(0.0, 1.0, 0.0); // 沿 +Y 前进，则 Right 为 (-1, 0, 0)
	const FVector LeaderVel = LeaderDir * 1200.0;
	const FVector LeaderEndLoc = LeaderStartLoc + LeaderVel * Dt;

	FVector OutLeaderEndTicked = FVector::ZeroVector;
	FVector AnchorTicked = FVector::ZeroVector;
	float YawTicked = 0.0f;
	PairedMovementMath::ComputeFollowerAnchor(
		LeaderEndLoc, LeaderVel, LeaderDir, /*bLeaderAlreadyTickedThisFrame=*/true, Params, Dt,
		OutLeaderEndTicked, AnchorTicked, YawTicked);

	FVector OutLeaderEndUnticked = FVector::ZeroVector;
	FVector AnchorUnticked = FVector::ZeroVector;
	float YawUnticked = 0.0f;
	PairedMovementMath::ComputeFollowerAnchor(
		LeaderStartLoc, LeaderVel, LeaderDir, /*bLeaderAlreadyTickedThisFrame=*/false, Params, Dt,
		OutLeaderEndUnticked, AnchorUnticked, YawUnticked);

	TestTrue(TEXT("同帧 Tick 顺序无关补偿产生一致的 Leader 末位"), OutLeaderEndTicked.Equals(OutLeaderEndUnticked, 1e-2));
	TestTrue(TEXT("同帧 Tick 顺序无关补偿产生一致的 Follower 锚点"), AnchorTicked.Equals(AnchorUnticked, 1e-2));
	TestTrue(TEXT("Follower 朝向面对 Leader（+90 + 180 = -90 度）"), FMath::IsNearlyEqual(YawTicked, -90.0f, 0.1f));

	// +Y 方向前进时 Right = Up x Forward = (-1, 0, 0)，所以 Lateral=-7 => +7 沿 +X，Forward=+76 => +76 沿 +Y
	const FVector ExpectedAnchor = LeaderEndLoc + FVector(7.0, 76.0, 0.0);
	TestTrue(TEXT("锚点坐标严格符合局部前/右/上偏移"), AnchorTicked.Equals(ExpectedAnchor, 1e-2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementSyncStateAndControlEffectTest,
	"YanGame.ShinjukuShowdown.PairedMovement.SyncStateAndControlEffect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementSyncStateAndControlEffectTest::RunTest(const FString& Parameters)
{
	// 1. FPairedMovementControlEffect 应用与结束幂等性。
	FMoverTimeStep TimeStep;
	TimeStep.ServerFrame = 100;
	TimeStep.BaseSimTimeMs = 1000.0;
	TimeStep.StepMs = 16.666f;

	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = &TimeStep;

	FMoverSyncState LeaderSync;
	FPairedMovementControlEffect StartEffect;
	StartEffect.SessionId = 42;
	StartEffect.Role = EPairedMovementRole::Leader;
	StartEffect.GroundModeName = UChaosPairedMoveGroundMode::ModeName;
	StartEffect.AirModeName = UChaosPairedMoveAirMode::ModeName;
	StartEffect.InitialDirection = FVector(1.0, 1.0, 0.5).GetSafeNormal();
	StartEffect.Params.GroundMinSpeed = 650.0f;
	StartEffect.Params.GroundMaxSpeed = 1350.0f;
	StartEffect.Params.GroundAcceleration = 500.0f;
	StartEffect.Params.PlayerControlRatio = 0.2f;
	StartEffect.Params.MaxDurationSeconds = 2.0f;

	TestTrue(TEXT("启动控制效果成功写入同步状态"), StartEffect.ApplyMovementEffect_Async(AsyncParams, LeaderSync));
	const FPairedMovementSyncState* AppliedState = LeaderSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("同步状态中存在 FPairedMovementSyncState"), AppliedState);
	if (!AppliedState)
	{
		return false;
	}
	TestEqual(TEXT("SessionId 匹配"), AppliedState->SessionId, static_cast<uint64>(42));
	TestTrue(TEXT("会话启动以平地下限速度起速"), FMath::IsNearlyEqual(AppliedState->CurrentSpeed, 650.0f, 1e-2f));
	TestTrue(TEXT("初始方向投影至水平面"), FMath::IsNearlyZero(AppliedState->TravelDirection.Z) && FMath::IsNearlyEqual(AppliedState->TravelDirection.Size2D(), 1.0, 1e-4));
	TestEqual(TEXT("StartServerFrame 正确写入"), AppliedState->StartServerFrame, 100);
	TestEqual(TEXT("ExpirationServerFrame 按固定步长正确计算"), AppliedState->ExpirationServerFrame, 100 + FMath::CeilToInt32(2.0 / (TimeStep.StepMs * 0.001)));
	TestTrue(TEXT("有效帧窗口内处于活跃态"), AppliedState->IsActiveAt(150, 1500.0));
	TestFalse(TEXT("到达 ExpirationServerFrame 时不再活跃"), AppliedState->IsActiveAt(AppliedState->ExpirationServerFrame, 1500.0));

	// 2. 序列化往返验证（SyncState 与 ControlEffect，验证不同本地 BaseSimTimeMs 不会触发虚假回滚）。
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	bool bSaveSuccess = false;
	FPairedMovementSyncState StateToSend = *AppliedState;
	StateToSend.NetSerialize(Writer, nullptr, bSaveSuccess);
	TestTrue(TEXT("SyncState 序列化成功"), bSaveSuccess);

	FMemoryReader Reader(Bytes);
	bool bLoadSuccess = false;
	FPairedMovementSyncState ReceivedState;
	ReceivedState.NetSerialize(Reader, nullptr, bLoadSuccess);
	TestTrue(TEXT("SyncState 反序列化成功"), bLoadSuccess);
	FPairedMovementSyncState ClientLocalClockState = StateToSend;
	ClientLocalClockState.StartSimTimeMs += 2500.0;
	ClientLocalClockState.ExpirationSimTimeMs += 2500.0;
	TestFalse(TEXT("反序列化状态与本地异时钟状态 ServerFrame 一致时无需回滚"), ClientLocalClockState.ShouldReconcile(ReceivedState));

	ReceivedState.TravelDirection = FVector::RightVector;
	TestTrue(TEXT("航向偏移时触发回滚对齐"), ReceivedState.ShouldReconcile(StateToSend));

	// 3. 互补角色配对判定。
	FPairedMovementSyncState FollowerState = *AppliedState;
	FollowerState.Role = EPairedMovementRole::Follower;
	TestTrue(TEXT("同会话 Leader 与 Follower 互为互补配对"), FPairedMovementSyncState::IsComplementaryPair(*AppliedState, FollowerState, 150, 1500.0));
	TestFalse(TEXT("同会话相同角色不互为配对"), FPairedMovementSyncState::IsComplementaryPair(*AppliedState, *AppliedState, 150, 1500.0));
	FollowerState.SessionId = 99;
	TestFalse(TEXT("不同会话不互为配对"), FPairedMovementSyncState::IsComplementaryPair(*AppliedState, FollowerState, 150, 1500.0));

	// 4. 结束控制效果：保留槽位仅清零状态（保证 UpdateWorkingStateFromSyncState 同帧覆盖）、主导方按缩放继承末速或归零，并具备幂等性。
	FMoverDefaultSyncState& DefaultSync = LeaderSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	DefaultSync.MoveDirectionIntent = FVector::ForwardVector;
	DefaultSync.SetTransforms_WorldSpace(FVector(500.0, 0.0, 100.0), FRotator::ZeroRotator, FVector(1200.0, 200.0, -50.0), FVector(0.0, 0.0, 90.0));

	if (FPairedMovementSyncState* PreEndLeader = LeaderSync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
	{
		PreEndLeader->Params.FollowerLaunchParams.LeaderExitVelocityScale = 0.0f;
	}

	FPairedMovementControlEffect EndEffect;
	EndEffect.SessionId = 42;
	EndEffect.bEndSession = true;
	TestTrue(TEXT("首次结束控制效果清除同步状态"), EndEffect.ApplyMovementEffect_Async(AsyncParams, LeaderSync));
	const FPairedMovementSyncState* ClearedState = LeaderSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("结束后保留持久同步槽位以便 UpdateWorkingStateFromSyncState 同帧覆写"), ClearedState);
	if (ClearedState)
	{
		TestEqual(TEXT("结束后 SessionId 归零"), ClearedState->SessionId, static_cast<uint64>(0));
		TestEqual(TEXT("结束后记录 LastEndedSessionId 供客户端精准确认正常退出"), ClearedState->LastEndedSessionId, static_cast<uint64>(42));
		TestFalse(TEXT("结束后 IsActiveAt 返回 false"), ClearedState->IsActiveAt(100, 1000.0));

		// LastEndedSessionId 经网络序列化往返保留，但不触发 ShouldReconcile 虚假回滚。
		TArray<uint8> EndBytes;
		FMemoryWriter EndWriter(EndBytes);
		bool bEndSaveOk = false;
		FPairedMovementSyncState EndCopy = *ClearedState;
		EndCopy.NetSerialize(EndWriter, nullptr, bEndSaveOk);
		TestTrue(TEXT("结束态序列化成功"), bEndSaveOk);

		FMemoryReader EndReader(EndBytes);
		bool bEndLoadOk = false;
		FPairedMovementSyncState EndLoaded;
		EndLoaded.NetSerialize(EndReader, nullptr, bEndLoadOk);
		TestTrue(TEXT("结束态反序列化成功"), bEndLoadOk);
		TestEqual(TEXT("反序列化保留 LastEndedSessionId"), EndLoaded.LastEndedSessionId, static_cast<uint64>(42));

		EndLoaded.LastEndedSessionId = 0;
		TestFalse(TEXT("LastEndedSessionId 差异不触发物理回滚"), EndCopy.ShouldReconcile(EndLoaded));
	}
	const FMoverDefaultSyncState* PostEndDefault = LeaderSync.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	TestNotNull(TEXT("结束后保留默认同步状态"), PostEndDefault);
	if (PostEndDefault)
	{
		TestTrue(TEXT("结束后水平推进速度归零"), PostEndDefault->GetVelocity_WorldSpace().Size2D() < 1e-2);
		TestTrue(TEXT("结束后保留向下重力速度分量"), FMath::IsNearlyEqual(PostEndDefault->GetVelocity_WorldSpace().Z, -50.0, 1e-2));
		TestTrue(TEXT("结束后 MoveDirectionIntent 归零"), PostEndDefault->MoveDirectionIntent.IsNearlyZero());
	}
	TestFalse(TEXT("重复结束控制效果幂等返回 false"), EndEffect.ApplyMovementEffect_Async(AsyncParams, LeaderSync));

	// 5. RTT 动态安全调度延迟计算：低延迟保底 BaseMinDelay，高延迟覆盖 RTT + 0.14s 裕量并钳制上限。
	TestTrue(TEXT("低延迟保持配置保底延迟 0.30s"),
		FMath::IsNearlyEqual(PairedMovementMath::ComputeSafeActionDelaySeconds(0.30, 0.04), 0.30, 1e-4));
	TestTrue(TEXT("250ms RTT 自动抬升至 0.39s 避免客户端错过目标帧"),
		FMath::IsNearlyEqual(PairedMovementMath::ComputeSafeActionDelaySeconds(0.30, 0.25), 0.39, 1e-4));
	TestTrue(TEXT("极端高延迟钳制在 1.0s 上限"),
		FMath::IsNearlyEqual(PairedMovementMath::ComputeSafeActionDelaySeconds(0.30, 2.50), 1.0, 1e-4));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementTransitionsAndRoutingTest,
	"YanGame.ShinjukuShowdown.PairedMovement.TransitionsAndRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementTransitionsAndRoutingTest::RunTest(const FString& Parameters)
{
	FPairedMovementSyncState LeaderState;
	LeaderState.SessionId = 7;
	LeaderState.Role = EPairedMovementRole::Leader;
	LeaderState.GroundModeName = UChaosPairedMoveGroundMode::ModeName;
	LeaderState.AirModeName = UChaosPairedMoveAirMode::ModeName;

	// 1. 进入路由：A 在地进 GroundMode，在空进 AirMode，已在目标模式则不重复切。
	TestEqual(TEXT("Leader 在地进入地面模式"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(LeaderState, DefaultModeNames::Walking, /*bIsGrounded=*/true),
		UChaosPairedMoveGroundMode::ModeName);
	TestEqual(TEXT("Leader 在空进入空中模式"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(LeaderState, DefaultModeNames::Falling, /*bIsGrounded=*/false),
		UChaosPairedMoveAirMode::ModeName);
	TestEqual(TEXT("Leader 已在地面模式不再重复触发全局进入"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(LeaderState, UChaosPairedMoveGroundMode::ModeName, /*bIsGrounded=*/true),
		NAME_None);
	TestEqual(TEXT("Leader 已在空中模式不再重复触发全局进入"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(LeaderState, UChaosPairedMoveAirMode::ModeName, /*bIsGrounded=*/false),
		NAME_None);

	// 2. Follower 无论地空均进 FollowMode。
	FPairedMovementSyncState FollowerState;
	FollowerState.SessionId = 7;
	FollowerState.Role = EPairedMovementRole::Follower;
	FollowerState.GroundModeName = UChaosPairedFollowMode::ModeName;
	FollowerState.AirModeName = UChaosPairedFollowMode::ModeName;
	TestEqual(TEXT("Follower 在空进入跟随模式"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(FollowerState, DefaultModeNames::Falling, /*bIsGrounded=*/false),
		UChaosPairedFollowMode::ModeName);

	// 3. 地空自动切换与防抖迟滞带判定。
	constexpr float ExpectedFloorDist = 90.0f;
	constexpr float MaxStepHeight = 45.0f;
	constexpr float LandingTolerance = 8.0f;

	TestFalse(TEXT("贴地可行走不切空"),
		UChaosPairedGroundToAirCheck::ShouldTransitionToAir(/*bHasWalkableFloor=*/true, 90.0f, ExpectedFloorDist, MaxStepHeight));
	TestFalse(TEXT("下台阶在 MaxStepHeight 内不切空"),
		UChaosPairedGroundToAirCheck::ShouldTransitionToAir(/*bHasWalkableFloor=*/true, 120.0f, ExpectedFloorDist, MaxStepHeight));
	TestTrue(TEXT("冲出悬崖超出 MaxStepHeight 切空"),
		UChaosPairedGroundToAirCheck::ShouldTransitionToAir(/*bHasWalkableFloor=*/true, 145.0f, ExpectedFloorDist, MaxStepHeight));
	TestTrue(TEXT("脚下无可行走地面切空"),
		UChaosPairedGroundToAirCheck::ShouldTransitionToAir(/*bHasWalkableFloor=*/false, 90.0f, ExpectedFloorDist, MaxStepHeight));

	TestTrue(TEXT("空中贴近地面在容差内切回地面"),
		UChaosPairedAirToGroundCheck::ShouldTransitionToGround(/*bHasWalkableFloor=*/true, 95.0f, ExpectedFloorDist, LandingTolerance));
	TestFalse(TEXT("空中高于容差（处于迟滞带内）不切回地面"),
		UChaosPairedAirToGroundCheck::ShouldTransitionToGround(/*bHasWalkableFloor=*/true, 110.0f, ExpectedFloorDist, LandingTolerance));
	TestFalse(TEXT("空中下方为不可行走陡坡不切回地面"),
		UChaosPairedAirToGroundCheck::ShouldTransitionToGround(/*bHasWalkableFloor=*/false, 92.0f, ExpectedFloorDist, LandingTolerance));

	// 4. 退出模式解析：显式 ExitModeName 优先，否则按落地自动回 Walking/Falling。
	TestEqual(TEXT("退出时脚下有地回 Walking"),
		UChaosPairedMovementExitCheck::ResolveExitModeName(nullptr, /*bHasWalkableFloor=*/true),
		DefaultModeNames::Walking);
	TestEqual(TEXT("退出时悬空回 Falling"),
		UChaosPairedMovementExitCheck::ResolveExitModeName(nullptr, /*bHasWalkableFloor=*/false),
		DefaultModeNames::Falling);

	LeaderState.ExitModeName = DefaultModeNames::Flying;
	TestEqual(TEXT("显式配置 ExitModeName 时优先使用"),
		UChaosPairedMovementExitCheck::ResolveExitModeName(&LeaderState, /*bHasWalkableFloor=*/true),
		DefaultModeNames::Flying);

	// 5. Follower 模式不携带 Mover_IsInAir / Mover_IsFlying 标签，避免地面协同跟随期间 ABP 误判为 Falling。
	const UChaosPairedFollowMode* FollowModeCDO = GetDefault<UChaosPairedFollowMode>();
	TestNotNull(TEXT("获取 UChaosPairedFollowMode CDO"), FollowModeCDO);
	if (FollowModeCDO)
	{
		TestFalse(TEXT("Follower 模式不带 Mover_IsInAir 标签"), FollowModeCDO->HasGameplayTag(Mover_IsInAir, true));
		TestFalse(TEXT("Follower 模式不带 Mover_IsFlying 标签"), FollowModeCDO->HasGameplayTag(Mover_IsFlying, true));
		TestTrue(TEXT("Follower 模式保留 PairedMovement 标签"), FollowModeCDO->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement, true));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementPhysicsThreadHistoryTest,
	"YanGame.ShinjukuShowdown.PairedMovement.PhysicsThreadHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementPhysicsThreadHistoryTest::RunTest(const FString& Parameters)
{
	// 验证 UPairedMovementSimulation 环形历史缓冲在真实异步物理线程上下文下的帧精确读取与回滚清理，不触碰 GT 约束。
	UPairedMovementSimulation* LeaderSim = NewObject<UPairedMovementSimulation>(GetTransientPackage());
	UPairedMovementSimulation* FollowerSim = NewObject<UPairedMovementSimulation>(GetTransientPackage());
	TestNotNull(TEXT("构造 LeaderSim"), LeaderSim);
	TestNotNull(TEXT("构造 FollowerSim"), FollowerSim);
	if (!LeaderSim || !FollowerSim)
	{
		return false;
	}

	LeaderSim->RecordLeaderFrameSnapshot(100, 10, FVector(100.0, 0.0, 50.0), FVector(1200.0, 0.0, 0.0), FVector::ForwardVector);
	LeaderSim->RecordLeaderFrameSnapshot(100, 11, FVector(120.0, 0.0, 50.0), FVector(1200.0, 0.0, 0.0), FVector::ForwardVector);

	// 模拟真实异步物理工作线程上下文（同时冻结 GT 上下文并启用 PT 上下文）。
	{
		Chaos::FFrozenGameThreadContextScope FrozenGTScope;
		Chaos::FPhysicsThreadContextScope PTScope(/*bIsInPhysicsThread=*/true);

		FVector OutLoc = FVector::ZeroVector;
		FVector OutVel = FVector::ZeroVector;
		FVector OutDir = FVector::ZeroVector;
		bool bTickedThisFrame = false;

		// 未注册到同一 Solver 时应安全返回 false 且不触发任何 GT Ensure。
		TestFalse(TEXT("未绑定 Solver 时安全返回 false"),
			FollowerSim->TryGetLeaderState_PhysicsThread(100, 11, OutLoc, OutVel, OutDir, bTickedThisFrame));

		// 验证精确帧读写与绝不误读未来帧。
		TestTrue(TEXT("PT 精确命中第 10 帧历史"),
			LeaderSim->TryReadRecordedLeaderSnapshot(100, 10, OutLoc, OutVel, OutDir));
		TestTrue(TEXT("第 10 帧位置准确"), OutLoc.Equals(FVector(100.0, 0.0, 50.0), 1e-2));
		TestFalse(TEXT("不存在的第 12 帧不误读"),
			LeaderSim->TryReadRecordedLeaderSnapshot(100, 12, OutLoc, OutVel, OutDir));
		TestFalse(TEXT("SessionId 不匹配时不误读"),
			LeaderSim->TryReadRecordedLeaderSnapshot(200, 10, OutLoc, OutVel, OutDir));
	}

	LeaderSim->ClearLeaderFrameSnapshot(11);
	{
		FVector UnusedLoc, UnusedVel, UnusedDir;
		TestFalse(TEXT("回滚清除第 11 帧后不再命中"),
			LeaderSim->TryReadRecordedLeaderSnapshot(100, 11, UnusedLoc, UnusedVel, UnusedDir));
		TestTrue(TEXT("清除第 11 帧不影响第 10 帧"),
			LeaderSim->TryReadRecordedLeaderSnapshot(100, 10, UnusedLoc, UnusedVel, UnusedDir));
	}

	// 验证 closest-state 回滚恢复与防复活纯函数判定。
	UPairedMovementSimulation::FConfirmedSessionRecord Record;
	Record.SessionId = 29;
	Record.StartServerFrame = 1643;
	Record.ExpirationServerFrame = 1793;
	Record.EndedServerFrame = INDEX_NONE;
	Record.LastActiveModeName = UChaosPairedMoveGroundMode::ModeName;

	FMoverSyncState PreStartWalkingSync;
	PreStartWalkingSync.MovementMode = DefaultModeNames::Walking;
	FPairedMovementSyncState& EmptyPaired = PreStartWalkingSync.SyncStateCollection.FindOrAddMutableDataByType<FPairedMovementSyncState>();
	EmptyPaired.Clear();

	TestFalse(TEXT("回滚到 StartFrame 之前不补回"),
		UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(Record, 1642, PreStartWalkingSync));
	TestFalse(TEXT("回滚恰好落在 StartFrame 由 ApplyAction_Internal 精确重放，不在此重复补回"),
		UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(Record, 1643, PreStartWalkingSync));
	TestTrue(TEXT("回滚落入 StartFrame+1 且 closest-state 退回 Walking 时应恢复已确认活跃会话"),
		UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(Record, 1644, PreStartWalkingSync));
	TestFalse(TEXT("回滚到达 ExpirationServerFrame 不再补回"),
		UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(Record, 1793, PreStartWalkingSync));

	EmptyPaired.LastEndedSessionId = 29;
	TestFalse(TEXT("权威状态已携带本会话 LastEndedSessionId 时不补回"),
		UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(Record, 1644, PreStartWalkingSync));

	Record.EndedServerFrame = 1700;
	FMoverSyncState StaleActiveSync;
	FPairedMovementSyncState& StalePaired = StaleActiveSync.SyncStateCollection.FindOrAddMutableDataByType<FPairedMovementSyncState>();
	StalePaired.SessionId = 29;
	StalePaired.Role = EPairedMovementRole::Leader;
	TestFalse(TEXT("回滚落在 EndedServerFrame 之前不强制清除"),
		UPairedMovementSimulation::ShouldClearEndedPairedStateOnRollback(Record, 1700, StaleActiveSync));
	TestTrue(TEXT("回滚落在 EndedServerFrame 之后且 closest-state 残留旧活跃态时应清除防复活"),
		UPairedMovementSimulation::ShouldClearEndedPairedStateOnRollback(Record, 1701, StaleActiveSync));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementTargetingFilterTest,
	"YanGame.ShinjukuShowdown.PairedMovement.TargetingFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementTargetingFilterTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreatePairedMovementTestWorld();
	TestNotNull(TEXT("创建测试世界"), World);
	if (!World)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroyPairedMovementTestWorld(World);
	};

	APawn* Leader = SpawnPairedMovementTestPawn(*World, FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	APawn* FrontTarget = SpawnPairedMovementTestPawn(*World, FVector(250.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));
	APawn* BehindTarget = SpawnPairedMovementTestPawn(*World, FVector(-200.0, 0.0, 100.0), FRotator::ZeroRotator);
	APawn* FarTarget = SpawnPairedMovementTestPawn(*World, FVector(700.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));
	APawn* HighTarget = SpawnPairedMovementTestPawn(*World, FVector(200.0, 0.0, 450.0), FRotator(0.0, 180.0, 0.0));

	if (!Leader || !FrontTarget || !BehindTarget || !FarTarget || !HighTarget)
	{
		AddError(TEXT("生成测试 Pawn 失败"));
		return false;
	}

	UPairedMovementTargetingFilter* Filter = NewObject<UPairedMovementTargetingFilter>(World);
	Filter->RangeCm = 500.0f;
	Filter->MaxHalfAngleDegrees = 45.0f;
	Filter->MaxVerticalDeltaCm = 200.0f;
	Filter->bPlayersOnly = false;
	Filter->bRequireLineOfSight = false;

	TestTrue(TEXT("过滤自身"), Filter->ShouldFilterCandidate(Leader, Leader));
	TestFalse(TEXT("保留前方距离与角度合法的目标"), Filter->ShouldFilterCandidate(Leader, FrontTarget));
	TestTrue(TEXT("过滤背后目标"), Filter->ShouldFilterCandidate(Leader, BehindTarget));
	TestTrue(TEXT("过滤超距目标"), Filter->ShouldFilterCandidate(Leader, FarTarget));
	TestTrue(TEXT("过滤高度差超限目标"), Filter->ShouldFilterCandidate(Leader, HighTarget));

	// 回归校验：UMoverComponent::InitializeComponent 使用 Actor（GetOwner）作为 Outer 创建 BackendLiaisonComponent，
	// 因此 BackendClass 不能带 Within = MoverComponent，必须支持以 Pawn/Actor 为 Outer 正常构造。
	TestTrue(TEXT("UPairedMovementBackendComponent 的 ClassWithin 允许以 APawn 为 Outer"),
		Leader->IsA(UPairedMovementBackendComponent::StaticClass()->ClassWithin));
	UActorComponent* BackendLiaison = NewObject<UActorComponent>(
		Leader,
		UPairedMovementBackendComponent::StaticClass(),
		FName(TEXT("BackendLiaisonComponent")),
		RF_Transient);
	TestNotNull(TEXT("可以 Actor 为 Outer 正常创建 UPairedMovementBackendComponent"), BackendLiaison);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementWallImpactAndControlTest,
	"YanGame.ShinjukuShowdown.PairedMovement.WallImpactAndControl",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementWallImpactAndControlTest::RunTest(const FString& Parameters)
{
	FPairedMovementMotionParams Params;
	Params.GroundMinSpeed = 600.0f;
	Params.GroundMaxSpeed = 1500.0f;
	Params.GroundAcceleration = 600.0f;
	Params.WallParams.bEnableWallDrag = true;
	Params.WallParams.WallMinSpeed = 1200.0f;
	Params.WallParams.WallMaxSpeed = 1200.0f;
	Params.WallParams.WallAcceleration = 0.0f;
	Params.WallParams.WallControlRatio = 0.2f;
	Params.WallParams.WallControlAcceleration = 5000.0f;
	Params.WallParams.MaxWallPitchDegrees = 40.0f;
	Params.WallParams.WallMaxNormalZ = 0.45f;
	Params.WallParams.WallMaxApproachDot = -0.15f;

	// 1. 墙面法线分类：竖直/陡墙为 true，地面/平缓斜坡/天花板为 false。
	TestTrue(TEXT("竖直墙法线判定为墙面"), PairedMovementMath::IsWallSurfaceNormal(FVector(0.0, 1.0, 0.0), Params.WallParams.WallMaxNormalZ));
	TestTrue(TEXT("微倾斜墙法线判定为墙面"), PairedMovementMath::IsWallSurfaceNormal(FVector(0.0, 0.92, 0.39).GetSafeNormal(), Params.WallParams.WallMaxNormalZ));
	TestFalse(TEXT("水平地面法线不判定为墙面"), PairedMovementMath::IsWallSurfaceNormal(FVector::UpVector, Params.WallParams.WallMaxNormalZ));
	TestFalse(TEXT("天花板法线不判定为墙面"), PairedMovementMath::IsWallSurfaceNormal(-FVector::UpVector, Params.WallParams.WallMaxNormalZ));

	// 2. 撞墙左右手裁决：墙在 Y=0，外法线 N = +Y（空气在 Y>0）。
	//    向 +X 偏墙推进 -> 墙在 A 左侧（LeftWall，左手推左墙），初始切向 +X；
	//    向 -X 偏墙推进 -> 墙在 A 右侧（RightWall，右手推右墙），初始切向 -X。
	const FVector WallNormal = FVector(0.0, 1.0, 0.0);
	EPairedWallState ResolvedSide = EPairedWallState::None;
	FVector InitialWallDir = FVector::ZeroVector;

	TestTrue(TEXT("斜向右前撞墙解析为左墙"),
		PairedMovementMath::ResolveWallImpact(
			FVector(0.6, -0.8, 0.0).GetSafeNormal(),
			WallNormal,
			FVector::ZeroVector,
			FVector::ZeroVector,
			Params.WallParams,
			ResolvedSide,
			InitialWallDir));
	TestEqual(TEXT("斜向 +X 撞墙判定 LeftWall"), ResolvedSide, EPairedWallState::LeftWall);
	TestTrue(TEXT("LeftWall 初始沿墙方向为 +X"), InitialWallDir.Equals(FVector::ForwardVector, 1e-3));

	TestTrue(TEXT("斜向左前撞墙解析为右墙"),
		PairedMovementMath::ResolveWallImpact(
			FVector(-0.6, -0.8, 0.0).GetSafeNormal(),
			WallNormal,
			FVector::ZeroVector,
			FVector::ZeroVector,
			Params.WallParams,
			ResolvedSide,
			InitialWallDir));
	TestEqual(TEXT("斜向 -X 撞墙判定 RightWall"), ResolvedSide, EPairedWallState::RightWall);
	TestTrue(TEXT("RightWall 初始沿墙方向为 -X"), InitialWallDir.Equals(-FVector::ForwardVector, 1e-3));

	// 3. 正面垂直撞墙（沿 -Y）：按玩家移动输入优先裁决；无输入时默认 LeftWall。
	TestTrue(TEXT("正面直撞且输入偏向 -X 时解析为 RightWall"),
		PairedMovementMath::ResolveWallImpact(
			FVector(0.0, -1.0, 0.0),
			WallNormal,
			FVector(-1.0, 0.0, 0.0),
			FVector::ZeroVector,
			Params.WallParams,
			ResolvedSide,
			InitialWallDir));
	TestEqual(TEXT("正面直撞输入 -X 判定 RightWall"), ResolvedSide, EPairedWallState::RightWall);

	TestTrue(TEXT("正面直撞无输入无朝向回退默认 LeftWall"),
		PairedMovementMath::ResolveWallImpact(
			FVector(0.0, -1.0, 0.0),
			WallNormal,
			FVector::ZeroVector,
			FVector::ZeroVector,
			Params.WallParams,
			ResolvedSide,
			InitialWallDir));
	TestEqual(TEXT("正面直撞无输入默认 LeftWall"), ResolvedSide, EPairedWallState::LeftWall);

	// 4. 背离墙面推进不得触发贴墙。
	TestFalse(TEXT("远离墙面运动拒绝进入贴墙"),
		PairedMovementMath::ResolveWallImpact(
			FVector(0.0, 1.0, 0.0),
			WallNormal,
			FVector::ZeroVector,
			FVector::ZeroVector,
			Params.WallParams,
			ResolvedSide,
			InitialWallDir));

	// 5. 墙面受控偏转：平地左右输入（A/D）映射为墙面内上下偏转（左墙 A 上 / D 下；右墙 D 上 / A 下）。
	const float Dt = 0.05f;
	FVector NextDir = FVector::ZeroVector;
	FVector WallVel = FVector::ZeroVector;
	float NextWallSpeed = 0.0f;

	// 5a. 左墙（前进 +X，N = +Y，ControlRight = +Y）：零输入保持水平 +X。
	PairedMovementMath::ComputeWallControlledStep(
		FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::LeftWall,
		FVector::ZeroVector, FVector::RightVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("左墙零输入保持水平沿墙前进"), NextDir.Equals(FVector::ForwardVector, 1e-4));
	TestTrue(TEXT("左墙零输入保持速率 1200"), FMath::IsNearlyEqual(WallVel.Size(), 1200.0, 1e-1));

	// 5b. 左墙按 A（向墙侧 -Y）应向上偏转（Z > 0），按 D（离墙侧 +Y）应向下偏转（Z < 0）。
	PairedMovementMath::ComputeWallControlledStep(
		FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::LeftWall,
		-FVector::RightVector, FVector::RightVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("左墙按 A 向上偏转且紧贴墙面"), NextDir.Z > 0.01 && NextDir.X > 0.0 && FMath::IsNearlyZero(NextDir.Y, 1e-4));
	TestTrue(TEXT("左墙偏转后维持总速率"), FMath::IsNearlyEqual(WallVel.Size(), 1200.0, 1e-1));

	PairedMovementMath::ComputeWallControlledStep(
		FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::LeftWall,
		FVector::RightVector, FVector::RightVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("左墙按 D 向下偏转且紧贴墙面"), NextDir.Z < -0.01 && NextDir.X > 0.0 && FMath::IsNearlyZero(NextDir.Y, 1e-4));

	// 5c. 右墙（前进 -X，N = +Y，ControlRight = -Y）：按 D（向墙侧 -Y）应向上偏转，按 A（离墙侧 +Y）应向下偏转。
	PairedMovementMath::ComputeWallControlledStep(
		-FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::RightWall,
		-FVector::RightVector, -FVector::RightVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("右墙按 D 向上偏转且紧贴墙面"), NextDir.Z > 0.01 && NextDir.X < 0.0 && FMath::IsNearlyZero(NextDir.Y, 1e-4));

	PairedMovementMath::ComputeWallControlledStep(
		-FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::RightWall,
		FVector::RightVector, -FVector::RightVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("右墙按 A 向下偏转且紧贴墙面"), NextDir.Z < -0.01 && NextDir.X < 0.0 && FMath::IsNearlyZero(NextDir.Y, 1e-4));

	// 5d. 反转开关生效。
	FPairedMovementMotionParams InvertedParams = Params;
	InvertedParams.WallParams.bInvertWallVerticalSteer = true;
	PairedMovementMath::ComputeWallControlledStep(
		FVector::ForwardVector, 1200.0f, WallNormal, EPairedWallState::LeftWall,
		-FVector::RightVector, FVector::RightVector, InvertedParams, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("开启反转开关后左墙按 A 向下偏转"), NextDir.Z < -0.01);

	// 5e. 持续按上必须被 MaxWallPitchDegrees（40 度）严格钳制，绝不垂直翻头。
	FVector PitchedDir = FVector::ForwardVector;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		PairedMovementMath::ComputeWallControlledStep(
			PitchedDir, 1200.0f, WallNormal, EPairedWallState::LeftWall,
			-FVector::RightVector, FVector::RightVector, Params, 0.05f, PitchedDir, WallVel, NextWallSpeed);
	}
	const double ExpectedMaxSin = FMath::Sin(FMath::DegreesToRadians(40.0));
	TestTrue(TEXT("持续向上偏转受 MaxWallPitchDegrees 上限钳制"), PitchedDir.Z <= ExpectedMaxSin + 1e-3 && PitchedDir.Z >= ExpectedMaxSin - 0.02);
	TestTrue(TEXT("钳制后仍沿正方向前进不掉头"), PitchedDir.X > 0.5);

	// 5f. 弧面墙法线旋转 20 度后，推进方向自动贴合新墙切平面并保持正交。
	const FVector CurvedWallNormal = FRotator(0.0, 20.0, 0.0).RotateVector(WallNormal).GetSafeNormal();
	PairedMovementMath::ComputeWallControlledStep(
		PitchedDir, 1200.0f, CurvedWallNormal, EPairedWallState::LeftWall,
		FVector::ZeroVector, FVector::ZeroVector, Params, Dt, NextDir, WallVel, NextWallSpeed);
	TestTrue(TEXT("弧面墙旋转后速度严格垂直于新墙法线"), FMath::Abs(FVector::DotProduct(NextDir, CurvedWallNormal)) < 1e-3);

	// 5g. 墙面独立渐进加速：从 WallMinSpeed 按 WallAcceleration 递增至 WallMaxSpeed 后钳制。
	FPairedMovementMotionParams WallRampParams = Params;
	WallRampParams.WallParams.WallMinSpeed = 700.0f;
	WallRampParams.WallParams.WallMaxSpeed = 1800.0f;
	WallRampParams.WallParams.WallAcceleration = 900.0f;
	float WallRampSpeed = WallRampParams.WallParams.WallMinSpeed;
	FVector WallRampDir = FVector::ForwardVector;
	PairedMovementMath::ComputeWallControlledStep(
		WallRampDir, WallRampSpeed, WallNormal, EPairedWallState::LeftWall,
		FVector::ZeroVector, FVector::RightVector, WallRampParams, 0.5f, WallRampDir, WallVel, WallRampSpeed);
	TestTrue(TEXT("墙面推进 0.5s 后从 700 加速至 1150"), FMath::IsNearlyEqual(WallRampSpeed, 1150.0f, 1e-2f) && FMath::IsNearlyEqual(WallVel.Size(), 1150.0, 1e-1));
	PairedMovementMath::ComputeWallControlledStep(
		WallRampDir, WallRampSpeed, WallNormal, EPairedWallState::LeftWall,
		FVector::ZeroVector, FVector::RightVector, WallRampParams, 2.0f, WallRampDir, WallVel, WallRampSpeed);
	TestTrue(TEXT("墙面持续加速严格钳制在 WallMaxSpeed=1800"), FMath::IsNearlyEqual(WallRampSpeed, 1800.0f, 1e-2f) && FMath::IsNearlyEqual(WallVel.Size(), 1800.0, 1e-1));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementWallFormationSyncAndTransitionsTest,
	"YanGame.ShinjukuShowdown.PairedMovement.WallFormationSyncAndTransitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementWallFormationSyncAndTransitionsTest::RunTest(const FString& Parameters)
{
	// 1. 验证由 CAS_WallDrag_DragEnd_Left / Right 首帧 MeshToScene 自动推导局部偏移与偏角。
	const FTransform MeshToRoot(FRotator(0.0, -90.0, 0.0), FVector(0.0, 0.0, -90.0));
	const FTransform LeaderTrackRoot(FRotator::ZeroRotator, FVector::ZeroVector);
	const FTransform LeftVictimTrackRoot(FRotator::ZeroRotator, FVector(41.4, -3.2, 0.0));
	const FTransform RightVictimTrackRoot(FRotator::ZeroRotator, FVector(-41.4, -3.2, 0.0));

	FVector LeftOffset = FVector::ZeroVector;
	float LeftRelYaw = 999.0f;
	TestTrue(TEXT("推导左墙 CAS 偏移成功"),
		UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneTransforms(
			MeshToRoot.Inverse() * LeaderTrackRoot,
			MeshToRoot.Inverse() * LeftVictimTrackRoot,
			LeftOffset,
			LeftRelYaw));
	TestTrue(TEXT("左墙偏移匹配 (-3.2, -41.4, 0)"), LeftOffset.Equals(FVector(-3.2, -41.4, 0.0), 0.1));
	TestTrue(TEXT("左墙偏角匹配 0 度"), FMath::IsNearlyZero(LeftRelYaw, 0.1f));

	FVector RightOffset = FVector::ZeroVector;
	float RightRelYaw = 999.0f;
	TestTrue(TEXT("推导右墙 CAS 偏移成功"),
		UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneTransforms(
			MeshToRoot.Inverse() * LeaderTrackRoot,
			MeshToRoot.Inverse() * RightVictimTrackRoot,
			RightOffset,
			RightRelYaw));
	TestTrue(TEXT("右墙偏移匹配 (-3.2, +41.4, 0)"), RightOffset.Equals(FVector(-3.2, 41.4, 0.0), 0.1));
	TestTrue(TEXT("右墙偏角匹配 0 度"), FMath::IsNearlyZero(RightRelYaw, 0.1f));

	// 2. 验证 Leader Stand-off 距离与 Follower 三态锚点（确保 B 紧贴墙面不穿墙、A 居外侧不重叠）。
	FPairedMovementMotionParams Params;
	Params.GroundMinSpeed = 600.0f;
	Params.GroundMaxSpeed = 1500.0f;
	Params.GroundAcceleration = 600.0f;
	Params.WallParams.bEnableWallDrag = true;
	Params.WallParams.WallMinSpeed = 750.0f;
	Params.WallParams.WallMaxSpeed = 1800.0f;
	Params.WallParams.WallAcceleration = 900.0f;
	Params.WallParams.WallStandOffClearanceCm = 4.0f;
	Params.WallParams.LeftWallFollowerOffset = LeftOffset;
	Params.WallParams.LeftWallFollowerYawDegrees = LeftRelYaw;
	Params.WallParams.RightWallFollowerOffset = RightOffset;
	Params.WallParams.RightWallFollowerYawDegrees = RightRelYaw;

	const float StandOffLeft = PairedMovementMath::ComputeLeaderWallStandOffDistance(34.0f, EPairedWallState::LeftWall, Params.WallParams);
	TestTrue(TEXT("主导方 Stand-off = R + Clearance + |Offset.Y| ≈ 79.4cm"), FMath::IsNearlyEqual(StandOffLeft, 79.4f, 0.1f));

	// 左墙在 Y=0，法线 +Y，A 位于 Y=79.4 沿 (+X, +Z) 斜上推进，B 应落在 Y=38.0 且同步抬高 Z。
	const FVector LeaderLoc(100.0, StandOffLeft, 200.0);
	const FVector LeaderDir3D = FVector(0.866, 0.0, 0.5).GetSafeNormal();
	const FVector LeaderVel3D = LeaderDir3D * 1200.0;
	FVector UnusedEnd = FVector::ZeroVector;
	FVector WallFollowerAnchor = FVector::ZeroVector;
	float WallFollowerYaw = 999.0f;
	PairedMovementMath::ComputeFollowerAnchor(
		LeaderLoc, LeaderVel3D, LeaderDir3D, /*bLeaderAlreadyTickedThisFrame=*/true,
		EPairedWallState::LeftWall, Params, 1.0f / 60.0f,
		UnusedEnd, WallFollowerAnchor, WallFollowerYaw);
	TestTrue(TEXT("左墙 Follower Y 紧贴墙面 38cm"), FMath::IsNearlyEqual(WallFollowerAnchor.Y, 38.0, 0.2));
	// 沿 +30° 墙面俯仰切向刚性旋转 Offset (-3.2, -41.4, 0)：X = 100 - 3.2*cos30° ≈ 97.23，Z = 200 - 3.2*sin30° = 198.4。
	TestTrue(TEXT("左墙 Follower X 按 3D 俯仰切向刚性对齐"), FMath::IsNearlyEqual(WallFollowerAnchor.X, 100.0 - 3.2 * LeaderDir3D.X, 0.2));
	TestTrue(TEXT("左墙 Follower Z 按 3D 俯仰切向刚性对齐"), FMath::IsNearlyEqual(WallFollowerAnchor.Z, 200.0 - 3.2 * LeaderDir3D.Z, 0.2));
	TestTrue(TEXT("左墙 Follower 朝向与 Leader 一致（0 度）"), FMath::IsNearlyZero(WallFollowerYaw, 0.1f));

	// 3. 验证 FPairedMovementWallStateEffect 与 FPairedMovementSyncState 网络序列化/回滚对齐。
	FMoverTimeStep TimeStep;
	TimeStep.ServerFrame = 200;
	TimeStep.BaseSimTimeMs = 2000.0;
	TimeStep.StepMs = 16.666f;
	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = &TimeStep;

	FMoverSyncState Sync;
	FPairedMovementControlEffect StartEffect;
	StartEffect.SessionId = 88;
	StartEffect.Role = EPairedMovementRole::Leader;
	StartEffect.GroundModeName = UChaosPairedMoveGroundMode::ModeName;
	StartEffect.AirModeName = UChaosPairedMoveAirMode::ModeName;
	StartEffect.WallModeName = UChaosPairedMoveWallMode::ModeName;
	StartEffect.InitialDirection = FVector::ForwardVector;
	StartEffect.Params = Params;
	TestTrue(TEXT("启动带 WallModeName 的会话"), StartEffect.ApplyMovementEffect_Async(AsyncParams, Sync));
	FPairedMovementSyncState* PreWallSync = Sync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("启动后同步状态有效"), PreWallSync);
	if (PreWallSync)
	{
		TestTrue(TEXT("平地初始速度等于 GroundMinSpeed=600"), FMath::IsNearlyEqual(PreWallSync->CurrentSpeed, 600.0f, 1e-2f));
		// 模拟平地已加速至上限 1500，随后撞墙必须重置为墙面下限 750。
		PreWallSync->CurrentSpeed = 1500.0f;
	}

	FPairedMovementWallStateEffect EnterWallEffect;
	EnterWallEffect.SessionId = 88;
	EnterWallEffect.NewWallState = EPairedWallState::RightWall;
	EnterWallEffect.WallNormal = FVector(0.0, 1.0, 0.0);
	EnterWallEffect.TravelDirection = FVector(-0.866, 0.0, 0.5).GetSafeNormal();
	TestTrue(TEXT("FPairedMovementWallStateEffect 写入右墙状态"), EnterWallEffect.ApplyMovementEffect_Async(AsyncParams, Sync));

	FPairedMovementSyncState* WallSync = Sync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("同步状态存在"), WallSync);
	if (!WallSync)
	{
		return false;
	}
	TestEqual(TEXT("WallState 已切换为 RightWall"), WallSync->WallState, EPairedWallState::RightWall);
	TestEqual(TEXT("WallModeName 正确记录"), WallSync->WallModeName, UChaosPairedMoveWallMode::ModeName);
	TestTrue(TEXT("平地转入墙面后速度重置为 WallMinSpeed=750"), FMath::IsNearlyEqual(WallSync->CurrentSpeed, 750.0f, 1e-2f));
	TestTrue(TEXT("WallNormal 正确写入"), WallSync->WallNormal.Equals(FVector(0.0, 1.0, 0.0), 1e-3));
	TestTrue(TEXT("TravelDirection 保留 3D Z 分量"), WallSync->TravelDirection.Z > 0.4);

	// 序列化往返与 ShouldReconcile 检查（含 CurrentSpeed 回滚校验）。
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	bool bSaveOk = false;
	FPairedMovementSyncState CopyState = *WallSync;
	CopyState.NetSerialize(Writer, nullptr, bSaveOk);
	TestTrue(TEXT("贴墙 SyncState 序列化成功"), bSaveOk);

	FMemoryReader Reader(Bytes);
	bool bLoadOk = false;
	FPairedMovementSyncState LoadedState;
	LoadedState.NetSerialize(Reader, nullptr, bLoadOk);
	TestTrue(TEXT("贴墙 SyncState 反序列化成功"), bLoadOk);
	TestFalse(TEXT("反序列化贴墙态完全一致无需回滚"), CopyState.ShouldReconcile(LoadedState));

	LoadedState.CurrentSpeed = 1200.0f;
	TestTrue(TEXT("CurrentSpeed 偏差超阈必须触发回滚"), CopyState.ShouldReconcile(LoadedState));
	LoadedState.CurrentSpeed = CopyState.CurrentSpeed;

	LoadedState.WallState = EPairedWallState::LeftWall;
	TestTrue(TEXT("WallState 差异必须触发回滚"), CopyState.ShouldReconcile(LoadedState));

	// 模拟墙面已加速至 1800，随后离墙切回平地必须重置为平地下限 600。
	WallSync->CurrentSpeed = 1800.0f;

	// 离墙清除效果。
	FPairedMovementWallStateEffect LeaveWallEffect;
	LeaveWallEffect.SessionId = 88;
	LeaveWallEffect.NewWallState = EPairedWallState::None;
	LeaveWallEffect.TravelDirection = FVector(-1.0, 0.0, 0.0);
	LeaveWallEffect.WallReenterCooldownFrames = 8;
	TestTrue(TEXT("FPairedMovementWallStateEffect 离墙清除成功"), LeaveWallEffect.ApplyMovementEffect_Async(AsyncParams, Sync));
	TestEqual(TEXT("离墙后 WallState 归 None"), WallSync->WallState, EPairedWallState::None);
	TestTrue(TEXT("墙面转回平地后速度重置为 GroundMinSpeed=600"), FMath::IsNearlyEqual(WallSync->CurrentSpeed, 600.0f, 1e-2f));
	TestEqual(TEXT("离墙后写入防抖重入冷却帧数"), WallSync->WallReenterCooldownFrames, 8);
	TestTrue(TEXT("离墙后 TravelDirection 恢复水平"), FMath::IsNearlyZero(WallSync->TravelDirection.Z, 1e-4));
	TestTrue(TEXT("ResolveMaxPossibleSpeed 取平地与墙面最高上限 1800"), FMath::IsNearlyEqual(PairedMovementMath::ResolveMaxPossibleSpeed(Params), 1800.0f, 1e-2f));

	// 4. EnterCheck / ToWallCheck / WallToFreeCheck 与 UChaosPairedMoveWallMode 标签约束。
	FPairedMovementSyncState ModeCheckState = CopyState;
	TestEqual(TEXT("已在 PairedMoveWall 时全局 EnterCheck 不重复切出"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(ModeCheckState, UChaosPairedMoveWallMode::ModeName, /*bIsGrounded=*/true),
		NAME_None);
	TestEqual(TEXT("带活跃贴墙态且尚未处于 WallMode 时 EnterCheck 直接路由到 PairedMoveWall"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(ModeCheckState, DefaultModeNames::Walking, /*bIsGrounded=*/true),
		UChaosPairedMoveWallMode::ModeName);

	TestFalse(TEXT("失墙 1 帧仍在 3 帧宽限内不离墙"),
		UChaosPairedWallToFreeCheck::ShouldLeaveWall(/*bHasWallContact=*/false, /*bBlockedBySharpCorner=*/false, /*CurrentLoseContactFrames=*/1, /*GraceFrames=*/3));
	TestTrue(TEXT("连续失墙达到 3 帧宽限触发离墙"),
		UChaosPairedWallToFreeCheck::ShouldLeaveWall(/*bHasWallContact=*/false, /*bBlockedBySharpCorner=*/false, /*CurrentLoseContactFrames=*/2, /*GraceFrames=*/3));
	TestTrue(TEXT("遇锐角死角内凹墙立即触发离墙"),
		UChaosPairedWallToFreeCheck::ShouldLeaveWall(/*bHasWallContact=*/true, /*bBlockedBySharpCorner=*/true, /*CurrentLoseContactFrames=*/0, /*GraceFrames=*/3));

	const UChaosPairedMoveWallMode* WallModeCDO = GetDefault<UChaosPairedMoveWallMode>();
	TestNotNull(TEXT("获取 UChaosPairedMoveWallMode CDO"), WallModeCDO);
	if (WallModeCDO)
	{
		TestFalse(TEXT("WallMode 不携带 Mover_IsInAir 标签防 ABP 误切 Falling"), WallModeCDO->HasGameplayTag(Mover_IsInAir, true));
		TestFalse(TEXT("WallMode 不携带 Mover_IsFlying 标签"), WallModeCDO->HasGameplayTag(Mover_IsFlying, true));
		TestTrue(TEXT("WallMode 携带 PairedMovement.Wall 标签"), WallModeCDO->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Wall, true));
	}

	// 5. 物理线程历史快照保存并读回 WallState 与 WallNormal。
	UPairedMovementSimulation* LeaderSim = NewObject<UPairedMovementSimulation>(GetTransientPackage());
	TestNotNull(TEXT("构造 LeaderSim"), LeaderSim);
	if (LeaderSim)
	{
		LeaderSim->RecordLeaderFrameSnapshot(88, 200, LeaderLoc, LeaderVel3D, LeaderDir3D, EPairedWallState::LeftWall, FVector(0.0, 1.0, 0.0));
		Chaos::FFrozenGameThreadContextScope FrozenGTScope;
		Chaos::FPhysicsThreadContextScope PTScope(/*bIsInPhysicsThread=*/true);
		FVector OutLoc, OutVel, OutDir, OutWallNormal;
		EPairedWallState OutWallState = EPairedWallState::None;
		TestTrue(TEXT("PT 精确读回含墙态的 Leader 快照"),
			LeaderSim->TryReadRecordedLeaderSnapshot(88, 200, OutLoc, OutVel, OutDir, OutWallState, OutWallNormal));
		TestEqual(TEXT("快照 WallState 匹配 LeftWall"), OutWallState, EPairedWallState::LeftWall);
		TestTrue(TEXT("快照 WallNormal 匹配 +Y"), OutWallNormal.Equals(FVector(0.0, 1.0, 0.0), 1e-3));
	}

	// 6. 验证三态贴墙 CAS 解析与单侧缺失回退规则（供服务端与客户端本地零延迟热切共用）。
	UContextualAnimSceneAsset* BaseScene = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* LeftWallScene = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* RightWallScene = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	TestEqual(TEXT("None 态解析为常规 BaseScene"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(EPairedWallState::None, BaseScene, LeftWallScene, RightWallScene),
		BaseScene);
	TestEqual(TEXT("LeftWall 态解析为 LeftWallScene"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(EPairedWallState::LeftWall, BaseScene, LeftWallScene, RightWallScene),
		LeftWallScene);
	TestEqual(TEXT("RightWall 态解析为 RightWallScene"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(EPairedWallState::RightWall, BaseScene, LeftWallScene, RightWallScene),
		RightWallScene);
	TestEqual(TEXT("缺省左墙资产时回退右墙资产"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(EPairedWallState::LeftWall, BaseScene, nullptr, RightWallScene),
		RightWallScene);
	TestEqual(TEXT("左右墙资产均未配置时回退常规 BaseScene"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(EPairedWallState::RightWall, BaseScene, nullptr, nullptr),
		BaseScene);

	// 7. 验证协同移动 CAS 期间关闭腿部 IK 曲线配置与覆写行为。
	const UPairedSceneActorComponent* PairedSceneCDO = GetDefault<UPairedSceneActorComponent>();
	TestNotNull(TEXT("获取 UPairedSceneActorComponent CDO"), PairedSceneCDO);
	if (PairedSceneCDO)
	{
		TestEqual(TEXT("默认 DisableLegIKCurveName 匹配 ABP 规范"), PairedSceneCDO->DisableLegIKCurveName, FName(TEXT("DisableLegIK")));
	}

	USkeletalMeshComponent* TestMesh = NewObject<USkeletalMeshComponent>(GetTransientPackage());
	UAnimInstance* TestAnimInstance = TestMesh ? NewObject<UAnimInstance>(TestMesh) : nullptr;
	TestNotNull(TEXT("构造测试用 UAnimInstance"), TestAnimInstance);
	if (TestAnimInstance)
	{
		TestTrue(TEXT("初始未覆写 DisableLegIK 曲线为 0"), FMath::IsNearlyZero(TestAnimInstance->GetCurveValue(TEXT("DisableLegIK")), 1e-4f));
		UPairedSceneActorComponent::OverrideAnimCurveOnMesh(TestMesh, TestAnimInstance, NAME_None, 1.0f);
		TestTrue(TEXT("曲线名为 None 时不写入覆写值"), FMath::IsNearlyZero(TestAnimInstance->GetCurveValue(TEXT("DisableLegIK")), 1e-4f));
		UPairedSceneActorComponent::OverrideAnimCurveOnMesh(TestMesh, TestAnimInstance, TEXT("DisableLegIK"), 1.0f);
		TestTrue(TEXT("OverrideAnimCurveOnMesh 立即将 DisableLegIK 置 1"), FMath::IsNearlyEqual(TestAnimInstance->GetCurveValue(TEXT("DisableLegIK")), 1.0f, 1e-4f));
	}

	// 8. 验证指数阻尼平滑转向与双人 3D 视觉倾角刚性对齐（含贴墙上下偏转、倾斜墙面与平地对向斜坡）。
	const float SmoothRateLarge = PairedMovementMath::ComputeYawRateDegrees(0.0f, 60.0f, 540.0f, 1.0f / 60.0f, 0.05f, 10.0f);
	const float SmoothRateSmall = PairedMovementMath::ComputeYawRateDegrees(0.0f, 10.0f, 540.0f, 1.0f / 60.0f, 0.05f, 10.0f);
	TestTrue(TEXT("大角差受最大角速度钳制"), FMath::IsNearlyEqual(SmoothRateLarge, 540.0f, 1e-2f));
	TestTrue(TEXT("小角差按指数阻尼平滑减速无硬停"), FMath::IsNearlyEqual(SmoothRateSmall, 100.0f, 1e-2f));
	const float NoOvershootRate = PairedMovementMath::ComputeYawRateDegrees(0.0f, 5.0f, 540.0f, 0.2f, 0.05f, 10.0f);
	TestTrue(TEXT("大步长下平滑角速度永不超调目标角度"), NoOvershootRate * 0.2f <= 5.0f + 1e-3f);

	const FVector WallUpDir = FVector(FMath::Cos(FMath::DegreesToRadians(30.0)), 0.0, FMath::Sin(FMath::DegreesToRadians(30.0))).GetSafeNormal();
	const FQuat LeaderWallTilt = PairedMovementMath::ComputeVisualMeshTiltQuat(WallUpDir, EPairedWallState::LeftWall, FVector(0.0, 1.0, 0.0), 0.0f, 40.0f);
	const FQuat FollowerWallTilt = PairedMovementMath::ComputeVisualMeshTiltQuat(WallUpDir, EPairedWallState::LeftWall, FVector(0.0, 1.0, 0.0), 0.0f, 40.0f);
	TestTrue(TEXT("左墙 +30° 上行时主导方网格体前向精确抬升 30°"), LeaderWallTilt.RotateVector(FVector::ForwardVector).Equals(WallUpDir, 1e-3));
	TestTrue(TEXT("左墙同向跟随方与主导方视觉倾角完全一致"), LeaderWallTilt.Equals(FollowerWallTilt, 1e-4));

	// 验证绕胶囊中心刚性旋转后，主导方手部与跟随方受击点在世界空间零相对位移。
	const FVector BaseMeshLoc(0.0, 0.0, -90.0);
	const FQuat BaseMeshRot = FRotator(0.0, -90.0, 0.0).Quaternion();
	const FVector HandInMeshA(41.4, 15.0, 130.0);
	const FVector FaceInMeshB(0.0, 18.2, 130.0); // 对应平推未倾角时与 A 手部重合：A=(15,-41.4,40), B_off=(-3.2,-41.4,0)+B_local=(18.2,0,40)=(15,-41.4,40)
	const FVector HandWorldA = LeaderLoc + LeaderWallTilt.RotateVector(BaseMeshLoc) + (LeaderWallTilt * BaseMeshRot).RotateVector(HandInMeshA);
	const FVector FaceWorldB = WallFollowerAnchor + FollowerWallTilt.RotateVector(BaseMeshLoc) + (FollowerWallTilt * BaseMeshRot).RotateVector(FaceInMeshB);
	TestTrue(TEXT("贴墙 +30° 倾斜时主导方手部与跟随方面部世界位置严格重合"), HandWorldA.Equals(FaceWorldB, 0.05));

	// 平地 +20° 上坡时，180° 对向跟随方局部空间应自动取反为 -20° 俯仰，保持两人贴合坡面。
	const FVector SlopeUpDir = FVector(FMath::Cos(FMath::DegreesToRadians(20.0)), 0.0, FMath::Sin(FMath::DegreesToRadians(20.0))).GetSafeNormal();
	const FQuat LeaderSlopeTilt = PairedMovementMath::ComputeVisualMeshTiltQuat(SlopeUpDir, EPairedWallState::None, FVector::ZeroVector, 0.0f, 25.0f);
	const FQuat FollowerSlopeTilt = PairedMovementMath::ComputeVisualMeshTiltQuat(SlopeUpDir, EPairedWallState::None, FVector::ZeroVector, 180.0f, 25.0f);
	TestTrue(TEXT("平地 +20° 上坡主导方前向抬升 20°"), FMath::IsNearlyEqual(LeaderSlopeTilt.Rotator().Pitch, 20.0, 0.1));
	TestTrue(TEXT("平地 +20° 上坡 180° 对向跟随方局部俯仰精确取反为 -20°"), FMath::IsNearlyEqual(FollowerSlopeTilt.Rotator().Pitch, -20.0, 0.1));

	// 9. 验证跟随方（B）技能结束 / 离墙脱离飞出速度、Falling 路由、主导方（A）不受影响及离手后 A/B 碰撞宽限窗。
	FPairedFollowerLaunchParams LaunchParams;
	LaunchParams.bEnableFollowerExitLaunch = true;
	LaunchParams.ExtraLaunchSpeed = 350.0f;
	LaunchParams.LaunchUpwardBoost = 320.0f;
	LaunchParams.WallOutwardBoost = 220.0f;
	LaunchParams.MaxLaunchSpeed = 3000.0f;

	const FVector GroundLaunchVel = PairedMovementMath::ComputeFollowerExitLaunchVelocity(
		FVector(1200.0, 0.0, 0.0), FVector::ForwardVector, 1200.0f, EPairedWallState::None, FVector::ZeroVector, LaunchParams);
	TestTrue(TEXT("平地释放 B 沿前向继承末速度并叠加 ExtraLaunchSpeed=1550"), FMath::IsNearlyEqual(GroundLaunchVel.X, 1550.0, 1e-1));
	TestTrue(TEXT("平地释放 B 不施加离墙侧向分量"), FMath::IsNearlyZero(GroundLaunchVel.Y, 1e-2));
	TestTrue(TEXT("平地释放 B 附加向上抬升 320 避免首帧蹭地截停"), FMath::IsNearlyEqual(GroundLaunchVel.Z, 320.0, 1e-1));

	const FVector WallLaunchVel = PairedMovementMath::ComputeFollowerExitLaunchVelocity(
		FVector(1400.0, 0.0, 0.0), FVector::ForwardVector, 1400.0f, EPairedWallState::LeftWall, FVector(0.0, 1.0, 0.0), LaunchParams);
	TestTrue(TEXT("离墙释放 B 沿墙前向继承并加速至 1750"), FMath::IsNearlyEqual(WallLaunchVel.X, 1750.0, 1e-1));
	TestTrue(TEXT("离墙释放 B 叠加沿墙外法线离墙速度 +220"), FMath::IsNearlyEqual(WallLaunchVel.Y, 220.0, 1e-1));
	TestTrue(TEXT("离墙释放 B 叠加向上抬升 +320"), FMath::IsNearlyEqual(WallLaunchVel.Z, 320.0, 1e-1));

	// 验证 EndEffect 对 A（停稳不飞）与 B（继承末速飞出并路由 Falling）的差异行为。
	FMoverSyncState FollowerEndSync;
	FPairedMovementControlEffect FollowerStart = StartEffect;
	FollowerStart.Role = EPairedMovementRole::Follower;
	FollowerStart.Params.FollowerLaunchParams = LaunchParams;
	TestTrue(TEXT("初始化跟随方会话态成功"), FollowerStart.ApplyMovementEffect_Async(AsyncParams, FollowerEndSync));
	if (FPairedMovementSyncState* FollowerPairedMut = FollowerEndSync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
	{
		FollowerPairedMut->WallState = EPairedWallState::LeftWall;
		FollowerPairedMut->WallNormal = FVector(0.0, 1.0, 0.0);
		FollowerPairedMut->TravelDirection = FVector::ForwardVector;
		FollowerPairedMut->CurrentSpeed = 1400.0f;
	}
	FMoverDefaultSyncState& FollowerDefaultSync = FollowerEndSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	FollowerDefaultSync.SetTransforms_WorldSpace(FVector::ZeroVector, FRotator::ZeroRotator, FVector(1400.0, 0.0, 0.0), FVector::ZeroVector);

	FPairedMovementControlEffect FollowerEndEffect;
	FollowerEndEffect.SessionId = 88;
	FollowerEndEffect.bEndSession = true;
	TestTrue(TEXT("跟随方结束控制效果成功应用"), FollowerEndEffect.ApplyMovementEffect_Async(AsyncParams, FollowerEndSync));
	const FPairedMovementSyncState* FollowerAfterEnd = FollowerEndSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("结束后保留跟随方状态槽位"), FollowerAfterEnd);
	if (FollowerAfterEnd)
	{
		TestTrue(TEXT("跟随方结束标记 bLastExitLaunched=true"), FollowerAfterEnd->bLastExitLaunched);
		TestEqual(TEXT("跟随方即使在有地面的情况下也强制退出至 Falling 飞出"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(FollowerAfterEnd, /*bHasWalkableFloor=*/true),
			DefaultModeNames::Falling);
	}
	TestTrue(TEXT("跟随方结束初速度匹配离墙飞出矢量"), FollowerDefaultSync.GetVelocity_WorldSpace().Equals(WallLaunchVel, 1.0));

	// 同会话主导方（A）按 LeaderExitVelocityScale（默认 0.1）继承缩放后的飞出速度；平地小倍率仍走 Walking 避免闪烁 Falling。
	FMoverSyncState LeaderEndSync;
	FPairedMovementControlEffect LeaderStart = StartEffect;
	LeaderStart.Role = EPairedMovementRole::Leader;
	LeaderStart.Params.FollowerLaunchParams = LaunchParams;
	TestTrue(TEXT("初始化主导方会话态成功"), LeaderStart.ApplyMovementEffect_Async(AsyncParams, LeaderEndSync));
	if (FPairedMovementSyncState* LeaderPairedMut = LeaderEndSync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
	{
		LeaderPairedMut->WallState = EPairedWallState::LeftWall;
		LeaderPairedMut->WallNormal = FVector(0.0, 1.0, 0.0);
		LeaderPairedMut->TravelDirection = FVector::ForwardVector;
		LeaderPairedMut->CurrentSpeed = 1400.0f;
	}
	FMoverDefaultSyncState& LeaderDefaultSync = LeaderEndSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	LeaderDefaultSync.SetTransforms_WorldSpace(FVector::ZeroVector, FRotator::ZeroRotator, FVector(1400.0, 0.0, 0.0), FVector::ZeroVector);

	FPairedMovementControlEffect LeaderEndEffect;
	LeaderEndEffect.SessionId = 88;
	LeaderEndEffect.bEndSession = true;
	TestTrue(TEXT("主导方结束控制效果成功应用"), LeaderEndEffect.ApplyMovementEffect_Async(AsyncParams, LeaderEndSync));
	const FPairedMovementSyncState* LeaderAfterEnd = LeaderEndSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("结束后保留主导方状态槽位"), LeaderAfterEnd);
	if (LeaderAfterEnd)
	{
		TestFalse(TEXT("主导方默认 0.1 倍率不强切 Falling"), LeaderAfterEnd->bLastExitLaunched);
		TestEqual(TEXT("主导方在有地面时以小倍率平滑退回 Walking"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(LeaderAfterEnd, /*bHasWalkableFloor=*/true),
			DefaultModeNames::Walking);
		TestEqual(TEXT("主导方悬空离墙时进入 Falling 继承 0.1 倍飞出速度"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(LeaderAfterEnd, /*bHasWalkableFloor=*/false),
			DefaultModeNames::Falling);
	}
	const FVector ExpectedLeaderWallVel = WallLaunchVel * 0.1;
	TestTrue(TEXT("主导方结束速度精确等于 B 离墙飞出速度的 0.1 倍"), LeaderDefaultSync.GetVelocity_WorldSpace().Equals(ExpectedLeaderWallVel, 1.0));
	TestTrue(TEXT("ComputeLeaderExitLaunchVelocity 与 0.1 倍缩放一致"),
		PairedMovementMath::ComputeLeaderExitLaunchVelocity(
			FVector(1400.0, 0.0, 0.0), FVector::ForwardVector, 1400.0f, EPairedWallState::LeftWall, FVector(0.0, 1.0, 0.0), LaunchParams)
			.Equals(ExpectedLeaderWallVel, 0.1));

	// 验证默认开启离墙直接结束配置，以及离手后 12 帧 A/B 碰撞宽限窗判定。
	TestTrue(TEXT("默认开启 bEndSessionOnWallExit"), Params.WallParams.bEndSessionOnWallExit);
	UPairedMovementSimulation::FConfirmedSessionRecord LeaderRec;
	LeaderRec.SessionId = 88;
	LeaderRec.EndedServerFrame = 300;
	LeaderRec.LastActiveState.Role = EPairedMovementRole::Leader;
	UPairedMovementSimulation::FConfirmedSessionRecord FollowerRec;
	FollowerRec.SessionId = 88;
	FollowerRec.EndedServerFrame = 301;
	FollowerRec.LastActiveState.Role = EPairedMovementRole::Follower;
	TestTrue(TEXT("离手后第 0 帧处于 A/B 防卡碰宽限窗内"),
		UPairedMovementSimulation::IsInPostExitPartnerGraceWindow(LeaderRec, FollowerRec, 300, 12));
	TestTrue(TEXT("离手后第 12 帧仍处于防卡碰宽限窗内"),
		UPairedMovementSimulation::IsInPostExitPartnerGraceWindow(LeaderRec, FollowerRec, 312, 12));
	TestFalse(TEXT("超过 12 帧宽限窗后恢复正常 A/B 碰撞"),
		UPairedMovementSimulation::IsInPostExitPartnerGraceWindow(LeaderRec, FollowerRec, 313, 12));
	TestFalse(TEXT("相同角色不触发防卡碰宽限窗"),
		UPairedMovementSimulation::IsInPostExitPartnerGraceWindow(LeaderRec, LeaderRec, 305, 12));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedMovementWallFinishCloseupAndLaunchTest,
	"YanGame.ShinjukuShowdown.PairedMovement.WallFinishCloseupAndLaunch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedMovementWallFinishCloseupAndLaunchTest::RunTest(const FString& Parameters)
{
	// 1. 验证贴墙终结镜头原生标签及侧向符号映射（LeftWall=-1, RightWall=+1）。
	TestTrue(TEXT("贴墙终结镜头原生标签有效"), PairedMovementTags::Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish.GetTag().IsValid());
	TestEqual(TEXT("LeftWall 镜头侧向符号为 -1"), PairedMovementMath::GetCameraWallSideSign(EPairedWallState::LeftWall), -1.0f);
	TestEqual(TEXT("RightWall 镜头侧向符号为 +1"), PairedMovementMath::GetCameraWallSideSign(EPairedWallState::RightWall), 1.0f);
	TestEqual(TEXT("None 态镜头侧向符号为 0"), PairedMovementMath::GetCameraWallSideSign(EPairedWallState::None), 0.0f);

	// 2. 验证 FPairedMovementControlEffect(bEnterWallFinish) 在贴墙 Active 态进入悬停终结、冻结末态、清零实时速度并延长 ExpirationServerFrame，
	//    随后在终结期满退出时才按冻结的贴墙末速度将 B 甩出。
	FMoverTimeStep TimeStep;
	TimeStep.ServerFrame = 400;
	TimeStep.BaseSimTimeMs = 4000.0;
	TimeStep.StepMs = 16.666f;
	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = &TimeStep;

	FPairedMovementMotionParams Params;
	Params.GroundMinSpeed = 900.0f;
	Params.GroundMaxSpeed = 1500.0f;
	Params.WallParams.bEnableWallDrag = true;
	Params.WallParams.bEnableWallFinish = true;
	Params.WallParams.WallFinishDurationSeconds = 0.5f;
	Params.WallParams.WallMinSpeed = 900.0f;
	Params.WallParams.WallMaxSpeed = 1800.0f;
	Params.WallParams.LeftWallFollowerOffset = FVector(-3.2, -41.4, 0.0);
	Params.WallParams.RightWallFollowerOffset = FVector(-3.2, 41.4, 0.0);
	Params.FollowerLaunchParams.bEnableFollowerExitLaunch = true;
	Params.FollowerLaunchParams.ExtraLaunchSpeed = 300.0f;
	Params.FollowerLaunchParams.LaunchUpwardBoost = 250.0f;
	Params.FollowerLaunchParams.WallOutwardBoost = 200.0f;
	Params.FollowerLaunchParams.LeaderExitVelocityScale = 0.2f;

	FMoverSyncState FollowerSync;
	FPairedMovementControlEffect StartFollower;
	StartFollower.SessionId = 99;
	StartFollower.Role = EPairedMovementRole::Follower;
	StartFollower.GroundModeName = UChaosPairedFollowMode::ModeName;
	StartFollower.AirModeName = UChaosPairedFollowMode::ModeName;
	StartFollower.WallModeName = UChaosPairedFollowMode::ModeName;
	StartFollower.InitialDirection = FVector::ForwardVector;
	StartFollower.Params = Params;
	TestTrue(TEXT("初始化贴墙跟随方会话成功"), StartFollower.ApplyMovementEffect_Async(AsyncParams, FollowerSync));

	FPairedMovementSyncState* FollowerPaired = FollowerSync.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("跟随方同步状态有效"), FollowerPaired);
	if (!FollowerPaired)
	{
		return false;
	}
	FollowerPaired->WallState = EPairedWallState::RightWall;
	FollowerPaired->WallNormal = FVector(0.0, -1.0, 0.0);
	FollowerPaired->TravelDirection = FVector(0.866, 0.0, 0.5).GetSafeNormal();
	FollowerPaired->CurrentSpeed = 1450.0f;

	FMoverDefaultSyncState& FollowerDefault = FollowerSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	FollowerDefault.SetTransforms_WorldSpace(FVector(100.0, 41.4, 300.0), FRotator::ZeroRotator, FollowerPaired->TravelDirection * 1450.0, FVector::ZeroVector);

	const int32 ExpectedFinishFrames = FMath::Max(1, FMath::CeilToInt32(0.5 / (TimeStep.StepMs * 0.001)));
	FPairedMovementControlEffect EnterFinishEffect;
	EnterFinishEffect.SessionId = 99;
	EnterFinishEffect.bEnterWallFinish = true;
	EnterFinishEffect.WallFinishDurationSeconds = 0.5f;
	TestTrue(TEXT("贴墙 Active 态应用 bEnterWallFinish 成功进入 WallFinish"), EnterFinishEffect.ApplyMovementEffect_Async(AsyncParams, FollowerSync));

	TestEqual(TEXT("进入 WallFinish 后 Phase 正确"), FollowerPaired->Phase, EPairedMovementPhase::WallFinish);
	TestTrue(TEXT("IsInWallFinish 返回 true"), FollowerPaired->IsInWallFinish());
	TestEqual(TEXT("WallFinishStartServerFrame 记录为当前帧"), FollowerPaired->WallFinishStartServerFrame, 400);
	TestEqual(TEXT("ExpirationServerFrame 延长至终结 CAS 播完帧"), FollowerPaired->ExpirationServerFrame, 400 + ExpectedFinishFrames);
	TestTrue(TEXT("进入终结悬停期间实时速度归零不移动不掉落"), FollowerDefault.GetVelocity_WorldSpace().IsNearlyZero(1e-2));
	TestEqual(TEXT("进入终结悬停期冻结保留贴墙侧向"), FollowerPaired->WallState, EPairedWallState::RightWall);
	TestTrue(TEXT("进入终结悬停期冻结保留贴墙末速度 1450"), FMath::IsNearlyEqual(FollowerPaired->CurrentSpeed, 1450.0f, 1e-2f));
	TestTrue(TEXT("进入终结悬停期冻结保留 3D 推进方向"), FollowerPaired->TravelDirection.Equals(FVector(0.866, 0.0, 0.5).GetSafeNormal(), 1e-3));
	TestFalse(TEXT("已在 WallFinish 时重复下发 bEnterWallFinish 幂等忽略"), EnterFinishEffect.ApplyMovementEffect_Async(AsyncParams, FollowerSync));

	// 验证 Phase 与 WallFinishStartServerFrame 序列化与回滚对账。
	TArray<uint8> FinishBytes;
	FMemoryWriter FinishWriter(FinishBytes);
	bool bFinishSaveOk = false;
	FPairedMovementSyncState FinishCopy = *FollowerPaired;
	FinishCopy.NetSerialize(FinishWriter, nullptr, bFinishSaveOk);
	TestTrue(TEXT("WallFinish SyncState 序列化成功"), bFinishSaveOk);

	FMemoryReader FinishReader(FinishBytes);
	bool bFinishLoadOk = false;
	FPairedMovementSyncState FinishLoaded;
	FinishLoaded.NetSerialize(FinishReader, nullptr, bFinishLoadOk);
	TestTrue(TEXT("WallFinish SyncState 反序列化成功"), bFinishLoadOk);
	TestFalse(TEXT("WallFinish 反序列化一致无需回滚"), FinishCopy.ShouldReconcile(FinishLoaded));
	FinishLoaded.Phase = EPairedMovementPhase::Active;
	TestTrue(TEXT("Phase 不一致必须触发回滚对账"), FinishCopy.ShouldReconcile(FinishLoaded));

	// 验证终结期满触发退出时，B 按冻结的贴墙末速度 1450（而非悬停零速）与右墙法线被甩出。
	FMoverTimeStep FinishEndStep = TimeStep;
	FinishEndStep.ServerFrame = 400 + ExpectedFinishFrames;
	FinishEndStep.BaseSimTimeMs = 4500.0;
	TestFalse(TEXT("到达终结期满帧后会话不再活跃"), FollowerPaired->IsActive(FinishEndStep));

	FApplyMovementEffectParams_Async EndAsyncParams{};
	EndAsyncParams.TimeStep = &FinishEndStep;
	FPairedMovementControlEffect FinalEndEffect;
	FinalEndEffect.SessionId = 99;
	FinalEndEffect.bEndSession = true;
	TestTrue(TEXT("终结期满后结束效果成功应用"), FinalEndEffect.ApplyMovementEffect_Async(EndAsyncParams, FollowerSync));

	const FVector ExpectedDeferredLaunch = PairedMovementMath::ComputeFollowerExitLaunchVelocity(
		FVector::ZeroVector,
		FVector(0.866, 0.0, 0.5).GetSafeNormal(),
		1450.0f,
		EPairedWallState::RightWall,
		FVector(0.0, -1.0, 0.0),
		Params.FollowerLaunchParams);
	TestTrue(TEXT("终结 CAS 播完后 B 按冻结的贴墙末速度与外法线正确甩出"),
		FollowerDefault.GetVelocity_WorldSpace().Equals(ExpectedDeferredLaunch, 1.0));
	TestTrue(TEXT("延迟甩出后标记 bLastExitLaunched 以路由 Falling"), FollowerPaired->bLastExitLaunched);

	// 3. 验证非贴墙（平地/空中）收到 bEnterWallFinish 时退化为常规立即结束，不进入 WallFinish。
	FMoverSyncState GroundSync;
	FPairedMovementControlEffect StartGround = StartFollower;
	StartGround.SessionId = 100;
	TestTrue(TEXT("初始化平地会话成功"), StartGround.ApplyMovementEffect_Async(AsyncParams, GroundSync));
	FPairedMovementControlEffect GroundFinishReq;
	GroundFinishReq.SessionId = 100;
	GroundFinishReq.bEnterWallFinish = true;
	GroundFinishReq.WallFinishDurationSeconds = 0.5f;
	TestTrue(TEXT("平地收到 bEnterWallFinish 退化为常规结束"), GroundFinishReq.ApplyMovementEffect_Async(AsyncParams, GroundSync));
	const FPairedMovementSyncState* GroundAfter = GroundSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("平地退化结束后保留同步状态槽位"), GroundAfter);
	if (GroundAfter)
	{
		TestEqual(TEXT("平地退化结束 SessionId 归零"), GroundAfter->SessionId, static_cast<uint64>(0));
		TestEqual(TEXT("平地退化结束记录 LastEndedSessionId"), GroundAfter->LastEndedSessionId, static_cast<uint64>(100));
		TestFalse(TEXT("平地退化结束不处于 WallFinish"), GroundAfter->IsInWallFinish());
	}

	// 4. 验证悬停期 ComputeFollowerAnchor(bLeaderStationary=true) 不按 FallbackSpeed 向前外推，B 严格锚定在 A 侧。
	const FVector HoverLeaderLoc(500.0, 80.0, 400.0);
	FVector OutLeaderEnd = FVector::ZeroVector;
	FVector OutHoverAnchor = FVector::ZeroVector;
	float OutHoverYaw = 0.0f;
	PairedMovementMath::ComputeFollowerAnchor(
		HoverLeaderLoc, FVector::ZeroVector, FVector::ForwardVector,
		/*bLeaderAlreadyTickedThisFrame=*/false,
		EPairedWallState::RightWall, Params, 1.0f / 60.0f,
		OutLeaderEnd, OutHoverAnchor, OutHoverYaw,
		/*bLeaderStationary=*/true);
	TestTrue(TEXT("悬停期 LeaderEnd 保持原地不外推"), OutLeaderEnd.Equals(HoverLeaderLoc, 1e-3));
	TestTrue(TEXT("悬停期 B 严格贴合右墙偏移 (-3.2, +41.4, 0)"),
		OutHoverAnchor.Equals(HoverLeaderLoc + FVector(-3.2, 41.4, 0.0), 1e-2));

	// 5. 验证 (WallState, Phase) 三态 + 终结态 CAS 解析与缺失回退。
	UContextualAnimSceneAsset* BaseScene = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* LeftLoop = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* RightLoop = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* LeftFinish = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	UContextualAnimSceneAsset* RightFinish = NewObject<UContextualAnimSceneAsset>(GetTransientPackage());
	TestEqual(TEXT("Active 左墙解析为 LeftLoop"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForState(EPairedWallState::LeftWall, EPairedMovementPhase::Active, BaseScene, LeftLoop, RightLoop, LeftFinish, RightFinish),
		LeftLoop);
	TestEqual(TEXT("Active 右墙解析为 RightLoop"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForState(EPairedWallState::RightWall, EPairedMovementPhase::Active, BaseScene, LeftLoop, RightLoop, LeftFinish, RightFinish),
		RightLoop);
	TestEqual(TEXT("WallFinish 左墙解析为 LeftFinish"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForState(EPairedWallState::LeftWall, EPairedMovementPhase::WallFinish, BaseScene, LeftLoop, RightLoop, LeftFinish, RightFinish),
		LeftFinish);
	TestEqual(TEXT("WallFinish 右墙解析为 RightFinish"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForState(EPairedWallState::RightWall, EPairedMovementPhase::WallFinish, BaseScene, LeftLoop, RightLoop, LeftFinish, RightFinish),
		RightFinish);
	TestEqual(TEXT("WallFinish 左墙资产缺失时自动回退右墙终结资产"),
		UPairedSceneActorComponent::ResolvePairedSceneAssetForState(EPairedWallState::LeftWall, EPairedMovementPhase::WallFinish, BaseScene, LeftLoop, RightLoop, nullptr, RightFinish),
		RightFinish);

	// 6. 验证漫画参考构图机位数学：LeftWall(Scalar=-1) 位于开放侧 +Y 且输出 -12° Roll（世界顶梁右斜下沉），RightWall 对称镜像。
	const FVector AnchorLoc(0.0, 0.0, 100.0);
	const FVector AnchorFwd(1.0, 0.0, 0.0);
	const FVector LeftVictim(-3.2, -41.4, 100.0);
	const FVector RightVictim(-3.2, 41.4, 100.0);
	const FVector MangaCamOffset(175.0, -62.0, 22.0);
	const FVector MangaLookAtOffset(18.0, -6.0, 30.0);

	FVector LeftCamLoc, LeftLookAt;
	FRotator LeftCamRot;
	UDirectedShotCameraNode::ComputeDirectedPose(
		AnchorLoc, AnchorFwd, &LeftVictim, PairedMovementMath::GetCameraWallSideSign(EPairedWallState::LeftWall),
		MangaCamOffset, MangaLookAtOffset, 0.45f, 12.0f, true,
		LeftCamLoc, LeftCamRot, LeftLookAt);

	FVector RightCamLoc, RightLookAt;
	FRotator RightCamRot;
	UDirectedShotCameraNode::ComputeDirectedPose(
		AnchorLoc, AnchorFwd, &RightVictim, PairedMovementMath::GetCameraWallSideSign(EPairedWallState::RightWall),
		MangaCamOffset, MangaLookAtOffset, 0.45f, 12.0f, true,
		RightCamLoc, RightCamRot, RightLookAt);

	TestTrue(TEXT("LeftWall 特写机位位于开放侧 +Y"), LeftCamLoc.Y > 55.0);
	TestTrue(TEXT("RightWall 特写机位位于开放侧 -Y"), RightCamLoc.Y < -55.0);
	TestTrue(TEXT("LeftWall 漫画荷兰角为 -12°（右倾下沉）"), FMath::IsNearlyEqual(LeftCamRot.Roll, -12.0, 1e-2));
	TestTrue(TEXT("RightWall 镜像荷兰角为 +12°"), FMath::IsNearlyEqual(RightCamRot.Roll, 12.0, 1e-2));

	// 7. 验证 UPairedSceneActorComponent 对称推入/回收双方特写镜头句柄无残留。
	UWorld* TestWorld = CreatePairedMovementTestWorld();
	TestNotNull(TEXT("创建特写镜头测试世界"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroyPairedMovementTestWorld(TestWorld);
	};

	APawn* LeaderPawn = SpawnPairedMovementTestPawn(*TestWorld, FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	APawn* FollowerPawn = SpawnPairedMovementTestPawn(*TestWorld, FVector(-3.2, 41.4, 100.0), FRotator::ZeroRotator);
	if (!LeaderPawn || !FollowerPawn)
	{
		AddError(TEXT("生成测试 Pawn 失败"));
		return false;
	}

	UCameraStateComponent* LeaderCam = NewObject<UCameraStateComponent>(LeaderPawn, TEXT("TestLeaderCam"));
	LeaderCam->RegisterComponent();
	UCameraStateComponent* FollowerCam = NewObject<UCameraStateComponent>(FollowerPawn, TEXT("TestFollowerCam"));
	FollowerCam->RegisterComponent();

	UPairedSceneActorComponent* LeaderSceneComp = LeaderPawn->FindComponentByClass<UPairedSceneActorComponent>();
	UPairedSceneActorComponent* FollowerSceneComp = FollowerPawn->FindComponentByClass<UPairedSceneActorComponent>();
	TestNotNull(TEXT("获取 LeaderSceneComp"), LeaderSceneComp);
	TestNotNull(TEXT("获取 FollowerSceneComp"), FollowerSceneComp);
	if (!LeaderSceneComp || !FollowerSceneComp)
	{
		return false;
	}

	const FGameplayTag ShotTag = PairedMovementTags::Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish.GetTag();
	LeaderSceneComp->ConfigureWallFinishCameraShotParams(ShotTag, 110, /*bApplyToFollower=*/true);
	FollowerSceneComp->ConfigureWallFinishCameraShotParams(ShotTag, 110, /*bApplyToFollower=*/true);

	LeaderSceneComp->SyncWallFinishCameraShot(/*bShouldBeActive=*/true, EPairedWallState::RightWall, LeaderPawn, FollowerPawn);
	FollowerSceneComp->SyncWallFinishCameraShot(/*bShouldBeActive=*/true, EPairedWallState::RightWall, LeaderPawn, FollowerPawn);

	FCameraShotEntry LeaderShot, FollowerShot;
	TestTrue(TEXT("Leader 成功压入贴墙终结特写镜头"), LeaderCam->GetActiveMainShot(LeaderShot) && LeaderShot.ShotTag == ShotTag);
	TestTrue(TEXT("Follower 同步压入同一机位特写镜头"), FollowerCam->GetActiveMainShot(FollowerShot) && FollowerShot.ShotTag == ShotTag);
	TestEqual(TEXT("Follower 镜头 AnchorActor 锚定主导方 A"), FollowerShot.AnchorActor.Get(), static_cast<AActor*>(LeaderPawn));
	TestEqual(TEXT("Follower 镜头 FocusTarget 指向 B"), FollowerShot.FocusTarget.Get(), static_cast<AActor*>(FollowerPawn));
	TestTrue(TEXT("RightWall 镜头侧向参数为 +1"), FMath::IsNearlyEqual(LeaderShot.ScalarParam, 1.0f, 1e-3f));

	LeaderSceneComp->SyncWallFinishCameraShot(/*bShouldBeActive=*/false, EPairedWallState::RightWall, LeaderPawn, FollowerPawn);
	FollowerSceneComp->SyncWallFinishCameraShot(/*bShouldBeActive=*/false, EPairedWallState::RightWall, LeaderPawn, FollowerPawn);

	TestFalse(TEXT("CAS 播完后 Leader 特写镜头干净回收"), LeaderCam->GetActiveMainShot(LeaderShot));
	TestFalse(TEXT("CAS 播完后 Follower 特写镜头干净回收"), FollowerCam->GetActiveMainShot(FollowerShot));
	TestFalse(TEXT("LeaderSceneComp 无残留特写句柄"), LeaderSceneComp->HasActiveWallFinishCameraShot());
	TestFalse(TEXT("FollowerSceneComp 无残留特写句柄"), FollowerSceneComp->HasActiveWallFinishCameraShot());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPairedImpactStationaryClampAndCameraTest,
	"YanGame.ShinjukuShowdown.PairedMovement.PairedImpactStationaryClampAndCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPairedImpactStationaryClampAndCameraTest::RunTest(const FString& Parameters)
{
	// 1. 验证 GojoRedClamp 原生标签与技能基类层次。
	TestTrue(TEXT("GojoRedClamp 技能原生标签有效"), PairedMovementTags::Ability_ShinjukuShowdown_GojoRedClamp.GetTag().IsValid());
	TestTrue(TEXT("GojoRedClamp 输入原生标签有效"), PairedMovementTags::InputTag_ShinjukuShowdown_GojoRedClamp.GetTag().IsValid());
	TestTrue(TEXT("GojoRedClamp 特写镜头原生标签有效"), PairedMovementTags::Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup.GetTag().IsValid());

	TestTrue(TEXT("UGameplayAbility_PairedMovement 继承 UGameplayAbility_PairedActionBase"),
		UGameplayAbility_PairedMovement::StaticClass()->IsChildOf(UGameplayAbility_PairedActionBase::StaticClass()));
	TestTrue(TEXT("UGameplayAbility_PairedImpact 继承 UGameplayAbility_PairedActionBase"),
		UGameplayAbility_PairedImpact::StaticClass()->IsChildOf(UGameplayAbility_PairedActionBase::StaticClass()));

	const UGameplayAbility_PairedImpact* ImpactCDO = GetDefault<UGameplayAbility_PairedImpact>();
	TestNotNull(TEXT("UGameplayAbility_PairedImpact CDO 有效"), ImpactCDO);
	if (ImpactCDO)
	{
		TestEqual(TEXT("PairedImpact 默认主导方地面模式为 PairedHold"), ImpactCDO->GetLeaderGroundModeName(), UChaosPairedHoldMode::ModeName);
		TestEqual(TEXT("PairedImpact 默认主导方空中模式为 PairedHold"), ImpactCDO->GetLeaderAirModeName(), UChaosPairedHoldMode::ModeName);
		TestEqual(TEXT("PairedImpact 默认跟随方模式为 PairedFollow"), ImpactCDO->GetFollowerModeName(), UChaosPairedFollowMode::ModeName);
		TestFalse(TEXT("PairedImpact 默认单次播放不循环"), ImpactCDO->ShouldLoopSceneAnimation());
		TestFalse(TEXT("PairedImpact 默认不因松键中断"), ImpactCDO->ShouldEndOnInputRelease());
	}

	// 2. 验证 UChaosPairedHoldMode 标签与进入路由（地空均进 PairedHold，无坠落/飞行标签）。
	const UChaosPairedHoldMode* HoldModeCDO = GetDefault<UChaosPairedHoldMode>();
	TestNotNull(TEXT("UChaosPairedHoldMode CDO 有效"), HoldModeCDO);
	if (HoldModeCDO)
	{
		TestTrue(TEXT("PairedHold 具备 PairedMovement 标签"),
			HoldModeCDO->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement, false));
		TestTrue(TEXT("PairedHold 具备 Leader 标签"),
			HoldModeCDO->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader, true));
		TestFalse(TEXT("PairedHold 移除 Mover_IsInAir 防止 ABP 切 Falling"),
			HoldModeCDO->HasGameplayTag(Mover_IsInAir, true));
		TestFalse(TEXT("PairedHold 移除 Mover_IsFlying"),
			HoldModeCDO->HasGameplayTag(Mover_IsFlying, true));
	}

	// 3. 验证原地锁位（bLeaderStationary=true）启停、网络序列化、退出精准击飞 B 且 A 保持静止。
	FMoverTimeStep StartStep;
	StartStep.ServerFrame = 600;
	StartStep.BaseSimTimeMs = 6000.0;
	StartStep.StepMs = 16.666f;
	FApplyMovementEffectParams_Async StartAsyncParams{};
	StartAsyncParams.TimeStep = &StartStep;

	FPairedMovementMotionParams ImpactParams;
	ImpactParams.MaxDurationSeconds = 1.0f;
	ImpactParams.FollowerRelativeOffset = FVector(58.0, 0.0, 0.0);
	ImpactParams.FollowerRelativeYawDegrees = 180.0f;
	ImpactParams.WallParams.bEnableWallDrag = false;
	ImpactParams.WallParams.bEnableWallFinish = false;
	ImpactParams.FollowerLaunchParams.bEnableFollowerExitLaunch = true;
	ImpactParams.FollowerLaunchParams.bInheritPriorSpeed = false;
	ImpactParams.FollowerLaunchParams.ExtraLaunchSpeed = 2400.0f;
	ImpactParams.FollowerLaunchParams.LaunchUpwardBoost = 380.0f;
	ImpactParams.FollowerLaunchParams.MaxLaunchSpeed = 3500.0f;
	ImpactParams.FollowerLaunchParams.LeaderExitVelocityScale = 0.0f;

	FMoverSyncState LeaderSync;
	FMoverDefaultSyncState& LeaderDefault = LeaderSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	LeaderDefault.SetTransforms_WorldSpace(FVector(100.0, 0.0, 200.0), FRotator::ZeroRotator, FVector(500.0, 120.0, -300.0), FVector::ZeroVector);

	FPairedMovementControlEffect StartLeader;
	StartLeader.SessionId = 202;
	StartLeader.Role = EPairedMovementRole::Leader;
	StartLeader.bLeaderStationary = true;
	StartLeader.GroundModeName = UChaosPairedHoldMode::ModeName;
	StartLeader.AirModeName = UChaosPairedHoldMode::ModeName;
	StartLeader.InitialDirection = FVector::ForwardVector;
	StartLeader.Params = ImpactParams;
	TestTrue(TEXT("原地锁位 Leader START 效果应用成功"), StartLeader.ApplyMovementEffect_Async(StartAsyncParams, LeaderSync));

	const FPairedMovementSyncState* LeaderPaired = LeaderSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("Leader 同步态有效"), LeaderPaired);
	if (!LeaderPaired)
	{
		return false;
	}
	TestTrue(TEXT("Leader 同步态标记 bLeaderStationary=true"), LeaderPaired->bLeaderStationary);
	TestTrue(TEXT("原地锁位 Leader 初始推进速度为 0"), FMath::IsNearlyZero(LeaderPaired->CurrentSpeed, 1e-3f));
	TestTrue(TEXT("原地锁位 START 立即清零既有速度"), LeaderDefault.GetVelocity_WorldSpace().IsNearlyZero(1e-2));
	TestEqual(TEXT("原地锁位地面进入 PairedHold"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(*LeaderPaired, DefaultModeNames::Walking, true),
		UChaosPairedHoldMode::ModeName);
	TestEqual(TEXT("原地锁位空中进入 PairedHold"),
		UChaosPairedMovementEnterCheck::ResolveTargetModeName(*LeaderPaired, DefaultModeNames::Falling, false),
		UChaosPairedHoldMode::ModeName);

	// 序列化与回滚对账覆盖 bLeaderStationary 与 bInheritPriorSpeed。
	TArray<uint8> SyncBytes;
	FMemoryWriter SyncWriter(SyncBytes);
	bool bSaveOk = false;
	FPairedMovementSyncState SyncCopy = *LeaderPaired;
	SyncCopy.NetSerialize(SyncWriter, nullptr, bSaveOk);
	TestTrue(TEXT("原地锁位 SyncState 序列化成功"), bSaveOk);

	FMemoryReader SyncReader(SyncBytes);
	bool bLoadOk = false;
	FPairedMovementSyncState SyncLoaded;
	SyncLoaded.NetSerialize(SyncReader, nullptr, bLoadOk);
	TestTrue(TEXT("原地锁位 SyncState 反序列化成功"), bLoadOk);
	TestTrue(TEXT("反序列化保留 bLeaderStationary=true"), SyncLoaded.bLeaderStationary);
	TestFalse(TEXT("反序列化保留 bInheritPriorSpeed=false"), SyncLoaded.Params.FollowerLaunchParams.bInheritPriorSpeed);
	TestFalse(TEXT("一致状态不触发回滚"), SyncCopy.ShouldReconcile(SyncLoaded));
	SyncLoaded.bLeaderStationary = false;
	TestTrue(TEXT("bLeaderStationary 不一致必须触发回滚"), SyncCopy.ShouldReconcile(SyncLoaded));

	// 验证 Follower 启动与播完退出：B 获得精确 (2400, 0, 380) 击飞速度，不受之前收敛残留速度污染；A 保持静止。
	FMoverSyncState FollowerSync;
	FMoverDefaultSyncState& FollowerDefault = FollowerSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	FollowerDefault.SetTransforms_WorldSpace(FVector(158.0, 0.0, 200.0), FRotator(0.0, 180.0, 0.0), FVector(650.0, -240.0, 100.0), FVector::ZeroVector);

	FPairedMovementControlEffect StartFollower = StartLeader;
	StartFollower.Role = EPairedMovementRole::Follower;
	StartFollower.GroundModeName = UChaosPairedFollowMode::ModeName;
	StartFollower.AirModeName = UChaosPairedFollowMode::ModeName;
	StartFollower.InitialAnchorLocation = FVector(158.0, 0.0, 200.0);
	StartFollower.InitialAnchorVelocity = FVector::ZeroVector;
	StartFollower.InitialFacingYaw = 180.0f;
	TestTrue(TEXT("原地锁位 Follower START 效果应用成功"), StartFollower.ApplyMovementEffect_Async(StartAsyncParams, FollowerSync));

	// 模拟退出前 Follower 存在残留追踪速度，验证 bInheritPriorSpeed=false 不混入该残留速度。
	FollowerDefault.SetTransforms_WorldSpace(FVector(158.0, 0.0, 200.0), FRotator(0.0, 180.0, 0.0), FVector(320.0, -180.0, 50.0), FVector::ZeroVector);

	FMoverTimeStep EndStep = StartStep;
	EndStep.ServerFrame = LeaderPaired->ExpirationServerFrame;
	EndStep.BaseSimTimeMs = 7000.0;
	FApplyMovementEffectParams_Async EndAsyncParams{};
	EndAsyncParams.TimeStep = &EndStep;

	FPairedMovementControlEffect EndEffect;
	EndEffect.SessionId = 202;
	EndEffect.bEndSession = true;
	TestTrue(TEXT("原地锁位 Leader END 效果应用成功"), EndEffect.ApplyMovementEffect_Async(EndAsyncParams, LeaderSync));
	TestTrue(TEXT("原地锁位 Follower END 效果应用成功"), EndEffect.ApplyMovementEffect_Async(EndAsyncParams, FollowerSync));

	TestTrue(TEXT("CAS 播完后 A 原地不动（速度为零）"), LeaderDefault.GetVelocity_WorldSpace().IsNearlyZero(1e-2));
	const FPairedMovementSyncState* LeaderAfterEnd = LeaderSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("Leader 退出后保留同步状态槽位"), LeaderAfterEnd);
	if (LeaderAfterEnd)
	{
		TestFalse(TEXT("A 退出不标记击飞"), LeaderAfterEnd->bLastExitLaunched);
		TestEqual(TEXT("A 接地退出回落 Walking"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(LeaderAfterEnd, /*bHasWalkableFloor=*/true),
			DefaultModeNames::Walking);
		TestEqual(TEXT("A 空中退出回落 Falling"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(LeaderAfterEnd, /*bHasWalkableFloor=*/false),
			DefaultModeNames::Falling);
	}

	const FVector ExpectedKnockback(2400.0, 0.0, 380.0);
	TestTrue(TEXT("CAS 播完后 B 按 A 水平前向精确获得 (2400, 0, 380) 击飞初速度"),
		FollowerDefault.GetVelocity_WorldSpace().Equals(ExpectedKnockback, 1.0));
	const FPairedMovementSyncState* FollowerAfterEnd = FollowerSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	TestNotNull(TEXT("Follower 退出后保留同步状态槽位"), FollowerAfterEnd);
	if (FollowerAfterEnd)
	{
		TestTrue(TEXT("B 退出标记 bLastExitLaunched=true"), FollowerAfterEnd->bLastExitLaunched);
		TestEqual(TEXT("B 退出强制进入 Falling 防止平地首帧着陆截停"),
			UChaosPairedMovementExitCheck::ResolveExitModeName(FollowerAfterEnd, /*bHasWalkableFloor=*/true),
			DefaultModeNames::Falling);
	}

	// 4. 验证物理线程安全记录与读取 bStationary 快照（冻结游戏线程上下文）。
	UPairedMovementSimulation* Sim = NewObject<UPairedMovementSimulation>(GetTransientPackage());
	TestNotNull(TEXT("创建测试 UPairedMovementSimulation"), Sim);
	if (Sim)
	{
		Chaos::FFrozenGameThreadContextScope FrozenGTScope;
		Chaos::FPhysicsThreadContextScope PTScope(true);
		Sim->RecordLeaderFrameSnapshot(
			202, 605, FVector(100.0, 0.0, 200.0), FVector::ZeroVector, FVector::ForwardVector,
			EPairedWallState::None, FVector::ZeroVector, 0.0f, /*bSessionEnded=*/false,
			EPairedMovementPhase::Active, 660, /*bStationary=*/true);

		FVector OutLoc, OutVel, OutDir;
		EPairedWallState OutWall = EPairedWallState::None;
		FVector OutNormal;
		bool bOutStationary = false;
		TestTrue(TEXT("物理线程读取带 bStationary 的快照成功"),
			Sim->TryReadRecordedLeaderSnapshot(202, 605, OutLoc, OutVel, OutDir, OutWall, OutNormal, &bOutStationary));
		TestTrue(TEXT("快照准确保留 bStationary=true"), bOutStationary);
	}

	// 5. 验证 CAS_GojoRedClamp 变换推导：Attacker(Yaw=+90), Victim((0,58,0), Yaw=-90) -> 相对偏移 (+58, 0, 0), Yaw=180°。
	const FTransform LeaderInScene(FRotator(0.0, 90.0, 0.0), FVector::ZeroVector);
	const FTransform FollowerInScene(FRotator(0.0, -90.0, 0.0), FVector(0.0, 58.0, 0.0));
	FVector DerivedOffset = FVector::ZeroVector;
	float DerivedYaw = 0.0f;
	TestTrue(TEXT("推导 CAS_GojoRedClamp 相对偏移成功"),
		UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneTransforms(LeaderInScene, FollowerInScene, DerivedOffset, DerivedYaw));
	TestTrue(TEXT("CAS_GojoRedClamp 相对偏移为 (+58, 0, 0)"), DerivedOffset.Equals(FVector(58.0, 0.0, 0.0), 1e-2));
	TestTrue(TEXT("CAS_GojoRedClamp 相对朝向偏角为 180°"), FMath::IsNearlyEqual(FMath::Abs(DerivedYaw), 180.0f, 1e-2f));

	// 6. 验证漫画特写构图投影（基于实测骨骼坐标）：左前景 Victim、中上指赫 hand_r、右上 Attacker.head、远右 hand_l。
	const FVector AnchorLoc(0.0, 0.0, 0.0);
	const FVector AnchorFwd(1.0, 0.0, 0.0);
	const FVector VictimLoc(58.0, 0.0, 0.0);
	const FVector CamOffset(135.0, -110.0, 82.0);
	const FVector LookAtOffset(-4.0, -6.0, 36.0);

	FVector CamLoc, LookAtPt;
	FRotator CamRot;
	UDirectedShotCameraNode::ComputeDirectedPose(
		AnchorLoc, AnchorFwd, &VictimLoc, /*ShotScalarParam=*/0.0f,
		CamOffset, LookAtOffset, /*TargetBlendAlpha=*/0.42f, /*DutchRollDegrees=*/-10.0f,
		/*bMirrorLateralByShotScalar=*/false,
		CamLoc, CamRot, LookAtPt);

	const FVector CamViewDir = (LookAtPt - CamLoc).GetSafeNormal();
	const FVector CamScreenRight = FVector::CrossProduct(FVector::UpVector, CamViewDir).GetSafeNormal();
	const double VictimHeadScreenX = FVector::DotProduct(FVector(43.4, 1.0, 57.8) - LookAtPt, CamScreenRight);
	const double AttackerPointHandScreenX = FVector::DotProduct(FVector(11.5, 2.0, 60.5) - LookAtPt, CamScreenRight);
	const double AttackerHeadScreenX = FVector::DotProduct(FVector(-9.7, 10.7, 54.5) - LookAtPt, CamScreenRight);
	const double AttackerLeftHandScreenX = FVector::DotProduct(FVector(-2.2, -55.4, 46.1) - LookAtPt, CamScreenRight);

	TestTrue(TEXT("漫画特写构图：宿傩头部位于画面左侧前景"), VictimHeadScreenX < -5.0);
	TestTrue(TEXT("漫画特写构图：五条悟指赫右手位于宿傩头与五条悟头之间"),
		AttackerPointHandScreenX > VictimHeadScreenX && AttackerPointHandScreenX < AttackerHeadScreenX);
	TestTrue(TEXT("漫画特写构图：五条悟头部位于画面右侧"), AttackerHeadScreenX > 5.0);
	TestTrue(TEXT("漫画特写构图：五条悟左手位于远右侧"), AttackerLeftHandScreenX > AttackerHeadScreenX);
	TestTrue(TEXT("漫画特写构图：镜头轻微俯拍且带 -10° 漫画倾角"),
		CamRot.Pitch < -5.0 && FMath::IsNearlyEqual(CamRot.Roll, -10.0, 1e-2));

	// 7. 验证 UPairedSceneActorComponent 统一 FPairedSceneSessionConfig 在 Active 阶段对称驱动双方特写并干净回收。
	UWorld* TestWorld = CreatePairedMovementTestWorld();
	TestNotNull(TEXT("创建 Active 特写镜头测试世界"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroyPairedMovementTestWorld(TestWorld);
	};

	APawn* LeaderPawn = SpawnPairedMovementTestPawn(*TestWorld, FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	APawn* FollowerPawn = SpawnPairedMovementTestPawn(*TestWorld, FVector(58.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));
	if (!LeaderPawn || !FollowerPawn)
	{
		AddError(TEXT("生成 Active 特写测试 Pawn 失败"));
		return false;
	}

	UCameraStateComponent* LeaderCam = NewObject<UCameraStateComponent>(LeaderPawn, TEXT("ImpactLeaderCam"));
	LeaderCam->RegisterComponent();
	UCameraStateComponent* FollowerCam = NewObject<UCameraStateComponent>(FollowerPawn, TEXT("ImpactFollowerCam"));
	FollowerCam->RegisterComponent();

	UPairedSceneActorComponent* LeaderSceneComp = LeaderPawn->FindComponentByClass<UPairedSceneActorComponent>();
	UPairedSceneActorComponent* FollowerSceneComp = FollowerPawn->FindComponentByClass<UPairedSceneActorComponent>();
	if (!LeaderSceneComp || !FollowerSceneComp)
	{
		AddError(TEXT("缺少 UPairedSceneActorComponent"));
		return false;
	}

	FPairedSceneSessionConfig ImpactSceneConfig;
	ImpactSceneConfig.bLoopBaseScene = false;
	ImpactSceneConfig.bHoldEndPoseUntilMoverExit = true;
	ImpactSceneConfig.ActiveCameraShot.ShotTag = PairedMovementTags::Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup.GetTag();
	ImpactSceneConfig.ActiveCameraShot.PriorityOverride = 110;
	ImpactSceneConfig.ActiveCameraShot.bApplyToFollower = true;

	LeaderSceneComp->ConfigurePairedSessionConfig(ImpactSceneConfig);
	FollowerSceneComp->ConfigurePairedSessionConfig(ImpactSceneConfig);

	LeaderSceneComp->SyncPairedCameraShot(/*bSessionActive=*/true, EPairedMovementPhase::Active, EPairedWallState::None, LeaderPawn, FollowerPawn);
	FollowerSceneComp->SyncPairedCameraShot(/*bSessionActive=*/true, EPairedMovementPhase::Active, EPairedWallState::None, LeaderPawn, FollowerPawn);

	FCameraShotEntry LeaderShot, FollowerShot;
	const FGameplayTag CloseupTag = PairedMovementTags::Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup.GetTag();
	TestTrue(TEXT("Active 阶段 Leader 切入 GojoRedClamp 特写"), LeaderCam->GetActiveMainShot(LeaderShot) && LeaderShot.ShotTag == CloseupTag);
	TestTrue(TEXT("Active 阶段 Follower 同步切入同一机位特写"), FollowerCam->GetActiveMainShot(FollowerShot) && FollowerShot.ShotTag == CloseupTag);
	TestEqual(TEXT("Follower 特写 AnchorActor 锚定主导方 A"), FollowerShot.AnchorActor.Get(), static_cast<AActor*>(LeaderPawn));
	TestEqual(TEXT("Follower 特写 FocusTarget 指向 B"), FollowerShot.FocusTarget.Get(), static_cast<AActor*>(FollowerPawn));
	TestTrue(TEXT("LeaderSceneComp 持有活跃特写句柄"), LeaderSceneComp->HasActivePairedCameraShot());
	TestTrue(TEXT("FollowerSceneComp 持有活跃特写句柄"), FollowerSceneComp->HasActivePairedCameraShot());

	LeaderSceneComp->SyncPairedCameraShot(/*bSessionActive=*/false, EPairedMovementPhase::Active, EPairedWallState::None, LeaderPawn, FollowerPawn);
	FollowerSceneComp->SyncPairedCameraShot(/*bSessionActive=*/false, EPairedMovementPhase::Active, EPairedWallState::None, LeaderPawn, FollowerPawn);

	TestFalse(TEXT("退出后 Leader 特写回收无残留"), LeaderCam->GetActiveMainShot(LeaderShot) || LeaderSceneComp->HasActivePairedCameraShot());
	TestFalse(TEXT("退出后 Follower 特写回收无残留"), FollowerCam->GetActiveMainShot(FollowerShot) || FollowerSceneComp->HasActivePairedCameraShot());

	return true;
}

#endif
