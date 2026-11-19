#include "Throw/UGameplayAbility_Throw.h"

#include "GameFramework/Actor.h"
#include "MoverComponent.h"
#include "NativeGameplayTags.h"
#include "Throw/ThrowComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_Throw)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Ability_ShinjukuShowdown_Throw, "Ability.ShinjukuShowdown.Throw");

UGameplayAbility_Throw::UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	SetAssetTags(FGameplayTagContainer(TAG_Ability_ShinjukuShowdown_Throw));
}

void UGameplayAbility_Throw::ActivateAbility(const FGameplayAbilitySpecHandle     Handle,
                                             const FGameplayAbilityActorInfo*     ActorInfo,
                                             const FGameplayAbilityActivationInfo ActivationInfo,
                                             const FGameplayEventData*            TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}
	if (ActorInfo && ActorInfo->IsLocallyControlled())
	{
		const AActor* Avatar = ActorInfo->AvatarActor.Get();
		if (UThrowComponent* Throw = Avatar ? Avatar->FindComponentByClass<UThrowComponent>() : nullptr)
		{
			Throw->RequestThrowPress();
		}
	}
	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}

void UGameplayAbility_Throw::ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
{
	const AActor* Owner = MoverComp ? MoverComp->GetOwner() : nullptr;
	if (const UThrowComponent* Throw = Owner ? Owner->FindComponentByClass<UThrowComponent>() : nullptr)
	{
		Throw->WriteThrowInput(InputCmd);
	}
}
