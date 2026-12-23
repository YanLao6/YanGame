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
#include "PairedMovement/PairedMovementTypes.h"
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
	if (!SelfPaired || !SelfPaired->IsActive(SelfTimeStep))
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

	constexpr float SettleAngleRadians = 0.00174533f; // ~0.1 度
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
	PopWallFinishCameraShot();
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

	PopWallFinishCameraShot();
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
	ActiveBaseSceneAsset.Reset();
	ActiveLeftWallSceneAsset.Reset();
	ActiveRightWallSceneAsset.Reset();
	ActiveLeftWallFinishSceneAsset.Reset();
	ActiveRightWallFinishSceneAsset.Reset();
	ActiveWallFinishCameraShotTag = FGameplayTag();
	ReleasePreloadedWallSceneAnimations();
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
	DOREPLIFETIME(UPairedSceneActorComponent, bReplicatedLoopAnimation);
	DOREPLIFETIME(UPairedSceneActorComponent, bReplicatedIsWallFinish);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedBaseSceneAsset);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedLeftWallSceneAsset);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedRightWallSceneAsset);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedLeftWallFinishSceneAsset);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedRightWallFinishSceneAsset);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedWallFinishCameraShotTag);
	DOREPLIFETIME(UPairedSceneActorComponent, ReplicatedWallFinishCameraShotPriority);
	DOREPLIFETIME(UPairedSceneActorComponent, bReplicatedApplyWallFinishCameraToFollower);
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
	const bool bLoopAnimation,
	UContextualAnimSceneAsset* InLeftWallSceneAsset,
	UContextualAnimSceneAsset* InRightWallSceneAsset,
	UContextualAnimSceneAsset* InLeftWallFinishSceneAsset,
	UContextualAnimSceneAsset* InRightWallFinishSceneAsset,
	const FGameplayTag InWallFinishCameraShotTag,
	const int32 InWallFinishCameraShotPriority,
	const bool bInApplyWallFinishCameraToFollower)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !InBindings.IsValid() || PairedSessionId == 0)
	{
		return false;
	}

	const uint8 SceneId = InBindings.GetID();
	const uint32 SessionLow32 = static_cast<uint32>(PairedSessionId);
	UContextualAnimSceneAsset* BaseSceneAsset = const_cast<UContextualAnimSceneAsset*>(InBindings.GetSceneAsset());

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

			Comp->PopWallFinishCameraShot();
			Comp->bPairedSceneActive = true;
			Comp->bActiveSceneLoops = bLoopAnimation;
			Comp->bActiveSceneIsWallFinish = false;
			Comp->ActivePairedSessionId = SessionLow32;
			Comp->ObservedSessionStartFrame = INDEX_NONE;
			Comp->ObservedSessionExpirationFrame = INDEX_NONE;
			Comp->ConsecutiveInactiveFinalizeFrames = 0;
			Comp->bHasObservedMoverActiveForSession = Comp->IsPairedMovementActiveForSession(SessionLow32);
			Comp->CacheMoverTimelineFrames(SessionLow32);
			Comp->ActivePartnerActor = Partner;
			Comp->ActiveBaseSceneAsset = BaseSceneAsset;
			Comp->ActiveLeftWallSceneAsset = InLeftWallSceneAsset;
			Comp->ActiveRightWallSceneAsset = InRightWallSceneAsset;
			Comp->ActiveLeftWallFinishSceneAsset = InLeftWallFinishSceneAsset;
			Comp->ActiveRightWallFinishSceneAsset = InRightWallFinishSceneAsset;
			Comp->ConfigureWallFinishCameraShotParams(InWallFinishCameraShotTag, InWallFinishCameraShotPriority, bInApplyWallFinishCameraToFollower);
			Comp->PreloadWallSceneAnimations();
			Comp->ReplicatedPairedSceneId = SceneId;
			Comp->ReplicatedPairedSessionId = SessionLow32;
			Comp->bReplicatedLoopAnimation = bLoopAnimation;
			Comp->bReplicatedIsWallFinish = false;
			Comp->ReplicatedBaseSceneAsset = BaseSceneAsset;
			Comp->ReplicatedLeftWallSceneAsset = InLeftWallSceneAsset;
			Comp->ReplicatedRightWallSceneAsset = InRightWallSceneAsset;
			Comp->ReplicatedLeftWallFinishSceneAsset = InLeftWallFinishSceneAsset;
			Comp->ReplicatedRightWallFinishSceneAsset = InRightWallFinishSceneAsset;
			Comp->ReplicatedWallFinishCameraShotTag = InWallFinishCameraShotTag;
			Comp->ReplicatedWallFinishCameraShotPriority = InWallFinishCameraShotPriority;
			Comp->bReplicatedApplyWallFinishCameraToFollower = bInApplyWallFinishCameraToFollower;
			if (AActor* ParticipantActor = Comp->GetOwner())
			{
				ParticipantActor->ForceNetUpdate();
			}
		}
	}

	if (StartContextualAnimScene(InBindings))
	{
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::StartPairedContextualAnimScene started. Actor=%ls SceneId=%u SessionId=%llu Loop=%d LeftWall=%ls RightWall=%ls LeftFinish=%ls RightFinish=%ls Shot=%ls",
			*GetNameSafe(OwnerActor), SceneId, PairedSessionId, bLoopAnimation ? 1 : 0,
			*GetNameSafe(InLeftWallSceneAsset), *GetNameSafe(InRightWallSceneAsset),
			*GetNameSafe(InLeftWallFinishSceneAsset), *GetNameSafe(InRightWallFinishSceneAsset),
			*InWallFinishCameraShotTag.ToString());
		return true;
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (UPairedSceneActorComponent* Comp = Cast<UPairedSceneActorComponent>(Binding.GetSceneActorComponent()))
		{
			Comp->PopWallFinishCameraShot();
			Comp->bPairedSceneActive = false;
			Comp->bActiveSceneIsWallFinish = false;
			Comp->ActivePairedSessionId = 0;
			Comp->bHasObservedMoverActiveForSession = false;
			Comp->ActivePartnerActor.Reset();
			Comp->ActiveBaseSceneAsset.Reset();
			Comp->ActiveLeftWallSceneAsset.Reset();
			Comp->ActiveRightWallSceneAsset.Reset();
			Comp->ActiveLeftWallFinishSceneAsset.Reset();
			Comp->ActiveRightWallFinishSceneAsset.Reset();
			Comp->ActiveWallFinishCameraShotTag = FGameplayTag();
			Comp->ReleasePreloadedWallSceneAnimations();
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
		Comp->bReplicatedLoopAnimation = bEffectiveLoop;
		Comp->bReplicatedIsWallFinish = bIsWallFinish;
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

void UPairedSceneActorComponent::ConfigureWallFinishCameraShotParams(
	const FGameplayTag ShotTag,
	const int32 PriorityOverride,
	const bool bApplyToFollower)
{
	ActiveWallFinishCameraShotTag = ShotTag;
	ActiveWallFinishCameraShotPriority = PriorityOverride;
	bActiveApplyWallFinishCameraToFollower = bApplyToFollower;
}

void UPairedSceneActorComponent::SyncWallFinishCameraShot(
	const bool bShouldBeActive,
	const EPairedWallState WallState,
	AActor* LeaderActor,
	AActor* FollowerActor)
{
	if (!bShouldBeActive || WallState == EPairedWallState::None)
	{
		PopWallFinishCameraShot();
		return;
	}

	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		PopWallFinishCameraShot();
		return;
	}

	const UPairedSceneActorComponent* PrimaryPairedComp = nullptr;
	if (const FContextualAnimSceneBinding* PrimaryBinding = Bindings.GetPrimaryBinding())
	{
		PrimaryPairedComp = Cast<UPairedSceneActorComponent>(PrimaryBinding->GetSceneActorComponent());
	}

	FGameplayTag EffectiveShotTag = ActiveWallFinishCameraShotTag.IsValid()
		? ActiveWallFinishCameraShotTag
		: ReplicatedWallFinishCameraShotTag;
	int32 EffectivePriority = ActiveWallFinishCameraShotTag.IsValid()
		? ActiveWallFinishCameraShotPriority
		: ReplicatedWallFinishCameraShotPriority;
	bool bEffectiveApplyToFollower = ActiveWallFinishCameraShotTag.IsValid()
		? bActiveApplyWallFinishCameraToFollower
		: bReplicatedApplyWallFinishCameraToFollower;

	if (!EffectiveShotTag.IsValid() && PrimaryPairedComp && PrimaryPairedComp != this)
	{
		EffectiveShotTag = PrimaryPairedComp->ActiveWallFinishCameraShotTag.IsValid()
			? PrimaryPairedComp->ActiveWallFinishCameraShotTag
			: PrimaryPairedComp->ReplicatedWallFinishCameraShotTag;
		EffectivePriority = PrimaryPairedComp->ActiveWallFinishCameraShotTag.IsValid()
			? PrimaryPairedComp->ActiveWallFinishCameraShotPriority
			: PrimaryPairedComp->ReplicatedWallFinishCameraShotPriority;
		bEffectiveApplyToFollower = PrimaryPairedComp->ActiveWallFinishCameraShotTag.IsValid()
			? PrimaryPairedComp->bActiveApplyWallFinishCameraToFollower
			: PrimaryPairedComp->bReplicatedApplyWallFinishCameraToFollower;
	}

	if (!EffectiveShotTag.IsValid())
	{
		PopWallFinishCameraShot();
		return;
	}

	AActor* EffectiveLeader = IsValid(LeaderActor) ? LeaderActor : OwnerActor;
	const bool bOwnerIsFollower = (OwnerActor != EffectiveLeader);
	if (bOwnerIsFollower && !bEffectiveApplyToFollower)
	{
		PopWallFinishCameraShot();
		return;
	}

	if (ActiveWallFinishCameraHandle.IsValid() && ActiveWallFinishCameraWallState == WallState)
	{
		return;
	}

	PopWallFinishCameraShot();

	UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
	if (!IsValid(CamComp))
	{
		return;
	}

	FCameraShotRequest ShotReq;
	ShotReq.ShotTag = EffectiveShotTag;
	ShotReq.AnchorActor = EffectiveLeader;
	ShotReq.FocusTarget = IsValid(FollowerActor) ? FollowerActor : ResolvePairedPartnerActor();
	ShotReq.LayerOverride = ECameraShotLayer::Main;
	ShotReq.bOverrideLayer = true;
	ShotReq.PriorityOverride = EffectivePriority;
	ShotReq.ScalarParam = PairedMovementMath::GetCameraWallSideSign(WallState);
	ShotReq.bLocalOnly = true;
	ShotReq.SourceObject = this;

	ActiveWallFinishCameraHandle = CamComp->PushCameraShot(ShotReq);
	ActiveWallFinishCameraComp = ActiveWallFinishCameraHandle.IsValid() ? CamComp : nullptr;
	ActiveWallFinishCameraWallState = ActiveWallFinishCameraHandle.IsValid() ? WallState : EPairedWallState::None;

	UE_LOGF(LogPairedSceneActor, Log,
		"UPairedSceneActorComponent::SyncWallFinishCameraShot pushed closeup. Owner=%ls Anchor=%ls Focus=%ls Shot=%ls WallState=%u Scalar=%.1f Handle=%d",
		*GetNameSafe(OwnerActor),
		*GetNameSafe(ShotReq.AnchorActor),
		*GetNameSafe(ShotReq.FocusTarget),
		*EffectiveShotTag.ToString(),
		static_cast<uint32>(WallState),
		ShotReq.ScalarParam,
		ActiveWallFinishCameraHandle.HandleId);
}

void UPairedSceneActorComponent::PopWallFinishCameraShot()
{
	if (ActiveWallFinishCameraHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = ActiveWallFinishCameraComp.Get())
		{
			CamComp->PopCameraShot(ActiveWallFinishCameraHandle);
		}
		UE_LOGF(LogPairedSceneActor, Log,
			"UPairedSceneActorComponent::PopWallFinishCameraShot popped closeup. Owner=%ls Handle=%d",
			*GetNameSafe(GetOwner()),
			ActiveWallFinishCameraHandle.HandleId);
		ActiveWallFinishCameraHandle.Reset();
	}
	ActiveWallFinishCameraComp.Reset();
	ActiveWallFinishCameraWallState = EPairedWallState::None;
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
		// 若客户端曾本地热切导致 Bindings.ID 与服务端不同步，服务端重置 RepBindings 与 SessionId 时兜底确保全员干净离场。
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

	const bool bIsSameSessionSwap = IsInActiveScene()
		&& ActivePairedSessionId != 0
		&& ActivePairedSessionId == ReplicatedPairedSessionId;

	UContextualAnimSceneAsset* EffectiveBaseAsset = IsValid(ReplicatedBaseSceneAsset)
		? ReplicatedBaseSceneAsset.Get()
		: (ActiveBaseSceneAsset.IsValid() ? ActiveBaseSceneAsset.Get() : const_cast<UContextualAnimSceneAsset*>(RepBindings.Bindings.GetSceneAsset()));
	UContextualAnimSceneAsset* EffectiveLeftWallAsset = IsValid(ReplicatedLeftWallSceneAsset)
		? ReplicatedLeftWallSceneAsset.Get()
		: ActiveLeftWallSceneAsset.Get();
	UContextualAnimSceneAsset* EffectiveRightWallAsset = IsValid(ReplicatedRightWallSceneAsset)
		? ReplicatedRightWallSceneAsset.Get()
		: ActiveRightWallSceneAsset.Get();
	UContextualAnimSceneAsset* EffectiveLeftWallFinishAsset = IsValid(ReplicatedLeftWallFinishSceneAsset)
		? ReplicatedLeftWallFinishSceneAsset.Get()
		: ActiveLeftWallFinishSceneAsset.Get();
	UContextualAnimSceneAsset* EffectiveRightWallFinishAsset = IsValid(ReplicatedRightWallFinishSceneAsset)
		? ReplicatedRightWallFinishSceneAsset.Get()
		: ActiveRightWallFinishSceneAsset.Get();
	const FGameplayTag EffectiveCameraShotTag = ReplicatedWallFinishCameraShotTag.IsValid()
		? ReplicatedWallFinishCameraShotTag
		: ActiveWallFinishCameraShotTag;
	const int32 EffectiveCameraPriority = ReplicatedWallFinishCameraShotTag.IsValid()
		? ReplicatedWallFinishCameraShotPriority
		: ActiveWallFinishCameraShotPriority;
	const bool bEffectiveApplyCameraToFollower = ReplicatedWallFinishCameraShotTag.IsValid()
		? bReplicatedApplyWallFinishCameraToFollower
		: bActiveApplyWallFinishCameraToFollower;

	TArray<UPairedSceneActorComponent*, TInlineAllocator<4>> Participants;
	// 将主导方的会话门控元数据、贴墙/终结 CAS 资产表及特写镜头配置同步预写入所有参与方组件，避免 Follower 通道乱序或漏配蒙太奇。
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
			ParticipantComp->bActiveSceneLoops = bReplicatedIsWallFinish ? false : bReplicatedLoopAnimation;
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
			ParticipantComp->ActiveBaseSceneAsset = EffectiveBaseAsset;
			ParticipantComp->ActiveLeftWallSceneAsset = EffectiveLeftWallAsset;
			ParticipantComp->ActiveRightWallSceneAsset = EffectiveRightWallAsset;
			ParticipantComp->ActiveLeftWallFinishSceneAsset = EffectiveLeftWallFinishAsset;
			ParticipantComp->ActiveRightWallFinishSceneAsset = EffectiveRightWallFinishAsset;
			ParticipantComp->ConfigureWallFinishCameraShotParams(EffectiveCameraShotTag, EffectiveCameraPriority, bEffectiveApplyCameraToFollower);
			ParticipantComp->PreloadWallSceneAnimations();
		}
	}

	// 若客户端已具备贴墙/终结 CAS 映射表，以本地权威对账后的 ChaosMover (WallState, Phase) 为准：
	// 1) 同会话热切中若客户端已提前零延迟切到对应资产与阶段，直接跳过冗余重播（避免 350ms 后动画重头跳变或被过期包回退）；
	// 2) 若本地物理已领先于 RepBindings（如已贴墙或已进终结），直接切至本地当前状态对应资产。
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
							"UPairedSceneActorComponent::TryPlayReplicatedPairedScene skipped redundant replicated swap (already synced locally). Actor=%ls SessionId=%u Frame=%d WallState=%u Phase=%u CurrentAsset=%ls RepAsset=%ls",
							*GetNameSafe(GetOwner()), ReplicatedPairedSessionId, LastTimeStep.ServerFrame,
							static_cast<uint32>(PairedState->WallState),
							static_cast<uint32>(PairedState->Phase),
							*GetNameSafe(Bindings.GetSceneAsset()), *GetNameSafe(RepBindings.Bindings.GetSceneAsset()));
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
	const bool bTargetLoops = bIsWallFinish ? false : bReplicatedLoopAnimation;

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
	UContextualAnimSceneAsset* BaseAsset = ActiveBaseSceneAsset.IsValid()
		? ActiveBaseSceneAsset.Get()
		: (IsValid(ReplicatedBaseSceneAsset) ? ReplicatedBaseSceneAsset.Get() : const_cast<UContextualAnimSceneAsset*>(Bindings.GetSceneAsset()));
	UContextualAnimSceneAsset* LeftAsset = ActiveLeftWallSceneAsset.IsValid()
		? ActiveLeftWallSceneAsset.Get()
		: ReplicatedLeftWallSceneAsset.Get();
	UContextualAnimSceneAsset* RightAsset = ActiveRightWallSceneAsset.IsValid()
		? ActiveRightWallSceneAsset.Get()
		: ReplicatedRightWallSceneAsset.Get();
	UContextualAnimSceneAsset* LeftFinishAsset = ActiveLeftWallFinishSceneAsset.IsValid()
		? ActiveLeftWallFinishSceneAsset.Get()
		: ReplicatedLeftWallFinishSceneAsset.Get();
	UContextualAnimSceneAsset* RightFinishAsset = ActiveRightWallFinishSceneAsset.IsValid()
		? ActiveRightWallFinishSceneAsset.Get()
		: ReplicatedRightWallFinishSceneAsset.Get();
	return ResolvePairedSceneAssetForState(WallState, Phase, BaseAsset, LeftAsset, RightAsset, LeftFinishAsset, RightFinishAsset);
}

bool UPairedSceneActorComponent::HasWallSceneMapping() const
{
	return ActiveLeftWallSceneAsset.IsValid()
		|| ActiveRightWallSceneAsset.IsValid()
		|| ActiveLeftWallFinishSceneAsset.IsValid()
		|| ActiveRightWallFinishSceneAsset.IsValid()
		|| IsValid(ReplicatedLeftWallSceneAsset)
		|| IsValid(ReplicatedRightWallSceneAsset)
		|| IsValid(ReplicatedLeftWallFinishSceneAsset)
		|| IsValid(ReplicatedRightWallFinishSceneAsset);
}

void UPairedSceneActorComponent::PreloadWallSceneAnimations()
{
	TArray<FSoftObjectPath> AnimPaths;
	CollectSceneSoftAnimPaths(ActiveBaseSceneAsset.Get(), AnimPaths);
	CollectSceneSoftAnimPaths(ActiveLeftWallSceneAsset.Get(), AnimPaths);
	CollectSceneSoftAnimPaths(ActiveRightWallSceneAsset.Get(), AnimPaths);
	CollectSceneSoftAnimPaths(ActiveLeftWallFinishSceneAsset.Get(), AnimPaths);
	CollectSceneSoftAnimPaths(ActiveRightWallFinishSceneAsset.Get(), AnimPaths);
	if (AnimPaths.IsEmpty())
	{
		return;
	}

	WallScenePreloadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AnimPaths,
		FStreamableDelegate(),
		FStreamableManager::AsyncLoadHighPriority);
}

void UPairedSceneActorComponent::ReleasePreloadedWallSceneAnimations()
{
	WallScenePreloadHandle.Reset();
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
		SyncWallFinishCameraShot(PairedState->IsInWallFinish(), PairedState->WallState, LeaderActor, FollowerActor);

		// 客户端在 Leader 本地 ChaosMover 完成撞墙/离墙/进入终结物理帧的同一渲染帧立刻本地热切 CAS，
		// 无需等待服务端物理追帧与 RepBindings 往返（消除 ~350ms 延迟）；若后续发生物理回滚，本回调会自动切回匹配态。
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

	// 若因瞬时回滚退回到 StartServerFrame 或仍在起播帧上，不误判为会话正常结束。
	if (!bConfirmedEndEffect && ObservedSessionStartFrame != INDEX_NONE && LastTimeStep.ServerFrame != INDEX_NONE && LastTimeStep.ServerFrame <= ObservedSessionStartFrame)
	{
		return;
	}

	// 客户端在本地 ChaosMover 退出匹配会话的同一帧立即离开 CAS 场景（不等服务端 RepTransitionSingleActorData 晚到），
	// 但必须确认本次退出是显式 EndEffect（LastEndedSessionId 匹配）或到达确定性到期帧（ExpirationServerFrame），
	// 防止物理回滚/closest-state 错帧造成的 1 帧瞬态失活误杀正在进行中的 CAS 动画。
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
	if (!bIsSwitchingPairedScene && (!GetOwner() || !GetOwner()->HasAuthority()))
	{
		const bool bRepWallFinish = PrimaryPairedComp ? PrimaryPairedComp->bReplicatedIsWallFinish : bReplicatedIsWallFinish;
		bActiveSceneIsWallFinish = bActiveSceneIsWallFinish || bRepWallFinish;
		bActiveSceneLoops = bActiveSceneIsWallFinish
			? false
			: (PrimaryPairedComp ? PrimaryPairedComp->bReplicatedLoopAnimation : bReplicatedLoopAnimation);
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
		// 运动轨迹完全由 ChaosMover 驱动，禁止动画自身消费 RootMotion；同时关闭 MontageSync 防双端片段时长差异触发误退出。
		MontageInstance->MontageSync_StopFollowing();
		MontageInstance->MontageSync_StopLeading();
		MontageInstance->PushDisableRootMotion();
		MontageInstance->SetWeight(1.0f);
		OwnerAnimInstance->Montage_SetPlayRate(AnimMontage, 1.0f);

		if (bActiveSceneIsWallFinish)
		{
			// 贴墙终结 CAS 单次播完后在末尾保持释放姿态直至同步物理帧甩出 B，禁止提前 AutoBlendOut 闪回待机。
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
	// 配对移动循环或贴墙终结悬停会话存续期间，拒绝因蒙太奇混出/时长差异导致的被动退场；正常退出走同步物理帧到期 / EarlyOut / LeaveScene。
	if (bPairedSceneActive && (bActiveSceneLoops || bActiveSceneIsWallFinish) && ActivePairedSessionId != 0 && IsPairedMovementActiveForSession(ActivePairedSessionId))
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

	if (bPairedSceneActive)
	{
		// 在 TickAnimation 之前同步压制主实例与 LinkedAnimInstances 的 DisableLegIK 曲线，
		// 覆盖起播首帧、平地推人与切墙混入间隙，确保平地与墙面均不触发腿部/足部 IK。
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
			// 会话内热切（如撞墙/离墙）先以极短混出停止旧蒙太奇，避免基类 LeaveScene 按 0.25s 默认 BlendOut 拖影覆盖新姿态。
			OwnerAnimInstance->Montage_Stop(PairedSceneFastSwapBlendOutSeconds, ActiveMontage);
		}
	}

	Super::OnPreLeaveScene(Binding);
}

void UPairedSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	// 会话内 CAS 热切时，保留会话活跃标记、帧时间窗与新写入的复制门控元数据，避免被旧场景离场误清空。
	if (bIsSwitchingPairedScene)
	{
		Super::OnLeaveScene(Binding);
		return;
	}

	const uint8 LeavingSceneId = Bindings.GetID();
	const bool bWasPaired = bPairedSceneActive || (ReplicatedPairedSceneId != 0 && LeavingSceneId == ReplicatedPairedSceneId);

	PopWallFinishCameraShot();
	bPairedSceneActive = false;
	bActiveSceneIsWallFinish = false;
	ActivePairedSessionId = 0;
	ObservedSessionStartFrame = INDEX_NONE;
	ObservedSessionExpirationFrame = INDEX_NONE;
	ConsecutiveInactiveFinalizeFrames = 0;
	bHasObservedMoverActiveForSession = false;
	ActivePartnerActor.Reset();
	ActiveBaseSceneAsset.Reset();
	ActiveLeftWallSceneAsset.Reset();
	ActiveRightWallSceneAsset.Reset();
	ActiveLeftWallFinishSceneAsset.Reset();
	ActiveRightWallFinishSceneAsset.Reset();
	ActiveWallFinishCameraShotTag = FGameplayTag();
	ReleasePreloadedWallSceneAnimations();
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
	bReplicatedLoopAnimation = true;
	bReplicatedIsWallFinish = false;
	ReplicatedBaseSceneAsset = nullptr;
	ReplicatedLeftWallSceneAsset = nullptr;
	ReplicatedRightWallSceneAsset = nullptr;
	ReplicatedLeftWallFinishSceneAsset = nullptr;
	ReplicatedRightWallFinishSceneAsset = nullptr;
	ReplicatedWallFinishCameraShotTag = FGameplayTag();
	ReplicatedWallFinishCameraShotPriority = 110;
	bReplicatedApplyWallFinishCameraToFollower = true;
}
