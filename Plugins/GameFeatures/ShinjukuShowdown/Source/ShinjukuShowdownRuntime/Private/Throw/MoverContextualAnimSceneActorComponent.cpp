#include "Throw/MoverContextualAnimSceneActorComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "MotionWarpingComponent.h"
#include "MoverComponent.h"
#include "MoverSimulationTypes.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverContextualAnimSceneActorComponent)

namespace
{
	constexpr ECollisionChannel            ContextualAnimChannel        = ECC_GameTraceChannel6;
	constexpr double                       AlignmentTimeoutSeconds      = 1.0;
	constexpr float                        AlignmentPollIntervalSeconds = 0.001f;
	constexpr FTimerManagerTimerParameters AlignmentTimerParameters{.bLoop = true, .bMaxOncePerFrame = true};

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
			Mover.QueueInstantMovementEffect(FQueueInstantMovementEffectParams(MakeShared<FContextualSceneAlignmentEffect>(Effect)));
			return true;
		}
		return false;
	}

	bool HasAlignedScene(const UMoverComponent* Mover, uint32 SceneId)
	{
		if (!Mover || SceneId == 0)
		{
			return false;
		}
		const FMoverSyncState& SyncState = Mover->GetSyncState();
		const auto*            Scene     = SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		// 对齐 Effect 只有在仿真确认落位后才会写入正的 ReleaseTimeMs。
		return Scene && Scene->SceneId == SceneId && Scene->ReleaseTimeMs > 0
		       && FContextualSceneMovementState::IsInSceneMode(SyncState);
	}

	FTransform GetRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.f);
	}

	// 以受投者的当前位置为锚点，仅旋转场景的水平朝向，使动画中的双人连线与实际连线一致。
	bool TryCalculateAlignmentTargets(const FTransform& AttackerInScene,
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

		const FQuat      SceneRotation = FRotator(0, ActualDirection.Rotation().Yaw - AuthoredDirection.Rotation().Yaw, 0).Quaternion();
		const FTransform SceneToWorld(SceneRotation, VictimLocation - SceneRotation.RotateVector(VictimInScene.GetLocation()));
		OutAttackerTarget = AttackerInScene * SceneToWorld;
		OutVictimTarget   = VictimInScene * SceneToWorld;
		return !OutAttackerTarget.ContainsNaN() && !OutVictimTarget.ContainsNaN();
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
	Mover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::ApplyAlignmentPresentation);
}

void UMoverContextualAnimSceneActorComponent::UninitializeComponent()
{
	if (UMoverComponent* Mover = SceneMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::ApplyAlignmentPresentation);
	}
	RestoreAlignedSceneCollision();
	SceneMover.Reset();
	Super::UninitializeComponent();
}

void UMoverContextualAnimSceneActorComponent::ApplyAlignmentPresentation(const FMoverSyncState& SyncState, const FMoverAuxStateContext&)
{
	if (FContextualSceneMovementState::IsInSceneMode(SyncState))
	{
		return;
	}

	// Capsule 位姿由 ChaosMover 独占；碰撞恢复等待本地退出场景模式。
	if (AlignedSceneCapsule.IsValid() && !bReplicatedAlignedSceneCollision && !IsInActiveScene() && !AlignmentPartner.IsValid())
	{
		RestoreAlignedSceneCollision();
	}

	// 观察到仿真已离开场景模式后，让仍停在零播放速率的蒙太奇继续推进。
	if (bUsesAlignedSceneCollision && bHasQueuedMoverRootMotion && bAsyncSimDrivenMontageActive && OwnerAnimInstance.IsValid())
	{
		const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
		const UAnimMontage*                Montage = Binding && Binding->IsAnimationLoaded() ? Cast<UAnimMontage>(Binding->GetAnimation()) : nullptr;
		if (FAnimMontageInstance* Instance = Montage ? OwnerAnimInstance->GetActiveInstanceForMontage(Montage) : nullptr;
			Instance && FMath::IsNearlyZero(Instance->GetPlayRate()))
		{
			Instance->SetPlayRate(1.f);
		}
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
	       && !IsBeingDestroyed() && !IsInActiveScene() && !AlignmentPartner.IsValid() && !AlignedSceneCapsule.IsValid();
}

bool UMoverContextualAnimSceneActorComponent::StartAlignedScene(const FContextualAnimSceneBindings& InBindings)
{
	AActor* OwnerActor = GetOwner();
	UWorld* World      = GetWorld();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !World || !InBindings.IsValid() || InBindings.Num() != 2)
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
	FTransform       AttackerTarget, VictimTarget;
	if (!TryCalculateAlignmentTargets(AttackerInScene, VictimInScene, OwnerActor->GetActorLocation(), VictimActor->GetActorLocation(), AttackerTarget, VictimTarget))
	{
		return false;
	}

	// 先屏蔽双方胶囊之间的碰撞，再检查目标位姿是否被阻挡；未能为双方入队时恢复碰撞。
	bool bAlignmentScheduled = false;
	ON_SCOPE_EXIT
	{
		if (!bAlignmentScheduled)
		{
			RestoreAlignedSceneCollision();
			Partner->RestoreAlignedSceneCollision();
		}
	};
	if (!ApplyAlignedSceneCollision() || !Partner->ApplyAlignedSceneCollision()
	    || World->EncroachingBlockingGeometry(OwnerActor, AttackerTarget.GetLocation(), AttackerTarget.Rotator())
	    || World->EncroachingBlockingGeometry(VictimActor, VictimTarget.GetLocation(), VictimTarget.Rotator()))
	{
		return false;
	}

	const FName AttackerModeName = GetMovementModeNameForScene(BoundScene, AttackerRole);
	const FName VictimModeName   = Partner->GetMovementModeNameForScene(BoundScene, VictimRole);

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
	// 物理动作只是入队；等双方仿真确认落位后再启动 CAS。
	AlignmentDeadline = World->GetTimeSeconds() + AlignmentTimeoutSeconds;
	World->GetTimerManager().SetTimer(AlignmentTimer, this, &ThisClass::TryStartAlignedScene, AlignmentPollIntervalSeconds, AlignmentTimerParameters);

	bAlignmentScheduled = true;
	SetAlignedSceneCollision(true);
	Partner->SetAlignedSceneCollision(true);
	return true;
}

void UMoverContextualAnimSceneActorComponent::TryStartAlignedScene()
{
	UMoverContextualAnimSceneActorComponent* Partner = AlignmentPartner.Get();
	const uint32                             SceneId = PendingSceneBindings.GetID();
	if (Partner && HasAlignedScene(SceneMover.Get(), SceneId) && HasAlignedScene(Partner->SceneMover.Get(), SceneId))
	{
		// 先取走绑定，再清理等待状态：此时不应按挂起请求释放移动模式，也要保留场景碰撞。
		FContextualAnimSceneBindings SceneBindings = MoveTemp(PendingSceneBindings);
		PendingSceneBindings.Reset();
		ClearPendingAlignment(false);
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
		SetAlignedSceneCollision(false);
		Partner->SetAlignedSceneCollision(false);
		OnAlignmentAborted.Broadcast();
	}
	else if (!Partner || GetWorld()->GetTimeSeconds() >= AlignmentDeadline)
	{
		ClearPendingAlignment();
		OnAlignmentAborted.Broadcast();
	}
}

void UMoverContextualAnimSceneActorComponent::CancelAlignedScene()
{
	if (const AActor* OwnerActor = GetOwner(); !OwnerActor || !OwnerActor->HasAuthority())
	{
		return;
	}

	if (PendingSceneBindings.IsValid() || AlignmentPartner.IsValid())
	{
		ClearPendingAlignment();
	}
	else if (bUsesAlignedSceneCollision && IsInActiveScene())
	{
		EarlyOutContextualAnimScene(/* bStopEveryone */ true);
	}
}

void UMoverContextualAnimSceneActorComponent::SetAlignedSceneCollision(const bool bEnabled)
{
	if (AActor* OwnerActor = GetOwner(); OwnerActor && OwnerActor->HasAuthority() && bReplicatedAlignedSceneCollision != bEnabled)
	{
		bReplicatedAlignedSceneCollision = bEnabled;
		OwnerActor->ForceNetUpdate();
	}

	if (!bEnabled && !SceneMover.IsValid())
	{
		RestoreAlignedSceneCollision();
	}
}

void UMoverContextualAnimSceneActorComponent::OnRep_AlignedSceneCollision()
{
	if (bReplicatedAlignedSceneCollision)
	{
		ApplyAlignedSceneCollision();
	}
	else
	{
		SetAlignedSceneCollision(false);
	}
}

bool UMoverContextualAnimSceneActorComponent::ApplyAlignedSceneCollision()
{
	if (AlignedSceneCapsule.IsValid())
	{
		return true;
	}

	const AActor*      OwnerActor = GetOwner();
	UCapsuleComponent* Capsule    = OwnerActor ? Cast<UCapsuleComponent>(OwnerActor->GetRootComponent()) : nullptr;
	if (!IsValid(Capsule) || !ensure(UCollisionProfile::Get()->ReturnChannelNameFromContainerIndex(ContextualAnimChannel) == FName(TEXT("ContextualAnimChannel"))))
	{
		return false;
	}

	AlignedSceneCapsule            = Capsule;
	PreviousCapsuleProfile         = Capsule->GetCollisionProfileName();
	PreviousCapsuleObjectType      = Capsule->GetCollisionObjectType();
	PreviousCapsuleChannelResponse = Capsule->GetCollisionResponseToChannel(ContextualAnimChannel);
	Capsule->SetCollisionObjectType(ContextualAnimChannel);
	Capsule->SetCollisionResponseToChannel(ContextualAnimChannel, ECR_Ignore);
	return true;
}

void UMoverContextualAnimSceneActorComponent::RestoreAlignedSceneCollision()
{
	UCapsuleComponent* Capsule = AlignedSceneCapsule.Get();
	AlignedSceneCapsule.Reset();
	if (!Capsule || Capsule->GetCollisionObjectType() != ContextualAnimChannel)
	{
		return;
	}

	Capsule->SetCollisionObjectType(PreviousCapsuleObjectType);
	Capsule->SetCollisionResponseToChannel(ContextualAnimChannel, PreviousCapsuleChannelResponse);

	// 只恢复投技改过的字段；若其他系统更新了碰撞设置，不用旧预设覆盖它们。
	FCollisionResponseTemplate Profile;
	if (UCollisionProfile::Get()->GetProfileTemplate(PreviousCapsuleProfile, Profile)
	    && Profile.IsEqual(Capsule->GetCollisionEnabled(), Capsule->GetCollisionObjectType(), Capsule->GetCollisionResponseToChannels()))
	{
		Capsule->SetCollisionProfileName(PreviousCapsuleProfile);
	}
}

void UMoverContextualAnimSceneActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UMoverContextualAnimSceneActorComponent, ReplicatedAlignedSceneId);
	DOREPLIFETIME(UMoverContextualAnimSceneActorComponent, bReplicatedAlignedSceneCollision);
}

void UMoverContextualAnimSceneActorComponent::OnRep_Bindings()
{
	if (!RepBindings.IsValid() || !RepBindings.Bindings.IsValid() || RepBindings.Bindings.GetID() != ReplicatedAlignedSceneId)
	{
		Super::OnRep_Bindings();
		return;
	}
	// CAS 绑定可能先于本地物理落位或碰撞复制到达，等三者一致再播放。
	AlignmentDeadline = GetWorld()->GetTimeSeconds() + AlignmentTimeoutSeconds;
	GetWorld()->GetTimerManager().SetTimer(AlignmentTimer, this, &ThisClass::TryPlayReplicatedScene, AlignmentPollIntervalSeconds, AlignmentTimerParameters);
	TryPlayReplicatedScene();
}

void UMoverContextualAnimSceneActorComponent::TryPlayReplicatedScene()
{
	const uint32 SceneId = RepBindings.Bindings.GetID();
	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		const auto* Component = Cast<ThisClass>(Binding.GetSceneActorComponent());
		if (!Component || !Component->bReplicatedAlignedSceneCollision || !Component->AlignedSceneCapsule.IsValid()
		    || !HasAlignedScene(Component->SceneMover.Get(), SceneId))
		{
			if (GetWorld()->GetTimeSeconds() >= AlignmentDeadline)
			{
				GetWorld()->GetTimerManager().ClearTimer(AlignmentTimer);
			}
			return;
		}
	}

	// 先停轮询，再交给 CAS 播放，避免播放回调重入时继续处理同一份绑定。
	GetWorld()->GetTimerManager().ClearTimer(AlignmentTimer);
	Super::OnRep_Bindings();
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

void UMoverContextualAnimSceneActorComponent::ClearPendingAlignment(const bool bRestoreCollision)
{
	UMoverContextualAnimSceneActorComponent* Partner = AlignmentPartner.Get();
	AlignmentPartner.Reset();
	const uint32 SceneId = PendingSceneBindings.IsValid() || !Partner ? PendingSceneBindings.GetID() : Partner->PendingSceneBindings.GetID();
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AlignmentTimer);
	}
	PendingSceneBindings.Reset();
	ReleaseSceneMovement(SceneId);
	if (bRestoreCollision)
	{
		SetAlignedSceneCollision(false);
	}
	if (Partner && Partner->AlignmentPartner.Get() == this)
	{
		Partner->AlignmentPartner.Reset();
		Partner->PendingSceneBindings.Reset();
		Partner->ReleaseSceneMovement(SceneId);
		Partner->ClearPendingAlignment(bRestoreCollision);
	}
}

void UMoverContextualAnimSceneActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UMoverContextualAnimSceneActorComponent* Initiator = PendingSceneBindings.IsValid() ? this : AlignmentPartner.Get();
	ClearPendingAlignment();
	if (IsValid(Initiator))
	{
		Initiator->OnAlignmentAborted.Broadcast();
	}
	ReleaseSceneMovement(Bindings.GetID());
	CancelMoverRootMotion();
	Super::EndPlay(EndPlayReason);
	RestoreAlignedSceneCollision();
}

void UMoverContextualAnimSceneActorComponent::SetupMoverRootMotionForCurrentBinding()
{
	bAsyncSimDrivenMontageActive = false;

	AActor*          OwnerActor = GetOwner();
	UMoverComponent* MoverComp  = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!MoverComp)
	{
		return;
	}

	CancelMoverRootMotion();

	const FContextualAnimSceneBinding* Binding             = Bindings.FindBindingByActor(OwnerActor);
	UAnimSequenceBase*                 Animation           = (Binding && Binding->IsAnimationLoaded()) ? Binding->GetAnimation() : nullptr;
	UAnimMontage*                      AnimMontage         = Cast<UAnimMontage>(Animation);
	const bool                         bUseMoverRootMotion = AnimMontage && AnimMontage->HasRootMotion() && !FMath::IsNearlyZero(AnimMontage->RateScale);

	if (!bUseMoverRootMotion || !OwnerAnimInstance.IsValid())
	{
		return;
	}

	FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(AnimMontage);
	if (!MontageInstance)
	{
		return;
	}

	if (MoverComp->IsBackendAsync())
	{
		bAsyncSimDrivenMontageActive = true;
		// 异步 Mover 由仿真线程通过 FlushMontageStates 驱动蒙太奇时间轴并锁定 PlayRate=0，
		// 关闭 CAS 的 MontageSync_Follow 以避免与仿真时间轴互相覆盖。
		MontageInstance->MontageSync_StopFollowing();
		MontageInstance->MontageSync_StopLeading();

		// 异步后端下 UMoverComponent::FlushMontageStates 已负责所有端（含 SimulatedProxy）的蒙太奇同步，
		// 移除 UCharacterMoverComponent::OnMoverPostFinalize 绑定以避免其重复调用 Montage_Play 打断蒙太奇。
		if (UCharacterMoverComponent* CharacterMoverComp = Cast<UCharacterMoverComponent>(MoverComp))
		{
			CharacterMoverComp->OnPostFinalize.Remove(CharacterMoverComp, FName(TEXT("OnMoverPostFinalize")));
		}
	}

	// 禁用动画自身对网格体的 Root Motion 消费，改由 Mover 的 LayeredMove 统一驱动胶囊体。
	MontageInstance->PushDisableRootMotion();

	if (ShouldQueueMoverRootMotion())
	{
		QueueMoverRootMotion(*MoverComp, *AnimMontage, MontageInstance->GetPosition());
	}
}

void UMoverContextualAnimSceneActorComponent::OnTickPose(USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion)
{
	Super::OnTickPose(SkinnedMeshComponent, DeltaTime, bNeedsValidRootMotion);

	if (bAsyncSimDrivenMontageActive && OwnerAnimInstance.IsValid())
	{
		if (FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveMontageInstance())
		{
			if (MontageInstance->GetMontageSyncLeader() != nullptr)
			{
				MontageInstance->MontageSync_StopFollowing();
			}
		}
	}
}

void UMoverContextualAnimSceneActorComponent::AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	SetupMoverRootMotionForCurrentBinding();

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

	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	if (const UAnimSequenceBase* Animation = WarpPoints.IsEmpty() ? nullptr : Binding->GetAnimation(); Asset && Animation)
	{
		for (const FContextualAnimWarpPoint& WarpPoint : WarpPoints)
		{
			if (WarpPoint.Name.IsNone())
			{
				continue;
			}

			float StartTime = 0.f;
			float EndTime   = 0.f;
			UContextualAnimUtilities::GetStartAndEndTimeForWarpSection(Animation, WarpPoint.Name, StartTime, EndTime);
			const FTransform RelativeToWarpPoint = Asset->GetAlignmentTransform(*Binding, Bindings, WarpPoint.Name, EndTime);
			MotionWarpComp->AddOrUpdateWarpTargetFromTransform(WarpPoint.Name, RelativeToWarpPoint * WarpPoint.Transform);
			WarpTargetNamesCache.AddUnique(WarpPoint.Name);
		}
	}

	// 外部目标最后写入，允许覆盖当前角色的同名资产目标。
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
	if (const AActor* OwnerActor = GetOwner(); OwnerActor && OwnerActor->HasAuthority())
	{
		SetAlignedSceneCollision(false);
	}

	Super::OnLeaveScene(Binding);
}

void UMoverContextualAnimSceneActorComponent::SetCollisionState(const FContextualAnimSceneBinding& Binding)
{
	const FContextualAnimSceneBinding* Primary   = Bindings.GetPrimaryBinding();
	const auto*                        Initiator = Primary ? Cast<ThisClass>(Primary->GetSceneActorComponent()) : nullptr;
	bUsesAlignedSceneCollision                   = Initiator && Initiator->ReplicatedAlignedSceneId != 0 && Initiator->ReplicatedAlignedSceneId == Bindings.GetID();
	if (!bUsesAlignedSceneCollision)
	{
		Super::SetCollisionState(Binding);
	}
}

void UMoverContextualAnimSceneActorComponent::RestoreCollisionState(const FContextualAnimSceneBinding& Binding)
{
	if (!bUsesAlignedSceneCollision)
	{
		Super::RestoreCollisionState(Binding);
	}
	bUsesAlignedSceneCollision = false;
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

		static const IConsoleVariable* AsyncMontageSimMaster = IConsoleManager::Get().FindConsoleVariable(TEXT("mover.anim.AsyncMontageSimMaster"));
		if (DelaySeconds > 0.f && MoveStruct != FLayeredMove_AnimRootMotion::StaticStruct()
		    && AsyncMontageSimMaster && AsyncMontageSimMaster->GetBool() && HasAlignedScene(&MoverComp, Bindings.GetID())
		    && OwnerAnimInstance.IsValid())
		{
			if (FAnimMontageInstance* Instance = OwnerAnimInstance->GetActiveInstanceForMontage(&AnimMontage))
			{
				// 保持提交时的动画位姿，直到物理帧开始推进同一时间轴。
				Instance->SetPlayRate(0.f);
			}
		}
	}
	else
	{
		MoverComp.QueueLayeredMove(FQueueLayeredMoveParams(AnimRootMotionMove));
	}

	bHasQueuedMoverRootMotion = true;
}

void UMoverContextualAnimSceneActorComponent::CancelMoverRootMotion()
{
	bAsyncSimDrivenMontageActive = false;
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
