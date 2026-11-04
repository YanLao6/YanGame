#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Attributes/Attribute_JujutsuSorcerer.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDomainResourceTest,
                                 "YanGame.Domain.ResourceLifecycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDomainResourceTest::RunTest(const FString& Parameters)
{
	const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
	                                                   .AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	AActor*                  Owner = World->SpawnActor<AActor>();
	UAbilitySystemComponent* ASC   = NewObject<UAbilitySystemComponent>(Owner);
	Owner->AddInstanceComponent(ASC);
	ASC->RegisterComponent();
	ASC->InitAbilityActorInfo(Owner, Owner);
	ASC->AddAttributeSetSubobject(NewObject<UAttribute_JujutsuSorcerer>(Owner));
	const FGameplayAttribute Attribute = UAttribute_JujutsuSorcerer::GetDomainAttribute();

	UGameplayEffect* Initialize     = NewObject<UGameplayEffect>();
	Initialize->DurationPolicy      = EGameplayEffectDurationType::Instant;
	FGameplayModifierInfo& Modifier = Initialize->Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute              = Attribute;
	Modifier.ModifierOp             = EGameplayModOp::Override;
	Modifier.ModifierMagnitude      = FScalableFloat(100.f);
	ASC->ApplyGameplayEffectToSelf(Initialize, 1.f, ASC->MakeEffectContext());
	TestEqual(TEXT("领域成功后初始化到 100"), ASC->GetNumericAttribute(Attribute), 100.f);
	int32                 Depletions = 0;
	const FDelegateHandle Handle     = ASC->GetGameplayAttributeValueChangeDelegate(Attribute).AddLambda(
		[&Depletions](const FOnAttributeChangeData& Data)
		{
			if (Data.NewValue <= 0.f)
			{
				++Depletions;
			}
		});
	UGameplayEffect* Consume           = NewObject<UGameplayEffect>();
	Consume->DurationPolicy            = EGameplayEffectDurationType::Instant;
	FGameplayModifierInfo& Consumption = Consume->Modifiers.AddDefaulted_GetRef();
	Consumption.Attribute              = Attribute;
	Consumption.ModifierOp             = EGameplayModOp::AddBase;
	Consumption.ModifierMagnitude      = FScalableFloat(-150.f);
	ASC->ApplyGameplayEffectToSelf(Consume, 1.f, ASC->MakeEffectContext());
	TestEqual(TEXT("过量消耗限制到零"), ASC->GetNumericAttribute(Attribute), 0.f);
	TestEqual(TEXT("消耗到零触发一次结束通知"), Depletions, 1);
	ASC->GetGameplayAttributeValueChangeDelegate(Attribute).Remove(Handle);
	ASC->ApplyGameplayEffectToSelf(Initialize, 1.f, ASC->MakeEffectContext());
	ASC->ApplyGameplayEffectToSelf(Consume, 1.f, ASC->MakeEffectContext());
	TestEqual(TEXT("解绑后不再通知旧领域"), Depletions, 1);
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);

	return true;
}
#endif
