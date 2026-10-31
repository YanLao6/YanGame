/** Ability 编排进入与结束；会话负责异步返回，取消技能也不会提前卸载脚下的 Level。 */
class UGameplayAbility_DomainExpansion : UYanGameplayAbility
{
    default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerExecution;
    default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;

    UPROPERTY(EditDefaultsOnly)
    FDomainExpansionSettings Domain;

    private UDomainExpansionComponent Coordinator;
    private int SessionId = 0;

    //~Begin UGameplayAbility Interface
    UFUNCTION(BlueprintOverride)
    void ActivateAbilityFromEvent(FGameplayEventData EventData)
    {
        Coordinator = UDomainExpansionComponent::Find(GetAvatarActorFromActorInfo());
        if (Coordinator != nullptr)
        {
            SessionId = Coordinator.BeginDomain(Cast<APawn>(EventData.Instigator), Cast<APawn>(EventData.Target), Domain);
        }
        if (SessionId == 0)
        {
            EndAbility();
            return;
        }
        Coordinator.OnSessionFinished.AddUFunction(this, n"HandleSessionFinished");
    }

    UFUNCTION(BlueprintOverride)
    void OnEndAbility(bool bWasCancelled)
    {
        if (IsValid(Coordinator))
        {
            Coordinator.OnSessionFinished.Unbind(this, n"HandleSessionFinished");
            if (SessionId != 0)
            {
                Coordinator.EndDomain(SessionId);
            }
        }
        SessionId = 0;
    }
    //~End UGameplayAbility Interface

    UFUNCTION()
    private void HandleSessionFinished(int FinishedSession)
    {
        if (FinishedSession == SessionId)
        {
            SessionId = 0;
            EndAbility();
        }
    }
}

/** GameState 承载对抗能力；Self/Target 来自事件中的双方角色。 */
class UGameplayAbility_DomainAdversarial : UGameplayAbility_DomainExpansion
{
}
