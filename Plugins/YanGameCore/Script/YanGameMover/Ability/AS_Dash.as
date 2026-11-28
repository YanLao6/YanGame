/**
 * UAS_CharacterDash — 空中冲刺输入技能（点按触发）
 *
 * 本技能只把冲刺意图写进输入命令包，速度由 sim 侧 UChaosCharacterAirDashCheck 施加。
 * 从游戏线程下发的移动效果会被引擎标记为不可回滚，重模拟时无法重放，
 * 客户端预测出的冲刺会被服务器权威状态抹掉，故必须走输入包。
 *
 * 「是否在空中」「是否在冷却」都由 UChaosCharacterAirDashCheck 在仿真内判定，本技能不做过滤：
 * 游戏线程读到的移动状态在两端对应不同的仿真帧，据此判定会使客户端与服务器结论分歧。
 */
class UAS_CharacterDash : UMoverInputAbility
{
    default InputAuthTag = GameplayTags::Mover_Auth_AirDash;

    // 待触发标志：意图须在 ProduceMoverInput 里写入输入包，故 Activate 不直接施加效果
    private int PendingDashRequestId = 0;
    private int PendingDashActivationId = 0;

    //~Begin UMoverInputAbility Interface
    UFUNCTION(BlueprintOverride)
    void ActivateAbility()
    {
        PendingDashRequestId = AllocatePulseRequestId(PendingDashActivationId);
    }

    UFUNCTION(BlueprintOverride)
    void ProduceMoverInput(UMoverComponent MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
    {
        // 方向与速度均不上传：前者由 FCharacterDefaultInputs 推导，后者取自 Transition 配置
        FYanCharacterInputs YanInputs = MoverData::GetOrAddYanInputs(InputCmd);
        YanInputs.bWantsToAirDash = PendingDashRequestId != 0;
        YanInputs.AirDashRequestId = PendingDashRequestId;
        YanInputs.AirDashActivationId = PendingDashActivationId;
        PendingDashRequestId = 0;
        PendingDashActivationId = 0;
        MoverData::CommitYanInputs(InputCmd, YanInputs);
    }

    UFUNCTION(BlueprintOverride)
    void InputReleased()
    {
        EndAbility();
    }
    //~End UMoverInputAbility Interface
}
