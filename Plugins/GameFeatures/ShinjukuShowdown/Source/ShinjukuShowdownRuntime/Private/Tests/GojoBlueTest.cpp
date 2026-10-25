#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Abilities/Ability_GojoBlue.h"
#include "Actor/AttractorGojoBlue.h"
#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "Components/OrbChargeComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"

namespace GojoBlueTest
{
	UWorld* MakeWorld()
	{
		const UWorld::InitializationValues Initialization = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());
		World->GetWorldSettings()->NotifyBeginPlay();
		return World;
	}

	AAttractorGojoBlue* FindOrb(UWorld* World)
	{
		for (TActorIterator<AAttractorGojoBlue> It(World); It; ++It)
		{
			if (!It->IsActorBeingDestroyed())
			{
				return *It;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGojoBlueChargeTest, "YanGame.ShinjukuShowdown.GojoBlue.Charge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGojoBlueChargeTest::RunTest(const FString& Parameters)
{
	UWorld* World = GojoBlueTest::MakeWorld();
	AAttractorGojoBlue* Orb = World->SpawnActor<AAttractorGojoBlue>();
	UOrbChargeComponent* Charge = Orb->FindComponentByClass<UOrbChargeComponent>();
	TestNotNull(TEXT("苍使用共享蓄力组件"), Charge);
	if (Charge)
	{
		Charge->AuthSetCharge(-1.0f, -1);
		TestEqual(TEXT("负蓄力截断为零"), Charge->GetChargeAlpha(), 0.0f);
		const float MinimumRadius = Orb->GetAttractRadius();
		Charge->AuthSetCharge(2.0f, 999);
		TestEqual(TEXT("超过满蓄截断为一"), Charge->GetChargeAlpha(), 1.0f);
		TestTrue(TEXT("吸引半径随蓄力增长"), Orb->GetAttractRadius() > MinimumRadius);
		TestFalse(TEXT("蓄力不会自动进入操控"), Orb->IsControlled());
	}
	World->EndPlay(EEndPlayReason::Quit);
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGojoBlueAbilityCleanupTest, "YanGame.ShinjukuShowdown.GojoBlue.AbilityCleanup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGojoBlueAbilityCleanupTest::RunTest(const FString& Parameters)
{
	UWorld* World = GojoBlueTest::MakeWorld();
	APawn* Caster = World->SpawnActor<APawn>();
	UModularAbilitySystemComponent* ASC = NewObject<UModularAbilitySystemComponent>(Caster);
	Caster->AddInstanceComponent(ASC);
	ASC->RegisterComponent();
	ASC->InitAbilityActorInfo(Caster, Caster);

	FGameplayAbilitySpec Spec(UAbility_GojoBlue::StaticClass(), 1, 0);
	Spec.InputPressed = true;
	const FGameplayAbilitySpecHandle Handle = ASC->GiveAbility(Spec);
	TestTrue(TEXT("苍技能可激活"), ASC->TryActivateAbility(Handle));
	AAttractorGojoBlue* Orb = GojoBlueTest::FindOrb(World);
	TestNotNull(TEXT("蓄力开始时生成苍"), Orb);
	if (Orb)
	{
		TestEqual(TEXT("RPC Owner 为施法者"), Orb->GetOwner(), static_cast<AActor*>(Caster));
		TestEqual(TEXT("吸引排除的 Instigator 为施法者"), Orb->GetInstigator(), Caster);
		Orb->Destroy();
		TestFalse(TEXT("外部销毁手持球会结束技能"), ASC->FindAbilitySpecFromHandle(Handle)->IsActive());
	}

	TestTrue(TEXT("销毁清理后允许再次激活"), ASC->TryActivateAbility(Handle));
	Orb = GojoBlueTest::FindOrb(World);
	TestNotNull(TEXT("再次激活生成新球"), Orb);
	if (Orb)
	{
		ASC->AbilityLocalInputReleased(0);
		TestTrue(TEXT("生成的苍已进入 BeginPlay"), Orb->HasActorBegunPlay());
		TestTrue(TEXT("松手后进入操控"), Orb->IsControlled());
		TestTrue(TEXT("操控期间技能保持激活"), ASC->FindAbilitySpecFromHandle(Handle)->IsActive());
	}
	ASC->CancelAbilityHandle(Handle);
	TestNull(TEXT("取消技能清理已脱手球"), GojoBlueTest::FindOrb(World));
	World->EndPlay(EEndPlayReason::Quit);
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}

#endif
