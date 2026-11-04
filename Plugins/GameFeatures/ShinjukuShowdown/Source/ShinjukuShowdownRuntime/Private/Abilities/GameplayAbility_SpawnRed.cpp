#include "Abilities/GameplayAbility_SpawnRed.h"

#include "Actor/PushGojoRed.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverQueryLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_SpawnRed)

UGameplayAbility_SpawnRed::UGameplayAbility_SpawnRed(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	RedActorClass      = APushGojoRed::StaticClass();
}

void UGameplayAbility_SpawnRed::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}
	APawn*  Pawn  = Cast<APawn>(GetAvatarActorFromActorInfo());
	UWorld* World = Pawn ? Pawn->GetWorld() : nullptr;
	if (Pawn && Pawn->HasAuthority() && World && RedActorClass)
	{
		FVector          ViewLocation = FVector::ZeroVector;
		FVector          ViewForward  = FVector::ZeroVector;
		UMoverComponent* Mover        = Pawn->FindComponentByClass<UMoverComponent>();
		if (UMoverQueryLibrary::GetOwnerViewLocationAndForward(Mover, ViewLocation, ViewForward) && !ViewForward.IsNearlyZero())
		{
			FActorSpawnParameters Params;
			Params.Owner                          = Pawn;
			Params.Instigator                     = Pawn;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const FVector Origin                  = ViewLocation + ViewForward * SpawnForwardOffset;
			if (APushGojoRed* Red = World->SpawnActor<APushGojoRed>(RedActorClass, Origin, ViewForward.Rotation(), Params))
			{
				Red->Launch(Origin, ViewForward);
			}
		}
	}
	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}
