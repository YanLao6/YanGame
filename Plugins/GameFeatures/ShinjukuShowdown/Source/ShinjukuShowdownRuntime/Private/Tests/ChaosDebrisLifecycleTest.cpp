#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Chaos/CollisionFilterData.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionEngineRemoval.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "GeometryCollectionProxyData.h"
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
	UWorld* CreateDebrisLifecycleTestWorld()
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

	void DestroyDebrisLifecycleTestWorld(UWorld* World)
	{
		if (World != nullptr)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}

	UGeometryCollection* FindTestPillarGeometryCollection()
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

	AActor* SpawnStaticTestFloor(UWorld* World)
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

	void StepDebrisLifecyclePhysics(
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
			Subsystem->TickSmallClusterRemovals(StepDt);
		}
	}

	void CollectActiveClusterMetrics(
		const FGeometryCollectionPhysicsProxy* Proxy,
		int32& OutDynCount,
		int32& OutKinCount,
		float& OutMaxLinSpeed,
		float& OutMaxAngSpeed,
		float& OutMaxUpVel,
		double& OutMinDynamicZ)
	{
		OutDynCount = 0;
		OutKinCount = 0;
		OutMaxLinSpeed = 0.0f;
		OutMaxAngSpeed = 0.0f;
		OutMaxUpVel = 0.0f;
		OutMinDynamicZ = TNumericLimits<double>::Max();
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
			if (!Top->Disabled() && Top->PhysicsProxy() == Proxy)
			{
				UniqueTops.Add(Top);
			}
		}

		for (const Chaos::FPBDRigidClusteredParticleHandle* Top : UniqueTops)
		{
			if (Top->IsKinematic() || Top->IsAnchored())
			{
				++OutKinCount;
			}
			else if (Top->IsDynamic())
			{
				++OutDynCount;
				const FVector Vel(Top->GetV());
				const FVector AngVel(Top->GetW());
				OutMaxLinSpeed = FMath::Max(OutMaxLinSpeed, static_cast<float>(Vel.Size()));
				OutMaxAngSpeed = FMath::Max(OutMaxAngSpeed, static_cast<float>(AngVel.Size()));
				OutMaxUpVel = FMath::Max(OutMaxUpVel, static_cast<float>(Vel.Z));
				OutMinDynamicZ = FMath::Min(OutMinDynamicZ, static_cast<double>(Top->GetX().Z));
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashSmallClusterRemovalAndAntiLaunchTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.SmallClusterRemovalAndAntiLaunch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashSmallClusterRemovalAndAntiLaunchTest::RunTest(const FString& Parameters)
{
	UGeometryCollection* PillarGC = FindTestPillarGeometryCollection();
	TestNotNull(TEXT("应动态发现真实测试柱体 GC_PCG_TominColonnadePier"), PillarGC);
	if (PillarGC == nullptr)
	{
		return false;
	}

	UWorld* World = CreateDebrisLifecycleTestWorld();
	TestNotNull(TEXT("应成功创建小碎块清理与反飞天测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}

	FWorldContext& TestWorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	TestWorldContext.SetCurrentWorld(World);
	if (AWorldSettings* WorldSettings = World->GetWorldSettings())
	{
		WorldSettings->NotifyBeginPlay();
	}
	ON_SCOPE_EXIT
	{
		DestroyDebrisLifecycleTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};

	SpawnStaticTestFloor(World);

	UChaosDestructionProfile* TestProfile = NewObject<UChaosDestructionProfile>(GetTransientPackage());
	TestProfile->bDetachedDebrisStaticSurfaceOnly = false;
	TestProfile->bAutoRemoveSettledLargeDebris = false;
	TestProfile->SmallClusterAutoRemoveMaxChunks = 10;
	TestProfile->SmallClusterAutoRemoveDelaySeconds = 0.25f;
	TestProfile->SmallClusterFadeOutDurationSeconds = 0.25f;
	TestProfile->MaxClusterDepenetrationVelocity = 90.0f;
	TestProfile->MaxDynamicClusterLinearSpeed = 1050.0f;
	TestProfile->MaxDynamicClusterAngularSpeedRad = 4.5f;
	TestProfile->SeamSlideAssistDuration = 0.35f;

	ASlashScarManager* ScarManager = World->SpawnActor<ASlashScarManager>();
	if (ScarManager != nullptr)
	{
		ScarManager->DestructionProfile = TestProfile;
	}

	const FTransform PillarTM(FQuat::Identity, FVector::ZeroVector, FVector::OneVector);
	AChaosDestructibleActor* PillarActor = World->SpawnActorDeferred<AChaosDestructibleActor>(
		AChaosDestructibleActor::StaticClass(),
		PillarTM,
		nullptr,
		nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("应成功生成柱体测试 Actor"), PillarActor);
	if (PillarActor == nullptr)
	{
		return false;
	}

	PillarActor->AnchorMode = EChaosDestructibleAnchorMode::BottomBase;
	PillarActor->GetGeometryCollectionComponent()->SetRestCollection(PillarGC, /*bApplyAssetDefaults=*/false);
	PillarActor->FinishSpawning(PillarTM);
	if (!PillarActor->HasActorBegunPlay())
	{
		PillarActor->DispatchBeginPlay();
	}

	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = (PhysScene != nullptr) ? PhysScene->GetSolver() : nullptr;
	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("应获取 FPhysicsSolver"), Solver);
	TestNotNull(TEXT("应获取 UChaosSlashDestructionSubsystem"), Subsystem);
	if (Solver == nullptr || Subsystem == nullptr)
	{
		return false;
	}

	StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 4);

	FVector BoundsOrigin = FVector::ZeroVector;
	FVector BoundsExtent = FVector::ZeroVector;
	PillarActor->GetActorBounds(false, BoundsOrigin, BoundsExtent);

	// 按柱体真实叶碎块世界 Z 分布定位切面高度：顶刀精准切出约 6 块的小动态碎块集（<= 10），中刀切出大动态集群（> 10）
	const FGeometryCollectionPhysicsProxy* PillarProxy = PillarActor->GetGeometryCollectionComponent()->GetPhysicsProxy();
	TArray<double> LeafWorldZs;
	if (PillarProxy != nullptr)
	{
		for (const Chaos::FPBDRigidClusteredParticleHandle* P : PillarProxy->GetUnorderedParticles_Internal())
		{
			if (P != nullptr && !P->InternalCluster() && P->ClusterIds().NumChildren == 0)
			{
				const Chaos::FPBDRigidClusteredParticleHandle* Parent = P->Parent();
				const FVector WorldPos = (Parent != nullptr)
					? FVector((P->ChildToParent() * Chaos::FRigidTransform3(Parent->GetP(), Parent->GetQ())).GetTranslation())
					: FVector(P->GetP());
				LeafWorldZs.Add(WorldPos.Z);
			}
		}
	}
	LeafWorldZs.Sort();
	TestTrue(TEXT("测试柱体应包含足够多的一级叶碎块（>= 24）"), LeafWorldZs.Num() >= 24);
	if (LeafWorldZs.Num() < 24)
	{
		return false;
	}

	const double TopCutZ = 0.5 * (LeafWorldZs[LeafWorldZs.Num() - 7] + LeafWorldZs[LeafWorldZs.Num() - 6]);
	const double MidCutZ = 0.5 * (LeafWorldZs[LeafWorldZs.Num() / 2 - 1] + LeafWorldZs[LeafWorldZs.Num() / 2]);

	TArray<AActor*> Targets = { PillarActor };
	TArray<FChaosSlashDirectHit> NoHits;

	FWorldBoundedSlash TopCut;
	TopCut.CutOrigin = FVector(BoundsOrigin.X - 300.0, BoundsOrigin.Y, TopCutZ);
	TopCut.PlaneNormal = FVector::UpVector;
	TopCut.CutForward = FVector::ForwardVector;
	TopCut.HalfWidthCm = 500.0f;
	TopCut.DepthCm = 900.0f;
	TopCut.ShearSlideSpeed = 240.0f;
	TopCut.SeparationSpeed = 40.0f;

	FWorldBoundedSlash MidCut = TopCut;
	MidCut.CutOrigin = FVector(BoundsOrigin.X - 300.0, BoundsOrigin.Y, MidCutZ);

	TestTrue(TEXT("顶部切割应成功下发"), Subsystem->ApplySlashField(TopCut, Targets, NoHits, TestProfile));
	StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 3);
	TestTrue(TEXT("中段切割应成功下发"), Subsystem->ApplySlashField(MidCut, Targets, NoHits, TestProfile));
	StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 5);

	int32 InitialDynCount = 0;
	int32 InitialKinCount = 0;
	float PeakLinSpeed = 0.0f;
	float PeakAngSpeed = 0.0f;
	float PeakUpVel = 0.0f;
	double UnusedMinZ = 0.0;
	CollectActiveClusterMetrics(PillarProxy, InitialDynCount, InitialKinCount, PeakLinSpeed, PeakAngSpeed, PeakUpVel, UnusedMinZ);

	const int32 PendingBeforeExpire = Subsystem->GetPendingSmallClusterRemovalCount();
	TestTrue(TEXT("顶部切出的小碎块集应自动登记至清理队列"), PendingBeforeExpire >= 1);
	TestTrue(TEXT("双刀切割后应存在至少 2 个活跃动态碎块集群"), InitialDynCount >= 2);

	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 1);
		int32 CurDyn = 0;
		int32 CurKin = 0;
		float CurLin = 0.0f;
		float CurAng = 0.0f;
		float CurUp = 0.0f;
		CollectActiveClusterMetrics(PillarProxy, CurDyn, CurKin, CurLin, CurAng, CurUp, UnusedMinZ);
		PeakLinSpeed = FMath::Max(PeakLinSpeed, CurLin);
		PeakAngSpeed = FMath::Max(PeakAngSpeed, CurAng);
		PeakUpVel = FMath::Max(PeakUpVel, CurUp);
	}

	int32 FinalDynCount = 0;
	int32 FinalKinCount = 0;
	float FinalLin = 0.0f;
	float FinalAng = 0.0f;
	float FinalUp = 0.0f;
	CollectActiveClusterMetrics(PillarProxy, FinalDynCount, FinalKinCount, FinalLin, FinalAng, FinalUp, UnusedMinZ);

	int32 ZeroScaledDecayedLeafCount = 0;
	if (FGeometryDynamicCollection* DynCol = PillarActor->GetGeometryCollectionComponent()->GetDynamicCollection())
	{
		FGeometryCollectionDecayDynamicFacade DecayFacade(*DynCol);
		if (DecayFacade.IsValid())
		{
			const int32 NumCheck = FMath::Min(DecayFacade.GetDecayAttributeSize(), DynCol->GetNumTransforms());
			for (int32 Idx = 0; Idx < NumCheck; ++Idx)
			{
				if (DecayFacade.GetDecay(Idx) >= 1.0f && DynCol->GetTransform(Idx).GetScale3D().IsNearlyZero())
				{
					++ZeroScaledDecayedLeafCount;
				}
			}
		}
	}

	AddInfo(FString::Printf(
		TEXT("SmallClusterRemoval & AntiLaunch: Dyn=%d->%d Kin=%d AutoRemoved=%d DecayedLeaves=%d Pending=%d | PeakLin=%.1f PeakAng=%.2f PeakUpZ=%.1f"),
		InitialDynCount, FinalDynCount, FinalKinCount,
		Subsystem->GetAutoRemovedSmallClusterCount(), ZeroScaledDecayedLeafCount, Subsystem->GetPendingSmallClusterRemovalCount(),
		PeakLinSpeed, PeakAngSpeed, PeakUpVel));

	TestTrue(TEXT("超过 Delay+Fade 时长后，小于阈值的动态碎块集必须自动平滑消失并禁用物理"),
		Subsystem->GetAutoRemovedSmallClusterCount() >= 1 && FinalDynCount < InitialDynCount && ZeroScaledDecayedLeafCount >= 1);
	TestEqual(TEXT("全部待清理小碎块集完成后队列应清空并注销 Ticker"),
		Subsystem->GetPendingSmallClusterRemovalCount(), 0);
	TestTrue(TEXT("大于阈值的动态大块与锚定底座应完好保留，不被误删"),
		FinalDynCount >= 1 && FinalKinCount >= 1);
	TestTrue(TEXT("滑离窗口过期与大块互撞全过程线速度必须严格受护栏封顶（<= 1200 cm/s），禁止异常飞天"),
		PeakLinSpeed <= 1200.0f);
	TestTrue(TEXT("大块互撞全过程角速度必须严格受护栏封顶（<= 5.5 rad/s），禁止螺旋桨狂转"),
		PeakAngSpeed <= 5.5f);
	TestTrue(TEXT("大块互撞全过程不得产生异常向上弹射速度（PeakUpZ <= 260 cm/s）"),
		PeakUpVel <= 260.0f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashDetachedDebrisStaticOnlyTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.DetachedDebrisStaticOnlyAndSettledCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashDetachedDebrisStaticOnlyTest::RunTest(const FString& Parameters)
{
	UGeometryCollection* PillarGC = FindTestPillarGeometryCollection();
	TestNotNull(TEXT("应动态发现真实测试柱体 GC_PCG_TominColonnadePier"), PillarGC);
	if (PillarGC == nullptr)
	{
		return false;
	}

	UWorld* World = CreateDebrisLifecycleTestWorld();
	TestNotNull(TEXT("应成功创建静面碰撞隔离测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}

	FWorldContext& TestWorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	TestWorldContext.SetCurrentWorld(World);
	if (AWorldSettings* WorldSettings = World->GetWorldSettings())
	{
		WorldSettings->NotifyBeginPlay();
	}
	ON_SCOPE_EXIT
	{
		DestroyDebrisLifecycleTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};

	AActor* FloorActor = SpawnStaticTestFloor(World);

	UChaosDestructionProfile* TestProfile = NewObject<UChaosDestructionProfile>(GetTransientPackage());
	TestProfile->bDetachedDebrisStaticSurfaceOnly = true;
	TestProfile->bAutoRemoveSettledLargeDebris = true;
	TestProfile->SmallClusterAutoRemoveMaxChunks = 10;
	TestProfile->SmallClusterAutoRemoveDelaySeconds = 0.25f;
	TestProfile->DetachedDebrisSettledRemoveDelaySeconds = 0.25f;
	TestProfile->SmallClusterFadeOutDurationSeconds = 0.25f;
	TestProfile->DetachedDebrisMaxLifetimeSeconds = 3.5f;

	ASlashScarManager* ScarManager = World->SpawnActor<ASlashScarManager>();
	if (ScarManager != nullptr)
	{
		ScarManager->DestructionProfile = TestProfile;
	}

	const FTransform PillarTM(FQuat::Identity, FVector::ZeroVector, FVector::OneVector);
	AChaosDestructibleActor* PillarActor = World->SpawnActorDeferred<AChaosDestructibleActor>(
		AChaosDestructibleActor::StaticClass(),
		PillarTM,
		nullptr,
		nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("应成功生成柱体测试 Actor"), PillarActor);
	if (PillarActor == nullptr)
	{
		return false;
	}

	PillarActor->AnchorMode = EChaosDestructibleAnchorMode::BottomBase;
	PillarActor->GetGeometryCollectionComponent()->SetRestCollection(PillarGC, /*bApplyAssetDefaults=*/false);
	PillarActor->FinishSpawning(PillarTM);
	if (!PillarActor->HasActorBegunPlay())
	{
		PillarActor->DispatchBeginPlay();
	}

	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = (PhysScene != nullptr) ? PhysScene->GetSolver() : nullptr;
	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("应获取 FPhysicsSolver"), Solver);
	TestNotNull(TEXT("应获取 UChaosSlashDestructionSubsystem"), Subsystem);
	if (Solver == nullptr || Subsystem == nullptr)
	{
		return false;
	}

	StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 4);

	FVector BoundsOrigin = FVector::ZeroVector;
	FVector BoundsExtent = FVector::ZeroVector;
	PillarActor->GetActorBounds(false, BoundsOrigin, BoundsExtent);

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(DetachedDebrisStaticOnlyTest), false);
	if (FloorActor != nullptr)
	{
		QueryParams.AddIgnoredActor(FloorActor);
	}

	// 1. 未破坏宏观建筑必须完整阻挡角色移动（ECC_Pawn）
	FHitResult IntactPawnHit;
	const FVector IntactSweepStart(BoundsOrigin.X - BoundsExtent.X - 180.0, BoundsOrigin.Y, BoundsOrigin.Z);
	const FVector IntactSweepEnd(BoundsOrigin.X + BoundsExtent.X + 180.0, BoundsOrigin.Y, BoundsOrigin.Z);
	const bool bIntactBlocksPawn = World->SweepSingleByChannel(
		IntactPawnHit, IntactSweepStart, IntactSweepEnd, FQuat::Identity,
		ECC_Pawn, FCollisionShape::MakeSphere(30.0f), QueryParams);
	TestTrue(TEXT("未破坏的宏观建筑必须完整阻挡角色移动（ECC_Pawn）"),
		bIntactBlocksPawn && IntactPawnHit.GetActor() == PillarActor);

	// 2. 横斩柱体中段，分离出大块动态残骸（> 10 块）与锚定底座
	FWorldBoundedSlash MidCut;
	MidCut.CutOrigin = FVector(BoundsOrigin.X - 300.0, BoundsOrigin.Y, BoundsOrigin.Z);
	MidCut.PlaneNormal = FVector::UpVector;
	MidCut.CutForward = FVector::ForwardVector;
	MidCut.HalfWidthCm = 500.0f;
	MidCut.DepthCm = 900.0f;
	MidCut.ShearSlideSpeed = 300.0f;
	MidCut.SeparationSpeed = 30.0f;

	TArray<AActor*> Targets = { PillarActor };
	TArray<FChaosSlashDirectHit> NoHits;
	TestTrue(TEXT("中段横斩应成功下发"), Subsystem->ApplySlashField(MidCut, Targets, NoHits, TestProfile));
	StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 6);

	// 3. 校验 PT 与 GT 形状过滤：锚定底座保留完整碰撞，脱离自由残骸仅阻挡静态表面 + 射线且开启单向交互
	const uint64 ExpectedDebrisMask = UChaosSlashDestructionSubsystem::GetDetachedDebrisStaticOnlyBlockChannelMask();
	const uint64 PawnBit = 1ULL << static_cast<uint64>(ECC_Pawn);
	const uint64 DestructibleBit = 1ULL << static_cast<uint64>(ECC_Destructible);
	const uint64 StaticBit = 1ULL << static_cast<uint64>(ECC_WorldStatic);

	const FGeometryCollectionPhysicsProxy* Proxy = PillarActor->GetGeometryCollectionComponent()->GetPhysicsProxy();
	TestNotNull(TEXT("应存在有效 FGeometryCollectionPhysicsProxy"), Proxy);
	if (Proxy == nullptr)
	{
		return false;
	}

	bool bFoundKinematicBaseWithFullCollision = false;
	bool bFoundDynamicDebrisWithStaticOnlyFilter = false;
	bool bFoundDynamicLeafGTStaticOnlyFilter = false;
	FVector SampleDetachedLeafWorldPos = FVector::ZeroVector;
	double BestDetachedLeafZ = TNumericLimits<double>::Lowest();
	bool bHasSampleDetachedLeafPos = false;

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
		if (Top->Disabled() || Top->PhysicsProxy() != Proxy)
		{
			continue;
		}

		if (Top->IsKinematic() || Top->IsAnchored())
		{
			for (const TUniquePtr<Chaos::FPerShapeData>& Shape : Top->ShapesArray())
			{
				if (Shape != nullptr)
				{
					const uint64 BlockMask = Shape->GetShapeFilterData().GetBlockChannels();
					if ((BlockMask & PawnBit) != 0 && (BlockMask & DestructibleBit) != 0)
					{
						bFoundKinematicBaseWithFullCollision = true;
					}
				}
			}
		}
		else if (Top->IsDynamic())
		{
			for (const TUniquePtr<Chaos::FPerShapeData>& Shape : Top->ShapesArray())
			{
				if (Shape != nullptr && Top->OneWayInteraction())
				{
					const uint64 BlockMask = Shape->GetShapeFilterData().GetBlockChannels();
					if (BlockMask == ExpectedDebrisMask && (BlockMask & StaticBit) != 0 && (BlockMask & PawnBit) == 0 && (BlockMask & DestructibleBit) == 0)
					{
						bFoundDynamicDebrisWithStaticOnlyFilter = true;
					}
				}
			}

			if (!P->InternalCluster())
			{
				const int32 LeafIdx = Proxy->GetTransformGroupIndexFromHandle(P);
				if (LeafIdx != INDEX_NONE)
				{
					if (const FGeometryCollectionPhysicsProxy::FParticle* GTParticle = Proxy->GetParticleByIndex_External(LeafIdx))
					{
						for (const TUniquePtr<Chaos::FPerShapeData>& Shape : GTParticle->ShapesArray())
						{
							if (Shape != nullptr && Shape->GetShapeFilterData().GetBlockChannels() == ExpectedDebrisMask)
							{
								bFoundDynamicLeafGTStaticOnlyFilter = true;
								const FVector LeafPos(GTParticle->GetX());
								if (LeafPos.Z > BestDetachedLeafZ)
								{
									BestDetachedLeafZ = LeafPos.Z;
									SampleDetachedLeafWorldPos = LeafPos;
									bHasSampleDetachedLeafPos = true;
								}
							}
						}
					}
				}
			}
		}
	}

	TestTrue(TEXT("未脱离的锚定底座必须保留对 Pawn/Destructible 的完整物理碰撞"), bFoundKinematicBaseWithFullCollision);
	TestTrue(TEXT("脱离的自由残骸在物理线程必须切换为仅阻挡静态表面 + 射线且开启单向交互"), bFoundDynamicDebrisWithStaticOnlyFilter);
	TestTrue(TEXT("脱离的自由残骸在 GameThread 场景查询中也必须切换为仅阻挡静态表面 + 射线"), bFoundDynamicLeafGTStaticOnlyFilter);

	// 4. 场景查询实测：锚定底座继续阻挡角色，穿过上方脱离残骸（顶部叶位置，避开底座切面凸齿）的角色 Sweep 无阻挡且 Visibility 射线仍可命中
	FHitResult BasePawnHit;
	const double BaseTestZ = BoundsOrigin.Z - BoundsExtent.Z * 0.55;
	const bool bBaseStillBlocksPawn = World->SweepSingleByChannel(
		BasePawnHit,
		FVector(BoundsOrigin.X - BoundsExtent.X - 180.0, BoundsOrigin.Y, BaseTestZ),
		FVector(BoundsOrigin.X + BoundsExtent.X + 180.0, BoundsOrigin.Y, BaseTestZ),
		FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(30.0f), QueryParams);
	TestTrue(TEXT("切割后的锚定底座必须继续完整阻挡角色移动"), bBaseStillBlocksPawn && BasePawnHit.GetActor() == PillarActor);

	if (bHasSampleDetachedLeafPos)
	{
		FHitResult DebrisPawnHit;
		const FVector DebrisSweepStart(SampleDetachedLeafWorldPos.X - 250.0, SampleDetachedLeafWorldPos.Y, SampleDetachedLeafWorldPos.Z);
		const FVector DebrisSweepEnd(SampleDetachedLeafWorldPos.X + 250.0, SampleDetachedLeafWorldPos.Y, SampleDetachedLeafWorldPos.Z);
		const bool bDebrisBlocksPawn = World->SweepSingleByChannel(
			DebrisPawnHit, DebrisSweepStart, DebrisSweepEnd, FQuat::Identity,
			ECC_Pawn, FCollisionShape::MakeSphere(25.0f), QueryParams);
		if (bDebrisBlocksPawn)
		{
			const FGeometryCollectionPhysicsProxy::FParticle* RootGT = Proxy->GetInitialRootParticle_External();
			AddInfo(FString::Printf(
				TEXT("DebrisPawnHit diagnostic: Item=%d Impact=(%.1f,%.1f,%.1f) Sample=(%.1f,%.1f,%.1f) BoundsZ=(%.1f +/- %.1f) RootGTDisabled=%d"),
				DebrisPawnHit.Item,
				DebrisPawnHit.ImpactPoint.X, DebrisPawnHit.ImpactPoint.Y, DebrisPawnHit.ImpactPoint.Z,
				SampleDetachedLeafWorldPos.X, SampleDetachedLeafWorldPos.Y, SampleDetachedLeafWorldPos.Z,
				BoundsOrigin.Z, BoundsExtent.Z,
				(RootGT != nullptr && RootGT->Disabled()) ? 1 : 0));
		}
		TestFalse(TEXT("脱离的自由残骸不得阻挡角色移动 Sweep（ECC_Pawn）"), bDebrisBlocksPawn);

		FHitResult DebrisVisHit;
		const bool bDebrisHitByVisibility = World->LineTraceSingleByChannel(
			DebrisVisHit, DebrisSweepStart, DebrisSweepEnd, ECC_Visibility, QueryParams);
		TestTrue(TEXT("脱离的自由残骸仍应被 Visibility 斩击射线命中以支持补刀"),
			bDebrisHitByVisibility && DebrisVisHit.GetActor() == PillarActor);
	}
	else
	{
		AddError(TEXT("未能采样到位于切面上方的脱离残骸叶坐标以执行角色 Sweep 校验"));
	}

	// 5. 推进物理直至大块自由残骸落到静态地面停稳并完成自动快速平滑清理，同时确认确实下坠到地面而非空中误清理
	double MinActiveDynamicZ = TNumericLimits<double>::Max();
	int32 FinalDynCount = 0;
	int32 FinalKinCount = 0;
	int32 CleanupFrame = 0;

	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		StepDebrisLifecyclePhysics(World, PhysScene, Solver, Subsystem, 1);

		float UnusedLin = 0.0f;
		float UnusedAng = 0.0f;
		float UnusedUp = 0.0f;
		double CurMinZ = TNumericLimits<double>::Max();
		CollectActiveClusterMetrics(Proxy, FinalDynCount, FinalKinCount, UnusedLin, UnusedAng, UnusedUp, CurMinZ);
		if (FinalDynCount > 0)
		{
			MinActiveDynamicZ = FMath::Min(MinActiveDynamicZ, CurMinZ);
		}

		if (FinalDynCount == 0 && Subsystem->GetPendingDetachedDebrisRemovalCount() == 0)
		{
			CleanupFrame = Frame + 1;
			break;
		}
	}

	AddInfo(FString::Printf(
		TEXT("DetachedDebrisStaticOnly & SettledCleanup: FinalDyn=%d FinalKin=%d AutoRemoved=%d Pending=%d CleanupFrame=%d MinActiveZ=%.1f BoundsZ=(%.1f +/- %.1f)"),
		FinalDynCount, FinalKinCount, Subsystem->GetAutoRemovedSmallClusterCount(),
		Subsystem->GetPendingDetachedDebrisRemovalCount(), CleanupFrame, MinActiveDynamicZ, BoundsOrigin.Z, BoundsExtent.Z));

	TestTrue(TEXT("脱离的自由残骸必须被静态地面承托，不得穿透静态地面无限下坠（MinActiveZ > -150 cm）"),
		MinActiveDynamicZ > -150.0);
	TestTrue(TEXT("脱离的自由残骸应实际下落至切面以下再停稳清理，不得在空中刚切开就被误判停稳"),
		MinActiveDynamicZ < BoundsOrigin.Z);
	TestEqual(TEXT("大块自由残骸落到静态表面停稳后必须自动快速平滑消失并禁用全部动态物理体"), FinalDynCount, 0);
	TestEqual(TEXT("未破坏的锚定底座必须完好保留"), FinalKinCount, 1);
	TestEqual(TEXT("所有自由残骸清理完毕后队列应归零并注销 Ticker"), Subsystem->GetPendingDetachedDebrisRemovalCount(), 0);
	TestTrue(TEXT("累计自动清理计数应至少为 1"), Subsystem->GetAutoRemovedSmallClusterCount() >= 1);

	return true;
}

#endif
