#include "RollbackInteraction/GameplayAbility_RollbackInteractionInput.h"

#include "GameFramework/Actor.h"
#include "RollbackInteraction/RollbackInteractionComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_RollbackInteractionInput)

UGameplayAbility_RollbackInteractionInput::UGameplayAbility_RollbackInteractionInput(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	// 严格 LocalOnly：零 GAS ServerTryActivateAbility / TargetData RPC，仅向本地 Mover 输入流写入指令。
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalOnly;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
}

void UGameplayAbility_RollbackInteractionInput::ActivateMoverInput()
{
	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	if (URollbackInteractionComponent* Comp = IsValid(Avatar) ? Avatar->FindComponentByClass<URollbackInteractionComponent>() : nullptr)
	{
		Comp->RequestActionPress(ActionSlot);
		bActionHeldByAbility = true;
	}
	else
	{
		K2_EndAbility();
	}
}

void UGameplayAbility_RollbackInteractionInput::K2_InputReleased_Implementation()
{
	ReleaseActionIfHeld();
	K2_EndAbility();
}

void UGameplayAbility_RollbackInteractionInput::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const bool bReplicateEndAbility,
	const bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		ReleaseActionIfHeld();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_RollbackInteractionInput::ReleaseActionIfHeld()
{
	if (!bActionHeldByAbility)
	{
		return;
	}
	bActionHeldByAbility = false;

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	if (URollbackInteractionComponent* Comp = IsValid(Avatar) ? Avatar->FindComponentByClass<URollbackInteractionComponent>() : nullptr)
	{
		Comp->RequestActionRelease(ActionSlot);
	}
}
