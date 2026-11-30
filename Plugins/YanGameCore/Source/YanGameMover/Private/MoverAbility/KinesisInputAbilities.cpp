#include "MoverAbility/KinesisInputAbilities.h"

#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameplayEffect.h"
#include "GameplayPrediction.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Messages/VerbMessageHelpers.h"
#include "MoverAbility/YanKinesisAbility.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverLibrary/MoverQueryLibrary.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(KinesisInputAbilities)

UKinesisControlAbility::UKinesisControlAbility()
{
	KinesisEventTag = FGameplayTag::RequestGameplayTag(TEXT("Event.Kinesis.Release"));
}

void UKinesisControlAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	// 基类已结算消耗并在结束时施加冷却，不重复 CommitAbility。
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	AActor* Avatar = GetAvatarActorFromActorInfo();
	SessionAvatar = Avatar;
	UYanKinesisAbility::BeginKinesisControlSession(Avatar, EngageThreshold);
	LastPushDownTime = -1.0;
	LastPullDownTime = -1.0;
	bEngaged = false;
	bDestinationKeyDown = false;
	ControlledTarget.Reset();
	LockedDestination.Reset();

	APlayerController* Controller = GetOwningPlayerController();
	UWorld* World = Avatar ? Avatar->GetWorld() : nullptr;
	bTrackingGesture = IsLocallyControlled() && Controller && World;
	if (!bTrackingGesture)
	{
		return;
	}

	GestureStartRotation = Controller->GetControlRotation();
	ControlledTarget = UYanKinesisAbility::FindKinesisTarget(Cast<APawn>(Avatar), TargetMaxDistance, TargetScreenRadiusRatio);
	FTimerManager& Timers = World->GetTimerManager();
	Timers.SetTimer(ModifierPollTimer, this, &UKinesisControlAbility::PollModifierKeys, FMath::Max(ModifierPollInterval, 0.001f), true);
	if (EngageThreshold > 0.f)
	{
		Timers.SetTimer(EngageTimer, this, &UKinesisControlAbility::HandleEngaged, EngageThreshold);
	}
	else
	{
		HandleEngaged();
	}
}

void UKinesisControlAbility::K2_InputReleased_Implementation()
{
	if (bEngaged)
	{
		SendKinesisEvent();
	}
	K2_EndAbility();
}

void UKinesisControlAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		AActor* Avatar = SessionAvatar.Get();
		UWorld* World = Avatar ? Avatar->GetWorld() : GetWorld();
		if (World)
		{
			World->GetTimerManager().ClearTimer(ModifierPollTimer);
			World->GetTimerManager().ClearTimer(EngageTimer);
		}
		UYanKinesisAbility::EndKinesisControlSession(Avatar, bWasCancelled);
		if (bEngaged)
		{
			bEngaged = false;
			UYanKinesisAbility::NotifyKinesisControlState(ControlledTarget.Get(), Avatar, false);
		}
		bTrackingGesture = false;
		ControlledTarget.Reset();
		LockedDestination.Reset();
		SessionAvatar.Reset();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UKinesisControlAbility::HandleEngaged()
{
	if (!bTrackingGesture || !IsActive())
	{
		return;
	}

	bEngaged = true;
	UYanKinesisAbility::NotifyKinesisControlState(ControlledTarget.Get(), SessionAvatar.Get(), true);
	if (bEngaged)
	{
		OnControlEngaged(ControlledTarget.Get());
	}
}

void UKinesisControlAbility::PollModifierKeys()
{
	APlayerController* Controller = GetOwningPlayerController();
	const UWorld* World = Controller ? Controller->GetWorld() : nullptr;
	if (!bTrackingGesture || !Controller || !World)
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	if (Controller->IsInputKeyDown(PushKey))
	{
		LastPushDownTime = Now;
	}
	if (Controller->IsInputKeyDown(PullKey))
	{
		LastPullDownTime = Now;
	}

	const bool bDownNow = Controller->IsInputKeyDown(DestinationKey);
	const bool bPressedThisPoll = bDownNow && !bDestinationKeyDown;
	bDestinationKeyDown = bDownNow;
	if (bPressedThisPoll)
	{
		// 准心未选中目标时保留上次有效目的地。
		if (AActor* Destination = UYanKinesisAbility::FindKinesisTarget(Cast<APawn>(SessionAvatar.Get()), TargetMaxDistance, TargetScreenRadiusRatio, ControlledTarget.Get()))
		{
			LockedDestination = Destination;
			OnDestinationLocked(Destination);
		}
	}
}

void UKinesisControlAbility::SendKinesisEvent()
{
	UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
	const UWorld* World = GetWorld();
	if (!bTrackingGesture || !ASC || !World || !KinesisEventTag.IsValid())
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	const bool bPushHeld = LastPushDownTime >= 0.0 && Now - LastPushDownTime <= ModifierLookbackSeconds;
	const bool bPullHeld = LastPullDownTime >= 0.0 && Now - LastPullDownTime <= ModifierLookbackSeconds;
	FGameplayEventData Payload;
	Payload.EventMagnitude = ResolveGestureAngle();
	Payload.Target = ControlledTarget.Get();
	Payload.OptionalObject = LockedDestination.Get();
	UYanKinesisAbility::EncodeControlModifierTags(bPushHeld, bPullHeld, Payload.InstigatorTags);

	// 事件由本地 ASC 启动预测技能，服务端从激活负载中读取目标提名、目的地和手势。
	FScopedPredictionWindow PredictionWindow(ASC, /*CanGenerateNewKey=*/true);
	ASC->HandleGameplayEvent(KinesisEventTag, &Payload);
}

float UKinesisControlAbility::ResolveGestureAngle() const
{
	const APlayerController* Controller = GetOwningPlayerController();
	if (!bTrackingGesture || !Controller)
	{
		return -1.f;
	}

	const FRotator DeltaRotation = (Controller->GetControlRotation() - GestureStartRotation).GetNormalized();
	return UYanKinesisAbility::EncodeAimScreenDirection(FVector2D(DeltaRotation.Yaw, DeltaRotation.Pitch), MinGestureDegrees);
}

APlayerController* UKinesisControlAbility::GetOwningPlayerController() const
{
	const APawn* Pawn = Cast<APawn>(SessionAvatar.Get());
	return Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
}

void UKineticPullAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (IsLocallyControlled())
	{
		OnPullCast();
	}

	if (AActor* Avatar = GetAvatarActorFromActorInfo(); IsActive() && IsValid(Avatar) && Avatar->HasAuthority())
	{
		PullTargetsInCone(*Avatar);
	}
}

void UKineticPullAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

void UKineticPullAbility::PullTargetsInCone(AActor& Avatar) const
{
	UAbilitySystemComponent* InstigatorASC = GetAbilitySystemComponentFromActorInfo();
	UMoverComponent* MoverComp = Avatar.FindComponentByClass<UMoverComponent>();
	UWorld* World = Avatar.GetWorld();
	if (!InstigatorASC || !MoverComp || !World || !PullEffect || MaxTargets <= 0)
	{
		return;
	}

	FVector ViewLocation;
	FVector ViewForward;
	if (!UMoverQueryLibrary::GetOwnerViewLocationAndForward(MoverComp, ViewLocation, ViewForward))
	{
		return;
	}

	struct FCandidate
	{
		TWeakObjectPtr<APawn> Pawn;
		double Alignment;
	};
	TArray<FCandidate> Targets;
	const double MinValidDistance = FMath::Max(MinDistance, 1.f);
	const double CosHalfAngle = FMath::Cos(FMath::DegreesToRadians(ConeHalfAngleDegrees));
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Candidate = *It;
		if (Candidate == &Avatar || !UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Candidate))
		{
			continue;
		}
		const FVector Location = Candidate->GetActorLocation();
		const FVector ToTarget = Location - ViewLocation;
		const double Distance = ToTarget.Size();
		if (Distance > MaxDistance || Distance < MinValidDistance)
		{
			continue;
		}
		const double Alignment = FVector::DotProduct(ViewForward, ToTarget / Distance);
		if (Alignment < CosHalfAngle || !UMoverTargetingLibrary::HasLineOfSightToTarget(&Avatar, ViewLocation, Candidate, Location))
		{
			continue;
		}

		int32 Index = 0;
		while (Index < Targets.Num() && Targets[Index].Alignment >= Alignment)
		{
			++Index;
		}
		if (Index < MaxTargets)
		{
			Targets.Insert(FCandidate{Candidate, Alignment}, Index);
			if (Targets.Num() > MaxTargets)
			{
				Targets.Pop(EAllowShrinking::No);
			}
		}
	}

	for (const FCandidate& Candidate : Targets)
	{
		APawn* Target = Candidate.Pawn.Get();
		if (Target)
		{
			if (UAbilitySystemComponent* TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Target))
			{
				UMoverGameplayLibrary::ApplyLaunchEffectToTarget(InstigatorASC, TargetASC, PullEffect, ComputePullVelocity(Target->GetActorLocation(), ViewLocation));
			}
		}
	}
}

FVector UKineticPullAbility::ComputePullVelocity(const FVector& TargetLocation, const FVector& ViewLocation) const
{
	const FVector ToInstigator = ViewLocation - TargetLocation;
	const FVector Direction = (ToInstigator.GetSafeNormal2D() + FVector::UpVector * UpwardRatio).GetSafeNormal();
	const float DistanceRatio = MaxDistance > 1.f ? static_cast<float>(FMath::Clamp(ToInstigator.Size() / MaxDistance, 0.0, 1.0)) : 1.f;
	const float Speed = FMath::Lerp(NearPullSpeed, FarPullSpeed, FMath::Pow(DistanceRatio, SpeedDistanceExponent));
	return Direction * Speed;
}
