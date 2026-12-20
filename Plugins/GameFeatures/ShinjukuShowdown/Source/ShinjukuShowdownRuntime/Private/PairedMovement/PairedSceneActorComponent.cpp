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
	ObservedSessionExpirationFrame = INDEX_NONE;
	ConsecutiveInactiveFinalizeFrames = 0;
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
			Comp->ObservedSessionExpirationFrame = INDEX_NONE;
			Comp->ConsecutiveInactiveFinalizeFrames = 0;
			Comp->bHasObservedMoverActiveForSession = Comp->IsPairedMovementActiveForSession(SessionLow32);
			Comp->CacheMoverTimelineFrames(SessionLow32);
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

	// 将主导方的会话门控元数据同步预写入所有参与方组件，避免 Follower 独立 Actor 通道尚未送达 ReplicatedPairedSceneId 时跳过蒙太奇配置。
	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		if (UPairedSceneActorComponent* ParticipantComp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			ParticipantComp->bPairedSceneActive = true;
			ParticipantComp->bActiveSceneLoops = bReplicatedLoopAnimation;
			ParticipantComp->ActivePairedSessionId = ReplicatedPairedSessionId;
			ParticipantComp->ObservedSessionStartFrame = INDEX_NONE;
			ParticipantComp->ObservedSessionExpirationFrame = INDEX_NONE;
			ParticipantComp->ConsecutiveInactiveFinalizeFrames = 0;
			ParticipantComp->bHasObservedMoverActiveForSession = true;
			ParticipantComp->CacheMoverTimelineFrames(ReplicatedPairedSessionId);
		}
	}

	UE_LOGF(LogPairedSceneActor, Log,
		"UPairedSceneActorComponent::TryPlayReplicatedPairedScene starting CAS on client. Actor=%ls SessionId=%u StartFrame=%d ExpFrame=%d",
		*GetNameSafe(GetOwner()), ReplicatedPairedSessionId, ObservedSessionStartFrame, ObservedSessionExpirationFrame);

	Super::OnRep_Bindings();
}

void UPairedSceneActorComponent::CacheMoverTimelineFrames(const uint32 SessionIdLow32)
{
	if (SessionIdLow32 == 0)
	{
		return;
	}

	const UMoverComponent* Mover = CachedMover.Get();
	if (!IsValid(Mover))
	{
		const AActor* OwnerActor = GetOwner();
		Mover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	}
	if (!IsValid(Mover))
	{
		return;
	}

	if (const FPairedMovementSyncState* PairedState = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
		PairedState && static_cast<uint32>(PairedState->SessionId) == SessionIdLow32)
	{
		if (PairedState->StartServerFrame != INDEX_NONE)
		{
			ObservedSessionStartFrame = PairedState->StartServerFrame;
		}
		if (PairedState->ExpirationServerFrame != INDEX_NONE)
		{
			ObservedSessionExpirationFrame = PairedState->ExpirationServerFrame;
		}
	}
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
		ConsecutiveInactiveFinalizeFrames = 0;
		if (ObservedSessionStartFrame == INDEX_NONE && PairedState->StartServerFrame != INDEX_NONE)
		{
			ObservedSessionStartFrame = PairedState->StartServerFrame;
		}
		if (ObservedSessionExpirationFrame == INDEX_NONE && PairedState->ExpirationServerFrame != INDEX_NONE)
		{
			ObservedSessionExpirationFrame = PairedState->ExpirationServerFrame;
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
	// 但必须确认本次退出是显式 EndEffect（LastEndedSessionId 匹配）或到达确定性到期帧（ExpirationServerFrame），
	// 防止物理回滚/closest-state 错帧造成的 1 帧瞬态失活误杀正在进行中的 CAS 动画。
	const AActor* OwnerActor = GetOwner();
	if (IsValid(OwnerActor) && !OwnerActor->HasAuthority())
	{
		const bool bConfirmedEndEffect = (PairedState != nullptr && static_cast<uint32>(PairedState->LastEndedSessionId) == SessionId);
		const bool bReachedExpiration = (ObservedSessionExpirationFrame != INDEX_NONE
			&& LastTimeStep.ServerFrame != INDEX_NONE
			&& LastTimeStep.ServerFrame >= ObservedSessionExpirationFrame);

		++ConsecutiveInactiveFinalizeFrames;
		constexpr int32 SustainedInactiveFallbackFrames = 6;
		if (!bConfirmedEndEffect && !bReachedExpiration && ConsecutiveInactiveFinalizeFrames < SustainedInactiveFallbackFrames)
		{
			if (ConsecutiveInactiveFinalizeFrames == 1)
			{
				UE_LOGF(LogPairedSceneActor, Log,
					"UPairedSceneActorComponent::OnMoverPostFinalize ignoring transient inactive frame (awaiting exit confirmation). Actor=%ls Role=%ls SessionId=%u Frame=%d ExpFrame=%d LastEnded=%llu Mode=%ls",
					*GetNameSafe(OwnerActor),
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), OwnerActor->GetLocalRole()),
					SessionId,
					LastTimeStep.ServerFrame,
					ObservedSessionExpirationFrame,
					PairedState ? PairedState->LastEndedSessionId : 0ull,
					*SyncState.MovementMode.ToString());
			}
			return;
		}

		const FMoverDefaultSyncState* DefaultSync = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
		const FVector Vel = DefaultSync ? DefaultSync->GetVelocity_WorldSpace() : FVector::ZeroVector;
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::OnMoverPostFinalize client auto-leaving CAS on Mover exit. Actor=%ls Role=%ls SessionId=%u Frame=%d Mode=%ls Speed2D=%.1f EndEffect=%d Exp=%d Consec=%d",
			*GetNameSafe(OwnerActor),
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), OwnerActor->GetLocalRole()),
			SessionId,
			LastTimeStep.ServerFrame,
			*SyncState.MovementMode.ToString(),
			Vel.Size2D(),
			bConfirmedEndEffect ? 1 : 0,
			bReachedExpiration ? 1 : 0,
			ConsecutiveInactiveFinalizeFrames);

		LeaveScene();
	}
}

void UPairedSceneActorComponent::ConfigureActiveMontageForPairedMovement()
{
	// 若本端为 Follower，其独立 Actor 通道可能尚未送达 ReplicatedPairedSceneId，或 JoinScene 内部的旧场景清理曾重置本地标记；
	// 优先联合检查 Bindings 主导方组件的门控元数据与本地 Mover 活跃状态，确保 Follower 绝不会漏配蒙太奇。
	const UPairedSceneActorComponent* PrimaryPairedComp = nullptr;
	if (const FContextualAnimSceneBinding* PrimaryBinding = Bindings.GetPrimaryBinding())
	{
		PrimaryPairedComp = Cast<UPairedSceneActorComponent>(PrimaryBinding->GetSceneActorComponent());
	}

	const bool bPrimaryPairedActive = PrimaryPairedComp != nullptr
		&& (PrimaryPairedComp->bPairedSceneActive
			|| PrimaryPairedComp->ActivePairedSessionId != 0
			|| (PrimaryPairedComp->ReplicatedPairedSceneId != 0 && Bindings.GetID() == PrimaryPairedComp->ReplicatedPairedSceneId));
	const uint32 ActiveMoverSession = ResolveActiveMoverSessionIdLow32();
	if (!bPairedSceneActive
		&& !(ReplicatedPairedSceneId != 0 && Bindings.GetID() == ReplicatedPairedSceneId)
		&& !bPrimaryPairedActive
		&& ActiveMoverSession == 0)
	{
		return;
	}

	bPairedSceneActive = true;
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		bActiveSceneLoops = PrimaryPairedComp ? PrimaryPairedComp->bReplicatedLoopAnimation : bReplicatedLoopAnimation;
	}
	if (ActivePairedSessionId == 0)
	{
		if (ReplicatedPairedSessionId != 0)
		{
			ActivePairedSessionId = ReplicatedPairedSessionId;
		}
		else if (PrimaryPairedComp && PrimaryPairedComp->ActivePairedSessionId != 0)
		{
			ActivePairedSessionId = PrimaryPairedComp->ActivePairedSessionId;
		}
		else if (PrimaryPairedComp && PrimaryPairedComp->ReplicatedPairedSessionId != 0)
		{
			ActivePairedSessionId = PrimaryPairedComp->ReplicatedPairedSessionId;
		}
		else
		{
			ActivePairedSessionId = ActiveMoverSession;
		}
	}
	ConsecutiveInactiveFinalizeFrames = 0;
	if (ActivePairedSessionId != 0)
	{
		CacheMoverTimelineFrames(ActivePairedSessionId);
		if (IsPairedMovementActiveForSession(ActivePairedSessionId))
		{
			bHasObservedMoverActiveForSession = true;
		}
	}
	if (PrimaryPairedComp)
	{
		if (ObservedSessionStartFrame == INDEX_NONE)
		{
			ObservedSessionStartFrame = PrimaryPairedComp->ObservedSessionStartFrame;
		}
		if (ObservedSessionExpirationFrame == INDEX_NONE)
		{
			ObservedSessionExpirationFrame = PrimaryPairedComp->ObservedSessionExpirationFrame;
		}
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
		OwnerAnimInstance->Montage_SetPlayRate(AnimMontage, 1.0f);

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

bool UPairedSceneActorComponent::CanLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	// 配对移动循环会话存续期间，拒绝因蒙太奇意外混出/时长差异导致的被动退场；正常退出走 EarlyOut / LeaveScene。
	if (bPairedSceneActive && bActiveSceneLoops && ActivePairedSessionId != 0 && IsPairedMovementActiveForSession(ActivePairedSessionId))
	{
		return false;
	}
	return Super::CanLeaveScene(Binding);
}

void UPairedSceneActorComponent::MaintainLoopingMontage()
{
	if (!bPairedSceneActive || !bActiveSceneLoops || !OwnerAnimInstance.IsValid())
	{
		return;
	}

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	UAnimMontage* Montage = (Binding && Binding->IsAnimationLoaded()) ? Cast<UAnimMontage>(Binding->GetAnimation()) : nullptr;
	if (!Montage)
	{
		return;
	}

	FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(Montage);
	if (!MontageInstance || MontageInstance->IsStopped())
	{
		if (IsInActiveScene() && ActivePairedSessionId != 0 && IsPairedMovementActiveForSession(ActivePairedSessionId))
		{
			UE_LOGF(LogPairedSceneActor, Warning,
				"UPairedSceneActorComponent::MaintainLoopingMontage restarting unexpectedly stopped CAS montage. Actor=%ls SessionId=%u Montage=%ls",
				*GetNameSafe(GetOwner()), ActivePairedSessionId, *GetNameSafe(Montage));
			OwnerAnimInstance->Montage_Play(Montage, 1.0f);
			ConfigureActiveMontageForPairedMovement();
		}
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
	ObservedSessionExpirationFrame = INDEX_NONE;
	ConsecutiveInactiveFinalizeFrames = 0;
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
