#include "Throw/UGameplayAbility_Throw.h"

#include "Components/PrimitiveComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "NativeGameplayTags.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "Throw/ThrowTargetingSelection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_Throw)
#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowTargetingSelection)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Ability_ShinjukuShowdown_Throw, "Ability.ShinjukuShowdown.Throw");

UGameplayAbility_Throw::UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	SetAssetTags(FGameplayTagContainer(TAG_Ability_ShinjukuShowdown_Throw));

	TargetingPreset = CreateDefaultSubobject<UTargetingPreset>(TEXT("ThrowTargetingPreset"));
	TargetingPreset->GetMutableTargetingTaskSet().Tasks.Add(CreateDefaultSubobject<UThrowTargetingSelection>(TEXT("ThrowTargetingSelection")));
}

void UGameplayAbility_Throw::SetPairCollisionIgnored(AActor* PrimaryActor, AActor* SecondaryActor, const bool bIgnore)
{
	UPrimitiveComponent* PrimaryRoot   = IsValid(PrimaryActor) ? Cast<UPrimitiveComponent>(PrimaryActor->GetRootComponent()) : nullptr;
	UPrimitiveComponent* SecondaryRoot = IsValid(SecondaryActor) ? Cast<UPrimitiveComponent>(SecondaryActor->GetRootComponent()) : nullptr;

	if (PrimaryRoot)
	{
		if (IsValid(SecondaryActor))
		{
			PrimaryRoot->IgnoreActorWhenMoving(SecondaryActor, bIgnore);
		}
		else if (!bIgnore)
		{
			PrimaryRoot->MoveIgnoreActors.RemoveAll([](const AActor* IgnoredActor)
				{
					return !IsValid(IgnoredActor);
				});
		}
	}
	if (SecondaryRoot)
	{
		if (IsValid(PrimaryActor))
		{
			SecondaryRoot->IgnoreActorWhenMoving(PrimaryActor, bIgnore);
		}
		else if (!bIgnore)
		{
			SecondaryRoot->MoveIgnoreActors.RemoveAll([](const AActor* IgnoredActor)
				{
					return !IsValid(IgnoredActor);
				});
		}
	}

	const UWorld* World     = IsValid(PrimaryActor) ? PrimaryActor->GetWorld() : IsValid(SecondaryActor) ? SecondaryActor->GetWorld() : nullptr;
	FPhysScene*   PhysScene = World ? World->GetPhysicsScene() : nullptr;
	if (!PhysScene)
	{
		return;
	}

	const FPhysicsActorHandle PrimaryHandle =
	PrimaryRoot && PrimaryRoot->IsPhysicsStateCreated() ? PrimaryRoot->BodyInstance.GetPhysicsActorHandle() : FPhysicsActorHandle();
	const FPhysicsActorHandle SecondaryHandle =
	SecondaryRoot && SecondaryRoot->IsPhysicsStateCreated() ? SecondaryRoot->BodyInstance.GetPhysicsActorHandle() : FPhysicsActorHandle();

	if (bIgnore)
	{
		if (FPhysicsInterface::IsValid(PrimaryHandle) && FPhysicsInterface::IsValid(SecondaryHandle))
		{
			FPhysicsCommand::ExecuteWrite(PhysScene,
				[&]
					{
						TMap<FPhysicsActorHandle, TArray<FPhysicsActorHandle>> DisabledCollisions;
						DisabledCollisions.Add(PrimaryHandle, {SecondaryHandle});
						FChaosEngineInterface::AddDisabledCollisionsFor_AssumesLocked(DisabledCollisions);
					});
		}
	}
	else
	{
		TArray<FPhysicsActorHandle> ActorsToRestore;
		if (FPhysicsInterface::IsValid(PrimaryHandle))
		{
			ActorsToRestore.Add(PrimaryHandle);
		}
		if (FPhysicsInterface::IsValid(SecondaryHandle))
		{
			ActorsToRestore.Add(SecondaryHandle);
		}
		if (!ActorsToRestore.IsEmpty())
		{
			FPhysicsCommand::ExecuteWrite(PhysScene,
				[&]
					{
						FChaosEngineInterface::RemoveDisabledCollisionsFor_AssumesLocked(ActorsToRestore);
					});
		}
		if (PrimaryRoot)
		{
			PrimaryRoot->WakeAllRigidBodies();
		}
		if (SecondaryRoot)
		{
			SecondaryRoot->WakeAllRigidBodies();
		}
	}
}

bool UGameplayAbility_Throw::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		return false;
	}

	const UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	return IsValid(PrimaryComponent) && PrimaryComponent->CanStartAlignedScene(SceneAsset, SceneAsset->GetPrimaryRole());
}

void UGameplayAbility_Throw::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	if (HasAuthority(&ActivationInfo) || !ActiveSceneComponent.IsValid() || ActiveSceneComponent->CanStartAlignedScene(SceneAsset, SceneAsset ? SceneAsset->GetPrimaryRole() : NAME_None))
	{
		UnbindSceneCallbacks();
		ClearIgnoredCollision();
	}

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
		return;
	}

	UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary);
	if (!Targeting)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
		return;
	}

	FTargetingSourceContext SourceContext;
	SourceContext.SourceActor                                                  = Primary;
	const FTargetingRequestHandle RequestHandle                                = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);
	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(RequestHandle, FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_Throw::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	if (bWasCancelled && !HasAuthority(&ActivationInfo))
	{
		if (UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get())
		{
			SceneComponent->AbortPredictedAlignment();
		}
		else if (const APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr)
		{
			if (UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary->FindComponentByClass<UMoverContextualAnimSceneActorComponent>())
			{
				PrimaryComponent->AbortPredictedAlignment();
			}
		}
	}

	if (HasAuthority(&ActivationInfo) || bWasCancelled || !ActiveSceneComponent.IsValid() || ActiveSceneComponent->CanStartAlignedScene(SceneAsset, SceneAsset ? SceneAsset->GetPrimaryRole() : NAME_None))
	{
		UnbindSceneCallbacks();
		ClearIgnoredCollision();
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_Throw::OnPrimaryLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
{
	if (IsActive() && SceneActorComponent == ActiveSceneComponent.Get())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), false);
	}
}

void UGameplayAbility_Throw::OnSceneAlignmentAborted()
{
	if (IsActive())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), true);
	}
}

void UGameplayAbility_Throw::UnbindSceneCallbacks()
{
	if (UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get())
	{
		SceneComponent->OnLeftSceneDelegate.RemoveDynamic(this, &ThisClass::OnPrimaryLeftScene);
		if (AlignmentAbortedHandle.IsValid())
		{
			SceneComponent->OnAlignmentAborted.Remove(AlignmentAbortedHandle);
		}
	}
	AlignmentAbortedHandle.Reset();
}

void UGameplayAbility_Throw::ClearIgnoredCollision()
{
	UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get();
	ActiveSceneComponent.Reset();
	if (SceneComponent)
	{
		SceneComponent->SetCollisionIgnoredActor(nullptr);
		bHasIgnoredPairCollision = false;
	}
	else if (bHasIgnoredPairCollision)
	{
		SetPairCollisionIgnored(IgnoredPrimaryPawn.Get(), IgnoredSecondaryPawn.Get(), false);
		bHasIgnoredPairCollision = false;
	}
	IgnoredPrimaryPawn.Reset();
	IgnoredSecondaryPawn.Reset();
}

void UGameplayAbility_Throw::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo           = GetCurrentActorInfo();
	APawn*                           Primary             = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext*   SourceContext       = FTargetingSourceContext::Find(RequestHandle);
	bool                             bAlignmentRequested = false;
	if (IsValid(Primary) && SourceContext && SourceContext->SourceActor == Primary)
	{
		if (const UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary))
		{
			TArray<AActor*> Candidates;
			Targeting->GetTargetingResultsActors(RequestHandle, Candidates);
			bAlignmentRequested = TryStartThrow(*Primary, Candidates);
		}
	}

	if (!bAlignmentRequested && IsActive() && TargetingRequestSerial == RequestSerial)
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		// 客户端按住按键走到射程边缘时，若因位置微差导致本地选人失败，主动复制结束会把可能已在服务端成功的投技一并结束并清掉服务端碰撞忽略；
		// 仅在服务端主动复制结束，客户端等待服务端 ClientActivateAbilityFailed 或 ClientEndAbility。
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
	}
}

bool UGameplayAbility_Throw::TryStartThrow(APawn& Primary, const TArray<AActor*>& Candidates)
{
	UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(SceneAsset) || !IsValid(PrimaryComponent) || !PrimaryComponent->CanStartAlignedScene(SceneAsset, SceneAsset->GetPrimaryRole()))
	{
		return false;
	}

	const FName PrimaryRole   = SceneAsset->GetPrimaryRole();
	FName       SecondaryRole = NAME_None;
	if (const UContextualAnimRolesAsset* RolesAsset = SceneAsset->GetRolesAsset())
	{
		for (const FContextualAnimRoleDefinition& RoleDef : RolesAsset->Roles)
		{
			if (RoleDef.Name != PrimaryRole)
			{
				SecondaryRole = RoleDef.Name;
				break;
			}
		}
	}

	const FVector Origin                 = Primary.GetActorLocation();
	const FVector Forward2D              = Primary.GetActorForwardVector().GetSafeNormal2D();
	const bool    bUseServerLeeway       = Primary.HasAuthority() && !Primary.IsLocallyControlled();
	const double  RangeCm                = bUseServerLeeway ? UThrowTargetingSelection::ServerRangeCm : UThrowTargetingSelection::ClientRangeCm;
	const double  RangeSquared           = FMath::Square(RangeCm);
	const double  MinForwardDot          = bUseServerLeeway ? -0.15 : 0.0;
	double        NearestDistanceSquared = RangeSquared;
	APawn*        Secondary              = nullptr;
	for (AActor* Candidate : Candidates)
	{
		APawn* Player = Cast<APawn>(Candidate);
		if (!IsValid(Player) || Player == &Primary || (!Player->IsPlayerControlled() && (Primary.HasAuthority() || !Player->GetPlayerState())))
		{
			continue;
		}

		const FVector Delta           = Player->GetActorLocation() - Origin;
		const double  DistanceSquared = Delta.SizeSquared();
		if (const FVector Direction2D = Delta.GetSafeNormal2D();
			Direction2D.IsNearlyZero() || FVector::DotProduct(Forward2D, Direction2D) <= MinForwardDot || DistanceSquared > RangeSquared ||
		    (Secondary && DistanceSquared >= NearestDistanceSquared))
		{
			continue;
		}

		if (const UMoverContextualAnimSceneActorComponent* SecondaryComponent = Player->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
			!IsValid(SecondaryComponent) || !SecondaryComponent->CanStartAlignedScene(SceneAsset, SecondaryRole))
		{
			continue;
		}

		Secondary              = Player;
		NearestDistanceSquared = DistanceSquared;
	}

	if (!Secondary)
	{
		return false;
	}

	FContextualAnimSceneBindings Bindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    SceneAsset,
		    FContextualAnimSceneBindingContext(&Primary),
		    FContextualAnimSceneBindingContext(Secondary),
		    Bindings))
	{
		return false;
	}

	if (UPrimitiveComponent* PrimaryRoot = Cast<UPrimitiveComponent>(Primary.GetRootComponent()))
	{
		PrimaryRoot->IgnoreActorWhenMoving(Secondary, true);
	}
	if (UPrimitiveComponent* SecondaryRoot = Cast<UPrimitiveComponent>(Secondary->GetRootComponent()))
	{
		SecondaryRoot->IgnoreActorWhenMoving(&Primary, true);
	}

	if (!PrimaryComponent->StartAlignedScene(Bindings))
	{
		if (UPrimitiveComponent* PrimaryRoot = Cast<UPrimitiveComponent>(Primary.GetRootComponent()))
		{
			PrimaryRoot->IgnoreActorWhenMoving(Secondary, false);
		}
		if (UPrimitiveComponent* SecondaryRoot = Cast<UPrimitiveComponent>(Secondary->GetRootComponent()))
		{
			SecondaryRoot->IgnoreActorWhenMoving(&Primary, false);
		}
		return false;
	}

	ActiveSceneComponent     = PrimaryComponent;
	IgnoredPrimaryPawn       = &Primary;
	IgnoredSecondaryPawn     = Secondary;
	bHasIgnoredPairCollision = true;
	PrimaryComponent->SetCollisionIgnoredActor(Secondary);
	PrimaryComponent->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnPrimaryLeftScene);
	AlignmentAbortedHandle = PrimaryComponent->OnAlignmentAborted.AddUObject(this, &ThisClass::OnSceneAlignmentAborted);

	return true;
}
