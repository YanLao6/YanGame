#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Misc/ScopeExit.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"
#include "SukunaSlash/SlashScarManager.h"
#include "SukunaSlash/SukunaSlashTypes.h"

namespace
{
	UWorld* CreateTimeDilationTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes = true;
		IVS.bCreatePhysicsScene = true;
		IVS.bShouldSimulatePhysics = false;
		IVS.bEnableTraceCollision = true;
		IVS.bAllowAudioPlayback = false;
		IVS.bRequiresHitProxies = false;
		IVS.bTransactional = false;

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, NAME_None, nullptr, true, EShaderPlatform::SP_NumPlatforms, &IVS);
		if (World != nullptr)
		{
			World->AddToRoot();
			World->InitializeActorsForPlay(FURL());
		}
		return World;
	}

	void DestroyTimeDilationTestWorld(UWorld* World)
	{
		if (World != nullptr)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}

	UGeometryCollection* FindTimeDilationTestPillarGC()
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		FARFilter GCFilter;
		GCFilter.ClassPaths.Add(UGeometryCollection::StaticClass()->GetClassPathName());
		GCFilter.PackagePaths.Add(FName(TEXT("/ShinjukuShowdown")));
		GCFilter.bRecursivePaths = true;

		TArray<FAssetData> Assets;
		AssetRegistryModule.Get().GetAssets(GCFilter, Assets);
		for (const FAssetData& Data : Assets)
		{
			if (Data.AssetName.ToString().Contains(TEXT("GC_PCG_TominColonnadePier")))
			{
				return Cast<UGeometryCollection>(Data.GetAsset());
			}
		}
		return nullptr;
	}

	AActor* SpawnTimeDilationTestFloor(UWorld* World)
	{
		FActorSpawnParameters FloorParams;
		FloorParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* FloorActor = World->SpawnActor<AActor>(FVector(0.0, 0.0, -50.0), FRotator::ZeroRotator, FloorParams);
		if (FloorActor != nullptr)
		{
			UBoxComponent* FloorBox = NewObject<UBoxComponent>(FloorActor);
			FloorBox->InitBoxExtent(FVector(5000.0, 5000.0, 50.0));
			FloorBox->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			FloorBox->SetCollisionObjectType(ECC_WorldStatic);
			FloorBox->SetMobility(EComponentMobility::Static);
			FloorActor->SetRootComponent(FloorBox);
			FloorBox->RegisterComponent();
		}
		return FloorActor;
	}

	void StepTimeDilationPhysics(
		UWorld* World,
		FPhysScene* PhysScene,
		Chaos::FPhysicsSolver* Solver,
		UChaosSlashDestructionSubsystem* Subsystem,
		const int32 NumFrames)
	{
		constexpr float StepDt = 1.0f / 60.0f;
		const FVector Gravity(0.0, 0.0, -980.0);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			World->Tick(LEVELTICK_All, StepDt);
			PhysScene->SetUpForFrame(&Gravity, StepDt, 0.0f, 1.0f / 30.0f, StepDt, 1, false);
			PhysScene->StartFrame();
			PhysScene->WaitPhysScenes();
			Solver->WaitOnPendingTasks_External();
			PhysScene->EndFrame();
			Subsystem->FlushPendingCutResults();
			Subsystem->TickDebrisTimeDilation(StepDt);
			Subsystem->TickSmallClusterRemovals(StepDt);
		}
	}

	void CollectDynamicClusterStats(
		const FGeometryCollectionPhysicsProxy* Proxy,
		int32& OutDynamicCount,
		double& OutAverageZ,
		double& OutAverageLinearSpeed)
	{
		OutDynamicCount = 0;
		OutAverageZ = 0.0;
		OutAverageLinearSpeed = 0.0;
		if (Proxy == nullptr)
		{
			return;
		}

		TSet<const Chaos::FPBDRigidClusteredParticleHandle*> UniqueTops;
		for (const Chaos::FPBDRigidClusteredParticleHandle* P : Proxy->GetUnorderedParticles_Internal())
		{
			if (P == nullptr)
			{
				continue;
			}
			const Chaos::FPBDRigidClusteredParticleHandle* Top = P;
			while (Top->Parent() != nullptr)
			{
				Top = Top->Parent();
			}
			if (!Top->Disabled() && Top->PhysicsProxy() == Proxy && Top->IsDynamic() && !Top->IsKinematic() && !Top->IsAnchored())
			{
				UniqueTops.Add(Top);
			}
		}

		if (UniqueTops.IsEmpty())
		{
			return;
		}

		double SumZ = 0.0;
		double SumSpeed = 0.0;
		for (const Chaos::FPBDRigidClusteredParticleHandle* Top : UniqueTops)
		{
			SumZ += static_cast<double>(Top->GetX().Z);
			SumSpeed += static_cast<double>(Top->GetV().Size());
		}

		OutDynamicCount = UniqueTops.Num();
		OutAverageZ = SumZ / static_cast<double>(OutDynamicCount);
		OutAverageLinearSpeed = SumSpeed / static_cast<double>(OutDynamicCount);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosDebrisTimeDilationStateEvaluationTest,
	"ShinjukuShowdown.SukunaSlash.TimeDilation.StateEvaluation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDebrisTimeDilationStateEvaluationTest::RunTest(const FString& Parameters)
{
	FChaosDebrisTimeDilationState State;
	State.FieldId = 1;
	State.bActive = true;
	State.TargetTimeScale = 0.04f;
	State.ServerStartTime = 10.0;
	State.ServerEndTime = 18.0;
	State.PostCutDelaySeconds = 0.10f;
	State.EaseInDuration = 0.20f;
	State.EaseOutDuration = 0.0f;
	State.Origin = FVector(100.0, 200.0, 300.0);
	State.RadiusCm = 500.0f;

	// 空间范围判定
	TestTrue(TEXT("场内坐标应受慢动作影响"), State.AffectsWorldLocation(FVector(400.0, 200.0, 300.0)));
	TestFalse(TEXT("场外坐标不应受局部半径慢动作影响"), State.AffectsWorldLocation(FVector(1000.0, 200.0, 300.0)));

	// 开启瞬间虽处于 EaseIn 起点，但 IsEffectivelyActiveAtTime 应为 true（避免 Ticker 提前退出）
	TestTrue(TEXT("开启瞬间场应处于激活状态"), State.IsEffectivelyActiveAtTime(10.0));
	TestEqual(TEXT("开启瞬间 EaseIn 起点倍率应为 1.0"), State.EvaluateEffectiveScaleAtTime(10.0, -1.0), 1.0f, 1.0e-3f);
	TestEqual(TEXT("EaseIn 中点倍率应为中值"), State.EvaluateEffectiveScaleAtTime(10.1, -1.0), 0.52f, 1.0e-2f);
	TestEqual(TEXT("EaseIn 结束后应稳定在目标慢动作倍率"), State.EvaluateEffectiveScaleAtTime(12.0, -1.0), 0.04f, 1.0e-3f);

	// 慢动作期间新切出的碎块应先经历 PostCutDelay 再缓入慢动作
	TestEqual(TEXT("新切碎块在 PostCutDelay 内应保持正常滑出速度"), State.EvaluateEffectiveScaleAtTime(12.05, 12.0), 1.0f, 1.0e-3f);
	TestEqual(TEXT("新切碎块在 PostCutDelay+EaseIn 后应进入目标慢动作倍率"), State.EvaluateEffectiveScaleAtTime(12.35, 12.0), 0.04f, 1.0e-3f);

	// 到期瞬间（EaseOut = 0）恢复 1.0
	TestEqual(TEXT("自动到期后应恢复 1.0 正常流速"), State.EvaluateEffectiveScaleAtTime(18.0, -1.0), 1.0f, 1.0e-3f);
	TestFalse(TEXT("自动到期后场应退出激活状态"), State.IsEffectivelyActiveAtTime(18.0));

	// 提前手动关闭 + 缓出窗口
	State.bActive = false;
	State.ServerEndTime = 14.0;
	State.EaseOutDuration = 0.40f;
	TestTrue(TEXT("手动关闭但处于缓出期内仍应标记为活跃"), State.IsEffectivelyActiveAtTime(14.2));
	TestEqual(TEXT("缓出中点倍率应平滑过渡回 1.0"), State.EvaluateEffectiveScaleAtTime(14.2, -1.0), 0.52f, 1.0e-2f);
	TestFalse(TEXT("缓出结束后应彻底退出激活状态"), State.IsEffectivelyActiveAtTime(14.45));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosDebrisTimeDilationPhysicsHoverSlashAndReleaseTest,
	"ShinjukuShowdown.SukunaSlash.TimeDilation.PhysicsHoverSlashAndRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDebrisTimeDilationPhysicsHoverSlashAndReleaseTest::RunTest(const FString& Parameters)
{
	UGeometryCollection* PillarGC = FindTimeDilationTestPillarGC();
	if (!TestNotNull(TEXT("应存在用于时间暂停物理测试的柱体 GeometryCollection 资产"), PillarGC))
	{
		return false;
	}

	UWorld* World = CreateTimeDilationTestWorld();
	if (!TestNotNull(TEXT("应成功创建独立测试世界"), World))
	{
		return false;
	}

	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	WorldContext.SetCurrentWorld(World);
	if (AWorldSettings* WorldSettings = World->GetWorldSettings())
	{
		WorldSettings->NotifyBeginPlay();
	}
	ON_SCOPE_EXIT
	{
		DestroyTimeDilationTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};

	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = (PhysScene != nullptr) ? PhysScene->GetSolver() : nullptr;
	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	if (!TestNotNull(TEXT("应获取测试世界物理场景"), PhysScene)
		|| !TestNotNull(TEXT("应获取测试世界 Chaos 求解器"), Solver)
		|| !TestNotNull(TEXT("应获取 ChaosSlashDestructionSubsystem"), Subsystem))
	{
		return false;
	}

	SpawnTimeDilationTestFloor(World);

	UChaosDestructionProfile* TestProfile = NewObject<UChaosDestructionProfile>(GetTransientPackage());
	TestProfile->DebrisTimeSlowScale = 0.02f;
	TestProfile->DebrisTimeSlowDurationSeconds = 12.0f;
	TestProfile->DebrisTimeSlowPostCutDelaySeconds = 0.0f;
	TestProfile->DebrisTimeSlowEaseInSeconds = 0.0f;
	TestProfile->DebrisTimeSlowEaseOutSeconds = 0.0f;
	TestProfile->SmallClusterAutoRemoveDelaySeconds = 0.4f;
	TestProfile->DetachedDebrisMaxLifetimeSeconds = 5.0f;

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ASlashScarManager* ScarManager = World->SpawnActor<ASlashScarManager>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	if (!TestNotNull(TEXT("应成功生成 ASlashScarManager"), ScarManager))
	{
		return false;
	}
	ScarManager->DestructionProfile = TestProfile;

	const FTransform PillarTM(FQuat::Identity, FVector(0.0, 0.0, 500.0), FVector::OneVector);
	AChaosDestructibleActor* PillarActor = World->SpawnActorDeferred<AChaosDestructibleActor>(
		AChaosDestructibleActor::StaticClass(),
		PillarTM,
		nullptr,
		nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("应成功生成可破坏柱体 Actor"), PillarActor))
	{
		return false;
	}

	UGeometryCollectionComponent* GCComp = PillarActor->GetGeometryCollectionComponent();
	PillarActor->AnchorMode = EChaosDestructibleAnchorMode::BottomBase;
	GCComp->SetRestCollection(PillarGC, /*bApplyAssetDefaults=*/false);
	PillarActor->FinishSpawning(PillarTM);
	if (!PillarActor->HasActorBegunPlay())
	{
		PillarActor->DispatchBeginPlay();
	}

	StepTimeDilationPhysics(World, PhysScene, Solver, Subsystem, 6);

	// 1. 通过主动开关开启碎块时间暂停（模拟右键/T 键技能）
	const bool bActivated = Subsystem->ToggleDebrisTimeDilation(FVector::ZeroVector, TestProfile);
	TestTrue(TEXT("首次 Toggle 应开启时间暂停"), bActivated);
	TestTrue(TEXT("ScarManager 应记录并同步激活态时间暂停状态"), ScarManager->GetDebrisTimeDilationState().bActive);
	TestEqual(TEXT("当前碎块时间倍率应与配置一致"), Subsystem->GetCurrentDebrisTimeScale(), 0.02f, 1.0e-3f);

	// 2. 在时间暂停期间对高空柱体挥出第一刀
	FBox PillarBounds = GCComp->Bounds.GetBox();
	FWorldBoundedSlash FirstSlash;
	FirstSlash.CutOrigin = FVector(PillarBounds.GetCenter().X - 200.0, PillarBounds.GetCenter().Y, PillarBounds.GetCenter().Z);
	FirstSlash.PlaneNormal = FVector(0.0, 0.0, 1.0);
	FirstSlash.CutForward = FVector(1.0, 0.0, 0.0);
	FirstSlash.HalfWidthCm = 400.0f;
	FirstSlash.DepthCm = 600.0f;
	FirstSlash.ShearSlideSpeed = 120.0f;
	FirstSlash.SeparationSpeed = 40.0f;

	TArray<AActor*> HitActors = { PillarActor };
	TArray<FChaosSlashDirectHit> DirectHits;
	TestTrue(TEXT("慢动作期间第一刀应成功下发"), Subsystem->ApplySlashField(FirstSlash, HitActors, DirectHits, TestProfile));

	StepTimeDilationPhysics(World, PhysScene, Solver, Subsystem, 5);

	const FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy();
	int32 DynCountAfterCut1 = 0;
	double AvgZAfterCut1 = 0.0;
	double AvgSpeedAfterCut1 = 0.0;
	CollectDynamicClusterStats(Proxy, DynCountAfterCut1, AvgZAfterCut1, AvgSpeedAfterCut1);
	TestTrue(TEXT("第一刀后应分裂出至少 1 个动态悬空碎块集群"), DynCountAfterCut1 >= 1);

	// 3. 在时间暂停下推进 60 帧（1.0 秒），验证碎块几乎悬停空中且不会被自动清理倒计时误删
	StepTimeDilationPhysics(World, PhysScene, Solver, Subsystem, 60);

	int32 DynCountDuringSlow = 0;
	double AvgZDuringSlow = 0.0;
	double AvgSpeedDuringSlow = 0.0;
	CollectDynamicClusterStats(Proxy, DynCountDuringSlow, AvgZDuringSlow, AvgSpeedDuringSlow);

	const double DropDuringSlowCm = AvgZAfterCut1 - AvgZDuringSlow;
	TestTrue(
		FString::Printf(TEXT("慢动作 1 秒内碎块应悬空极慢下落（实际下落 %.1f cm，应远小于 40 cm）"), DropDuringSlowCm),
		DropDuringSlowCm < 40.0);
	TestEqual(TEXT("慢动作悬空期间碎块不应被自动清理倒计时提前删除"), Subsystem->GetAutoRemovedSmallClusterCount(), 0);

	// 4. 在慢动作悬空期间继续补第二刀，验证可以持续斩击切碎悬空碎块
	FWorldBoundedSlash SecondSlash = FirstSlash;
	SecondSlash.CutOrigin.Z += 120.0;
	SecondSlash.PlaneNormal = FVector(0.3, 0.0, 0.95).GetSafeNormal();
	TestTrue(TEXT("慢动作期间第二刀应成功下发"), Subsystem->ApplySlashField(SecondSlash, HitActors, DirectHits, TestProfile));
	StepTimeDilationPhysics(World, PhysScene, Solver, Subsystem, 10);

	int32 DynCountAfterCut2 = 0;
	double AvgZAfterCut2 = 0.0;
	double AvgSpeedAfterCut2 = 0.0;
	CollectDynamicClusterStats(Proxy, DynCountAfterCut2, AvgZAfterCut2, AvgSpeedAfterCut2);
	TestTrue(TEXT("慢动作补刀后悬空碎块应继续保持活跃并可增殖"), DynCountAfterCut2 >= DynCountDuringSlow);

	// 5. 再次 Toggle 解除时间暂停，验证所有悬空碎块瞬间恢复正常速度与重力大幅下落
	const bool bStillActive = Subsystem->ToggleDebrisTimeDilation(FVector::ZeroVector, TestProfile);
	TestFalse(TEXT("第二次 Toggle 应解除时间暂停"), bStillActive);
	TestFalse(TEXT("ScarManager 应同步解除态"), ScarManager->GetDebrisTimeDilationState().bActive);
	TestEqual(TEXT("解除后碎块时间倍率应恢复为 1.0"), Subsystem->GetCurrentDebrisTimeScale(), 1.0f, 1.0e-3f);

	StepTimeDilationPhysics(World, PhysScene, Solver, Subsystem, 60);

	int32 DynCountAfterRelease = 0;
	double AvgZAfterRelease = 0.0;
	double AvgSpeedAfterRelease = 0.0;
	CollectDynamicClusterStats(Proxy, DynCountAfterRelease, AvgZAfterRelease, AvgSpeedAfterRelease);

	const double DropAfterReleaseCm = AvgZAfterCut2 - AvgZAfterRelease;
	AddInfo(FString::Printf(
		TEXT("Diagnostics: Cut1(Dyn=%d, Z=%.1f, V=%.1f) -> Slow60(Dyn=%d, Z=%.1f, V=%.1f) -> Cut2(Dyn=%d, Z=%.1f, V=%.1f) -> Rel60(Dyn=%d, Z=%.1f, V=%.1f)"),
		DynCountAfterCut1, AvgZAfterCut1, AvgSpeedAfterCut1,
		DynCountDuringSlow, AvgZDuringSlow, AvgSpeedDuringSlow,
		DynCountAfterCut2, AvgZAfterCut2, AvgSpeedAfterCut2,
		DynCountAfterRelease, AvgZAfterRelease, AvgSpeedAfterRelease));
	TestTrue(
		FString::Printf(TEXT("解除时间暂停 1 秒后碎块应恢复满重力大幅下落（实际下落 %.1f cm，应 > 150 cm）"), DropAfterReleaseCm),
		DropAfterReleaseCm > 150.0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
