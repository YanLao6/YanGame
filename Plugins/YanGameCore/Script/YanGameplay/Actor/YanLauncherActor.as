/**
 * 发射器的两种施力方式，由子蓝图在 CDO 上选定。
 */
enum EYanLauncherMode
{
	/** 沿 Pawn 朝向水平推出并抬起，速度按 Multiplier 放大；可改用 Target 小部件反算落点 */
	Push,
	/** 只把 Pawn 竖直顶起，UpOverride 即竖直速度 */
	Up
}

/**
 * AYanLauncherActor — 发射板：Pawn 踩入球形触发区即被沿 Pawn 朝向弹出。
 *
 * 网格、点光与球形触发区由子蓝图的 SCS 提供，本类只按类型解析，不自带组件：
 * 关卡里已有大量实例对这些组件做了逐实例覆盖，把组件搬进脚本会让覆盖全部失效。
 *
 * 施力走本地预测 + 服务端权威复核：BeginPlay 时把触发球与发射参数快照登记进 UYanWorldTriggerSubsystem，
 * 本地受控端仅把发射板 TriggerId 经 UWorldTriggerInputComponent 写进输入包，
 * 双端 sim 在 UChaosCharacterLaunchPadCheck 中复核距离与下坠门槛并按同步朝向同构算出叠加速度。
 * 两种模式都是叠加而非覆盖——Up 模式落入时下坠速度会抵消一部分抬升，
 * 需要在关卡里按落入速度调 UpOverride。
 *
 * GameplayCue 仅由服务器在仿真确认施力后经目标 ASC 多播；重叠只提交移动意图。
 * 由 AI 控制的 Pawn 不触发：Bot 走默认 Mover 后端，没有本地输入包。
 */
class AYanLauncherActor : AActor
{
	/** 施力方式，Push/Up 子蓝图各自在 CDO 上固定 */
	UPROPERTY(EditDefaultsOnly, Category = "Launcher")
	EYanLauncherMode LaunchMode = EYanLauncherMode::Push;

	/** Push：竖直分量，与水平朝向一同乘以 Multiplier；Up：竖直速度本身（cm/s） */
	UPROPERTY(EditAnywhere, Category = "Launcher")
	float UpOverride = 0.3f;

	/** Push 模式的速度倍率，作用于 (Forward.X, Forward.Y, UpOverride) */
	UPROPERTY(EditAnywhere, Category = "Launcher", Meta = (EditCondition = "LaunchMode == EYanLauncherMode::Push", EditConditionHides))
	float Multiplier = 1500.0f;

	/** Push 模式改用 Target 小部件反算发射速度，忽略 UpOverride 与 Multiplier */
	UPROPERTY(EditAnywhere, Category = "Launcher", Meta = (EditCondition = "LaunchMode == EYanLauncherMode::Push", EditConditionHides))
	bool bUseTarget = false;

	/** 期望落点（本地空间），只取其水平距离与高度；构造时被 XYBounds/ZBounds 夹住 */
	UPROPERTY(EditAnywhere, Category = "Launcher", Meta = (MakeEditWidget, EditCondition = "bUseTarget && LaunchMode == EYanLauncherMode::Push", EditConditionHides))
	FVector Target = FVector(150.0, 0.0, 0.0);

	/** 落入速度低于此值（下坠更快）且 bDoNotActivateOnFallEntry 为真时不触发 */
	UPROPERTY(EditAnywhere, Category = "Launcher", Meta = (ForceUnits = "cm/s"))
	float MinimumVerticalVelocityAllowed = -450.0f;

	/** 高速坠入时不触发，避免把下落中的玩家再度弹起 */
	UPROPERTY(EditAnywhere, Category = "Launcher")
	bool bDoNotActivateOnFallEntry = false;

	/** 触发时在目标 Pawn 上执行的 GameplayCue */
	UPROPERTY(EditDefaultsOnly, Category = "Launcher")
	FGameplayTag ActivateCueTag = FGameplayTag::RequestGameplayTag(n"GameplayCue.World.Launcher.Activate");

	UPROPERTY(EditAnywhere, Category = "Launcher|Visual")
	FLinearColor LightColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);

	UPROPERTY(EditAnywhere, Category = "Launcher|Visual")
	float LightIntensity = 60.0f;

	UPROPERTY(EditAnywhere, Category = "Launcher|Visual")
	float LightAttenuation = 250.0f;

	/** 写入网格材质的 Intensity 参数 */
	UPROPERTY(EditAnywhere, Category = "Launcher|Visual")
	float GlowIntensity = 15.0f;

	UPROPERTY(EditAnywhere, Category = "Launcher|Visual")
	float SphereRadius = 100.0f;

	// Target 的可编辑范围，超出后落点反算会失真
	private const float XYBounds = 5500.0f;
	private const float ZBounds  = 500.0f;

	// 登记在 UYanWorldTriggerSubsystem 中的稳定触发器标识
	private int RegisteredTriggerId = 0;

	//~Begin AActor Interface
	UFUNCTION(BlueprintOverride)
	void ConstructionScript()
	{
		UStaticMeshComponent LauncherMesh = UStaticMeshComponent::Get(this);
		if (LauncherMesh != nullptr)
		{
			UMaterialInstanceDynamic Material = LauncherMesh.CreateDynamicMaterialInstance(0, LauncherMesh.GetMaterial(0));
			if (Material != nullptr)
			{
				Material.SetScalarParameterValue(n"Intensity", GlowIntensity);
				Material.SetVectorParameterValue(n"Color", LightColor);
			}
		}

		UPointLightComponent PointLight = UPointLightComponent::Get(this);
		if (PointLight != nullptr)
		{
			PointLight.SetLightColor(LightColor);
			PointLight.SetIntensity(LightIntensity);
			PointLight.SetAttenuationRadius(LightAttenuation);
		}

		USphereComponent Sphere = USphereComponent::Get(this);
		if (Sphere != nullptr)
		{
			Sphere.SetSphereRadius(SphereRadius);
		}

		// 落点只在 X-Z 平面内取值，Y 恒为 0
		Target.X = Math::Clamp(Target.X, -XYBounds, XYBounds);
		Target.Y = 0.0;
		Target.Z = Math::Clamp(Target.Z, -ZBounds, ZBounds);
	}

	UFUNCTION(BlueprintOverride)
	void BeginPlay()
	{
		USphereComponent Sphere = USphereComponent::Get(this);
		if (Sphere != nullptr)
		{
			FYanLaunchPadRegistration Registration;
			Registration.bVerticalOnly                  = (LaunchMode == EYanLauncherMode::Up);
			Registration.UpOverride                     = UpOverride;
			Registration.Multiplier                     = Multiplier;
			Registration.bUseTarget                     = bUseTarget;
			Registration.Target                         = Target;
			Registration.bDoNotActivateOnFallEntry      = bDoNotActivateOnFallEntry;
			Registration.MinimumVerticalVelocityAllowed = MinimumVerticalVelocityAllowed;
			RegisteredTriggerId                         = UYanWorldTriggerSubsystem::RegisterLaunchPad(this, Sphere, Registration);

			if (RegisteredTriggerId != 0)
			{
				Sphere.OnComponentBeginOverlap.AddUFunction(this, n"HandleBeginOverlap");
				UYanWorldTriggerSubsystem Triggers = UYanWorldTriggerSubsystem::Get();
				if (HasAuthority() && Triggers != nullptr)
				{
					Triggers.OnLaunchApplied.AddUFunction(this, n"HandleLaunchApplied");
				}
			}
		}
	}

	UFUNCTION(BlueprintOverride)
	void EndPlay(EEndPlayReason EndPlayReason)
	{
		if (RegisteredTriggerId != 0)
		{
			USphereComponent Sphere = USphereComponent::Get(this);
			if (Sphere != nullptr)
			{
				Sphere.OnComponentBeginOverlap.Unbind(this, n"HandleBeginOverlap");
			}
			UYanWorldTriggerSubsystem Triggers = UYanWorldTriggerSubsystem::Get();
			if (HasAuthority() && Triggers != nullptr)
			{
				Triggers.OnLaunchApplied.Unbind(this, n"HandleLaunchApplied");
			}
			UYanWorldTriggerSubsystem::UnregisterTrigger(this);
			RegisteredTriggerId = 0;
		}
	}
	//~End AActor Interface

	UFUNCTION()
	private void HandleBeginOverlap(UPrimitiveComponent OverlappedComponent, AActor OtherActor,
	UPrimitiveComponent OtherComp, int OtherBodyIndex, bool bFromSweep, const FHitResult&in Hit)
	{
		if (RegisteredTriggerId == 0)
		{
			return;
		}

		APawn OtherPawn = Cast<APawn>(OtherActor);
		if (OtherPawn == nullptr || !OtherPawn.IsLocallyControlled() || Cast<AAIController>(OtherPawn.Controller) != nullptr)
		{
			return;
		}

		UMoverComponent MoverComp = UMoverComponent::Get(OtherPawn);
		if (MoverComp == nullptr)
		{
			return;
		}

		if (bDoNotActivateOnFallEntry && MoverComp.GetVelocity().Z < MinimumVerticalVelocityAllowed)
		{
			return;
		}

		UWorldTriggerInputComponent TriggerInput = UWorldTriggerInputComponent::FindOrAdd(OtherPawn);
		if (TriggerInput != nullptr)
		{
			TriggerInput.RequestLaunch(RegisteredTriggerId);
		}
	}

	UFUNCTION()
	private void HandleLaunchApplied(APawn TargetPawn, int TriggerId, int RequestId)
	{
		if (!HasAuthority() || TriggerId != RegisteredTriggerId || RequestId <= 0 || TargetPawn == nullptr)
		{
			return;
		}
		UAbilitySystemComponent TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(TargetPawn);
		if (TargetASC == nullptr || !ActivateCueTag.IsValid())
		{
			return;
		}

		TargetASC.ExecuteGameplayCueWithParameters(ActivateCueTag, MakeActivateCueParameters(TargetPawn));
	}

	private FGameplayCueParameters MakeActivateCueParameters(APawn TargetPawn)
	{
		FGameplayCueParameters CueParams;
		// 兼容现有 Cue 处理器：使用允许本地受控 Pawn 播放的标记；此处没有预测副本。
		CueParams.RawMagnitude = 1.0f;
		CueParams.Location     = GetActorLocation();
		CueParams.EffectCauser = this;
		CueParams.Instigator   = TargetPawn;
		return CueParams;
	}
}
