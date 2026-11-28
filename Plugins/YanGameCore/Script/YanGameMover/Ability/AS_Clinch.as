/** 贴身抓取输入技能。持续上报按住意图，选人和双方落位由服务端裁决。 */
class UAS_CharacterClinch : UMoverInputAbility
{
	default InputAuthTag = GameplayTags::Mover_Auth_Clinch;
	default MaxAuthorizedDurationSeconds = 8.5f;

	/** 目标搜索半径（cm） */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SearchRadius = 400.f;

	/** 与速度方向的夹角在此以内才算撞上，用以排除擦身而过 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float ImpactHalfAngle = 60.f;

	/** 两胶囊表面之间额外留出的间隙（cm），过小会让物理接触约束把双方推开 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SurfaceClearance = 5.f;

	/** 发起所需的最小水平速度（cm/s），用于把普通位移与冲刺撞击区分开 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 700.f;

	private bool bClinchActive = false;

	//~Begin UMoverInputAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		ResetPendingInput();
		if (CachedMoverComp == nullptr)
		{
			return;
		}

		// 非本地受控端（Dedicated Server）无需在激活点做客户端紧口径扫描：
		// 保持技能激活以开启服务端授权窗口，权威裁决由 UYanClinchAuthorityComponent 执行
		APawn OwnerPawn = Cast<APawn>(CachedMoverComp.GetOwner());
		if (OwnerPawn == nullptr || !OwnerPawn.IsLocallyControlled())
		{
			return;
		}

		// 此处读的是 game-thread 缓存态，只用于滤掉明显无效的按键；
		// 权威判定由 UChaosCharacterClinchCheck 的挂载模式保证
		UCharacterMoverComponent CharMoverComp = Cast<UCharacterMoverComponent>(CachedMoverComp);
		if (CharMoverComp == nullptr)
		{
			return;
		}

		if (CachedMoverComp.GetVelocity().Size2D() < MinImpactSpeed)
		{
			return;
		}

		FVector AnchorPoint;
		APawn Target = MoverTargeting::FindClinchTarget(CachedMoverComp, SearchRadius, ImpactHalfAngle, SurfaceClearance, AnchorPoint);
		if (Target == nullptr)
		{
			return;
		}

		bClinchActive = true;
	}

	UFUNCTION(BlueprintOverride)
	void ProduceMoverInput(UMoverComponent MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
	{
		FYanCharacterInputs YanInputs = MoverData::GetOrAddYanInputs(InputCmd);
		YanInputs.bWantsToClinch = bClinchActive;

		// 挣脱位归被抓方的技能独占：双方同帧写同一字段会互相覆盖，
		// 发起方的解除因而改由抓取意图落回 false 表达
		MoverData::CommitYanInputs(InputCmd, YanInputs);
	}

	UFUNCTION(BlueprintOverride)
	void InputReleased()
	{
		EndAbility();
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		ResetPendingInput();
	}
	//~End UMoverInputAbility Interface

	private void ResetPendingInput()
	{
		bClinchActive = false;
	}
}
