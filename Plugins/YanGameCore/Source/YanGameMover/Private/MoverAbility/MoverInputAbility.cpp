#include "MoverAbility/MoverInputAbility.h"

#include "Clinch/YanClinchAuthorityComponent.h"
#include "Engine/World.h"
#include "GameplayPrediction.h"
#include "MoverComponent.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverInputAbility)

void UMoverInputAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CachedMoverComp)
	{
		RefreshMoverRegistration(ActorInfo);
	}

	LocalPulseActivationId = 0;
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	if (IsActive())
	{
		TGuardValue<bool> ActivationGuard(bActivatingMoverInput, true);
		ActivateMoverInput();
	}

	if (IsActive() && ActorInfo && ActorInfo->IsNetAuthority())
	{
		GrantServerInputAuthorization(ActorInfo, ActivationInfo);
	}
}

void UMoverInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (ActorInfo && ActorInfo->IsNetAuthority())
	{
		RevokeServerInputAuthorization(ActorInfo, /*bImmediate=*/false);
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverInputAbility::ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const
{
	// 原生激活回调内拒绝启动时，与脚本激活回调一样不进入冷却。
	if (!bActivatingMoverInput)
	{
		Super::ApplyCooldown(Handle, ActorInfo, ActivationInfo);
	}
}

void UMoverInputAbility::OnGiveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec)
{
	ensureMsgf(GetInstancingPolicy() == EGameplayAbilityInstancingPolicy::InstancedPerActor,
	           TEXT("%s 必须为 InstancedPerActor，否则输入源登记无法注销"), *GetName());

	ensureMsgf(GetNetExecutionPolicy() == EGameplayAbilityNetExecutionPolicy::LocalPredicted ||
	           GetNetExecutionPolicy() == EGameplayAbilityNetExecutionPolicy::LocalOnly,
	           TEXT("%s 的 NetExecutionPolicy 须为 LocalPredicted 或 LocalOnly，否则意图写不进输入包"), *GetName());

	Super::OnGiveAbility(ActorInfo, Spec);
}

void UMoverInputAbility::OnRemoveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec)
{
	if (ActorInfo && ActorInfo->IsNetAuthority())
	{
		RevokeServerInputAuthorization(ActorInfo, /*bImmediate=*/true);
	}

	Super::OnRemoveAbility(ActorInfo, Spec);

	UnregisterFromMover();
}

void UMoverInputAbility::OnPawnAvatarSet()
{
	Super::OnPawnAvatarSet();

	// 钩子只向实例分发，此处兜底 CDO 误调：CDO 无 CurrentActorInfo 亦不得持有登记
	if (!IsInstantiated())
	{
		return;
	}

	// Avatar 至此才确定为 Pawn；CurrentActorInfo 已在 OnGiveAbility 中建立
	RefreshMoverRegistration(GetCurrentActorInfo());
}

void UMoverInputAbility::RefreshMoverRegistration(const FGameplayAbilityActorInfo* ActorInfo)
{
	if (!IsInstantiated())
	{
		return;
	}

	const AActor*    Avatar       = (ActorInfo != nullptr) ? ActorInfo->AvatarActor.Get() : nullptr;
	UMoverComponent* NewMoverComp = (Avatar != nullptr) ? Avatar->FindComponentByClass<UMoverComponent>() : nullptr;

	SetMoverComponent(NewMoverComp);
}

void UMoverInputAbility::UnregisterFromMover()
{
	SetMoverComponent(nullptr);
}

void UMoverInputAbility::SetMoverComponent(UMoverComponent* NewMoverComp)
{
	UMoverComponent* const OldMoverComp = CachedMoverComp;
	if (OldMoverComp == NewMoverComp)
	{
		return;
	}

	if (IsValid(OldMoverComp))
	{
		OldMoverComp->InputProducers.Remove(this);
	}

	CachedMoverComp = NewMoverComp;
	if (CachedMoverComp)
	{
		CachedMoverComp->InputProducers.AddUnique(this);
	}

	OnMoverComponentSetNative(OldMoverComp, CachedMoverComp);
	OnMoverComponentSet(OldMoverComp, CachedMoverComp);
}

void UMoverInputAbility::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	ProduceMoverInput(CachedMoverComp, SimTimeMs, InputCmdResult);
}

void UMoverInputAbility::ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) {}

int32 UMoverInputAbility::AllocatePulseRequestId(int32& OutActivationId)
{
	check(IsInGameThread());
	OutActivationId = 0;
	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	if (!ActorInfo || !ActorInfo->IsLocallyControlled())
	{
		return 0;
	}

	const FGameplayAbilityActivationInfo Activation = GetCurrentActivationInfo();
	const FPredictionKey& Key = Activation.GetActivationPredictionKey();
	if (!Key.IsLocalClientKey() && !ActorInfo->IsNetAuthority())
	{
		return 0;
	}

	AActor* Avatar = ActorInfo->AvatarActor.Get();
	const UWorld* World = Avatar ? Avatar->GetWorld() : nullptr;
	UYanMoverSecuritySubsystem* Security = World ? World->GetSubsystem<UYanMoverSecuritySubsystem>() : nullptr;
	const TSharedPtr<FYanMoverAbilityAuth> Auth = Security ? Security->FindOrCreateAuth(Avatar) : nullptr;
	const int32 Serial = Auth ? Auth->AllocateLocalPulseRequestId(InputAuthTag) : 0;
	if (Serial == 0)
	{
		return 0;
	}
	if (ActorInfo->IsNetAuthority())
	{
		LocalPulseActivationId = -Serial;
	}
	OutActivationId = ActorInfo->IsNetAuthority() ? LocalPulseActivationId : Key.Current;
	return Serial;
}

void UMoverInputAbility::GrantServerInputAuthorization(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo& ActivationInfo)
{
	if (!InputAuthTag.IsValid() || !ActorInfo)
	{
		return;
	}

	AActor* Avatar = ActorInfo->AvatarActor.Get();
	UWorld*       World  = Avatar ? Avatar->GetWorld() : nullptr;
	if (!Avatar || !World)
	{
		return;
	}

	UYanMoverSecuritySubsystem* SecuritySubsystem = World->GetSubsystem<UYanMoverSecuritySubsystem>();
	if (!SecuritySubsystem)
	{
		return;
	}

	const TSharedPtr<FYanMoverAbilityAuth> Auth = SecuritySubsystem->FindOrCreateAuth(Avatar);
	if (!Auth.IsValid())
	{
		return;
	}

	World->GetTimerManager().ClearTimer(ServerAuthTimeoutHandle);

	const EMoverInputAuthRule Rule = Auth->GetChannelRule(InputAuthTag);
	if (!ensureMsgf(Rule != EMoverInputAuthRule::None, TEXT("%s 的输入授权标签没有可用绑定：%s"), *GetName(), *InputAuthTag.ToString()))
	{
		return;
	}

	if (Rule == EMoverInputAuthRule::Pulse)
	{
		const FPredictionKey& Key = ActivationInfo.GetActivationPredictionKey();
		const int32 ActivationId = ActorInfo->IsLocallyControlled() ? LocalPulseActivationId : (Key.IsValidForMorePrediction() ? Key.Current : 0);
		Auth->GrantPulse(InputAuthTag, ActivationId);
	}
	else if (Rule == EMoverInputAuthRule::Window)
	{
		const float EffectiveMaxDuration = FMath::Max(MaxAuthorizedDurationSeconds, 0.1f);
		Auth->OpenWindow(InputAuthTag, EffectiveMaxDuration);

		// 服务端兜底超时：防止恶意客户端激活持续型技能后截留结束 RPC，借此规避 EndAbility 的冷却结算
		World->GetTimerManager().SetTimer(
			ServerAuthTimeoutHandle,
			FTimerDelegate::CreateUObject(this, &UMoverInputAbility::HandleServerAuthTimeout),
			EffectiveMaxDuration,
			/*bLoop=*/false);
		OnServerInputWindowOpenedNative();
		OnServerInputWindowOpened();
	}
}

void UMoverInputAbility::RevokeServerInputAuthorization(const FGameplayAbilityActorInfo* ActorInfo, const bool bImmediate)
{
	const AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	UWorld*       World  = Avatar ? Avatar->GetWorld() : GetWorld();
	if (World)
	{
		World->GetTimerManager().ClearTimer(ServerAuthTimeoutHandle);
	}

	if (!InputAuthTag.IsValid() || !Avatar || !World)
	{
		return;
	}

	if (const UYanMoverSecuritySubsystem* SecuritySubsystem = World->GetSubsystem<UYanMoverSecuritySubsystem>())
	{
		if (const TSharedPtr<FYanMoverAbilityAuth> Auth = SecuritySubsystem->FindAuth(Avatar))
		{
			if (bImmediate)
			{
				Auth->RevokeImmediate(InputAuthTag);
			}
			else if (Auth->GetChannelRule(InputAuthTag) == EMoverInputAuthRule::Window)
			{
				Auth->CloseWindow(InputAuthTag);
			}
		}
	}
	static const FGameplayTag ClinchTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Clinch"));
	if (InputAuthTag == ClinchTag)
	{
		UYanClinchAuthorityComponent::OnClinchAbilityEnded(Avatar);
	}
}

void UMoverInputAbility::HandleServerAuthTimeout()
{
	if (IsActive())
	{
		K2_EndAbility();
	}
}
