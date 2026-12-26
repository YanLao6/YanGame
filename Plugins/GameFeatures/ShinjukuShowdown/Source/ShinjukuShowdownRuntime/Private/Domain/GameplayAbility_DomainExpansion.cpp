#include "Domain/GameplayAbility_DomainExpansion.h"

#include "Abilities/Tasks/AbilityTask_WaitDelay.h"
#include "Camera/CameraGameplayTags.h"
#include "Camera/CameraShakeBase.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/Tasks/AbilityTask_PlayCameraShot.h"
#include "Components/AudioComponent.h"
#include "Domain/DomainExpansionComponent.h"
#include "Domain/DomainGameplayTags.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_DomainExpansion)

DEFINE_LOG_CATEGORY_STATIC(LogDomainAbility, Log, All);

namespace
{
	constexpr float PreparationPollInterval = 0.05f;
}

UGameplayAbility_DomainExpansion::UGameplayAbility_DomainExpansion()
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerExecution;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;

	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(DomainGameplayTags::Ability_ShinjukuShowdown_Domain);
	SetAssetTags(AssetTags);

	FAbilityTriggerData EventTrigger;
	EventTrigger.TriggerTag    = DomainGameplayTags::Event_ShinjukuShowdown_Domain_Start;
	EventTrigger.TriggerSource = EGameplayAbilityTriggerSource::GameplayEvent;
	AbilityTriggers.Add(EventTrigger);
}

void UGameplayAbility_DomainExpansion::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
                                                       FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	UDomainExpansionComponent* Component = UDomainExpansionComponent::Find(GetAvatarActorFromActorInfo());
	if (!Component || !TriggerEventData)
	{
		UE_LOGF(LogDomainAbility, Warning, "UGameplayAbility_DomainExpansion::ActivateAbility failed: Component=%ls TriggerEventData=%d",
			*GetNameSafe(Component), TriggerEventData != nullptr ? 1 : 0);
		K2_EndAbility();
		return;
	}

	APawn*      DomainOwner    = const_cast<APawn*>(Cast<APawn>(TriggerEventData->Instigator.Get()));
	APawn*      Target         = const_cast<APawn*>(Cast<APawn>(TriggerEventData->Target.Get()));
	const int32 StartedSession = Component->BeginDomain(DomainOwner, Target, Domain);
	if (StartedSession == 0)
	{
		UE_LOGF(LogDomainAbility, Warning, "UGameplayAbility_DomainExpansion::ActivateAbility BeginDomain returned 0 for Owner=%ls Target=%ls",
			*GetNameSafe(DomainOwner), *GetNameSafe(Target));
		K2_EndAbility();
		return;
	}

	if (!IsActive())
	{
		Component->EndDomain(StartedSession);
		return;
	}
	Coordinator = Component;
	SessionId   = StartedSession;
	Component->OnSessionFinished.AddDynamic(this, &ThisClass::HandleSessionFinished);
}

void UGameplayAbility_DomainExpansion::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
                                                  FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool>          EndingGuard(bIsAbilityEnding, true);
		UDomainExpansionComponent* Component = Coordinator.Get();
		Coordinator.Reset();
		const int32 EndingSession = SessionId;
		SessionId                 = 0;
		if (IsValid(Component))
		{
			Component->OnSessionFinished.RemoveDynamic(this, &ThisClass::HandleSessionFinished);
			if (EndingSession != 0)
			{
				Component->EndDomain(EndingSession);
			}
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_DomainExpansion::HandleSessionFinished(int32 FinishedSession)
{
	if (FinishedSession == SessionId)
	{
		SessionId = 0;
		K2_EndAbility();
	}
}

UGameplayAbility_PreDomainExpansion::UGameplayAbility_PreDomainExpansion()
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	CameraShotTag      = CameraGameplayTags::Camera_Shot_DomainExpansion;

	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(DomainGameplayTags::Ability_ShinjukuShowdown_Domain);
	SetAssetTags(AssetTags);

	ActivationBlockedTags.AddTag(DomainGameplayTags::Status_ShinjukuShowdown_Domain_Active);
	ActivationBlockedTags.AddTag(DomainGameplayTags::Status_ShinjukuShowdown_Domain_Burnout);
}

void UGameplayAbility_PreDomainExpansion::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
                                                          FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	bWindowElapsed      = false;
	ActivationStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	APawn* Pawn         = Cast<APawn>(GetAvatarActorFromActorInfo());
	if (!Pawn || !PreparationEffect || PreparationDuration <= 0.0f)
	{
		UE_LOGF(LogDomainAbility, Warning, "PreDomainExpansion failed: Pawn=%ls PreparationEffect=%ls Duration=%.2f",
			*GetNameSafe(Pawn), *GetNameSafe(PreparationEffect), PreparationDuration);
		K2_EndAbility();
		return;
	}

	Participant                          = Pawn;
	UDomainExpansionComponent* Component = UDomainExpansionComponent::Find(Pawn);
	Coordinator                          = Component;
	const bool bUseCoordinatorCloseup = PreparationPresentation.HasCloseupStages();
	const bool bUseCoordinatorVoice   = PreparationPresentation.VoiceSound != nullptr;

	if (Pawn->HasAuthority())
	{
		PreparationHandle = BP_ApplyGameplayEffectToOwner(PreparationEffect);
		bRegistered       = Component && Component->RegisterPreparation(Pawn, HeroTag, ExpansionAbility);
		if (!bRegistered)
		{
			UE_LOGF(LogDomainAbility, Log, "PreDomainExpansion registration rejected or matched immediately for Pawn=%ls", *GetNameSafe(Pawn));
			K2_EndAbility();
			return;
		}
		if (bUseCoordinatorCloseup || bUseCoordinatorVoice)
		{
			Component->StartPreparationPresentation(Pawn, PreparationPresentation);
		}
	}

	if (!bUseCoordinatorCloseup && CameraShotTag.IsValid())
	{
		if (UAbilityTask_PlayCameraShot* ShotTask = UAbilityTask_PlayCameraShot::PlayCameraShot(this, CameraShotTag))
		{
			CameraShotTask = ShotTask;
			ShotTask->ReadyForActivation();
		}
	}

	if (IsLocallyControlled())
	{
		if (USceneComponent* Root = Pawn->GetRootComponent())
		{
			if (PreparationVFX)
			{
				VFX = UNiagaraFunctionLibrary::SpawnSystemAttached(PreparationVFX, Root, NAME_None,
				                                                   FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true);
			}
			if (!bUseCoordinatorVoice && PreparationSound)
			{
				Audio = UGameplayStatics::SpawnSoundAttached(PreparationSound, Root);
			}
		}
		const APlayerController* Player = Cast<APlayerController>(Pawn->GetController());
		if (Player && Player->PlayerCameraManager && CameraMotion)
		{
			CameraManager  = Player->PlayerCameraManager.Get();
			CameraInstance = Player->PlayerCameraManager->StartCameraShake(CameraMotion);
		}
	}

	// 仅由权威服务端驱动前摇时长计时与正常结束，避免 LocalPredicted 客户端提前发送 ServerEndAbility 与服务端竞态导致被误判取消
	if (Pawn->HasAuthority())
	{
		WaitForWindow(FMath::Min(PreparationPollInterval, PreparationDuration));
	}
}

void UGameplayAbility_PreDomainExpansion::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
                                                     FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool>                  EndingGuard(bIsAbilityEnding, true);
		APawn*                             Pawn               = Participant.Get();
		Participant.Reset();
		UDomainExpansionComponent*         Component          = Coordinator.Get();
		Coordinator.Reset();
		const bool                         bFinishPreparation = bRegistered;
		bRegistered                                           = false;
		const FActiveGameplayEffectHandle  EffectToRemove     = PreparationHandle;
		PreparationHandle.Invalidate();
		if (bFinishPreparation && IsValid(Pawn) && Pawn->HasAuthority() && IsValid(Component))
		{
			const double ElapsedSeconds = GetWorld() ? (GetWorld()->GetTimeSeconds() - ActivationStartTime) : 0.0;
			UE_LOGF(LogDomainAbility, Log, "PreDomainExpansion ending on Authority: Pawn=%ls Cancelled=%d WindowElapsed=%d Elapsed=%.2fs/%.2fs",
				*GetNameSafe(Pawn), bWasCancelled ? 1 : 0, bWindowElapsed ? 1 : 0, ElapsedSeconds, PreparationDuration);
			Component->FinishPreparation(Pawn, bWasCancelled || !bWindowElapsed);
		}
		if (EffectToRemove.IsValid())
		{
			BP_RemoveGameplayEffectFromOwnerWithHandle(EffectToRemove);
		}
		if (UAbilityTask_PlayCameraShot* ShotTask = CameraShotTask.Get())
		{
			ShotTask->EndTask();
		}
		if (UNiagaraComponent* Niagara = VFX.Get())
		{
			Niagara->DestroyComponent();
		}
		if (UAudioComponent* Sound = Audio.Get())
		{
			Sound->Stop();
		}
		if (CameraManager.IsValid() && CameraInstance.IsValid())
		{
			CameraManager->StopCameraShake(CameraInstance.Get(), true);
		}
		CameraShotTask.Reset();
		VFX.Reset();
		Audio.Reset();
		CameraManager.Reset();
		CameraInstance.Reset();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

bool UGameplayAbility_PreDomainExpansion::HasPreparationWindowElapsed(double NowSeconds, double StartTimeSeconds, float DurationSeconds, float& OutRemainingSeconds)
{
	const double ElapsedSeconds   = FMath::Max(0.0, NowSeconds - StartTimeSeconds);
	const double RemainingSeconds = static_cast<double>(FMath::Max(DurationSeconds, 0.0f)) - ElapsedSeconds;
	if (RemainingSeconds <= KINDA_SMALL_NUMBER)
	{
		OutRemainingSeconds = 0.0f;
		return true;
	}
	OutRemainingSeconds = static_cast<float>(RemainingSeconds);
	return false;
}

void UGameplayAbility_PreDomainExpansion::HandleWindowElapsed()
{
	const APawn* Pawn = Participant.Get();
	if (!IsValid(Pawn) || !Pawn->HasAuthority())
	{
		return;
	}
	if (Coordinator.IsValid() && !Coordinator->IsPreparing(Participant.Get()))
	{
		K2_EndAbility();
		return;
	}

	const double Now              = GetWorld() ? GetWorld()->GetTimeSeconds() : (ActivationStartTime + static_cast<double>(PreparationDuration));
	float        RemainingSeconds = 0.0f;
	if (HasPreparationWindowElapsed(Now, ActivationStartTime, PreparationDuration, RemainingSeconds))
	{
		bWindowElapsed = true;
		K2_EndAbility();
	}
	else
	{
		WaitForWindow(FMath::Clamp(RemainingSeconds, 0.005f, PreparationPollInterval));
	}
}

void UGameplayAbility_PreDomainExpansion::WaitForWindow(float DelaySeconds)
{
	UAbilityTask_WaitDelay* Delay = UAbilityTask_WaitDelay::WaitDelay(this, FMath::Max(DelaySeconds, 0.005f));
	Delay->OnFinish.AddDynamic(this, &ThisClass::HandleWindowElapsed);
	Delay->ReadyForActivation();
}
