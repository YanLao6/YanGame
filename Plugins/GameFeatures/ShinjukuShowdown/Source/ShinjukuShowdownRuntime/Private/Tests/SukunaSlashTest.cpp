#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/BoxComponent.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "RewindData.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosDistanceFieldProxyComponent.h"
#include "SukunaSlash/ChaosDistanceFieldProxyDataAsset.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"
#include "SukunaSlash/SlashScarManager.h"
#include "SukunaSlash/SukunaSlashTypes.h"

namespace
{
	UWorld* CreateChaosSlashTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes = true;
		IVS.bCreatePhysicsScene = true;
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

	void DestroyChaosSlashTestWorld(UWorld* World)
	{
		if (World != nullptr)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashChaosOrientedBoxTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ChaosOrientedBoxGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashChaosOrientedBoxTest::RunTest(const FString& Parameters)
{
	// 验证 UBoxFalloff 100cm 基准缩放、正交朝向与窄缝厚度换算
	FWorldBoundedSlash Slash;
	Slash.CutOrigin = FVector(1000.0, 200.0, 500.0);
	Slash.PlaneNormal = FVector(0.0, -0.5, 0.8660254).GetSafeNormal();
	Slash.CutForward = FVector::ForwardVector;
	Slash.HalfWidthCm = 600.0f;  // 全宽 1200cm
	Slash.DepthCm = 800.0f;      // 含 28cm 后退余量 -> 828cm

	FTransform BoxTM = FTransform::Identity;
	FVector HalfExtents = FVector::ZeroVector;
	const bool bOk = UChaosSlashDestructionSubsystem::ComputeOrientedSlashBoxTransform(Slash, /*BladeThicknessCm=*/50.0f, BoxTM, HalfExtents);
	TestTrue(TEXT("合法有界斩击应成功换算定向盒变换"), bOk);

	TestTrue(TEXT("宽度半长应等于 HalfWidthCm"), FMath::IsNearlyEqual(HalfExtents.Y, 600.0, 0.5));
	TestTrue(TEXT("厚度半长应等于 BladeThicknessCm * 0.5"), FMath::IsNearlyEqual(HalfExtents.Z, 25.0, 0.5));
	TestTrue(TEXT("UBoxFalloff Scale.Y 应按 100cm 基准缩放为 12.0"), FMath::IsNearlyEqual(BoxTM.GetScale3D().Y, 12.0, 0.01));
	TestTrue(TEXT("UBoxFalloff Scale.Z 应按 100cm 基准缩放为 0.50"), FMath::IsNearlyEqual(BoxTM.GetScale3D().Z, 0.50, 0.01));

	// 验证局部 Z 轴与切面法线对齐、局部 X 轴与推进方向对齐
	const FVector BoxLocalX = BoxTM.GetRotation().GetAxisX();
	const FVector BoxLocalZ = BoxTM.GetRotation().GetAxisZ();
	TestTrue(TEXT("定向盒局部 X 轴应与 CutForward 一致"), BoxLocalX.Equals(FVector::ForwardVector, 1e-3));
	TestTrue(TEXT("定向盒局部 Z 轴应与 PlaneNormal 一致"), BoxLocalZ.Equals(Slash.PlaneNormal, 1e-3));

	// 退化零法线应返回失败
	FWorldBoundedSlash InvalidSlash = Slash;
	InvalidSlash.PlaneNormal = FVector::ZeroVector;
	TestFalse(TEXT("零法线斩击必须被拒绝"),
		UChaosSlashDestructionSubsystem::ComputeOrientedSlashBoxTransform(InvalidSlash, 50.0f, BoxTM, HalfExtents));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashChaosFieldAndSkyscraperGateTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ChaosFieldAndSkyscraperGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashChaosFieldAndSkyscraperGateTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建 Chaos 自动化测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroyChaosSlashTestWorld(World);
	};

	UChaosDestructionProfile* Profile = NewObject<UChaosDestructionProfile>(World);
	Profile->DefaultBladeThicknessCm = 55.0f;
	Profile->MinExternalStrain = 2500.0f;
	Profile->MaxExternalStrain = 12000.0f;
	TestTrue(TEXT("蓄力 0 应返回 MinExternalStrain"), FMath::IsNearlyEqual(Profile->EvaluateExternalStrain(0.0f), 2500.0f, 1.0f));
	TestTrue(TEXT("蓄力 1 应返回 MaxExternalStrain"), FMath::IsNearlyEqual(Profile->EvaluateExternalStrain(1.0f), 12000.0f, 1.0f));

	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("World 应存在 UChaosSlashDestructionSubsystem"), Subsystem);
	if (Subsystem == nullptr)
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// 构造一栋由底座 + 下层 + 上层组成的摩天楼测试编组
	AChaosDestructibleActor* BaseSection = World->SpawnActor<AChaosDestructibleActor>(FVector(0.0, 0.0, 0.0), FRotator::ZeroRotator, SpawnParams);
	AChaosDestructibleActor* LowerFloor = World->SpawnActor<AChaosDestructibleActor>(FVector(0.0, 0.0, 600.0), FRotator::ZeroRotator, SpawnParams);
	AChaosDestructibleActor* UpperFloor = World->SpawnActor<AChaosDestructibleActor>(FVector(0.0, 0.0, 1400.0), FRotator::ZeroRotator, SpawnParams);
	TestNotNull(TEXT("应成功生成摩天楼底座 Actor"), BaseSection);
	TestNotNull(TEXT("应成功生成摩天楼下层 Actor"), LowerFloor);
	TestNotNull(TEXT("应成功生成摩天楼上层 Actor"), UpperFloor);
	if (BaseSection == nullptr || LowerFloor == nullptr || UpperFloor == nullptr)
	{
		return false;
	}

	const FName BuildingId(TEXT("B1_TestTower"));
	BaseSection->AnchorMode = EChaosDestructibleAnchorMode::BottomBase;
	BaseSection->SkyscraperBuildingId = BuildingId;

	LowerFloor->AnchorMode = EChaosDestructibleAnchorMode::SkyscraperFloorBand;
	LowerFloor->SkyscraperBuildingId = BuildingId;

	UpperFloor->AnchorMode = EChaosDestructibleAnchorMode::SkyscraperFloorBand;
	UpperFloor->SkyscraperBuildingId = BuildingId;

	// 验证初始网络休眠与碰撞通道默认配置
	TestEqual(TEXT("常驻 Chaos Actor 默认应处于 DORM_Initial 休眠态以节省带宽"), LowerFloor->NetDormancy, ENetDormancy::DORM_Initial);
	TestEqual(TEXT("GeometryCollectionComponent 应使用 ECC_Destructible 通道"),
		LowerFloor->GetGeometryCollectionComponent()->GetCollisionObjectType(), ECC_Destructible);
	TestFalse(TEXT("默认应关闭碰撞自损以防玩家碰碎建筑"),
		LowerFloor->GetGeometryCollectionComponent()->bEnableDamageFromCollision);

	// 校验锚定盒求解策略（使用瞬态局部盒直接测试不同模式的锚定数量与边界）
	UGeometryCollection* DummyCollection = NewObject<UGeometryCollection>(World);
	BaseSection->GetGeometryCollectionComponent()->SetRestCollection(DummyCollection);
	LowerFloor->GetGeometryCollectionComponent()->SetRestCollection(DummyCollection);
	UpperFloor->GetGeometryCollectionComponent()->SetRestCollection(DummyCollection);

	// 1. 普通斩击（bCanCollapseSkyscrapers = false）命中下层：下发窄盒物理场，且绝不解锁摩天楼任何楼层锚定
	FWorldBoundedSlash StandardSlash;
	StandardSlash.CutOrigin = FVector(-500.0, 0.0, 600.0);
	StandardSlash.PlaneNormal = FVector::UpVector;
	StandardSlash.CutForward = FVector::ForwardVector;
	StandardSlash.HalfWidthCm = 800.0f;
	StandardSlash.DepthCm = 600.0f;
	StandardSlash.ChargeAlpha = 1.0f;
	StandardSlash.bCanCollapseSkyscrapers = false;

	TArray<AActor*> HitActors = { LowerFloor };
	TArray<FChaosSlashDirectHit> DirectHits;
	const bool bStandardDispatched = Subsystem->ApplySlashField(StandardSlash, HitActors, DirectHits, Profile);
	TestTrue(TEXT("普通斩击应成功下发 Chaos 定向薄盒场"), bStandardDispatched);
	TestEqual(TEXT("累计下发计数应为 1"), Subsystem->GetDispatchedSlashFieldCount(), 1);
	TestTrue(TEXT("普通斩击的窄盒厚度应保持 Profile 默认窄缝厚度"),
		FMath::IsNearlyEqual(Subsystem->GetLastDispatchedBoxTransform().GetScale3D().Z, 0.55, 0.01));

	// 2. 特殊断楼斩击（bCanCollapseSkyscrapers = true）：放大场厚度并下发，底座仍受保护
	FWorldBoundedSlash CollapseSlash = StandardSlash;
	CollapseSlash.bCanCollapseSkyscrapers = true;
	const bool bCollapseDispatched = Subsystem->ApplySlashField(CollapseSlash, HitActors, DirectHits, Profile);
	TestTrue(TEXT("特殊断楼斩击应成功下发 Chaos 场"), bCollapseDispatched);
	TestEqual(TEXT("累计下发计数应为 2"), Subsystem->GetDispatchedSlashFieldCount(), 2);
	TestTrue(TEXT("特殊断楼斩击的场厚度应按 SkyscraperCollapseThicknessMultiplier 放大"),
		FMath::IsNearlyEqual(Subsystem->GetLastDispatchedBoxTransform().GetScale3D().Z, 0.55 * 3.0, 0.02));

	// 3. 验证 ISliceableTargetInterface 兼容伏魔御厨子领域展开调用路径
	ISliceableTargetInterface* SliceableInterface = Cast<ISliceableTargetInterface>(LowerFloor);
	TestNotNull(TEXT("AChaosDestructibleActor 必须实现 ISliceableTargetInterface"), SliceableInterface);
	if (SliceableInterface != nullptr)
	{
		TestTrue(TEXT("绑定有效 RestCollection 的 Actor 应返回 CanBeSliced() == true"), SliceableInterface->CanBeSliced());
		TestTrue(TEXT("通过 ISliceableTargetInterface 提交斩击应转发至 Chaos 子系统"), SliceableInterface->TrySubmitWorldSlice(StandardSlash));
		TestEqual(TEXT("接口转发后累计下发计数应为 3"), Subsystem->GetDispatchedSlashFieldCount(), 3);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashScarManagerPoolAndAxisTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.SlashScarManagerPoolAndAxis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashScarManagerPoolAndAxisTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建斩痕管理器测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroyChaosSlashTestWorld(World);
	};

	UChaosDestructionProfile* Profile = NewObject<UChaosDestructionProfile>(World);
	Profile->MaxActiveSlashScars = 4;
	Profile->DefaultScarWidthCm = 46.0f;
	Profile->DefaultScarProjectionDepthCm = 90.0f;

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASlashScarManager* Manager = World->SpawnActor<ASlashScarManager>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	TestNotNull(TEXT("应成功生成 ASlashScarManager"), Manager);
	if (Manager == nullptr)
	{
		return false;
	}

	Manager->DestructionProfile = Profile;
	TestEqual(TEXT("FindInWorld 应定位唯一斩痕管理器"), ASlashScarManager::FindInWorld(World), Manager);

	for (int32 Idx = 0; Idx < 7; ++Idx)
	{
		Manager->RecordSurfaceScar(
			FVector(Idx * 100.0, 0.0, 0.0),
			FVector::UpVector,
			FVector::ForwardVector,
			600.0f,
			46.0f);
	}

	TestEqual(TEXT("池化斩痕 Decal 数量必须被压制在 MaxActiveSlashScars 以内"), Manager->GetActiveSlashScarCount(), 4);
	TestEqual(TEXT("日志记录总数应准确记录全部 7 条事件"), Manager->GetRecordedScarEventCount(), 7);

	// 验证 UE6 ProjectedDecal 的 ZYX 映射：局部 X = 深度，局部 Y = 半宽，局部 Z = 半长且对齐 SlashAxis
	const UDecalComponent* RecentDecal = Manager->GetMostRecentScarDecal();
	TestNotNull(TEXT("应保留最近生成的斩痕 Decal 组件"), RecentDecal);
	if (RecentDecal != nullptr)
	{
		TestTrue(TEXT("DecalSize.X 应等于投射深度一半 (45cm)"), FMath::IsNearlyEqual(RecentDecal->DecalSize.X, 45.0, 0.5));
		TestTrue(TEXT("DecalSize.Y 应等于斩痕半宽 (23cm)"), FMath::IsNearlyEqual(RecentDecal->DecalSize.Y, 23.0, 0.5));
		TestTrue(TEXT("DecalSize.Z 应等于斩痕半长 (300cm)"), FMath::IsNearlyEqual(RecentDecal->DecalSize.Z, 300.0, 0.5));

		const FVector DecalLocalZ = RecentDecal->GetComponentQuat().GetAxisZ();
		TestTrue(TEXT("Decal 局部 Z 轴（UV.x）必须与 SlashAxis 对齐"), DecalLocalZ.Equals(FVector::ForwardVector, 1e-2));
	}

	return true;
}

namespace
{
	class FChaosResimRegressionCallback final : public Chaos::IRewindCallback
	{
	public:
		Chaos::FPBDRigidsSolver* TargetSolver = nullptr;
		int32 TriggerStep = INDEX_NONE;
		int32 RewindTargetFrame = INDEX_NONE;
		bool bTriggered = false;
		int32 ResimStepCount = 0;

		virtual int32 TriggerRewindIfNeeded_Internal(int32 LatestStepCompleted) override
		{
			if (!bTriggered && TriggerStep != INDEX_NONE && RewindTargetFrame != INDEX_NONE && LatestStepCompleted >= TriggerStep)
			{
				bTriggered = true;
				if (TargetSolver != nullptr && TargetSolver->GetEvolution() != nullptr)
				{
					// 模拟多岛在重模拟期间均进入 NeedsResim=true 路径，确保 ActiveGroups >= 4 触发并行约束组求解
					for (auto& Particle : TargetSolver->GetParticles().GetNonDisabledDynamicView())
					{
						TargetSolver->GetRewindData()->RequestResimulation(RewindTargetFrame, Particle.Handle());
					}
				}
				return RewindTargetFrame;
			}
			return INDEX_NONE;
		}

		int32 MaxObservedStaleSolverBodyIndexCount = 0;
		int32 MaxObservedZeroInvMDynamicCount = 0;

		virtual void PreResimStep_Internal(int32 PhysicsStep, bool bFirst) override
		{
			++ResimStepCount;
			if (TargetSolver != nullptr)
			{
				int32 StaleBodyIdxCount = 0;
				int32 ZeroInvMDynamicCount = 0;
				for (const auto& P : TargetSolver->GetParticles().GetNonDisabledClusteredView())
				{
					if (P.SolverBodyIndex() != INDEX_NONE)
					{
						++StaleBodyIdxCount;
					}
					if (P.IsDynamic() && !P.IsSleeping() && P.InvM() <= FLT_MIN)
					{
						++ZeroInvMDynamicCount;
					}
				}
				MaxObservedStaleSolverBodyIndexCount = FMath::Max(MaxObservedStaleSolverBodyIndexCount, StaleBodyIdxCount);
				MaxObservedZeroInvMDynamicCount = FMath::Max(MaxObservedZeroInvMDynamicCount, ZeroInvMDynamicCount);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashChaosResimSafetyTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ChaosResimSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashChaosResimSafetyTest::RunTest(const FString& Parameters)
{
	// 通过 AssetRegistry 按类动态发现项目内真实 GeometryCollection 资产，避免硬编码路径
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	TArray<FAssetData> CollectionAssets;
	AssetRegistryModule.Get().GetAssetsByClass(UGeometryCollection::StaticClass()->GetClassPathName(), CollectionAssets, /*bSearchSubClasses=*/false);

	TArray<UGeometryCollection*> LoadedCollections;
	for (const FAssetData& AssetData : CollectionAssets)
	{
		if (AssetData.PackagePath.ToString().Contains(TEXT("ShinjukuShowdown")))
		{
			if (UGeometryCollection* LoadedGC = Cast<UGeometryCollection>(AssetData.GetAsset()))
			{
				LoadedCollections.Add(LoadedGC);
			}
		}
	}

	TestTrue(TEXT("应至少发现 1 个 ShinjukuShowdown 下的真实 GeometryCollection 资产"), LoadedCollections.Num() > 0);
	if (LoadedCollections.IsEmpty())
	{
		return false;
	}

	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建物理回滚测试世界"), World);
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
		DestroyChaosSlashTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};

	FPhysScene* PhysScene = World->GetPhysicsScene();
	TestNotNull(TEXT("测试世界应具备 Chaos 物理场景"), PhysScene);
	if (PhysScene == nullptr)
	{
		return false;
	}

	Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver();
	TestNotNull(TEXT("Chaos 物理场景应具备有效的 FPhysicsSolver"), Solver);
	if (Solver == nullptr)
	{
		return false;
	}

	TUniquePtr<FChaosResimRegressionCallback> Callback = MakeUnique<FChaosResimRegressionCallback>();
	FChaosResimRegressionCallback* RawCallback = Callback.Get();
	RawCallback->TargetSolver = Solver;
	Solver->EnableRewindCapture(64, /*InUseCollisionResimCache=*/false, MoveTemp(Callback));

	// 分成 8 个相隔 500m 的独立物理岛群，确保形成 ActiveGroups >= 4 触发多线程并行求解
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	constexpr int32 NumClusters = 8;
	for (int32 ClusterIdx = 0; ClusterIdx < NumClusters; ++ClusterIdx)
	{
		const FVector ClusterBase(ClusterIdx * 50000.0, 0.0, 0.0);
		AActor* FloorActor = World->SpawnActor<AActor>(ClusterBase + FVector(0.0, 0.0, -50.0), FRotator::ZeroRotator, SpawnParams);
		if (FloorActor != nullptr)
		{
			UBoxComponent* FloorBox = NewObject<UBoxComponent>(FloorActor);
			FloorBox->InitBoxExtent(FVector(5000.0, 5000.0, 50.0));
			FloorBox->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			FloorBox->SetMobility(EComponentMobility::Static);
			FloorActor->SetRootComponent(FloorBox);
			FloorBox->RegisterComponent();
		}
	}

	auto StepPhysics = [World, PhysScene, Solver](int32 NumSteps)
	{
		constexpr float StepDt = 0.02f;
		for (int32 StepIdx = 0; StepIdx < NumSteps; ++StepIdx)
		{
			World->Tick(LEVELTICK_All, StepDt);
			Solver->AdvanceAndDispatch_External(StepDt);
			PhysScene->WaitPhysScenes();
			Solver->WaitOnPendingTasks_External();
		}
	};

	// 先步进 4 帧使 RewindCapture 稳定记录基线帧，再分 8 簇流式生成全部真实 GC 资产
	StepPhysics(4);
	const int32 SpawnStartFrame = Solver->GetCurrentFrame();

	TArray<AChaosDestructibleActor*> SpawnedActors;
	for (int32 Idx = 0; Idx < LoadedCollections.Num(); ++Idx)
	{
		const int32 ClusterIdx = Idx % NumClusters;
		const int32 LocalIdx = Idx / NumClusters;
		const FVector ClusterBase(ClusterIdx * 50000.0, 0.0, 0.0);
		const FTransform SpawnTM(ClusterBase + FVector((LocalIdx % 4) * 60.0, (LocalIdx / 4) * 60.0, 5.0));

		AChaosDestructibleActor* Actor = World->SpawnActorDeferred<AChaosDestructibleActor>(
			AChaosDestructibleActor::StaticClass(),
			SpawnTM,
			nullptr,
			nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Actor != nullptr)
		{
			Actor->AnchorMode = (Idx % 3 == 0)
				? EChaosDestructibleAnchorMode::PerimeterFrame
				: ((Idx % 3 == 1) ? EChaosDestructibleAnchorMode::BottomBase : EChaosDestructibleAnchorMode::None);
			UGeometryCollectionComponent* GCComp = Actor->GetGeometryCollectionComponent();
			if (Idx == 0)
			{
				TestEqual(TEXT("AChaosDestructibleActor 默认应以休眠态初始化以规避入场大批量碰撞求解"),
					GCComp->ObjectType, EObjectStateTypeEnum::Chaos_Object_Sleeping);
				TestFalse(TEXT("AChaosDestructibleActor 默认不应勾选 bStartAwake"), GCComp->BodyInstance.bStartAwake);
			}
			// 混合覆盖默认休眠态与显式唤醒动态态同帧锚定，双重验证 RewindData 在 Dynamic/Sleeping -> Kinematic 时的 InvM 一致性
			if (Idx % 2 == 0)
			{
				GCComp->ObjectType = EObjectStateTypeEnum::Chaos_Object_Dynamic;
				GCComp->BodyInstance.bStartAwake = true;
			}
			GCComp->SetRestCollection(LoadedCollections[Idx]);
			Actor->FinishSpawning(SpawnTM);
			if (Idx % 2 == 0)
			{
				GCComp->ObjectType = EObjectStateTypeEnum::Chaos_Object_Dynamic;
				GCComp->BodyInstance.bStartAwake = true;
			}
			GCComp->RecreatePhysicsState();
			Actor->ApplyStructuralAnchors();
			SpawnedActors.Add(Actor);
		}
	}

	TestEqual(TEXT("应成功生成全部 ShinjukuShowdown GC 资产的测试 Actor"), SpawnedActors.Num(), LoadedCollections.Num());

	// 前向模拟 4 帧后，精准回滚至新流送锚定 Actor 的初始化物理帧（InitializedOnStep = SpawnStartFrame），
	// 覆盖 bFirst=true 与 bFirst=false 的多步重模拟，验证无零倒数质量动态体与残留 SolverBodyIndex
	StepPhysics(4);

	RawCallback->RewindTargetFrame = FMath::Max(1, SpawnStartFrame);
	RawCallback->TriggerStep = Solver->GetCurrentFrame();

	StepPhysics(6);
	TestTrue(TEXT("物理回滚回调应在重模拟窗口内被触发"), RawCallback->bTriggered);
	TestTrue(TEXT("回滚重模拟应覆盖至少 2 个连续物理步（含 bFirst=true 与 bFirst=false）"), RawCallback->ResimStepCount >= 2);
	TestEqual(TEXT("重模拟期间不应出现 InvM=0 的唤醒动态集群粒子"), RawCallback->MaxObservedZeroInvMDynamicCount, 0);
	TestEqual(TEXT("重模拟期间不应出现跨步残留的 SolverBodyIndex"), RawCallback->MaxObservedStaleSolverBodyIndexCount, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashConnectionCrossGeometryTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ConnectionCrossBoundedSlash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashConnectionCrossGeometryTest::RunTest(const FString& Parameters)
{
	FWorldBoundedSlash Slash;
	Slash.CutOrigin = FVector(1000.0, 0.0, 300.0);
	Slash.PlaneNormal = FVector::UpVector;
	Slash.CutForward = FVector::ForwardVector;
	Slash.HalfWidthCm = 150.0f;
	Slash.DepthCm = 200.0f;

	FTransform BoxTM = FTransform::Identity;
	FVector HalfExtents = FVector::ZeroVector;
	TestTrue(TEXT("有界斩击应成功换算定向盒"),
		UChaosSlashDestructionSubsystem::ComputeOrientedSlashBoxTransform(Slash, 40.0f, BoxTM, HalfExtents));

	const FTransform SlashInvTM = FTransform(BoxTM.GetRotation(), BoxTM.GetLocation()).Inverse();
	constexpr double EdgePaddingCm = 10.0;

	// 1. 端点分处切面上下两侧且交点落入刀面窗口内 -> 应断开
	TestTrue(TEXT("跨切面且位于刀面窗口内的连接边必须判定为断开"),
		UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
			SlashInvTM, HalfExtents, EdgePaddingCm,
			FVector(1080.0, 40.0, 260.0), FVector(1080.0, 40.0, 340.0)));

	// 2. 两端点都在切面上侧 -> 绝不断开（保持半块内部完整）
	TestFalse(TEXT("位于切面同侧上方的连接边禁止断开"),
		UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
			SlashInvTM, HalfExtents, EdgePaddingCm,
			FVector(1080.0, 40.0, 310.0), FVector(1080.0, 40.0, 390.0)));

	// 3. 两端点都在切面下侧 -> 绝不断开
	TestFalse(TEXT("位于切面同侧下方的连接边禁止断开"),
		UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
			SlashInvTM, HalfExtents, EdgePaddingCm,
			FVector(1080.0, 40.0, 120.0), FVector(1080.0, 40.0, 290.0)));

	// 4. 跨切面但横向超出 HalfWidth + Padding -> 不应断开
	TestFalse(TEXT("超出刀面横向半宽的跨面连接边禁止断开"),
		UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
			SlashInvTM, HalfExtents, EdgePaddingCm,
			FVector(1080.0, 220.0, 260.0), FVector(1080.0, 220.0, 340.0)));

	// 5. 跨切面但深度超出 DepthCm + Padding -> 不应断开（未切穿后方保持连通）
	TestFalse(TEXT("超出刀面穿透深度的跨面连接边禁止断开"),
		UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
			SlashInvTM, HalfExtents, EdgePaddingCm,
			FVector(1260.0, 0.0, 260.0), FVector(1260.0, 0.0, 340.0)));

	// 6. 验证边对打包/解包顺序无关且无损还原
	const uint32 PackedAB = FChaosConnectionCutRecord::PackEdgePair(17, 5);
	const uint32 PackedBA = FChaosConnectionCutRecord::PackEdgePair(5, 17);
	TestEqual(TEXT("无向边对打包应规范化为相同键值"), PackedAB, PackedBA);
	int32 UnpackedA = INDEX_NONE;
	int32 UnpackedB = INDEX_NONE;
	FChaosConnectionCutRecord::UnpackEdgePair(PackedAB, UnpackedA, UnpackedB);
	TestEqual(TEXT("解包较小索引应为 5"), UnpackedA, 5);
	TestEqual(TEXT("解包较大索引应为 17"), UnpackedB, 17);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashFilterIsolatedSliversTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.FilterIsolatedBoundarySlivers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashFilterIsolatedSliversTest::RunTest(const FString& Parameters)
{
	auto Pack = [](const int32 A, const int32 B) -> uint32
	{
		return FChaosConnectionCutRecord::PackEdgePair(A, B);
	};

	// 场景 1：两主岛 {0,1,2}（锚定）与 {3,4,5}（动态）+ 1 个无同侧邻居的孤立非锚定凸粒 {6}（候选边 (6,2)）
	{
		const TArray<TPair<int32, int32>> AllEdges = {
			{0, 1}, {1, 2},
			{3, 4}, {4, 5},
			{2, 3}, {1, 4},
			{6, 2}
		};
		TBitArray<> Anchored(false, 7);
		Anchored[0] = true;
		const TSet<uint32> CandidateCuts = { Pack(2, 3), Pack(1, 4), Pack(6, 2) };

		TSet<uint32> FinalCuts;
		UChaosSlashDestructionSubsystem::FilterIsolatedBoundarySlivers(7, AllEdges, Anchored, CandidateCuts, FinalCuts);

		TestFalse(TEXT("孤立非锚定凸粒到所属主岛的边 (6,2) 应被还原以归并入主岛"), FinalCuts.Contains(Pack(6, 2)));
		TestTrue(TEXT("主切面边 (2,3) 必须保持断开"), FinalCuts.Contains(Pack(2, 3)));
		TestTrue(TEXT("主切面边 (1,4) 必须保持断开"), FinalCuts.Contains(Pack(1, 4)));
		TestEqual(TEXT("最终断边数应仅包含主切面的 2 条边"), FinalCuts.Num(), 2);
	}

	// 场景 2：切完仅产生 2 个连通岛（如切掉 1 块顶部尖角或 2 块细杆）-> 不误归并
	{
		const TArray<TPair<int32, int32>> AllEdges = {
			{0, 1}, {1, 2}, {2, 3}
		};
		TBitArray<> Anchored(false, 4);
		Anchored[0] = true;
		const TSet<uint32> CandidateCuts = { Pack(2, 3) };

		TSet<uint32> FinalCuts;
		UChaosSlashDestructionSubsystem::FilterIsolatedBoundarySlivers(4, AllEdges, Anchored, CandidateCuts, FinalCuts);

		TestTrue(TEXT("仅产生 2 个连通岛时不得误归并单块尖角"), FinalCuts.Contains(Pack(2, 3)));
		TestEqual(TEXT("最终断边数应保持为 1"), FinalCuts.Num(), 1);
	}

	// 场景 3：孤立锚定单块 {6} 仅与非锚定动态主岛 {3,4,5} 相连 -> 绝不可并入动态岛导致整块动态大块被锁死
	{
		const TArray<TPair<int32, int32>> AllEdges = {
			{0, 1}, {1, 2},
			{3, 4}, {4, 5},
			{2, 3},
			{6, 3}
		};
		TBitArray<> Anchored(false, 7);
		Anchored[0] = true;
		Anchored[6] = true;
		const TSet<uint32> CandidateCuts = { Pack(2, 3), Pack(6, 3) };

		TSet<uint32> FinalCuts;
		UChaosSlashDestructionSubsystem::FilterIsolatedBoundarySlivers(7, AllEdges, Anchored, CandidateCuts, FinalCuts);

		TestTrue(TEXT("孤立锚定单块绝不可并入非锚定动态主岛"), FinalCuts.Contains(Pack(6, 3)));
		TestTrue(TEXT("主切面边 (2,3) 必须保持断开"), FinalCuts.Contains(Pack(2, 3)));
	}

	// 场景 4：孤立非锚定节点 {6} 同时有候选边连向两个不同主岛 {0,1,2}（2 条边）与 {3,4,5}（1 条边）-> 仅并入单一主岛，绝不桥接两主岛
	{
		const TArray<TPair<int32, int32>> AllEdges = {
			{0, 1}, {1, 2},
			{3, 4}, {4, 5},
			{2, 3},
			{6, 1}, {6, 2}, {6, 3}
		};
		TBitArray<> Anchored(false, 7);
		Anchored[0] = true;
		const TSet<uint32> CandidateCuts = { Pack(2, 3), Pack(6, 1), Pack(6, 2), Pack(6, 3) };

		TSet<uint32> FinalCuts;
		UChaosSlashDestructionSubsystem::FilterIsolatedBoundarySlivers(7, AllEdges, Anchored, CandidateCuts, FinalCuts);

		TestFalse(TEXT("孤立块应还原至边数最多的单一主岛边 (6,1)"), FinalCuts.Contains(Pack(6, 1)));
		TestFalse(TEXT("孤立块应还原至边数最多的单一主岛边 (6,2)"), FinalCuts.Contains(Pack(6, 2)));
		TestTrue(TEXT("孤立块到另一主岛的边 (6,3) 必须保持断开，绝不桥接两主岛"), FinalCuts.Contains(Pack(6, 3)));
		TestTrue(TEXT("主切面边 (2,3) 必须保持断开"), FinalCuts.Contains(Pack(2, 3)));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashChaosRealFractureE2ETest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ChaosRealFractureE2E",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashChaosRealFractureE2ETest::RunTest(const FString& Parameters)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	TArray<FAssetData> CollectionAssets;
	AssetRegistryModule.Get().GetAssetsByClass(UGeometryCollection::StaticClass()->GetClassPathName(), CollectionAssets, /*bSearchSubClasses=*/false);

	UGeometryCollection* PillarGC = nullptr;
	UGeometryCollection* WallGC = nullptr;
	for (const FAssetData& AssetData : CollectionAssets)
	{
		if (!AssetData.PackagePath.ToString().Contains(TEXT("ShinjukuShowdown")))
		{
			continue;
		}
		const FString AssetName = AssetData.AssetName.ToString();
		if (PillarGC == nullptr && AssetName.Contains(TEXT("TominColonnadePier")))
		{
			PillarGC = Cast<UGeometryCollection>(AssetData.GetAsset());
		}
		if (WallGC == nullptr && AssetName.Contains(TEXT("ArenaWall")))
		{
			WallGC = Cast<UGeometryCollection>(AssetData.GetAsset());
		}
	}

	TestNotNull(TEXT("应动态发现真实柱体 GeometryCollection 资产"), PillarGC);
	TestNotNull(TEXT("应动态发现真实墙体 GeometryCollection 资产"), WallGC);
	if (PillarGC == nullptr || WallGC == nullptr)
	{
		return false;
	}

	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建真实断连测试世界"), World);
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
		DestroyChaosSlashTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};

	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = (PhysScene != nullptr) ? PhysScene->GetSolver() : nullptr;
	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("测试世界应具备 FPhysicsSolver"), Solver);
	TestNotNull(TEXT("测试世界应具备 ChaosSlashDestructionSubsystem"), Subsystem);
	if (Solver == nullptr || Subsystem == nullptr)
	{
		return false;
	}

	FActorSpawnParameters ScarSpawnParams;
	ScarSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASlashScarManager* ScarManager = World->SpawnActor<ASlashScarManager>(FVector::ZeroVector, FRotator::ZeroRotator, ScarSpawnParams);
	TestNotNull(TEXT("应成功生成 ASlashScarManager"), ScarManager);

	auto StepPhysics = [World, PhysScene, Solver, Subsystem](const int32 NumSteps)
	{
		constexpr float StepDt = 1.0f / 60.0f;
		for (int32 StepIdx = 0; StepIdx < NumSteps; ++StepIdx)
		{
			World->Tick(LEVELTICK_All, StepDt);
			Solver->AdvanceAndDispatch_External(StepDt);
			PhysScene->WaitPhysScenes();
			Solver->WaitOnPendingTasks_External();
			Subsystem->FlushPendingCutResults();
		}
	};

	struct FClusterSnapshot
	{
		int32 ActiveDynamicClusters = 0;
		int32 ActiveDynamicMultiChunkClusters = 0;
		int32 ActiveDynamicSoloLeaves = 0;
		int32 ActiveKinematicClusters = 0;
		int32 AnchoredMovingCount = 0;
		float MaxDynamicSpeed = 0.0f;
		FVector LargestDynamicClusterPos = FVector::ZeroVector;
		int32 LargestDynamicClusterChildren = 0;
	};

	auto CaptureSnapshot = [](UGeometryCollectionComponent* GCComp) -> FClusterSnapshot
	{
		FClusterSnapshot Snap;
		const FGeometryCollectionPhysicsProxy* Proxy = IsValid(GCComp) ? GCComp->GetPhysicsProxy() : nullptr;
		if (Proxy == nullptr)
		{
			return Snap;
		}

		TSet<const Chaos::FPBDRigidClusteredParticleHandle*> UniqueActiveTopLevels;
		const TArray<Chaos::FPBDRigidClusteredParticleHandle*> Particles = Proxy->GetUnorderedParticles_Internal();
		for (const Chaos::FPBDRigidClusteredParticleHandle* Particle : Particles)
		{
			if (Particle == nullptr)
			{
				continue;
			}
			const Chaos::FPBDRigidClusteredParticleHandle* Top = Particle;
			while (Top->Parent() != nullptr)
			{
				Top = Top->Parent();
			}
			if (!Top->Disabled() && Top->PhysicsProxy() == Proxy)
			{
				UniqueActiveTopLevels.Add(Top);
			}
		}

		for (const Chaos::FPBDRigidClusteredParticleHandle* Top : UniqueActiveTopLevels)
		{
			const FVector Vel(Top->GetV());
			const int32 NumChildren = Top->ClusterIds().NumChildren;
			if (Top->IsKinematic() || Top->IsAnchored())
			{
				++Snap.ActiveKinematicClusters;
				if (Vel.Size() > 1.0)
				{
					++Snap.AnchoredMovingCount;
				}
			}
			else if (Top->IsDynamic())
			{
				++Snap.ActiveDynamicClusters;
				Snap.MaxDynamicSpeed = FMath::Max(Snap.MaxDynamicSpeed, static_cast<float>(Vel.Size()));
				if (NumChildren > 1)
				{
					++Snap.ActiveDynamicMultiChunkClusters;
					if (NumChildren > Snap.LargestDynamicClusterChildren)
					{
						Snap.LargestDynamicClusterChildren = NumChildren;
						Snap.LargestDynamicClusterPos = FVector(Top->GetX());
					}
				}
				else
				{
					++Snap.ActiveDynamicSoloLeaves;
				}
			}
		}

		return Snap;
	};

	auto SpawnDestructible = [&](UGeometryCollection* Asset, const EChaosDestructibleAnchorMode Mode, const FVector& Loc) -> AChaosDestructibleActor*
	{
		const FTransform SpawnTM(Loc);
		AChaosDestructibleActor* Actor = World->SpawnActorDeferred<AChaosDestructibleActor>(
			AChaosDestructibleActor::StaticClass(),
			SpawnTM,
			nullptr,
			nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Actor != nullptr)
		{
			Actor->AnchorMode = Mode;
			UGeometryCollectionComponent* GCComp = Actor->GetGeometryCollectionComponent();
			GCComp->SetRestCollection(Asset, /*bApplyAssetDefaults=*/false);
			Actor->FinishSpawning(SpawnTM);
			if (!Actor->HasActorBegunPlay())
			{
				Actor->DispatchBeginPlay();
			}
		}
		return Actor;
	};

	// 场景 1：柱子（BottomBase）与旁侧未命中柱子（验证绝不误伤相邻物体）
	AChaosDestructibleActor* PillarActor = SpawnDestructible(PillarGC, EChaosDestructibleAnchorMode::BottomBase, FVector(0.0, 0.0, 0.0));
	AChaosDestructibleActor* BystanderPillar = SpawnDestructible(PillarGC, EChaosDestructibleAnchorMode::BottomBase, FVector(0.0, 220.0, 0.0));
	TestNotNull(TEXT("应成功生成目标柱体"), PillarActor);
	TestNotNull(TEXT("应成功生成旁侧参照柱体"), BystanderPillar);
	if (PillarActor == nullptr || BystanderPillar == nullptr)
	{
		return false;
	}

	// 验证运行时强制关闭伤害传播，防止连锁爆碎
	TestFalse(TEXT("AChaosDestructibleActor 运行时应强制关闭 DamagePropagation"),
		PillarActor->GetGeometryCollectionComponent()->DamagePropagationData.bEnabled);

	StepPhysics(4);

	FVector PillarOrigin = FVector::ZeroVector;
	FVector PillarExtent = FVector::ZeroVector;
	PillarActor->GetActorBounds(false, PillarOrigin, PillarExtent);

	// 对柱子中部水平横斩一刀（宽 260cm，深 800cm 穿穿柱子，Charge=1.0 满蓄力也不应把柱子炸成满地散块）
	FWorldBoundedSlash PillarCut1;
	PillarCut1.CutOrigin = FVector(PillarOrigin.X - PillarExtent.X - 50.0, PillarOrigin.Y, PillarOrigin.Z);
	PillarCut1.PlaneNormal = FVector::UpVector;
	PillarCut1.CutForward = FVector::ForwardVector;
	PillarCut1.HalfWidthCm = 130.0f;
	PillarCut1.DepthCm = static_cast<float>(PillarExtent.X * 2.0 + 150.0);
	PillarCut1.ShearSlideSpeed = 220.0f;
	PillarCut1.SeparationSpeed = 55.0f;
	PillarCut1.ChargeAlpha = 1.0f;

	TArray<AActor*> PillarTargets = { PillarActor };
	TArray<FChaosSlashDirectHit> PillarHits;
	TestTrue(TEXT("柱子第一刀断连斩击应成功下发"), Subsystem->ApplySlashField(PillarCut1, PillarTargets, PillarHits));

	// 先步进 1 帧记录切离瞬间的上半截质心，再步进 9 帧检查防下沉穿模，最后步进 50 帧（共 60 帧 = 1 秒）验证真实滑离与不自动崩碎
	StepPhysics(1);
	const FClusterSnapshot PillarAfterCut1Frame1 = CaptureSnapshot(PillarActor->GetGeometryCollectionComponent());
	const FVector UpperStartPos = PillarAfterCut1Frame1.LargestDynamicClusterPos;

	StepPhysics(9);
	const FClusterSnapshot PillarAfterCut1Frame10 = CaptureSnapshot(PillarActor->GetGeometryCollectionComponent());
	const FVector UpperMidPos = PillarAfterCut1Frame10.LargestDynamicClusterPos;

	StepPhysics(50);
	const FClusterSnapshot PillarAfterCut1 = CaptureSnapshot(PillarActor->GetGeometryCollectionComponent());
	const FClusterSnapshot BystanderAfterCut1 = CaptureSnapshot(BystanderPillar->GetGeometryCollectionComponent());
	const double UpperTotalDisplacement = FVector::Dist(UpperStartPos, PillarAfterCut1.LargestDynamicClusterPos);
	const double UpperForwardSlide = PillarAfterCut1.LargestDynamicClusterPos.X - UpperStartPos.X;
	const double UpperEarlySinkZ = UpperStartPos.Z - UpperMidPos.Z;

	AddInfo(FString::Printf(
		TEXT("Pillar Cut#1 (after 60 frames): DynClusters=%d MultiChunk=%d SoloLeaves=%d LargestChildren=%d KinClusters=%d AnchoredMoving=%d MaxSpeed=%.1f StartPos=(%.1f,%.1f,%.1f) EndPos=(%.1f,%.1f,%.1f) Disp=%.1f FwdSlide=%.1f EarlySinkZ=%.1f CutLog=%d | Bystander Dyn=%d"),
		PillarAfterCut1.ActiveDynamicClusters, PillarAfterCut1.ActiveDynamicMultiChunkClusters,
		PillarAfterCut1.ActiveDynamicSoloLeaves, PillarAfterCut1.LargestDynamicClusterChildren,
		PillarAfterCut1.ActiveKinematicClusters, PillarAfterCut1.AnchoredMovingCount,
		PillarAfterCut1.MaxDynamicSpeed,
		UpperStartPos.X, UpperStartPos.Y, UpperStartPos.Z,
		PillarAfterCut1.LargestDynamicClusterPos.X, PillarAfterCut1.LargestDynamicClusterPos.Y, PillarAfterCut1.LargestDynamicClusterPos.Z,
		UpperTotalDisplacement, UpperForwardSlide, UpperEarlySinkZ,
		PillarActor->GetRecordedConnectionCutCount(), BystanderAfterCut1.ActiveDynamicClusters));

	TestEqual(TEXT("柱子第一刀严格单面断连不应剥离任何单块游离散碎"), PillarAfterCut1.ActiveDynamicSoloLeaves, 0);
	TestEqual(TEXT("柱子第一刀应干净切出 1 个包含多碎块的完整动态上半截集群"), PillarAfterCut1.ActiveDynamicMultiChunkClusters, 1);
	TestTrue(TEXT("柱子动态上半截集群应保留全部上半截碎块（>= 4）"), PillarAfterCut1.LargestDynamicClusterChildren >= 4);
	TestEqual(TEXT("柱子底部锚定集群应保持完全静止"), PillarAfterCut1.AnchoredMovingCount, 0);
	TestEqual(TEXT("柱子应保留 1 个锚定底座集群"), PillarAfterCut1.ActiveKinematicClusters, 1);
	TestTrue(TEXT("柱子横斩后上半截应在无双面剥离条件下真实滑移/运动（避免 Voronoi 燕尾榫卡死）"),
		UpperTotalDisplacement > 80.0 && UpperForwardSlide > 40.0);
	TestTrue(TEXT("横斩前 10 帧上半截应受切面承托，不得直接穿透下半截坠落"), UpperEarlySinkZ < 45.0);
	TestTrue(TEXT("柱子应向复制日志记入至少 1 条断边记录"), PillarActor->GetRecordedConnectionCutCount() >= 1);
	TestEqual(TEXT("未被射线命中的旁侧柱体绝不能被宽盒 Overlap 误伤"), BystanderAfterCut1.ActiveDynamicClusters, 0);

	// 校验客户端精确断边重放：将服务端第 1 条断边记录回放至旁侧柱体，验证客户端产生相同的 0 碎屑完整动态集群并顺畅滑移
	if (PillarActor->GetRecordedConnectionCutCount() >= 1)
	{
		UChaosSlashDestructionSubsystem::ApplyReplicatedConnectionCutToComponent(
			BystanderPillar->GetGeometryCollectionComponent(),
			PillarActor->GetConnectionCutLog().Items[0]);
		StepPhysics(1);
		const FVector ClientStartPos = CaptureSnapshot(BystanderPillar->GetGeometryCollectionComponent()).LargestDynamicClusterPos;
		StepPhysics(20);
		const FClusterSnapshot ReplayedSnapshot = CaptureSnapshot(BystanderPillar->GetGeometryCollectionComponent());
		const double ClientDisp = FVector::Dist(ClientStartPos, ReplayedSnapshot.LargestDynamicClusterPos);
		TestEqual(TEXT("客户端按复制断边日志重放后不应产生任何单块游离散碎"), ReplayedSnapshot.ActiveDynamicSoloLeaves, 0);
		TestEqual(TEXT("客户端按复制断边日志重放后应复现 1 个完整多碎块动态集群"), ReplayedSnapshot.ActiveDynamicMultiChunkClusters, 1);
		TestTrue(TEXT("客户端重放动态上半截应保留完整多碎块且顺畅滑移"),
			ReplayedSnapshot.LargestDynamicClusterChildren >= 4 && ClientDisp > 20.0);
		TestEqual(TEXT("客户端重放后底部锚定集群应保持静止"), ReplayedSnapshot.AnchoredMovingCount, 0);
	}

	// 对脱离的动态上半截集群再执行第二刀递归切割（沿 X 轴垂直劈开），验证内部连接完好且支持二次分裂
	const int32 DynClustersBeforeCut2 = PillarAfterCut1.ActiveDynamicClusters;
	FWorldBoundedSlash PillarCut2;
	PillarCut2.CutOrigin = PillarAfterCut1.LargestDynamicClusterPos - FVector::RightVector * 300.0;
	PillarCut2.PlaneNormal = FVector::ForwardVector;
	PillarCut2.CutForward = FVector::RightVector;
	PillarCut2.HalfWidthCm = 600.0f;
	PillarCut2.DepthCm = 600.0f;
	PillarCut2.ShearSlideSpeed = 160.0f;
	PillarCut2.SeparationSpeed = 45.0f;
	PillarCut2.ChargeAlpha = 0.5f;

	TestTrue(TEXT("脱离上半截的第二刀递归斩击应成功下发"), Subsystem->ApplySlashField(PillarCut2, PillarTargets, PillarHits));
	StepPhysics(10);

	const FClusterSnapshot PillarAfterCut2 = CaptureSnapshot(PillarActor->GetGeometryCollectionComponent());
	AddInfo(FString::Printf(
		TEXT("Pillar Cut#2 (recursive): DynClusters=%d (was %d) MultiChunk=%d SoloLeaves=%d CutLog=%d"),
		PillarAfterCut2.ActiveDynamicClusters, DynClustersBeforeCut2,
		PillarAfterCut2.ActiveDynamicMultiChunkClusters, PillarAfterCut2.ActiveDynamicSoloLeaves,
		PillarActor->GetRecordedConnectionCutCount()));
	TestTrue(TEXT("对脱离动态大块补第二刀应进一步分裂出更多块"),
		PillarAfterCut2.ActiveDynamicClusters > DynClustersBeforeCut2);

	// 场景 2：60m 四边锚定大墙中段未切穿的一刀 -> 不炸出任何动态碎块，同时记入断边并在 SlashScarManager 留下斩痕
	AChaosDestructibleActor* WallActor = SpawnDestructible(WallGC, EChaosDestructibleAnchorMode::PerimeterFrame, FVector(0.0, 50000.0, 0.0));
	TestNotNull(TEXT("应成功生成 60m 四边锚定围墙"), WallActor);
	if (WallActor == nullptr)
	{
		return false;
	}
	StepPhysics(4);

	FVector WallOrigin = FVector::ZeroVector;
	FVector WallExtent = FVector::ZeroVector;
	WallActor->GetActorBounds(false, WallOrigin, WallExtent);

	const FVector WallAimDir = (WallExtent.X <= WallExtent.Y) ? FVector::ForwardVector : FVector::RightVector;
	const double WallHalfThickness = (WallExtent.X <= WallExtent.Y) ? WallExtent.X : WallExtent.Y;
	const FVector WallFrontCenter = WallOrigin - WallAimDir * WallHalfThickness;

	FWorldBoundedSlash PartialWallSlash;
	PartialWallSlash.CutOrigin = WallFrontCenter;
	PartialWallSlash.PlaneNormal = FVector::UpVector;
	PartialWallSlash.CutForward = WallAimDir;
	PartialWallSlash.HalfWidthCm = 130.0f;
	PartialWallSlash.DepthCm = 200.0f;
	PartialWallSlash.ChargeAlpha = 0.0f;

	FChaosSlashDirectHit WallHit;
	WallHit.GeometryCollectionComp = WallActor->GetGeometryCollectionComponent();
	WallHit.ImpactPoint = WallFrontCenter;
	WallHit.ImpactNormal = -WallAimDir;

	const int32 ScarsBeforeWallCut = (ScarManager != nullptr) ? ScarManager->GetRecordedScarEventCount() : 0;
	TArray<AActor*> WallTargets = { WallActor };
	TArray<FChaosSlashDirectHit> WallDirectHits = { WallHit };
	TestTrue(TEXT("大墙中段未切穿斩击应成功下发"), Subsystem->ApplySlashField(PartialWallSlash, WallTargets, WallDirectHits));
	StepPhysics(10);

	const FClusterSnapshot WallAfterPartial = CaptureSnapshot(WallActor->GetGeometryCollectionComponent());
	const int32 ScarsAfterWallCut = (ScarManager != nullptr) ? ScarManager->GetRecordedScarEventCount() : 0;
	AddInfo(FString::Printf(
		TEXT("Wall Partial Cut: DynClusters=%d CutLog=%d Scars=%d->%d"),
		WallAfterPartial.ActiveDynamicClusters, WallActor->GetRecordedConnectionCutCount(),
		ScarsBeforeWallCut, ScarsAfterWallCut));

	TestEqual(TEXT("边界锚定大墙中段未切穿时不应炸出任何动态碎块"), WallAfterPartial.ActiveDynamicClusters, 0);
	TestTrue(TEXT("未切穿但命中墙面时应在入射面留下斩痕 Decal"), ScarsAfterWallCut > ScarsBeforeWallCut);

	// 均匀缩放墙体（BottomBase）：仅锚定底部接地带，斜切墙角时应干净分离出完整动态块并滑落
	{
		const FTransform WallScaledTM(FRotator(0.0, 90.0, 0.0), FVector(1800.0, 80000.0, 0.0), FVector(0.35, 0.35, 0.35));
		AChaosDestructibleActor* ScaledWall = World->SpawnActorDeferred<AChaosDestructibleActor>(
			AChaosDestructibleActor::StaticClass(),
			WallScaledTM,
			nullptr,
			nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		TestNotNull(TEXT("应成功生成均匀缩放墙体"), ScaledWall);
		if (ScaledWall != nullptr)
		{
			ScaledWall->AnchorMode = EChaosDestructibleAnchorMode::BottomBase;
			ScaledWall->AnchorBandThicknessCm = 55.0f;
			ScaledWall->GetGeometryCollectionComponent()->SetRestCollection(WallGC, /*bApplyAssetDefaults=*/false);
			ScaledWall->FinishSpawning(WallScaledTM);
			if (!ScaledWall->HasActorBegunPlay())
			{
				ScaledWall->DispatchBeginPlay();
			}
			StepPhysics(4);

			int32 AnchoredLeaves = 0;
			int32 TotalLeaves = 0;
			if (const FGeometryCollectionPhysicsProxy* Proxy = ScaledWall->GetGeometryCollectionComponent()->GetPhysicsProxy())
			{
				for (const Chaos::FPBDRigidClusteredParticleHandle* P : Proxy->GetUnorderedParticles_Internal())
				{
					if (P != nullptr && P->Parent() != nullptr)
					{
						++TotalLeaves;
						if (P->IsAnchored())
						{
							++AnchoredLeaves;
						}
					}
				}
			}

			// 仅底部约 16% 高度锚定，绝不应出现半面墙以上被错误锁死在空中
			TestTrue(TEXT("均匀缩放 BottomBase 墙体应有底部锚定块且占比合理"),
				AnchoredLeaves >= 4 && AnchoredLeaves < (TotalLeaves / 2));

			// 沿墙体上部斜切右角（宽 900cm 穿透墙厚 63cm），验证单刀即可干净切下一整块动态墙角并滑落
			FWorldBoundedSlash CornerCut;
			CornerCut.CutOrigin = FVector(1760.0, 80000.0 + 700.0, 260.0);
			CornerCut.PlaneNormal = FVector(0.0, 0.5, 0.866).GetSafeNormal();
			CornerCut.CutForward = FVector::ForwardVector;
			CornerCut.HalfWidthCm = 450.0f;
			CornerCut.DepthCm = 300.0f;
			CornerCut.ShearSlideSpeed = 220.0f;
			CornerCut.SeparationSpeed = 55.0f;
			TArray<AActor*> WallCutTargets = { ScaledWall };
			TArray<FChaosSlashDirectHit> NoHits;
			TestTrue(TEXT("墙体切角斩击应成功下发"), Subsystem->ApplySlashField(CornerCut, WallCutTargets, NoHits));
			StepPhysics(20);

			const FClusterSnapshot Snap = CaptureSnapshot(ScaledWall->GetGeometryCollectionComponent());
			AddInfo(FString::Printf(
				TEXT("ScaledWall CornerCut: Anchored=%d/%d Dyn=%d Multi=%d Solo=%d LargestDyn=%d Pos=(%.1f,%.1f,%.1f) Kin=%d AnchoredMoving=%d MaxSpeed=%.1f"),
				AnchoredLeaves, TotalLeaves, Snap.ActiveDynamicClusters, Snap.ActiveDynamicMultiChunkClusters,
				Snap.ActiveDynamicSoloLeaves, Snap.LargestDynamicClusterChildren,
				Snap.LargestDynamicClusterPos.X, Snap.LargestDynamicClusterPos.Y, Snap.LargestDynamicClusterPos.Z,
				Snap.ActiveKinematicClusters, Snap.AnchoredMovingCount, Snap.MaxDynamicSpeed));
			TestEqual(TEXT("均匀缩放墙体斜切墙角严格单面断连不应剥离任何单块游离散碎"), Snap.ActiveDynamicSoloLeaves, 0);
			TestTrue(TEXT("斜切墙角后应干净切出至少 1 个完整多碎块动态墙角并下落"),
				Snap.ActiveDynamicMultiChunkClusters >= 1 && Snap.LargestDynamicClusterChildren >= 3 && Snap.MaxDynamicSpeed > 50.0f);
			TestEqual(TEXT("墙体底部锚定主体应保持静止"), Snap.AnchoredMovingCount, 0);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashSecondaryDebrisAndGPUFieldTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.SecondaryDebrisAndGPUPhysicsField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashSecondaryDebrisAndGPUFieldTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		DestroyChaosSlashTestWorld(World);
	};

	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("测试世界应自动创建 UChaosSlashDestructionSubsystem"), Subsystem);
	if (Subsystem == nullptr)
	{
		return false;
	}

	UChaosDestructionProfile* TestProfile = NewObject<UChaosDestructionProfile>(GetTransientPackage());
	TestProfile->MaxSecondaryDebrisBurstsPerFrame = 3;
	TestProfile->SecondaryDebrisPoolSizePerSystem = 3;
	TestProfile->SeamDebrisCountPerMeter = 42.0f;
	TestProfile->MinSeamDebrisCount = 56;
	TestProfile->MaxSeamDebrisCount = 180;

	// 1. 校验实体断口交点包围盒收束算法：整把刀 600x900cm 时应精准收束至真实断边分布区
	{
		const TArray<FVector> CrossPoints = {
			FVector(1020.0, -60.0, 300.0),
			FVector(1080.0, 60.0, 300.0),
			FVector(1050.0, 0.0, 300.0),
		};
		FVector SeamCenter = FVector::ZeroVector;
		float SeamHalfWidth = 0.0f;
		float SeamHalfDepth = 0.0f;
		const bool bComputed = UChaosSlashDestructionSubsystem::ComputeSeveredSeamBounds(
			FVector(1000.0, 0.0, 300.0),
			FVector::UpVector,
			FVector::ForwardVector,
			CrossPoints,
			600.0f,
			450.0f,
			SeamCenter,
			SeamHalfWidth,
			SeamHalfDepth);
		TestTrue(TEXT("实体断口交点包围盒应成功收束"), bComputed);
		TestTrue(TEXT("断口中心应位于交点均值 (1050, 0, 300)"), SeamCenter.Equals(FVector(1050.0, 0.0, 300.0), 1.0));
		TestTrue(TEXT("收束后半宽应紧贴 60cm 实测半跨（约 74cm，远小于整刀 600cm）"), SeamHalfWidth > 60.0f && SeamHalfWidth < 100.0f);
		TestTrue(TEXT("收束后半深应紧贴 30cm 实测半跨（约 44cm，远小于整刀 450cm）"), SeamHalfDepth > 30.0f && SeamHalfDepth < 70.0f);
	}

	// 2. 校验同帧二级碎屑节流上限、自动高密度换算与真实 Niagara 环形多实例池防覆写
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	FARFilter NiagaraFilter;
	NiagaraFilter.ClassPaths.Add(UNiagaraSystem::StaticClass()->GetClassPathName());
	NiagaraFilter.PackagePaths.Add(FName(TEXT("/ShinjukuShowdown")));
	NiagaraFilter.bRecursivePaths = true;
	TArray<FAssetData> NiagaraAssets;
	AssetRegistryModule.Get().GetAssets(NiagaraFilter, NiagaraAssets);
	UNiagaraSystem* DebrisSystem = nullptr;
	for (const FAssetData& Data : NiagaraAssets)
	{
		if (Data.AssetName.ToString().Contains(TEXT("NS_ChaosSecondaryDebris_GPU")))
		{
			DebrisSystem = Cast<UNiagaraSystem>(Data.GetAsset());
			break;
		}
	}
	TestProfile->DefaultSecondaryDebrisSystem = DebrisSystem;

	TArray<UNiagaraComponent*> UsedComponents;
	int32 AcceptedCount = 0;
	for (int32 BurstIdx = 0; BurstIdx < 5; ++BurstIdx)
	{
		FChaosSecondaryDebrisBurst Burst;
		Burst.Origin = FVector(100.0 * BurstIdx, 0.0, 150.0);
		Burst.PlaneNormal = FVector::UpVector;
		Burst.ShearForward = FVector::ForwardVector;
		Burst.HalfWidthCm = 150.0f;
		Burst.HalfDepthCm = 120.0f;
		Burst.InheritedVelocity = FVector(320.0, 0.0, 20.0);
		Burst.BurstCount = 0;
		Burst.SurfaceType = SurfaceType2; // Concrete
		if (Subsystem->SubmitSecondaryDebrisBurst(Burst, TestProfile))
		{
			++AcceptedCount;
			UsedComponents.Add(Subsystem->GetLastDispatchedDebrisComponent());
		}
	}

	TestEqual(TEXT("单帧二级碎屑爆发应受 MaxSecondaryDebrisBurstsPerFrame=3 严格节流"), AcceptedCount, 3);
	TestEqual(TEXT("累计派发计数应等于通过节流的爆发次数"), Subsystem->GetDispatchedSecondaryDebrisBurstCount(), 3);
	TestTrue(TEXT("自动换算的二级碎屑数量应落入 [MinSeamDebrisCount, MaxSeamDebrisCount]"),
		Subsystem->GetLastDispatchedSecondaryDebrisBurst().BurstCount >= TestProfile->MinSeamDebrisCount
		&& Subsystem->GetLastDispatchedSecondaryDebrisBurst().BurstCount <= TestProfile->MaxSeamDebrisCount);

	if (DebrisSystem != nullptr)
	{
		TestEqual(TEXT("同帧连续 3 次激发应从环形池分配 3 个独立组件实例，绝不覆盖重置上一发正在飞的粒子"),
			Subsystem->GetPooledSecondaryDebrisComponentCount(), 3);
		TestTrue(TEXT("连续 3 次爆发拿到的 UNiagaraComponent 必须互不相同"),
			UsedComponents.Num() == 3
			&& UsedComponents[0] != nullptr
			&& UsedComponents[0] != UsedComponents[1]
			&& UsedComponents[1] != UsedComponents[2]
			&& UsedComponents[0] != UsedComponents[2]);

		// 模拟跨帧再连续触发 2 次，验证环形池严格受 SecondaryDebrisPoolSizePerSystem=3 上限约束循环复用
		TestProfile->MaxSecondaryDebrisBurstsPerFrame = 8;
		for (int32 ExtraIdx = 0; ExtraIdx < 2; ++ExtraIdx)
		{
			FChaosSecondaryDebrisBurst ExtraBurst;
			ExtraBurst.Origin = FVector(500.0 + 100.0 * ExtraIdx, 0.0, 150.0);
			ExtraBurst.PlaneNormal = FVector::UpVector;
			ExtraBurst.ShearForward = FVector::ForwardVector;
			ExtraBurst.HalfWidthCm = 120.0f;
			ExtraBurst.HalfDepthCm = 100.0f;
			TestTrue(TEXT("扩容后继续派发应成功轮转复用环形池实例"), Subsystem->SubmitSecondaryDebrisBurst(ExtraBurst, TestProfile));
		}
		TestEqual(TEXT("环形池实例总数不得超过 SecondaryDebrisPoolSizePerSystem=3"),
			Subsystem->GetPooledSecondaryDebrisComponentCount(), 3);
	}

	// 3. 校验瞬态 GPU PhysicsField 提交至 UWorld::PhysicsField（供 Niagara GPU 采样）
	const int32 ExistingGPUCmds = (World->PhysicsField != nullptr)
		? World->PhysicsField->TransientCommands[static_cast<uint8>(EFieldCommandBuffer::GPUFieldBuffer)].Num()
		: 0;

	const FTransform FieldBoxTM(FQuat::Identity, FVector(0.0, 0.0, 180.0), FVector(4.0, 3.0, 1.5));
	const bool bSubmittedField = Subsystem->SubmitTransientGPUPhysicsField(FieldBoxTM, FVector(650.0, 0.0, 50.0));
	TestTrue(TEXT("应成功向世界 UPhysicsFieldComponent 提交 GPU 瞬态速度场命令"), bSubmittedField);
	TestEqual(TEXT("GPU 物理场提交计数应递增为 1"), Subsystem->GetDispatchedGPUPhysicsFieldCount(), 1);
	if (World->PhysicsField != nullptr)
	{
		const int32 NewGPUCmds = World->PhysicsField->TransientCommands[static_cast<uint8>(EFieldCommandBuffer::GPUFieldBuffer)].Num();
		TestTrue(TEXT("World->PhysicsField GPUFieldBuffer 中应新增至少 1 条瞬态场命令"), NewGPUCmds > ExistingGPUCmds);
	}

	// 零速度场应安全忽略，不写入无效 GPU 命令
	TestFalse(TEXT("零速度场提交应直接跳过并返回 false"), Subsystem->SubmitTransientGPUPhysicsField(FieldBoxTM, FVector::ZeroVector));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashDistanceFieldProxySyncTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.DistanceFieldProxySyncOnCut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashDistanceFieldProxySyncTest::RunTest(const FString& Parameters)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));

	auto FindAssetByClassAndName = [&AssetRegistryModule](const FTopLevelAssetPath& ClassPath, const TCHAR* NameNeedle) -> UObject*
	{
		FARFilter Filter;
		Filter.ClassPaths.Add(ClassPath);
		Filter.PackagePaths.Add(FName(TEXT("/ShinjukuShowdown")));
		Filter.bRecursivePaths = true;

		TArray<FAssetData> Assets;
		AssetRegistryModule.Get().GetAssets(Filter, Assets);
		for (const FAssetData& Data : Assets)
		{
			if (Data.AssetName.ToString().Contains(NameNeedle))
			{
				return Data.GetAsset();
			}
		}
		return nullptr;
	};

	UGeometryCollection* PillarGC = Cast<UGeometryCollection>(
		FindAssetByClassAndName(UGeometryCollection::StaticClass()->GetClassPathName(), TEXT("GC_PCG_TominColonnadePier")));
	UStaticMesh* UnitBoxProxy = Cast<UStaticMesh>(
		FindAssetByClassAndName(UStaticMesh::StaticClass()->GetClassPathName(), TEXT("SM_ChaosDFProxy_UnitCube")));

	TestNotNull(TEXT("项目中应存在真实测试柱体 GC_PCG_TominColonnadePier"), PillarGC);
	TestNotNull(TEXT("项目中应存在开启距离场的单位盒代理网格 SM_ChaosDFProxy_UnitCube"), UnitBoxProxy);
	if (PillarGC == nullptr || UnitBoxProxy == nullptr)
	{
		return false;
	}

	// 校验提取一级叶碎块包围盒纯算法
	TArray<TPair<int32, FBox>> LeafBoxes;
	UChaosDistanceFieldProxyComponent::ExtractLeafChunkLocalBoxes(PillarGC, 10.0f, LeafBoxes);
	TestTrue(TEXT("柱体 GC 应提取出多个有效一级叶碎块包围盒（>= 8）"), LeafBoxes.Num() >= 8);

	UWorld* World = CreateChaosSlashTestWorld();
	TestNotNull(TEXT("应成功创建距离场代理测试世界"), World);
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
		DestroyChaosSlashTestWorld(World);
		GEngine->DestroyWorldContext(World);
	};
	UChaosDestructionProfile* TestProfile = NewObject<UChaosDestructionProfile>(GetTransientPackage());
	TestProfile->bEnableDistanceFieldProxy = true;
	TestProfile->DefaultUnitBoxProxyMesh = UnitBoxProxy;
	TestProfile->MinChunkExtentCmForProxy = 10.0f;

	ASlashScarManager* ScarManager = World->SpawnActor<ASlashScarManager>();
	TestNotNull(TEXT("应成功生成 ASlashScarManager 承载测试 Profile"), ScarManager);
	if (ScarManager != nullptr)
	{
		ScarManager->DestructionProfile = TestProfile;
	}

	const FTransform PillarTM(FQuat::Identity, FVector(0.0, 0.0, 0.0), FVector::OneVector);
	AChaosDestructibleActor* PillarActor = World->SpawnActorDeferred<AChaosDestructibleActor>(
		AChaosDestructibleActor::StaticClass(),
		PillarTM,
		nullptr,
		nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("应成功生成带距离场代理的柱体 Actor"), PillarActor);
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

	// 验证 bUseRootProxyForNavigation 已开启以配合 bStripOnCook
	if (const FBoolProperty* RootProxyNavProp = FindFProperty<FBoolProperty>(UGeometryCollectionComponent::StaticClass(), TEXT("bUseRootProxyForNavigation")))
	{
		TestTrue(TEXT("AChaosDestructibleActor 应开启 bUseRootProxyForNavigation 兼容 StripOnCook"),
			RootProxyNavProp->GetPropertyValue_InContainer(PillarActor->GetGeometryCollectionComponent()));
	}

	UChaosDistanceFieldProxyComponent* ProxyComp = PillarActor->GetDistanceFieldProxyComponent();
	TestNotNull(TEXT("AChaosDestructibleActor 应包含 UChaosDistanceFieldProxyComponent"), ProxyComp);
	if (ProxyComp == nullptr)
	{
		return false;
	}

	const int32 InitialProxyCount = ProxyComp->GetActiveProxyInstanceCount();
	TestTrue(TEXT("初始化后应为柱体全部有效一级碎块创建隐藏距离场代理实例"), InitialProxyCount >= 8);

	UInstancedStaticMeshComponent* PrimaryISM = ProxyComp->GetPrimaryProxyISMComponent();
	TestNotNull(TEXT("应创建内部 UInstancedStaticMeshComponent 承载距离场实例"), PrimaryISM);
	if (PrimaryISM != nullptr)
	{
		TestTrue(TEXT("代理 ISM 必须隐藏主通道渲染（bHiddenInGame = true）"), PrimaryISM->bHiddenInGame);
		TestFalse(TEXT("代理 ISM 必须关闭投影（CastShadow = false）"), PrimaryISM->CastShadow);
		TestEqual(TEXT("代理 ISM 必须完全关闭物理碰撞（NoCollision）"), PrimaryISM->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("代理 ISM 必须开启 bAffectDistanceFieldLighting"), PrimaryISM->bAffectDistanceFieldLighting);
		TestTrue(TEXT("代理 ISM 必须开启 bAffectDynamicIndirectLighting"), PrimaryISM->bAffectDynamicIndirectLighting);
		TestTrue(TEXT("代理 ISM 必须开启 bAffectIndirectLightingWhileHidden 以在隐藏状态下向 Lumen 与全局距离场注值"),
			PrimaryISM->bAffectIndirectLightingWhileHidden);
	}

	// 对柱体腰部执行一次真实单面水平斩击，验证脱离上半截对应的距离场实例被精准隐藏，而锚定基底实例保持活跃
	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = (PhysScene != nullptr) ? PhysScene->GetSolver() : nullptr;
	UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestNotNull(TEXT("测试世界应具备 FPhysicsSolver"), Solver);
	TestNotNull(TEXT("应获取 UChaosSlashDestructionSubsystem"), Subsystem);
	if (Solver == nullptr || Subsystem == nullptr)
	{
		return false;
	}

	auto StepPhysics = [World, PhysScene, Solver, Subsystem](int32 NumFrames)
	{
		constexpr float StepDt = 1.0f / 60.0f;
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			World->Tick(LEVELTICK_All, StepDt);
			Solver->AdvanceAndDispatch_External(StepDt);
			PhysScene->WaitPhysScenes();
			Solver->WaitOnPendingTasks_External();
			Subsystem->FlushPendingCutResults();
		}
	};

	StepPhysics(4);

	FVector BoundsOrigin = FVector::ZeroVector;
	FVector BoundsExtent = FVector::ZeroVector;
	PillarActor->GetActorBounds(false, BoundsOrigin, BoundsExtent);

	FWorldBoundedSlash Cut;
	Cut.CutOrigin = FVector(BoundsOrigin.X - 300.0, BoundsOrigin.Y, BoundsOrigin.Z);
	Cut.PlaneNormal = FVector::UpVector;
	Cut.CutForward = FVector::ForwardVector;
	Cut.HalfWidthCm = 500.0f;
	Cut.DepthCm = 700.0f;
	Cut.ShearSlideSpeed = 240.0f;
	Cut.SeparationSpeed = 60.0f;

	TArray<AActor*> Targets = { PillarActor };
	TArray<FChaosSlashDirectHit> NoHits;
	TestTrue(TEXT("柱体腰部斩击应成功下发"), Subsystem->ApplySlashField(Cut, Targets, NoHits, TestProfile));
	StepPhysics(10);

	const int32 ActiveAfterCut = ProxyComp->GetActiveProxyInstanceCount();
	AddInfo(FString::Printf(TEXT("DistanceFieldProxy after horizontal cut: %d -> %d active instances | DebrisBursts=%d | GPUFields=%d"),
		InitialProxyCount, ActiveAfterCut,
		Subsystem->GetDispatchedSecondaryDebrisBurstCount(),
		Subsystem->GetDispatchedGPUPhysicsFieldCount()));

	TestTrue(TEXT("横斩脱离上半截后，对应脱离碎块的隐藏距离场代理应被精准移除，活跃数严格减少"),
		ActiveAfterCut < InitialProxyCount);
	TestTrue(TEXT("锚定底座对应的距离场代理应继续保留活跃（> 0），避免整栋建筑瞬间漏光"),
		ActiveAfterCut > 0);
	TestTrue(TEXT("横斩切开瞬间应同步派发至少 1 次 GPU 二级碎屑爆发"),
		Subsystem->GetDispatchedSecondaryDebrisBurstCount() >= 1);
	TestTrue(TEXT("真实切割派发的二级碎屑半宽应收束到柱体真实断口（远小于整刀 500cm 空气窗口）"),
		Subsystem->GetLastDispatchedSecondaryDebrisBurst().HalfWidthCm < 250.0f);
	TestTrue(TEXT("真实切割派发的二级碎屑数量应满足高密度下限"),
		Subsystem->GetLastDispatchedSecondaryDebrisBurst().BurstCount >= TestProfile->MinSeamDebrisCount);
	TestTrue(TEXT("横斩切开瞬间应同步注入至少 1 次世界 GPU PhysicsField 速度场"),
		Subsystem->GetDispatchedGPUPhysicsFieldCount() >= 1);

	return true;
}

#endif
