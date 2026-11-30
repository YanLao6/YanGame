#include "Abilities/GameplayAbility_SpawnBlue.h"

#include "Abilities/GameplayAbility_GojoCharge.h"
#include "Abilities/Tasks/AbilityTask_WaitInputPress.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Actor/MoverAttractionActor.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_SpawnBlue)

UGameplayAbility_SpawnBlue::UGameplayAbility_SpawnBlue()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
	ChargeAbilityClass = UGameplayAbility_UpBlue::StaticClass();
	ControlAbilityClass = UGameplayAbility_StartControlBlue::StaticClass();
}

void UGameplayAbility_SpawnBlue::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	APawn* Avatar = Cast<APawn>(GetAvatarActorFromActorInfo());
	if (!Avatar)
	{
		K2_EndAbility();
		return;
	}

	if (Avatar->HasAuthority())
	{
		UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
		const FGameplayAbilitySpec* ControlSpec = ASC && ControlAbilityClass ? ASC->FindAbilitySpecFromClass(ControlAbilityClass) : nullptr;
		if (!ControlSpec || ControlSpec->IsActive() || !ChargeAbilityClass || !ControlEventTag.IsValid() || !ResetEffectClass)
		{
			K2_EndAbility();
			return;
		}

		bool bFoundCharge = false;
		bool bFoundMaximum = false;
		const float Charge = UAbilitySystemBlueprintLibrary::GetFloatAttribute(Avatar, ChargeAttribute, bFoundCharge);
		const float Maximum = UAbilitySystemBlueprintLibrary::GetFloatAttribute(Avatar, MaximumChargeAttribute, bFoundMaximum);
		if (!bFoundCharge || !bFoundMaximum)
		{
			K2_EndAbility();
			return;
		}

		const FGameplayAbilitySpecHandle RequestedControl = ControlSpec->Handle;
		const float ChargeAlpha = FMath::Clamp(Charge / FMath::Max(Maximum, 1.0f), 0.0f, 1.0f);
		AMoverAttractionActor* Blue = AMoverAttractionActor::SpawnCharged(Avatar, BlueActorClass, ChargeAlpha);
		if (!IsValid(Blue))
		{
			K2_EndAbility();
			return;
		}
		LaunchedBlue = Blue;

		FGameplayEventData Payload;
		Payload.EventTag = ControlEventTag;
		Payload.Instigator = Avatar;
		Payload.OptionalObject = Blue;
		ASC->HandleGameplayEvent(ControlEventTag, &Payload);
		ControlSpec = ASC->FindAbilitySpecFromHandle(RequestedControl);
		if (!ControlSpec || !ControlSpec->IsActive() || !LaunchedBlue.IsValid() || !IsActive())
		{
			if (IsValid(Blue))
			{
				Blue->Destroy();
			}
			K2_EndAbility();
			return;
		}

		ControlHandle = RequestedControl;
		Blue->OnDestroyed.AddDynamic(this, &ThisClass::HandleBlueDestroyed);
		if (const FGameplayAbilitySpec* ChargeSpec = ASC->FindAbilitySpecFromClass(ChargeAbilityClass))
		{
			const FGameplayAbilitySpecHandle ChargeHandle = ChargeSpec->Handle;
			ASC->CancelAbilityHandle(ChargeHandle);
		}
		BP_ApplyGameplayEffectToOwner(ResetEffectClass);
	}

	if (IsActive())
	{
		UAbilityTask_WaitInputPress* Task = UAbilityTask_WaitInputPress::WaitInputPress(this, false);
		Task->OnPress.AddDynamic(this, &ThisClass::HandleReleaseControl);
		Task->ReadyForActivation();
	}
}

void UGameplayAbility_SpawnBlue::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool> EndingGuard(bIsAbilityEnding, true);
		AMoverAttractionActor* Blue = LaunchedBlue.Get();
		LaunchedBlue.Reset();
		if (IsValid(Blue))
		{
			Blue->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleBlueDestroyed);
		}
		if (ControlHandle.IsValid())
		{
			const FGameplayAbilitySpecHandle OwnedControl = ControlHandle;
			ControlHandle = FGameplayAbilitySpecHandle();
			if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
			{
				ASC->CancelAbilityHandle(OwnedControl);
			}
			if (IsValid(Blue))
			{
				Blue->ReleaseControl();
			}
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_SpawnBlue::HandleReleaseControl(float)
{
	K2_EndAbility();
}

void UGameplayAbility_SpawnBlue::HandleBlueDestroyed(AActor*)
{
	K2_EndAbility();
}

UGameplayAbility_StartControlBlue::UGameplayAbility_StartControlBlue()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
}

void UGameplayAbility_StartControlBlue::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	const AMoverAttractionActor* EventBlue = TriggerEventData ? Cast<AMoverAttractionActor>(TriggerEventData->OptionalObject.Get()) : nullptr;
	if (!IsValid(EventBlue) || EventBlue->GetOwner() != GetAvatarActorFromActorInfo() || !EventBlue->IsAimControlled())
	{
		K2_EndAbility();
		return;
	}

	AMoverAttractionActor* Blue = const_cast<AMoverAttractionActor*>(EventBlue);
	ControlledBlue = Blue;
	Blue->OnDestroyed.AddDynamic(this, &ThisClass::HandleBlueDestroyed);
}

void UGameplayAbility_StartControlBlue::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool> EndingGuard(bIsAbilityEnding, true);
		if (AMoverAttractionActor* Blue = ControlledBlue.Get())
		{
			ControlledBlue.Reset();
			Blue->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleBlueDestroyed);
			Blue->ReleaseControl();
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_StartControlBlue::HandleBlueDestroyed(AActor*)
{
	K2_EndAbility();
}
