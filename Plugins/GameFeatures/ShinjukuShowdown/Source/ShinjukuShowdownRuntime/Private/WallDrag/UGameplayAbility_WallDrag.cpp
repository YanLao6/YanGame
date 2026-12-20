#include "WallDrag/UGameplayAbility_WallDrag.h"

#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "AbilitySystemComponent.h"
#include "Clinch/YanClinchAuthorityComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "MoverComponent.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "Throw/ThrowActivationTargetData.h"
#include "TimerManager.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_WallDrag)

DEFINE_LOG_CATEGORY_STATIC(LogWallDragAbility, Log, All);

namespace
{
	constexpr int32 WallDragMaxTargetServerFrameLead = 12;
	constexpr float WallDragTargetDataWaitTimeoutSeconds = 0.2f;
	constexpr float WallDragFrameWaitTimeoutSeconds = 0.25f;
}

UGameplayAbility_WallDrag::UGameplayAbility_WallDrag(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
	bAutoCommitCooldownOnEnd = false;
	bRequiresActiveSession = false;

	StateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag;
	CarryStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry;
	ReleaseTrackingInputTag = WallDragGameplayTags::InputTag_ShinjukuShowdown_WallDrag;
	SetAssetTags(FGameplayTagContainer(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag));
}

bool UGameplayAbility_WallDrag::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(TargetingPreset) || !CarryStateTag.IsValid())
	{
		return false;
	}

	if (const UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(Primary);
		IsValid(HealthComp) && HealthComp->IsDeadOrDying())
	{
		return false;
	}

	if (const UInteractionSessionComponent* ExistingSession = UInteractionSessionComponent::Find(Primary);
		IsValid(ExistingSession) && ExistingSession->IsSessionActive())
	{
		return false;
	}

	if (UWallGrindAuthorityComponent::IsParticipant(Primary))
	{
		return false;
	}

	const UMoverComponent* PrimaryMover = Primary->FindComponentByClass<UMoverComponent>();
	if (!IsValid(PrimaryMover))
	{
		return false;
	}

	const FMoverSyncState& SyncState = PrimaryMover->GetSyncState();
	const double SimTimeMs = PrimaryMover->GetLastTimeStep().BaseSimTimeMs;
	if (FContextualSceneMovementState::IsInSceneMode(SyncState)
	    || FContextualSceneMovementState::IsLocked(SyncState, SimTimeMs)
	    || PrimaryMover->HasGameplayTag(Mover_IsWallGrinding, true)
	    || PrimaryMover->HasGameplayTag(Mover_IsClinched, true)
	    || PrimaryMover->HasGameplayTag(Mover_IsWallDragCarrying, true))
	{
		return false;
	}

	return true;
}

void UGameplayAbility_WallDrag::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
	}

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(TargetingPreset) || !CarryStateTag.IsValid())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
	if (!HasAuthority(&ActivationInfo))
	{
		if (IsValid(ASC) && ActorInfo->IsLocallyControlled())
		{
			const UMoverComponent* PrimaryMover = Primary->FindComponentByClass<UMoverComponent>();
			FThrowActivationTargetData* ActivationData = new FThrowActivationTargetData();
			ActivationData->TargetServerFrame = (IsValid(PrimaryMover) && PrimaryMover->IsBackendAsync())
				? PrimaryMover->GetLastTimeStep().ServerFrame
				: INDEX_NONE;

			FGameplayAbilityTargetDataHandle TargetDataHandle;
			TargetDataHandle.Add(ActivationData);
			ASC->CallServerSetReplicatedTargetData(Handle, ActivationInfo.GetActivationPredictionKey(), TargetDataHandle, FGameplayTag(), ASC->ScopedPredictionKey);
		}

		ExecuteWallDragTargeting(RequestSerial);
		return;
	}

	if (ActorInfo->IsLocallyControlled() || !IsValid(ASC))
	{
		ExecuteWallDragTargeting(RequestSerial);
		return;
	}

	PendingTargetDataAbilitySystem = ASC;
	PendingTargetDataSpecHandle = Handle;
	PendingTargetDataPredictionKey = ActivationInfo.GetActivationPredictionKey();
	PendingTargetingRequestSerial = RequestSerial;
	PendingTargetDataDelegateHandle = ASC->AbilityTargetDataSetDelegate(Handle, PendingTargetDataPredictionKey)
		.AddUObject(this, &ThisClass::OnActivationTargetDataSet, RequestSerial);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(TargetDataWaitTimer, TimeoutDelegate, WallDragTargetDataWaitTimeoutSeconds, false);
	}

	ASC->CallReplicatedTargetDataDelegatesIfSet(Handle, PendingTargetDataPredictionKey);
}

void UGameplayAbility_WallDrag::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_WallDrag::OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
{
	const uint32 RequestSerial = PendingTargetingRequestSerial;
	if (!IsActive() || RequestSerial == 0 || RequestSerial != TargetingRequestSerial)
	{
		CancelPendingTargetingSync();
		return;
	}

	const UMoverComponent* PrimaryMover = PendingFrameWaitMover.Get();
	if (!IsValid(PrimaryMover))
	{
		CancelPendingTargetingSync();
		ExecuteWallDragTargeting(RequestSerial);
		return;
	}

	if (PrimaryMover->GetLastTimeStep().ServerFrame >= PendingTargetServerFrame)
	{
		CancelPendingTargetingSync();
		ExecuteWallDragTargeting(RequestSerial);
	}
}

void UGameplayAbility_WallDrag::OnActivationTargetDataSet(const FGameplayAbilityTargetDataHandle& TargetDataHandle, FGameplayTag ApplicationTag, const uint32 RequestSerial)
{
	if (!IsActive() || RequestSerial != TargetingRequestSerial)
	{
		return;
	}

	int32 TargetServerFrame = INDEX_NONE;
	for (int32 Index = 0; Index < TargetDataHandle.Num(); ++Index)
	{
		if (const FGameplayAbilityTargetData* Data = TargetDataHandle.Get(Index);
			Data && Data->GetScriptStruct() == FThrowActivationTargetData::StaticStruct())
		{
			TargetServerFrame = static_cast<const FThrowActivationTargetData*>(Data)->TargetServerFrame;
			break;
		}
	}

	UAbilitySystemComponent* ASC = PendingTargetDataAbilitySystem.Get();
	const FGameplayAbilitySpecHandle SpecHandle = PendingTargetDataSpecHandle;
	const FPredictionKey PredictionKey = PendingTargetDataPredictionKey;
	CancelPendingTargetingSync();
	if (IsValid(ASC))
	{
		ASC->ConsumeClientReplicatedTargetData(SpecHandle, PredictionKey);
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	UMoverComponent* PrimaryMover = IsValid(Primary) ? Primary->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!IsValid(PrimaryMover) || !PrimaryMover->IsBackendAsync() || TargetServerFrame == INDEX_NONE)
	{
		ExecuteWallDragTargeting(RequestSerial);
		return;
	}

	const int32 CurrentServerFrame = PrimaryMover->GetLastTimeStep().ServerFrame;
	if (TargetServerFrame <= CurrentServerFrame)
	{
		ExecuteWallDragTargeting(RequestSerial);
		return;
	}

	const int32 ClampedTargetFrame = FMath::Min(TargetServerFrame, CurrentServerFrame + WallDragMaxTargetServerFrameLead);
	PendingTargetServerFrame = ClampedTargetFrame;
	PendingTargetingRequestSerial = RequestSerial;
	PendingFrameWaitMover = PrimaryMover;
	PrimaryMover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(FrameWaitTimer, TimeoutDelegate, WallDragFrameWaitTimeoutSeconds, false);
	}

	UE_LOGF(LogWallDragAbility, Verbose,
		"UGameplayAbility_WallDrag::OnActivationTargetDataSet waiting for server frame. PredKey=%d Current=%d Target=%d Clamped=%d",
		PredictionKey.Current, CurrentServerFrame, TargetServerFrame, ClampedTargetFrame);
}

void UGameplayAbility_WallDrag::OnTargetingSyncTimeout(const uint32 RequestSerial)
{
	if (!IsActive() || RequestSerial != TargetingRequestSerial)
	{
		return;
	}

	UE_LOGF(LogWallDragAbility, Warning,
		"UGameplayAbility_WallDrag::OnTargetingSyncTimeout fallback to immediate targeting. PendingTargetFrame=%d",
		PendingTargetServerFrame);
	CancelPendingTargetingSync();
	ExecuteWallDragTargeting(RequestSerial);
}

void UGameplayAbility_WallDrag::CancelPendingTargetingSync()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TargetDataWaitTimer);
		World->GetTimerManager().ClearTimer(FrameWaitTimer);
	}

	if (UAbilitySystemComponent* ASC = PendingTargetDataAbilitySystem.Get();
		IsValid(ASC) && PendingTargetDataDelegateHandle.IsValid())
	{
		ASC->AbilityTargetDataSetDelegate(PendingTargetDataSpecHandle, PendingTargetDataPredictionKey).Remove(PendingTargetDataDelegateHandle);
	}
	PendingTargetDataDelegateHandle.Reset();
	PendingTargetDataAbilitySystem.Reset();
	PendingTargetDataSpecHandle = FGameplayAbilitySpecHandle();
	PendingTargetDataPredictionKey = FPredictionKey();

	if (UMoverComponent* Mover = PendingFrameWaitMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);
	}
	PendingFrameWaitMover.Reset();
	PendingTargetServerFrame = INDEX_NONE;
	PendingTargetingRequestSerial = 0;
}

void UGameplayAbility_WallDrag::ExecuteWallDragTargeting(const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(TargetingPreset))
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary);
	if (!Targeting)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	FTargetingSourceContext SourceContext;
	SourceContext.SourceActor = Primary;
	SourceContext.SourceObject = this;
	const FTargetingRequestHandle RequestHandle = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);

	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(RequestHandle, FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_WallDrag::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext* SourceContext = FTargetingSourceContext::Find(RequestHandle);
	const bool bMatchesAvatar = IsValid(Primary) && SourceContext && SourceContext->SourceActor == Primary;

	APawn* SelectedTarget = nullptr;
	if (const UTargetingSubsystem* Targeting = bMatchesAvatar ? UTargetingSubsystem::GetTargetingSubsystem(Primary) : nullptr)
	{
		TArray<AActor*> Targets;
		Targeting->GetTargetingResultsActors(RequestHandle, Targets);
		if (!Targets.IsEmpty())
		{
			SelectedTarget = Cast<APawn>(Targets[0]);
		}
	}

	if (IsValid(SelectedTarget))
	{
		if (!HasAuthority(&ActivationInfo))
		{
			// 客户端预测命中后等待服务端结束通知复制。
			return;
		}

		UInteractionSessionComponent* SessionComp = UInteractionSessionComponent::FindOrCreate(Primary);
		if (IsValid(SessionComp) && CommitAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo))
		{
			FInteractionSessionInitParams SessionParams;
			SessionParams.Victim = SelectedTarget;
			SessionParams.TrackedReleaseInputTag = ReleaseTrackingInputTag;
			SessionParams.AttackerActiveEffect = AttackerActiveEffect;
			SessionParams.AttackerActiveLooseTag = WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active;
			SessionParams.VictimGrabbedEffect = VictimGrabbedEffect;
			SessionParams.VictimStunEffect = VictimStunEffect;
			SessionParams.VictimGrabbedLooseTag = Status_Grabbed;
			SessionParams.AttackerInterruptTags.AddTag(Status_Grabbed);
			SessionParams.AttackerInterruptTags.AddTag(Mover_IsClinched);
			SessionParams.bAttackerKeepPreferredPerspective = bAttackerKeepPreferredPerspective;
			SessionParams.bVictimForceThirdPerson = bVictimForceThirdPerson;
			SessionParams.CameraPerspectiveOverridePriority = CameraPerspectiveOverridePriority;

			if (SessionComp->BeginSession(SessionParams))
			{
				FAbilityStateTransitionPayload CarryPayload;
				CarryPayload.TargetActor = SelectedTarget;
				UE_LOGF(LogWallDragAbility, Log,
					"UGameplayAbility_WallDrag::OnTargetingCompleted session started -> Carry. Attacker=%ls Target=%ls",
					*GetNameSafe(Primary), *GetNameSafe(SelectedTarget));
				TransitionToState(CarryStateTag, CarryPayload);
				return;
			}

			UE_LOGF(LogWallDragAbility, Warning,
				"UGameplayAbility_WallDrag::OnTargetingCompleted BeginSession failed. Attacker=%ls Target=%ls",
				*GetNameSafe(Primary), *GetNameSafe(SelectedTarget));
		}
		else
		{
			UE_LOGF(LogWallDragAbility, Warning,
				"UGameplayAbility_WallDrag::OnTargetingCompleted CommitAbility or SessionComp failed. Attacker=%ls",
				*GetNameSafe(Primary));
		}
	}
	else if (HasAuthority(&ActivationInfo))
	{
		UE_LOGF(LogWallDragAbility, Log,
			"UGameplayAbility_WallDrag::OnTargetingCompleted no valid target found. Attacker=%ls",
			*GetNameSafe(Primary));
	}

	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
	}
}
