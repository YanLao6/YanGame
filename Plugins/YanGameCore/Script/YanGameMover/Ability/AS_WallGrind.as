/** 贴墙摩擦推进输入技能。客户端仅上报按住意图，服务器在授权期间寻找目标并调度双方。 */
class UAS_CharacterWallGrind : UMoverInputAbility
{
	default InputAuthTag = GameplayTags::Mover_Auth_WallGrind;
	default MaxAuthorizedDurationSeconds = 8.5f;

	/** 目标搜索半径（cm） */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SearchRadius = 400.f;

	/** 与速度方向的夹角在此以内才算撞上，用以排除擦身而过 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float ImpactHalfAngle = 60.f;

	/** 发起所需的最小水平速度（cm/s），用于把普通位移与撞击区分开 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 700.f;

	/** 自被推方位置向外探墙的距离（cm），超出即认为附近无墙，技能不发起 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "1", ForceUnits = "cm"))
	float WallProbeDistance = 200.f;

	/** 折线与墙面的距离（cm）：须容得下被推方的身位再加间隙，过小会让物理接触约束把双方推开 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm"))
	float PairSeparation = 100.f;

	/** 沿墙采样步长（cm）：越小越贴合曲面，代价是点数上限更快耗尽、可推进的距离变短 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "10", ForceUnits = "cm"))
	float PathStepDistance = 120.f;

	/**
	 * 摩擦减速度（cm/s²），此处只用于决定折线要扫多长。
	 * 应与 UChaosCharacterWallGrindCheck 上的同名值一致：那边据此决定实际滑多远。
	 * 不一致只会让两者中较短的一方先到，推进随之提前结束。
	 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0"))
	float Deceleration = 900.f;

	/** 折线点数上限（最多 16 点） */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "2", ClampMax = "16"))
	int32 MaxPathPoints = 12;

	/** 命中至开始沿墙滑行之间的定格时长（毫秒）。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "ms"))
	float GrindDelayMs = 400.f;

	/** 被推方短暂眩晕；留空不施加眩晕。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind|Effects")
	TSubclassOf<UGameplayEffect> StunEffect;

	/** 被推方的持续抓取 GE；未配置时由会话维持 Status.Grabbed。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind|Effects")
	TSubclassOf<UGameplayEffect> GrabbedEffect;

	private bool bGrindHeld = false;

	//~Begin UMoverInputAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		APawn OwnerPawn = CachedMoverComp != nullptr ? Cast<APawn>(CachedMoverComp.GetOwner()) : nullptr;
		bGrindHeld = OwnerPawn != nullptr && OwnerPawn.IsLocallyControlled();
	}

	UFUNCTION(BlueprintOverride)
	void OnServerInputWindowOpened()
	{
		if (CachedMoverComp == nullptr)
		{
			return;
		}

		APawn OwnerPawn = Cast<APawn>(CachedMoverComp.GetOwner());
		if (OwnerPawn == nullptr || !OwnerPawn.HasAuthority())
		{
			return;
		}

		MoverTargeting::OpenWallGrindWindow(CachedMoverComp,
			SearchRadius, ImpactHalfAngle, MinImpactSpeed, WallProbeDistance, PairSeparation,
			PathStepDistance, Deceleration, MaxPathPoints, GrindDelayMs, StunEffect, GrabbedEffect);
	}

	UFUNCTION(BlueprintOverride)
	void ProduceMoverInput(UMoverComponent MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
	{
		FYanCharacterInputs YanInputs = MoverData::GetOrAddYanInputs(InputCmd);
		YanInputs.bWantsToWallGrind = bGrindHeld;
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
		bGrindHeld = false;
		MoverTargeting::CloseWallGrindWindow(CachedMoverComp);
	}

	UFUNCTION(BlueprintOverride)
	void OnMoverComponentSet(UMoverComponent OldMoverComp, UMoverComponent NewMoverComp)
	{
		bGrindHeld = false;
		MoverTargeting::CloseWallGrindWindow(OldMoverComp);
	}
	//~End UMoverInputAbility Interface
}
