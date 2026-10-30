#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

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
		UWorld*                            World          = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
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
	UWorld*              World  = GojoBlueTest::MakeWorld();
	AAttractorGojoBlue*  Orb    = World->SpawnActor<AAttractorGojoBlue>();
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
	UWorld*                         World  = GojoBlueTest::MakeWorld();
	APawn*                          Caster = World->SpawnActor<APawn>();
	UModularAbilitySystemComponent* ASC    = NewObject<UModularAbilitySystemComponent>(Caster);
	Caster->AddInstanceComponent(ASC);
	ASC->RegisterComponent();
	ASC->InitAbilityActorInfo(Caster, Caster);

	return true;
}

#endif
