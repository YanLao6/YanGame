#include "WallDrag/States/WallDragStateTypes.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragStateTypes)

namespace
{
	uint64 GWallDragMoverSessionCounter = 0;

	FVector ClampLaunchUpwardSpeed(const FVector& RawDirection, const double TargetSpeed, const double MaxUpSpeed)
	{
		const FVector UnitDir = RawDirection.GetSafeNormal();
		if (UnitDir.IsNearlyZero() || TargetSpeed <= UE_SMALL_NUMBER)
		{
			return FVector::ForwardVector * TargetSpeed;
		}

		FVector Velocity = UnitDir * TargetSpeed;
		if (MaxUpSpeed >= 0.0 && Velocity.Z > MaxUpSpeed)
		{
			const double ClampedZ = MaxUpSpeed;
			const double RemainingHorizSq = FMath::Max(0.0, TargetSpeed * TargetSpeed - ClampedZ * ClampedZ);
			const FVector HorizDir = UnitDir.GetSafeNormal2D();
			if (!HorizDir.IsNearlyZero())
			{
				Velocity = HorizDir * FMath::Sqrt(RemainingHorizSq) + FVector(0.0, 0.0, ClampedZ);
			}
			else
			{
				Velocity.Z = ClampedZ;
			}
		}
		return Velocity;
	}

	FTransform GetTrackRootInSceneLocal(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.0f);
	}
}

namespace WallDragMath
{
	EWallDragWallSide ComputeWallSide(const FVector& Tangent, const FVector& SurfaceNormal)
	{
		const FVector UnitTangent = Tangent.GetSafeNormal();
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		if (UnitTangent.IsNearlyZero() || UnitNormal.IsNearlyZero())
		{
			return EWallDragWallSide::LeftWall;
		}

		const FVector RightOfMove = FVector::CrossProduct(FVector::UpVector, UnitTangent).GetSafeNormal();
		if (RightOfMove.IsNearlyZero())
		{
			return EWallDragWallSide::LeftWall;
		}

		return FVector::DotProduct(UnitNormal, RightOfMove) >= 0.0
			? EWallDragWallSide::LeftWall
			: EWallDragWallSide::RightWall;
	}

	float GetCameraWallSideSign(const EWallDragWallSide WallSide)
	{
		return WallSide == EWallDragWallSide::LeftWall ? -1.0f : 1.0f;
	}

	UContextualAnimSceneAsset* ResolveMirroredSceneAsset(const EWallDragWallSide WallSide, UContextualAnimSceneAsset* LeftWallAsset, UContextualAnimSceneAsset* RightWallAsset)
	{
		if (WallSide == EWallDragWallSide::RightWall)
		{
			return IsValid(RightWallAsset) ? RightWallAsset : LeftWallAsset;
		}
		return IsValid(LeftWallAsset) ? LeftWallAsset : RightWallAsset;
	}

	EWallDragCarryImpactDecision EvaluateCarryImpactDecision(const ESurfaceDragType SurfaceType, const EGroundImpactBehavior GroundBehavior, const bool bHasValidSurfacePath, const bool bHasGroundSceneOrFallback)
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

	void ComputeSurfaceFrameFormationOffsets(const ESurfaceDragType SurfaceType,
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
		OutVictimOffset = FVector::ZeroVector;
		OutAttackerYawOffset = ConfigAttackerYawOffset;
		OutVictimYawOffset = ConfigVictimYawOffset;

		if (SurfaceType == ESurfaceDragType::Ground)
		{
			OutAttackerOffset = FVector(
				static_cast<double>(GroundTrailingOffset),
				0.0,
				static_cast<double>(GroundLateralOffset));
			return;
		}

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
				const double ClampedDist = FMath::Clamp(SceneHorizDist, 36.0, 96.0);
				NormalOffset = FMath::Max(ClampedDist * 0.85, 34.0) + static_cast<double>(FMath::Max(WallNormalGap, 0.0f));
				TangentOffset = -FMath::Clamp(ClampedDist * 0.35, 10.0, 40.0);
				LateralOffset = FMath::Clamp(RelativeInScene.Z, -30.0, 30.0);
			}
		}

		OutAttackerOffset = FVector(TangentOffset, NormalOffset, LateralOffset);
	}

	FVector ComputeSafeFlingVelocity(const bool bFromSurfaceDrag,
	                                 const ESurfaceDragType SurfaceType,
	                                 const FVector& ForwardOrTangent,
	                                 const FVector& SurfaceNormal,
	                                 const FWallDragFlingMathConfig& Config)
	{
		const double WallSpeed = static_cast<double>(Config.FlingWallLaunchSpeed);
		const double AirSpeed = static_cast<double>(Config.FlingAirLaunchSpeed);
		const double MaxUpSpeed = static_cast<double>(Config.MaxFlingUpwardSpeed);

		const FVector SafeForward = ForwardOrTangent.GetSafeNormal();
		const FVector SafeNormal = SurfaceNormal.GetSafeNormal();

		if (!bFromSurfaceDrag)
		{
			const double FwdWeight = static_cast<double>(Config.FlingAirForwardWeight);
			const double UpWeight = static_cast<double>(Config.FlingAirUpwardWeight);
			const FVector HorizontalFwd = SafeForward.GetSafeNormal2D().IsNearlyZero() ? FVector::ForwardVector : SafeForward.GetSafeNormal2D();
			const FVector LaunchDir = (HorizontalFwd * FwdWeight + FVector::UpVector * UpWeight).GetSafeNormal();
			return ClampLaunchUpwardSpeed(LaunchDir, AirSpeed, MaxUpSpeed);
		}

		if (SurfaceType == ESurfaceDragType::Ceiling)
		{
			const FVector OutNormal = SafeNormal.IsNearlyZero() ? -FVector::UpVector : SafeNormal;
			const FVector Tangent = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
			const double TanWeight = static_cast<double>(Config.FlingWallTangentWeight);
			const double OutWeight = FMath::Max(static_cast<double>(Config.FlingWallOutwardWeight), 0.70);
			FVector LaunchDir = (Tangent * TanWeight + OutNormal * OutWeight).GetSafeNormal();
			if (FVector::DotProduct(LaunchDir, OutNormal) < 0.35)
			{
				LaunchDir = (LaunchDir + OutNormal * 0.65).GetSafeNormal();
			}
			return LaunchDir * AirSpeed;
		}

		if (SurfaceType == ESurfaceDragType::Ground)
		{
			const FVector OutNormal = SafeNormal.IsNearlyZero() ? FVector::UpVector : SafeNormal;
			const FVector Tangent = SafeForward.IsNearlyZero() ? FVector::ForwardVector : SafeForward;
			const double TanWeight = static_cast<double>(Config.FlingGroundTangentWeight);
			const double OutWeight = static_cast<double>(Config.FlingGroundOutwardWeight);
			FVector LaunchDir = (Tangent * TanWeight + OutNormal * OutWeight).GetSafeNormal();
			if (FVector::DotProduct(LaunchDir, OutNormal) < 0.15)
			{
				LaunchDir = (LaunchDir + OutNormal * 0.30).GetSafeNormal();
			}

			FVector Velocity = ClampLaunchUpwardSpeed(LaunchDir, WallSpeed, MaxUpSpeed);
			if (FVector::DotProduct(Velocity.GetSafeNormal(), OutNormal) < 0.15)
			{
				const FVector MinClearDir = (Tangent * 0.96 + OutNormal * 0.28).GetSafeNormal();
				Velocity = MinClearDir * WallSpeed;
			}
			return Velocity;
		}

		const FVector OutNormal = SafeNormal.IsNearlyZero() ? FVector::RightVector : SafeNormal;
		const FVector Tangent2D = SafeForward.GetSafeNormal2D().IsNearlyZero()
			? FVector::CrossProduct(FVector::UpVector, OutNormal).GetSafeNormal()
			: SafeForward.GetSafeNormal2D();
		const double TanWeight = static_cast<double>(Config.FlingWallTangentWeight);
		const double OutWeight = static_cast<double>(Config.FlingWallOutwardWeight);
		const double UpWeight = static_cast<double>(Config.FlingWallUpwardWeight);

		FVector LaunchDir = (Tangent2D * TanWeight + OutNormal * OutWeight + FVector::UpVector * UpWeight).GetSafeNormal();
		if (LaunchDir.IsNearlyZero())
		{
			LaunchDir = OutNormal;
		}
		else if (FVector::DotProduct(LaunchDir, OutNormal) < 0.25)
		{
			const double Deficit = 0.35 - FVector::DotProduct(LaunchDir, OutNormal);
			LaunchDir = (LaunchDir + OutNormal * (Deficit + 0.15)).GetSafeNormal();
		}

		FVector Velocity = ClampLaunchUpwardSpeed(LaunchDir, WallSpeed, MaxUpSpeed);
		if (FVector::DotProduct(Velocity.GetSafeNormal(), OutNormal) < 0.25)
		{
			const FVector SafeDir = (Velocity.GetSafeNormal() + OutNormal * 0.35).GetSafeNormal();
			Velocity = ClampLaunchUpwardSpeed(SafeDir, WallSpeed, MaxUpSpeed);
		}
		return Velocity;
	}
}

namespace WallDragMoverUtils
{
	uint64 AllocateWallDragMoverSessionId()
	{
		if (++GWallDragMoverSessionCounter == 0)
		{
			++GWallDragMoverSessionCounter;
		}
		return GWallDragMoverSessionCounter;
	}

	void GetPawnCapsuleDimensions(const APawn& Pawn, float& OutRadius, float& OutHalfHeight)
	{
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn.GetRootComponent()))
		{
			OutRadius = Capsule->GetScaledCapsuleRadius();
			OutHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			return;
		}
		OutRadius = 34.0f;
		OutHalfHeight = 90.0f;
	}

	void SendCarryEndEffects(UMoverComponent* AttackerMover, UMoverComponent* VictimMover, const uint64 CarrySessionId, uint32& InOutSequence, const bool bClearPairContact, const int32 TargetServerFrame)
	{
		if (CarrySessionId == 0)
		{
			return;
		}

		const uint32 Seq = ++InOutSequence;
		const auto SendEnd = [CarrySessionId, bClearPairContact, TargetServerFrame, Seq](UMoverComponent* Mover, const EWallDragCarryRole Role)
		{
			if (!IsValid(Mover))
			{
				return;
			}
			FWallDragCarryControlEffect EndEffect;
			EndEffect.SessionId = CarrySessionId;
			EndEffect.Role = Role;
			EndEffect.UpdateSequence = Seq;
			EndEffect.bEndSession = true;
			EndEffect.bClearPairContactOnEnd = bClearPairContact;
			UE::YanMover::WallDrag::SubmitCarryControlEffect(*Mover, EndEffect, TargetServerFrame);
		};

		SendEnd(AttackerMover, EWallDragCarryRole::Attacker);
		SendEnd(VictimMover, EWallDragCarryRole::Victim);
	}

	void ClearPairContacts(UMoverComponent* AttackerMover, UMoverComponent* VictimMover, const uint64 PairContactSessionId, const int32 TargetServerFrame, const float ExtraDelaySeconds)
	{
		FWallDragPairContactEffect ClearEffect;
		ClearEffect.SessionId = PairContactSessionId;
		ClearEffect.bClear = true;
		if (IsValid(AttackerMover))
		{
			UE::YanMover::WallDrag::SubmitPairContactEffect(*AttackerMover, ClearEffect, TargetServerFrame, ExtraDelaySeconds);
		}
		if (IsValid(VictimMover))
		{
			UE::YanMover::WallDrag::SubmitPairContactEffect(*VictimMover, ClearEffect, TargetServerFrame, ExtraDelaySeconds);
		}
	}

	void ForceStopParticipantsCAS(AActor* Attacker, AActor* Victim)
	{
		const auto ForceStopComp = [](AActor* Participant)
		{
			if (!IsValid(Participant))
			{
				return;
			}
			if (UMoverContextualAnimSceneActorComponent* Comp = Participant->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
				IsValid(Comp) && Comp->IsInActiveScene())
			{
				Comp->ForceLeaveActiveScene();
			}
		};

		ForceStopComp(Attacker);
		ForceStopComp(Victim);
	}

	bool TryExtractSceneFrameZeroRoots(UContextualAnimSceneAsset* SceneAsset, APawn& Attacker, APawn& Victim, FTransform& OutAttackerInScene, FTransform& OutVictimInScene)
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

		OutAttackerInScene = GetTrackRootInSceneLocal(TempBindings.GetAnimTrackFromBinding(*AttackerBinding), *AttackerMesh, Attacker);
		OutVictimInScene = GetTrackRootInSceneLocal(TempBindings.GetAnimTrackFromBinding(VictimBinding), *VictimMesh, Victim);
		return !OutAttackerInScene.ContainsNaN() && !OutVictimInScene.ContainsNaN();
	}
}
