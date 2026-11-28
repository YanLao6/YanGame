#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoverAbility/YanKinesisAbility.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "MoverMode/Sliding/CharacterSlideCheck.h"
#include "MoverMode/Sliding/CharacterSlideExitCheck.h"
#include "Security/YanMoverAbilityAuth.h"
#include "UObject/CoreNet.h"
#include "YanMoverDataModelTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FYanMoverMediumRiskSecurityUnitTest,
	"YanGame.Mover.MediumRiskSecurity.Unit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FYanMoverMediumRiskSecurityUnitTest::RunTest(const FString& Parameters)
{
	// =========================================================================
	// 1. 滑铲防连切刷冲量（UCharacterSlideCheck + MoverFatigueTags::SlideReentry）
	// =========================================================================
	{
		UCharacterSlideCheck*     SlideCheck     = NewObject<UCharacterSlideCheck>();
		UCharacterSlideExitCheck* SlideExitCheck = NewObject<UCharacterSlideExitCheck>();
		UMoverBlackboard*         Blackboard     = NewObject<UMoverBlackboard>();

		TestEqual(TEXT("满疲劳滑铲保底前冲速度默认归零"), SlideCheck->MinSlideBoostSpeed, 0.0f, 0.001f);
		TestTrue(TEXT("滑铲默认开启仿真层最小重入间隔"), SlideCheck->MinSlideReentryIntervalSeconds > 0.0f);

		FFloorCheckResult WalkableFloor;
		WalkableFloor.bBlockingHit   = true;
		WalkableFloor.bWalkableFloor = true;
		Blackboard->Set(CommonBlackboard::LastFloorResult, WalkableFloor);

		FSimulationTickParams Params;
		Params.SimBlackboard = Blackboard;

		FCharacterDefaultInputs& DefaultInputs = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
		DefaultInputs.bIsJumpJustPressed       = false;

		FYanCharacterInputs& YanInputs = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
		YanInputs.bWantsToSlide        = true;

		FMoverDefaultSyncState& SyncState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		SyncState.SetTransforms_WorldSpace(
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector(1200.0, 0.0, 0.0),
			FVector::ZeroVector);

		// 首次合法进入滑铲：放行
		TestEqual(TEXT("精力充沛且速度达标时首次进入滑铲放行"),
			SlideCheck->Evaluate_Implementation(Params).NextMode,
			FName(TEXT("Sliding")));

		// 作弊者下一帧立即松开 bWantsToSlide 退出回 Walking，再下一帧重新置 true 连切
		YanInputs.bWantsToSlide = false;
		TestEqual(TEXT("松开滑铲键立即切回行走"),
			SlideExitCheck->Evaluate_Implementation(Params).NextMode,
			FName(TEXT("Walking")));

		FYanFatigueState& FatigueState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanFatigueState>();
		FatigueState.Accumulate(
			MoverFatigueTags::SlideReentry,
			/*Cost=*/1.0f,
			/*RecoveryPerSecond=*/1.0f / SlideCheck->MinSlideReentryIntervalSeconds,
			/*bRecoverAfterLanding=*/false);

		YanInputs.bWantsToSlide = true;
		TestEqual(TEXT("重入冷却期内 30Hz 翻转 bWantsToSlide 被拒绝"),
			SlideCheck->Evaluate_Implementation(Params).NextMode,
			FTransitionEvalResult::NoTransition.NextMode);

		// 尚未恢复完毕（0.2s < 0.45s）仍被拦截
		FatigueState.Recover(/*DeltaSeconds=*/0.20f, /*bOnGround=*/true);
		TestEqual(TEXT("重入冷却未走完前继续拦截"),
			SlideCheck->Evaluate_Implementation(Params).NextMode,
			FTransitionEvalResult::NoTransition.NextMode);

		// 走完剩余冷却时长后正常恢复进入滑铲
		FatigueState.Recover(/*DeltaSeconds=*/0.30f, /*bOnGround=*/true);
		TestEqual(TEXT("重入冷却恢复完毕后允许再次滑铲"),
			SlideCheck->Evaluate_Implementation(Params).NextMode,
			FName(TEXT("Sliding")));

		// 满疲劳（Slide == 1.0）时换算出的前冲速度必须为 0，杜绝保底冲量白嫖
		FatigueState.Accumulate(MoverFatigueTags::Slide, /*Cost=*/1.0f, /*RecoveryPerSecond=*/0.2f, /*bRecoverAfterLanding=*/false);
		const float ExhaustedBoost = FYanFatigueState::ScaleByFatigue(
			Params.StartState.SyncState,
			MoverFatigueTags::Slide,
			SlideCheck->SlideBoostSpeed,
			SlideCheck->MinSlideBoostSpeed);
		TestEqual(TEXT("滑铲疲劳满额后不再提供任何保底前冲速度"), ExhaustedBoost, 0.0f, 0.001f);

		// 验证 SlideReentry 通道随 SyncState 网络序列化与回滚比对一致
		FatigueState.Accumulate(MoverFatigueTags::SlideReentry, 1.0f, 2.22f, false);
		FNetBitWriter Writer(nullptr, 2048);
		bool       bOutSuccess = false;
		FatigueState.NetSerialize(Writer, nullptr, bOutSuccess);
		TestTrue(TEXT("含 SlideReentry 的疲劳状态序列化成功"), bOutSuccess && !Writer.IsError());

		FYanFatigueState LoadedFatigue;
		FNetBitReader    Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
		LoadedFatigue.NetSerialize(Reader, nullptr, bOutSuccess);
		TestTrue(TEXT("含 SlideReentry 的疲劳状态反序列化成功"), bOutSuccess && !Reader.IsError());
		TestFalse(TEXT("序列化往返后与权威状态无分歧"), LoadedFatigue.ShouldReconcile(FatigueState));
		TestTrue(TEXT("反序列化后 SlideReentry 通道保持激活"),
			LoadedFatigue.Entries.ContainsByPredicate([](const FYanFatigueEntry& Entry)
			{
				return Entry.Channel == MoverFatigueTags::SlideReentry && Entry.Fatigue > 0.0f;
			}));
	}

	// =========================================================================
	// 2. 念力控制会话单次核销与按住门槛校验（FYanMoverAbilityAuth）
	// =========================================================================
	{
		FYanMoverAbilityAuth Auth;

		// (a) 未开启 UAS_KinesisControl 会话直接裸发激活或触发无负载群体分支 -> 拦截
		TestFalse(TEXT("无控制会话时裸调无事件群体念力被拦截"),
			Auth.TryConsumeKinesisExecution(/*bRequireSession=*/true, /*bFromSessionEvent=*/false, /*MinIntervalSeconds=*/0.15, /*NowSeconds=*/10.0));
		TestFalse(TEXT("无控制会话时伪造事件负载激活念力被拦截"),
			Auth.TryConsumeKinesisExecution(/*bRequireSession=*/true, /*bFromSessionEvent=*/true, /*MinIntervalSeconds=*/0.15, /*NowSeconds=*/10.0));

		// (b) 开启会话（EngageThreshold = 0.20s），未按满门槛（+0.05s < 0.15s）提前施力 -> 拦截；提前松手后延迟补发 -> 仍拦截
		Auth.BeginKinesisSession(/*MinEngageSeconds=*/0.20, /*MaxSessionSeconds=*/30.0, /*NowSeconds=*/20.0);
		TestFalse(TEXT("未按满 EngageThreshold 提前触发施力被拦截"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 20.05));
		Auth.EndKinesisSession(/*bWasCancelled=*/false, /*GraceSeconds=*/0.25, /*NowSeconds=*/20.05);
		TestFalse(TEXT("未按满门槛提前松手作废会话后延迟补发事件仍被拦截"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 20.30));

		// (c) 按满门槛但会话被眩晕/打断取消（bWasCancelled = true）-> 立即废止
		Auth.BeginKinesisSession(0.20, 30.0, 30.0);
		Auth.EndKinesisSession(/*bWasCancelled=*/true, 0.25, 30.30);
		TestFalse(TEXT("控制会话被打断取消后补发施力事件被拦截"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 30.31));

		// (d) 合法按满门槛（+0.25s）：首次核销放行，同一次会话内重放第 2 次事件被拦截
		Auth.BeginKinesisSession(0.20, 30.0, 40.0);
		TestTrue(TEXT("合法按满门槛的念力会话首次核销放行"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 40.25));
		TestFalse(TEXT("同一控制会话内重放第二次念力事件被拦截"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 40.50));
		Auth.EndKinesisSession(false, 0.25, 40.26);

		// (e) 兼容 RPC 乱序：正常松手时 ServerEndAbility 早于 SendGameplayEvent 20ms 到达，排空期内仍放行且仅限 1 次
		Auth.BeginKinesisSession(0.20, 30.0, 50.0);
		Auth.EndKinesisSession(/*bWasCancelled=*/false, /*GraceSeconds=*/0.25, /*NowSeconds=*/50.25);
		TestTrue(TEXT("正常松手后排空宽限期内到达的事件正常核销"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 50.27));
		TestFalse(TEXT("排空宽限期核销后再次重放仍被拦截"),
			Auth.TryConsumeKinesisExecution(true, true, 0.15, 50.45));

		// (f) 显式关闭会话约束的独立调试模式仍受最小触发间隔保护
		TestTrue(TEXT("调试模式首次激活放行"),
			Auth.TryConsumeKinesisExecution(/*bRequireSession=*/false, /*bFromSessionEvent=*/false, /*MinIntervalSeconds=*/0.15, /*NowSeconds=*/60.0));
		TestFalse(TEXT("调试模式在最小触发间隔内高频连发被拦截"),
			Auth.TryConsumeKinesisExecution(false, false, 0.15, 60.05));
		TestTrue(TEXT("调试模式跨过最小间隔后恢复可用"),
			Auth.TryConsumeKinesisExecution(false, false, 0.15, 60.20));

		Auth.BeginKinesisSession(0.0, 1.0, 70.0);
		TestTrue(TEXT("提交前预留本次念力许可"), Auth.ReserveKinesisExecution(true, true, 70.1));
		TestFalse(TEXT("提交期间拒绝重入"), Auth.ReserveKinesisExecution(true, true, 70.1));
		Auth.FinishKinesisExecution(false, 0.15, 70.1);
		TestTrue(TEXT("GAS 提交失败后同一念力会话可重新尝试"), Auth.ReserveKinesisExecution(true, true, 70.1));
		Auth.FinishKinesisExecution(true, 0.15, 70.1);
		TestFalse(TEXT("提交成功后会话配额已核销"), Auth.ReserveKinesisExecution(true, true, 70.4));
	}

	// =========================================================================
	// 3. 视线遮挡工具函数防御性边界（非法坐标与无世界对象安全拒绝）
	// =========================================================================
	{
		APawn* DummyOrigin = NewObject<APawn>();
		APawn* DummyTarget = NewObject<APawn>();
		TestFalse(TEXT("无有效 UWorld 时视线校验安全返回 false"),
			UMoverTargetingLibrary::HasLineOfSightToTarget(DummyOrigin, FVector::ZeroVector, DummyTarget, FVector(500.0, 0.0, 0.0)));
		TestFalse(TEXT("含 NaN 坐标时视线校验安全返回 false"),
			UMoverTargetingLibrary::HasLineOfSightToTarget(
				DummyOrigin,
				FVector( std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0),
				DummyTarget,
				FVector(500.0, 0.0, 0.0)));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FYanMoverMediumRiskSecurityWorldOcclusionTest,
	"YanGame.Mover.MediumRiskSecurity.WorldOcclusion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FYanMoverMediumRiskSecurityWorldOcclusionTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("YanMoverOcclusionSecurityTestWorld"));
	if (!TestNotNull(TEXT("创建独立测试世界"), TestWorld))
	{
		return false;
	}

	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	WorldContext.SetCurrentWorld(TestWorld);
	TestWorld->InitializeActorsForPlay(FURL());

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ACharacter*       Caster = TestWorld->SpawnActor<ACharacter>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, SpawnParams);
	const ACharacter* Target = TestWorld->SpawnActor<ACharacter>(FVector(800.0, 0.0, 100.0), FRotator::ZeroRotator, SpawnParams);
	AActor*           Wall   = TestWorld->SpawnActor<AActor>(FVector(400.0, 0.0, 100.0), FRotator::ZeroRotator, SpawnParams);

	if (TestNotNull(TEXT("生成施法者角色"), Caster)
	    && TestNotNull(TEXT("生成目标角色"), Target)
	    && TestNotNull(TEXT("生成掩体墙 Actor"), Wall))
	{
		const FVector CasterView  = Caster->GetPawnViewLocation();
		const FVector TargetPoint = Target->GetActorLocation();

		// 1. 无墙体时视线畅通
		TestTrue(TEXT("无掩体阻挡时视线检测放行"),
			UMoverTargetingLibrary::HasLineOfSightToTarget(Caster, CasterView, Target, TargetPoint));

		// 2. 挂载全高实心墙（阻挡 ECC_Visibility）：彻底阻断隔墙念力/牵引
		UBoxComponent* WallBox = NewObject<UBoxComponent>(Wall, TEXT("SolidWallBox"));
		Wall->SetRootComponent(WallBox);
		WallBox->SetWorldLocation(FVector(400.0, 0.0, 120.0));
		WallBox->InitBoxExtent(FVector(30.0, 400.0, 200.0));
		WallBox->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		WallBox->SetCollisionObjectType(ECC_WorldStatic);
		WallBox->SetCollisionResponseToAllChannels(ECR_Ignore);
		WallBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		WallBox->RegisterComponentWithWorld(TestWorld);

		TestFalse(TEXT("全高实心墙遮挡目标中心与头部时拒绝隔墙施力"),
			UMoverTargetingLibrary::HasLineOfSightToTarget(Caster, CasterView, Target, TargetPoint));

		// 3. 压低为半身掩体（顶部 Z = 120，挡住腰部 Z = 100，但目标视点高度 ~164 露头可见）：保留正常探头命中手感
		WallBox->SetWorldLocation(FVector(400.0, 0.0, 60.0));
		WallBox->SetBoxExtent(FVector(30.0, 400.0, 60.0), /*bUpdateOverlaps=*/true);

		TestTrue(TEXT("半身掩体仅挡腰部但目标头部露头可见时放行"),
			UMoverTargetingLibrary::HasLineOfSightToTarget(Caster, CasterView, Target, TargetPoint));

		// 4. 校验 UYanKinesisAbility 静态会话登记接口在权威 World 中正常贯通 UYanMoverSecuritySubsystem
		UYanKinesisAbility::BeginKinesisControlSession(Caster, /*EngageThresholdSeconds=*/0.0f);
		const UYanMoverSecuritySubsystem*       SecuritySubsystem = TestWorld->GetSubsystem<UYanMoverSecuritySubsystem>();
		const TSharedPtr<FYanMoverAbilityAuth>  CasterAuth        = SecuritySubsystem ? SecuritySubsystem->FindAuth(Caster) : nullptr;
		if (TestTrue(TEXT("权威施法者成功在安全子系统建立念力会话账本"), CasterAuth.IsValid()))
		{
			TestTrue(TEXT("权威会话可被单次核销"),
				CasterAuth->TryConsumeKinesisExecution(/*bRequireSession=*/true, /*bFromSessionEvent=*/true, /*MinIntervalSeconds=*/0.0));
		}
		UYanKinesisAbility::EndKinesisControlSession(Caster, /*bWasCancelled=*/false);
	}

	GEngine->DestroyWorldContext(TestWorld);
	TestWorld->DestroyWorld(/*bInformEngineOfWorld=*/false);

	return true;
}

#endif
