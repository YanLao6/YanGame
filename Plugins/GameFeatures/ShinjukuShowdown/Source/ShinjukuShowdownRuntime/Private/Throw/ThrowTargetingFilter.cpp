#include "Throw/ThrowTargetingFilter.h"

#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "GameFramework/Pawn.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "Types/TargetingSystemTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowTargetingFilter)

bool UThrowTargetingFilter::ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const
{
	const FTargetingSourceContext* Context = FTargetingSourceContext::Find(TargetingHandle);
	const APawn* Primary = Context ? Cast<APawn>(Context->SourceActor.Get()) : nullptr;
	const UContextualAnimSceneAsset* SceneAsset = Context ? Cast<UContextualAnimSceneAsset>(Context->SourceObject.Get()) : nullptr;
	const APawn* Secondary = Cast<APawn>(TargetData.HitResult.GetActor());
	if (!IsValid(Primary) || !IsValid(SceneAsset) || !IsValid(Secondary) || Primary == Secondary)
	{
		return true;
	}

	// 客户端可能看不到远端玩家的 Controller，此时用 PlayerState 识别玩家。
	if (!Secondary->IsPlayerControlled() && (Primary->HasAuthority() || !Secondary->GetPlayerState()))
	{
		return true;
	}

	const bool bUseServerLeeway = Primary->HasAuthority() && !Primary->IsLocallyControlled();
	const float MaxRange = bUseServerLeeway ? RemoteAuthorityRangeCm : RangeCm;
	const float ForwardThreshold = bUseServerLeeway ? RemoteAuthorityMinForwardDot : MinForwardDot;
	const FVector Delta = Secondary->GetActorLocation() - Primary->GetActorLocation();
	if (const FVector Direction2D = Delta.GetSafeNormal2D();
		Delta.SizeSquared() > FMath::Square(MaxRange) || Direction2D.IsNearlyZero()
		|| FVector::DotProduct(Primary->GetActorForwardVector().GetSafeNormal2D(), Direction2D) <= ForwardThreshold)
	{
		return true;
	}

	const FName PrimaryRole = SceneAsset->GetPrimaryRole();
	FName SecondaryRole = NAME_None;
	if (const UContextualAnimRolesAsset* RolesAsset = SceneAsset->GetRolesAsset())
	{
		for (const FContextualAnimRoleDefinition& Role : RolesAsset->Roles)
		{
			if (Role.Name != PrimaryRole)
			{
				SecondaryRole = Role.Name;
				break;
			}
		}
	}

	const UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	const UMoverContextualAnimSceneActorComponent* SecondaryComponent = Secondary->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	return !IsValid(PrimaryComponent) || !PrimaryComponent->CanEnterAlignedScene(SceneAsset, PrimaryRole)
		|| !IsValid(SecondaryComponent) || !SecondaryComponent->CanEnterAlignedScene(SceneAsset, SecondaryRole);
}
