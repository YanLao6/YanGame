#include "Abilities/StateMachine/InteractionSessionComponent.h"

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "Camera/CameraStateComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InteractionSessionComponent)

DEFINE_LOG_CATEGORY_STATIC(LogInteractionSession, Log, All);

namespace
{
	int32 GInteractionSessionCounter = 0;
	constexpr EGameplayTagReplicationState InteractionSessionLooseTagRep = EGameplayTagReplicationState::CountToOwner;

	int32 AllocateInteractionSessionId()
	{
		if (GInteractionSessionCounter >= MAX_int32 - 1 || GInteractionSessionCounter < 0)
		{
			GInteractionSessionCounter = 0;
		}
		return ++GInteractionSessionCounter;
	}

	bool IsActorDeadOrInvalid(const AActor* Actor)
	{
		if (!IsValid(Actor))
		{
			return true;
		}
		const UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(Actor);
		return IsValid(HealthComp) && HealthComp->IsDeadOrDying();
	}
}

UInteractionSessionComponent::UInteractionSessionComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetIsReplicatedByDefault(true);
}

UInteractionSessionComponent* UInteractionSessionComponent::Find(const AActor* Owner)
{
	return IsValid(Owner) ? Owner->FindComponentByClass<UInteractionSessionComponent>() : nullptr;
}

UInteractionSessionComponent* UInteractionSessionComponent::FindOrCreate(AActor* Owner)
{
	if (!IsValid(Owner))
	{
		return nullptr;
	}

	if (UInteractionSessionComponent* Existing = Owner->FindComponentByClass<UInteractionSessionComponent>())
	{
		return Existing;
	}

	UInteractionSessionComponent* Created = NewObject<UInteractionSessionComponent>(Owner);
	if (IsValid(Created))
	{
		Owner->AddInstanceComponent(Created);
		Created->RegisterComponent();
	}
	return Created;
}

void UInteractionSessionComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, SessionId);
	DOREPLIFETIME(ThisClass, Victim);
	DOREPLIFETIME(ThisClass, ActiveStateTag);
	DOREPLIFETIME(ThisClass, TrackedReleaseInputTag);
}

bool UInteractionSessionComponent::BeginSession(const FInteractionSessionInitParams& Params)
{
	AActor* Attacker = GetOwner();
	if (!IsValid(Attacker) || !Attacker->HasAuthority() || !IsValid(Params.Victim) || Attacker == Params.Victim)
	{
		return false;
	}

	if (bSessionActive || bIsCleaningUp)
	{
		UE_LOGF(LogInteractionSession, Warning,
			"UInteractionSessionComponent::BeginSession rejected because session is active or cleaning up. Owner=%ls SessionId=%d",
			*GetNameSafe(Attacker), SessionId);
		return false;
	}

	if (IsActorDeadOrInvalid(Attacker) || IsActorDeadOrInvalid(Params.Victim))
	{
		return false;
	}

	SessionId = AllocateInteractionSessionId();
	Victim = Params.Victim;
	ActiveStateTag = FGameplayTag();
	TrackedReleaseInputTag = Params.TrackedReleaseInputTag;
	AttackerASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Attacker);
	VictimASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Params.Victim);

	bSessionActive = true;
	bIsCleaningUp = false;
	bIsTransitionPending = false;
	bInputReleased = false;
	LocalReportedReleaseSessionId = 0;
	bHasPendingTransitionPayload = false;
	PendingTransitionTargetTag = FGameplayTag();
	PendingTransitionPayload.Reset();

	BindSafetyListeners(*Attacker, *Params.Victim, Params.AttackerInterruptTags);
	ApplySharedStartEffects(Params);
	ApplyCameraPerspectiveOverrides(*Attacker, *Params.Victim, Params);

	UpdateComponentTickState();
	Attacker->ForceNetUpdate();

	UE_LOGF(LogInteractionSession, Log,
		"UInteractionSessionComponent::BeginSession started. SessionId=%d Attacker=%ls Victim=%ls TrackedInput=%ls",
		SessionId, *GetNameSafe(Attacker), *GetNameSafe(Params.Victim), *TrackedReleaseInputTag.ToString());
	return true;
}

void UInteractionSessionComponent::FinishSession(const bool bWasAborted, const TCHAR* Reason)
{
	if (!bSessionActive || bIsCleaningUp)
	{
		return;
	}

	CleanupSessionInternal(bWasAborted, Reason);
}

void UInteractionSessionComponent::AbortSession(const TCHAR* Reason)
{
	if (!bSessionActive || bIsCleaningUp)
	{
		return;
	}

	CleanupSessionInternal(/*bWasAborted=*/true, Reason);
}

APawn* UInteractionSessionComponent::GetVictimPawn() const
{
	return Cast<APawn>(Victim.Get());
}

void UInteractionSessionComponent::NotifyInputReleased()
{
	if (!bSessionActive || bIsCleaningUp || bInputReleased)
	{
		return;
	}

	const AActor* OwnerActor = GetOwner();
	if (IsValid(OwnerActor) && !OwnerActor->HasAuthority())
	{
		return;
	}

	bInputReleased = true;
	UE_LOGF(LogInteractionSession, Log,
		"UInteractionSessionComponent::NotifyInputReleased. SessionId=%d ActiveState=%ls",
		SessionId, *ActiveStateTag.ToString());

	OnSessionInputReleased.Broadcast();
}

void UInteractionSessionComponent::ServerNotifyInputReleased_Implementation(const int32 InSessionId)
{
	if (!bSessionActive || bIsCleaningUp || InSessionId == 0 || InSessionId != SessionId)
	{
		return;
	}

	NotifyInputReleased();
}

void UInteractionSessionComponent::RegisterActiveState(UAbilityStateBase* State)
{
	if (!bSessionActive || !IsValid(State))
	{
		return;
	}

	ActiveState = State;
	ActiveStateTag = State->GetStateTag();
	bIsTransitionPending = false;

	if (AActor* OwnerActor = GetOwner(); IsValid(OwnerActor) && OwnerActor->HasAuthority())
	{
		OwnerActor->ForceNetUpdate();
	}

	UE_LOGF(LogInteractionSession, Log,
		"UInteractionSessionComponent::RegisterActiveState. SessionId=%d State=%ls",
		SessionId, *ActiveStateTag.ToString());
}

void UInteractionSessionComponent::UnregisterActiveState(UAbilityStateBase* State)
{
	if (ActiveState.Get() == State)
	{
		ActiveState.Reset();
		if (!bIsTransitionPending)
		{
			ActiveStateTag = FGameplayTag();
		}
	}
}

void UInteractionSessionComponent::MarkTransitionPending(const bool bPending)
{
	bIsTransitionPending = bPending;
}

void UInteractionSessionComponent::SetPendingTransitionPayload(const FGameplayTag& TargetStateTag, const FAbilityStateTransitionPayload& Payload)
{
	PendingTransitionTargetTag = TargetStateTag;
	PendingTransitionPayload = Payload;
	bHasPendingTransitionPayload = TargetStateTag.IsValid();
}

bool UInteractionSessionComponent::ConsumePendingTransitionPayload(const FGameplayTag& StateTag, FAbilityStateTransitionPayload& OutPayload)
{
	if (!bHasPendingTransitionPayload)
	{
		return false;
	}

	if (PendingTransitionTargetTag.IsValid() && StateTag.IsValid() && PendingTransitionTargetTag != StateTag)
	{
		return false;
	}

	OutPayload = MoveTemp(PendingTransitionPayload);
	PendingTransitionPayload.Reset();
	PendingTransitionTargetTag = FGameplayTag();
	bHasPendingTransitionPayload = false;
	return true;
}

void UInteractionSessionComponent::RemoveVictimControlEffects()
{
	if (UAbilitySystemComponent* TargetASC = VictimASC.Get())
	{
		for (const FActiveGameplayEffectHandle& Handle : VictimControlEffectHandles)
		{
			if (Handle.IsValid())
			{
				TargetASC->RemoveActiveGameplayEffect(Handle);
			}
		}
		if (OwnedLooseVictimGrabbedTag.IsValid())
		{
			TargetASC->RemoveLooseGameplayTag(OwnedLooseVictimGrabbedTag, 1, InteractionSessionLooseTagRep);
		}
	}

	VictimControlEffectHandles.Reset();
	VictimStunEffectHandle = FActiveGameplayEffectHandle();
	OwnedLooseVictimGrabbedTag = FGameplayTag();
}

void UInteractionSessionComponent::RemoveVictimStunEffect()
{
	if (!VictimStunEffectHandle.IsValid())
	{
		return;
	}

	if (UAbilitySystemComponent* TargetASC = VictimASC.Get())
	{
		TargetASC->RemoveActiveGameplayEffect(VictimStunEffectHandle);
	}
	VictimControlEffectHandles.Remove(VictimStunEffectHandle);
	VictimStunEffectHandle = FActiveGameplayEffectHandle();
}

bool UInteractionSessionComponent::IsVictimStillStunned() const
{
	const UAbilitySystemComponent* TargetASC = VictimASC.Get();
	return IsValid(TargetASC) && VictimStunEffectHandle.IsValid()
		&& TargetASC->GetActiveGameplayEffect(VictimStunEffectHandle) != nullptr;
}

FActiveGameplayEffectHandle UInteractionSessionComponent::ApplyEffectToVictim(const TSubclassOf<UGameplayEffect> EffectClass, const bool bTrackAsVictimControl, const UObject* SourceObject)
{
	UAbilitySystemComponent* TargetASC = VictimASC.Get();
	if (!EffectClass || !IsValid(TargetASC))
	{
		return FActiveGameplayEffectHandle();
	}

	UAbilitySystemComponent* InstigatorASC = IsValid(AttackerASC.Get()) ? AttackerASC.Get() : TargetASC;
	FGameplayEffectContextHandle Context = InstigatorASC->MakeEffectContext();
	Context.AddSourceObject(SourceObject ? SourceObject : this);
	const FGameplayEffectSpecHandle Spec = InstigatorASC->MakeOutgoingSpec(EffectClass, 1.0f, Context);
	if (!Spec.IsValid())
	{
		return FActiveGameplayEffectHandle();
	}

	const FActiveGameplayEffectHandle Handle = InstigatorASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
	if (bTrackAsVictimControl && Handle.IsValid())
	{
		VictimControlEffectHandles.Add(Handle);
	}
	return Handle;
}

FActiveGameplayEffectHandle UInteractionSessionComponent::ApplyEffectToAttacker(const TSubclassOf<UGameplayEffect> EffectClass, const bool bTrackAsAttackerOwned, const UObject* SourceObject)
{
	UAbilitySystemComponent* SourceASC = AttackerASC.Get();
	if (!EffectClass || !IsValid(SourceASC))
	{
		return FActiveGameplayEffectHandle();
	}

	FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
	Context.AddSourceObject(SourceObject ? SourceObject : this);
	const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(EffectClass, 1.0f, Context);
	if (!Spec.IsValid())
	{
		return FActiveGameplayEffectHandle();
	}

	const FActiveGameplayEffectHandle Handle = SourceASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
	if (bTrackAsAttackerOwned && Handle.IsValid())
	{
		AttackerOwnedEffectHandles.Add(Handle);
	}
	return Handle;
}

bool UInteractionSessionComponent::PushSessionCameraShot(const FGameplayTag ShotTag, const int32 PriorityOverride, const float ScalarParam, const bool bApplyToVictim)
{
	if (!bSessionActive || !ShotTag.IsValid())
	{
		return false;
	}

	AActor* AttackerActor = GetOwner();
	AActor* VictimActor = Victim.Get();
	if (!IsValid(AttackerActor))
	{
		return false;
	}

	// 先推入新运镜，再回收旧运镜句柄，实现同会话内从特写 1 到特写 2 的零空窗平滑替换。
	const FCameraShotHandle PreviousAttackerHandle = AttackerShotHandle;
	const FCameraShotHandle PreviousVictimHandle = VictimShotHandle;
	UCameraStateComponent* PreviousAttackerCam = AttackerShotCameraComp.Get();
	UCameraStateComponent* PreviousVictimCam = VictimShotCameraComp.Get();

	FCameraShotHandle NewAttackerHandle;
	UCameraStateComponent* NewAttackerCam = UCameraStateComponent::FindCameraStateComponent(AttackerActor);
	if (IsValid(NewAttackerCam))
	{
		FCameraShotRequest AttackerReq;
		AttackerReq.ShotTag = ShotTag;
		AttackerReq.AnchorActor = AttackerActor;
		AttackerReq.FocusTarget = VictimActor;
		AttackerReq.PriorityOverride = PriorityOverride;
		AttackerReq.ScalarParam = ScalarParam;
		AttackerReq.SourceObject = this;
		NewAttackerHandle = NewAttackerCam->PushCameraShot(AttackerReq);
	}

	FCameraShotHandle NewVictimHandle;
	UCameraStateComponent* NewVictimCam = (bApplyToVictim && IsValid(VictimActor))
		? UCameraStateComponent::FindCameraStateComponent(VictimActor)
		: nullptr;
	if (IsValid(NewVictimCam))
	{
		FCameraShotRequest VictimReq;
		VictimReq.ShotTag = ShotTag;
		VictimReq.AnchorActor = AttackerActor;
		VictimReq.FocusTarget = VictimActor;
		VictimReq.PriorityOverride = PriorityOverride;
		VictimReq.ScalarParam = ScalarParam;
		VictimReq.SourceObject = this;
		NewVictimHandle = NewVictimCam->PushCameraShot(VictimReq);
	}

	AttackerShotCameraComp = NewAttackerHandle.IsValid() ? NewAttackerCam : nullptr;
	AttackerShotHandle = NewAttackerHandle;
	VictimShotCameraComp = NewVictimHandle.IsValid() ? NewVictimCam : nullptr;
	VictimShotHandle = NewVictimHandle;
	ActiveCameraShotTag = (NewAttackerHandle.IsValid() || NewVictimHandle.IsValid()) ? ShotTag : FGameplayTag();

	if (PreviousAttackerHandle.IsValid() && IsValid(PreviousAttackerCam))
	{
		PreviousAttackerCam->PopCameraShot(PreviousAttackerHandle);
	}
	if (PreviousVictimHandle.IsValid() && IsValid(PreviousVictimCam))
	{
		PreviousVictimCam->PopCameraShot(PreviousVictimHandle);
	}

	UE_LOGF(LogInteractionSession, Log,
		"UInteractionSessionComponent::PushSessionCameraShot SessionId=%d ShotTag=%ls Scalar=%.2f ApplyVictim=%d AttackerHandle=%d VictimHandle=%d",
		SessionId, *ShotTag.ToString(), ScalarParam, bApplyToVictim ? 1 : 0, AttackerShotHandle.HandleId, VictimShotHandle.HandleId);

	return AttackerShotHandle.IsValid() || VictimShotHandle.IsValid();
}

void UInteractionSessionComponent::PopSessionCameraShot()
{
	if (AttackerShotHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = AttackerShotCameraComp.Get())
		{
			CamComp->PopCameraShot(AttackerShotHandle);
		}
		AttackerShotHandle.Reset();
	}
	AttackerShotCameraComp.Reset();

	if (VictimShotHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = VictimShotCameraComp.Get())
		{
			CamComp->PopCameraShot(VictimShotHandle);
		}
		VictimShotHandle.Reset();
	}
	VictimShotCameraComp.Reset();
	ActiveCameraShotTag = FGameplayTag();
}

void UInteractionSessionComponent::PlayCameraShakeOnParticipants(const FGameplayTag& ShakeTag, const float Scale) const
{
	if (!ShakeTag.IsValid() || Scale <= 0.0f)
	{
		return;
	}

	if (UCameraStateComponent* AttackerCam = UCameraStateComponent::FindCameraStateComponent(GetOwner()))
	{
		AttackerCam->PlayCameraShakeByTag(ShakeTag, Scale);
	}
	if (const AActor* VictimActor = Victim.Get())
	{
		if (UCameraStateComponent* VictimCam = UCameraStateComponent::FindCameraStateComponent(VictimActor))
		{
			VictimCam->PlayCameraShakeByTag(ShakeTag, Scale);
		}
	}
}

void UInteractionSessionComponent::TriggerGameplayCue(const FGameplayTag& CueTag, const FVector& Location, const FVector& Normal) const
{
	UAbilitySystemComponent* SourceASC = AttackerASC.Get();
	if (!CueTag.IsValid() || !IsValid(SourceASC))
	{
		return;
	}

	FGameplayCueParameters CueParams;
	CueParams.Location = Location;
	CueParams.Normal = Normal;
	CueParams.Instigator = GetOwner();
	CueParams.EffectCauser = GetOwner();
	SourceASC->ExecuteGameplayCue(CueTag, CueParams);
}

void UInteractionSessionComponent::TickComponent(const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	PollLocalInputRelease();

	if (bSessionActive && !bIsCleaningUp)
	{
		if (UAbilityStateBase* CurrentState = ActiveState.Get(); IsValid(CurrentState) && CurrentState->IsActive())
		{
			CurrentState->TickState(DeltaTime);
		}
	}
}

void UInteractionSessionComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	AbortSession(TEXT("OwnerEndPlay"));
	Super::EndPlay(EndPlayReason);
}

void UInteractionSessionComponent::OnRep_SessionId()
{
	if (SessionId == 0)
	{
		LocalReportedReleaseSessionId = 0;
	}
	UpdateComponentTickState();
	PollLocalInputRelease();
}

void UInteractionSessionComponent::OnRep_TrackedReleaseInputTag()
{
	UpdateComponentTickState();
	PollLocalInputRelease();
}

void UInteractionSessionComponent::OnParticipantEndPlay(AActor* Actor, const EEndPlayReason::Type Reason)
{
	AbortSession(TEXT("ParticipantEndPlay"));
}

void UInteractionSessionComponent::OnParticipantDeathStarted(AActor* OwningActor)
{
	AbortSession(TEXT("ParticipantDeath"));
}

void UInteractionSessionComponent::OnAttackerInterruptTagChanged(const FGameplayTag Tag, const int32 NewCount)
{
	if (NewCount > 0 && bSessionActive && !bIsCleaningUp)
	{
		AbortSession(TEXT("AttackerInterruptedByThirdParty"));
	}
}

void UInteractionSessionComponent::BindSafetyListeners(AActor& Attacker, AActor& InVictim, const FGameplayTagContainer& InterruptTags)
{
	UnbindSafetyListeners();

	Attacker.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);
	InVictim.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);

	if (UYanHealthComponent* AttackerHealth = UYanHealthComponent::FindHealthComponent(&Attacker))
	{
		BoundAttackerHealth = AttackerHealth;
		AttackerHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	if (UYanHealthComponent* VictimHealth = UYanHealthComponent::FindHealthComponent(&InVictim))
	{
		BoundVictimHealth = VictimHealth;
		VictimHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}

	if (UAbilitySystemComponent* SourceASC = AttackerASC.Get())
	{
		for (const FGameplayTag& InterruptTag : InterruptTags)
		{
			if (!InterruptTag.IsValid())
			{
				continue;
			}
			const FDelegateHandle Handle = SourceASC->RegisterGameplayTagEvent(InterruptTag, EGameplayTagEventType::NewOrRemoved)
				.AddUObject(this, &ThisClass::OnAttackerInterruptTagChanged);
			AttackerInterruptTagHandles.Emplace(InterruptTag, Handle);
		}
	}
}

void UInteractionSessionComponent::UnbindSafetyListeners()
{
	if (AActor* Attacker = GetOwner(); IsValid(Attacker))
	{
		Attacker->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
	}
	if (AActor* VictimActor = Victim.Get(); IsValid(VictimActor))
	{
		VictimActor->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
	}

	if (UYanHealthComponent* AttackerHealth = BoundAttackerHealth.Get())
	{
		AttackerHealth->OnDeathStarted.RemoveDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	BoundAttackerHealth.Reset();

	if (UYanHealthComponent* VictimHealth = BoundVictimHealth.Get())
	{
		VictimHealth->OnDeathStarted.RemoveDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	BoundVictimHealth.Reset();

	if (UAbilitySystemComponent* SourceASC = AttackerASC.Get())
	{
		for (const TPair<FGameplayTag, FDelegateHandle>& Entry : AttackerInterruptTagHandles)
		{
			if (Entry.Key.IsValid() && Entry.Value.IsValid())
			{
				SourceASC->RegisterGameplayTagEvent(Entry.Key, EGameplayTagEventType::NewOrRemoved).Remove(Entry.Value);
			}
		}
	}
	AttackerInterruptTagHandles.Reset();
}

void UInteractionSessionComponent::ApplySharedStartEffects(const FInteractionSessionInitParams& Params)
{
	if (UAbilitySystemComponent* SourceASC = AttackerASC.Get())
	{
		if (Params.AttackerActiveEffect)
		{
			ApplyEffectToAttacker(Params.AttackerActiveEffect, /*bTrackAsAttackerOwned=*/true, this);
		}
		else if (Params.AttackerActiveLooseTag.IsValid())
		{
			SourceASC->AddLooseGameplayTag(Params.AttackerActiveLooseTag, 1, InteractionSessionLooseTagRep);
			OwnedLooseAttackerActiveTag = Params.AttackerActiveLooseTag;
		}
	}

	if (UAbilitySystemComponent* TargetASC = VictimASC.Get())
	{
		VictimStunEffectHandle = ApplyEffectToVictim(Params.VictimStunEffect, /*bTrackAsVictimControl=*/true, this);
		ApplyEffectToVictim(Params.VictimGrabbedEffect, /*bTrackAsVictimControl=*/true, this);

		if (Params.VictimGrabbedLooseTag.IsValid() && !TargetASC->HasMatchingGameplayTag(Params.VictimGrabbedLooseTag))
		{
			TargetASC->AddLooseGameplayTag(Params.VictimGrabbedLooseTag, 1, InteractionSessionLooseTagRep);
			OwnedLooseVictimGrabbedTag = Params.VictimGrabbedLooseTag;
		}
	}
}

void UInteractionSessionComponent::RemoveAllOwnedEffectsAndTags()
{
	RemoveVictimControlEffects();

	if (UAbilitySystemComponent* SourceASC = AttackerASC.Get())
	{
		for (const FActiveGameplayEffectHandle& Handle : AttackerOwnedEffectHandles)
		{
			if (Handle.IsValid())
			{
				SourceASC->RemoveActiveGameplayEffect(Handle);
			}
		}
		if (OwnedLooseAttackerActiveTag.IsValid())
		{
			SourceASC->RemoveLooseGameplayTag(OwnedLooseAttackerActiveTag, 1, InteractionSessionLooseTagRep);
		}
	}

	AttackerOwnedEffectHandles.Reset();
	OwnedLooseAttackerActiveTag = FGameplayTag();
}

void UInteractionSessionComponent::ApplyCameraPerspectiveOverrides(AActor& Attacker, AActor& InVictim, const FInteractionSessionInitParams& Params)
{
	ClearCameraPerspectiveOverrides();

	if (!Params.bAttackerKeepPreferredPerspective)
	{
		if (UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(&Attacker))
		{
			AttackerPerspectiveCameraComp = CamComp;
			AttackerPerspectiveHandle = CamComp->PushPerspectiveOverride(
				ECameraPerspective::ThirdPerson,
				Params.CameraPerspectiveOverridePriority,
				this);
		}
	}

	if (Params.bVictimForceThirdPerson)
	{
		if (UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(&InVictim))
		{
			VictimPerspectiveCameraComp = CamComp;
			VictimPerspectiveHandle = CamComp->PushPerspectiveOverride(
				ECameraPerspective::ThirdPerson,
				Params.CameraPerspectiveOverridePriority,
				this);
		}
	}
}

void UInteractionSessionComponent::ClearCameraPerspectiveOverrides()
{
	if (AttackerPerspectiveHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = AttackerPerspectiveCameraComp.Get())
		{
			CamComp->PopPerspectiveOverride(AttackerPerspectiveHandle);
		}
		AttackerPerspectiveHandle.Reset();
	}
	AttackerPerspectiveCameraComp.Reset();

	if (VictimPerspectiveHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = VictimPerspectiveCameraComp.Get())
		{
			CamComp->PopPerspectiveOverride(VictimPerspectiveHandle);
		}
		VictimPerspectiveHandle.Reset();
	}
	VictimPerspectiveCameraComp.Reset();
}

void UInteractionSessionComponent::PollLocalInputRelease()
{
	if (SessionId == 0 || !TrackedReleaseInputTag.IsValid() || LocalReportedReleaseSessionId == SessionId)
	{
		return;
	}

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!IsValid(OwnerPawn) || !OwnerPawn->IsLocallyControlled())
	{
		return;
	}

	const UModularAbilitySystemComponent* ModularASC = Cast<UModularAbilitySystemComponent>(
		UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(OwnerPawn));
	if (!IsValid(ModularASC) || ModularASC->IsInputTagActive(TrackedReleaseInputTag))
	{
		return;
	}

	LocalReportedReleaseSessionId = SessionId;
	if (OwnerPawn->HasAuthority())
	{
		NotifyInputReleased();
	}
	else
	{
		ServerNotifyInputReleased(SessionId);
	}
}

void UInteractionSessionComponent::UpdateComponentTickState()
{
	const bool bShouldTick = bSessionActive || (SessionId != 0 && TrackedReleaseInputTag.IsValid());
	SetComponentTickEnabled(bShouldTick);
}

void UInteractionSessionComponent::CleanupSessionInternal(const bool bWasAborted, const TCHAR* Reason)
{
	bIsCleaningUp = true;

	UE_LOGF(LogInteractionSession, Log,
		"UInteractionSessionComponent::CleanupSessionInternal SessionId=%d ActiveState=%ls Aborted=%d Reason=%ls",
		SessionId, *ActiveStateTag.ToString(), bWasAborted ? 1 : 0, Reason ? Reason : TEXT("Unknown"));

	// 先通知活跃状态能力执行退出与结束，保证其底层移动/CAS/定时器在共享状态释放前完整收尾。
	if (UAbilityStateBase* CurrentState = ActiveState.Get(); IsValid(CurrentState) && CurrentState->IsActive())
	{
		ActiveState.Reset();
		if (bWasAborted)
		{
			CurrentState->HandleSessionAborted();
		}
	}
	else
	{
		ActiveState.Reset();
	}

	PopSessionCameraShot();
	ClearCameraPerspectiveOverrides();
	RemoveAllOwnedEffectsAndTags();
	UnbindSafetyListeners();

	bSessionActive = false;
	bIsTransitionPending = false;
	bInputReleased = false;
	bHasPendingTransitionPayload = false;
	PendingTransitionTargetTag = FGameplayTag();
	PendingTransitionPayload.Reset();

	SessionId = 0;
	Victim = nullptr;
	ActiveStateTag = FGameplayTag();
	TrackedReleaseInputTag = FGameplayTag();
	LocalReportedReleaseSessionId = 0;
	AttackerASC.Reset();
	VictimASC.Reset();

	UpdateComponentTickState();

	if (AActor* OwnerActor = GetOwner(); IsValid(OwnerActor) && OwnerActor->HasAuthority())
	{
		OwnerActor->ForceNetUpdate();
	}

	bIsCleaningUp = false;
	OnSessionFinished.Broadcast(bWasAborted);
}
