#include "Combo/ComboComponent.h"

#include "AbilitySystemComponent.h"
#include "Combo/GameplayAbility_ComboMode.h"
#include "Combo/GameplayAbility_ComboTransition.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ComboComponent)

UComboComponent::UComboComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	SetIsReplicatedByDefault(true);
}

void UComboComponent::InitializeCombo(UAbilitySystemComponent* AbilitySystem)
{
	if (!GetOwner()->HasAuthority() || ASC == AbilitySystem)
	{
		return;
	}
	ReleaseAbilities();
	ASC = AbilitySystem;
	if (!ASC)
	{
		return;
	}
	EndedDelegate = ASC->OnAbilityEnded.AddUObject(this, &ThisClass::HandleAbilityEnded);
	auto GrantTransitions = [this](const TArray<FComboTransition>& Transitions)
	{
		for (const FComboTransition& Transition : Transitions)
		{
			if (Transition.Ability && !TransitionHandles.Contains(Transition.Ability))
			{
				TransitionHandles.Add(Transition.Ability, ASC->GiveAbility(FGameplayAbilitySpec(Transition.Ability, 1, INDEX_NONE, this)));
			}
		}
	};
	for (const auto& [Name, Mode] : ComboModes)
	{
		if (Mode.Ability)
		{
			ModeHandles.Add(Name, ASC->GiveAbility(FGameplayAbilitySpec(Mode.Ability, 1, INDEX_NONE, this)));
		}
		GrantTransitions(Mode.Transitions);
	}
	GrantTransitions(ComboTransitions);
}

void UComboComponent::SubmitInput(FGameplayTag InputTag)
{
	if (!GetOwner()->HasAuthority())
	{
		if (const APawn* Pawn = Cast<APawn>(GetOwner()); Pawn && Pawn->IsLocallyControlled())
		{
			ServerSubmitInput(InputTag);
		}
		return;
	}
	if (!ASC || !InputTag.IsValid() || GetOwner()->IsHidden())
	{
		return;
	}
	BufferedInput = InputTag;
	InputExpiresAt = GetWorld()->GetTimeSeconds() + InputBufferSeconds;
	if (!IsComboActive())
	{
		if (InputTag == AttackInputTag && ModeHandles.Contains(StartingMode))
		{
			CurrentMode = StartingMode;
			BufferedInput = FGameplayTag();
			if (!TryStartAbility(ModeHandles[StartingMode]))
			{
				ResetSession();
			}
		}
	}
	else if (!bAdvancePending && !bPlayingTransition)
	{
		SelectTransition(false);
	}
}

void UComboComponent::ServerSubmitInput_Implementation(FGameplayTag InputTag)
{
	// AI 在服务器直接调用；网络请求只能来自当前真实拥有此 Pawn 的玩家。
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (Pawn && Pawn->HasAuthority() && Pawn->IsPlayerControlled())
	{
		SubmitInput(InputTag);
	}
}

void UComboComponent::SetComboWindow(bool bOpen)
{
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	bWindowOpen = bOpen;
	if (bOpen && IsComboActive() && !bAdvancePending && !bPlayingTransition)
	{
		SelectTransition(false);
	}
}

bool UComboComponent::SelectTransition(bool bCompleted)
{
	if (!ASC || bAdvancePending || bPlayingTransition)
	{
		return false;
	}
	const FComboMode* Mode = ComboModes.Find(CurrentMode);
	auto Select = [this, bCompleted](const TArray<FComboTransition>& Rules)
	{
		for (const FComboTransition& Rule : Rules)
		{
			const bool bHasInput = BufferedInput.IsValid() && GetWorld()->GetTimeSeconds() <= InputExpiresAt;
			if (!ModeHandles.Contains(Rule.NextMode)
				|| (Rule.bRequireWindow && !bWindowOpen)
				|| (Rule.InputTag.IsValid() ? (!bHasInput || Rule.InputTag != BufferedInput) : !bCompleted)
				|| !ASC->HasAllMatchingGameplayTags(Rule.RequiredTags) || ASC->HasAnyMatchingGameplayTags(Rule.BlockedTags))
			{
				continue;
			}
			PendingMode = Rule.NextMode;
			PendingTransition = Rule.Ability ? TransitionHandles.FindRef(Rule.Ability) : FGameplayAbilitySpecHandle();
			BufferedInput = FGameplayTag();
			bAdvancePending = true;
			bWindowOpen = false;
			// 在之后的组件 Tick 才启动下一招，等待 GAS 结束通知及 ActivationGroup 清理完成。
			if (ActiveHandle.IsValid())
			{
				ASC->CancelAbilityHandle(ActiveHandle);
			}
			return true;
		}
		return false;
	};
	return (Mode && Select(Mode->Transitions)) || Select(ComboTransitions);
}

bool UComboComponent::TryStartAbility(FGameplayAbilitySpecHandle Handle)
{
	ActiveHandle = Handle;
	return Handle.IsValid() && ASC && ASC->TryActivateAbility(Handle);
}

bool UComboComponent::IsRequestedAbility(FGameplayAbilitySpecHandle Handle) const
{
	return !bStopping && CurrentMode != NAME_None && ActiveHandle == Handle;
}

void UComboComponent::HandleAbilityEnded(const FAbilityEndedData& Data)
{
	if (Data.AbilitySpecHandle != ActiveHandle || bStopping)
	{
		return;
	}
	ActiveHandle = FGameplayAbilitySpecHandle();
	if (bAdvancePending)
	{
		return;
	}
	if (Data.bWasCancelled)
	{
		ResetSession();
	}
	else if (bPlayingTransition)
	{
		bPlayingTransition = false;
		bAdvancePending = true;
	}
	else if (!SelectTransition(true))
	{
		ResetSession();
	}
}

void UComboComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!GetOwner()->HasAuthority() || !ASC || !bAdvancePending)
	{
		return;
	}
	const FGameplayAbilitySpec* ActiveSpec = ASC->FindAbilitySpecFromHandle(ActiveHandle);
	if (ActiveSpec && ActiveSpec->IsActive())
	{
		return;
	}
	bAdvancePending = false;
	if (PendingTransition.IsValid())
	{
		bPlayingTransition = true;
		const FGameplayAbilitySpecHandle TransitionHandle = PendingTransition;
		PendingTransition = FGameplayAbilitySpecHandle();
		if (!TryStartAbility(TransitionHandle))
		{
			ResetSession();
		}
	}
	else
	{
		CurrentMode = PendingMode;
		PendingMode = NAME_None;
		if (!TryStartAbility(ModeHandles.FindRef(CurrentMode)))
		{
			ResetSession();
		}
	}
}

void UComboComponent::ResetSession()
{
	CurrentMode = NAME_None;
	PendingMode = NAME_None;
	ActiveHandle = FGameplayAbilitySpecHandle();
	PendingTransition = FGameplayAbilitySpecHandle();
	BufferedInput = FGameplayTag();
	bWindowOpen = false;
	bAdvancePending = false;
	bPlayingTransition = false;
}

void UComboComponent::StopCombo()
{
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	bStopping = true;
	const FGameplayAbilitySpecHandle Handle = ActiveHandle;
	ResetSession();
	if (ASC && Handle.IsValid())
	{
		ASC->CancelAbilityHandle(Handle);
	}
	bStopping = false;
}

void UComboComponent::ReleaseAbilities()
{
	StopCombo();
	if (ASC)
	{
		ASC->OnAbilityEnded.Remove(EndedDelegate);
		for (const auto& [Name, Handle] : ModeHandles)
		{
			ASC->ClearAbility(Handle);
		}
		for (const auto& [Class, Handle] : TransitionHandles)
		{
			ASC->ClearAbility(Handle);
		}
	}
	ModeHandles.Reset();
	TransitionHandles.Reset();
	ASC = nullptr;
}

void UComboComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetOwner()->HasAuthority())
	{
		ReleaseAbilities();
	}
	Super::EndPlay(EndPlayReason);
}

void UComboComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, CurrentMode);
}
