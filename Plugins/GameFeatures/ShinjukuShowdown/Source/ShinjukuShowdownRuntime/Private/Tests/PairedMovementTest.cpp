#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "Misc/ScopeExit.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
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
	Params.ForwardSpeed = 1200.0f;
	Params.PlayerControlRatio = 0.2f;
	Params.ControlAcceleration = 5000.0f;
	Params.bAllowBackwardSlowdown = false;

	const FVector InitialDir = FVector::ForwardVector;
	const float Dt = 0.05f;

	// 1. 无输入：保持 A 的水平朝向直线推进，Z 分量严格为 0。
	FVector NoInputDir = FVector::ZeroVector;
	FVector NoInputVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, FVector::ZeroVector, Params, Dt, NoInputDir, NoInputVel);
	TestTrue(TEXT("无输入保持原水平航向"), NoInputDir.Equals(InitialDir, 1e-4));
	TestTrue(TEXT("无输入保持基础推进速度"), NoInputVel.Equals(InitialDir * 1200.0, 1e-2));
	TestEqual(TEXT("空中/水平推进 Z 速度必须为 0"), NoInputVel.Z, 0.0);

	// 2. 右侧输入：0.2 控制权应产生适度右偏，且幅度严格介于 0 与 1.0 控制权之间。
	FVector RightDir02 = FVector::ZeroVector;
	FVector RightVel02 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, FVector::RightVector, Params, Dt, RightDir02, RightVel02);
	TestTrue(TEXT("0.2 控制权向右偏转"), RightDir02.Y > 0.01 && RightDir02.X > 0.9);
	TestTrue(TEXT("偏转后维持水平单位航向"), FMath::IsNearlyEqual(RightDir02.Size2D(), 1.0, 1e-4) && FMath::IsNearlyZero(RightDir02.Z));
	TestTrue(TEXT("偏转后维持推进总速率"), FMath::IsNearlyEqual(RightVel02.Size2D(), 1200.0, 1e-1));

	FPairedMovementMotionParams FullControlParams = Params;
	FullControlParams.PlayerControlRatio = 1.0f;
	FVector RightDir10 = FVector::ZeroVector;
	FVector RightVel10 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, FVector::RightVector, FullControlParams, Dt, RightDir10, RightVel10);
	TestTrue(TEXT("0.2 控制权偏转量显著小于 1.0 全控制"), RightDir02.Y < RightDir10.Y * 0.4);

	FPairedMovementMotionParams ZeroControlParams = Params;
	ZeroControlParams.PlayerControlRatio = 0.0f;
	FVector RightDir00 = FVector::ZeroVector;
	FVector RightVel00 = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, FVector::RightVector, ZeroControlParams, Dt, RightDir00, RightVel00);
	TestTrue(TEXT("0.0 控制权完全忽略横向输入"), RightDir00.Equals(InitialDir, 1e-4));

	// 3. 反向输入：默认不允许刹车或掉头。
	FVector BackDir = FVector::ZeroVector;
	FVector BackVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, -FVector::ForwardVector, Params, Dt, BackDir, BackVel);
	TestTrue(TEXT("反向输入不改变前进方向"), BackDir.Equals(InitialDir, 1e-4));
	TestTrue(TEXT("默认不因反向输入减速"), FMath::IsNearlyEqual(BackVel.Size2D(), 1200.0, 1e-1));

	// 4. 允许反向减速开关开启时，按 0.2 权重适度减速且不低于 MinForwardSpeedRatio。
	FPairedMovementMotionParams SlowdownParams = Params;
	SlowdownParams.bAllowBackwardSlowdown = true;
	SlowdownParams.MinForwardSpeedRatio = 0.7f;
	FVector SlowDir = FVector::ZeroVector;
	FVector SlowVel = FVector::ZeroVector;
	PairedMovementMath::ComputeControlledHorizontalStep(InitialDir, -FVector::ForwardVector, SlowdownParams, Dt, SlowDir, SlowVel);
	TestTrue(TEXT("开启减速后速度小于基础速度且不低于下限"), SlowVel.Size2D() < 1200.0 && SlowVel.Size2D() >= 1200.0 * 0.7 - 1e-2);
	TestTrue(TEXT("减速过程不反向掉头"), FVector::DotProduct(SlowDir, InitialDir) > 0.99);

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
	Params.ForwardSpeed = 1200.0f;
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
	StartEffect.Params.ForwardSpeed = 1350.0f;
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

	// 4. 结束控制效果：保留槽位仅清零状态（保证 UpdateWorkingStateFromSyncState 同帧覆盖）、清零水平速度并具备幂等性。
	FMoverDefaultSyncState& DefaultSync = LeaderSync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	DefaultSync.MoveDirectionIntent = FVector::ForwardVector;
	DefaultSync.SetTransforms_WorldSpace(FVector(500.0, 0.0, 100.0), FRotator::ZeroRotator, FVector(1200.0, 200.0, -50.0), FVector(0.0, 0.0, 90.0));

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

#endif
