#include "Throw/MoverContextualAnimSceneActorComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MotionWarpingComponent.h"
#include "MoverComponent.h"
#include "MoverSimulationTypes.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Throw/UGameplayAbility_Throw.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverContextualAnimSceneActorComponent)

namespace
{
	// Authority sim action 的调度延迟：联网下须大于最大 RTT，各端才能在同一物理帧生效而不触发回滚。
	float GetEventSchedulingDelaySeconds(const AActor* Owner)
	{
		if (!Owner)
		{
			return 0.f;
		}

		if (const UWorld* World = Owner->GetWorld(); !World || World->GetNetMode() == NM_Standalone)
		{
			return 0.f;
		}

		if (const UNetworkPhysicsSettingsComponent* SettingsComp = Owner->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
		{
			return SettingsComp->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds;
		}

		return UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
	}
}

UMoverContextualAnimSceneActorComponent::UMoverContextualAnimSceneActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bWantsInitializeComponent = true;
}

namespace
{
	bool SubmitSceneEffect(UMoverComponent& Mover, const FContextualSceneAlignmentEffect& Effect, const float DelaySeconds = 0.f)
	{
		if (UNetworkPhysicsComponent* NetPhysics = Mover.GetOwner()->FindComponentByClass<UNetworkPhysicsComponent>())
		{
			FChaosMoverInstantMovementEffectAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Effect.InitializeAsScriptStruct(FContextualSceneAlignmentEffect::StaticStruct(), reinterpret_cast<const uint8*>(&Effect));
			NetPhysics->EnqueueScheduledAction_External(Action, 0u, DelaySeconds, true);
			return true;
		}
		if (Mover.GetWorld()->GetNetMode() == NM_Standalone)
		{
			Mover.QueueInstantMovementEffect(MakeShared<FContextualSceneAlignmentEffect>(Effect));
			return true;
		}
		return false;
	}

	bool HasAlignedScene(const UMoverComponent* Mover, uint32 SceneId)
	{
		if (!Mover || !FContextualSceneMovementState::IsInSceneMode(Mover->GetSyncState()))
		{
			return false;
		}
		const auto* Scene = Mover->GetSyncState().SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		if (!Scene || Scene->SceneId != SceneId || Scene->ReleaseTimeMs <= 0)
		{
			return false;
		}
		const FTransform Pose = Mover->GetUpdatedComponentTransform();
		return Pose.GetLocation().Equals(Scene->AlignedLocation, 1.f) && Pose.Rotator().Equals(Scene->AlignedRotation, 1.f);
	}

	FTransform GetRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.f);
	}
}

void UMoverContextualAnimSceneActorComponent::InitializeComponent()
{
	Super::InitializeComponent();
	UMoverComponent* Mover = GetOwner() ? GetOwner()->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!Mover || !GetWorld() || !GetWorld()->IsGameWorld())
	{
		return;
	}
	SceneMover = Mover;
	Mover->InputProducers.AddUnique(this);
	Mover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::ApplyAlignmentPresentation);
}

void UMoverContextualAnimSceneActorComponent::UninitializeComponent()
{
	if (UMoverComponent* Mover = SceneMover.Get())
	{
		Mover->InputProducers.Remove(this);
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::ApplyAlignmentPresentation);
	}
	SceneMover.Reset();
	Super::UninitializeComponent();
}

void UMoverContextualAnimSceneActorComponent::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	if (PendingPrediction.RequestId != 0 || PendingPrediction.bAbort)
	{
		InputCmdResult.InputCollection.FindOrAddMutableDataByType<FContextualScenePrediction>() = PendingPrediction;
		PendingPrediction                                                                       = FContextualScenePrediction();
	}
}

void UMoverContextualAnimSceneActorComponent::ApplyAlignmentPresentation(const FMoverSyncState& SyncState, const FMoverAuxStateContext&)
{
	if (!SceneMover.IsValid() || !FContextualSceneMovementState::IsInSceneMode(SyncState))
	{
		if (bHasActiveCollisionIgnore && ReplicatedCollisionIgnoredActor == nullptr && !IsInActiveScene() && !AlignmentPartner.IsValid() && PendingPrediction.RequestId == 0)
		{
			ApplyCollisionIgnoredActor(nullptr);
		}
		return;
	}
	const auto* Scene = SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
	if (!Scene || Scene->ReleaseTimeMs <= 0)
	{
		return;
	}
	if (PresentationSceneId != Scene->SceneId)
	{
		PresentationSceneId        = Scene->SceneId;
		bPresentationHasRootMotion = false;
	}
	bPresentationHasRootMotion |= SyncState.LayeredMoves.FindActiveMove<FLayeredMove_AnimRootMotion>() != nullptr;
	if (USceneComponent* Root = SceneMover->GetUpdatedComponent(); Root && !bPresentationHasRootMotion)
	{
		// CAS 绑定可先于 Root Motion 应用。此期间保持已确认的起始位姿，不回写物理体。
		Root->MoveComponent(Scene->AlignedLocation - Root->GetComponentLocation(),
			Scene->AlignedRotation.Quaternion(),
			false,
			nullptr,
			MOVECOMP_SkipPhysicsMove);
	}
}

FName UMoverContextualSceneModeDataAsset::GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	FName ModeName = DefaultSceneMovementModeName;
	if (InSceneAsset)
	{
		if (const FContextualSceneRoleModeMap* FoundMap = SceneMovementModes.Find(InSceneAsset))
		{
			if (const FName MappedMode = FoundMap->GetModeNameForRole(Role); !MappedMode.IsNone())
			{
				ModeName = MappedMode;
			}
		}
	}
	return FContextualSceneMovementState::GetEffectiveModeName(ModeName);
}

FName UMoverContextualAnimSceneActorComponent::GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	if (SceneModeData)
	{
		return SceneModeData->GetMovementModeNameForScene(InSceneAsset, Role);
	}
	return UContextualSceneMovementMode::ModeName;
}

bool UMoverContextualAnimSceneActorComponent::CanStartAlignedScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	const UMoverComponent* Mover          = SceneMover.Get();
	const FName            TargetModeName = GetMovementModeNameForScene(InSceneAsset, Role);
	return Mover && Mover->IsBackendAsync() && Mover->MovementModes.Contains(TargetModeName)
	       && Mover->GetMovementModeName() != TargetModeName && !FContextualSceneMovementState::IsInSceneMode(Mover->GetSyncState())
	       && !IsBeingDestroyed() && !IsInActiveScene() && !AlignmentPartner.IsValid() && PendingPrediction.RequestId == 0;
}

bool UMoverContextualAnimSceneActorComponent::StartAlignedScene(const FContextualAnimSceneBindings& InBindings)
{
	AActor* OwnerActor = GetOwner();
	UWorld* World      = GetWorld();
	if (!IsValid(OwnerActor) || !World || !InBindings.IsValid() || InBindings.Num() != 2
	    || (!OwnerActor->HasAuthority() && !IsOwnerLocallyControlled()))
	{
		return false;
	}

	const FContextualAnimSceneBinding* Attacker = InBindings.GetPrimaryBinding();
	if (!Attacker || Attacker->GetActor() != OwnerActor)
	{
		return false;
	}
	const FContextualAnimSceneBinding& Victim       = InBindings.GetBindings()[Attacker == &InBindings.GetBindings()[0] ? 1 : 0];
	const UContextualAnimSceneAsset*   BoundScene   = InBindings.GetSceneAsset();
	const FName                        AttackerRole = InBindings.GetRoleFromBinding(*Attacker);
	const FName                        VictimRole   = InBindings.GetRoleFromBinding(Victim);
	AActor*                            VictimActor  = Victim.GetActor();
	auto*                              Partner      = IsValid(VictimActor) ? VictimActor->FindComponentByClass<ThisClass>() : nullptr;
	const USkeletalMeshComponent*      AttackerMesh = Attacker->GetSkeletalMeshComponent();
	const USkeletalMeshComponent*      VictimMesh   = Victim.GetSkeletalMeshComponent();
	if (!CanStartAlignedScene(BoundScene, AttackerRole) || !IsValid(Partner) || Partner == this || !Partner->CanStartAlignedScene(BoundScene, VictimRole)
	    || SceneMover->GetUpdatedComponent() != OwnerActor->GetRootComponent()
	    || Partner->SceneMover->GetUpdatedComponent() != VictimActor->GetRootComponent()
	    || !AttackerMesh || !VictimMesh || !AttackerMesh->GetAnimInstance() || !VictimMesh->GetAnimInstance())
	{
		return false;
	}

	const FContextualAnimTrack& AttackerTrack   = InBindings.GetAnimTrackFromBinding(*Attacker);
	const FContextualAnimTrack& VictimTrack     = InBindings.GetAnimTrackFromBinding(Victim);
	const auto*                 AttackerMontage = Cast<UAnimMontage>(AttackerTrack.Animation);
	const auto*                 VictimMontage   = Cast<UAnimMontage>(VictimTrack.Animation);
	if (!AttackerMontage || !VictimMontage)
	{
		return false;
	}

	const FTransform AttackerInScene = GetRootInScene(AttackerTrack, *AttackerMesh, *OwnerActor);
	const FTransform VictimInScene   = GetRootInScene(VictimTrack, *VictimMesh, *VictimActor);
	const FVector    AuthoredPair    = FVector(VictimInScene.GetLocation() - AttackerInScene.GetLocation()).GetSafeNormal2D();
	const FVector    ActualPair      = FVector(VictimActor->GetActorLocation() - OwnerActor->GetActorLocation()).GetSafeNormal2D();
	if (AuthoredPair.IsNearlyZero() || ActualPair.IsNearlyZero())
	{
		return false;
	}
	const FQuat      SceneRotation = FRotator(0, ActualPair.Rotation().Yaw - AuthoredPair.Rotation().Yaw, 0).Quaternion();
	const FTransform SceneToWorld(SceneRotation, VictimActor->GetActorLocation() - SceneRotation.RotateVector(VictimInScene.GetLocation()));
	const FTransform AttackerTarget = AttackerInScene * SceneToWorld;
	const FTransform VictimTarget   = VictimInScene * SceneToWorld;
	if (AttackerTarget.ContainsNaN() || VictimTarget.ContainsNaN()
	    || World->EncroachingBlockingGeometry(OwnerActor, AttackerTarget.GetLocation(), AttackerTarget.Rotator())
	    || World->EncroachingBlockingGeometry(VictimActor, VictimTarget.GetLocation(), VictimTarget.Rotator()))
	{
		return false;
	}

	const FName AttackerModeName = GetMovementModeNameForScene(BoundScene, AttackerRole);
	const FName VictimModeName   = Partner->GetMovementModeNameForScene(BoundScene, VictimRole);

	if (!OwnerActor->HasAuthority())
	{
		PendingPrediction.Location  = AttackerTarget.GetLocation();
		PendingPrediction.Rotation  = AttackerTarget.Rotator();
		PendingPrediction.ModeName  = AttackerModeName;
		PendingPrediction.RequestId = ++PredictionSerial;
		PendingPrediction.bAbort    = false;
		return true;
	}

	const float                     SchedulingDelaySeconds = GetEventSchedulingDelaySeconds(OwnerActor);
	const float                     AttackerDuration       = AttackerMontage->GetPlayLength() / FMath::Max(FMath::Abs(AttackerMontage->RateScale), KINDA_SMALL_NUMBER);
	const float                     VictimDuration         = VictimMontage->GetPlayLength() / FMath::Max(FMath::Abs(VictimMontage->RateScale), KINDA_SMALL_NUMBER);
	FContextualSceneAlignmentEffect Effect;
	Effect.RequestId      = InBindings.GetID();
	Effect.DurationMs     = (FMath::Max(AttackerDuration, VictimDuration) + SchedulingDelaySeconds + 2.f) * 1000.f;
	Effect.ModeName       = AttackerModeName;
	Effect.TargetLocation = AttackerTarget.GetLocation();
	Effect.TargetRotation = AttackerTarget.Rotator();
	if (!SubmitSceneEffect(*SceneMover.Get(), Effect, SchedulingDelaySeconds))
	{
		return false;
	}
	Effect.ModeName       = VictimModeName;
	Effect.TargetLocation = VictimTarget.GetLocation();
	Effect.TargetRotation = VictimTarget.Rotator();
	if (!SubmitSceneEffect(*Partner->SceneMover.Get(), Effect, SchedulingDelaySeconds))
	{
		ReleaseSceneMovement(Effect.RequestId);
		return false;
	}

	AlignmentPartner          = Partner;
	Partner->AlignmentPartner = this;
	PendingSceneBindings      = InBindings;
	PendingSceneBindings.FindBindingByActor(OwnerActor)->GetContext().SetExternalTransform(AlignmentOffset * AttackerTarget);
	PendingSceneBindings.FindBindingByActor(VictimActor)->GetContext().SetExternalTransform(Partner->AlignmentOffset * VictimTarget);
	AlignmentDeadline = World->GetTimeSeconds() + 1.0;
	World->GetTimerManager().SetTimer(AlignmentTimer, this, &ThisClass::TryStartAlignedScene, 0.001f, FTimerManagerTimerParameters{.bLoop = true, .bMaxOncePerFrame = true});

	return true;
}

void UMoverContextualAnimSceneActorComponent::TryStartAlignedScene()
{
	UMoverContextualAnimSceneActorComponent* Partner = AlignmentPartner.Get();
	const uint32                             SceneId = PendingSceneBindings.GetID();
	if (Partner && HasAlignedScene(SceneMover.Get(), SceneId) && HasAlignedScene(Partner->SceneMover.Get(), SceneId))
	{
		FContextualAnimSceneBindings SceneBindings = MoveTemp(PendingSceneBindings);
		PendingSceneBindings.Reset();
		ClearPendingAlignment();
		if (!IsInActiveScene() && !Partner->IsInActiveScene())
		{
			ReplicatedAlignedSceneId = SceneBindings.GetID();
			if (StartContextualAnimScene(SceneBindings))
			{
				return;
			}
			ReplicatedAlignedSceneId = 0;
		}
		ReleaseSceneMovement(SceneId);
		Partner->ReleaseSceneMovement(SceneId);
		OnAlignmentAborted.Broadcast();
	}
	else if (!Partner || GetWorld()->GetTimeSeconds() >= AlignmentDeadline)
	{
		ClearPendingAlignment();
		OnAlignmentAborted.Broadcast();
	}
}

void UMoverContextualAnimSceneActorComponent::AbortPredictedAlignment()
{
	if (const AActor* OwnerActor = GetOwner(); !OwnerActor || OwnerActor->HasAuthority() || IsInActiveScene())
	{
		return;
	}
	if (const UMoverComponent* Mover = SceneMover.Get())
	{
		if (const auto* Scene = Mover->GetSyncState().SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
			Scene && Scene->SceneId != 0)
		{
			return;
		}
	}
	PendingPrediction           = FContextualScenePrediction();
	PendingPrediction.bAbort    = true;
	PresentationSceneId         = 0;
	bPresentationHasRootMotion  = false;
}

void UMoverContextualAnimSceneActorComponent::SetCollisionIgnoredActor(AActor* OtherActor)
{
	AActor* NormalizedTarget = IsValid(OtherActor) && OtherActor != GetOwner() ? OtherActor : nullptr;
	if (AActor* OwnerActor = GetOwner(); OwnerActor && OwnerActor->HasAuthority() && ReplicatedCollisionIgnoredActor != NormalizedTarget)
	{
		ReplicatedCollisionIgnoredActor = NormalizedTarget;
		OwnerActor->ForceNetUpdate();
	}

	ApplyCollisionIgnoredActor(NormalizedTarget);
}

void UMoverContextualAnimSceneActorComponent::OnRep_CollisionIgnoredActor()
{
	if (const AActor* OwnerActor = GetOwner(); OwnerActor && !OwnerActor->HasAuthority())
	{
		if (IsOwnerLocallyControlled() && !ReplicatedCollisionIgnoredActor && (PendingPrediction.RequestId != 0 || IsInActiveScene() || (SceneMover.IsValid() && FContextualSceneMovementState::IsInSceneMode(SceneMover->GetSyncState()))))
		{
			return;
		}
		ApplyCollisionIgnoredActor(ReplicatedCollisionIgnoredActor);
	}
}

void UMoverContextualAnimSceneActorComponent::OnCollisionIgnoredActorEndPlay(AActor* Actor, EEndPlayReason::Type)
{
	if (Actor == ActiveCollisionIgnoredActor.Get())
	{
		ApplyCollisionIgnoredActor(nullptr);
	}
}

void UMoverContextualAnimSceneActorComponent::ApplyCollisionIgnoredActor(AActor* NewTarget)
{
	AActor* NormalizedTarget = IsValid(NewTarget) && NewTarget != GetOwner() ? NewTarget : nullptr;
	AActor* OldTarget        = ActiveCollisionIgnoredActor.Get();
	if (OldTarget == NormalizedTarget && (NormalizedTarget != nullptr || !bHasActiveCollisionIgnore))
	{
		return;
	}

	const bool bWasIgnoring = bHasActiveCollisionIgnore;
	if (bHasActiveCollisionIgnore)
	{
		if (OldTarget)
		{
			OldTarget->OnEndPlay.RemoveDynamic(this, &ThisClass::OnCollisionIgnoredActorEndPlay);
		}
		UGameplayAbility_Throw::SetPairCollisionIgnored(GetOwner(), OldTarget, false);
		bHasActiveCollisionIgnore           = false;
		LastCollisionIgnoreDeactivatedFrame = GFrameCounter;
		ActiveCollisionIgnoredActor.Reset();
	}

	if (NormalizedTarget)
	{
		if ((bWasIgnoring || LastCollisionIgnoreDeactivatedFrame == GFrameCounter) && GetWorld())
		{
			// 同一物理帧同时入队 PendingDeactivations 与 PendingActivations 会被 Chaos 抵消，同帧重启或跨目标切换顺延一帧激活。
			TWeakObjectPtr<ThisClass> WeakThis(this);
			TWeakObjectPtr<AActor>    WeakTarget(NormalizedTarget);
			GetWorld()->GetTimerManager().SetTimerForNextTick([WeakThis, WeakTarget]
				{
					if (ThisClass* Self = WeakThis.Get())
					{
						Self->ApplyCollisionIgnoredActor(WeakTarget.Get());
					}
				});
			return;
		}

		NormalizedTarget->OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnCollisionIgnoredActorEndPlay);
		UGameplayAbility_Throw::SetPairCollisionIgnored(GetOwner(), NormalizedTarget, true);
		ActiveCollisionIgnoredActor = NormalizedTarget;
		bHasActiveCollisionIgnore   = true;
	}
}

void UMoverContextualAnimSceneActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UMoverContextualAnimSceneActorComponent, ReplicatedAlignedSceneId);
	DOREPLIFETIME(UMoverContextualAnimSceneActorComponent, ReplicatedCollisionIgnoredActor);
}

void UMoverContextualAnimSceneActorComponent::OnRep_Bindings()
{
	if (!RepBindings.IsValid() || !RepBindings.Bindings.IsValid() || RepBindings.Bindings.GetID() != ReplicatedAlignedSceneId)
	{
		Super::OnRep_Bindings();
		return;
	}
	AlignmentDeadline = GetWorld()->GetTimeSeconds() + 1.0;
	GetWorld()->GetTimerManager().SetTimer(AlignmentTimer, this, &ThisClass::TryPlayReplicatedScene, 0.001f, FTimerManagerTimerParameters{.bLoop = true, .bMaxOncePerFrame = true});
	TryPlayReplicatedScene();
}

void UMoverContextualAnimSceneActorComponent::TryPlayReplicatedScene()
{
	const uint32 SceneId = RepBindings.Bindings.GetID();
	bool         bReady  = true;
	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		const auto* Component = Cast<ThisClass>(Binding.GetSceneActorComponent());
		bReady                &= Component && HasAlignedScene(Component->SceneMover.Get(), SceneId);
	}
	if (bReady || GetWorld()->GetTimeSeconds() >= AlignmentDeadline)
	{
		GetWorld()->GetTimerManager().ClearTimer(AlignmentTimer);
	}
	if (bReady)
	{
		Super::OnRep_Bindings();
	}
}

void UMoverContextualAnimSceneActorComponent::ReleaseSceneMovement(uint32 SceneId)
{
	if (SceneId != 0 && SceneMover.IsValid() && GetOwner()->HasAuthority())
	{
		FContextualSceneAlignmentEffect Effect;
		Effect.RequestId = SceneId;
		SubmitSceneEffect(*SceneMover.Get(), Effect);
	}
}

void UMoverContextualAnimSceneActorComponent::ClearPendingAlignment()
{
	UMoverContextualAnimSceneActorComponent* Partner = AlignmentPartner.Get();
	AlignmentPartner.Reset();
	const uint32 SceneId = PendingSceneBindings.IsValid() || !Partner
	? PendingSceneBindings.GetID()
	: Partner->PendingSceneBindings.GetID();
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AlignmentTimer);
	}
	PendingSceneBindings.Reset();
	ReleaseSceneMovement(SceneId);
	if (Partner && Partner->AlignmentPartner.Get() == this)
	{
		Partner->AlignmentPartner.Reset();
		Partner->PendingSceneBindings.Reset();
		Partner->ReleaseSceneMovement(SceneId);
		Partner->ClearPendingAlignment();
	}
}

void UMoverContextualAnimSceneActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	const bool bHadPendingAlignment = PendingSceneBindings.IsValid() || AlignmentPartner.IsValid();
	ClearPendingAlignment();
	if (bHadPendingAlignment)
	{
		OnAlignmentAborted.Broadcast();
	}
	SetCollisionIgnoredActor(nullptr);
	ReleaseSceneMovement(Bindings.GetID());
	CancelMoverRootMotion();
	Super::EndPlay(EndPlayReason);
}

void UMoverContextualAnimSceneActorComponent::PlayAnimation_Internal(UAnimSequenceBase* Animation, float StartTime, bool bSyncPlaybackTime)
{
	AActor*          OwnerActor = GetOwner();
	UMoverComponent* MoverComp  = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!MoverComp)
	{
		Super::PlayAnimation_Internal(Animation, StartTime, bSyncPlaybackTime);
		return;
	}

	UAnimMontage* AnimMontage         = Cast<UAnimMontage>(Animation);
	const bool    bUseMoverRootMotion = AnimMontage
	                                    && AnimMontage->HasRootMotion()
	                                    && !FMath::IsNearlyZero(AnimMontage->RateScale);

	// 异步 Mover 由仿真线程通过 FlushMontageStates 驱动蒙太奇时间轴并锁定 PlayRate=0，
	// 关闭 CAS 的 MontageSync_Follow 以避免与仿真时间轴互相覆盖。
	const bool bUseAsyncSimDrivenMontage = bUseMoverRootMotion && MoverComp->IsBackendAsync();
	if (bUseAsyncSimDrivenMontage)
	{
		// 异步后端下 UMoverComponent::FlushMontageStates 已负责所有端（含 SimulatedProxy）的蒙太奇同步，
		// 移除 UCharacterMoverComponent::OnMoverPostFinalize 绑定以避免其重复调用 Montage_Play 打断蒙太奇。
		if (UCharacterMoverComponent* CharacterMoverComp = Cast<UCharacterMoverComponent>(MoverComp))
		{
			CharacterMoverComp->OnPostFinalize.Remove(CharacterMoverComp, FName(TEXT("OnMoverPostFinalize")));
		}
	}

	const bool bEffectiveSyncPlaybackTime = bUseAsyncSimDrivenMontage
	? false
	: bSyncPlaybackTime;

	Super::PlayAnimation_Internal(Animation, StartTime, bEffectiveSyncPlaybackTime);

	CancelMoverRootMotion();

	if (!bUseMoverRootMotion || !OwnerAnimInstance.IsValid())
	{
		return;
	}

	if (FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(AnimMontage))
	{
		// 禁用动画自身对网格体的 Root Motion 消费，改由 Mover 的 LayeredMove 统一驱动胶囊体。
		MontageInstance->PushDisableRootMotion();

		if (ShouldQueueMoverRootMotion())
		{
			QueueMoverRootMotion(*MoverComp, *AnimMontage, MontageInstance->GetPosition());
		}
	}
}

void UMoverContextualAnimSceneActorComponent::AddOrUpdateWarpTargets(
	int32                                    SectionIdx,
	int32                                    AnimSetIdx,
	const TArray<FContextualAnimWarpPoint>&  WarpPoints,
	const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	AActor*                  OwnerActor     = GetOwner();
	UMotionWarpingComponent* MotionWarpComp = OwnerActor ? OwnerActor->FindComponentByClass<UMotionWarpingComponent>() : nullptr;
	if (!MotionWarpComp)
	{
		return;
	}

	MotionWarpComp->RemoveAllWarpTargets();

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(OwnerActor);
	if (!Binding)
	{
		return;
	}

	if (WarpPoints.Num() > 0)
	{
		const UContextualAnimSceneAsset* Asset             = Bindings.GetSceneAsset();
		UAnimSequenceBase*               AnimationSequence = Binding->GetAnimation();
		if (Asset && AnimationSequence)
		{
			for (const FContextualAnimWarpPoint& WarpPoint : WarpPoints)
			{
				if (WarpPoint.Name != NAME_None)
				{
					float StartTime = 0.f;
					float EndTime   = 0.f;
					UContextualAnimUtilities::GetStartAndEndTimeForWarpSection(AnimationSequence, WarpPoint.Name, StartTime, EndTime);
					const FTransform TransformRelativeToWarpPoint = Asset->GetAlignmentTransform(*Binding, Bindings, WarpPoint.Name, EndTime);
					const FTransform WarpTargetTransform          = TransformRelativeToWarpPoint * WarpPoint.Transform;
					MotionWarpComp->AddOrUpdateWarpTargetFromTransform(WarpPoint.Name, WarpTargetTransform);
					WarpTargetNamesCache.AddUnique(WarpPoint.Name);
				}
			}
		}
	}

	const FName Role = Bindings.GetRoleFromBinding(*Binding);
	for (const FContextualAnimWarpTarget& WarpTarget : ExternalWarpTargets)
	{
		if (WarpTarget.Role == Role)
		{
			MotionWarpComp->AddOrUpdateWarpTargetFromTransform(
				WarpTarget.TargetName,
				FTransform(WarpTarget.TargetRotation, WarpTarget.TargetLocation));
			WarpTargetNamesCache.AddUnique(WarpTarget.TargetName);
		}
	}
}

void UMoverContextualAnimSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	CancelMoverRootMotion();
	ReleaseSceneMovement(Bindings.GetID());
	SetCollisionIgnoredActor(nullptr);

	Super::OnLeaveScene(Binding);
}

void UMoverContextualAnimSceneActorComponent::QueueMoverRootMotion(UMoverComponent& MoverComp, UAnimMontage& AnimMontage, float StartingMontagePosition)
{
	// 同一时间仅允许一个蒙太奇 RootMotion LayeredMove 生效。
	MoverComp.CancelFeaturesWithTag(Mover_AnimRootMotion_Montage, /* bRequireExactMatch= */ false);

	// 引擎中 FLayeredMove_AnimRootMotion_SimDriven::OnStart_Async 未标记 MOVER_API，
	// 跨模块直接 new 会触发 LNK2001；通过 UScriptStruct 在 Mover 模块内构造可避免直接引用其虚表。
	const UScriptStruct*                    MoveStruct = nullptr;
	TSharedPtr<FLayeredMove_AnimRootMotion> AnimRootMotionMove;
	if (MoverComp.IsBackendAsync())
	{
		if (UScriptStruct* SimDrivenStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Mover.LayeredMove_AnimRootMotion_SimDriven")))
		{
			void* RawMemory = FMemory::Malloc(SimDrivenStruct->GetStructureSize(), SimDrivenStruct->GetMinAlignment());
			SimDrivenStruct->InitializeStruct(RawMemory);
			AnimRootMotionMove = TSharedPtr<FLayeredMove_AnimRootMotion>(
				static_cast<FLayeredMove_AnimRootMotion*>(RawMemory),
				[SimDrivenStruct](FLayeredMove_AnimRootMotion* Ptr)
					{
						if (Ptr)
						{
							SimDrivenStruct->DestroyStruct(Ptr);
							FMemory::Free(Ptr);
						}
					});
			MoveStruct = SimDrivenStruct;
		}
	}

	if (!AnimRootMotionMove.IsValid())
	{
		AnimRootMotionMove = MakeShared<FLayeredMove_AnimRootMotion>();
		MoveStruct         = FLayeredMove_AnimRootMotion::StaticStruct();
	}

	AnimRootMotionMove->MontageState.Montage                 = &AnimMontage;
	AnimRootMotionMove->MontageState.PlayRate                = 1.f;
	AnimRootMotionMove->MontageState.StartingMontagePosition = StartingMontagePosition;
	AnimRootMotionMove->MontageState.CurrentPosition         = StartingMontagePosition;
	AnimRootMotionMove->MontageState.BlendOutTimeSeconds     = AnimMontage.GetDefaultBlendOutTime();
	AnimRootMotionMove->MontageState.bEnableAutoBlendOut     =
	AnimMontage.CompositeSections.IsEmpty() || AnimMontage.CompositeSections.Last().NextSectionName == NAME_None;
#if !UE_BUILD_SHIPPING
	AnimRootMotionMove->MontageState.Debug_MontageName = AnimMontage.GetFName();
#endif

	const float RemainingUnscaledSeconds = FMath::Max(0.f, AnimMontage.GetPlayLength() - StartingMontagePosition);
	AnimRootMotionMove->DurationMs       = (RemainingUnscaledSeconds / FMath::Abs(AnimMontage.RateScale)) * 1000.f;
	AnimRootMotionMove->MixMode          = EMoveMixMode::OverrideAll;

	const AActor* OwnerActor = GetOwner();
	if (UNetworkPhysicsComponent* NetPhysics = OwnerActor ? OwnerActor->FindComponentByClass<UNetworkPhysicsComponent>() : nullptr)
	{
		// CAS 由服务端在确认双方落位后启动，蒙太奇运动按约定的物理帧同步。
		// 经 Authority sim action 按调度延迟下发，服务端与各客户端（AutonomousProxy + SimulatedProxy）
		// 在同一物理帧同时启用 RootMotion LayeredMove，避免 Proposed 风格因帧错位触发回滚并打断蒙太奇。
		FChaosMoverLayeredMoveAction Action;
		Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
		Action.Move.InitializeAsScriptStruct(MoveStruct, reinterpret_cast<const uint8*>(AnimRootMotionMove.Get()));

		const float DelaySeconds = GetEventSchedulingDelaySeconds(OwnerActor);
		NetPhysics->EnqueueScheduledAction_External(Action, /* SourceId = */ 0u, DelaySeconds, /* bReliable = */ true);
	}
	else
	{
		MoverComp.QueueLayeredMove(AnimRootMotionMove);
	}

	bHasQueuedMoverRootMotion = true;
}

void UMoverContextualAnimSceneActorComponent::CancelMoverRootMotion()
{
	if (!bHasQueuedMoverRootMotion)
	{
		return;
	}

	bHasQueuedMoverRootMotion = false;
	if (AActor* OwnerActor = GetOwner())
	{
		if (UMoverComponent* MoverComp = OwnerActor->FindComponentByClass<UMoverComponent>())
		{
			MoverComp->CancelFeaturesWithTag(Mover_AnimRootMotion_Montage, /* bRequireExactMatch= */ false);
		}
	}
}

bool UMoverContextualAnimSceneActorComponent::ShouldQueueMoverRootMotion() const
{
	const AActor* OwnerActor = GetOwner();
	if (!OwnerActor)
	{
		return false;
	}

	// ChaosMover 联网路径走 Authority sim action：仅由服务端统一入队并下发至所有端。
	if (OwnerActor->FindComponentByClass<UNetworkPhysicsComponent>() != nullptr)
	{
		return OwnerActor->HasAuthority();
	}

	// 非 ChaosMover（同步 Mover）回退路径：本地控制端或无远端控制者的服务端入队。
	if (IsOwnerLocallyControlled())
	{
		return true;
	}

	if (!OwnerActor->HasAuthority())
	{
		return false;
	}

	const APawn* OwnerPawn                   = Cast<APawn>(OwnerActor);
	const bool   bRemotelyControlledOnServer = OwnerPawn && OwnerPawn->GetController() != nullptr;
	return !bRemotelyControlledOnServer;
}
