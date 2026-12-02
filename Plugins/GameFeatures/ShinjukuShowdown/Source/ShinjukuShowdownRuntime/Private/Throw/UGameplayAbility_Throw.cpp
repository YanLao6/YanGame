#include "Throw/UGameplayAbility_Throw.h"

#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "GameFramework/Pawn.h"
#include "NativeGameplayTags.h"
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
	if (HasAuthority(&ActivationInfo))
	{
		UnbindSceneCallbacks();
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
	if (HasAuthority(&ActivationInfo))
	{
		UMoverContextualAnimSceneActorComponent* SceneComponent = ActiveSceneComponent.Get();
		UnbindSceneCallbacks();
		if (bWasCancelled && IsValid(SceneComponent))
		{
			SceneComponent->CancelAlignedScene();
		}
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
		SceneComponent->OnAlignmentAborted.Remove(AlignmentAbortedHandle);
	}
	AlignmentAbortedHandle.Reset();
	ActiveSceneComponent.Reset();
}

void UGameplayAbility_Throw::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo      = GetCurrentActorInfo();
	APawn*                           Primary        = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext*   SourceContext  = FTargetingSourceContext::Find(RequestHandle);
	const bool                       bMatchesAvatar = IsValid(Primary) && SourceContext && SourceContext->SourceActor == Primary;
	if (const UTargetingSubsystem* Targeting = bMatchesAvatar ? UTargetingSubsystem::GetTargetingSubsystem(Primary) : nullptr)
	{
		TArray<AActor*> Candidates;
		Targeting->GetTargetingResultsActors(RequestHandle, Candidates);
		// 客户端只检查是否有可用目标；服务器用自己的查询结果发起场景。
		if (APawn* Secondary = FindThrowTarget(*Primary, Candidates);
			Secondary && (!Primary->HasAuthority() || TryStartThrow(*Primary, *Secondary)))
		{
			return;
		}
	}

	// 启动场景可能间接触发能力回调，失败时只结束原来的激活。
	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		// 本地选人失败不会结束服务器上可能已经成功的投技。
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), true);
	}
}

APawn* UGameplayAbility_Throw::FindThrowTarget(const APawn& Primary, const TArray<AActor*>& Candidates) const
{
	const UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(SceneAsset) || !IsValid(PrimaryComponent) || !PrimaryComponent->CanStartAlignedScene(SceneAsset, SceneAsset->GetPrimaryRole()))
	{
		return nullptr;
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
		if (!IsValid(Player) || Player == &Primary)
		{
			continue;
		}

		// 客户端可能看不到远端玩家的 Controller，此时用 PlayerState 识别候选玩家。
		if (!Player->IsPlayerControlled() && (Primary.HasAuthority() || !Player->GetPlayerState()))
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

	return Secondary;
}

bool UGameplayAbility_Throw::TryStartThrow(APawn& Primary, APawn& Secondary)
{
	if (!Primary.HasAuthority() || !IsValid(SceneAsset))
	{
		return false;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComponent = Primary.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(PrimaryComponent))
	{
		return false;
	}

	FContextualAnimSceneBindings Bindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(SceneAsset, FContextualAnimSceneBindingContext(&Primary), FContextualAnimSceneBindingContext(&Secondary), Bindings) || !PrimaryComponent->StartAlignedScene(Bindings))
	{
		return false;
	}

	ActiveSceneComponent = PrimaryComponent;
	PrimaryComponent->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnPrimaryLeftScene);
	AlignmentAbortedHandle = PrimaryComponent->OnAlignmentAborted.AddUObject(this, &ThisClass::OnSceneAlignmentAborted);

	return true;
}
