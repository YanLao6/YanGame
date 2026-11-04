#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domain/DomainExpansionComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Engine/LevelStreamingDynamic.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainPreparationTest,
                                 "YanGame.Domain.PreparationBoundaries",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainPreparationTest::RunTest(const FString& Parameters)
{
	const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
	                                                   .AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	AActor*                    Host        = World->SpawnActor<AActor>();
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(Host);
	Host->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADefaultPawn*            Gojo       = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator);
	ADefaultPawn*            Sukuna     = World->SpawnActor<ADefaultPawn>(FVector(10000, 0, 0), FRotator::ZeroRotator);
	UAbilitySystemComponent* Systems[2] = {};
	APawn*                   Pawns[]    = {Gojo, Sukuna};
	FGameplayTag             Tags[]     = {
		FGameplayTag::RequestGameplayTag(TEXT("PreDomainExpansion.Gojo")),
		FGameplayTag::RequestGameplayTag(TEXT("PreDomainExpansion.Sukuna"))};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		APlayerController* Player = World->SpawnActor<APlayerController>();
		Player->Possess(Pawns[Index]);
		Systems[Index] = NewObject<UAbilitySystemComponent>(Pawns[Index]);
		Pawns[Index]->AddInstanceComponent(Systems[Index]);
		Systems[Index]->RegisterComponent();
		Systems[Index]->InitAbilityActorInfo(Pawns[Index], Pawns[Index]);
	}

	TestFalse(TEXT("没有前摇 GE 时拒绝登记"), Coordinator->RegisterPreparation(Gojo, Tags[0], UGameplayAbility::StaticClass()));
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UGameplayEffect* Effect = NewObject<UGameplayEffect>();
		Effect->DurationPolicy  = EGameplayEffectDurationType::Infinite;
		FInheritedTagContainer Container;
		Container.AddTag(Tags[Index]);
		Effect->FindOrAddComponent<UTargetTagsGameplayEffectComponent>().SetAndApplyTargetTagChanges(Container);
		Systems[Index]->ApplyGameplayEffectToSelf(Effect, 1.f, Systems[Index]->MakeEffectContext());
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

	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainRemovalTest,
                                 "YanGame.Domain.ComponentRemovalReturnsPlayers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainRemovalTest::RunTest(const FString& Parameters)
{
	const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
	                                                   .AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	AGameStateBase* State = World->SpawnActor<AGameStateBase>();
	World->SetGameState(State);
	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(State);
	State->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();
	FDomainExpansionSession& Session = Coordinator->Sessions.AddDefaulted_GetRef();
	Session.Id                       = 123456;
	Session.Phase                    = EDomainSessionPhase::Active;
	Session.bNeedsReturn             = true;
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
	TestTrue(TEXT("移除请求将自身送回原场景"), FVector::Dist(Self->GetActorLocation(), FVector(0, 0, 150)) < 150.f);
	TestTrue(TEXT("移除请求将目标送回原场景"), FVector::Dist(Target->GetActorLocation(), FVector(1000, 0, 150)) < 150.f);
	TestFalse(TEXT("返回未确认前保留领域实例"), Level->GetIsRequestingUnloadAndRemoval());
	TestNull(TEXT("返回中的组件不再接受新技能查找"), UDomainExpansionComponent::Find(Self));
	Session.ReturnNotBefore = 0;
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("服务器落地仍等待客户端"), Level->GetIsRequestingUnloadAndRemoval());
	Coordinator->ClientReady(SelfPlayer, Session.Id, 0, true, true);
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("只有一位客户端确认时不卸载"), Level->GetIsRequestingUnloadAndRemoval());
	Coordinator->ClientReady(TargetPlayer, Session.Id, 0, true, true);
	Coordinator->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("双方确认后卸载领域"), Level->GetIsRequestingUnloadAndRemoval());
	TestTrue(TEXT("返回完成后销毁协调组件"), Coordinator->IsBeingDestroyed());
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}
#endif
