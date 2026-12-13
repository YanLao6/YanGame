#include "WallDrag/WallDragTargetingFilter.h"

#include "Abilities/YanBlockAbility.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Clinch/YanClinchAuthorityComponent.h"
#include "Domain/DomainExpansionComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "ModularTeamSubsystem.h"
#include "MoverComponent.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "Types/TargetingSystemTypes.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragTargetingFilter)

namespace
{
	FVector GetHorizontalAimForward(const APawn& Pawn)
	{
		if (Pawn.GetController() != nullptr)
		{
			const FVector ControlForward = Pawn.GetControlRotation().Vector().GetSafeNormal2D();
			if (!ControlForward.IsNearlyZero())
			{
				return ControlForward;
			}
		}

		const FVector ActorForward = Pawn.GetActorForwardVector().GetSafeNormal2D();
		return ActorForward.IsNearlyZero() ? FVector::ForwardVector : ActorForward;
	}

	bool IsPawnDeadOrDying(const APawn& Pawn)
	{
		const UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(&Pawn);
		return IsValid(HealthComp) && HealthComp->IsDeadOrDying();
	}
}

bool UWallDragTargetingFilter::ShouldFilterCandidate(const APawn* Primary, const APawn* Candidate) const
{
	if (!IsValid(Primary) || !IsValid(Candidate) || Primary == Candidate)
	{
		return true;
	}

	if (IsPawnDeadOrDying(*Primary) || IsPawnDeadOrDying(*Candidate))
	{
		return true;
	}

	if (bPlayersOnly && !Candidate->IsPlayerControlled() && (Primary->HasAuthority() || Candidate->GetPlayerState() == nullptr))
	{
		return true;
	}

	// 仅对服务端上由远端网络玩家控制的 Pawn 启用延迟宽限，避免单机房主或服务端 AI 误吃网络宽限。
	const bool bUseServerLeeway = Primary->HasAuthority() && Primary->IsPlayerControlled() && !Primary->IsLocallyControlled();
	const float EffectiveRange = bUseServerLeeway ? RemoteAuthorityRangeCm : RangeCm;
	const float EffectiveHalfAngle = bUseServerLeeway ? RemoteAuthorityMaxHalfAngleDegrees : MaxHalfAngleDegrees;

	const FVector Delta = Candidate->GetActorLocation() - Primary->GetActorLocation();
	if (FMath::Abs(Delta.Z) > MaxVerticalDeltaCm)
	{
		return true;
	}

	if (Delta.SizeSquared2D() > FMath::Square(static_cast<double>(EffectiveRange)))
	{
		return true;
	}

	const FVector Direction2D = Delta.GetSafeNormal2D();
	if (!Direction2D.IsNearlyZero())
	{
		const FVector AimForward = GetHorizontalAimForward(*Primary);
		const double MinForwardDot = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(EffectiveHalfAngle)));
		if (FVector::DotProduct(AimForward, Direction2D) < MinForwardDot)
		{
			return true;
		}
	}

	const UWorld* World = Primary->GetWorld();
	if (bFilterFriendlyTeams && World != nullptr)
	{
		if (const UModularTeamSubsystem* TeamSubsystem = World->GetSubsystem<UModularTeamSubsystem>())
		{
			if (TeamSubsystem->CompareTeams(Primary, Candidate) == EModularTeamComparison::OnSameTeam)
			{
				return true;
			}
		}
	}

	if (bCheckDomainBoundary)
	{
		if (const UDomainExpansionComponent* DomainComp = UDomainExpansionComponent::Find(const_cast<APawn*>(Primary)))
		{
			if (!DomainComp->CanInteract(const_cast<APawn*>(Primary), const_cast<APawn*>(Candidate)))
			{
				return true;
			}
		}
	}

	// 检查目标互斥状态标签与正面格挡姿态
	if (const UAbilitySystemComponent* TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Candidate))
	{
		if (TargetASC->HasMatchingGameplayTag(Status_Grabbed)
			|| TargetASC->HasMatchingGameplayTag(Mover_IsWallGrinding)
			|| TargetASC->HasMatchingGameplayTag(Mover_IsClinched)
			|| TargetASC->HasMatchingGameplayTag(Mover_IsWallDragCarrying)
			|| TargetASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Immunity)
			|| TargetASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active))
		{
			return true;
		}

		if (!AdditionalExcludedTargetTags.IsEmpty() && TargetASC->HasAnyMatchingGameplayTags(AdditionalExcludedTargetTags))
		{
			return true;
		}

		if (bRejectFrontBlocking && TargetASC->HasMatchingGameplayTag(Status_Blocking) && !Direction2D.IsNearlyZero())
		{
			const FVector TargetForward = GetHorizontalAimForward(*Candidate);
			const FVector IncomingFromAttacker = -Direction2D;
			const double BlockCosThreshold = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(BlockFrontHalfAngleDegrees)));
			if (FVector::DotProduct(TargetForward, IncomingFromAttacker) >= BlockCosThreshold)
			{
				return true;
			}
		}
	}

	// 检查目标 Mover 互斥状态（贴墙推进、抓持飞行、场景锁定）
	if (const UMoverComponent* TargetMover = Candidate->FindComponentByClass<UMoverComponent>())
	{
		const FMoverSyncState& TargetSync = TargetMover->GetSyncState();
		const double TargetSimTimeMs = TargetMover->GetLastTimeStep().BaseSimTimeMs;
		if (FContextualSceneMovementState::IsInSceneMode(TargetSync)
			|| FContextualSceneMovementState::IsLocked(TargetSync, TargetSimTimeMs)
			|| TargetMover->HasGameplayTag(Mover_IsWallGrinding, true)
			|| TargetMover->HasGameplayTag(Mover_IsClinched, true)
			|| TargetMover->HasGameplayTag(Mover_IsWallDragCarrying, true))
		{
			return true;
		}
	}

	if (UWallGrindAuthorityComponent::IsParticipant(Candidate) || UYanClinchAuthorityComponent::IsParticipant(Candidate))
	{
		return true;
	}

	if (const UMoverContextualAnimSceneActorComponent* TargetSceneComp = Candidate->FindComponentByClass<UMoverContextualAnimSceneActorComponent>())
	{
		if (TargetSceneComp->IsInActiveScene())
		{
			return true;
		}
	}

	if (bRequireLineOfSight)
	{
		if (!UMoverTargetingLibrary::HasLineOfSightToTarget(Primary, Primary->GetPawnViewLocation(), Candidate, Candidate->GetActorLocation()))
		{
			return true;
		}
	}

	return false;
}

bool UWallDragTargetingFilter::ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const
{
	const FTargetingSourceContext* Context = FTargetingSourceContext::Find(TargetingHandle);
	const APawn* Primary = Context ? Cast<APawn>(Context->SourceActor.Get()) : nullptr;
	const APawn* Candidate = Cast<APawn>(TargetData.HitResult.GetActor());
	return ShouldFilterCandidate(Primary, Candidate);
}
