#include "PairedMovement/PairedSceneActorComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/ScopeExit.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedSceneActorComponent)

DEFINE_LOG_CATEGORY_STATIC(LogPairedSceneActor, Log, All);

namespace
{
	constexpr double PairedReplicatedSceneWaitTimeoutSeconds = 1.0;
	constexpr float PairedReplicatedScenePollIntervalSeconds = 0.001f;
	constexpr float PairedSceneFastBlendOutSeconds = 0.05f;
	constexpr float PairedSceneFastSwapBlendOutSeconds = 0.02f;
	constexpr FTimerManagerTimerParameters PairedSceneTimerParameters{ .bLoop = true, .bMaxOncePerFrame = true };

	FTransform GetActorRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		FTransform MeshToRoot;
		const UPairedSceneActorComponent* SceneComp = Actor.FindComponentByClass<UPairedSceneActorComponent>();
		if (!SceneComp || !SceneComp->TryGetBaseMeshToActorTransform(Mesh, MeshToRoot))
		{
			MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		}
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.0f);
	}

	void CollectSceneSoftAnimPaths(const UContextualAnimSceneAsset* SceneAsset, TArray<FSoftObjectPath>& OutPaths)
	{
		if (!IsValid(SceneAsset))
		{
			return;
		}
		SceneAsset->ForEachAnimTrack([&OutPaths](const FContextualAnimTrack& AnimTrack)
		{
			if (!AnimTrack.GetSoftAnimation().IsNull())
			{
				OutPaths.AddUnique(AnimTrack.GetSoftAnimation().ToSoftObjectPath());
			}
			return UE::ContextualAnim::EForEachResult::Continue;
		});
	}

	bool HasConfiguredSessionContent(const FPairedSceneSessionConfig& Config)
	{
		return IsValid(Config.BaseSceneAsset)
			|| Config.HasWallSceneMapping()
			|| Config.ActiveCameraShot.IsValid()
			|| Config.WallFinishCameraShot.IsValid()
			|| Config.bHoldEndPoseUntilMoverExit;
	}
}

UPairedSceneActorComponent::UPairedSceneActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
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

UContextualAnimSceneAsset* UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(
	const EPairedWallState WallState,
	UContextualAnimSceneAsset* BaseAsset,
	UContextualAnimSceneAsset* LeftWallAsset,
	UContextualAnimSceneAsset* RightWallAsset)
{
	if (WallState == EPairedWallState::LeftWall)
	{
		if (IsValid(LeftWallAsset))
		{
			return LeftWallAsset;
		}
		return IsValid(RightWallAsset) ? RightWallAsset : BaseAsset;
	}
	if (WallState == EPairedWallState::RightWall)
	{
		if (IsValid(RightWallAsset))
		{
			return RightWallAsset;
		}
		return IsValid(LeftWallAsset) ? LeftWallAsset : BaseAsset;
	}
	return BaseAsset;
}

UContextualAnimSceneAsset* UPairedSceneActorComponent::ResolvePairedSceneAssetForState(
	const EPairedWallState WallState,
	const EPairedMovementPhase Phase,
	UContextualAnimSceneAsset* BaseAsset,
	UContextualAnimSceneAsset* LeftWallAsset,
	UContextualAnimSceneAsset* RightWallAsset,
	UContextualAnimSceneAsset* LeftWallFinishAsset,
	UContextualAnimSceneAsset* RightWallFinishAsset)
{
	if (Phase == EPairedMovementPhase::WallFinish && WallState != EPairedWallState::None)
	{
		UContextualAnimSceneAsset* FallbackWallAsset = ResolvePairedSceneAssetForWallState(WallState, BaseAsset, LeftWallAsset, RightWallAsset);
		return ResolvePairedSceneAssetForWallState(WallState, FallbackWallAsset, LeftWallFinishAsset, RightWallFinishAsset);
	}
	return ResolvePairedSceneAssetForWallState(WallState, BaseAsset, LeftWallAsset, RightWallAsset);
}

float UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(const UContextualAnimSceneAsset* SceneAsset)
{
	if (!IsValid(SceneAsset))
	{
		return 0.0f;
	}

	float MaxEffectiveDuration = 0.0f;
	SceneAsset->ForEachAnimTrack([&MaxEffectiveDuration](const FContextualAnimTrack& AnimTrack)
	{
		const UAnimSequenceBase* Anim = AnimTrack.Animation;
		if (!IsValid(Anim))
		{
			Anim = AnimTrack.GetSoftAnimation().LoadSynchronous();
		}
		if (IsValid(Anim))
		{
			const float RateScale = FMath::Max(FMath::Abs(Anim->RateScale), KINDA_SMALL_NUMBER);
			const float EffectiveLen = Anim->GetPlayLength() / RateScale;
			MaxEffectiveDuration = FMath::Max(MaxEffectiveDuration, EffectiveLen);
		}
		return UE::ContextualAnim::EForEachResult::Continue;
	});
	return MaxEffectiveDuration;
}

void UPairedSceneActorComponent::OverrideAnimCurveOnMesh(
	USkinnedMeshComponent* SkinnedMeshComponent,
	UAnimInstance* MainAnimInstance,
	const FName CurveName,
	const float Value)
{
	if (CurveName.IsNone())
	{
		return;
	}

	if (IsValid(MainAnimInstance))
	{
		MainAnimInstance->OverrideCurveValue(CurveName, Value);
	}

	if (const USkeletalMeshComponent* SkelMeshComp = Cast<USkeletalMeshComponent>(SkinnedMeshComponent))
	{
		if (UAnimInstance* MeshAnimInstance = SkelMeshComp->GetAnimInstance();
			IsValid(MeshAnimInstance) && MeshAnimInstance != MainAnimInstance)
		{
			MeshAnimInstance->OverrideCurveValue(CurveName, Value);
		}

		for (UAnimInstance* LinkedInstance : SkelMeshComp->GetLinkedAnimInstances())
		{
			if (IsValid(LinkedInstance))
			{
				LinkedInstance->OverrideCurveValue(CurveName, Value);
			}
		}
	}
}

void UPairedSceneActorComponent::ApplyPairedLegIKSuppression(USkinnedMeshComponent* SkinnedMeshComponent) const
{
	if (!bPairedSceneActive || DisableLegIKCurveName.IsNone())
	{
		return;
	}

	UAnimInstance* MainAnimInstance = OwnerAnimInstance.Get();
	USkinnedMeshComponent* EffectiveMesh = SkinnedMeshComponent;
	if (!EffectiveMesh && IsValid(MainAnimInstance))
	{
		EffectiveMesh = MainAnimInstance->GetSkelMeshComponent();
	}

	OverrideAnimCurveOnMesh(EffectiveMesh, MainAnimInstance, DisableLegIKCurveName, 1.0f);
}

bool UPairedSceneActorComponent::TryGetBaseMeshToActorTransform(const USkeletalMeshComponent& Mesh, FTransform& OutTransform) const
{
	if (!bHasCapturedBaseMeshTransform || TiltedMeshComponent.Get() != &Mesh)
	{
		return false;
	}
	OutTransform = FTransform(BaseMeshRelativeQuat, BaseMeshRelativeLocation, Mesh.GetRelativeScale3D());
	return true;
}

void UPairedSceneActorComponent::CaptureBaseMeshTransformIfNeeded(USkeletalMeshComponent* MeshComp)
{
	if (!IsValid(MeshComp))
	{
		return;
	}

	if (bHasCapturedBaseMeshTransform && TiltedMeshComponent.Get() != MeshComp)
	{
		RestoreBaseMeshTransformImmediate();
	}

	if (!bHasCapturedBaseMeshTransform)
	{
		TiltedMeshComponent = MeshComp;
		BaseMeshRelativeLocation = MeshComp->GetRelativeLocation();
		BaseMeshRelativeQuat = MeshComp->GetRelativeRotation().Quaternion();
		CurrentVisualTiltQuat = FQuat::Identity;
		bHasCapturedBaseMeshTransform = true;
	}

	if (!IsComponentTickEnabled())
	{
		SetComponentTickEnabled(true);
	}
}

FQuat UPairedSceneActorComponent::ComputeTargetVisualTiltQuat() const
{
	if (!bPairedSceneActive || !IsInActiveScene())
	{
		return FQuat::Identity;
	}

	const UMoverComponent* SelfMover = CachedMover.Get();
	if (!IsValid(SelfMover))
	{
		const AActor* OwnerActor = GetOwner();
		SelfMover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
	}
	if (!IsValid(SelfMover))
	{
		return FQuat::Identity;
	}

	const FMoverTimeStep& SelfTimeStep = SelfMover->GetLastTimeStep();
	const FPairedMovementSyncState* SelfPaired = SelfMover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!SelfPaired || !SelfPaired->IsActive(SelfTimeStep) || SelfPaired->bLeaderStationary)
	{
		return FQuat::Identity;
	}

	const bool bIsLeader = (SelfPaired->Role == EPairedMovementRole::Leader);
	const UMoverComponent* LeaderMover = SelfMover;
	if (!bIsLeader)
	{
		if (const AActor* PartnerActor = ResolvePairedPartnerActor(); IsValid(PartnerActor))
		{
			if (const UMoverComponent* PartnerMover = PartnerActor->FindComponentByClass<UMoverComponent>(); IsValid(PartnerMover))
			{
				LeaderMover = PartnerMover;
			}
		}
	}

	const FMoverTimeStep& LeaderTimeStep = LeaderMover->GetLastTimeStep();
	const FMoverSyncState& LeaderSync = LeaderMover->GetSyncState();
	const FPairedMovementSyncState* LeaderPaired = LeaderSync.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!LeaderPaired || !LeaderPaired->IsActive(LeaderTimeStep))
	{
		LeaderPaired = SelfPaired;
	}
	if (LeaderPaired->bLeaderStationary)
	{
		return FQuat::Identity;
	}

	FVector LeaderMoveDir = FVector::ZeroVector;
	float MaxPitchDeg = 0.0f;
	if (LeaderPaired->IsOnWall())
	{
		LeaderMoveDir = LeaderPaired->TravelDirection;
		MaxPitchDeg = LeaderPaired->Params.WallParams.MaxWallPitchDegrees;
	}
	else if (LeaderMover->HasGameplayTag(Mover_IsOnGround, true))
	{
		if (const FMoverDefaultSyncState* LeaderDefault = LeaderSync.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			const FVector LeaderVel = LeaderDefault->GetVelocity_WorldSpace();
			if (LeaderVel.SizeSquared2D() > 10000.0)
			{
				LeaderMoveDir = LeaderVel;
				MaxPitchDeg = MaxGroundSlopeVisualPitchDegrees;
			}
		}
	}

	float ParticipantRelYawDeg = 0.0f;
	if (!bIsLeader)
	{
		FVector UnusedOffset = FVector::ZeroVector;
		PairedMovementMath::ResolveFollowerRelativePose(LeaderPaired->WallState, LeaderPaired->Params, UnusedOffset, ParticipantRelYawDeg);
	}

	return PairedMovementMath::ComputeVisualMeshTiltQuat(
		LeaderMoveDir,
		LeaderPaired->WallState,
		LeaderPaired->WallNormal,
		ParticipantRelYawDeg,
		MaxPitchDeg);
}

void UPairedSceneActorComponent::UpdateVisualMeshTilt(const float DeltaTime)
{
	USkeletalMeshComponent* MeshComp = TiltedMeshComponent.Get();
	if (!bHasCapturedBaseMeshTransform || !IsValid(MeshComp))
	{
		bHasCapturedBaseMeshTransform = false;
		TiltedMeshComponent.Reset();
		CurrentVisualTiltQuat = FQuat::Identity;
		SetComponentTickEnabled(false);
		return;
	}

	const bool bSessionActive = bPairedSceneActive && IsInActiveScene();
	const FQuat TargetTilt = ComputeTargetVisualTiltQuat();
	const float InterpSpeed = bSessionActive ? VisualTiltInterpSpeed : VisualTiltRecoveryInterpSpeed;

	if (DeltaTime > UE_SMALL_NUMBER && InterpSpeed > UE_SMALL_NUMBER)
	{
		CurrentVisualTiltQuat = FMath::QInterpTo(CurrentVisualTiltQuat, TargetTilt, DeltaTime, InterpSpeed).GetNormalized();
	}
	else
	{
		CurrentVisualTiltQuat = TargetTilt;
	}

	constexpr float SettleAngleRadians = 0.00174533f;
	if (!bSessionActive && CurrentVisualTiltQuat.AngularDistance(FQuat::Identity) <= SettleAngleRadians)
	{
		RestoreBaseMeshTransformImmediate();
		return;
	}

	const FVector TiltedRelLocation = CurrentVisualTiltQuat.RotateVector(BaseMeshRelativeLocation);
	const FRotator TiltedRelRotation = (CurrentVisualTiltQuat * BaseMeshRelativeQuat).Rotator();
	MeshComp->SetRelativeLocationAndRotation(TiltedRelLocation, TiltedRelRotation);
}

void UPairedSceneActorComponent::RestoreBaseMeshTransformImmediate()
{
	if (bHasCapturedBaseMeshTransform)
	{
		if (USkeletalMeshComponent* MeshComp = TiltedMeshComponent.Get(); IsValid(MeshComp))
		{
			MeshComp->SetRelativeLocationAndRotation(BaseMeshRelativeLocation, BaseMeshRelativeQuat.Rotator());
		}
	}

	bHasCapturedBaseMeshTransform = false;
	TiltedMeshComponent.Reset();
	CurrentVisualTiltQuat = FQuat::Identity;
	SetComponentTickEnabled(false);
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
	PopPairedCameraShot();
	RestoreBaseMeshTransformImmediate();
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

	PopPairedCameraShot();
	RestoreBaseMeshTransformImmediate();
	bPairedSceneActive = false;
	bActiveSceneIsWallFinish = false;
	ActivePairedSessionId = 0;
	ObservedSessionStartFrame = INDEX_NONE;
	ObservedSessionExpirationFrame = INDEX_NONE;
	ConsecutiveInactiveFinalizeFrames = 0;
	bHasObservedMoverActiveForSession = false;
	bIsSwitchingPairedScene = false;
	ActivePartnerActor.Reset();
	ActiveSessionConfig.Reset();
	ReleasePreloadedSessionSceneAnimations();
	Super::EndPlay(EndPlayReason);
}

void UPairedSceneActorComponent::TickComponent(const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateVisualMeshTilt(DeltaTime);
}

void UPairedSceneActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedPairedSceneId);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedPairedSessionId);
	DOREPLIFETIME(UPairedSceneActorComponent, bReplicatedIsWallFinish);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedSessionConfig);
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
	const FPairedSceneSessionConfig& InSessionConfig)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !InBindings.IsValid() || PairedSessionId == 0)
	{
		return false;
	}

	const uint8 SceneId = InBindings.GetID();
	const uint32 SessionLow32 = static_cast<uint32>(PairedSessionId);

	FPairedSceneSessionConfig EffectiveConfig = InSessionConfig;
	if (!IsValid(EffectiveConfig.BaseSceneAsset))
	{
		EffectiveConfig.BaseSceneAsset = const_cast<UContextualAnimSceneAsset*>(InBindings.GetSceneAsset());
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			AActor* Partner = nullptr;
			for (const FContextualAnimSceneBinding& Other : InBindings.GetBindings())
			{
				if (Other.GetActor() != Binding.GetActor() && IsValid(Other.GetActor()))
				{
					Partner = Other.GetActor();
					break;
				}
			}

			Comp->PopPairedCameraShot();
			Comp->bPairedSceneActive = true;
			Comp->bActiveSceneLoops = EffectiveConfig.bLoopBaseScene;
			Comp->bActiveSceneIsWallFinish = false;
			Comp->ActivePairedSessionId = SessionLow32;
			Comp->ObservedSessionStartFrame = INDEX_NONE;
			Comp->ObservedSessionExpirationFrame = INDEX_NONE;
			Comp->ConsecutiveInactiveFinalizeFrames = 0;
			Comp->bHasObservedMoverActiveForSession = Comp->IsPairedMovementActiveForSession(SessionLow32);
			Comp->CacheMoverTimelineFrames(SessionLow32);
			Comp->ActivePartnerActor = Partner;
			Comp->ActiveSessionConfig = EffectiveConfig;
			Comp->PreloadSessionSceneAnimations();
			Comp->ReplicatedPairedSceneId = SceneId;
			Comp->ReplicatedPairedSessionId = SessionLow32;
			Comp->bReplicatedIsWallFinish = false;
			Comp->ReplicatedSessionConfig = EffectiveConfig;
			if (AActor* ParticipantActor = Comp->GetOwner())
			{
				ParticipantActor->ForceNetUpdate();
			}
		}
	}

	if (StartContextualAnimScene(InBindings))
	{
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::StartPairedContextualAnimScene started. Actor=%ls SceneId=%u SessionId=%llu Loop=%d HoldEnd=%d ActiveShot=%ls WallFinishShot=%ls",
			*GetNameSafe(OwnerActor), SceneId, PairedSessionId,
			EffectiveConfig.bLoopBaseScene ? 1 : 0,
			EffectiveConfig.bHoldEndPoseUntilMoverExit ? 1 : 0,
			*EffectiveConfig.ActiveCameraShot.ShotTag.ToString(),
			*EffectiveConfig.WallFinishCameraShot.ShotTag.ToString());
		return true;
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Comp->PopPairedCameraShot();
			Comp->bPairedSceneActive = false;
			Comp->bActiveSceneIsWallFinish = false;
			Comp->ActivePairedSessionId = 0;
			Comp->bHasObservedMoverActiveForSession = false;
			Comp->ActivePartnerActor.Reset();
			Comp->ActiveSessionConfig.Reset();
			Comp->ReleasePreloadedSessionSceneAnimations();
			Comp->ClearReplicatedPairedState();
		}
	}

	UE_LOGF(LogPairedSceneActor, Warning,
		"UPairedSceneActorComponent::StartPairedContextualAnimScene failed. Actor=%ls SceneId=%u SessionId=%llu",
		*GetNameSafe(OwnerActor), SceneId, PairedSessionId);
	return false;
}

bool UPairedSceneActorComponent::SwitchPairedContextualAnimScene(
	const FContextualAnimSceneBindings& InBindings,
	const uint64 PairedSessionId,
	const bool bLoopAnimation,
	const bool bIsWallFinish)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !InBindings.IsValid() || PairedSessionId == 0)
	{
		return false;
	}

	const uint8 NewSceneId = InBindings.GetID();
	const uint32 SessionLow32 = static_cast<uint32>(PairedSessionId);
	const bool bEffectiveLoop = bIsWallFinish ? false : bLoopAnimation;

	TArray<UPairedSceneActorComponent*, TInlineAllocator<4>> Participants;
	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Participants.AddUnique(Comp);
		}
	}
	for (const FContextualAnimSceneBinding& OldBinding : Bindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(OldBinding.GetSceneActorComponent()))
		{
			Participants.AddUnique(Comp);
		}
	}

	for (UPairedSceneActorComponent* Comp : Participants)
	{
		Comp->bIsSwitchingPairedScene = true;
		Comp->bPairedSceneActive = true;
		Comp->bActiveSceneLoops = bEffectiveLoop;
		Comp->bActiveSceneIsWallFinish = bIsWallFinish;
		Comp->ActivePairedSessionId = SessionLow32;
		Comp->ConsecutiveInactiveFinalizeFrames = 0;
		Comp->CacheMoverTimelineFrames(SessionLow32);
		if (Comp->IsPairedMovementActiveForSession(SessionLow32))
		{
			Comp->bHasObservedMoverActiveForSession = true;
		}
		Comp->ReplicatedPairedSceneId = NewSceneId;
		Comp->ReplicatedPairedSessionId = SessionLow32;
		Comp->bReplicatedIsWallFinish = bIsWallFinish;
		Comp->ReplicatedSessionConfig.bLoopBaseScene = bEffectiveLoop;
		if (AActor* ParticipantActor = Comp->GetOwner())
		{
			ParticipantActor->ForceNetUpdate();
		}
	}

	ON_SCOPE_EXIT
	{
		for (UPairedSceneActorComponent* Comp : Participants)
		{
			if (IsValid(Comp))
			{
				Comp->bIsSwitchingPairedScene = false;
			}
		}
	};

	if (StartContextualAnimScene(InBindings))
	{
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::SwitchPairedContextualAnimScene switched. Actor=%ls NewSceneId=%u Asset=%ls SessionId=%llu Loop=%d WallFinish=%d",
			*GetNameSafe(OwnerActor), NewSceneId, *GetNameSafe(InBindings.GetSceneAsset()), PairedSessionId, bEffectiveLoop ? 1 : 0, bIsWallFinish ? 1 : 0);
		return true;
	}

	UE_LOGF(LogPairedSceneActor, Warning,
		"UPairedSceneActorComponent::SwitchPairedContextualAnimScene failed. Actor=%ls NewSceneId=%u Asset=%ls SessionId=%llu",
		*GetNameSafe(OwnerActor), NewSceneId, *GetNameSafe(InBindings.GetSceneAsset()), PairedSessionId);
	return false;
}

void UPairedSceneActorComponent::ConfigurePairedSessionConfig(const FPairedSceneSessionConfig& InSessionConfig)
{
	ActiveSessionConfig = InSessionConfig;
}

void UPairedSceneActorComponent::ConfigureWallFinishCameraShotParams(
	const FGameplayTag ShotTag,
	const int32 PriorityOverride,
	const bool bApplyToFollower)
{
	ActiveSessionConfig.WallFinishCameraShot.ShotTag = ShotTag;
	ActiveSessionConfig.WallFinishCameraShot.PriorityOverride = PriorityOverride;
	ActiveSessionConfig.WallFinishCameraShot.bApplyToFollower = bApplyToFollower;
	ActiveSessionConfig.WallFinishCameraShot.bUseWallSideAsScalar = true;
}

FPairedSceneSessionConfig UPairedSceneActorComponent::ResolveEffectiveSessionConfig() const
{
	if (HasConfiguredSessionContent(ActiveSessionConfig))
	{
		return ActiveSessionConfig;
	}
	if (HasConfiguredSessionContent(ReplicatedSessionConfig))
	{
		return ReplicatedSessionConfig;
	}

	if (const FContextualAnimSceneBinding* PrimaryBinding = Bindings.GetPrimaryBinding())
	{
		if (const UPairedSceneActorComponent* PrimaryComp = Cast<UPairedSceneActorComponent>(PrimaryBinding->GetSceneActorComponent());
			PrimaryComp && PrimaryComp != this)
		{
			if (HasConfiguredSessionContent(PrimaryComp->ActiveSessionConfig))
			{
				return PrimaryComp->ActiveSessionConfig;
			}
			if (HasConfiguredSessionContent(PrimaryComp->ReplicatedSessionConfig))
			{
				return PrimaryComp->ReplicatedSessionConfig;
			}
		}
	}

	return ActiveSessionConfig;
}

bool UPairedSceneActorComponent::ResolveDesiredCameraShot(
	const EPairedMovementPhase Phase,
	const EPairedWallState WallState,
	FPairedCameraShotConfig& OutShotConfig,
	float& OutScalarParam) const
{
	const FPairedSceneSessionConfig EffectiveConfig = ResolveEffectiveSessionConfig();
	if (Phase == EPairedMovementPhase::WallFinish)
	{
		if (WallState == EPairedWallState::None || !EffectiveConfig.WallFinishCameraShot.IsValid())
		{
			return false;
		}
		OutShotConfig = EffectiveConfig.WallFinishCameraShot;
		OutScalarParam = OutShotConfig.bUseWallSideAsScalar
			? PairedMovementMath::GetCameraWallSideSign(WallState)
			: OutShotConfig.ScalarParam;
		return true;
	}

	if (!EffectiveConfig.ActiveCameraShot.IsValid())
	{
		return false;
	}

	OutShotConfig = EffectiveConfig.ActiveCameraShot;
	OutScalarParam = (OutShotConfig.bUseWallSideAsScalar && WallState != EPairedWallState::None)
		? PairedMovementMath::GetCameraWallSideSign(WallState)
		: OutShotConfig.ScalarParam;
	return true;
}

void UPairedSceneActorComponent::SyncPairedCameraShot(
	const bool bSessionActive,
	const EPairedMovementPhase Phase,
	const EPairedWallState WallState,
	AActor* LeaderActor,
	AActor* FollowerActor)
{
	if (!bSessionActive)
	{
		PopPairedCameraShot();
		return;
	}

	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		PopPairedCameraShot();
		return;
	}

	FPairedCameraShotConfig DesiredShot;
	float DesiredScalar = 0.0f;
	if (!ResolveDesiredCameraShot(Phase, WallState, DesiredShot, DesiredScalar))
	{
		PopPairedCameraShot();
		return;
	}

	AActor* EffectiveLeader = IsValid(LeaderActor) ? LeaderActor : OwnerActor;
	const bool bOwnerIsFollower = (OwnerActor != EffectiveLeader);
	if (bOwnerIsFollower && !DesiredShot.bApplyToFollower)
	{
		PopPairedCameraShot();
		return;
	}

	if (ActiveCameraShotHandle.IsValid()
		&& ActiveCameraShotTag == DesiredShot.ShotTag
		&& FMath::IsNearlyEqual(ActiveCameraShotScalar, DesiredScalar, 1e-3f))
	{
		return;
	}

	PopPairedCameraShot();

	UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
	if (!IsValid(CamComp))
	{
		return;
	}

	FCameraShotRequest ShotReq;
	ShotReq.ShotTag = DesiredShot.ShotTag;
	ShotReq.AnchorActor = EffectiveLeader;
	ShotReq.FocusTarget = IsValid(FollowerActor) ? FollowerActor : ResolvePairedPartnerActor();
	ShotReq.LayerOverride = ECameraShotLayer::Main;
	ShotReq.bOverrideLayer = true;
	ShotReq.PriorityOverride = DesiredShot.PriorityOverride;
	ShotReq.ScalarParam = DesiredScalar;
	ShotReq.bLocalOnly = true;
	ShotReq.SourceObject = this;

	ActiveCameraShotHandle = CamComp->PushCameraShot(ShotReq);
	if (ActiveCameraShotHandle.IsValid())
	{
		ActiveCameraStateComp = CamComp;
		ActiveCameraShotTag = DesiredShot.ShotTag;
		ActiveCameraShotScalar = DesiredScalar;
	}

	UE_LOGF(LogPairedSceneActor, Log,
		"UPairedSceneActorComponent::SyncPairedCameraShot pushed closeup. Owner=%ls Anchor=%ls Focus=%ls Shot=%ls Phase=%u WallState=%u Scalar=%.1f Handle=%d",
		*GetNameSafe(OwnerActor),
		*GetNameSafe(ShotReq.AnchorActor),
		*GetNameSafe(ShotReq.FocusTarget),
		*DesiredShot.ShotTag.ToString(),
		static_cast<uint32>(Phase),
		static_cast<uint32>(WallState),
		DesiredScalar,
		ActiveCameraShotHandle.HandleId);
}

void UPairedSceneActorComponent::SyncWallFinishCameraShot(
	const bool bShouldBeActive,
	const EPairedWallState WallState,
	AActor* LeaderActor,
	AActor* FollowerActor)
{
	SyncPairedCameraShot(bShouldBeActive, EPairedMovementPhase::WallFinish, WallState, LeaderActor, FollowerActor);
}

void UPairedSceneActorComponent::PopPairedCameraShot()
{
	if (ActiveCameraShotHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = ActiveCameraStateComp.Get())
		{
			CamComp->PopCameraShot(ActiveCameraShotHandle);
		}
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::PopPairedCameraShot popped closeup. Owner=%ls Shot=%ls Handle=%d",
			*GetNameSafe(GetOwner()),
			*ActiveCameraShotTag.ToString(),
			ActiveCameraShotHandle.HandleId);
		ActiveCameraShotHandle.Reset();
	}
	ActiveCameraStateComp.Reset();
	ActiveCameraShotTag = FGameplayTag();
	ActiveCameraShotScalar = 0.0f;
}

void UPairedSceneActorComponent::SyncCameraShotFromCurrentMoverState()
{
	AActor* OwnerActor = GetOwner();
	if (!bPairedSceneActive || !IsValid(OwnerActor))
	{
		return;
	}

	AActor* PrimaryActor = nullptr;
	if (const FContextualAnimSceneBinding* PrimaryBinding = Bindings.GetPrimaryBinding())
	{
		PrimaryActor = PrimaryBinding->GetActor();
	}
	AActor* PartnerActor = ResolvePairedPartnerActor();
	AActor* LeaderActor = IsValid(PrimaryActor) ? PrimaryActor : OwnerActor;
	AActor* FollowerActor = (LeaderActor == OwnerActor) ? PartnerActor : OwnerActor;

	EPairedMovementPhase CurrentPhase = bActiveSceneIsWallFinish ? EPairedMovementPhase::WallFinish : EPairedMovementPhase::Active;
	EPairedWallState CurrentWallState = EPairedWallState::None;

	const UMoverComponent* Mover = CachedMover.Get();
	if (!IsValid(Mover))
	{
		Mover = OwnerActor->FindComponentByClass<UMoverComponent>();
	}
	if (IsValid(Mover))
	{
		const FMoverTimeStep& LastTimeStep = Mover->GetLastTimeStep();
		if (const FPairedMovementSyncState* PairedState = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			PairedState && PairedState->IsActive(LastTimeStep))
		{
			CurrentPhase = PairedState->Phase;
			CurrentWallState = PairedState->WallState;
			LeaderActor = (PairedState->Role == EPairedMovementRole::Leader) ? OwnerActor : PartnerActor;
			FollowerActor = (PairedState->Role == EPairedMovementRole::Leader) ? PartnerActor : OwnerActor;
		}
	}

	SyncPairedCameraShot(/*bSessionActive=*/true, CurrentPhase, CurrentWallState, LeaderActor, FollowerActor);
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
		if (bPairedSceneActive && IsInActiveScene() && ReplicatedPairedSessionId == 0)
		{
			LeavePairedSceneLocallyForAllParticipants();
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

	const bool bIsSameSessionSwap = IsInActiveScene()
		&& ActivePairedSessionId != 0
		&& ActivePairedSessionId == ReplicatedPairedSessionId;

	FPairedSceneSessionConfig EffectiveConfig = HasConfiguredSessionContent(ReplicatedSessionConfig)
		? ReplicatedSessionConfig
		: ActiveSessionConfig;
	if (!IsValid(EffectiveConfig.BaseSceneAsset))
	{
		EffectiveConfig.BaseSceneAsset = const_cast<UContextualAnimSceneAsset*>(RepBindings.Bindings.GetSceneAsset());
	}

	TArray<UPairedSceneActorComponent*, TInlineAllocator<4>> Participants;
	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		if (UPairedSceneActorComponent* ParticipantComp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			AActor* Partner = nullptr;
			for (const FContextualAnimSceneBinding& Other : RepBindings.Bindings.GetBindings())
			{
				if (Other.GetActor() != Binding.GetActor() && IsValid(Other.GetActor()))
				{
					Partner = Other.GetActor();
					break;
				}
			}

			Participants.AddUnique(ParticipantComp);
			ParticipantComp->bPairedSceneActive = true;
			ParticipantComp->bActiveSceneLoops = bReplicatedIsWallFinish ? false : EffectiveConfig.bLoopBaseScene;
			ParticipantComp->bActiveSceneIsWallFinish = bReplicatedIsWallFinish;
			ParticipantComp->ActivePairedSessionId = ReplicatedPairedSessionId;
			if (!bIsSameSessionSwap)
			{
				ParticipantComp->ObservedSessionStartFrame = INDEX_NONE;
				ParticipantComp->ObservedSessionExpirationFrame = INDEX_NONE;
			}
			ParticipantComp->ConsecutiveInactiveFinalizeFrames = 0;
			ParticipantComp->bHasObservedMoverActiveForSession = true;
			ParticipantComp->CacheMoverTimelineFrames(ReplicatedPairedSessionId);
			if (IsValid(Partner))
			{
				ParticipantComp->ActivePartnerActor = Partner;
			}
			ParticipantComp->ActiveSessionConfig = EffectiveConfig;
			ParticipantComp->PreloadSessionSceneAnimations();
		}
	}

	if (HasWallSceneMapping())
	{
		const UMoverComponent* Mover = CachedMover.Get();
		if (!IsValid(Mover))
		{
			const AActor* OwnerActor = GetOwner();
			Mover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;
		}
		if (IsValid(Mover))
		{
			const FMoverTimeStep& LastTimeStep = Mover->GetLastTimeStep();
			const FPairedMovementSyncState* PairedState = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			if (PairedState
				&& PairedState->Role == EPairedMovementRole::Leader
				&& static_cast<uint32>(PairedState->SessionId) == ReplicatedPairedSessionId
				&& PairedState->IsActive(LastTimeStep))
			{
				if (UContextualAnimSceneAsset* ExpectedLocalAsset = ResolveSessionSceneAssetForState(PairedState->WallState, PairedState->Phase))
				{
					if (bIsSameSessionSwap
						&& Bindings.GetSceneAsset() == ExpectedLocalAsset
						&& bActiveSceneIsWallFinish == PairedState->IsInWallFinish())
					{
						UE_LOGF(LogPairedSceneActor, Log,
							"UPairedSceneActorComponent::TryPlayReplicatedPairedScene skipped redundant replicated swap. Actor=%ls SessionId=%u Frame=%d",
							*GetNameSafe(GetOwner()), ReplicatedPairedSessionId, LastTimeStep.ServerFrame);
						return;
					}

					if (ExpectedLocalAsset != RepBindings.Bindings.GetSceneAsset() || PairedState->IsInWallFinish() != bReplicatedIsWallFinish)
					{
						if (TrySwitchLocalPairedSceneOnClient(*ExpectedLocalAsset, PairedState->WallState, PairedState->Phase, LastTimeStep.ServerFrame))
						{
							return;
						}
					}
				}
			}
		}
	}

	for (UPairedSceneActorComponent* ParticipantComp : Participants)
	{
		ParticipantComp->bIsSwitchingPairedScene = bIsSameSessionSwap;
	}

	ON_SCOPE_EXIT
	{
		for (UPairedSceneActorComponent* ParticipantComp : Participants)
		{
			if (IsValid(ParticipantComp))
			{
				ParticipantComp->bIsSwitchingPairedScene = false;
			}
		}
	};

	UE_LOGF(LogPairedSceneActor, Log,
		"UPairedSceneActorComponent::TryPlayReplicatedPairedScene starting CAS on client. Actor=%ls SessionId=%u Swap=%d Asset=%ls StartFrame=%d ExpFrame=%d",
		*GetNameSafe(GetOwner()), ReplicatedPairedSessionId, bIsSameSessionSwap ? 1 : 0,
		*GetNameSafe(RepBindings.Bindings.GetSceneAsset()), ObservedSessionStartFrame, ObservedSessionExpirationFrame);

	Super::OnRep_Bindings();
}

bool UPairedSceneActorComponent::TrySwitchLocalPairedSceneOnClient(
	UContextualAnimSceneAsset& TargetSceneAsset,
	const EPairedWallState TargetWallState,
	const EPairedMovementPhase TargetPhase,
	const int32 TriggerFrame)
{
	AActor* LeaderActor = GetOwner();
	AActor* FollowerActor = ResolvePairedPartnerActor();
	if (!IsValid(LeaderActor) || LeaderActor->HasAuthority() || !IsValid(FollowerActor))
	{
		return false;
	}

	FContextualAnimSceneBindings LocalBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
			&TargetSceneAsset,
			FContextualAnimSceneBindingContext(LeaderActor),
			FContextualAnimSceneBindingContext(FollowerActor),
			LocalBindings)
		|| !LocalBindings.IsValid() || LocalBindings.Num() != 2)
	{
		UE_LOGF(LogPairedSceneActor, Warning,
			"UPairedSceneActorComponent::TrySwitchLocalPairedSceneOnClient failed to create local bindings. Actor=%ls Asset=%ls SessionId=%u",
			*GetNameSafe(LeaderActor), *GetNameSafe(&TargetSceneAsset), ActivePairedSessionId);
		return false;
	}

	const uint32 SessionId = (ActivePairedSessionId != 0) ? ActivePairedSessionId : ReplicatedPairedSessionId;
	const bool bIsSwap = IsInActiveScene();
	const bool bIsWallFinish = (TargetPhase == EPairedMovementPhase::WallFinish);
	const bool bTargetLoops = bIsWallFinish ? false : ResolveEffectiveSessionConfig().bLoopBaseScene;

	TArray<UPairedSceneActorComponent*, TInlineAllocator<4>> Participants;
	for (const FContextualAnimSceneBinding& Binding : LocalBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Participants.AddUnique(Comp);
		}
	}
	for (const FContextualAnimSceneBinding& OldBinding : Bindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(OldBinding.GetSceneActorComponent()))
		{
			Participants.AddUnique(Comp);
		}
	}

	for (UPairedSceneActorComponent* Comp : Participants)
	{
		Comp->bIsSwitchingPairedScene = bIsSwap;
		Comp->bPairedSceneActive = true;
		Comp->bActiveSceneLoops = bTargetLoops;
		Comp->bActiveSceneIsWallFinish = bIsWallFinish;
		Comp->ActivePairedSessionId = SessionId;
		Comp->ConsecutiveInactiveFinalizeFrames = 0;
		Comp->bHasObservedMoverActiveForSession = true;
		Comp->CacheMoverTimelineFrames(SessionId);
		if (Comp->ObservedSessionStartFrame == INDEX_NONE)
		{
			Comp->ObservedSessionStartFrame = ObservedSessionStartFrame;
		}
		if (Comp->ObservedSessionExpirationFrame == INDEX_NONE)
		{
			Comp->ObservedSessionExpirationFrame = ObservedSessionExpirationFrame;
		}
	}

	ON_SCOPE_EXIT
	{
		for (UPairedSceneActorComponent* Comp : Participants)
		{
			if (IsValid(Comp))
			{
				Comp->bIsSwitchingPairedScene = false;
			}
		}
	};

	const TArray<FContextualAnimWarpPoint> EmptyWarpPoints;
	const TArray<FContextualAnimWarpTarget> EmptyExternalWarpTargets;
	JoinScene(LocalBindings, EmptyWarpPoints, EmptyExternalWarpTargets, 0.0f);
	for (const FContextualAnimSceneBinding& Binding : LocalBindings.GetBindings())
	{
		if (Binding.GetActor() != LeaderActor)
		{
			if (UPairedSceneActorComponent* OtherComp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
			{
				OtherComp->JoinScene(LocalBindings, EmptyWarpPoints, EmptyExternalWarpTargets, 0.0f);
			}
		}
	}

	UE_LOGF(LogPairedSceneActor, Log,
		"UPairedSceneActorComponent::TrySwitchLocalPairedSceneOnClient switched CAS locally. Actor=%ls Role=%ls SessionId=%u Frame=%d WallState=%u Phase=%u Asset=%ls",
		*GetNameSafe(LeaderActor),
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), LeaderActor->GetLocalRole()),
		SessionId,
		TriggerFrame,
		static_cast<uint32>(TargetWallState),
		static_cast<uint32>(TargetPhase),
		*GetNameSafe(&TargetSceneAsset));
	return true;
}

void UPairedSceneActorComponent::LeavePairedSceneLocallyForAllParticipants()
{
	TArray<UPairedSceneActorComponent*, TInlineAllocator<4>> Others;
	for (const FContextualAnimSceneBinding& Binding : Bindings.GetBindings())
	{
		if (Binding.GetActor() != GetOwner())
		{
			if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
			{
				Others.AddUnique(Comp);
			}
		}
	}
	if (AActor* Partner = ActivePartnerActor.Get(); IsValid(Partner) && Partner != GetOwner())
	{
		if (UPairedSceneActorComponent* Comp = Partner->FindComponentByClass<UPairedSceneActorComponent>())
		{
			Others.AddUnique(Comp);
		}
	}

	for (UPairedSceneActorComponent* OtherComp : Others)
	{
		if (IsValid(OtherComp) && OtherComp->IsInActiveScene())
		{
			OtherComp->LeaveScene();
		}
	}
	if (IsInActiveScene())
	{
		LeaveScene();
	}
}

AActor* UPairedSceneActorComponent::ResolvePairedPartnerActor() const
{
	if (AActor* CachedPartner = ActivePartnerActor.Get(); IsValid(CachedPartner) && CachedPartner != GetOwner())
	{
		return CachedPartner;
	}

	for (const FContextualAnimSceneBinding& Binding : Bindings.GetBindings())
	{
		if (AActor* Actor = Binding.GetActor(); IsValid(Actor) && Actor != GetOwner())
		{
			return Actor;
		}
	}

	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		if (AActor* Actor = Binding.GetActor(); IsValid(Actor) && Actor != GetOwner())
		{
			return Actor;
		}
	}

	return nullptr;
}

UContextualAnimSceneAsset* UPairedSceneActorComponent::ResolveSessionSceneAssetForState(
	const EPairedWallState WallState,
	const EPairedMovementPhase Phase) const
{
	const FPairedSceneSessionConfig Config = ResolveEffectiveSessionConfig();
	UContextualAnimSceneAsset* BaseAsset = IsValid(Config.BaseSceneAsset)
		? Config.BaseSceneAsset.Get()
		: const_cast<UContextualAnimSceneAsset*>(Bindings.GetSceneAsset());
	return ResolvePairedSceneAssetForState(
		WallState,
		Phase,
		BaseAsset,
		Config.LeftWallSceneAsset,
		Config.RightWallSceneAsset,
		Config.LeftWallFinishSceneAsset,
		Config.RightWallFinishSceneAsset);
}

bool UPairedSceneActorComponent::HasWallSceneMapping() const
{
	return ActiveSessionConfig.HasWallSceneMapping() || ReplicatedSessionConfig.HasWallSceneMapping();
}

void UPairedSceneActorComponent::PreloadSessionSceneAnimations()
{
	TArray<FSoftObjectPath> AnimPaths;
	CollectSceneSoftAnimPaths(ActiveSessionConfig.BaseSceneAsset, AnimPaths);
	CollectSceneSoftAnimPaths(ActiveSessionConfig.LeftWallSceneAsset, AnimPaths);
	CollectSceneSoftAnimPaths(ActiveSessionConfig.RightWallSceneAsset, AnimPaths);
	CollectSceneSoftAnimPaths(ActiveSessionConfig.LeftWallFinishSceneAsset, AnimPaths);
	CollectSceneSoftAnimPaths(ActiveSessionConfig.RightWallFinishSceneAsset, AnimPaths);
	if (AnimPaths.IsEmpty())
	{
		return;
	}

	SessionScenePreloadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AnimPaths,
		FStreamableDelegate(),
		FStreamableManager::AsyncLoadHighPriority);
}

void UPairedSceneActorComponent::ReleasePreloadedSessionSceneAnimations()
{
	SessionScenePreloadHandle.Reset();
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
		if (PairedState->ExpirationServerFrame != INDEX_NONE
			&& (ObservedSessionExpirationFrame == INDEX_NONE || PairedState->ExpirationServerFrame > ObservedSessionExpirationFrame))
		{
			ObservedSessionExpirationFrame = PairedState->ExpirationServerFrame;
		}

		AActor* OwnerActor = GetOwner();
		AActor* PartnerActor = ResolvePairedPartnerActor();
		AActor* LeaderActor = (PairedState->Role == EPairedMovementRole::Leader) ? OwnerActor : PartnerActor;
		AActor* FollowerActor = (PairedState->Role == EPairedMovementRole::Leader) ? PartnerActor : OwnerActor;
		SyncPairedCameraShot(/*bSessionActive=*/true, PairedState->Phase, PairedState->WallState, LeaderActor, FollowerActor);

		if (IsValid(OwnerActor)
			&& !OwnerActor->HasAuthority()
			&& PairedState->Role == EPairedMovementRole::Leader
			&& HasWallSceneMapping())
		{
			UContextualAnimSceneAsset* DesiredAsset = ResolveSessionSceneAssetForState(PairedState->WallState, PairedState->Phase);
			if (IsValid(DesiredAsset) && (DesiredAsset != Bindings.GetSceneAsset() || PairedState->IsInWallFinish() != bActiveSceneIsWallFinish))
			{
				TrySwitchLocalPairedSceneOnClient(*DesiredAsset, PairedState->WallState, PairedState->Phase, LastTimeStep.ServerFrame);
			}
		}
		return;
	}

	const bool bConfirmedEndEffect = (PairedState != nullptr && static_cast<uint32>(PairedState->LastEndedSessionId) == SessionId);
	if (!bHasObservedMoverActiveForSession && !bConfirmedEndEffect)
	{
		return;
	}

	if (!bConfirmedEndEffect && ObservedSessionStartFrame != INDEX_NONE && LastTimeStep.ServerFrame != INDEX_NONE && LastTimeStep.ServerFrame <= ObservedSessionStartFrame)
	{
		return;
	}

	const AActor* OwnerActor = GetOwner();
	if (IsValid(OwnerActor) && !OwnerActor->HasAuthority())
	{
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
					"UPairedSceneActorComponent::OnMoverPostFinalize ignoring transient inactive frame. Actor=%ls Role=%ls SessionId=%u Frame=%d ExpFrame=%d LastEnded=%llu Mode=%ls",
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
	const FPairedSceneSessionConfig EffectiveConfig = ResolveEffectiveSessionConfig();
	if (!HasConfiguredSessionContent(ActiveSessionConfig) && HasConfiguredSessionContent(EffectiveConfig))
	{
		ActiveSessionConfig = EffectiveConfig;
	}

	if (!bIsSwitchingPairedScene && (!GetOwner() || !GetOwner()->HasAuthority()))
	{
		const bool bRepWallFinish = PrimaryPairedComp ? PrimaryPairedComp->bReplicatedIsWallFinish : bReplicatedIsWallFinish;
		bActiveSceneIsWallFinish = bActiveSceneIsWallFinish || bRepWallFinish;
		bActiveSceneLoops = bActiveSceneIsWallFinish ? false : EffectiveConfig.bLoopBaseScene;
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

	// 起播首帧立即同步当前阶段的导演特写镜头，确保 CAS 与特写同帧切入。
	SyncCameraShotFromCurrentMoverState();

	if (!OwnerAnimInstance.IsValid())
	{
		return;
	}

	USkeletalMeshComponent* OwnerSkelMesh = OwnerAnimInstance->GetSkelMeshComponent();
	CaptureBaseMeshTransformIfNeeded(OwnerSkelMesh);
	ApplyPairedLegIKSuppression(OwnerSkelMesh);

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	UAnimSequenceBase* Animation = (Binding && Binding->IsAnimationLoaded()) ? Binding->GetAnimation() : nullptr;
	UAnimMontage* AnimMontage = Cast<UAnimMontage>(Animation);
	if (!AnimMontage)
	{
		return;
	}

	if (FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(AnimMontage))
	{
		MontageInstance->MontageSync_StopFollowing();
		MontageInstance->MontageSync_StopLeading();
		MontageInstance->PushDisableRootMotion();
		MontageInstance->SetWeight(1.0f);
		OwnerAnimInstance->Montage_SetPlayRate(AnimMontage, 1.0f);

		const bool bHoldEndPose = bActiveSceneIsWallFinish || (!bActiveSceneLoops && EffectiveConfig.bHoldEndPoseUntilMoverExit);
		if (bHoldEndPose)
		{
			MontageInstance->bEnableAutoBlendOut = false;
		}
		else if (bActiveSceneLoops)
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
	if (bIsSwitchingPairedScene)
	{
		return false;
	}

	const bool bShouldGateExitOnMover = bActiveSceneLoops
		|| bActiveSceneIsWallFinish
		|| ResolveEffectiveSessionConfig().bHoldEndPoseUntilMoverExit;
	if (bPairedSceneActive && bShouldGateExitOnMover && ActivePairedSessionId != 0 && IsPairedMovementActiveForSession(ActivePairedSessionId))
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
	ConfigureActiveMontageForPairedMovement();
}

void UPairedSceneActorComponent::OnTickPose(USkinnedMeshComponent* SkinnedMeshComponent, const float DeltaTime, const bool bNeedsValidRootMotion)
{
	Super::OnTickPose(SkinnedMeshComponent, DeltaTime, bNeedsValidRootMotion);

	if (bPairedSceneActive)
	{
		ApplyPairedLegIKSuppression(SkinnedMeshComponent);
		if (bActiveSceneLoops && !bActiveSceneIsWallFinish)
		{
			MaintainLoopingMontage();
		}
	}
}

void UPairedSceneActorComponent::OnPreLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	if (bIsSwitchingPairedScene && OwnerAnimInstance.IsValid())
	{
		if (const UAnimMontage* ActiveMontage = OwnerAnimInstance->GetCurrentActiveMontage())
		{
			OwnerAnimInstance->Montage_Stop(PairedSceneFastSwapBlendOutSeconds, ActiveMontage);
		}
	}

	Super::OnPreLeaveScene(Binding);
}

void UPairedSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	if (bIsSwitchingPairedScene)
	{
		Super::OnLeaveScene(Binding);
		return;
	}

	const uint8 LeavingSceneId = Bindings.GetID();
	const bool bWasPaired = bPairedSceneActive || (ReplicatedPairedSceneId != 0 && LeavingSceneId == ReplicatedPairedSceneId);

	PopPairedCameraShot();
	bPairedSceneActive = false;
	bActiveSceneIsWallFinish = false;
	ActivePairedSessionId = 0;
	ObservedSessionStartFrame = INDEX_NONE;
	ObservedSessionExpirationFrame = INDEX_NONE;
	ConsecutiveInactiveFinalizeFrames = 0;
	bHasObservedMoverActiveForSession = false;
	ActivePartnerActor.Reset();
	ActiveSessionConfig.Reset();
	ReleasePreloadedSessionSceneAnimations();
	if (bHasCapturedBaseMeshTransform && CurrentVisualTiltQuat.AngularDistance(FQuat::Identity) <= 0.00174533f)
	{
		RestoreBaseMeshTransformImmediate();
	}
	if (bWasPaired && OwnerAnimInstance.IsValid())
	{
		if (const UAnimMontage* LeavingMontage = Binding.IsAnimationLoaded() ? Cast<UAnimMontage>(Binding.GetAnimation()) : nullptr)
		{
			OwnerAnimInstance->Montage_Stop(PairedSceneFastBlendOutSeconds, LeavingMontage);
		}
	}

	if (AActor* OwnerActor = GetOwner(); OwnerActor && OwnerActor->HasAuthority())
	{
		if (ReplicatedPairedSceneId == LeavingSceneId || ReplicatedPairedSceneId == 0)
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
	bReplicatedIsWallFinish = false;
	ReplicatedSessionConfig.Reset();
}
