/**
 * UAS_CharacterBlink — 瞬移输入技能（点按触发）
 *
 * 本技能负责两件事：在 game thread 扫描出瞬移终点，再把终点写进输入命令包，
 * 实际位移由 sim 侧 UChaosCharacterBlinkCheck 与 FYanLayeredMove_BlinkTo 完成。
 * 终点只在此处算一次并上传，服务器不重算——碰撞扫描依赖 game-thread 场景，
 * 两端各扫一次不保证得到同一落点，轨迹会就此分歧。
 */
class UAS_CharacterBlink : UMoverInputAbility
{
    default InputAuthTag = GameplayTags::Mover_Auth_Blink;

    /** 最大瞬移距离（cm），沿途被挡则停在障碍前 */
    UPROPERTY(EditDefaultsOnly, Category = "Blink", meta = (ClampMin = "0", ForceUnits = "cm"))
    float BlinkDistance = 900.f;

    /**
     * 位移结束后施加的收招硬直效果，其持续时长即窗口长度；留空即没有硬直。
     *
     * 硬直是瞬移的定价方式之一：能量之外还要付出一段暴露的收招时间，对手在这段窗口里
     * 的攻击是确定命中的。效果本身只授予标签，「哪些技能被禁」配在各技能的
     * ActivationBlockedTags 上，本类不必知道有哪些技能存在。
     */
    UPROPERTY(EditDefaultsOnly, Category = "Blink")
    TSubclassOf<UGameplayEffect> RecoveryEffect;

    // 待投递的瞬移意图与终点：须在 ProduceMoverInput 里写入输入包，故 Activate 不直接施加效果
    private int PendingBlinkRequestId = 0;
    private int PendingBlinkActivationId = 0;
    private FVector PendingTargetPoint;

    //~Begin UMoverInputAbility Interface
    UFUNCTION(BlueprintOverride)
    void ActivateAbility()
    {
        if (CachedMoverComp == nullptr)
        {
            return;
        }

        FVector ViewLocation;
        FVector ViewForward;
        if (!MoverQuery::GetOwnerViewLocationAndForward(CachedMoverComp, ViewLocation, ViewForward))
        {
            return;
        }

        // 压平到水平面：瞬移取视角的朝向而非俯仰，否则抬头会飞天、低头会扎地
        FVector BlinkDir = FVector(ViewForward.X, ViewForward.Y, 0.0).GetSafeNormal();
        if (BlinkDir.IsNearlyZero())
        {
            // 视线接近垂直时水平分量退化，回退到角色朝向
            BlinkDir = CachedMoverComp.GetOwner().GetActorForwardVector().GetSafeNormal2D();
        }

        FVector TargetPoint;
        if (!MoverTargeting::SweepBlinkTarget(CachedMoverComp, BlinkDir, BlinkDistance, TargetPoint))
        {
            return;
        }

        PendingTargetPoint = TargetPoint;
        PendingBlinkRequestId = AllocatePulseRequestId(PendingBlinkActivationId);
    }

    UFUNCTION(BlueprintOverride)
    void OnMoverComponentSet(UMoverComponent OldMoverComp, UMoverComponent NewMoverComp)
    {
        UYanMoverComponent OldMover = Cast<UYanMoverComponent>(OldMoverComp);
        if (IsValid(OldMover))
        {
            OldMover.OnBlinkFinished.Unbind(this, n"ApplyBlinkRecovery");
        }
        UYanMoverComponent NewMover = Cast<UYanMoverComponent>(NewMoverComp);
        if (IsValid(NewMover) && NewMover.GetOwner().HasAuthority() && RecoveryEffect.Get() != nullptr)
        {
            NewMover.OnBlinkFinished.AddUFunction(this, n"ApplyBlinkRecovery");
        }
    }

    // 绑定随 Avatar 而非激活生命周期，松手结束技能后仍能处理这次位移的权威结果。
    UFUNCTION()
    private void ApplyBlinkRecovery(int RequestId)
    {
        AActor Avatar = GetAvatarActorFromActorInfo();
        if (RequestId <= 0 || Avatar == nullptr || !Avatar.HasAuthority() || CachedMoverComp == nullptr
            || CachedMoverComp.GetOwner() != Avatar || RecoveryEffect.Get() == nullptr)
        {
            return;
        }

        UAbilitySystemComponent ASC = AbilitySystem::GetAbilitySystemComponent(Avatar);
        if (ASC == nullptr)
        {
            return;
        }

        FGameplayEffectContextHandle Context = ASC.MakeEffectContext();
        FGameplayEffectSpecHandle Spec = ASC.MakeOutgoingSpec(RecoveryEffect, 1.0f, Context);
        if (Spec.IsValid())
        {
            ASC.ApplyGameplayEffectSpecToSelf(Spec);
        }
    }

    UFUNCTION(BlueprintOverride)
    void ProduceMoverInput(UMoverComponent MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
    {
        FYanCharacterInputs YanInputs = MoverData::GetOrAddYanInputs(InputCmd);
        YanInputs.bWantsToBlink = PendingBlinkRequestId != 0;
        YanInputs.BlinkRequestId = PendingBlinkRequestId;
        YanInputs.BlinkActivationId = PendingBlinkActivationId;
        if (PendingBlinkRequestId != 0)
        {
            YanInputs.BlinkTargetPoint = PendingTargetPoint;
        }
        PendingBlinkRequestId = 0;
        PendingBlinkActivationId = 0;
        MoverData::CommitYanInputs(InputCmd, YanInputs);
    }

    UFUNCTION(BlueprintOverride)
    void InputReleased()
    {
        EndAbility();
    }
    //~End UMoverInputAbility Interface
}
