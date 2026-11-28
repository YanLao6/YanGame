/**
 * AYanTeleportActor — 传送门：Pawn 踩入盒形触发区即被送到 TeleportingTarget 中随机一扇门的出口。
 *
 * 出口箭头、Niagara 门面与盒形触发区由蓝图的 SCS 提供，本类只按类型解析：
 * 出口箭头的位置与朝向逐实例摆放，把组件搬进脚本会让这些覆盖失效。
 *
 * BeginPlay 登记入口触发盒与候选出口。本地重叠提交入口意图，仿真根据登记快照和同步状态裁决。
 * 出口点须落在目的门的触发区之外，可配置出口速度把角色推离触发区。
 * Mover 在游戏线程应用仿真输出时更新本地镜头，并按结果在各端触发 GameplayCue。
 *
 * 两门之间只差一个偏航角：以玩家穿过本门的方向对齐目的门的出口方向，视角、身体朝向、
 * 入口偏移与入口速度都整体转过这个角，玩家在入口门坐标系里怎样，在出口门坐标系里就怎样。
 * 引擎 Teleport 按「当前朝向 → 目标朝向」的差旋转速度，故目标朝向须是转过该角的自身朝向而非出口方向。
 */
class AYanTeleportActor : AActor
{
	/** 候选目的门，触发时随机取一扇；为空则本门只作接收端 */
	UPROPERTY(EditAnywhere, Category = "Teleporter")
	TArray<AYanTeleportActor> TeleportingTarget;

	/** 传送后把玩家视角按两门偏航差转过去，正对本门进则正背目的门出；关闭则视角不动 */
	UPROPERTY(EditAnywhere, Category = "Teleporter")
	bool bForceDirection = true;

	/** 传送后以 LaunchMultiplier 的速率沿出口方向推出，关闭则保留按两门偏航差转向后的入口速度 */
	UPROPERTY(EditAnywhere, Category = "Teleporter")
	bool bLaunchOnTeleport = true;

	/** 出口速率（cm/s），仅 bLaunchOnTeleport 为真时生效 */
	UPROPERTY(EditAnywhere, Category = "Teleporter", Meta = (EditCondition = "bLaunchOnTeleport", ForceUnits = "cm/s"))
	float LaunchMultiplier = 1250.0f;

	/** 出口点叠加玩家在入口门面上的相对偏移，从门的哪一处进就从对应处出 */
	UPROPERTY(EditAnywhere, Category = "Teleporter")
	bool bKeepRelativeEntryUponExit = false;

	/**
	 * 本门作为目的门时叠加在出口点上的偏移（cm），以出口箭头为坐标系：X 沿出口方向、Y 向右、Z 向上。
	 * 用于把落点推离本门触发区，避免玩家落地后一移动就再次触发、在两门间来回穿梭。
	 */
	UPROPERTY(EditAnywhere, Category = "Teleporter", Meta = (ForceUnits = "cm"))
	FVector ExitOffset = FVector::ZeroVector;

	/** 只作接收端：触发区不参与重叠 */
	UPROPERTY(EditAnywhere, Category = "Teleporter")
	bool bReceiverOnly = false;

	/** 触发时在目标 Pawn 上执行的 GameplayCue */
	UPROPERTY(EditDefaultsOnly, Category = "Teleporter")
	FGameplayTag ActivateCueTag = FGameplayTag::RequestGameplayTag(n"GameplayCue.World.Teleporter.Activate");

	// 以下为 Niagara 门面参数，构造时整体写入
	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterHeight = 800.0f;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterWidth = 400.0f;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterEdgeWidth = 10.0f;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	int TeleporterNumPlanes = 500;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterSpread = 100.0f;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterPhase = 5.0f;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	bool bTeleporterInwardMotion = true;

	UPROPERTY(EditAnywhere, Category = "Teleporter Size")
	float TeleporterBrightness = 1.0f;

	/** 最近一次由仿真确认的目的门，供 GameplayCue 点亮出口门面。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Teleporter")
	AYanTeleportActor TeleporterDestination;

	/** 门面动画的触发计数：Niagara 以该值的变化作为动画起点，由 GameplayCue 经 NotifyTeleporterEntry 推进 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Teleporter")
	int TeleporterEntered = 0;

	// 相对入口偏移的竖直上限须留出这段余量，避免把人送到门面顶部之外
	private const float ExitHeightMargin = 100.0f;

	// 计数回绕上限，只是避免整数溢出，Niagara 只关心值有没有变
	private const int TeleporterEnteredWrap = 1000000;

	// 登记在 UYanWorldTriggerSubsystem 中的稳定触发器标识；0 表示未登记或仅作接收端
	private int RegisteredTriggerId = 0;
	private TMap<int, AYanTeleportActor> RegisteredDestinations;

	//~Begin AActor Interface
	UFUNCTION(BlueprintOverride)
	void ConstructionScript()
	{
		UNiagaraComponent Niagara = UNiagaraComponent::Get(this);
		if (Niagara != nullptr)
		{
			Niagara.SetVariableFloat(n"EdgeWidth", TeleporterEdgeWidth);
			Niagara.SetVariableFloat(n"PortalWidth", TeleporterWidth);
			Niagara.SetVariableFloat(n"PortalHeight", TeleporterHeight);
			Niagara.SetVariableInt(n"NumPlanes", TeleporterNumPlanes);
			Niagara.SetVariableFloat(n"Spread", TeleporterSpread);
			Niagara.SetVariableFloat(n"Phase", TeleporterPhase);
			// 粒子系统自带值为 1，留着首次触发不会播放
			Niagara.SetVariableInt(n"SystemEntered", 0);
			Niagara.SetVariableFloat(n"Brightness", TeleporterBrightness);
			Niagara.SetVariableBool(n"Inward", bTeleporterInwardMotion);
		}

		UBoxComponent Box = UBoxComponent::Get(this);
		if (Box != nullptr && bReceiverOnly)
		{
			Box.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}

	UFUNCTION(BlueprintOverride)
	void BeginPlay()
	{
		UBoxComponent Box = UBoxComponent::Get(this);
		if (Box != nullptr && !bReceiverOnly)
		{
			RegisterToWorldTriggerSubsystem(Box);
			if (RegisteredTriggerId != 0)
			{
				Box.OnComponentBeginOverlap.AddUFunction(this, n"HandleBeginOverlap");
				UYanWorldTriggerSubsystem Triggers = UYanWorldTriggerSubsystem::Get();
				if (Triggers != nullptr)
				{
					Triggers.OnTeleportPresented.AddUFunction(this, n"HandleTeleportPresented");
				}
			}
		}
	}

	UFUNCTION(BlueprintOverride)
	void EndPlay(EEndPlayReason EndPlayReason)
	{
		if (RegisteredTriggerId != 0)
		{
			UYanWorldTriggerSubsystem Triggers = UYanWorldTriggerSubsystem::Get();
			if (Triggers != nullptr)
			{
				Triggers.OnTeleportPresented.Unbind(this, n"HandleTeleportPresented");
			}
			UYanWorldTriggerSubsystem::UnregisterTrigger(this);
			RegisteredTriggerId = 0;
		}
		RegisteredDestinations.Reset();
	}
	//~End AActor Interface

	/** 出口点（世界空间），取出口箭头位置并叠加 ExitOffset */
	FVector GetExitLocation() const
	{
		UArrowComponent ExitDirection = UArrowComponent::Get(this);
		if (ExitDirection != nullptr)
		{
			return ExitDirection.GetWorldLocation() + ExitDirection.GetComponentQuat().RotateVector(ExitOffset);
		}
		return GetActorLocation() + GetActorQuat().RotateVector(ExitOffset);
	}

	/** 出口方向（世界空间），取出口箭头朝向 */
	FVector GetExitForward() const
	{
		UArrowComponent ExitDirection = UArrowComponent::Get(this);
		return ExitDirection != nullptr ? ExitDirection.GetForwardVector() : GetActorForwardVector();
	}

	/**
	 * 推进门面动画：计数加一写进 Niagara 的 SystemEntered，UseDirection 区分入口（正向）与出口（反向）。
	 * 由 GameplayCue 在各端调用，入口门与出口门各一次。
	 */
	UFUNCTION(BlueprintCallable, Category = "Teleporter")
	void NotifyTeleporterEntry(bool bEnter)
	{
		TeleporterEntered = (TeleporterEntered + 1) % TeleporterEnteredWrap;

		UNiagaraComponent Niagara = UNiagaraComponent::Get(this);
		if (Niagara != nullptr)
		{
			Niagara.SetVariableInt(n"SystemEntered", TeleporterEntered);
			Niagara.SetVariableFloat(n"UseDirection", bEnter ? 1.0f : -0.8f);
		}
	}

	private void RegisterToWorldTriggerSubsystem(UBoxComponent Box)
	{
		RegisteredDestinations.Reset();
		FYanTeleporterRegistration Registration;
		Registration.bForceDirection = bForceDirection;
		Registration.PortalLocation            = GetActorLocation();
		Registration.PortalNormal              = GetActorForwardVector();
		Registration.MaxRelativeOffsetZ        = Math::Max(0.0f, TeleporterHeight - ExitHeightMargin);
		Registration.bKeepRelativeEntryUponExit = bKeepRelativeEntryUponExit;
		Registration.bLaunchOnTeleport         = bLaunchOnTeleport;
		Registration.LaunchMultiplier          = LaunchMultiplier;

		for (AYanTeleportActor Target : TeleportingTarget)
		{
			const int DestinationId = UYanWorldTriggerSubsystem::ComputeTriggerId(Target);
			if (DestinationId == 0 || RegisteredDestinations.Contains(DestinationId))
			{
				continue;
			}

			FYanTeleporterDestination DestSnapshot;
			DestSnapshot.DestinationId = DestinationId;
			DestSnapshot.ExitLocation = Target.GetExitLocation();
			DestSnapshot.ExitForward = Target.GetExitForward();
			Registration.Destinations.Add(DestSnapshot);
			RegisteredDestinations.Add(DestinationId, Target);
		}

		RegisteredTriggerId = UYanWorldTriggerSubsystem::RegisterTeleporter(this, Box, Registration);
	}

	UFUNCTION()
	private void HandleBeginOverlap(UPrimitiveComponent OverlappedComponent, AActor OtherActor, UPrimitiveComponent OtherComp, int OtherBodyIndex, bool bFromSweep, const FHitResult&in Hit)
	{
		APawn OtherPawn = Cast<APawn>(OtherActor);
		if (OtherPawn == nullptr || !OtherPawn.IsLocallyControlled() || RegisteredTriggerId == 0)
		{
			return;
		}

		UWorldTriggerInputComponent TriggerInput = UWorldTriggerInputComponent::FindOrAdd(OtherPawn);
		if (TriggerInput != nullptr)
		{
			TriggerInput.RequestTeleport(RegisteredTriggerId);
		}
	}

	UFUNCTION()
	private void HandleTeleportPresented(APawn Pawn, int TriggerId, int DestinationId)
	{
		if (TriggerId != RegisteredTriggerId || !RegisteredDestinations.Contains(DestinationId))
		{
			return;
		}

		TeleporterDestination = RegisteredDestinations[DestinationId];
		FGameplayCueParameters CueParams;
		CueParams.EffectCauser = this;
		CueParams.Instigator = Pawn;
		YanGameplayCue::ExecuteGameplayCuePredicted(Pawn, ActivateCueTag, CueParams);
	}
}
