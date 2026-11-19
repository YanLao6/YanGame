#include "Throw/ThrowComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowComponent)

void UThrowComponent::RequestThrowPress()
{
	check(IsInGameThread());
	++PressSequence;
	if (PressSequence == 0)
	{
		++PressSequence;
	}
}

void UThrowComponent::WriteThrowInput(FMoverInputCmdContext& InputCmd) const
{
	InputCmd.InputCollection.FindOrAddMutableDataByType<FThrowInputs>().PressSequence = PressSequence;
}

void UThrowComponent::ConsumeThrowOutput(const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, UThrowComponent* PairedThrowComponent)
{
	check(IsInGameThread());
	const FThrowSyncState* State = SyncState.SyncStateCollection.FindDataByType<FThrowSyncState>();
	// 对手绑定由固定配对生命周期决定；事件列表直接取纠正后的同步状态，不缓存预测事件。
	CompletedTarget = PairedThrowComponent;
	ThrowState = State ? *State : FThrowSyncState();
	ThrowSimulationFrame = TimeStep.ServerFrame;
	UpdateThrowPresentation(TimeStep);
}

const FThrowCompletion* UThrowComponent::FindPendingCompletion(uint32 Sequence, int32 TargetSlot, int32 ConfirmedThroughFrame) const
{
	if (Sequence == 0 || CommittedSequences.Contains(Sequence) || ConfirmedThroughFrame > ThrowSimulationFrame)
	{
		return nullptr;
	}
	return ThrowState.Completions.FindByPredicate([Sequence, TargetSlot, ConfirmedThroughFrame](const FThrowCompletion& Event)
	{
		return Event.Sequence == Sequence && Event.TargetSlot == TargetSlot
			&& Event.Frame >= 0 && Event.Frame <= ConfirmedThroughFrame;
	});
}

bool UThrowComponent::CommitConfirmedThrow(UThrowComponent* Victim, uint32 Sequence, int32 ConfirmedThroughFrame)
{
	check(IsInGameThread());
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority() || !HasBegunPlay() || IsBeingDestroyed()
		|| !IsValid(Victim) || !Victim->HasBegunPlay() || Victim->IsBeingDestroyed()
		|| Victim == this || CompletedTarget.Get() != Victim || !ConfirmedDamageEffect
		|| !Victim->GetOwner() || !Victim->GetOwner()->HasAuthority() || Victim->GetWorld() != GetWorld()
		|| ThrowPairId <= 0 || ThrowPairId != Victim->ThrowPairId || FighterSlot < 0 || FighterSlot > 1
		|| Victim->FighterSlot != 1 - FighterSlot
		|| !FindPendingCompletion(Sequence, Victim->FighterSlot, ConfirmedThroughFrame))
	{
		return false;
	}
	UAbilitySystemComponent* SourceASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Owner);
	UAbilitySystemComponent* TargetASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Victim->GetOwner());
	if (!SourceASC || !TargetASC)
	{
		return false;
	}
	FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
	Context.AddSourceObject(this);
	const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(ConfirmedDamageEffect, 1.0f, Context);
	if (!Spec.IsValid() || !FindPendingCompletion(Sequence, Victim->FighterSlot, ConfirmedThroughFrame))
	{
		return false;
	}
	// 在调用可能重入的效果回调前记录；被免疫或过滤的效果同样只尝试一次。
	CommittedSequences.Add(Sequence);
	SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), TargetASC);
	return true;
}

void UThrowComponent::UpdateThrowPresentation(const FMoverTimeStep& TimeStep)
{
	const auto& Montages = ThrowState.bVictim ? VictimMontages : AttackerMontages;
	UAnimMontage* Montage = Montages.FindRef(ThrowState.Phase);
	USkeletalMeshComponent* Mesh = GetOwner() ? GetOwner()->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	if (!ThrowState.IsMovementLocked() || !Montage || Montage->HasRootMotion() || !Anim)
	{
		StopThrowPresentation();
		return;
	}
	if (PlayingThrowMontage != Montage || PlayingAnimInstance.Get() != Anim)
	{
		StopThrowPresentation();
		// 仅表现，暂停后按仿真帧定位；Notify 不参与命中或 GE 结算。
		if (Anim->Montage_Play(Montage, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, false) <= 0.0f)
		{
			return;
		}
		PlayingThrowMontage = Montage;
		PlayingAnimInstance = Anim;
		Anim->Montage_Pause(Montage);
	}
	const float Position = FMath::Max(0, TimeStep.ServerFrame - ThrowState.PhaseStartFrame) * TimeStep.StepMs * 0.001f;
	Anim->Montage_SetPosition(Montage, FMath::Clamp(Position, 0.0f, Montage->GetPlayLength()));
}

void UThrowComponent::StopThrowPresentation()
{
	if (UAnimInstance* Anim = PlayingAnimInstance.Get())
	{
		if (PlayingThrowMontage)
		{
			Anim->Montage_Stop(0.05f, PlayingThrowMontage);
		}
	}
	PlayingThrowMontage = nullptr;
	PlayingAnimInstance.Reset();
}

void UThrowComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopThrowPresentation();
	CompletedTarget.Reset();
	Super::EndPlay(EndPlayReason);
}
