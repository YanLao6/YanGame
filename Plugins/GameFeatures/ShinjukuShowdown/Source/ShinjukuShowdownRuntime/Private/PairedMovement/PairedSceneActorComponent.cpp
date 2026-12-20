#include "PairedMovement/PairedSceneActorComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "Net/UnrealNetwork.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedSceneActorComponent)

DEFINE_LOG_CATEGORY_STATIC(LogPairedSceneActor, Log, All);

namespace
{
	constexpr double PairedReplicatedSceneWaitTimeoutSeconds = 1.0;
	constexpr float PairedReplicatedScenePollIntervalSeconds = 0.001f;
	constexpr float PairedSceneFastBlendOutSeconds = 0.05f;
	constexpr FTimerManagerTimerParameters PairedSceneTimerParameters{ .bLoop = true, .bMaxOncePerFrame = true };

	FTransform GetActorRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.0f);
	}
}

UPairedSceneActorComponent::UPairedSceneActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bWantsInitializeComponent = true;
	SetIsReplicatedByDefault(true);
}

bool UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneTransforms(
	const FTransform& LeaderInScene,
	const FTransform& FollowerInScene,
	FVector& OutLocalOffset,
	float& OutRelativeYawDegrees)
{
	const FTransform FollowerRelativeToLeader = FollowerInScene.GetRelativeTransform(LeaderInScene);
	if (FollowerRelativeToLeader.ContainsNaN())
	{
		return false;
	}

	OutLocalOffset = FollowerRelativeToLeader.GetLocation();
	OutRelativeYawDegrees = static_cast<float>(FRotator::NormalizeAxis(FollowerRelativeToLeader.Rotator().Yaw));
	return true;
}

bool UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(
	const UContextualAnimSceneAsset& SceneAsset,
	const APawn& Leader,
	const APawn& Follower,
	FVector& OutLocalOffset,
	float& OutRelativeYawDegrees)
{
	FContextualAnimSceneBindings TempBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
			&SceneAsset,
			FContextualAnimSceneBindingContext(const_cast<APawn*>(&Leader)),
			FContextualAnimSceneBindingContext(const_cast<APawn*>(&Follower)),
			TempBindings)
		|| !TempBindings.IsValid() || TempBindings.Num() != 2)
	{
		return false;
	}

	const FContextualAnimSceneBinding* PrimaryBinding = TempBindings.GetPrimaryBinding();
	if (!PrimaryBinding || PrimaryBinding->GetActor() != &Leader)
	{
		return false;
	}

	const FContextualAnimSceneBinding& SecondaryBinding = TempBindings.GetBindings()[PrimaryBinding == &TempBindings.GetBindings()[0] ? 1 : 0];
	const USkeletalMeshComponent* LeaderMesh = PrimaryBinding->GetSkeletalMeshComponent();
	const USkeletalMeshComponent* FollowerMesh = SecondaryBinding.GetSkeletalMeshComponent();
	if (!LeaderMesh || !FollowerMesh)
	{
		return false;
	}

	const FContextualAnimTrack& LeaderTrack = TempBindings.GetAnimTrackFromBinding(*PrimaryBinding);
	const FContextualAnimTrack& FollowerTrack = TempBindings.GetAnimTrackFromBinding(SecondaryBinding);
	const FTransform LeaderInScene = GetActorRootInScene(LeaderTrack, *LeaderMesh, Leader);
	const FTransform FollowerInScene = GetActorRootInScene(FollowerTrack, *FollowerMesh, Follower);
	return ComputeRelativeOffsetFromSceneTransforms(LeaderInScene, FollowerInScene, OutLocalOffset, OutRelativeYawDegrees);
}

void UPairedSceneActorComponent::InitializeComponent()
{
	Super::InitializeComponent();

	if (const AActor* OwnerActor = GetOwner())
	{
		if (UMoverComponent* Mover = OwnerActor->FindComponentByClass<UMoverComponent>())
		{
			CachedMover = Mover;
			if (const UWorld* World = GetWorld(); World && World->IsGameWorld())
			{
				Mover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnMoverPostFinalize);
			}
		}
	}
}

void UPairedSceneActorComponent::UninitializeComponent()
{
	if (UMoverComponent* Mover = CachedMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnMoverPostFinalize);
	}
	CachedMover.Reset();
	Super::UninitializeComponent();
}

void UPairedSceneActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
	}

	bPairedSceneActive = false;
	ActivePairedSessionId = 0;
	ObservedSessionStartFrame = INDEX_NONE;
	bHasObservedMoverActiveForSession = false;
	Super::EndPlay(EndPlayReason);
}

void UPairedSceneActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedPairedSceneId);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedPairedSessionId);
	DOREPLIFETIME(UPairedSceneActorComponent, bReplicatedLoopAnimation);
}

bool UPairedSceneActorComponent::IsPairedMovementActiveForSession(const uint32 SessionIdLow32) const
{
	const UMoverComponent* Mover = CachedMover.Get();
	if (!IsValid(Mover))
	{
		const AActor* OwnerActor = GetOwner();
		Mover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	}
	if (!IsValid(Mover))
	{
		return false;
	}

	const FMoverSyncState& SyncState = Mover->GetSyncState();
	const FMoverTimeStep& LastTimeStep = Mover->GetLastTimeStep();
	const FPairedMovementSyncState* PairedState = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (SessionIdLow32 == 0)
	{
		return Mover->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement, false)
			|| (PairedState != nullptr && PairedState->IsActive(LastTimeStep));
	}

	return PairedState != nullptr
		&& static_cast<uint32>(PairedState->SessionId) == SessionIdLow32
		&& PairedState->IsActive(LastTimeStep);
}

bool UPairedSceneActorComponent::StartPairedContextualAnimScene(
	const FContextualAnimSceneBindings& InBindings,
	const uint64 PairedSessionId,
	const bool bLoopAnimation)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !InBindings.IsValid() || PairedSessionId == 0)
	{
		return false;
	}

	const uint8 SceneId = InBindings.GetID();
	const uint32 SessionLow32 = static_cast<uint32>(PairedSessionId);

	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Comp->bPairedSceneActive = true;
			Comp->bActiveSceneLoops = bLoopAnimation;
			Comp->ActivePairedSessionId = SessionLow32;
			Comp->ObservedSessionStartFrame = INDEX_NONE;
			Comp->bHasObservedMoverActiveForSession = Comp->IsPairedMovementActiveForSession(SessionLow32);
			Comp->ReplicatedPairedSceneId = SceneId;
			Comp->ReplicatedPairedSessionId = SessionLow32;
			Comp->bReplicatedLoopAnimation = bLoopAnimation;
			if (AActor* ParticipantActor = Comp->GetOwner())
			{
				ParticipantActor->ForceNetUpdate();
			}
		}
	}

	if (StartContextualAnimScene(InBindings))
	{
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::StartPairedContextualAnimScene started. Actor=%ls SceneId=%u SessionId=%llu Loop=%d",
			*GetNameSafe(OwnerActor), SceneId, PairedSessionId, bLoopAnimation ? 1 : 0);
		return true;
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Comp->bPairedSceneActive = false;
			Comp->ActivePairedSessionId = 0;
			Comp->bHasObservedMoverActiveForSession = false;
			Comp->ClearReplicatedPairedState();
		}
	}

	UE_LOGF(LogPairedSceneActor, Warning,
		"UPairedSceneActorComponent::StartPairedContextualAnimScene failed. Actor=%ls SceneId=%u SessionId=%llu",
		*GetNameSafe(OwnerActor), SceneId, PairedSessionId);
	return false;
}

void UPairedSceneActorComponent::StopPairedContextualAnimScene()
{
	if (!IsInActiveScene())
	{
		return;
	}

	EarlyOutContextualAnimScene(/*bStopEveryone=*/true);
	if (IsInActiveScene())
	{
		LeaveScene();
	}
}

void UPairedSceneActorComponent::OnRep_Bindings()
{
	if (!RepBindings.IsValid() || !RepBindings.Bindings.IsValid())
	{
		if (const UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
		}
		Super::OnRep_Bindings();
		return;
	}

	const uint8 RepSceneId = RepBindings.Bindings.GetID();
	const bool bIsPairedGated = (ReplicatedPairedSceneId != 0 && RepSceneId == ReplicatedPairedSceneId)
		|| (ReplicatedPairedSessionId != 0);
	if (!bIsPairedGated)
	{
		Super::OnRep_Bindings();
		return;
	}

	// 客户端等待参与双方的 ChaosMover 同步状态激活匹配 SessionId 后再起播 CAS。
	if (UWorld* World = GetWorld())
	{
		ReplicatedSceneDeadline = World->GetTimeSeconds() + PairedReplicatedSceneWaitTimeoutSeconds;
		World->GetTimerManager().SetTimer(
			ReplicatedSceneWaitTimer,
			this,
			&ThisClass::TryPlayReplicatedPairedScene,
			PairedReplicatedScenePollIntervalSeconds,
			PairedSceneTimerParameters);
		TryPlayReplicatedPairedScene();
	}
}

void UPairedSceneActorComponent::TryPlayReplicatedPairedScene()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		const UPairedSceneActorComponent* ParticipantComp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent());
		if (!ParticipantComp || !ParticipantComp->IsPairedMovementActiveForSession(ReplicatedPairedSessionId))
		{
			if (World->GetTimeSeconds() >= ReplicatedSceneDeadline)
			{
				World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
				UE_LOGF(LogPairedSceneActor, Warning,
					"UPairedSceneActorComponent::TryPlayReplicatedPairedScene timed out waiting for Mover readiness. Actor=%ls SessionId=%u",
					*GetNameSafe(GetOwner()), ReplicatedPairedSessionId);
			}
			return;
		}
	}

	World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
	bPairedSceneActive = true;
	bActiveSceneLoops = bReplicatedLoopAnimation;
	ActivePairedSessionId = ReplicatedPairedSessionId;
	bHasObservedMoverActiveForSession = true;
	Super::OnRep_Bindings();
}

uint32 UPairedSceneActorComponent::ResolveActiveMoverSessionIdLow32() const
{
	const UMoverComponent* Mover = CachedMover.Get();
	if (!IsValid(Mover))
	{
		const AActor* OwnerActor = GetOwner();
		Mover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	}
	if (!IsValid(Mover))
	{
		return 0;
	}

	const FMoverTimeStep& LastTimeStep = Mover->GetLastTimeStep();
	if (const FPairedMovementSyncState* PairedState = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
		PairedState && PairedState->IsActive(LastTimeStep))
	{
		return static_cast<uint32>(PairedState->SessionId);
	}
	return 0;
}

void UPairedSceneActorComponent::OnMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
{
	if (!bPairedSceneActive || !IsInActiveScene())
	{
		return;
	}

	const uint32 SessionId = (ActivePairedSessionId != 0) ? ActivePairedSessionId : ReplicatedPairedSessionId;
	if (SessionId == 0)
	{
		return;
	}

	const UMoverComponent* Mover = CachedMover.Get();
	const FMoverTimeStep LastTimeStep = IsValid(Mover) ? Mover->GetLastTimeStep() : FMoverTimeStep();
	const FPairedMovementSyncState* PairedState = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const bool bMoverStillActive = (PairedState != nullptr
		&& static_cast<uint32>(PairedState->SessionId) == SessionId
		&& PairedState->IsActive(LastTimeStep));

	if (bMoverStillActive)
	{
		bHasObservedMoverActiveForSession = true;
		if (ObservedSessionStartFrame == INDEX_NONE && PairedState->StartServerFrame != INDEX_NONE)
		{
			ObservedSessionStartFrame = PairedState->StartServerFrame;
		}
		return;
	}

	if (!bHasObservedMoverActiveForSession)
	{
		return;
	}

	// 若因瞬时回滚退回到 StartServerFrame 或仍在起播帧上，不误判为会话正常结束。
	if (ObservedSessionStartFrame != INDEX_NONE && LastTimeStep.ServerFrame != INDEX_NONE && LastTimeStep.ServerFrame <= ObservedSessionStartFrame)
	{
		return;
	}

	// 客户端在本地 ChaosMover 退出匹配会话的同一帧立即离开 CAS 场景（不等服务端 RepTransitionSingleActorData 晚到），
	// 避免出现 CAS 过早/过晚停止与 Mover 运动脱节。服务端由 UGameplayAbility_PairedMovement 统一收尾并广播给远端兜底。
	const AActor* OwnerActor = GetOwner();
	if (IsValid(OwnerActor) && !OwnerActor->HasAuthority())
	{
		const FMoverDefaultSyncState* DefaultSync = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
		const FVector Vel = DefaultSync ? DefaultSync->GetVelocity_WorldSpace() : FVector::ZeroVector;
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::OnMoverPostFinalize client auto-leaving CAS on Mover exit. Actor=%ls Role=%ls SessionId=%u Frame=%d Mode=%ls Speed2D=%.1f",
			*GetNameSafe(OwnerActor),
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), OwnerActor->GetLocalRole()),
			SessionId,
			IsValid(Mover) ? Mover->GetLastTimeStep().ServerFrame : INDEX_NONE,
			*SyncState.MovementMode.ToString(),
			Vel.Size2D());

		LeaveScene();
	}
}

void UPairedSceneActorComponent::ConfigureActiveMontageForPairedMovement()
{
	if (!bPairedSceneActive && !(ReplicatedPairedSceneId != 0 && Bindings.GetID() == ReplicatedPairedSceneId))
	{
		return;
	}

	bPairedSceneActive = true;
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		bActiveSceneLoops = bReplicatedLoopAnimation;
	}
	if (ActivePairedSessionId == 0)
	{
		ActivePairedSessionId = (ReplicatedPairedSessionId != 0) ? ReplicatedPairedSessionId : ResolveActiveMoverSessionIdLow32();
	}
	if (ActivePairedSessionId != 0 && IsPairedMovementActiveForSession(ActivePairedSessionId))
	{
		bHasObservedMoverActiveForSession = true;
	}

	if (!OwnerAnimInstance.IsValid())
	{
		return;
	}

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	UAnimSequenceBase* Animation = (Binding && Binding->IsAnimationLoaded()) ? Binding->GetAnimation() : nullptr;
	UAnimMontage* AnimMontage = Cast<UAnimMontage>(Animation);
	if (!AnimMontage)
	{
		return;
	}

	if (FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(AnimMontage))
	{
		// 运动轨迹完全由 ChaosMover 驱动，禁止动画自身消费 RootMotion；同时关闭 MontageSync 防双端片段时长差异触发误退出。
		MontageInstance->MontageSync_StopFollowing();
		MontageInstance->MontageSync_StopLeading();
		MontageInstance->PushDisableRootMotion();
		MontageInstance->SetWeight(1.0f);

		if (bActiveSceneLoops)
		{
			MontageInstance->bEnableAutoBlendOut = false;
			const FName CurrentSection = MontageInstance->GetCurrentSection();
			const int32 NumSections = AnimMontage->CompositeSections.Num();
			if (NumSections > 0)
			{
				const FName LoopTarget = !CurrentSection.IsNone()
					? CurrentSection
					: AnimMontage->CompositeSections[0].SectionName;
				for (int32 SectionIdx = 0; SectionIdx < NumSections; ++SectionIdx)
				{
					if (MontageInstance->GetNextSectionID(SectionIdx) == INDEX_NONE)
					{
						MontageInstance->SetNextSectionName(AnimMontage->CompositeSections[SectionIdx].SectionName, LoopTarget);
					}
				}
			}
		}
	}
}

void UPairedSceneActorComponent::MaintainLoopingMontage() const
{
	if (!bPairedSceneActive || !bActiveSceneLoops || !OwnerAnimInstance.IsValid())
	{
		return;
	}

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	const UAnimMontage* Montage = (Binding && Binding->IsAnimationLoaded()) ? Cast<UAnimMontage>(Binding->GetAnimation()) : nullptr;
	if (!Montage)
	{
		return;
	}

	FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(Montage);
	if (!MontageInstance || MontageInstance->IsStopped())
	{
		return;
	}

	MontageInstance->bEnableAutoBlendOut = false;
	MontageInstance->MontageSync_StopFollowing();
	MontageInstance->MontageSync_StopLeading();

	const FName CurrentSection = MontageInstance->GetCurrentSection();
	if (MontageInstance->GetNextSection() == NAME_None)
	{
		if (!CurrentSection.IsNone())
		{
			MontageInstance->SetNextSectionName(CurrentSection, CurrentSection);
		}
		else
		{
			const float PlayLength = Montage->GetPlayLength();
			const float GuardMargin = FMath::Clamp(Montage->BlendOut.GetBlendTime() + 0.05f, 0.08f, FMath::Max(PlayLength * 0.25f, 0.08f));
			if (PlayLength > GuardMargin && MontageInstance->GetPosition() >= (PlayLength - GuardMargin))
			{
				MontageInstance->SetPosition(0.0f);
			}
		}
	}
}

void UPairedSceneActorComponent::AddOrUpdateWarpTargets(
	const int32 SectionIdx,
	const int32 AnimSetIdx,
	const TArray<FContextualAnimWarpPoint>& WarpPoints,
	const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// 基类在 PlayAnimation_Internal 之后立即回调此处，借此时机接管蒙太奇配置。
	ConfigureActiveMontageForPairedMovement();
}

void UPairedSceneActorComponent::OnTickPose(USkinnedMeshComponent* SkinnedMeshComponent, const float DeltaTime, const bool bNeedsValidRootMotion)
{
	Super::OnTickPose(SkinnedMeshComponent, DeltaTime, bNeedsValidRootMotion);

	if (bPairedSceneActive && bActiveSceneLoops)
	{
		MaintainLoopingMontage();
	}
}

void UPairedSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	const uint8 LeavingSceneId = Bindings.GetID();
	const bool bWasPaired = bPairedSceneActive || (ReplicatedPairedSceneId != 0 && LeavingSceneId == ReplicatedPairedSceneId);

	bPairedSceneActive = false;
	ActivePairedSessionId = 0;
	ObservedSessionStartFrame = INDEX_NONE;
	bHasObservedMoverActiveForSession = false;
	if (bWasPaired && OwnerAnimInstance.IsValid())
	{
		if (const UAnimMontage* LeavingMontage = Binding.IsAnimationLoaded() ? Cast<UAnimMontage>(Binding.GetAnimation()) : nullptr)
		{
			OwnerAnimInstance->Montage_Stop(PairedSceneFastBlendOutSeconds, LeavingMontage);
		}
	}

	if (AActor* OwnerActor = GetOwner(); OwnerActor && OwnerActor->HasAuthority())
	{
		if (ReplicatedPairedSceneId == LeavingSceneId || ReplicatedPairedSessionId != 0)
		{
			ClearReplicatedPairedState();
			OwnerActor->ForceNetUpdate();
		}
	}

	Super::OnLeaveScene(Binding);
}

void UPairedSceneActorComponent::ClearReplicatedPairedState()
{
	ReplicatedPairedSceneId = 0;
	ReplicatedPairedSessionId = 0;
	bReplicatedLoopAnimation = true;
}
