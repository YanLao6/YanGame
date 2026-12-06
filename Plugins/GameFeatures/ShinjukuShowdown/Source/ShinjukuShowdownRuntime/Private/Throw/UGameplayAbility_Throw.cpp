#include "Throw/UGameplayAbility_Throw.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "NativeGameplayTags.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_Throw)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Ability_ShinjukuShowdown_Throw, "Ability.ShinjukuShowdown.Throw");

namespace
{
	constexpr double                       ThrowAlignmentTimeoutSeconds      = 1.0;
	constexpr float                        ThrowAlignmentPollIntervalSeconds = 0.001f;
	constexpr FTimerManagerTimerParameters ThrowAlignmentTimerParameters{.bLoop = true, .bMaxOncePerFrame = true};

	FTransform GetRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.f);
	}

	// 以受投者的当前位置为锚点，仅旋转场景的水平朝向，使动画中的双人连线与实际连线一致。
	bool TryCalculateThrowAlignmentTargets(const FTransform& AttackerInScene,
	                                       const FTransform& VictimInScene,
	                                       const FVector&    AttackerLocation,
	                                       const FVector&    VictimLocation,
	                                       FTransform&       OutAttackerTarget,
	                                       FTransform&       OutVictimTarget)
	{
		const FVector AuthoredDirection = (VictimInScene.GetLocation() - AttackerInScene.GetLocation()).GetSafeNormal2D();
		const FVector ActualDirection   = (VictimLocation - AttackerLocation).GetSafeNormal2D();
		if (AuthoredDirection.IsNearlyZero() || ActualDirection.IsNearlyZero())
		{
			return false;
		}

		const FQuat      SceneRotation = FRotator(0.0, ActualDirection.Rotation().Yaw - AuthoredDirection.Rotation().Yaw, 0.0).Quaternion();
		const FTransform SceneToWorld(SceneRotation, VictimLocation - SceneRotation.RotateVector(VictimInScene.GetLocation()));
		OutAttackerTarget = AttackerInScene * SceneToWorld;
		OutVictimTarget   = VictimInScene * SceneToWorld;
		return !OutAttackerTarget.ContainsNaN() && !OutVictimTarget.ContainsNaN();
	}

	// 忽略参与投技的对方 Actor，按与 UWorld::EncroachingBlockingGeometry 一致的缩容容差检查目标位姿是否被阻挡。
	bool IsTargetTransformBlocked(const UWorld& World, const AActor& Actor, const AActor& IgnoredPartner, const FTransform& TargetTransform)
	{
		const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Actor.GetRootComponent());
		if (!Capsule)
		{
			return true;
		}

		// 与引擎 CVarEncroachEpsilon（默认 0.15cm）一致，避免贴地站立时胶囊底部与地面产生误判。
		constexpr float EncroachEpsilon = 0.15f;
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ThrowAlignmentOverlap), /* bInTraceComplex = */ false, &Actor);
		FCollisionResponseParams ResponseParams;
		Capsule->InitSweepCollisionParams(QueryParams, ResponseParams);
		QueryParams.AddIgnoredActor(&IgnoredPartner);

		return World.OverlapBlockingTestByChannel(
			TargetTransform.GetLocation(),
			TargetTransform.GetRotation(),
			Capsule->GetCollisionObjectType(),
			Capsule->GetCollisionShape(-EncroachEpsilon),
			QueryParams,
			ResponseParams);
	}
}

UGameplayAbility_Throw::UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	SetAssetTags(FGameplayTagContainer(TAG_Ability_ShinjukuShowdown_Throw));
}

bool UGameplayAbility_Throw::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		return false;
	}

	const UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	return IsValid(PrimaryComponent) && PrimaryComponent->CanEnterAlignedScene(SceneAsset, SceneAsset->GetPrimaryRole());
}

void UGameplayAbility_Throw::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingThrowAlignment();
		UnbindSceneCallbacks();
	}

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
		return;
	}

	UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary);
	if (!Targeting)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
		return;
	}

	FTargetingSourceContext SourceContext;
	SourceContext.SourceActor  = Primary;
	SourceContext.SourceObject = SceneAsset;
	const FTargetingRequestHandle RequestHandle = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);

	// 查询结果只在完成回调中读取，请求由 TargetingSubsystem 在完成后释放。
	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(RequestHandle, FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_Throw::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingThrowAlignment();

		// 先解绑，再取消场景；CAS 离场可能同步广播，不能重入当前能力的结束流程。
		UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get();
		UnbindSceneCallbacks();
		if (bWasCancelled && IsValid(SceneComponent) && SceneComponent->IsInActiveScene())
		{
			SceneComponent->EarlyOutContextualAnimScene(/* bStopEveryone */ true);
		}
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_Throw::OnPrimaryLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
{
	if (IsActive() && SceneActorComponent == ActiveSceneComponent.Get())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), false);
	}
}

void UGameplayAbility_Throw::UnbindSceneCallbacks()
{
	if (UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get())
	{
		SceneComponent->OnLeftSceneDelegate.RemoveDynamic(this, &ThisClass::OnPrimaryLeftScene);
	}
	ActiveSceneComponent.Reset();
}

void UGameplayAbility_Throw::CancelPendingThrowAlignment()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AlignmentTimer);
	}

	const uint32 SceneId = PendingThrowBindings.GetID();
	PendingThrowBindings.Reset();
	AlignmentDeadline = 0.0;

	UMoverContextualAnimSceneActorComponent* PrimaryComp   = PendingPrimaryComponent.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingSecondaryComponent.Get();
	PendingPrimaryComponent.Reset();
	PendingSecondaryComponent.Reset();

	if (SceneId != 0)
	{
		if (IsValid(PrimaryComp))
		{
			PrimaryComp->CancelAlignedScenePreparation(SceneId);
		}
		if (IsValid(SecondaryComp))
		{
			SecondaryComp->CancelAlignedScenePreparation(SceneId);
		}
	}
}

void UGameplayAbility_Throw::PollThrowAlignment()
{
	UMoverContextualAnimSceneActorComponent* PrimaryComp   = PendingPrimaryComponent.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingSecondaryComponent.Get();
	const uint32                             SceneId       = PendingThrowBindings.GetID();

	if (IsValid(PrimaryComp) && IsValid(SecondaryComp)
	    && PrimaryComp->IsAlignedForScene(SceneId) && SecondaryComp->IsAlignedForScene(SceneId))
	{
		if (const UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(AlignmentTimer);
		}

		FContextualAnimSceneBindings SceneBindings = MoveTemp(PendingThrowBindings);
		PendingThrowBindings.Reset();
		PendingPrimaryComponent.Reset();
		PendingSecondaryComponent.Reset();
		AlignmentDeadline = 0.0;

		if (!PrimaryComp->IsInActiveScene() && !SecondaryComp->IsInActiveScene()
		    && PrimaryComp->StartPreparedContextualAnimScene(SceneBindings))
		{
			ActiveSceneComponent = PrimaryComp;
			PrimaryComp->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnPrimaryLeftScene);
			return;
		}

		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		SecondaryComp->CancelAlignedScenePreparation(SceneId);
		UE_LOGF(LogContextualAnim, Warning, "UGameplayAbility_Throw::PollThrowAlignment failed to start scene after alignment. SceneId=%u", SceneId);
		if (IsActive())
		{
			const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
			EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), true);
		}
		return;
	}

	const UWorld* World = GetWorld();
	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || !World || World->GetTimeSeconds() >= AlignmentDeadline)
	{
		UE_LOGF(LogContextualAnim, Warning, "UGameplayAbility_Throw::PollThrowAlignment aborted due to timeout or invalid participant. SceneId=%u", SceneId);
		CancelPendingThrowAlignment();
		if (IsActive())
		{
			const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
			EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), true);
		}
	}
}

void UGameplayAbility_Throw::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo      = GetCurrentActorInfo();
	APawn*                           Primary        = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext*   SourceContext  = FTargetingSourceContext::Find(RequestHandle);
	const bool                       bMatchesAvatar = IsValid(Primary) && SourceContext && SourceContext->SourceActor == Primary;
	if (const UTargetingSubsystem* Targeting = bMatchesAvatar ? UTargetingSubsystem::GetTargetingSubsystem(Primary) : nullptr)
	{
		TArray<AActor*> Targets;
		Targeting->GetTargetingResultsActors(RequestHandle, Targets);
		// Preset 已完成过滤与排序；服务端只用自己的首选结果发起场景。
		if (APawn* Secondary = Targets.IsEmpty() ? nullptr : Cast<APawn>(Targets[0]);
			Secondary && (!Primary->HasAuthority() || TryStartThrow(*Primary, *Secondary)))
		{
			return;
		}
	}

	// 启动场景可能间接触发能力回调，失败时只结束原来的激活。
	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		// 本地选人失败不会结束服务器上可能已经成功的投技。
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
	}
}

bool UGameplayAbility_Throw::TryStartThrow(APawn& Primary, APawn& Secondary)
{
	UWorld* World = Primary.GetWorld();
	if (!Primary.HasAuthority() || !World || !IsValid(SceneAsset))
	{
		return false;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComp   = Primary.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = Secondary.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || PrimaryComp == SecondaryComp)
	{
		return false;
	}

	FContextualAnimSceneBindings Bindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    SceneAsset,
		    FContextualAnimSceneBindingContext(&Primary),
		    FContextualAnimSceneBindingContext(&Secondary),
		    Bindings)
	    || !Bindings.IsValid() || Bindings.Num() != 2)
	{
		return false;
	}

	const FContextualAnimSceneBinding* Attacker = Bindings.GetPrimaryBinding();
	if (!Attacker || Attacker->GetActor() != &Primary)
	{
		return false;
	}
	const FContextualAnimSceneBinding& Victim       = Bindings.GetBindings()[Attacker == &Bindings.GetBindings()[0] ? 1 : 0];
	const UContextualAnimSceneAsset*   BoundScene   = Bindings.GetSceneAsset();
	const FName                        AttackerRole = Bindings.GetRoleFromBinding(*Attacker);
	const FName                        VictimRole   = Bindings.GetRoleFromBinding(Victim);
	const USkeletalMeshComponent*      AttackerMesh = Attacker->GetSkeletalMeshComponent();
	const USkeletalMeshComponent*      VictimMesh   = Victim.GetSkeletalMeshComponent();
	if (!PrimaryComp->CanEnterAlignedScene(BoundScene, AttackerRole)
	    || !SecondaryComp->CanEnterAlignedScene(BoundScene, VictimRole)
	    || !AttackerMesh || !VictimMesh || !AttackerMesh->GetAnimInstance() || !VictimMesh->GetAnimInstance())
	{
		return false;
	}

	const FContextualAnimTrack& AttackerTrack   = Bindings.GetAnimTrackFromBinding(*Attacker);
	const FContextualAnimTrack& VictimTrack     = Bindings.GetAnimTrackFromBinding(Victim);
	const auto*                 AttackerMontage = Cast<UAnimMontage>(AttackerTrack.Animation);
	const auto*                 VictimMontage   = Cast<UAnimMontage>(VictimTrack.Animation);
	if (!AttackerMontage || !VictimMontage)
	{
		return false;
	}

	const FTransform AttackerInScene = GetRootInScene(AttackerTrack, *AttackerMesh, Primary);
	const FTransform VictimInScene   = GetRootInScene(VictimTrack, *VictimMesh, Secondary);
	FTransform       AttackerTarget;
	FTransform       VictimTarget;
	if (!TryCalculateThrowAlignmentTargets(AttackerInScene, VictimInScene, Primary.GetActorLocation(), Secondary.GetActorLocation(), AttackerTarget, VictimTarget))
	{
		return false;
	}

	if (IsTargetTransformBlocked(*World, Primary, Secondary, AttackerTarget)
	    || IsTargetTransformBlocked(*World, Secondary, Primary, VictimTarget))
	{
		UE_LOGF(LogContextualAnim, Verbose, "UGameplayAbility_Throw::TryStartThrow blocked by geometry. Primary=%ls Secondary=%ls",
			*GetNameSafe(&Primary), *GetNameSafe(&Secondary));
		return false;
	}

	const uint32 SceneId                = Bindings.GetID();
	const FName  AttackerModeName       = PrimaryComp->GetMovementModeNameForScene(BoundScene, AttackerRole);
	const FName  VictimModeName         = SecondaryComp->GetMovementModeNameForScene(BoundScene, VictimRole);
	const float  SchedulingDelaySeconds = UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(&Primary);
	const float  AttackerDuration       = AttackerMontage->GetPlayLength() / FMath::Max(FMath::Abs(AttackerMontage->RateScale), KINDA_SMALL_NUMBER);
	const float  VictimDuration         = VictimMontage->GetPlayLength() / FMath::Max(FMath::Abs(VictimMontage->RateScale), KINDA_SMALL_NUMBER);
	const float  DurationSeconds        = FMath::Max(AttackerDuration, VictimDuration) + SchedulingDelaySeconds + 2.f;

	if (!PrimaryComp->BeginAlignedScenePreparation(SceneId, AttackerModeName, AttackerTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		return false;
	}

	if (!SecondaryComp->BeginAlignedScenePreparation(SceneId, VictimModeName, VictimTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		return false;
	}

	PendingThrowBindings      = MoveTemp(Bindings);
	PendingPrimaryComponent   = PrimaryComp;
	PendingSecondaryComponent = SecondaryComp;
	PendingThrowBindings.FindBindingByActor(&Primary)->GetContext().SetExternalTransform(PrimaryComp->AlignmentOffset * AttackerTarget);
	PendingThrowBindings.FindBindingByActor(&Secondary)->GetContext().SetExternalTransform(SecondaryComp->AlignmentOffset * VictimTarget);

	AlignmentDeadline = World->GetTimeSeconds() + ThrowAlignmentTimeoutSeconds;
	World->GetTimerManager().SetTimer(AlignmentTimer, this, &ThisClass::PollThrowAlignment, ThrowAlignmentPollIntervalSeconds, ThrowAlignmentTimerParameters);
	return true;
}
