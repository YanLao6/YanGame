#include "WallDrag/WallDragSessionComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraStateComponent.h"
#include "Clinch/YanClinchAuthorityComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "Hero/YanHealthComponent.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "TimerManager.h"
#include "WallDrag/WallDragGameplayTags.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragSessionComponent)

DEFINE_LOG_CATEGORY_STATIC(LogWallDrag, Log, All);

namespace
{
	uint64 GWallDragCarrySessionCounter = 0;

	constexpr double FlingAlignmentTimeoutSeconds = 0.45;
	constexpr float FlingAlignmentPollIntervalSeconds = 0.005f;
	constexpr FTimerManagerTimerParameters FlingAlignmentTimerParams{.bLoop = true, .bMaxOncePerFrame = true};
	constexpr double MinGroundTransitionPathLength = 80.0;
	constexpr EGameplayTagReplicationState WallDragLooseTagRep = EGameplayTagReplicationState::CountToOwner;

	uint64 AllocateWallDragSessionId()
	{
		if (++GWallDragCarrySessionCounter == 0)
		{
			++GWallDragCarrySessionCounter;
		}
		return GWallDragCarrySessionCounter;
	}

	void GetPawnCapsuleDimensions(const APawn& Pawn, float& OutRadius, float& OutHalfHeight)
	{
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn.GetRootComponent()))
		{
			OutRadius     = Capsule->GetScaledCapsuleRadius();
			OutHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			return;
		}
		OutRadius     = 34.0f;
		OutHalfHeight = 90.0f;
	}

	FVector ClampDirectionPitch(const FVector& Direction, const float MaxPitchDegrees)
	{
		const FVector UnitDir = Direction.GetSafeNormal();
		if (UnitDir.IsNearlyZero())
		{
			return FVector::ForwardVector;
		}

		FRotator Rot = UnitDir.Rotation();
		Rot.Pitch    = FMath::Clamp(Rot.Pitch, -MaxPitchDegrees, MaxPitchDegrees);
		Rot.Roll     = 0.0;
		return Rot.Vector().GetSafeNormal();
	}

	FVector ResolveInitialCarryDirection(const APawn& Attacker, const float MaxPitchDegrees)
	{
		FVector RawDir = Attacker.GetActorForwardVector();
		if (Attacker.GetController() != nullptr)
		{
			const FVector ControlDir = Attacker.GetControlRotation().Vector();
			if (!ControlDir.IsNearlyZero())
			{
				RawDir = ControlDir;
			}
		}
		return ClampDirectionPitch(RawDir, MaxPitchDegrees);
	}

	FVector ResolveFallbackSlideDirection(const APawn& Attacker, const UMoverComponent* AttackerMover, const FVector& SurfaceNormal, const FVector& CarryDir)
	{
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		// 优先读取玩家横向移动输入，允许在垂直撞墙瞬间自主决定向左还是向右滑行。
		if (IsValid(AttackerMover) && !UnitNormal.IsNearlyZero())
		{
			if (const FCharacterDefaultInputs* DefaultInputs = AttackerMover->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>())
			{
				const FVector MoveInput = DefaultInputs->GetMoveInput();
				if (MoveInput.SizeSquared() > 0.04)
				{
					const FVector ProjectedInput = FVector::VectorPlaneProject(MoveInput, UnitNormal).GetSafeNormal();
					if (!ProjectedInput.IsNearlyZero())
					{
						return ProjectedInput;
					}
				}
			}
		}

		if (!UnitNormal.IsNearlyZero())
		{
			const FVector ProjectedCarry = FVector::VectorPlaneProject(CarryDir, UnitNormal).GetSafeNormal();
			if (!ProjectedCarry.IsNearlyZero())
			{
				return ProjectedCarry;
			}
		}

		const FVector RightAxis = FVector::CrossProduct(FVector::UpVector, UnitNormal).GetSafeNormal();
		if (!RightAxis.IsNearlyZero())
		{
			const FVector AttackerRight = Attacker.GetActorRightVector().GetSafeNormal2D();
			const double Sign = (!AttackerRight.IsNearlyZero() && FVector::DotProduct(RightAxis, AttackerRight) < 0.0) ? -1.0 : 1.0;
			return RightAxis * Sign;
		}

		return FVector::ForwardVector;
	}

	FTransform GetTrackRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.0f);
	}

	bool TryExtractSceneFrameZeroRoots(
		UContextualAnimSceneAsset* SceneAsset,
		APawn& Attacker,
		APawn& Victim,
		FTransform& OutAttackerInScene,
		FTransform& OutVictimInScene)
	{
		if (!IsValid(SceneAsset))
		{
			return false;
		}

		FContextualAnimSceneBindings TempBindings;
		if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
			    SceneAsset,
			    FContextualAnimSceneBindingContext(&Attacker),
			    FContextualAnimSceneBindingContext(&Victim),
			    TempBindings)
			|| !TempBindings.IsValid() || TempBindings.Num() != 2)
		{
			return false;
		}

		const FContextualAnimSceneBinding* AttackerBinding = TempBindings.GetPrimaryBinding();
		if (!AttackerBinding || AttackerBinding->GetActor() != &Attacker)
		{
			return false;
		}
		const FContextualAnimSceneBinding& VictimBinding = TempBindings.GetBindings()[AttackerBinding == &TempBindings.GetBindings()[0] ? 1 : 0];
		const USkeletalMeshComponent* AttackerMesh = AttackerBinding->GetSkeletalMeshComponent();
		const USkeletalMeshComponent* VictimMesh = VictimBinding.GetSkeletalMeshComponent();
		if (!AttackerMesh || !VictimMesh)
		{
			return false;
		}

		OutAttackerInScene = GetTrackRootInScene(TempBindings.GetAnimTrackFromBinding(*AttackerBinding), *AttackerMesh, Attacker);
		OutVictimInScene   = GetTrackRootInScene(TempBindings.GetAnimTrackFromBinding(VictimBinding), *VictimMesh, Victim);
		return !OutAttackerInScene.ContainsNaN() && !OutVictimInScene.ContainsNaN();
	}

	bool TryCalculateFlingAlignmentTargets(
		const FTransform& AttackerInScene,
		const FTransform& VictimInScene,
		const FVector& AttackerLocation,
		const FVector& VictimLocation,
		const FVector& PreferredFlingDirection,
		const FVector& NudgeOffset,
		FTransform& OutAttackerTarget,
		FTransform& OutVictimTarget)
	{
		const FVector AuthoredDirection = (VictimInScene.GetLocation() - AttackerInScene.GetLocation()).GetSafeNormal2D();
		FVector ActualDirection = PreferredFlingDirection.GetSafeNormal2D();
		if (ActualDirection.IsNearlyZero())
		{
			ActualDirection = (VictimLocation - AttackerLocation).GetSafeNormal2D();
		}
		if (AuthoredDirection.IsNearlyZero() || ActualDirection.IsNearlyZero())
		{
			return false;
		}

		const FQuat SceneRotation = FRotator(0.0, ActualDirection.Rotation().Yaw - AuthoredDirection.Rotation().Yaw, 0.0).Quaternion();
		const FVector AnchoredVictimLocation = VictimLocation + NudgeOffset;
		const FTransform SceneToWorld(SceneRotation, AnchoredVictimLocation - SceneRotation.RotateVector(VictimInScene.GetLocation()));
		OutAttackerTarget = AttackerInScene * SceneToWorld;
		OutVictimTarget   = VictimInScene * SceneToWorld;
		return !OutAttackerTarget.ContainsNaN() && !OutVictimTarget.ContainsNaN();
	}

	bool IsFlingTransformBlocked(const UWorld& World, const AActor& Actor, const AActor& IgnoredPartner, const FTransform& TargetTransform)
	{
		const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Actor.GetRootComponent());
		if (!Capsule)
		{
			return true;
		}

		constexpr float EncroachEpsilon = 0.15f;
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragFlingOverlap), /*bInTraceComplex=*/false, &Actor);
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

UWallDragSessionComponent::UWallDragSessionComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UWallDragSessionComponent* UWallDragSessionComponent::FindOrCreate(AActor* Owner)
{
	if (!IsValid(Owner))
	{
		return nullptr;
	}

	if (UWallDragSessionComponent* Existing = Owner->FindComponentByClass<UWallDragSessionComponent>())
	{
		return Existing;
	}

	UWallDragSessionComponent* Created = NewObject<UWallDragSessionComponent>(Owner);
	if (IsValid(Created))
	{
		Created->RegisterComponent();
	}
	return Created;
}

UWallDragSessionComponent* UWallDragSessionComponent::Find(const AActor* Owner)
{
	return IsValid(Owner) ? Owner->FindComponentByClass<UWallDragSessionComponent>() : nullptr;
}

EWallDragCarryImpactDecision UWallDragSessionComponent::EvaluateCarryImpactDecision(
	const ESurfaceDragType SurfaceType,
	const EGroundImpactBehavior GroundBehavior,
	const bool bHasValidSurfacePath,
	const bool bHasGroundSceneOrFallback)
{
	if (!bHasValidSurfacePath)
	{
		return EWallDragCarryImpactDecision::EnterDirectFling;
	}

	switch (SurfaceType)
	{
	case ESurfaceDragType::Wall:
		return EWallDragCarryImpactDecision::EnterWallDrag;

	case ESurfaceDragType::Ground:
		if (GroundBehavior == EGroundImpactBehavior::GroundDrag && bHasGroundSceneOrFallback)
		{
			return EWallDragCarryImpactDecision::EnterGroundDrag;
		}
		return EWallDragCarryImpactDecision::EnterDirectFling;

	case ESurfaceDragType::Ceiling:
	default:
		return EWallDragCarryImpactDecision::EnterDirectFling;
	}
}

void UWallDragSessionComponent::ComputeSurfaceFrameFormationOffsets(
	const ESurfaceDragType SurfaceType,
	const FTransform& AttackerRootInScene,
	const FTransform& VictimRootInScene,
	const float AttackerCapsuleRadius,
	const float VictimCapsuleRadius,
	const float WallNormalGap,
	const float GroundLateralOffset,
	const float GroundTrailingOffset,
	const bool bDeriveWallOffsetFromCAS,
	const float ConfigAttackerYawOffset,
	const float ConfigVictimYawOffset,
	FVector& OutAttackerOffset,
	FVector& OutVictimOffset,
	float& OutAttackerYawOffset,
	float& OutVictimYawOffset)
{
	// 守方始终紧贴基准支撑路径，由解析支撑距 d_support(N) 保证零穿墙与零悬空。
	OutVictimOffset     = FVector::ZeroVector;
	OutAttackerYawOffset = ConfigAttackerYawOffset;
	OutVictimYawOffset   = ConfigVictimYawOffset;

	if (SurfaceType == ESurfaceDragType::Ground)
	{
		// 地面标架下 N_perp 朝上、B 指向水平侧向：攻方站守方侧后方，避免沿法线叠罗汉。
		OutAttackerOffset = FVector(
			static_cast<double>(GroundTrailingOffset),
			0.0,
			static_cast<double>(GroundLateralOffset));
		return;
	}

	// 墙面 / 斜墙标架：X 沿切线 T，Y 沿外法线 N_perp，Z 沿侧轴 B = N_perp × T。
	const double MinSafeNormalLayer = FMath::Max(static_cast<double>(AttackerCapsuleRadius) * 0.5 + static_cast<double>(VictimCapsuleRadius) * 0.5, 34.0);
	double NormalOffset = MinSafeNormalLayer + static_cast<double>(FMath::Max(WallNormalGap, 0.0f));
	double TangentOffset = -20.0;
	double LateralOffset = 0.0;

	if (bDeriveWallOffsetFromCAS)
	{
		const FVector RelativeInScene = AttackerRootInScene.GetLocation() - VictimRootInScene.GetLocation();
		const double SceneHorizDist = RelativeInScene.Size2D();
		if (SceneHorizDist > 1.0)
		{
			// 维持 CAS 制作时的双人间距并确保攻方严格处于墙面外侧（+N_perp），杜绝斜墙穿模。
			const double ClampedDist = FMath::Clamp(SceneHorizDist, 36.0, 96.0);
			NormalOffset  = FMath::Max(ClampedDist * 0.85, 34.0) + static_cast<double>(FMath::Max(WallNormalGap, 0.0f));
			TangentOffset = -FMath::Clamp(ClampedDist * 0.35, 10.0, 40.0);
			LateralOffset = FMath::Clamp(RelativeInScene.Z, -30.0, 30.0);
		}
	}

	OutAttackerOffset = FVector(TangentOffset, NormalOffset, LateralOffset);
}

FVector UWallDragSessionComponent::ComputeSafeFlingVelocity(
	const bool bFromSurfaceDrag,
	const ESurfaceDragType SurfaceType,
	const FVector& ForwardOrTangent,
	const FVector& SurfaceNormal,
	const UWallDragConfigDataAsset* Config)
{
	const float WallSpeed = Config ? Config->FlingWallLaunchSpeed : 1750.0f;
	const float AirSpeed  = Config ? Config->FlingAirLaunchSpeed : 1250.0f;

	const FVector SafeForward = ForwardOrTangent.GetSafeNormal();
	const FVector SafeNormal  = SurfaceNormal.GetSafeNormal();

	if (!bFromSurfaceDrag)
	{
		const float FwdWeight = Config ? Config->FlingAirForwardWeight : 0.85f;
		const float UpWeight  = Config ? Config->FlingAirUpwardWeight : 0.35f;
		const FVector HorizontalFwd = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
		const FVector LaunchDir = (HorizontalFwd * static_cast<double>(FwdWeight) + FVector::UpVector * static_cast<double>(UpWeight)).GetSafeNormal();
		return (LaunchDir.IsNearlyZero() ? FVector::ForwardVector : LaunchDir) * static_cast<double>(AirSpeed);
	}

	if (SurfaceType == ESurfaceDragType::Ceiling)
	{
		const FVector OutNormal = SafeNormal.IsNearlyZero() ? -FVector::UpVector : SafeNormal;
		const FVector Tangent   = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
		const float TanWeight   = Config ? Config->FlingWallTangentWeight : 0.65f;
		const float OutWeight   = FMath::Max(Config ? Config->FlingWallOutwardWeight : 0.55f, 0.70f);
		FVector LaunchDir       = (Tangent * static_cast<double>(TanWeight) + OutNormal * static_cast<double>(OutWeight)).GetSafeNormal();
		if (FVector::DotProduct(LaunchDir, OutNormal) < 0.35)
		{
			LaunchDir = (LaunchDir + OutNormal * 0.65).GetSafeNormal();
		}
		return LaunchDir * static_cast<double>(AirSpeed);
	}

	if (SurfaceType == ESurfaceDragType::Ground)
	{
		const FVector OutNormal = SafeNormal.IsNearlyZero() ? FVector::UpVector : SafeNormal;
		const FVector Tangent   = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
		const float TanWeight   = Config ? Config->FlingGroundTangentWeight : 0.65f;
		const float OutWeight   = Config ? Config->FlingGroundOutwardWeight : 0.70f;
		FVector LaunchDir       = (Tangent * static_cast<double>(TanWeight) + OutNormal * static_cast<double>(OutWeight)).GetSafeNormal();
		if (FVector::DotProduct(LaunchDir, OutNormal) < 0.30)
		{
			LaunchDir = (LaunchDir + OutNormal * 0.5).GetSafeNormal();
		}
		return LaunchDir * static_cast<double>(WallSpeed);
	}

	// Wall / Sloped Wall：保证拥有足够的正外法线分量，绝不把目标甩进墙面。
	const FVector OutNormal = SafeNormal.IsNearlyZero() ? FVector::RightVector : SafeNormal;
	const FVector Tangent   = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
	const float TanWeight   = Config ? Config->FlingWallTangentWeight : 0.65f;
	const float OutWeight   = Config ? Config->FlingWallOutwardWeight : 0.55f;
	const float UpWeight    = Config ? Config->FlingWallUpwardWeight : 0.35f;

	FVector LaunchDir = (Tangent * static_cast<double>(TanWeight)
		+ OutNormal * static_cast<double>(OutWeight)
		+ FVector::UpVector * static_cast<double>(UpWeight)).GetSafeNormal();

	if (LaunchDir.IsNearlyZero())
	{
		LaunchDir = OutNormal;
	}
	else if (FVector::DotProduct(LaunchDir, OutNormal) < 0.25)
	{
		// 严重倒斜墙时 Up 分量可能抵消外法线，强行补足外法线分量以保证严格向墙外甩出。
		const double Deficit = 0.35 - FVector::DotProduct(LaunchDir, OutNormal);
		LaunchDir = (LaunchDir + OutNormal * (Deficit + 0.15)).GetSafeNormal();
	}

	return LaunchDir * static_cast<double>(WallSpeed);
}

bool UWallDragSessionComponent::BeginSession(APawn* InTarget, const UWallDragConfigDataAsset* InConfig)
{
	APawn* Attacker = Cast<APawn>(GetOwner());
	UWorld* World   = GetWorld();
	if (!IsValid(Attacker) || !Attacker->HasAuthority() || !World || !IsValid(InTarget) || !IsValid(InConfig) || Attacker == InTarget)
	{
		return false;
	}

	if (Phase != EWallDragPhase::Idle)
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::BeginSession rejected because session is already active. Attacker=%ls Phase=%d",
			*GetNameSafe(Attacker), static_cast<int32>(Phase));
		return false;
	}

	if (IsActorDeadOrInvalid(Attacker) || IsActorDeadOrInvalid(InTarget))
	{
		return false;
	}

	UMoverComponent* PrimaryMover = Attacker->FindComponentByClass<UMoverComponent>();
	UMoverComponent* TargetMover  = InTarget->FindComponentByClass<UMoverComponent>();
	if (!IsValid(PrimaryMover) || !IsValid(TargetMover))
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::BeginSession failed: missing UMoverComponent. Attacker=%ls Target=%ls",
			*GetNameSafe(Attacker), *GetNameSafe(InTarget));
		return false;
	}

	ActiveConfig                 = InConfig;
	ActiveVictim                 = InTarget;
	AttackerMover                = PrimaryMover;
	VictimMover                  = TargetMover;
	AttackerASC                  = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Attacker);
	VictimASC                    = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(InTarget);
	ActiveCarrySessionId         = AllocateWallDragSessionId();
	ActiveWallGrindSessionId     = 0;
	CarryUpdateSequence          = 1;
	bHasTransitionedWallToGround = false;
	bFlingReleased               = false;
	ActiveSurfaceType            = ESurfaceDragType::Wall;

	int32 SyncFrame = INDEX_NONE;
	double StepMs   = 0.0;
	UE::YanMover::WallDrag::ComputeSynchronizedStartFrame(World, Attacker, InTarget, SyncFrame, StepMs);

	CurrentCarryDirection = ResolveInitialCarryDirection(*Attacker, InConfig->CarryParams.MaxPitchDegrees);
	const FVector InitialAnchorLocation = Attacker->GetActorLocation()
		+ CurrentCarryDirection * static_cast<double>(InConfig->CarryVictimForwardOffset)
		+ FVector::UpVector * static_cast<double>(InConfig->CarryVictimVerticalOffset);
	const FVector InitialAnchorVelocity = CurrentCarryDirection * static_cast<double>(InConfig->CarryParams.CarrySpeed);

	FWallDragCarryControlEffect AttackerEffect;
	AttackerEffect.SessionId        = ActiveCarrySessionId;
	AttackerEffect.Role             = EWallDragCarryRole::Attacker;
	AttackerEffect.UpdateSequence   = CarryUpdateSequence;
	AttackerEffect.StartFrame       = SyncFrame;
	AttackerEffect.InitialDirection = CurrentCarryDirection;
	AttackerEffect.Params           = InConfig->CarryParams;

	FWallDragCarryControlEffect VictimEffect;
	VictimEffect.SessionId            = ActiveCarrySessionId;
	VictimEffect.Role                 = EWallDragCarryRole::Victim;
	VictimEffect.UpdateSequence       = CarryUpdateSequence;
	VictimEffect.StartFrame           = SyncFrame;
	VictimEffect.InitialDirection     = CurrentCarryDirection;
	VictimEffect.TargetAnchorLocation = InitialAnchorLocation;
	VictimEffect.TargetAnchorVelocity = InitialAnchorVelocity;
	VictimEffect.TargetFacingYaw      = static_cast<float>(CurrentCarryDirection.Rotation().Yaw);
	VictimEffect.Params               = InConfig->CarryParams;

	const bool bAttackerQueued = UE::YanMover::WallDrag::SubmitCarryControlEffect(*PrimaryMover, AttackerEffect, SyncFrame);
	const bool bVictimQueued   = UE::YanMover::WallDrag::SubmitCarryControlEffect(*TargetMover, VictimEffect, SyncFrame);
	if (!bAttackerQueued || !bVictimQueued)
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::BeginSession failed to submit Carry effects. AttackerQueued=%d VictimQueued=%d",
			bAttackerQueued ? 1 : 0, bVictimQueued ? 1 : 0);
		SendCarryEndEffects(/*bClearPairContact=*/true);
		ActiveCarrySessionId = 0;
		ActiveVictim.Reset();
		ActiveConfig.Reset();
		return false;
	}

	BindSafetyListeners(*Attacker, *InTarget);
	ApplySessionStartEffects(*Attacker, *InTarget);
	ApplyCameraPerspectiveOverrides(*Attacker, *InTarget);

	Phase                      = EWallDragPhase::Carrying;
	CarryStartWorldTime        = World->GetTimeSeconds();
	LastAnchorRefreshWorldTime = CarryStartWorldTime;
	SetComponentTickEnabled(true);

	UE_LOGF(LogWallDrag, Log,
		"UWallDragSessionComponent::BeginSession started Carrying. SessionId=%llu Attacker=%ls Victim=%ls SyncFrame=%d Dir=(%.2f,%.2f,%.2f)",
		ActiveCarrySessionId, *GetNameSafe(Attacker), *GetNameSafe(InTarget), SyncFrame,
		CurrentCarryDirection.X, CurrentCarryDirection.Y, CurrentCarryDirection.Z);
	return true;
}

void UWallDragSessionComponent::AbortSession(const TCHAR* Reason)
{
	if (Phase == EWallDragPhase::Idle)
	{
		return;
	}

	UE_LOGF(LogWallDrag, Log, "UWallDragSessionComponent::AbortSession Phase=%d Reason=%ls CarrySession=%llu GrindSession=%llu",
		static_cast<int32>(Phase), Reason ? Reason : TEXT("Unknown"), ActiveCarrySessionId, ActiveWallGrindSessionId);

	Phase = EWallDragPhase::Aborted;
	CleanupSessionInternal(/*bWasAborted=*/true);
}

void UWallDragSessionComponent::TickComponent(const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (Phase == EWallDragPhase::Carrying)
	{
		TickCarrying(DeltaTime);
	}
}

void UWallDragSessionComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	AbortSession(TEXT("OwnerEndPlay"));
	Super::EndPlay(EndPlayReason);
}

void UWallDragSessionComponent::TickCarrying(const float DeltaTime)
{
	const UWorld* World = GetWorld();
	APawn* Attacker     = Cast<APawn>(GetOwner());
	APawn* Victim       = ActiveVictim.Get();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!World || !IsValid(Attacker) || !IsValid(Victim) || !IsValid(Config)
		|| IsActorDeadOrInvalid(Attacker) || IsActorDeadOrInvalid(Victim))
	{
		AbortSession(TEXT("CarryParticipantInvalid"));
		return;
	}

	// 若守方在抓持飞行阶段的眩晕已结束且触发挣脱输入，立即异常中止会话（不进入 Fling）。
	if (const UMoverComponent* TargetMover = VictimMover.Get(); IsValid(TargetMover))
	{
		const FYanCharacterInputs* VictimInputs = TargetMover->GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>();
		if (VictimInputs && VictimInputs->bWantsToBreakFree)
		{
			const UAbilitySystemComponent* TargetASC = VictimASC.Get();
			const bool bStillStunned = IsValid(TargetASC) && VictimStunEffectHandle.IsValid()
				&& TargetASC->GetActiveGameplayEffect(VictimStunEffectHandle) != nullptr;
			if (!bStillStunned)
			{
				AbortSession(TEXT("VictimBrokeFreeDuringCarry"));
				return;
			}
		}
	}

	const FVector AttackerVelocity = Attacker->GetVelocity();
	if (AttackerVelocity.SizeSquared() > 100.0)
	{
		CurrentCarryDirection = AttackerVelocity.GetSafeNormal();
	}

	const double Now = World->GetTimeSeconds();
	const double CarryElapsed = Now - CarryStartWorldTime;
	if (CarryElapsed >= static_cast<double>(Config->CarryParams.MaxCarryDurationSeconds))
	{
		UE_LOGF(LogWallDrag, Log, "UWallDragSessionComponent::TickCarrying expired without surface impact -> Air Fling. SessionId=%llu", ActiveCarrySessionId);
		TransitionToFling(/*bFromSurfaceDrag=*/false, ESurfaceDragType::Wall, CurrentCarryDirection, FVector::UpVector);
		return;
	}

	if ((Now - LastAnchorRefreshWorldTime) >= static_cast<double>(Config->CarryAnchorRefreshIntervalSeconds))
	{
		// 仅在攻方已进入物理抓持飞行并具备真实速度后再下发前瞻锚点，避免起飞前覆盖同步初始锚点。
		const bool bAttackerCarryingInSim = IsValid(AttackerMover.Get())
			&& AttackerMover->HasGameplayTag(Mover_IsWallDragCarrying, true);
		if (bAttackerCarryingInSim && AttackerVelocity.SizeSquared() > 100.0)
		{
			LastAnchorRefreshWorldTime = Now;
			RefreshVictimCarryAnchor(*Attacker, CurrentCarryDirection, AttackerVelocity);
		}
	}

	FHitResult SurfaceHit;
	if (!ProbeCarrySurfaceHit(*Attacker, *Victim, CurrentCarryDirection, SurfaceHit))
	{
		return;
	}

	float VictimRadius     = 34.0f;
	float VictimHalfHeight = 90.0f;
	GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

	FWallDragSurfaceTraceParams TraceParams = Config->SurfaceTraceParams;
	TraceParams.CapsuleRadius               = VictimRadius;
	TraceParams.CapsuleHalfHeight           = VictimHalfHeight;
	TraceParams.Deceleration                = Config->DragDeceleration;
	TraceParams.MinEntrySpeed               = Config->MinDragEntrySpeed;

	const double EffectiveSpeed = FMath::Max(AttackerVelocity.Size(), static_cast<double>(Config->MinDragEntrySpeed));
	const FVector MoveVel = (AttackerVelocity.SizeSquared() > 100.0 ? AttackerVelocity.GetSafeNormal() : CurrentCarryDirection) * EffectiveSpeed;
	const FVector FallbackSlideDir = ResolveFallbackSlideDirection(*Attacker, AttackerMover.Get(), SurfaceHit.ImpactNormal, CurrentCarryDirection);
	const AActor* IgnoredActors[2] = { Attacker, Victim };

	FWallDragSurfaceTraceResult TraceResult;
	const bool bHasValidPath = UMoverTargetingLibrary::TraceWallDragSurfacePathFromHit(
		World,
		SurfaceHit,
		MoveVel,
		FallbackSlideDir,
		TraceParams,
		IgnoredActors,
		TraceResult);

	const ESurfaceDragType ClassifiedType = bHasValidPath
		? TraceResult.SurfaceType
		: WallDragSurface::ClassifySurfaceNormal(SurfaceHit.ImpactNormal, TraceParams.GroundMinNormalZ, TraceParams.CeilingMaxNormalZ);

	const bool bHasGroundSceneOrFallback = (Config->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground) != nullptr)
		|| Config->bUseWallSceneFallbackForGround;

	const EWallDragCarryImpactDecision Decision = EvaluateCarryImpactDecision(
		ClassifiedType,
		Config->GroundImpactBehavior,
		bHasValidPath,
		bHasGroundSceneOrFallback);

	UE_LOGF(LogWallDrag, Log,
		"UWallDragSessionComponent::TickCarrying surface hit. SurfaceType=%d HasPath=%d Points=%d Decision=%d Normal=(%.2f,%.2f,%.2f)",
		static_cast<int32>(ClassifiedType), bHasValidPath ? 1 : 0, TraceResult.SurfacePath.Num(), static_cast<int32>(Decision),
		SurfaceHit.ImpactNormal.X, SurfaceHit.ImpactNormal.Y, SurfaceHit.ImpactNormal.Z);

	if (Decision == EWallDragCarryImpactDecision::EnterWallDrag || Decision == EWallDragCarryImpactDecision::EnterGroundDrag)
	{
		if (TransitionToDragging(TraceResult, SurfaceHit))
		{
			return;
		}
	}

	TransitionToFling(/*bFromSurfaceDrag=*/true, ClassifiedType, FallbackSlideDir, SurfaceHit.ImpactNormal);
}

void UWallDragSessionComponent::RefreshVictimCarryAnchor(const APawn& Attacker, const FVector& CarryDir, const FVector& CarryVelocity)
{
	UMoverComponent* TargetMover = VictimMover.Get();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!IsValid(TargetMover) || !IsValid(Config) || ActiveCarrySessionId == 0)
	{
		return;
	}

	// 联网模式下守方快照按 EventSchedulingMinDelaySeconds 延迟生效，提前按当前速度补偿这段调度飞行位移；
	// 同时沿途扫测静态/可破坏墙体，确保前瞻锚点绝不落到墙体背面。
	const double SchedulingDelaySeconds = (Attacker.GetNetMode() != NM_Standalone)
		? static_cast<double>(UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(ActiveVictim.Get()))
		: 0.0;
	const FVector AttackerLocation = Attacker.GetActorLocation();
	const FVector PredictedAttackerLoc = AttackerLocation + CarryVelocity * SchedulingDelaySeconds;
	FVector AnchorLocation = PredictedAttackerLoc
		+ CarryDir * static_cast<double>(Config->CarryVictimForwardOffset)
		+ FVector::UpVector * static_cast<double>(Config->CarryVictimVerticalOffset);
	FVector AnchorVelocity = CarryVelocity;

	if (const UWorld* World = GetWorld())
	{
		float VictimRadius = 34.0f;
		float VictimHalfHeight = 90.0f;
		if (const APawn* VictimPawn = ActiveVictim.Get())
		{
			GetPawnCapsuleDimensions(*VictimPawn, VictimRadius, VictimHalfHeight);
		}

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		if (Config->SurfaceTraceParams.bIncludeDestructible)
		{
			ObjectParams.AddObjectTypesToQuery(ECC_Destructible);
		}

		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragCarryAnchorClamp), /*bInTraceComplex=*/false);
		QueryParams.AddIgnoredActor(&Attacker);
		if (const APawn* VictimPawn = ActiveVictim.Get())
		{
			QueryParams.AddIgnoredActor(VictimPawn);
		}

		FHitResult AnchorHit;
		if (World->SweepSingleByObjectType(
			    AnchorHit,
			    AttackerLocation,
			    AnchorLocation,
			    FQuat::Identity,
			    ObjectParams,
			    FCollisionShape::MakeSphere(FMath::Max(VictimRadius + 4.0f, 18.0f)),
			    QueryParams)
			&& AnchorHit.bBlockingHit)
		{
			const FVector HitNormal = AnchorHit.ImpactNormal.GetSafeNormal();
			AnchorLocation = AnchorHit.Location + HitNormal * 2.0;
			const double IntoWallSpeed = FVector::DotProduct(AnchorVelocity, HitNormal);
			if (IntoWallSpeed < 0.0)
			{
				AnchorVelocity -= HitNormal * IntoWallSpeed;
			}
		}
	}

	FWallDragCarryControlEffect RefreshEffect;
	RefreshEffect.SessionId            = ActiveCarrySessionId;
	RefreshEffect.Role                 = EWallDragCarryRole::Victim;
	RefreshEffect.UpdateSequence       = ++CarryUpdateSequence;
	RefreshEffect.InitialDirection     = CarryDir;
	RefreshEffect.TargetAnchorLocation = AnchorLocation;
	RefreshEffect.TargetAnchorVelocity = AnchorVelocity;
	RefreshEffect.TargetFacingYaw      = static_cast<float>(CarryDir.Rotation().Yaw);
	RefreshEffect.Params               = Config->CarryParams;

	UE::YanMover::WallDrag::SubmitCarryControlEffect(*TargetMover, RefreshEffect);
}

bool UWallDragSessionComponent::ProbeCarrySurfaceHit(const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, FHitResult& OutHit) const
{
	const UWorld* World = GetWorld();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!World || !IsValid(Config))
	{
		return false;
	}

	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	if (Config->SurfaceTraceParams.bIncludeDestructible)
	{
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragCarrySurfaceProbe), /*bInTraceComplex=*/false);
	QueryParams.AddIgnoredActor(&Attacker);
	QueryParams.AddIgnoredActor(&Victim);
	QueryParams.bReturnPhysicalMaterial = true;

	const FCollisionShape ProbeShape = FCollisionShape::MakeSphere(FMath::Max(Config->CarryProbeSphereRadius, 8.0f));
	const double LookAhead = static_cast<double>(Config->CarryProbeLookAheadDistance);

	// 优先从守方位置向前探面，其次从攻方位置补探，兼顾斜墙与高速转向。
	const FVector VictimStart = Victim.GetActorLocation();
	const FVector VictimEnd   = VictimStart + CarryDir * LookAhead;
	if (World->SweepSingleByObjectType(OutHit, VictimStart, VictimEnd, FQuat::Identity, ObjectParams, ProbeShape, QueryParams)
		&& OutHit.bBlockingHit)
	{
		return true;
	}

	const FVector AttackerStart = Attacker.GetActorLocation();
	const FVector AttackerEnd   = AttackerStart + CarryDir * (LookAhead + static_cast<double>(Config->CarryVictimForwardOffset));
	return World->SweepSingleByObjectType(OutHit, AttackerStart, AttackerEnd, FQuat::Identity, ObjectParams, ProbeShape, QueryParams)
		&& OutHit.bBlockingHit;
}

bool UWallDragSessionComponent::TransitionToDragging(const FWallDragSurfaceTraceResult& TraceResult, const FHitResult& InitialHit)
{
	APawn* Attacker = Cast<APawn>(GetOwner());
	APawn* Victim   = ActiveVictim.Get();
	UMoverComponent* PrimaryMover = AttackerMover.Get();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!IsValid(Attacker) || !IsValid(Victim) || !IsValid(PrimaryMover) || !IsValid(Config))
	{
		return false;
	}

	// 结束抓持飞行但保留配对接触禁用，避免切入贴面推进瞬间产生接触排斥。
	SendCarryEndEffects(/*bClearPairContact=*/false);

	UWallGrindAuthorityComponent* GrindComp = UWallGrindAuthorityComponent::FindOrCreate(Attacker);
	if (!IsValid(GrindComp))
	{
		return false;
	}

	float AttackerRadius = 34.0f;
	float AttackerHalfHeight = 90.0f;
	float VictimRadius = 34.0f;
	float VictimHalfHeight = 90.0f;
	GetPawnCapsuleDimensions(*Attacker, AttackerRadius, AttackerHalfHeight);
	GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

	FTransform AttackerInScene = FTransform::Identity;
	FTransform VictimInScene   = FTransform::Identity;
	UContextualAnimSceneAsset* DragSceneAsset = Config->ResolveDragLoopSceneAsset(TraceResult.SurfaceType);
	const bool bHasCASRoots = Config->bDeriveWallOffsetFromCAS
		&& TryExtractSceneFrameZeroRoots(DragSceneAsset, *Attacker, *Victim, AttackerInScene, VictimInScene);

	FVector AttackerOffset = FVector::ZeroVector;
	FVector VictimOffset   = FVector::ZeroVector;
	float AttackerYawOffset = Config->AttackerYawOffsetFromTangent;
	float VictimYawOffset   = Config->VictimYawOffsetFromTangent;
	ComputeSurfaceFrameFormationOffsets(
		TraceResult.SurfaceType,
		AttackerInScene,
		VictimInScene,
		AttackerRadius,
		VictimRadius,
		Config->WallPairNormalGap,
		Config->GroundPairLateralOffset,
		Config->GroundPairTrailingOffset,
		bHasCASRoots,
		Config->AttackerYawOffsetFromTangent,
		Config->VictimYawOffsetFromTangent,
		AttackerOffset,
		VictimOffset,
		AttackerYawOffset,
		VictimYawOffset);

	BindWallGrindDelegates(*GrindComp);

	UWallGrindAuthorityComponent::FExternalPairStartParams StartParams;
	StartParams.Target                      = Victim;
	StartParams.TraceResult                 = TraceResult;
	StartParams.AttackerFrameOffset         = AttackerOffset;
	StartParams.VictimFrameOffset           = VictimOffset;
	StartParams.EntrySpeed                  = FMath::Max(TraceResult.EntrySpeed, Config->MinDragEntrySpeed);
	StartParams.Deceleration                = Config->DragDeceleration;
	StartParams.MaxGrindDurationSeconds     = Config->MaxDragDurationSeconds;
	StartParams.PullDurationMs              = Config->PullDurationMs;
	StartParams.EaseExponent                = Config->PullEaseExponent;
	StartParams.MaxHoldSpeed                = Config->MaxHoldSpeed;
	StartParams.GrindDelayMs                = Config->GrindDelayMs;
	StartParams.DistanceStepIntervalCm      = Config->DistanceStepIntervalCm;
	StartParams.bControlAttackerOrientation = true;
	StartParams.AttackerYawOffsetFromTangent = AttackerYawOffset;
	StartParams.bControlVictimOrientation   = true;
	StartParams.VictimYawOffsetFromTangent  = VictimYawOffset;
	StartParams.PreferredGrindMode          = Config->PreferredGrindMode;
	StartParams.bRequireHoldInput           = false;
	StartParams.bRequireAbilityAuthWindow   = false;
	StartParams.StunEffect                  = Config->StunEffect;
	StartParams.GrabbedEffect               = Config->GrabbedEffect;

	const uint64 NewGrindSessionId = GrindComp->StartPreSampledPair(PrimaryMover, StartParams);
	if (NewGrindSessionId == 0)
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::TransitionToDragging failed to start WallGrind pair.");
		UnbindWallGrindDelegates();
		return false;
	}

	ActiveWallGrindSessionId = NewGrindSessionId;
	ActiveSurfaceType        = TraceResult.SurfaceType;
	Phase                    = EWallDragPhase::Dragging;
	SetComponentTickEnabled(false);

	// 撞面瞬间触发反馈 Cue 与震屏。
	TriggerGameplayCue(Config->DragImpactCueTag, InitialHit.ImpactPoint, InitialHit.ImpactNormal);
	PlayCameraShakeOnParticipants(Config->DragStepCameraShakeTag, Config->DragStepCameraShakeScale);

	UE_LOGF(LogWallDrag, Log,
		"UWallDragSessionComponent::TransitionToDragging succeeded. GrindSessionId=%llu SurfaceType=%d Points=%d EntrySpeed=%.1f",
		ActiveWallGrindSessionId, static_cast<int32>(ActiveSurfaceType), TraceResult.SurfacePath.Num(), StartParams.EntrySpeed);
	return true;
}

void UWallDragSessionComponent::HandleWallGrindStarted(const uint64 WallGrindSessionId, AActor* Target, const ESurfaceDragType SurfaceType)
{
	if (Phase != EWallDragPhase::Dragging || WallGrindSessionId == 0 || WallGrindSessionId != ActiveWallGrindSessionId)
	{
		return;
	}

	// WallGrindAuthorityComponent 已在起滑帧施加其自身 Stun，移除 Carry 阶段的旧 Stun 句柄避免叠加。
	if (VictimStunEffectHandle.IsValid())
	{
		if (UAbilitySystemComponent* TargetASC = VictimASC.Get())
		{
			TargetASC->RemoveActiveGameplayEffect(VictimStunEffectHandle);
		}
		VictimControlEffectHandles.Remove(VictimStunEffectHandle);
		VictimStunEffectHandle = FActiveGameplayEffectHandle();
	}

	StartExternalTrajectoryDragCAS(WallGrindSessionId, SurfaceType);
}

void UWallDragSessionComponent::StartExternalTrajectoryDragCAS(const uint64 WallGrindSessionId, const ESurfaceDragType SurfaceType)
{
	APawn* Attacker = Cast<APawn>(GetOwner());
	APawn* Victim   = ActiveVictim.Get();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!IsValid(Attacker) || !IsValid(Victim) || !IsValid(Config))
	{
		return;
	}

	UContextualAnimSceneAsset* DragSceneAsset = Config->ResolveDragLoopSceneAsset(SurfaceType);
	if (!IsValid(DragSceneAsset))
	{
		return;
	}

	UMoverContextualAnimSceneActorComponent* AttackerSceneComp = Attacker->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* VictimSceneComp   = Victim->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(AttackerSceneComp) || !IsValid(VictimSceneComp))
	{
		return;
	}

	FContextualAnimSceneBindings DragBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    DragSceneAsset,
		    FContextualAnimSceneBindingContext(Attacker),
		    FContextualAnimSceneBindingContext(Victim),
		    DragBindings)
		|| !DragBindings.IsValid() || DragBindings.Num() != 2)
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::StartExternalTrajectoryDragCAS failed to build bindings. Asset=%ls",
			*GetNameSafe(DragSceneAsset));
		return;
	}

	if (AttackerSceneComp->StartExternalTrajectoryContextualAnimScene(DragBindings, WallGrindSessionId))
	{
		ActiveDragSceneComp = AttackerSceneComp;
	}
}

void UWallDragSessionComponent::HandleWallGrindDistanceStep(AActor* Target, const FWallGrindDistanceStepSnapshot& Step)
{
	if (Phase != EWallDragPhase::Dragging || Step.SessionId == 0 || Step.SessionId != ActiveWallGrindSessionId)
	{
		return;
	}

	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	UAbilitySystemComponent* SourceASC = AttackerASC.Get();
	UAbilitySystemComponent* TargetASC = VictimASC.Get();
	if (!IsValid(Config))
	{
		return;
	}

	// 1. 结算摩擦步进伤害与负荷 Load
	if (Config->DragTickEffect && IsValid(SourceASC) && IsValid(TargetASC))
	{
		FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
		Context.AddSourceObject(this);
		const FGameplayEffectSpecHandle SpecHandle = SourceASC->MakeOutgoingSpec(Config->DragTickEffect, 1.0f, Context);
		if (SpecHandle.IsValid())
		{
			SourceASC->ApplyGameplayEffectSpecToTarget(*SpecHandle.Data, TargetASC);
		}
	}

	// 2. 沿面局部定向断裂 + 材质区分 GameplayCue + 震屏
	HandleSurfaceStepFeedbackAndDestruction(Step);
}

void UWallDragSessionComponent::HandleSurfaceStepFeedbackAndDestruction(const FWallGrindDistanceStepSnapshot& Step) const
{
	const UWorld* World = GetWorld();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!World || !IsValid(Config))
	{
		return;
	}

	const FVector NormalDir = Step.SurfaceNormal.GetSafeNormal();
	const FVector TangentDir = Step.Tangent.GetSafeNormal();
	EPhysicalSurface DetectedSurface = SurfaceType_Default;

	if (!NormalDir.IsNearlyZero())
	{
		const double ProbeDist = static_cast<double>(Config->DestructionProbeDistance);
		const FVector SweepStart = Step.SurfaceLocation + NormalDir * ProbeDist;
		const FVector SweepEnd   = Step.SurfaceLocation - NormalDir * ProbeDist;

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragSurfaceStepProbe), /*bInTraceComplex=*/false);
		QueryParams.bReturnPhysicalMaterial = true;
		QueryParams.AddIgnoredActor(GetOwner());
		if (const APawn* Victim = ActiveVictim.Get())
		{
			QueryParams.AddIgnoredActor(Victim);
		}

		TArray<FHitResult> ProbeHits;
		World->SweepMultiByObjectType(
			ProbeHits,
			SweepStart,
			SweepEnd,
			FQuat::Identity,
			ObjectParams,
			FCollisionShape::MakeSphere(FMath::Max(Config->DestructionProbeRadius, 10.0f)),
			QueryParams);

		const FVector BreakingVelocity = TangentDir * static_cast<double>(Config->DestructionTangentVelocity)
			+ NormalDir * static_cast<double>(Config->DestructionOutwardVelocity)
			+ FVector::UpVector * static_cast<double>(Config->DestructionUpwardVelocity);

		for (const FHitResult& ProbeHit : ProbeHits)
		{
			if (DetectedSurface == SurfaceType_Default)
			{
				if (const UPhysicalMaterial* PhysMat = ProbeHit.PhysMaterial.Get())
				{
					DetectedSurface = UPhysicalMaterial::DetermineSurfaceType(PhysMat);
				}
			}

			if (!Config->bEnableDestructionStrain)
			{
				continue;
			}

			UGeometryCollectionComponent* Collection = Cast<UGeometryCollectionComponent>(ProbeHit.GetComponent());
			if (!IsValid(Collection) || ProbeHit.Item == INDEX_NONE)
			{
				continue;
			}

			constexpr int32 PropagationDepth  = 0;
			constexpr float PropagationFactor = 0.0f;
			Collection->ApplyExternalStrain(
				ProbeHit.Item,
				Step.SurfaceLocation,
				Config->DestructionStrainRadius,
				PropagationDepth,
				PropagationFactor,
				Config->DestructionExternalStrain);
			Collection->ApplyBreakingLinearVelocity(ProbeHit.Item, BreakingVelocity);
		}
	}

	TriggerGameplayCue(Config->ResolveScrapeCueTag(DetectedSurface), Step.SurfaceLocation, Step.SurfaceNormal);
	PlayCameraShakeOnParticipants(Config->DragStepCameraShakeTag, Config->DragStepCameraShakeScale);
}

void UWallDragSessionComponent::HandleWallGrindEnded(AActor* Target, const EWallGrindEndReason Reason, const FWallGrindEndSnapshot& EndSnapshot)
{
	if (Phase != EWallDragPhase::Dragging || EndSnapshot.SessionId == 0 || EndSnapshot.SessionId != ActiveWallGrindSessionId)
	{
		return;
	}

	UE_LOGF(LogWallDrag, Log,
		"UWallDragSessionComponent::HandleWallGrindEnded SessionId=%llu Reason=%d SurfaceType=%d GroundTransition=%d Traveled=%.1f",
		EndSnapshot.SessionId, static_cast<int32>(Reason), static_cast<int32>(EndSnapshot.SurfaceType),
		EndSnapshot.bPathEndedAtGroundTransition ? 1 : 0, EndSnapshot.TotalTraveledDistance);

	ActiveWallGrindSessionId = 0;
	UnbindWallGrindDelegates();

	if (Reason == EWallGrindEndReason::VictimBrokeFree
		|| Reason == EWallGrindEndReason::CancelledByAuthority
		|| Reason == EWallGrindEndReason::ParticipantInvalid)
	{
		AbortSession(TEXT("WallGrindInterrupted"));
		return;
	}

	// 若沿斜墙向下拖行碰地且配置允许贴地拖行，尝试无缝转入地面 3D 摩擦段。
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	APawn* Attacker = Cast<APawn>(GetOwner());
	APawn* Victim   = ActiveVictim.Get();
	const UWorld* World = GetWorld();

	if (EndSnapshot.bPathEndedAtGroundTransition
		&& EndSnapshot.SurfaceType == ESurfaceDragType::Wall
		&& !bHasTransitionedWallToGround
		&& IsValid(Config)
		&& Config->GroundImpactBehavior == EGroundImpactBehavior::GroundDrag
		&& IsValid(Attacker) && IsValid(Victim) && World != nullptr)
	{
		bHasTransitionedWallToGround = true;
		StopActiveCAS();

		float VictimRadius = 34.0f;
		float VictimHalfHeight = 90.0f;
		GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

		FWallDragSurfaceTraceParams TraceParams = Config->SurfaceTraceParams;
		TraceParams.CapsuleRadius               = VictimRadius;
		TraceParams.CapsuleHalfHeight           = VictimHalfHeight;
		TraceParams.Deceleration                = Config->DragDeceleration;
		TraceParams.MinEntrySpeed               = Config->MinDragEntrySpeed;

		FHitResult SyntheticGroundHit;
		SyntheticGroundHit.bBlockingHit = true;
		SyntheticGroundHit.ImpactPoint  = EndSnapshot.GroundTransitionPoint;
		SyntheticGroundHit.ImpactNormal = EndSnapshot.GroundTransitionNormal.GetSafeNormal();

		const FVector GroundSlideDir = WallDragSurface::ProjectDirectionOntoSurface(
			EndSnapshot.EndTangent,
			SyntheticGroundHit.ImpactNormal,
			EndSnapshot.EndTangent.GetSafeNormal2D(),
			ESurfaceDragType::Ground,
			TraceParams.MaxWallPitchDegrees);
		const AActor* IgnoredActors[2] = { Attacker, Victim };
		FWallDragSurfaceTraceResult GroundTrace;
		if (UMoverTargetingLibrary::TraceWallDragSurfacePathFromHit(
			    World,
			    SyntheticGroundHit,
			    GroundSlideDir * static_cast<double>(Config->MinDragEntrySpeed),
			    GroundSlideDir,
			    TraceParams,
			    IgnoredActors,
			    GroundTrace)
			&& GroundTrace.SurfaceType == ESurfaceDragType::Ground
			&& YanWallGrindPath::ComputeTotalLength(GroundTrace.SurfacePath) >= MinGroundTransitionPathLength)
		{
			if (TransitionToDragging(GroundTrace, SyntheticGroundHit))
			{
				return;
			}
		}
	}

	TransitionToFling(/*bFromSurfaceDrag=*/true, EndSnapshot.SurfaceType, EndSnapshot.EndTangent, EndSnapshot.EndSurfaceNormal);
}

void UWallDragSessionComponent::TransitionToFling(
	const bool bFromSurfaceDrag,
	const ESurfaceDragType SurfaceType,
	const FVector& ForwardOrTangent,
	const FVector& SurfaceNormal)
{
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	APawn* Victim = ActiveVictim.Get();
	if (!IsValid(Config) || !IsValid(Victim))
	{
		AbortSession(TEXT("FlingMissingParticipant"));
		return;
	}

	SetComponentTickEnabled(false);
	Phase                 = EWallDragPhase::Flinging;
	bFlingFromSurfaceDrag = bFromSurfaceDrag;
	bFlingReleased        = false;
	PendingFlingOrigin    = Victim->GetActorLocation();
	PendingFlingNormal    = SurfaceNormal.GetSafeNormal();
	PendingFlingVelocity  = ComputeSafeFlingVelocity(bFromSurfaceDrag, SurfaceType, ForwardOrTangent, SurfaceNormal, Config);

	// 确保先终止 Carry、WallGrind 与 DragLoop CAS，再切入甩飞阶段。
	SendCarryEndEffects(/*bClearPairContact=*/false);
	UnbindWallGrindDelegates();
	if (UWallGrindAuthorityComponent* GrindComp = BoundWallGrindComp.Get(); IsValid(GrindComp) && ActiveWallGrindSessionId != 0)
	{
		GrindComp->StopActivePair(EWallGrindEndReason::CancelledByAuthority);
	}
	ActiveWallGrindSessionId = 0;
	StopActiveCAS();

	UContextualAnimSceneAsset* FlingSceneAsset = Config->ResolveFlingSceneAsset(SurfaceType);
	if (TryStartFlingCAS(FlingSceneAsset, PendingFlingNormal))
	{
		UE_LOGF(LogWallDrag, Log,
			"UWallDragSessionComponent::TransitionToFling preparing Fling CAS. SurfaceDrag=%d Vel=(%.1f,%.1f,%.1f)",
			bFromSurfaceDrag ? 1 : 0, PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);
		return;
	}

	// 空间受阻、无可用 Fling CAS 或无法进入对齐时，直接走物理直甩，绝不吞掉甩飞。
	UE_LOGF(LogWallDrag, Log,
		"UWallDragSessionComponent::TransitionToFling direct physics launch fallback. SurfaceDrag=%d Vel=(%.1f,%.1f,%.1f)",
		bFromSurfaceDrag ? 1 : 0, PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);
	ExecuteFlingRelease();
}

bool UWallDragSessionComponent::TryStartFlingCAS(UContextualAnimSceneAsset* FlingSceneAsset, const FVector& SurfaceNormal)
{
	UWorld* World   = GetWorld();
	APawn* Attacker = Cast<APawn>(GetOwner());
	APawn* Victim   = ActiveVictim.Get();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!World || !IsValid(Attacker) || !IsValid(Victim) || !IsValid(Config) || !IsValid(FlingSceneAsset))
	{
		return false;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComp   = Attacker->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = Victim->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || PrimaryComp == SecondaryComp)
	{
		return false;
	}

	FContextualAnimSceneBindings FlingBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    FlingSceneAsset,
		    FContextualAnimSceneBindingContext(Attacker),
		    FContextualAnimSceneBindingContext(Victim),
		    FlingBindings)
		|| !FlingBindings.IsValid() || FlingBindings.Num() != 2)
	{
		return false;
	}

	const FContextualAnimSceneBinding* AttackerBinding = FlingBindings.GetPrimaryBinding();
	if (!AttackerBinding || AttackerBinding->GetActor() != Attacker)
	{
		return false;
	}

	const FContextualAnimSceneBinding& VictimBinding = FlingBindings.GetBindings()[AttackerBinding == &FlingBindings.GetBindings()[0] ? 1 : 0];
	const UContextualAnimSceneAsset* BoundScene      = FlingBindings.GetSceneAsset();
	const FName AttackerRole                         = FlingBindings.GetRoleFromBinding(*AttackerBinding);
	const FName VictimRole                           = FlingBindings.GetRoleFromBinding(VictimBinding);
	const USkeletalMeshComponent* AttackerMesh       = AttackerBinding->GetSkeletalMeshComponent();
	const USkeletalMeshComponent* VictimMesh         = VictimBinding.GetSkeletalMeshComponent();

	if (!PrimaryComp->CanEnterAlignedScene(BoundScene, AttackerRole)
		|| !SecondaryComp->CanEnterAlignedScene(BoundScene, VictimRole)
		|| !AttackerMesh || !VictimMesh || !AttackerMesh->GetAnimInstance() || !VictimMesh->GetAnimInstance())
	{
		return false;
	}

	const FContextualAnimTrack& AttackerTrack = FlingBindings.GetAnimTrackFromBinding(*AttackerBinding);
	const FContextualAnimTrack& VictimTrack   = FlingBindings.GetAnimTrackFromBinding(VictimBinding);
	const UAnimMontage* AttackerMontage       = Cast<UAnimMontage>(AttackerTrack.Animation);
	const UAnimMontage* VictimMontage         = Cast<UAnimMontage>(VictimTrack.Animation);
	if (!AttackerMontage || !VictimMontage)
	{
		return false;
	}

	const FTransform AttackerInScene = GetTrackRootInScene(AttackerTrack, *AttackerMesh, *Attacker);
	const FTransform VictimInScene   = GetTrackRootInScene(VictimTrack, *VictimMesh, *Victim);

	// 墙角或贴墙结束时可能被墙体阻挡：沿表面外法线逐步外推寻找安全无阻塞对齐位姿。
	FTransform AttackerTarget;
	FTransform VictimTarget;
	bool bFoundClearPose = false;
	const FVector SafeOutwardDir = SurfaceNormal.IsNearlyZero() ? PendingFlingVelocity.GetSafeNormal2D() : SurfaceNormal.GetSafeNormal();
	const int32 MaxAttempts = FMath::Max(Config->FlingWallClearanceMaxAttempts, 0);

	for (int32 Attempt = 0; Attempt <= MaxAttempts; ++Attempt)
	{
		const FVector Nudge = SafeOutwardDir * (static_cast<double>(Attempt) * static_cast<double>(Config->FlingWallClearanceNudgeStep));
		if (!TryCalculateFlingAlignmentTargets(
			    AttackerInScene,
			    VictimInScene,
			    Attacker->GetActorLocation(),
			    Victim->GetActorLocation(),
			    PendingFlingVelocity,
			    Nudge,
			    AttackerTarget,
			    VictimTarget))
		{
			continue;
		}

		if (!IsFlingTransformBlocked(*World, *Attacker, *Victim, AttackerTarget)
			&& !IsFlingTransformBlocked(*World, *Victim, *Attacker, VictimTarget))
		{
			bFoundClearPose = true;
			break;
		}
	}

	if (!bFoundClearPose)
	{
		return false;
	}

	const uint32 SceneId = FlingBindings.GetID();
	const FName AttackerModeName = PrimaryComp->GetMovementModeNameForScene(BoundScene, AttackerRole);
	const FName VictimModeName   = SecondaryComp->GetMovementModeNameForScene(BoundScene, VictimRole);
	const float SchedulingDelaySeconds = UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(Attacker);
	const float AttackerDuration = AttackerMontage->GetPlayLength() / FMath::Max(FMath::Abs(AttackerMontage->RateScale), KINDA_SMALL_NUMBER);
	const float VictimDuration   = VictimMontage->GetPlayLength() / FMath::Max(FMath::Abs(VictimMontage->RateScale), KINDA_SMALL_NUMBER);
	const float DurationSeconds  = FMath::Max(AttackerDuration, VictimDuration) + SchedulingDelaySeconds + 1.0f;

	if (!PrimaryComp->BeginAlignedScenePreparation(SceneId, AttackerModeName, AttackerTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		return false;
	}
	if (!SecondaryComp->BeginAlignedScenePreparation(SceneId, VictimModeName, VictimTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		return false;
	}

	PendingFlingBindings      = MoveTemp(FlingBindings);
	PendingFlingPrimaryComp   = PrimaryComp;
	PendingFlingSecondaryComp = SecondaryComp;
	PendingFlingBindings.FindBindingByActor(Attacker)->GetContext().SetExternalTransform(PrimaryComp->AlignmentOffset * AttackerTarget);
	PendingFlingBindings.FindBindingByActor(Victim)->GetContext().SetExternalTransform(SecondaryComp->AlignmentOffset * VictimTarget);

	FlingAlignmentDeadline = World->GetTimeSeconds() + FlingAlignmentTimeoutSeconds;
	World->GetTimerManager().SetTimer(FlingAlignmentTimer, this, &ThisClass::PollFlingAlignment, FlingAlignmentPollIntervalSeconds, FlingAlignmentTimerParams);
	return true;
}

void UWallDragSessionComponent::PollFlingAlignment()
{
	if (Phase != EWallDragPhase::Flinging)
	{
		CancelPendingFlingAlignment();
		return;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComp   = PendingFlingPrimaryComp.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingFlingSecondaryComp.Get();
	const uint32 SceneId = PendingFlingBindings.GetID();
	const UWorld* World  = GetWorld();

	if (IsValid(PrimaryComp) && IsValid(SecondaryComp)
		&& PrimaryComp->IsAlignedForScene(SceneId) && SecondaryComp->IsAlignedForScene(SceneId))
	{
		if (World)
		{
			World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
		}

		FContextualAnimSceneBindings ReadyBindings = MoveTemp(PendingFlingBindings);
		PendingFlingBindings.Reset();
		PendingFlingPrimaryComp.Reset();
		PendingFlingSecondaryComp.Reset();
		FlingAlignmentDeadline = 0.0;

		if (!PrimaryComp->IsInActiveScene() && !SecondaryComp->IsInActiveScene()
			&& PrimaryComp->StartPreparedContextualAnimScene(ReadyBindings))
		{
			ActiveFlingSceneComp = PrimaryComp;
			PrimaryComp->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnFlingCASLeftScene);
			const float ReleaseDelay = ActiveConfig.IsValid() ? ActiveConfig->FlingReleaseDelaySeconds : 0.42f;
			ScheduleFlingRelease(ReleaseDelay);
			return;
		}

		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		SecondaryComp->CancelAlignedScenePreparation(SceneId);
		ExecuteFlingRelease();
		return;
	}

	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || !World || World->GetTimeSeconds() >= FlingAlignmentDeadline)
	{
		UE_LOGF(LogWallDrag, Warning, "UWallDragSessionComponent::PollFlingAlignment timed out -> fallback direct launch. SceneId=%u", SceneId);
		CancelPendingFlingAlignment();
		ExecuteFlingRelease();
	}
}

void UWallDragSessionComponent::CancelPendingFlingAlignment()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
	}

	const uint32 SceneId = PendingFlingBindings.GetID();
	PendingFlingBindings.Reset();
	FlingAlignmentDeadline = 0.0;

	UMoverContextualAnimSceneActorComponent* PrimaryComp   = PendingFlingPrimaryComp.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingFlingSecondaryComp.Get();
	PendingFlingPrimaryComp.Reset();
	PendingFlingSecondaryComp.Reset();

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

void UWallDragSessionComponent::ScheduleFlingRelease(const float DelaySeconds)
{
	if (DelaySeconds <= KINDA_SMALL_NUMBER)
	{
		ExecuteFlingRelease();
		return;
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(FlingReleaseTimer, this, &ThisClass::ExecuteFlingRelease, DelaySeconds, false);
	}
	else
	{
		ExecuteFlingRelease();
	}
}

void UWallDragSessionComponent::OnFlingCASLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
{
	if (Phase == EWallDragPhase::Flinging && !bFlingReleased && SceneActorComponent == ActiveFlingSceneComp.Get())
	{
		ExecuteFlingRelease();
	}
}

void UWallDragSessionComponent::ExecuteFlingRelease()
{
	if (bFlingReleased || Phase != EWallDragPhase::Flinging)
	{
		return;
	}
	bFlingReleased = true;

	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingReleaseTimer);
	}

	CancelPendingFlingAlignment();
	StopActiveCAS();
	ClearPairContacts();

	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	UMoverComponent* TargetMover           = VictimMover.Get();
	UAbilitySystemComponent* SourceASC     = AttackerASC.Get();
	UAbilitySystemComponent* TargetASC     = VictimASC.Get();

	// 释放前先移除抓取与眩晕限制，确保守方击飞入空后可正常触发 Break 空中卸力。
	RemoveVictimControlEffects();

	if (IsValid(Config))
	{
		if (IsValid(TargetMover) && Config->NoLandingDurationSeconds > 0.0f)
		{
			UMoverAuthorityLibrary::ApplyNoLanding(TargetMover, Config->NoLandingDurationSeconds);
		}

		if (IsValid(SourceASC) && IsValid(TargetASC))
		{
			if (Config->FlingLaunchEffect)
			{
				UMoverGameplayLibrary::ApplyLaunchEffectToTarget(SourceASC, TargetASC, Config->FlingLaunchEffect, PendingFlingVelocity);
			}
			else if (IsValid(TargetMover))
			{
				UMoverAuthorityLibrary::ApplyChaosVelocity(TargetMover, PendingFlingVelocity, /*bOverrideVelocity=*/true, /*bScheduleForSync=*/true);
			}

			const TSubclassOf<UGameplayEffect> DamageEffectClass = bFlingFromSurfaceDrag
				? Config->FlingDamageWallEffect
				: Config->FlingDamageAirEffect;
			if (DamageEffectClass)
			{
				FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
				Context.AddSourceObject(this);
				const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(DamageEffectClass, 1.0f, Context);
				if (Spec.IsValid())
				{
					SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
				}
			}

			if (Config->ImmunityEffect)
			{
				FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
				Context.AddSourceObject(this);
				const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(Config->ImmunityEffect, 1.0f, Context);
				if (Spec.IsValid())
				{
					SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
				}
			}
		}

		TriggerGameplayCue(Config->FlingCueTag, PendingFlingOrigin, PendingFlingNormal);
		PlayCameraShakeOnParticipants(Config->FlingCameraShakeTag, Config->FlingCameraShakeScale);
	}

	UE_LOGF(LogWallDrag, Log, "UWallDragSessionComponent::ExecuteFlingRelease completed. SurfaceDrag=%d Vel=(%.1f,%.1f,%.1f)",
		bFlingFromSurfaceDrag ? 1 : 0, PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);

	CleanupSessionInternal(/*bWasAborted=*/false);
}

void UWallDragSessionComponent::StopActiveCAS()
{
	auto ForceStopSceneComponent = [](UMoverContextualAnimSceneActorComponent* Comp)
	{
		if (IsValid(Comp) && Comp->IsInActiveScene())
		{
			Comp->ForceLeaveActiveScene();
		}
	};

	UMoverContextualAnimSceneActorComponent* DragComp = ActiveDragSceneComp.Get();
	ActiveDragSceneComp.Reset();
	ForceStopSceneComponent(DragComp);

	UMoverContextualAnimSceneActorComponent* FlingComp = ActiveFlingSceneComp.Get();
	if (IsValid(FlingComp))
	{
		FlingComp->OnLeftSceneDelegate.RemoveDynamic(this, &ThisClass::OnFlingCASLeftScene);
	}
	ActiveFlingSceneComp.Reset();
	ForceStopSceneComponent(FlingComp);

	// 兜底检查攻守双方各自 CAS 组件：即使发起方提前离场导致主组件 IsInActiveScene 为 false，也必须确保守方彻底离场不残留。
	if (const AActor* Attacker = GetOwner())
	{
		ForceStopSceneComponent(Attacker->FindComponentByClass<UMoverContextualAnimSceneActorComponent>());
	}
	if (const APawn* Victim = ActiveVictim.Get())
	{
		ForceStopSceneComponent(Victim->FindComponentByClass<UMoverContextualAnimSceneActorComponent>());
	}
}

void UWallDragSessionComponent::BindSafetyListeners(APawn& Attacker, APawn& Victim)
{
	UnbindSafetyListeners();

	Attacker.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);
	Victim.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);

	if (UYanHealthComponent* AttackerHealth = UYanHealthComponent::FindHealthComponent(&Attacker))
	{
		BoundAttackerHealth = AttackerHealth;
		AttackerHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	if (UYanHealthComponent* VictimHealth = UYanHealthComponent::FindHealthComponent(&Victim))
	{
		BoundVictimHealth = VictimHealth;
		VictimHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}

	if (UAbilitySystemComponent* SourceASC = AttackerASC.Get())
	{
		AttackerGrabbedTagHandle = SourceASC->RegisterGameplayTagEvent(Status_Grabbed, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnAttackerInterruptTagChanged);
		AttackerClinchTagHandle = SourceASC->RegisterGameplayTagEvent(Mover_IsClinched, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnAttackerInterruptTagChanged);
	}
}

void UWallDragSessionComponent::UnbindSafetyListeners()
{
	if (AActor* Attacker = GetOwner(); IsValid(Attacker))
	{
		Attacker->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
	}
	if (APawn* Victim = ActiveVictim.Get(); IsValid(Victim))
	{
		Victim->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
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
		if (AttackerGrabbedTagHandle.IsValid())
		{
			SourceASC->RegisterGameplayTagEvent(Status_Grabbed, EGameplayTagEventType::NewOrRemoved).Remove(AttackerGrabbedTagHandle);
		}
		if (AttackerClinchTagHandle.IsValid())
		{
			SourceASC->RegisterGameplayTagEvent(Mover_IsClinched, EGameplayTagEventType::NewOrRemoved).Remove(AttackerClinchTagHandle);
		}
	}
	AttackerGrabbedTagHandle.Reset();
	AttackerClinchTagHandle.Reset();
}

void UWallDragSessionComponent::BindWallGrindDelegates(UWallGrindAuthorityComponent& GrindComp)
{
	UnbindWallGrindDelegates();
	BoundWallGrindComp     = &GrindComp;
	WallGrindStartedHandle = GrindComp.OnPairStarted.AddUObject(this, &ThisClass::HandleWallGrindStarted);
	WallGrindStepHandle    = GrindComp.OnPairDistanceStep.AddUObject(this, &ThisClass::HandleWallGrindDistanceStep);
	WallGrindEndedHandle   = GrindComp.OnPairEnded.AddUObject(this, &ThisClass::HandleWallGrindEnded);
}

void UWallDragSessionComponent::UnbindWallGrindDelegates()
{
	if (UWallGrindAuthorityComponent* GrindComp = BoundWallGrindComp.Get())
	{
		if (WallGrindStartedHandle.IsValid())
		{
			GrindComp->OnPairStarted.Remove(WallGrindStartedHandle);
		}
		if (WallGrindStepHandle.IsValid())
		{
			GrindComp->OnPairDistanceStep.Remove(WallGrindStepHandle);
		}
		if (WallGrindEndedHandle.IsValid())
		{
			GrindComp->OnPairEnded.Remove(WallGrindEndedHandle);
		}
	}
	WallGrindStartedHandle.Reset();
	WallGrindStepHandle.Reset();
	WallGrindEndedHandle.Reset();
	BoundWallGrindComp.Reset();
}

void UWallDragSessionComponent::ApplySessionStartEffects(APawn& Attacker, APawn& Victim)
{
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	UAbilitySystemComponent* SourceASC = AttackerASC.Get();
	UAbilitySystemComponent* TargetASC = VictimASC.Get();
	if (!IsValid(Config))
	{
		return;
	}

	if (IsValid(SourceASC))
	{
		if (Config->AttackerActiveEffect)
		{
			FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
			Context.AddSourceObject(this);
			const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(Config->AttackerActiveEffect, 1.0f, Context);
			if (Spec.IsValid())
			{
				const FActiveGameplayEffectHandle Handle = SourceASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
				if (Handle.IsValid())
				{
					AttackerOwnedEffectHandles.Add(Handle);
				}
			}
		}
		else
		{
			SourceASC->AddLooseGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active, 1, WallDragLooseTagRep);
			bOwnsLooseAttackerActiveTag = true;
		}
	}

	if (IsValid(TargetASC))
	{
		const auto ApplyToVictim = [&](const TSubclassOf<UGameplayEffect>& EffectClass) -> FActiveGameplayEffectHandle
		{
			if (!EffectClass)
			{
				return FActiveGameplayEffectHandle();
			}
			UAbilitySystemComponent* InstigatorASC = IsValid(SourceASC) ? SourceASC : TargetASC;
			FGameplayEffectContextHandle Context = InstigatorASC->MakeEffectContext();
			Context.AddSourceObject(this);
			const FGameplayEffectSpecHandle Spec = InstigatorASC->MakeOutgoingSpec(EffectClass, 1.0f, Context);
			if (!Spec.IsValid())
			{
				return FActiveGameplayEffectHandle();
			}
			const FActiveGameplayEffectHandle Handle = InstigatorASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
			if (Handle.IsValid())
			{
				VictimControlEffectHandles.Add(Handle);
			}
			return Handle;
		};

		VictimStunEffectHandle = ApplyToVictim(Config->StunEffect);
		ApplyToVictim(Config->GrabbedEffect);

		if (!TargetASC->HasMatchingGameplayTag(Status_Grabbed))
		{
			TargetASC->AddLooseGameplayTag(Status_Grabbed, 1, WallDragLooseTagRep);
			bOwnsLooseVictimGrabbedTag = true;
		}
	}
}

void UWallDragSessionComponent::RemoveVictimControlEffects()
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
		if (bOwnsLooseVictimGrabbedTag)
		{
			TargetASC->RemoveLooseGameplayTag(Status_Grabbed, 1, WallDragLooseTagRep);
		}
	}
	VictimControlEffectHandles.Reset();
	VictimStunEffectHandle = FActiveGameplayEffectHandle();
	bOwnsLooseVictimGrabbedTag = false;
}

void UWallDragSessionComponent::RemoveAllOwnedEffectsAndTags()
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
		if (bOwnsLooseAttackerActiveTag)
		{
			SourceASC->RemoveLooseGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active, 1, WallDragLooseTagRep);
		}
	}
	AttackerOwnedEffectHandles.Reset();
	bOwnsLooseAttackerActiveTag = false;
}

void UWallDragSessionComponent::ApplyCameraPerspectiveOverrides(APawn& Attacker, APawn& Victim)
{
	ClearCameraPerspectiveOverrides();
	const UWallDragConfigDataAsset* Config = ActiveConfig.Get();
	if (!IsValid(Config))
	{
		return;
	}

	if (!Config->bAttackerKeepPreferredPerspective)
	{
		if (UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(&Attacker))
		{
			AttackerCameraComp = CamComp;
			AttackerPerspectiveHandle = CamComp->PushPerspectiveOverride(
				ECameraPerspective::ThirdPerson,
				Config->CameraPerspectiveOverridePriority,
				this);
		}
	}

	if (Config->bVictimForceThirdPerson)
	{
		if (UCameraStateComponent* CamComp = UCameraStateComponent::FindCameraStateComponent(&Victim))
		{
			VictimCameraComp = CamComp;
			VictimPerspectiveHandle = CamComp->PushPerspectiveOverride(
				ECameraPerspective::ThirdPerson,
				Config->CameraPerspectiveOverridePriority,
				this);
		}
	}
}

void UWallDragSessionComponent::ClearCameraPerspectiveOverrides()
{
	if (AttackerPerspectiveHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = AttackerCameraComp.Get())
		{
			CamComp->PopPerspectiveOverride(AttackerPerspectiveHandle);
		}
		AttackerPerspectiveHandle = FCameraShotHandle();
	}
	AttackerCameraComp.Reset();

	if (VictimPerspectiveHandle.IsValid())
	{
		if (UCameraStateComponent* CamComp = VictimCameraComp.Get())
		{
			CamComp->PopPerspectiveOverride(VictimPerspectiveHandle);
		}
		VictimPerspectiveHandle = FCameraShotHandle();
	}
	VictimCameraComp.Reset();
}

void UWallDragSessionComponent::SendCarryEndEffects(const bool bClearPairContact)
{
	if (ActiveCarrySessionId == 0)
	{
		return;
	}

	const uint64 EndingSessionId = ActiveCarrySessionId;
	ActiveCarrySessionId = 0;

	const auto SendEnd = [EndingSessionId, bClearPairContact, Seq = ++CarryUpdateSequence](UMoverComponent* Mover, const EWallDragCarryRole Role)
	{
		if (!IsValid(Mover))
		{
			return;
		}
		FWallDragCarryControlEffect EndEffect;
		EndEffect.SessionId              = EndingSessionId;
		EndEffect.Role                   = Role;
		EndEffect.UpdateSequence         = Seq;
		EndEffect.bEndSession            = true;
		EndEffect.bClearPairContactOnEnd = bClearPairContact;
		UE::YanMover::WallDrag::SubmitCarryControlEffect(*Mover, EndEffect);
	};

	SendEnd(AttackerMover.Get(), EWallDragCarryRole::Attacker);
	SendEnd(VictimMover.Get(), EWallDragCarryRole::Victim);
}

void UWallDragSessionComponent::ClearPairContacts()
{
	FWallDragPairContactEffect ClearEffect;
	ClearEffect.bClear = true;
	if (UMoverComponent* PrimaryMover = AttackerMover.Get(); IsValid(PrimaryMover))
	{
		UE::YanMover::WallDrag::SubmitPairContactEffect(*PrimaryMover, ClearEffect);
	}
	if (UMoverComponent* TargetMover = VictimMover.Get(); IsValid(TargetMover))
	{
		UE::YanMover::WallDrag::SubmitPairContactEffect(*TargetMover, ClearEffect);
	}
}

void UWallDragSessionComponent::CleanupSessionInternal(const bool bWasAborted)
{
	SetComponentTickEnabled(false);

	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
		World->GetTimerManager().ClearTimer(FlingReleaseTimer);
	}

	CancelPendingFlingAlignment();
	UnbindWallGrindDelegates();

	if (ActiveWallGrindSessionId != 0)
	{
		ActiveWallGrindSessionId = 0;
		if (UWallGrindAuthorityComponent* GrindComp = UWallGrindAuthorityComponent::FindOrCreate(GetOwner()); IsValid(GrindComp))
		{
			GrindComp->StopActivePair(EWallGrindEndReason::CancelledByAuthority);
		}
	}

	SendCarryEndEffects(/*bClearPairContact=*/true);
	ClearPairContacts();
	StopActiveCAS();
	RemoveAllOwnedEffectsAndTags();
	ClearCameraPerspectiveOverrides();
	UnbindSafetyListeners();

	ActiveVictim.Reset();
	ActiveConfig.Reset();
	AttackerMover.Reset();
	VictimMover.Reset();
	AttackerASC.Reset();
	VictimASC.Reset();
	bHasTransitionedWallToGround = false;
	bFlingReleased               = false;
	Phase                        = EWallDragPhase::Idle;

	OnSessionFinished.Broadcast(bWasAborted);
}

void UWallDragSessionComponent::TriggerGameplayCue(const FGameplayTag& CueTag, const FVector& Location, const FVector& Normal) const
{
	UAbilitySystemComponent* SourceASC = AttackerASC.Get();
	if (!CueTag.IsValid() || !IsValid(SourceASC))
	{
		return;
	}

	FGameplayCueParameters CueParams;
	CueParams.Location     = Location;
	CueParams.Normal       = Normal;
	CueParams.Instigator   = GetOwner();
	CueParams.EffectCauser = GetOwner();
	SourceASC->ExecuteGameplayCue(CueTag, CueParams);
}

void UWallDragSessionComponent::PlayCameraShakeOnParticipants(const FGameplayTag& ShakeTag, const float Scale) const
{
	if (!ShakeTag.IsValid() || Scale <= 0.0f)
	{
		return;
	}

	if (UCameraStateComponent* AttackerCam = UCameraStateComponent::FindCameraStateComponent(GetOwner()))
	{
		AttackerCam->PlayCameraShakeByTag(ShakeTag, Scale);
	}
	if (const APawn* Victim = ActiveVictim.Get())
	{
		if (UCameraStateComponent* VictimCam = UCameraStateComponent::FindCameraStateComponent(Victim))
		{
			VictimCam->PlayCameraShakeByTag(ShakeTag, Scale);
		}
	}
}

void UWallDragSessionComponent::OnParticipantEndPlay(AActor* Actor, const EEndPlayReason::Type Reason)
{
	AbortSession(TEXT("ParticipantEndPlay"));
}

void UWallDragSessionComponent::OnParticipantDeathStarted(AActor* OwningActor)
{
	AbortSession(TEXT("ParticipantDeath"));
}

void UWallDragSessionComponent::OnAttackerInterruptTagChanged(const FGameplayTag Tag, const int32 NewCount)
{
	if (NewCount > 0 && Phase != EWallDragPhase::Idle)
	{
		AbortSession(TEXT("AttackerInterruptedByThirdParty"));
	}
}
