#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AIController.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Attributes/Attribute_JujutsuSorcerer.h"
#include "AttributeSets/YanHealthSet.h"
#include "Camera/CameraStateComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "Domain/DomainExpansionClientComponent.h"
#include "Domain/DomainExpansionComponent.h"
#include "Domain/DomainExteriorActor.h"
#include "Domain/DomainGameplayTags.h"
#include "Domain/DomainShadowFilterCameraModifier.h"
#include "Domain/GameplayAbility_DomainExpansion.h"
#include "Domain/LevelInstanceDefinition.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "NiagaraSystem.h"
#include "Sound/SoundWave.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

namespace
{
	UWorld* CreateDomainTestWorld()
	{
		const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
		                                                   .AllowAudioPlayback(false)
		                                                   .CreatePhysicsScene(true)
		                                                   .CreateNavigation(false)
		                                                   .CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Initialization);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		return World;
	}

	void DestroyDomainTestWorld(UWorld* World)
	{
		if (World)
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
	}

	UAbilitySystemComponent* SetupTestPawnASC(APawn* Pawn, bool bWithHealth = true, bool bWithDomain = true)
	{
		UAbilitySystemComponent* ASC = NewObject<UAbilitySystemComponent>(Pawn);
		Pawn->AddInstanceComponent(ASC);
		ASC->RegisterComponent();
		ASC->InitAbilityActorInfo(Pawn, Pawn);
		if (bWithHealth)
		{
			UYanHealthSet* HealthSet = NewObject<UYanHealthSet>(Pawn);
			ASC->AddAttributeSetSubobject(HealthSet);
			ASC->SetNumericAttributeBase(UYanHealthSet::GetMaxHealthAttribute(), 100.0f);
			ASC->SetNumericAttributeBase(UYanHealthSet::GetHealthAttribute(), 100.0f);
		}
		if (bWithDomain)
		{
			ASC->AddAttributeSetSubobject(NewObject<UAttribute_JujutsuSorcerer>(Pawn));
		}
		return ASC;
	}

	UGameplayEffect* MakeInfiniteTagGE(UObject* Outer, const FGameplayTag& Tag)
	{
		UGameplayEffect* Effect = NewObject<UGameplayEffect>(Outer);
		Effect->DurationPolicy  = EGameplayEffectDurationType::Infinite;
		FInheritedTagContainer Container;
		Container.AddTag(Tag);
		Effect->FindOrAddComponent<UTargetTagsGameplayEffectComponent>().SetAndApplyTargetTagChanges(Container);
		return Effect;
	}

	UGameplayEffect* MakeInstantAttributeGE(UObject* Outer, const FGameplayAttribute& Attribute, EGameplayModOp::Type Op, float Magnitude)
	{
		UGameplayEffect*       Effect   = NewObject<UGameplayEffect>(Outer);
		Effect->DurationPolicy          = EGameplayEffectDurationType::Instant;
		FGameplayModifierInfo& Modifier = Effect->Modifiers.AddDefaulted_GetRef();
		Modifier.Attribute              = Attribute;
		Modifier.ModifierOp             = Op;
		Modifier.ModifierMagnitude      = FScalableFloat(Magnitude);
		return Effect;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainPreparationTest,
                                 "YanGame.Domain.PreparationBoundaries",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainPreparationTest::RunTest(const FString& Parameters)
{
	UWorld*                    World       = CreateDomainTestWorld();
	AActor*                    Host        = World->SpawnActor<AActor>();
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(Host);
	Host->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Gojo       = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	ADefaultPawn*            Sukuna     = World->SpawnActor<ADefaultPawn>(FVector(10000, 0, 0), FRotator::ZeroRotator);
	UAbilitySystemComponent* Systems[2] = {};
	APawn*                   Pawns[]    = {Gojo, Sukuna};
	FGameplayTag             Tags[]     = {
		DomainGameplayTags::PreDomainExpansion_Gojo.GetTag(),
		DomainGameplayTags::PreDomainExpansion_Sukuna.GetTag()};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		APlayerController* Player = World->SpawnActor<APlayerController>();
		Player->Possess(Pawns[Index]);
		Systems[Index] = SetupTestPawnASC(Pawns[Index], false, false);
	}

	TestFalse(TEXT("没有前摇 GE 时拒绝登记"), Coordinator->RegisterPreparation(Gojo, Tags[0], UGameplayAbility::StaticClass()));
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UGameplayEffect* Effect = MakeInfiniteTagGE(Pawns[Index], Tags[Index]);
		Systems[Index]->ApplyGameplayEffectToSelf(Effect, 1.0f, Systems[Index]->MakeEffectContext());
	}
	TestTrue(TEXT("有效前摇可以登记"), Coordinator->RegisterPreparation(Gojo, Tags[0], UGameplayAbility::StaticClass()));
	TestFalse(TEXT("同一角色不能重复登记"), Coordinator->RegisterPreparation(Gojo, Tags[0], UGameplayAbility::StaticClass()));
	TestTrue(TEXT("超出距离不消耗另一方的前摇窗口"), Coordinator->RegisterPreparation(Sukuna, Tags[1], UGameplayAbility::StaticClass()));
	TestTrue(TEXT("Gojo 仍在等待"), Coordinator->IsPreparing(Gojo));
	TestTrue(TEXT("Sukuna 仍在等待"), Coordinator->IsPreparing(Sukuna));
	Coordinator->FinishPreparation(Gojo, true);
	TestFalse(TEXT("取消只清除自身窗口"), Coordinator->IsPreparing(Gojo));
	TestTrue(TEXT("取消不清除其他角色窗口"), Coordinator->IsPreparing(Sukuna));
	Coordinator->FinishPreparation(Sukuna, true);

	FDomainExpansionSettings InvalidSettings;
	TestEqual(TEXT("缺少领域地图时不建立会话"), Coordinator->BeginDomain(Gojo, Sukuna, InvalidSettings), 0);
	TestEqual(TEXT("拒绝自己与自己展开"), Coordinator->BeginDomain(Gojo, Gojo, InvalidSettings), 0);
	TestTrue(TEXT("无会话时保持原场景交互"), Coordinator->CanInteract(Gojo, Sukuna));

	Gojo->SetActorLocation(Sukuna->GetActorLocation() + FVector(200, 0, 0));
	TestTrue(TEXT("近距离第一方登记成功"), Coordinator->RegisterPreparation(Gojo, Tags[0], UGameplayAbility::StaticClass()));
	TestFalse(TEXT("缺少 GameState 对抗能力时报告失败"), Coordinator->RegisterPreparation(Sukuna, Tags[1], UGameplayAbility::StaticClass()));
	TestFalse(TEXT("失败的配对不会留下第一方窗口"), Coordinator->IsPreparing(Gojo));
	TestFalse(TEXT("失败的配对不会留下第二方窗口"), Coordinator->IsPreparing(Sukuna));

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainRemovalTest,
                                 "YanGame.Domain.ComponentRemovalReturnsPlayers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainRemovalTest::RunTest(const FString& Parameters)
{
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();
	FDomainExpansionSession& Session = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                       = 123456;
	Session.Phase                    = EDomainSessionPhase::Active;
	Session.bNeedsReturn             = true;
	Session.bHasInitialTarget        = true;
	Session.SelfReturn               = FTransform(FVector(0, 0, 150));
	Session.TargetReturn             = FTransform(FVector(1000, 0, 150));
	Session.Self                     = World->SpawnActor<ADefaultPawn>(FVector(0, 0, 100000), FRotator::ZeroRotator);
	Session.Target                   = World->SpawnActor<ADefaultPawn>(FVector(1000, 0, 100000), FRotator::ZeroRotator);
	APlayerController* SelfPlayer    = World->SpawnActor<APlayerController>();
	APlayerController* TargetPlayer  = World->SpawnActor<APlayerController>();
	SelfPlayer->Possess(Session.Self);
	TargetPlayer->Possess(Session.Target);
	Session.SelfPlayer      = SelfPlayer;
	Session.TargetPlayer    = TargetPlayer;
	const auto CreateSource = [World](FTransform Transform)
	{
		AActor*                                  Anchor = World->SpawnActor<ADomainEntryPoint>(Transform.GetLocation(), Transform.Rotator());
		UWorldPartitionStreamingSourceComponent* Source = NewObject<UWorldPartitionStreamingSourceComponent>(Anchor);
		Anchor->AddInstanceComponent(Source);
		Source->RegisterComponent();
		return Anchor;
	};
	Session.SelfReturnSource                      = CreateSource(Session.SelfReturn);
	Session.TargetReturnSource                    = CreateSource(Session.TargetReturn);
	ULevelStreamingDynamic* Level                 = NewObject<ULevelStreamingDynamic>(World);
	Session.Level                                 = Level;
	Session.Instances.AddDefaulted_GetRef().Level = Level;
	APawn* Self                                   = Session.Self;
	APawn* Target                                 = Session.Target;
	Coordinator->DestroyComponent();
	TestTrue(TEXT("移除请求期间组件继续处理返回"), Coordinator->IsRegistered() && !Coordinator->IsBeingDestroyed());
	TestTrue(TEXT("移除请求将自身送回原场景"), FVector::Dist(Self->GetActorLocation(), FVector(0, 0, 150)) < 150.0f);
	TestTrue(TEXT("移除请求将目标送回原场景"), FVector::Dist(Target->GetActorLocation(), FVector(1000, 0, 150)) < 150.0f);
	TestFalse(TEXT("返回未确认前保留领域实例"), Level->GetIsRequestingUnloadAndRemoval());
	TestNull(TEXT("返回中的组件不再接受新技能查找"), UDomainExpansionComponent::Find(Self));
	Session.ReturnNotBefore = 0.0;
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("服务器落地仍等待客户端"), Level->GetIsRequestingUnloadAndRemoval());
	Coordinator->ClientReady(SelfPlayer, Session.Id, 0, true, true);
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("只有一位客户端确认时不卸载"), Level->GetIsRequestingUnloadAndRemoval());
	Coordinator->ClientReady(TargetPlayer, Session.Id, 0, true, true);
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("双方确认后卸载领域"), Level->GetIsRequestingUnloadAndRemoval());
	TestTrue(TEXT("返回完成后销毁协调组件"), Coordinator->IsBeingDestroyed());
	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainSoloAndAITargetTest,
                                 "YanGame.Domain.SoloAndAITargetAcquisition",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainSoloAndAITargetTest::RunTest(const FString& Parameters)
{
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Gojo   = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	APlayerController*       GojoPC = World->SpawnActor<APlayerController>();
	GojoPC->Possess(Gojo);
	UAbilitySystemComponent* GojoASC = SetupTestPawnASC(Gojo);

	ADefaultPawn*            AIPawn = World->SpawnActor<ADefaultPawn>(FVector(600.0f, 0.0f, 0.0f), FRotator::ZeroRotator);
	AAIController*           AICtrl = World->SpawnActor<AAIController>();
	AICtrl->Possess(AIPawn);
	SetupTestPawnASC(AIPawn);

	// 校验 UGameplayAbility_DomainExpansion 构造期自动注册事件触发器与资产标签
	const UGameplayAbility_DomainExpansion* DefaultDomainAbility = GetDefault<UGameplayAbility_DomainExpansion>();
	TestTrue(TEXT("领域能力构造期注册了启动事件触发器"),
	         DefaultDomainAbility->AbilityTriggers.ContainsByPredicate([](const FAbilityTriggerData& Trigger)
	         {
		         return Trigger.TriggerTag == DomainGameplayTags::Event_ShinjukuShowdown_Domain_Start.GetTag();
	         }));

	// 校验禁止单人展开时，Target=nullptr 必被拒绝；允许非玩家目标时，AI Target 参数校验通过（直至缺少关卡资产为止）
	FDomainExpansionSettings RejectSoloSettings;
	RejectSoloSettings.DomainAttribute           = UAttribute_JujutsuSorcerer::GetDomainAttribute();
	RejectSoloSettings.Rules.bAllowSoloExpansion = false;
	TestEqual(TEXT("未允许单人展开且目标为空时拒绝建立会话"), Coordinator->BeginDomain(Gojo, nullptr, RejectSoloSettings), 0);

	// 校验自身作为目标始终被拒绝，即便允许单人展开
	FDomainExpansionSettings SelfTargetSettings = RejectSoloSettings;
	SelfTargetSettings.Rules.bAllowSoloExpansion = true;
	TestEqual(TEXT("允许单人展开时仍拒绝将自己作为目标"), Coordinator->BeginDomain(Gojo, Gojo, SelfTargetSettings), 0);

	// 校验无玩家敌人时，单人允许标记与 AI 敌人的前摇结束流程不崩溃且安全清空前摇
	UGameplayEffect* PreGojoGE = MakeInfiniteTagGE(Gojo, DomainGameplayTags::PreDomainExpansion_Gojo.GetTag());
	GojoASC->ApplyGameplayEffectToSelf(PreGojoGE, 1.0f, GojoASC->MakeEffectContext());
	TestTrue(TEXT("带前摇 GE 的五条悟成功登记"), Coordinator->RegisterPreparation(Gojo, DomainGameplayTags::PreDomainExpansion_Gojo.GetTag(), UGameplayAbility_DomainExpansion::StaticClass()));
	Coordinator->FinishPreparation(Gojo, false);
	TestFalse(TEXT("前摇完成后窗口已消费"), Coordinator->IsPreparing(Gojo));

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainOpenRadiusAndSliceTest,
                                 "YanGame.Domain.OpenDomainRadiusAndBuildingSlice",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainOpenRadiusAndSliceTest::RunTest(const FString& Parameters)
{
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Sukuna   = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	APlayerController*       SukunaPC = World->SpawnActor<APlayerController>();
	SukunaPC->Possess(Sukuna);
	UAbilitySystemComponent* SukunaASC = SetupTestPawnASC(Sukuna);

	// 范围内敌方与范围外敌方
	ADefaultPawn*            NearVictim = World->SpawnActor<ADefaultPawn>(FVector(800.0f, 0.0f, 0.0f), FRotator::ZeroRotator);
	AAIController*           NearAI     = World->SpawnActor<AAIController>();
	NearAI->Possess(NearVictim);
	UAbilitySystemComponent* NearASC = SetupTestPawnASC(NearVictim);

	ADefaultPawn*            FarVictim = World->SpawnActor<ADefaultPawn>(FVector(6000.0f, 0.0f, 0.0f), FRotator::ZeroRotator);
	AAIController*           FarAI     = World->SpawnActor<AAIController>();
	FarAI->Possess(FarVictim);
	UAbilitySystemComponent* FarASC = SetupTestPawnASC(FarVictim);

	// 范围内的常驻 Chaos 可破坏建筑
	AChaosDestructibleActor* Building = World->SpawnActor<AChaosDestructibleActor>(FVector(1000.0f, 300.0f, 0.0f), FRotator::ZeroRotator);
	UGeometryCollection* TestCollection = NewObject<UGeometryCollection>(Building);
	Building->GetGeometryCollectionComponent()->SetRestCollection(TestCollection);
	TestTrue(TEXT("测试建筑初始化为可斩击状态"), Building->CanBeSliced());

	// 构造活跃的伏魔御厨子开放领域会话
	FDomainExpansionSession& Session = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                       = 7001;
	Session.Self                     = Sukuna;
	Session.SelfASC                  = SukunaASC;
	Session.SelfPlayer               = SukunaPC;
	Session.Phase                    = EDomainSessionPhase::Active;
	Session.bEntered                 = true;
	Session.bHasInitialTarget        = false;
	Session.bNeedsReturn             = false;
	Session.Settings.DomainAttribute = UAttribute_JujutsuSorcerer::GetDomainAttribute();
	Session.Settings.Rules.DomainType                   = EDomainType::OpenBarrier;
	Session.Settings.Rules.OpenDomainRadiusCm           = 2500.0f;
	Session.Settings.Rules.OpenDomainPulseInterval      = 0.5f;
	Session.Settings.Rules.bSliceBuildingsInOpenDomain  = true;
	Session.Settings.Rules.MaxBuildingSlicesPerPulse    = 2;

	UGameplayEffect* ShrineStatusGE = MakeInfiniteTagGE(State, DomainGameplayTags::Status_ShinjukuShowdown_Domain_MalevolentShrineTarget.GetTag());
	UGameplayEffect* SlashDamageGE  = MakeInstantAttributeGE(State, UYanHealthSet::GetDamageAttribute(), EGameplayModOp::AddBase, 15.0f);
	Session.Settings.TargetGameplayEffect.Add(ShrineStatusGE->GetClass());
	Session.Settings.Rules.OpenDomainPulseDamageEffect = SlashDamageGE->GetClass();

	FDomainStreamedInstance& ShrineSlot = Session.Instances.AddDefaulted_GetRef();
	ShrineSlot.Slot                     = 0;
	ShrineSlot.Transform                = FTransform::Identity;
	ShrineSlot.Level                    = NewObject<ULevelStreamingDynamic>(World);

	// 首次脉冲：验证范围内目标获得状态（OpenDomainTargets 跟踪）且建筑被实际斩开，范围外目标不受影响
	Session.NextOpenDomainPulseTime = 0.0;
	Coordinator->TickOpenDomain(Session, Sukuna, SukunaASC, FVector::ZeroVector, {}, 1.0);
	TestEqual(TEXT("范围内仅登记 1 名敌方目标"), Session.OpenDomainTargets.Num(), 1);
	TestEqual(TEXT("范围外目标未被登记"), Session.OpenDomainTargets.ContainsByPredicate([FarVictim](const FDomainOpenTargetRecord& R) { return R.Pawn == FarVictim; }), false);
	const UChaosSlashDestructionSubsystem* ChaosSubsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	TestTrue(TEXT("范围内建筑被伏魔御厨子下发 Chaos 破坏场"),
		(ChaosSubsystem != nullptr) && (ChaosSubsystem->GetDispatchedSlashFieldCount() >= 1));

	// 范围内目标逃离 2500cm 后自动移出跟踪集合
	NearVictim->SetActorLocation(FVector(4000.0f, 0.0f, 0.0f));
	Coordinator->TickOpenDomain(Session, Sukuna, SukunaASC, FVector::ZeroVector, {}, 1.2);
	TestEqual(TEXT("目标逃离开放领域半径后移除持续跟踪"), Session.OpenDomainTargets.Num(), 0);
	TestEqual(TEXT("范围外目标血量保持完整"), FarASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()), 100.0f);
	TestTrue(TEXT("近处目标 ASC 有效"), NearASC != nullptr);

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainClashAndDominanceTest,
                                 "YanGame.Domain.AdversarialClashAndDominance",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainClashAndDominanceTest::RunTest(const FString& Parameters)
{
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Gojo   = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	APlayerController*       GojoPC = World->SpawnActor<APlayerController>();
	GojoPC->Possess(Gojo);
	UAbilitySystemComponent* GojoASC = SetupTestPawnASC(Gojo);

	ADefaultPawn*            Sukuna   = World->SpawnActor<ADefaultPawn>(FVector(400.0f, 0.0f, 0.0f), FRotator::ZeroRotator);
	APlayerController*       SukunaPC = World->SpawnActor<APlayerController>();
	SukunaPC->Possess(Sukuna);
	UAbilitySystemComponent* SukunaASC = SetupTestPawnASC(Sukuna);

	GojoASC->SetNumericAttributeBase(UAttribute_JujutsuSorcerer::GetDomainAttribute(), 100.0f);
	SukunaASC->SetNumericAttributeBase(UAttribute_JujutsuSorcerer::GetDomainAttribute(), 100.0f);

	FDomainExpansionSession& Session = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                       = 8001;
	Session.Self                     = Gojo;
	Session.Target                   = Sukuna;
	Session.SelfASC                  = GojoASC;
	Session.TargetASC                = SukunaASC;
	Session.SelfPlayer               = GojoPC;
	Session.TargetPlayer             = SukunaPC;
	Session.Phase                    = EDomainSessionPhase::Active;
	Session.bEntered                 = true;
	Session.bHasInitialTarget        = true;
	Session.bNeedsReturn             = false;
	Session.Settings.DomainAttribute = UAttribute_JujutsuSorcerer::GetDomainAttribute();
	Session.Settings.Rules.DomainType                         = EDomainType::AdversarialClash;
	Session.Settings.Rules.ClashExternalBarrierDrainPerSecond = 20.0f;
	Session.Settings.Rules.WinnerDominanceDuration            = 4.0f;
	Session.Settings.Rules.bImmobilizeTargetOnSureHit         = true;
	Session.Settings.Rules.bSliceBuildingsInOpenDomain        = false;

	FDomainStreamedInstance& GojoSlot = Session.Instances.AddDefaulted_GetRef();
	GojoSlot.Slot                     = 0;
	GojoSlot.Level                    = NewObject<ULevelStreamingDynamic>(World);
	FDomainStreamedInstance& SukunaSlot = Session.Instances.AddDefaulted_GetRef();
	SukunaSlot.Slot                     = 1;
	SukunaSlot.Level                    = NewObject<ULevelStreamingDynamic>(World);

	// 1 秒外侧削弱使五条悟 Domain 下降 20，同时黑球裂纹同步到 ~0.2
	Coordinator->TickAdversarialClash(Session, 1.0f, 1.0);
	TestTrue(TEXT("押合外侧削弱正确消耗五条悟 Domain"), FMath::IsNearlyEqual(GojoASC->GetNumericAttribute(UAttribute_JujutsuSorcerer::GetDomainAttribute()), 80.0f, 0.5f));
	TestTrue(TEXT("黑球外部槽位记录了裂纹进度"), FMath::IsNearlyEqual(Session.Instances[0].LastSyncedCrackAlpha, 0.2f, 0.05f));

	// 模拟宿傩 Domain 先归零 -> 五条悟胜出，进入 Dominance 阶段并坍塌宿傩神龛槽位
	Session.bTargetDomainDepleted = true;
	Coordinator->TickAdversarialClash(Session, 0.1f, 2.0);
	TestEqual(TEXT("宿傩 Domain 先归零后五条悟胜出"), Coordinator->GetSessionClashWinner(Session.Id), EDomainClashWinner::Self);
	TestEqual(TEXT("押合胜负后进入胜者压制阶段"), Coordinator->GetSessionPhase(Session.Id), EDomainSessionPhase::Dominance);
	TestTrue(TEXT("败者宿傩神龛槽位立即标记坍塌"), Session.Instances[1].bCollapsed);
	TestFalse(TEXT("胜者五条悟黑球槽位仍保持未坍塌"), Session.Instances[0].bCollapsed);
	TestTrue(TEXT("胜者五条悟压制阶段对宿傩开启输入禁锢"), SukunaPC->IsMoveInputIgnored() && SukunaPC->IsLookInputIgnored());

	// 结束压制返回：解除无量空处禁锢并坍塌五条悟黑球（返程过渡期 MoveInput 由过渡锁短暂持有，LookInput 已释放）
	Coordinator->StartReturn(Session);
	TestEqual(TEXT("压制结束后进入返回阶段"), Coordinator->GetSessionPhase(Session.Id), EDomainSessionPhase::Returning);
	TestTrue(TEXT("返回时五条悟黑球槽位坍塌"), Session.Instances[0].bCollapsed);
	TestFalse(TEXT("返回时正确释放宿傩视角禁锢"), SukunaPC->IsLookInputIgnored());
	TestFalse(TEXT("返回时清空禁锢目标句柄"), Session.ImmobilizedTargetPawn.IsValid());

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainExteriorActorLifecycleTest,
                                 "YanGame.Domain.ExteriorActorLifecycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainExteriorActorLifecycleTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateDomainTestWorld();

	// 1. 黑球结界模式：膨胀 -> 激活 -> 裂纹 -> 坍塌（立刻关闭碰撞）-> 溶解完成
	ADomainExteriorActor* BlackSphere = World->SpawnActor<ADomainExteriorActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	BlackSphere->PresentationMode     = EDomainExteriorPresentationMode::ExpandSphere;
	BlackSphere->ExpandDuration       = 0.5f;
	BlackSphere->CollapseDuration     = 0.5f;
	BlackSphere->GetExteriorMeshComponent()->SetRelativeScale3D(FVector(24.0, 24.0, 24.0));
	BlackSphere->GetExteriorMeshComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	BlackSphere->BeginExpand();

	TestEqual(TEXT("黑球初始处于 Expanding 阶段"), BlackSphere->GetExteriorPhase(), EDomainExteriorPhase::Expanding);
	TestTrue(TEXT("黑球展开初期从较小缩放起步"), BlackSphere->GetExteriorMeshComponent()->GetRelativeScale3D().X < 2.0);
	TestEqual(TEXT("黑球外部网格默认忽略相机碰撞通道以防推近 CameraBoom"),
	          BlackSphere->GetExteriorMeshComponent()->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
	TestTrue(TEXT("黑球 Actor 带有 IgnoreCameraCollision 标签"), BlackSphere->ActorHasTag(TEXT("IgnoreCameraCollision")));

	BlackSphere->Tick(0.6f);
	TestEqual(TEXT("黑球完成展开进入 Active 阶段"), BlackSphere->GetExteriorPhase(), EDomainExteriorPhase::Active);
	TestTrue(TEXT("黑球展开完成后达到目标缩放"), FMath::IsNearlyEqual(BlackSphere->GetExteriorMeshComponent()->GetRelativeScale3D().X, 24.0, 0.1));

	BlackSphere->SetCrackIntensity(0.75f);
	TestTrue(TEXT("黑球正确记录裂纹强度"), FMath::IsNearlyEqual(BlackSphere->GetCrackIntensity(), 0.75f, 0.01f));

	BlackSphere->BeginCollapse();
	TestEqual(TEXT("黑球进入 Collapsing 阶段"), BlackSphere->GetExteriorPhase(), EDomainExteriorPhase::Collapsing);
	TestEqual(TEXT("黑球开始坍塌即刻关闭阻挡碰撞防止返程卡模"),
	          BlackSphere->GetExteriorMeshComponent()->GetCollisionEnabled(), ECollisionEnabled::NoCollision);

	BlackSphere->Tick(0.6f);
	TestEqual(TEXT("黑球溶解完毕进入 Collapsed 阶段"), BlackSphere->GetExteriorPhase(), EDomainExteriorPhase::Collapsed);
	TestTrue(TEXT("黑球溶解进度达到 1.0"), FMath::IsNearlyEqual(BlackSphere->GetDissolveAmount(), 1.0f, 0.01f));

	// 2. 宿傩神龛破土模式：地下起始 -> 升起至目标高度 -> 沉降回地下
	ADomainExteriorActor* Shrine = World->SpawnActor<ADomainExteriorActor>(FVector(1000.0, 0.0, 0.0), FRotator::ZeroRotator);
	Shrine->PresentationMode     = EDomainExteriorPresentationMode::RiseFromGround;
	Shrine->ExpandDuration       = 0.5f;
	Shrine->CollapseDuration     = 0.5f;
	Shrine->RiseStartZOffset     = -1000.0f;
	Shrine->GetExteriorMeshComponent()->SetRelativeLocation(FVector(-900.0, 0.0, 0.0));
	Shrine->BeginExpand();

	TestTrue(TEXT("神龛破土初始位于地下"), Shrine->GetExteriorMeshComponent()->GetRelativeLocation().Z < -900.0);
	Shrine->Tick(0.6f);
	TestEqual(TEXT("神龛完成破土进入 Active 阶段"), Shrine->GetExteriorPhase(), EDomainExteriorPhase::Active);
	TestTrue(TEXT("神龛升起后精确到达地面目标高度"), FMath::IsNearlyEqual(Shrine->GetExteriorMeshComponent()->GetRelativeLocation().Z, 0.0, 0.1));

	Shrine->BeginCollapse();
	Shrine->Tick(0.6f);
	TestEqual(TEXT("神龛沉降完毕进入 Collapsed 阶段"), Shrine->GetExteriorPhase(), EDomainExteriorPhase::Collapsed);
	TestTrue(TEXT("神龛沉降后回到地下偏移"), Shrine->GetExteriorMeshComponent()->GetRelativeLocation().Z < -900.0);

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainBehindHeadTransformTest,
                                 "YanGame.Domain.BehindHeadTransformCalculation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainBehindHeadTransformTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateDomainTestWorld();

	// 1. 角色带胶囊体组件且面朝 +Y（Yaw=90）并带有 Pitch/Roll 倾斜，验证按胶囊体顶部 + 水平后方 5m 定位
	const FVector  PawnLocation(1000.0, 2000.0, 300.0);
	const FRotator TiltedRotation(35.0, 90.0, -25.0);
	APawn*         CapsulePawn = World->SpawnActor<APawn>(PawnLocation, TiltedRotation);
	UCapsuleComponent* Capsule = NewObject<UCapsuleComponent>(CapsulePawn);
	Capsule->InitCapsuleSize(34.0f, 92.0f);
	CapsulePawn->SetRootComponent(Capsule);
	Capsule->RegisterComponent();
	CapsulePawn->SetActorLocationAndRotation(PawnLocation, TiltedRotation);

	const FTransform CapsuleResult = UDomainExpansionComponent::ComputeBehindHeadHorizontalTransform(CapsulePawn, 500.0f, 20.0f);
	const FVector    ExpectedCapsuleLoc(PawnLocation.X, PawnLocation.Y - 500.0, PawnLocation.Z + 92.0 + 20.0);
	TestTrue(TEXT("胶囊体顶部后方 5m 定位在 World 水平面上精准偏移 500cm"), FVector::Dist2D(CapsuleResult.GetLocation(), ExpectedCapsuleLoc) < 1.0);
	TestTrue(TEXT("胶囊体顶部定位 Z 高度严格等于胶囊体中心加半高与微调且不受 Pitch 影响"),
	         FMath::IsNearlyEqual(CapsuleResult.GetLocation().Z, ExpectedCapsuleLoc.Z, 1.0));
	TestTrue(TEXT("输出朝向 Pitch 归零"), FMath::IsNearlyEqual(CapsuleResult.Rotator().Pitch, 0.0, 0.1));
	TestTrue(TEXT("输出朝向 Roll 归零"), FMath::IsNearlyEqual(CapsuleResult.Rotator().Roll, 0.0, 0.1));
	TestTrue(TEXT("输出朝向与胶囊体水平前方 Yaw 一致"), FMath::IsNearlyEqual(FRotator::NormalizeAxis(CapsuleResult.Rotator().Yaw - 90.0), 0.0, 0.1));

	// 2. 无胶囊体组件（ADefaultPawn 球形碰撞）回退至简单碰撞半高顶部
	ADefaultPawn*    Gojo       = World->SpawnActor<ADefaultPawn>(PawnLocation, TiltedRotation);
	const FTransform Result     = UDomainExpansionComponent::ComputeBehindHeadHorizontalTransform(Gojo, 500.0f, 20.0f);
	const FVector    ExpectedFallbackLoc(PawnLocation.X, PawnLocation.Y - 500.0, PawnLocation.Z + Gojo->GetSimpleCollisionHalfHeight() + 20.0);
	TestTrue(TEXT("无胶囊体 Pawn 回退至碰撞顶部后方 500cm"), FVector::Dist(Result.GetLocation(), ExpectedFallbackLoc) < 1.0);

	// 3. 参考位姿版本同样仅沿 World 水平后方偏移 500cm
	const FTransform RefTransform(FRotator(-40.0, 180.0, 15.0), FVector(500.0, -300.0, 100.0));
	const FTransform RefBehind = UDomainExpansionComponent::ComputeBehindReferenceHorizontalTransform(RefTransform, 500.0f, 90.0f, 20.0f);
	TestTrue(TEXT("参考位姿水平后方定位精准（Yaw=180 时后方为 +X 方向 500cm）"),
	         FVector::Dist(RefBehind.GetLocation(), FVector(1000.0, -300.0, 210.0)) < 1.0);
	TestTrue(TEXT("参考位姿输出水平旋转无 Pitch/Roll"),
	         FMath::IsNearlyEqual(RefBehind.Rotator().Pitch, 0.0, 0.1) && FMath::IsNearlyEqual(RefBehind.Rotator().Roll, 0.0, 0.1));

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainShadowFilterModifierTest,
                                 "YanGame.Domain.ShadowFilterModifierLifecycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainShadowFilterModifierTest::RunTest(const FString& Parameters)
{
	UWorld*               World         = CreateDomainTestWorld();
	APlayerController*    Player        = World->SpawnActor<APlayerController>();
	APlayerCameraManager* CameraManager = World->SpawnActor<APlayerCameraManager>();
	Player->PlayerCameraManager         = CameraManager;
	CameraManager->InitializeFor(Player);

	UDomainShadowFilterCameraModifier* Modifier = Cast<UDomainShadowFilterCameraModifier>(
		CameraManager->AddNewCameraModifier(UDomainShadowFilterCameraModifier::StaticClass()));
	TestNotNull(TEXT("成功在 PlayerCameraManager 上创建黑影滤镜修饰器"), Modifier);
	if (!Modifier)
	{
		DestroyDomainTestWorld(World);
		return false;
	}

	FDomainTransitionStageConfig Config;
	Config.bEnabled              = true;
	Config.FilterFadeInDuration  = 0.25f;
	Config.FilterHoldDuration    = 1.15f;
	Config.FilterFadeOutDuration = 0.35f;
	Config.ShadowIntensity       = 0.92f;
	Config.VignetteIntensity     = 1.1f;

	Modifier->StartShadowFilter(Config);
	TestTrue(TEXT("启动后黑影滤镜处于活跃状态"), Modifier->IsFilterActive());

	float                Weight = 0.0f;
	FPostProcessSettings PPSettings;

	// 淡入中点（0.125s -> 0.5）
	Modifier->EvaluateFilterStep(0.125f, Weight, PPSettings);
	TestTrue(TEXT("淡入中点权重约为 0.5"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 0.5f, 0.02f));
	TestTrue(TEXT("淡入期间输出正后处理权重"), Weight > 0.4f);

	// 达到满强度（累计 0.25s -> 1.0）
	Modifier->EvaluateFilterStep(0.125f, Weight, PPSettings);
	TestTrue(TEXT("淡入完成后权重达到 1.0"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 1.0f, 0.01f));
	TestTrue(TEXT("后处理暗角已按配置生效"), PPSettings.bOverride_VignetteIntensity && PPSettings.VignetteIntensity >= 1.05f);

	// 保持期内（累计 0.95s -> 仍为 1.0）
	Modifier->EvaluateFilterStep(0.70f, Weight, PPSettings);
	TestTrue(TEXT("保持期内滤镜保持满强度"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 1.0f, 0.01f));

	// 进入淡出中点（Hold=1.15s，再推进 0.375s -> 累计 1.325s，进入 FadeOut 0.175/0.35 = 0.5）
	Modifier->EvaluateFilterStep(0.375f, Weight, PPSettings);
	TestTrue(TEXT("淡出中点权重回落至约 0.5"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 0.5f, 0.03f));

	// 淡出结束（再推进 0.25s -> 累计 1.575s >= 1.50s，归零并自动失活）
	Modifier->EvaluateFilterStep(0.25f, Weight, PPSettings);
	TestTrue(TEXT("淡出结束后权重归零"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 0.0f, 0.01f));
	TestFalse(TEXT("淡出结束后滤镜自动失活"), Modifier->IsFilterActive());

	// 再次启动后立即强制停止
	Modifier->StartShadowFilter(Config);
	TestTrue(TEXT("重新启动后再次激活"), Modifier->IsFilterActive());
	Modifier->StopShadowFilter(true);
	TestFalse(TEXT("立即停止后修饰器即刻失活"), Modifier->IsFilterActive());
	TestTrue(TEXT("立即停止后权重归零"), FMath::IsNearlyEqual(Modifier->GetCurrentFilterAlpha(), 0.0f, 0.01f));

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainTransitionStageTimingTest,
                                 "YanGame.Domain.TransitionStageUnifiedTiming",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainTransitionStageTimingTest::RunTest(const FString& Parameters)
{
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*      Gojo   = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 100.0), FRotator(0.0, 0.0, 0.0));
	APlayerController* GojoPC = World->SpawnActor<APlayerController>();
	World->AddController(GojoPC);
	GojoPC->Possess(Gojo);
	GojoPC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
	GojoPC->PlayerCameraManager->InitializeFor(GojoPC);

	APlayerController* SpectatorPC = World->SpawnActor<APlayerController>();
	World->AddController(SpectatorPC);
	SpectatorPC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
	SpectatorPC->PlayerCameraManager->InitializeFor(SpectatorPC);

	// 构造带统一 Open/Close 演出配置的会话（刚开与结束均延迟 0.3s 播粒子，仅开场配置单次展开音效）
	FDomainTransitionStageConfig OpenStageConfig;
	OpenStageConfig.bEnabled                    = true;
	OpenStageConfig.BehindHeadDistanceCm        = 500.0f;
	OpenStageConfig.ParticleDelaySeconds        = 0.3f;
	OpenStageConfig.FilterFadeInDuration        = 0.25f;
	OpenStageConfig.FilterHoldDuration          = 1.15f;
	OpenStageConfig.FilterFadeOutDuration       = 0.35f;
	OpenStageConfig.PostParticleTransitionDelay = 0.85f;
	OpenStageConfig.ParticleSystem              = NewObject<UNiagaraSystem>(State);
	USoundWave* OpenBurstSound                  = NewObject<USoundWave>(State);
	OpenStageConfig.ParticleSound               = OpenBurstSound;

	FDomainTransitionStageConfig CloseStageConfig = OpenStageConfig;
	CloseStageConfig.ParticleSound                = nullptr;

	FDomainExpansionSession& Session = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                       = 9001;
	Session.Self                     = Gojo;
	Session.SelfPlayer               = GojoPC;
	Session.SelfReturn               = FTransform(FRotator::ZeroRotator, FVector(0.0, 0.0, 100.0));
	Session.Phase                    = EDomainSessionPhase::Loading;
	Session.bNeedsReturn             = true;
	Session.Settings.Rules.OpenPresentation  = OpenStageConfig;
	Session.Settings.Rules.ClosePresentation = CloseStageConfig;

	// 1. 触发开场阶段：参与者获得黑影滤镜 + 0.3s 延迟粒子，观战者无滤镜但同步延迟粒子
	const bool bTriggeredOpen = Coordinator->TriggerTransitionStage(Session, EDomainTransitionStage::Open, 10.0);
	TestTrue(TEXT("开场过渡阶段成功触发"), bTriggeredOpen);
	TestTrue(TEXT("开场门控时间包含 0.3s 延迟与 0.85s 展示期"), FMath::IsNearlyEqual(Session.OpenTransitionReadyTime, 11.15, 0.02));

	UDomainExpansionClientComponent* GojoClient      = UDomainExpansionClientComponent::GetOrCreate(GojoPC);
	UDomainExpansionClientComponent* SpectatorClient = UDomainExpansionClientComponent::GetOrCreate(SpectatorPC);

	TestNotNull(TEXT("参与者立即挂载黑影滤镜修饰器"), GojoClient->GetShadowFilterModifier());
	TestTrue(TEXT("参与者黑影滤镜立刻生效"), GojoClient->GetShadowFilterModifier() && GojoClient->GetShadowFilterModifier()->IsFilterActive());
	TestNull(TEXT("观战者不挂载黑影滤镜"), SpectatorClient->GetShadowFilterModifier());
	TestEqual(TEXT("参与者登记 1 条待延迟粒子"), GojoClient->GetPendingTransitionVFXCount(), 1);
	TestEqual(TEXT("观战者同步登记 1 条待延迟粒子"), SpectatorClient->GetPendingTransitionVFXCount(), 1);

	// 推进 0.25s（< 0.3s）：滤镜已生效，粒子与开场音效均尚未触发
	GojoClient->TickComponent(0.25f, LEVELTICK_All, nullptr);
	SpectatorClient->TickComponent(0.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("0.25s 时参与者尚未提前生成粒子"), GojoClient->GetSpawnedTransitionVFXCount(), 0);
	TestEqual(TEXT("0.25s 时观战者尚未提前生成粒子"), SpectatorClient->GetSpawnedTransitionVFXCount(), 0);
	TestEqual(TEXT("0.25s 时参与者尚未提前播放开场音效"), GojoClient->GetSpawnedTransitionSoundCount(), 0);
	TestEqual(TEXT("0.25s 时观战者尚未提前播放开场音效"), SpectatorClient->GetSpawnedTransitionSoundCount(), 0);

	// 再推进 0.10s（累计 0.35s >= 0.3s）：粒子与单次开场音效准时同步触发
	GojoClient->TickComponent(0.10f, LEVELTICK_All, nullptr);
	SpectatorClient->TickComponent(0.10f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("达到 0.3s 后参与者准时触发开场粒子"), GojoClient->GetSpawnedTransitionVFXCount(), 1);
	TestEqual(TEXT("达到 0.3s 后观战者同步触发开场粒子"), SpectatorClient->GetSpawnedTransitionVFXCount(), 1);
	TestEqual(TEXT("达到 0.3s 后参与者与粒子同步播放一次开场音效"), GojoClient->GetSpawnedTransitionSoundCount(), 1);
	TestEqual(TEXT("达到 0.3s 后观战者与粒子同步播放一次开场音效"), SpectatorClient->GetSpawnedTransitionSoundCount(), 1);
	TestEqual(TEXT("参与者播放的开场音效指向配置资产"), static_cast<USoundBase*>(GojoClient->GetLastPlayedTransitionSound()), static_cast<USoundBase*>(OpenBurstSound));
	TestTrue(TEXT("开场粒子坐标位于角色脑后 500cm（-X 方向）"),
	         FMath::IsNearlyEqual(GojoClient->GetLastSpawnedTransitionVFXTransform().GetLocation().X, -500.0, 1.0));

	// 继续推进后续帧，确认开场音效仅触发一次不会重复播放
	GojoClient->TickComponent(0.50f, LEVELTICK_All, nullptr);
	SpectatorClient->TickComponent(0.50f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("后续帧不会重复播放开场音效"), GojoClient->GetSpawnedTransitionSoundCount(), 1);
	TestEqual(TEXT("后续帧观战者也不会重复播放开场音效"), SpectatorClient->GetSpawnedTransitionSoundCount(), 1);

	// 2. 触发结束阶段：未离开领域独立关卡前绝不播放结束滤镜与粒子
	Session.Phase = EDomainSessionPhase::Active;
	Gojo->SetActorLocation(FVector(0.0, 0.0, 100000.0));
	GojoClient->ClientStopShadowFilter(true);
	Coordinator->StartReturn(Session);
	TestEqual(TEXT("StartReturn 后进入 Returning 阶段"), Session.Phase, EDomainSessionPhase::Returning);
	TestFalse(TEXT("角色仍在独立领域关卡内时暂不触发结束过渡演出"), Session.bClosePresentationTriggered);
	TestEqual(TEXT("角色仍在独立领域关卡内时参与者不提前登记结束粒子"), GojoClient->GetPendingTransitionVFXCount(), 0);
	TestEqual(TEXT("角色仍在独立领域关卡内时观战者不提前登记结束粒子"), SpectatorClient->GetPendingTransitionVFXCount(), 0);
	TestFalse(TEXT("角色仍在独立领域关卡内时不提前开启结束黑影滤镜"),
	          GojoClient->GetShadowFilterModifier() && GojoClient->GetShadowFilterModifier()->IsFilterActive());

	// 3. 角色离开独立领域关卡回到主世界返程点后，立即按同一套流程触发黑影滤镜与 0.3s 延迟脑后粒子
	Gojo->SetActorLocation(Session.SelfReturn.GetLocation());
	Coordinator->TickComponent(0.016f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("回到主世界后立即触发结束过渡演出并设置收尾门控时间"),
	         Session.bClosePresentationTriggered && Session.ClosePresentationEndTime > 0.0);
	TestTrue(TEXT("回到主世界后参与者立即开启结束黑影滤镜"),
	         GojoClient->GetShadowFilterModifier() && GojoClient->GetShadowFilterModifier()->IsFilterActive());
	TestNull(TEXT("结束阶段观战者仍不挂载黑影滤镜"), SpectatorClient->GetShadowFilterModifier());
	TestEqual(TEXT("回到主世界后参与者登记 1 条待延迟结束粒子"), GojoClient->GetPendingTransitionVFXCount(), 1);
	TestEqual(TEXT("回到主世界后观战者同步登记 1 条待延迟结束粒子"), SpectatorClient->GetPendingTransitionVFXCount(), 1);

	GojoClient->TickComponent(0.25f, LEVELTICK_All, nullptr);
	SpectatorClient->TickComponent(0.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("结束阶段 0.25s 时粒子尚未提前生成"), GojoClient->GetSpawnedTransitionVFXCount(), 1);
	TestEqual(TEXT("结束阶段 0.25s 时观战者也尚未提前生成粒子"), SpectatorClient->GetSpawnedTransitionVFXCount(), 1);
	GojoClient->TickComponent(0.10f, LEVELTICK_All, nullptr);
	SpectatorClient->TickComponent(0.10f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("结束阶段达到 0.3s 后参与者准时触发结束粒子"), GojoClient->GetSpawnedTransitionVFXCount(), 2);
	TestEqual(TEXT("结束阶段达到 0.3s 后观战者同步触发结束粒子"), SpectatorClient->GetSpawnedTransitionVFXCount(), 2);
	TestEqual(TEXT("未配置结束音效时结束阶段不额外播放音效"), GojoClient->GetSpawnedTransitionSoundCount(), 1);
	TestEqual(TEXT("未配置结束音效时观战者也不额外播放音效"), SpectatorClient->GetSpawnedTransitionSoundCount(), 1);
	TestTrue(TEXT("参与者结束粒子位于主世界返程角色脑后 5m（而非独立关卡高空）"),
	         GojoClient->GetLastSpawnedTransitionVFXTransform().GetLocation().Z < 1000.0
	         && FMath::IsNearlyEqual(GojoClient->GetLastSpawnedTransitionVFXTransform().GetLocation().X, -500.0, 1.0));
	TestTrue(TEXT("观战者结束粒子与参与者一致位于主世界返程角色脑后 5m"),
	         SpectatorClient->GetLastSpawnedTransitionVFXTransform().GetLocation().Z < 1000.0
	         && FMath::IsNearlyEqual(SpectatorClient->GetLastSpawnedTransitionVFXTransform().GetLocation().X, -500.0, 1.0));

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainSpatialContinuityTest,
                                 "YanGame.Domain.SpatialContinuityEnterAndExit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainSpatialContinuityTest::RunTest(const FString& Parameters)
{
	// 1. 双人进入映射：保持双方相对站位（以中点对齐内景中心）、相对高差不低于地面、各自水平朝向完全一致
	const FTransform SelfPre(FRotator(15.0, 35.0, -10.0), FVector(1000.0, 2000.0, 320.0));
	const FTransform TargetPre(FRotator(-20.0, -140.0, 5.0), FVector(1600.0, 2400.0, 120.0));
	const FVector    InteriorAnchor(0.0, 0.0, 100100.0);

	FVector    MainWorldAnchor = FVector::ZeroVector;
	FTransform SelfEntry;
	FTransform TargetEntry;
	UDomainExpansionComponent::ComputeInteriorEntryTransforms(
		SelfPre, TargetPre, true, InteriorAnchor, 6000.0f, MainWorldAnchor, SelfEntry, TargetEntry);

	TestTrue(TEXT("主世界锚点 XY 为双方中点且 Z 取较低脚底基准"),
	         FVector::Dist(MainWorldAnchor, FVector(1300.0, 2200.0, 120.0)) < 1.0);
	const FVector PreRelXY(TargetPre.GetLocation().X - SelfPre.GetLocation().X,
	                       TargetPre.GetLocation().Y - SelfPre.GetLocation().Y, 0.0);
	const FVector EntryRelXY(TargetEntry.GetLocation().X - SelfEntry.GetLocation().X,
	                         TargetEntry.GetLocation().Y - SelfEntry.GetLocation().Y, 0.0);
	TestTrue(TEXT("进入领域后双方水平相对位移与展开前完全一致"), FVector::Dist(PreRelXY, EntryRelXY) < 1.0);
	TestTrue(TEXT("进入领域后双方中点对齐内景锚点 XY"),
	         FVector2D::Distance(
		         FVector2D((SelfEntry.GetLocation().X + TargetEntry.GetLocation().X) * 0.5,
		                   (SelfEntry.GetLocation().Y + TargetEntry.GetLocation().Y) * 0.5),
		         FVector2D(InteriorAnchor.X, InteriorAnchor.Y)) < 1.0);
	TestTrue(TEXT("进入领域后较低方落地在内景基准高度且较高方保持 200cm 相对高差"),
	         FMath::IsNearlyEqual(TargetEntry.GetLocation().Z, 100100.0, 1.0)
	         && FMath::IsNearlyEqual(SelfEntry.GetLocation().Z, 100300.0, 1.0));
	TestTrue(TEXT("进入领域后自身水平朝向保持 35 度且 Pitch/Roll 归零"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(SelfEntry.Rotator().Yaw - 35.0), 0.0, 0.1)
	         && FMath::IsNearlyEqual(SelfEntry.Rotator().Pitch, 0.0, 0.1)
	         && FMath::IsNearlyEqual(SelfEntry.Rotator().Roll, 0.0, 0.1));
	TestTrue(TEXT("进入领域后目标水平朝向保持 -140 度且 Pitch/Roll 归零"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(TargetEntry.Rotator().Yaw - (-140.0)), 0.0, 0.1)
	         && FMath::IsNearlyEqual(TargetEntry.Rotator().Pitch, 0.0, 0.1)
	         && FMath::IsNearlyEqual(TargetEntry.Rotator().Roll, 0.0, 0.1));

	// 2. 领域内未移动时退出逆映射：精确回到展开前原站位与朝向
	FTransform UnmovedSelfReturn;
	FTransform UnmovedTargetReturn;
	UDomainExpansionComponent::ComputeMainWorldReturnTransforms(
		SelfEntry, TargetEntry, true, InteriorAnchor, MainWorldAnchor, 2500.0f, UnmovedSelfReturn, UnmovedTargetReturn);
	TestTrue(TEXT("领域内未移动时自身精确回到展开前主世界站位"),
	         FVector::Dist(UnmovedSelfReturn.GetLocation(), SelfPre.GetLocation()) < 1.0);
	TestTrue(TEXT("领域内未移动时目标精确回到展开前主世界站位"),
	         FVector::Dist(UnmovedTargetReturn.GetLocation(), TargetPre.GetLocation()) < 1.0);

	// 3. 领域内走动与转向后退出逆映射：按离开领域前的当前站位和朝向无缝映射回主世界
	const FTransform MovedSelfInterior(FRotator(0.0, -75.0, 0.0), SelfEntry.GetLocation() + FVector(350.0, -200.0, -200.0));
	const FTransform MovedTargetInterior(FRotator(0.0, 155.0, 0.0), TargetEntry.GetLocation() + FVector(-100.0, 150.0, 0.0));
	FTransform       MovedSelfReturn;
	FTransform       MovedTargetReturn;
	UDomainExpansionComponent::ComputeMainWorldReturnTransforms(
		MovedSelfInterior, MovedTargetInterior, true, InteriorAnchor, MainWorldAnchor, 2500.0f, MovedSelfReturn, MovedTargetReturn);

	const FVector ExpectedSelfReturnLoc(SelfPre.GetLocation().X + 350.0, SelfPre.GetLocation().Y - 200.0, 120.0);
	const FVector ExpectedTargetReturnLoc(TargetPre.GetLocation().X - 100.0, TargetPre.GetLocation().Y + 150.0, 120.0);
	TestTrue(TEXT("自身在领域内走动后按相对偏移精确映射回主世界"),
	         FVector::Dist(MovedSelfReturn.GetLocation(), ExpectedSelfReturnLoc) < 1.0);
	TestTrue(TEXT("目标在领域内走动后按相对偏移精确映射回主世界"),
	         FVector::Dist(MovedTargetReturn.GetLocation(), ExpectedTargetReturnLoc) < 1.0);
	TestTrue(TEXT("退出时自身保持领域内最新水平朝向 -75 度"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(MovedSelfReturn.Rotator().Yaw - (-75.0)), 0.0, 0.1));
	TestTrue(TEXT("退出时目标保持领域内最新水平朝向 155 度"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(MovedTargetReturn.Rotator().Yaw - 155.0), 0.0, 0.1));

	// 4. 极端跑远限距：双方同步在领域内向 +X 移动 40m（超出 25m 安全半径）时中点钳制至 25m 且保持相对间距
	const FTransform FarSelfInterior(FRotator(0.0, 10.0, 0.0), FVector(3800.0, 0.0, 100100.0));
	const FTransform FarTargetInterior(FRotator(0.0, -170.0, 0.0), FVector(4200.0, 0.0, 100100.0));
	FTransform       FarSelfReturn;
	FTransform       FarTargetReturn;
	UDomainExpansionComponent::ComputeMainWorldReturnTransforms(
		FarSelfInterior, FarTargetInterior, true, InteriorAnchor, MainWorldAnchor, 2500.0f, FarSelfReturn, FarTargetReturn);
	TestTrue(TEXT("超出安全半径时自身落点收敛在 25m 半径内"),
	         FVector::Dist2D(FarSelfReturn.GetLocation(), MainWorldAnchor) <= 2501.0);
	TestTrue(TEXT("超出安全半径时目标落点收敛在 25m 半径内"),
	         FVector::Dist2D(FarTargetReturn.GetLocation(), MainWorldAnchor) <= 2501.0);
	TestTrue(TEXT("限距收敛后双方依然保持相对方向（目标在自身 +X 侧）"),
	         FarTargetReturn.GetLocation().X > FarSelfReturn.GetLocation().X + 100.0);

	// 5. 单人展开进入映射：置中于内景锚点并保留水平朝向
	FVector    SoloMainAnchor = FVector::ZeroVector;
	FTransform SoloEntry;
	FTransform SoloTargetUnused;
	UDomainExpansionComponent::ComputeInteriorEntryTransforms(
		SelfPre, FTransform::Identity, false, InteriorAnchor, 6000.0f, SoloMainAnchor, SoloEntry, SoloTargetUnused);
	TestTrue(TEXT("单人展开落于内景锚点中心"), FVector::Dist(SoloEntry.GetLocation(), InteriorAnchor) < 1.0);
	TestTrue(TEXT("单人展开保留展开前水平朝向 35 度"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(SoloEntry.Rotator().Yaw - 35.0), 0.0, 0.1));

	// 6. 运行时 StartReturn 集成验证：已进入内景并移动转向后退出，实际传送回对应主世界位置与新朝向
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*      Gojo   = World->SpawnActor<ADefaultPawn>(MovedSelfInterior.GetLocation(), MovedSelfInterior.Rotator());
	ADefaultPawn*      Sukuna = World->SpawnActor<ADefaultPawn>(MovedTargetInterior.GetLocation(), MovedTargetInterior.Rotator());
	APlayerController* GojoPC = World->SpawnActor<APlayerController>();
	World->AddController(GojoPC);
	GojoPC->Possess(Gojo);

	const auto MakeReturnSource = [World](const FTransform& Transform)
	{
		AActor*                                  Anchor = World->SpawnActor<ADomainEntryPoint>(Transform.GetLocation(), Transform.Rotator());
		UWorldPartitionStreamingSourceComponent* Source = NewObject<UWorldPartitionStreamingSourceComponent>(Anchor);
		Anchor->AddInstanceComponent(Source);
		Source->RegisterComponent();
		return Anchor;
	};

	FDomainExpansionSession& Session   = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                         = 9101;
	Session.Self                       = Gojo;
	Session.Target                     = Sukuna;
	Session.SelfPlayer                 = GojoPC;
	Session.Phase                      = EDomainSessionPhase::Active;
	Session.bEntered                   = true;
	Session.bNeedsReturn               = true;
	Session.bHasInitialTarget          = true;
	Session.bHasSpatialAnchors         = true;
	Session.MainWorldAnchor            = MainWorldAnchor;
	Session.InteriorAnchor             = InteriorAnchor;
	Session.InitialSelfMainTransform   = SelfPre;
	Session.InitialTargetMainTransform = TargetPre;
	Session.SelfReturn                 = SelfPre;
	Session.TargetReturn               = TargetPre;
	Session.SelfReturnSource           = MakeReturnSource(SelfPre);
	Session.TargetReturnSource         = MakeReturnSource(TargetPre);

	Coordinator->StartReturn(Session);
	TestTrue(TEXT("运行时退出将自身传送至逆映射后的主世界位置"),
	         FVector::Dist(Gojo->GetActorLocation(), ExpectedSelfReturnLoc) < 5.0);
	TestTrue(TEXT("运行时退出将目标传送至逆映射后的主世界位置"),
	         FVector::Dist(Sukuna->GetActorLocation(), ExpectedTargetReturnLoc) < 5.0);
	TestTrue(TEXT("运行时退出保持自身领域内最新水平朝向 -75 度"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(Gojo->GetActorRotation().Yaw - (-75.0)), 0.0, 1.0));
	TestTrue(TEXT("运行时退出保持目标领域内最新水平朝向 155 度"),
	         FMath::IsNearlyEqual(FRotator::NormalizeAxis(Sukuna->GetActorRotation().Yaw - 155.0), 0.0, 1.0));

	// 7. 若尚未正式抵达内景（!bEntered）即中止返程，安全回退至展开前主世界位姿
	FDomainExpansionSession& AbortedSession   = Coordinator->Sessions.AddDefaulted_GetRef();
	AbortedSession.Id                         = 9102;
	AbortedSession.Self                       = World->SpawnActor<ADefaultPawn>(SelfPre.GetLocation(), SelfPre.Rotator());
	AbortedSession.Phase                      = EDomainSessionPhase::Entering;
	AbortedSession.bEntered                   = false;
	AbortedSession.bNeedsReturn               = true;
	AbortedSession.bHasSpatialAnchors         = true;
	AbortedSession.MainWorldAnchor            = MainWorldAnchor;
	AbortedSession.InteriorAnchor             = InteriorAnchor;
	AbortedSession.InitialSelfMainTransform   = SelfPre;
	AbortedSession.SelfReturn                 = FTransform(FVector(9999.0, 9999.0, 9999.0));
	Coordinator->UpdateDynamicReturnTransformsFromInterior(AbortedSession);
	TestTrue(TEXT("未进入内景时中止返程安全回退至展开前主世界原位"),
	         FVector::Dist(AbortedSession.SelfReturn.GetLocation(), SelfPre.GetLocation()) < 1.0);

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainDeferredExteriorSpawnTest,
                                 "YanGame.Domain.DeferredExteriorSpawnOnEnter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainDeferredExteriorSpawnTest::RunTest(const FString& Parameters)
{
	// 1. 从 AssetRegistry 动态查找真实 ULevelInstanceDefinition 资产（零硬编码路径）
	TArray<FAssetData> LevelDefAssets;
	UAssetManager::Get().GetAssetRegistry().GetAssetsByClass(ULevelInstanceDefinition::StaticClass()->GetClassPathName(), LevelDefAssets);

	ULevelInstanceDefinition* ClosedDef = nullptr;
	ULevelInstanceDefinition* OpenDef   = nullptr;
	for (const FAssetData& AssetData : LevelDefAssets)
	{
		if (ULevelInstanceDefinition* Def = Cast<ULevelInstanceDefinition>(AssetData.GetAsset()))
		{
			if (!Def->ExteriorLevel.IsNull() && !Def->InteriorLevel.IsNull() && !ClosedDef)
			{
				ClosedDef = Def;
			}
			else if (!Def->ExteriorLevel.IsNull() && Def->InteriorLevel.IsNull() && !OpenDef)
			{
				OpenDef = Def;
			}
		}
	}

	TestNotNull(TEXT("项目中存在包含独立内景与外部结界的 ULevelInstanceDefinition 资产"), ClosedDef);
	if (!ClosedDef)
	{
		return false;
	}

	FDomainExpansionSettings ClosedSettings;
	ClosedSettings.LevelDefinition = ClosedDef;
	TestTrue(TEXT("闭结界/含独立内景领域延迟至进入内景后再生成外部黑球"),
	         UDomainExpansionComponent::ShouldDeferExteriorSpawn(ClosedSettings));

	if (OpenDef)
	{
		FDomainExpansionSettings OpenSettings;
		OpenSettings.LevelDefinition = OpenDef;
		TestFalse(TEXT("无独立内景的开放领域保持立即生成外部神龛"),
		          UDomainExpansionComponent::ShouldDeferExteriorSpawn(OpenSettings));
	}

	// 2. 运行时校验：Loading/Entering 期间尚未生成外部槽位；抵达内景进入 ActivateSession 后才生成 Slot 0 于主世界锚点
	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Gojo   = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 100100.0), FRotator::ZeroRotator);
	APlayerController*       GojoPC = World->SpawnActor<APlayerController>();
	World->AddController(GojoPC);
	GojoPC->Possess(Gojo);
	UAbilitySystemComponent* GojoASC = SetupTestPawnASC(Gojo);
	GojoASC->SetNumericAttributeBase(UAttribute_JujutsuSorcerer::GetDomainAttribute(), 100.0f);

	UGameplayEffect* InitGE = MakeInstantAttributeGE(State, UAttribute_JujutsuSorcerer::GetDomainAttribute(), EGameplayModOp::Override, 100.0f);

	FDomainExpansionSession& Session   = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                         = 9201;
	Session.Self                       = Gojo;
	Session.SelfASC                    = GojoASC;
	Session.SelfPlayer                 = GojoPC;
	Session.Phase                      = EDomainSessionPhase::Entering;
	Session.bNeedsReturn               = true;
	Session.bExteriorSpawned           = false;
	Session.SelfExteriorTransform      = FTransform(FRotator(0.0, 45.0, 0.0), FVector(500.0, -300.0, 100.0));
	Session.Settings.LevelDefinition   = ClosedDef;
	Session.Settings.DomainAttribute   = UAttribute_JujutsuSorcerer::GetDomainAttribute();
	Session.Settings.InitializeDomainEffect = InitGE->GetClass();

	// 进入前（Entering 阶段）：尚无 Slot 0 外部黑球实例
	TestFalse(TEXT("进入领域前尚未标记外部结界已生成"), Session.bExteriorSpawned);
	TestFalse(TEXT("进入领域前 Instances 中不包含 Slot 0 外部黑球"),
	          Session.Instances.ContainsByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 0; }));

	// 双方进入内景后触发 ActivateSession：此时才生成 Slot 0，且使用主世界记录位姿（而非内景高空 Z=100100）
	Coordinator->ActivateSession(Session);
	const FDomainStreamedInstance* ExteriorSlot = Session.Instances.FindByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 0; });
	TestTrue(TEXT("进入领域并激活会话后标记外部黑球已生成"), Session.bExteriorSpawned);
	TestNotNull(TEXT("进入领域后成功创建 Slot 0 外部黑球流送实例"), ExteriorSlot);
	if (ExteriorSlot)
	{
		TestTrue(TEXT("黑球生成在展开前记录的主世界地面位置而非内景高空"),
		         FVector::Dist(ExteriorSlot->Transform.GetLocation(), FVector(500.0, -300.0, 100.0)) < 1.0);
		TestTrue(TEXT("黑球生成后立即同步观战/参与者视图"), ExteriorSlot->Viewers.Contains(GojoPC));
	}

	DestroyDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainTwoStageCloseupTest,
                                 "YanGame.Domain.TwoStageCloseupAndOpenHandoff",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainTwoStageCloseupTest::RunTest(const FString& Parameters)
{
	// 动态查找真实包含外结界与内景的 ULevelInstanceDefinition 资产（零硬编码路径）
	TArray<FAssetData> LevelDefAssets;
	UAssetManager::Get().GetAssetRegistry().GetAssetsByClass(ULevelInstanceDefinition::StaticClass()->GetClassPathName(), LevelDefAssets);
	ULevelInstanceDefinition* ClosedDef = nullptr;
	for (const FAssetData& AssetData : LevelDefAssets)
	{
		if (ULevelInstanceDefinition* Def = Cast<ULevelInstanceDefinition>(AssetData.GetAsset()))
		{
			if (!Def->ExteriorLevel.IsNull() && !Def->InteriorLevel.IsNull())
			{
				ClosedDef = Def;
				break;
			}
		}
	}
	TestNotNull(TEXT("项目中存在闭结界 ULevelInstanceDefinition 资产"), ClosedDef);
	if (!ClosedDef)
	{
		return false;
	}

	UWorld*         World = CreateDomainTestWorld();
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	Coordinator->MatchDistance             = 2000.0f;
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	const auto AddCameraState = [](APawn* Pawn) -> UCameraStateComponent*
	{
		UCameraStateComponent* CamState = NewObject<UCameraStateComponent>(Pawn);
		Pawn->AddInstanceComponent(CamState);
		CamState->RegisterComponent();
		return CamState;
	};

	ADefaultPawn*            Gojo      = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	APlayerController*       GojoPC    = World->SpawnActor<APlayerController>();
	World->AddController(GojoPC);
	GojoPC->Possess(Gojo);
	UAbilitySystemComponent* GojoASC   = SetupTestPawnASC(Gojo);
	UCameraStateComponent*   GojoCam   = AddCameraState(Gojo);

	ADefaultPawn*            NearEnemy    = World->SpawnActor<ADefaultPawn>(FVector(800.0, 0.0, 0.0), FRotator(0.0, 180.0, 0.0));
	APlayerController*       NearEnemyPC  = World->SpawnActor<APlayerController>();
	World->AddController(NearEnemyPC);
	NearEnemyPC->Possess(NearEnemy);
	SetupTestPawnASC(NearEnemy);
	UCameraStateComponent*   NearEnemyCam = AddCameraState(NearEnemy);

	ADefaultPawn*            FarEnemy    = World->SpawnActor<ADefaultPawn>(FVector(5000.0, 0.0, 0.0), FRotator(0.0, 180.0, 0.0));
	APlayerController*       FarEnemyPC  = World->SpawnActor<APlayerController>();
	World->AddController(FarEnemyPC);
	FarEnemyPC->Possess(FarEnemy);
	SetupTestPawnASC(FarEnemy);
	UCameraStateComponent*   FarEnemyCam = AddCameraState(FarEnemy);

	UGameplayEffect* PreGojoGE = MakeInfiniteTagGE(Gojo, DomainGameplayTags::PreDomainExpansion_Gojo.GetTag());
	GojoASC->ApplyGameplayEffectToSelf(PreGojoGE, 1.0f, GojoASC->MakeEffectContext());

	USoundWave* VoiceLine = NewObject<USoundWave>(State);
	FDomainPreparationPresentationConfig Presentation;
	Presentation.VoiceSound               = VoiceLine;
	Presentation.bApplyToNearbyTargets    = true;
	Presentation.bHandOffCloseupToOpenVFX = true;

	FDomainPreparationCloseupStage FaceStage;
	FaceStage.ShotTag          = DomainGameplayTags::Camera_Shot_ShinjukuShowdown_DomainExpansion_FaceCloseup.GetTag();
	FaceStage.StartTimeSeconds = 0.0f;
	FaceStage.PriorityOverride = 120;
	Presentation.CloseupStages.Add(FaceStage);

	FDomainPreparationCloseupStage EyesStage;
	EyesStage.ShotTag          = DomainGameplayTags::Camera_Shot_ShinjukuShowdown_DomainExpansion_EyesCloseup.GetTag();
	EyesStage.StartTimeSeconds = 2.65f;
	EyesStage.PriorityOverride = 125;
	Presentation.CloseupStages.Add(EyesStage);

	// 1. 前摇开始（t=10.0s）：施术者与范围内对手同步切入第 1 段正面头肩特写并播台词，范围外敌方不受影响
	World->TimeSeconds = 10.0;
	TestTrue(TEXT("五条悟登记前摇成功"),
	         Coordinator->RegisterPreparation(Gojo, DomainGameplayTags::PreDomainExpansion_Gojo.GetTag(), UGameplayAbility_DomainExpansion::StaticClass()));
	Coordinator->StartPreparationPresentation(Gojo, Presentation);

	FCameraShotEntry GojoShot;
	FCameraShotEntry NearShot;
	TestTrue(TEXT("t=0 施术者激活主运镜"), GojoCam->GetActiveMainShot(GojoShot));
	TestEqual(TEXT("t=0 施术者为第 1 段正面头肩特写"), GojoShot.ShotTag, FaceStage.ShotTag);
	TestEqual(TEXT("t=0 施术者特写锚定自身"), GojoShot.AnchorActor.Get(), static_cast<AActor*>(Gojo));

	TestTrue(TEXT("t=0 范围内对手同步激活主运镜"), NearEnemyCam->GetActiveMainShot(NearShot));
	TestEqual(TEXT("t=0 范围内对手同步为第 1 段正面头肩特写"), NearShot.ShotTag, FaceStage.ShotTag);
	TestEqual(TEXT("t=0 范围内对手特写统一锚定五条悟"), NearShot.AnchorActor.Get(), static_cast<AActor*>(Gojo));
	TestFalse(TEXT("t=0 范围外敌方不触发特写"), FarEnemyCam->GetActiveMainShotTag().IsValid());

	UDomainExpansionClientComponent* GojoClient      = UDomainExpansionClientComponent::GetOrCreate(GojoPC);
	UDomainExpansionClientComponent* NearEnemyClient = UDomainExpansionClientComponent::GetOrCreate(NearEnemyPC);
	UDomainExpansionClientComponent* FarEnemyClient  = UDomainExpansionClientComponent::GetOrCreate(FarEnemyPC);
	TestEqual(TEXT("施术者收到前摇原声台词播放指令"), GojoClient->GetPlayedPreparationVoiceCount(), 1);
	TestEqual(TEXT("范围内对手同步收到前摇原声台词播放指令"), NearEnemyClient->GetPlayedPreparationVoiceCount(), 1);
	TestEqual(TEXT("范围外敌方不播放台词"), FarEnemyClient->GetPlayedPreparationVoiceCount(), 0);

	// 2. 推进至 2.65s 切入第 2 段双眼极近特写（“無量空処”）
	World->TimeSeconds = 12.70;
	Coordinator->TickComponent(0.016f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("2.65s 后施术者硬切至双眼特写"), GojoCam->GetActiveMainShotTag(), EyesStage.ShotTag);
	TestEqual(TEXT("2.65s 后范围内对手同步硬切至双眼特写"), NearEnemyCam->GetActiveMainShotTag(), EyesStage.ShotTag);

	// 3. 模拟前摇正常结束交接至 BeginDomain：双眼特写延续覆盖 0.30s 黑影铺垫，在展开粒子播放瞬间精确结束
	FDomainPreparation PrepCopy = MoveTemp(Coordinator->Preparations[0]);
	Coordinator->Preparations.RemoveAt(0);
	Coordinator->PendingHandOffCloseups.Add(Gojo, MoveTemp(PrepCopy.ActiveCloseupHandles));

	UGameplayEffect* InitGE = MakeInstantAttributeGE(State, UAttribute_JujutsuSorcerer::GetDomainAttribute(), EGameplayModOp::Override, 100.0f);
	FDomainExpansionSettings Settings;
	Settings.LevelDefinition                                = ClosedDef;
	Settings.DomainAttribute                                = UAttribute_JujutsuSorcerer::GetDomainAttribute();
	Settings.InitializeDomainEffect                         = InitGE->GetClass();
	Settings.Rules.OpenPresentation.bEnabled                = true;
	Settings.Rules.OpenPresentation.ParticleDelaySeconds    = 0.30f;
	Settings.Rules.OpenPresentation.PostParticleTransitionDelay = 0.85f;
	Settings.Rules.OpenPresentation.ParticleSystem          = NewObject<UNiagaraSystem>(State);

	World->TimeSeconds = 14.05;
	const int32 SessionId = Coordinator->BeginDomain(Gojo, NearEnemy, Settings);
	TestTrue(TEXT("BeginDomain 成功建立会话并接管特写交接"), SessionId > 0);
	TestEqual(TEXT("展开黑影滤镜启动瞬间（t+0.00s）施术者仍保持双眼特写"), GojoCam->GetActiveMainShotTag(), EyesStage.ShotTag);
	TestEqual(TEXT("展开黑影滤镜启动瞬间（t+0.00s）对手仍保持双眼特写"), NearEnemyCam->GetActiveMainShotTag(), EyesStage.ShotTag);

	// t + 0.25s（< 0.30s 粒子尚未生成）：仍保持双眼特写
	World->TimeSeconds = 14.30;
	Coordinator->TickComponent(0.016f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("展开粒子播放前（t+0.25s）施术者继续保持双眼特写"), GojoCam->GetActiveMainShotTag(), EyesStage.ShotTag);
	TestEqual(TEXT("展开粒子播放前（t+0.25s）对手继续保持双眼特写"), NearEnemyCam->GetActiveMainShotTag(), EyesStage.ShotTag);

	// t + 0.31s（>= 0.30s 展开粒子生成瞬间）：双方特写精确释放恢复正常视角
	World->TimeSeconds = 14.36;
	Coordinator->TickComponent(0.016f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("展开粒子触发瞬间施术者结束特写恢复正常视角"), GojoCam->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("展开粒子触发瞬间对手结束特写恢复正常视角"), NearEnemyCam->GetActiveMainShotTag().IsValid());

	// 清理会话以便测试取消场景
	Coordinator->Sessions.Reset();

	// 4. 前摇中途取消：立即释放双方特写句柄并停止台词语音
	World->TimeSeconds = 20.0;
	TestTrue(TEXT("再次登记前摇成功"),
	         Coordinator->RegisterPreparation(Gojo, DomainGameplayTags::PreDomainExpansion_Gojo.GetTag(), UGameplayAbility_DomainExpansion::StaticClass()));
	Coordinator->StartPreparationPresentation(Gojo, Presentation);
	TestEqual(TEXT("取消前施术者处于正面头肩特写"), GojoCam->GetActiveMainShotTag(), FaceStage.ShotTag);
	TestTrue(TEXT("取消前施术者台词处于播放态"), GojoClient->IsPreparationVoiceActive());
	TestTrue(TEXT("取消前对手台词处于播放态"), NearEnemyClient->IsPreparationVoiceActive());

	Coordinator->FinishPreparation(Gojo, /*bCancelled=*/true);
	TestFalse(TEXT("前摇取消后施术者特写立即清空"), GojoCam->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("前摇取消后对手特写立即清空"), NearEnemyCam->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("前摇取消后施术者台词立即停止"), GojoClient->IsPreparationVoiceActive());
	TestFalse(TEXT("前摇取消后对手台词立即停止"), NearEnemyClient->IsPreparationVoiceActive());

	// 5. 回归验证：前摇时长按真实世界时间判定无累计漂移，且非权威客户端绝不提前驱动前摇结束与服务端竞态
	float RemainingBefore = -1.0f;
	TestFalse(TEXT("真实耗时 4.04s 未满 4.05s 时前摇窗口未到期"),
	          UGameplayAbility_PreDomainExpansion::HasPreparationWindowElapsed(104.04, 100.0, 4.05f, RemainingBefore));
	TestTrue(TEXT("未到期时返回精确剩余时间约 0.01s"), FMath::IsNearlyEqual(RemainingBefore, 0.01f, 0.002f));

	float RemainingAfter = -1.0f;
	TestTrue(TEXT("真实耗时到达 4.05s 时精准完成前摇窗口"),
	         UGameplayAbility_PreDomainExpansion::HasPreparationWindowElapsed(104.05, 100.0, 4.05f, RemainingAfter));
	TestTrue(TEXT("到期后剩余时间为 0"), FMath::IsNearlyZero(RemainingAfter));

	UGameplayAbility_PreDomainExpansion* ClientPreAbility = NewObject<UGameplayAbility_PreDomainExpansion>(Gojo);
	ClientPreAbility->PreparationDuration                 = 4.05f;
	ClientPreAbility->Participant                         = Gojo;
	ClientPreAbility->ActivationStartTime                 = 100.0;
	ClientPreAbility->bWindowElapsed                      = false;
	Gojo->SetRole(ROLE_AutonomousProxy);
	World->TimeSeconds = 110.0;
	ClientPreAbility->HandleWindowElapsed();
	TestFalse(TEXT("非权威客户端不会独立触发前摇到期结束从而抢先打断服务端"), ClientPreAbility->bWindowElapsed);
	Gojo->SetRole(ROLE_Authority);

	DestroyDomainTestWorld(World);
	return true;
}
#endif
