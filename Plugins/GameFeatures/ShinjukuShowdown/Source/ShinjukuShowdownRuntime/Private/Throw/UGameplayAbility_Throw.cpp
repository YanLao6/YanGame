#include "Throw/UGameplayAbility_Throw.h"

#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "GameFramework/Pawn.h"
#include "NativeGameplayTags.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_Throw)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Ability_ShinjukuShowdown_Throw, "Ability.ShinjukuShowdown.Throw");

UGameplayAbility_Throw::UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	SetAssetTags(FGameplayTagContainer(TAG_Ability_ShinjukuShowdown_Throw));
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
	SourceContext.SourceActor = Primary;
	SourceContext.SourceObject = SceneAsset;
	const FTargetingRequestHandle RequestHandle = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);

	// 查询结果只在完成回调中读取，请求由 TargetingSubsystem 在完成后释放。
	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(RequestHandle, FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_Throw::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	if (HasAuthority(&ActivationInfo))
	{
		// 先解绑，再取消场景；CAS 离场可能同步广播，不能重入当前能力的结束流程。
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
		TArray<AActor*> Targets;
		Targeting->GetTargetingResultsActors(RequestHandle, Targets);
		// Preset 已完成过滤与排序；服务端只用自己的首选结果发起场景。
		if (APawn* Secondary = Targets.IsEmpty() ? nullptr : Cast<APawn>(Targets[0]);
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
