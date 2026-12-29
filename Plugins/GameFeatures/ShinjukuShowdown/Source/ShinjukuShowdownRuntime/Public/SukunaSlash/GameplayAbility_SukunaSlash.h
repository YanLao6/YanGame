#pragma once

#include "Abilities/SlashAbilityTargetData.h"
#include "Abilities/YanGameplayAbility.h"
#include "Containers/Ticker.h"
#include "GameplayTagContainer.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "GameplayAbility_SukunaSlash.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UChaosDestructionProfile;
class UGameplayEffect;

/**
 * 宿傩 Chaos 建筑斩击能力。
 *
 * 按住技能键进入蓄力并实时采样视角位移：蓄力进度决定有界刀面的穿透深度、宽度与 Chaos 断裂应力，
 * 松手前时间窗口内的视角挥动方向决定切面倾角（无主动挥动时退化为水平横斩）。
 *
 * 瞄准与挥砍几何在本地控制端解算并通过 GAS TargetData 同步至服务端，
 * 服务端权威校验后结算路径上的敌方 Pawn 伤害，对命中的 Chaos GeometryCollection 下发定向薄盒破坏场，
 * 对不可破坏静态地面/道路留下池化斩痕 Decal，并触发刀光与切痕 GameplayCue。
 */
UCLASS(MinimalAPI)
class UGameplayAbility_SukunaSlash : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_SukunaSlash(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void InputReleased(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) override;
	//~End UGameplayAbility Interface

	/** 立即结束蓄力并释放本次宿傩斩击；重复调用会被忽略。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash")
	UE_API void ReleaseSlash();

	/** 返回本次蓄力归一化进度 [0, 1]。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash")
	UE_API float GetChargeAlpha() const;

	/** 根据蓄力进度计算当前有界刀面穿透深度（cm）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash")
	UE_API float ComputeCutDepthForCharge(float ChargeAlpha) const;

	/** 根据蓄力进度计算当前有界刀面全宽（cm）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash")
	UE_API float ComputeCutWidthForCharge(float ChargeAlpha) const;

protected:
	/** 斩击最远射程（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Range", meta = (ForceUnits = cm, ClampMin = "100.0"))
	float MaxSlashRange = 6000.0f;

	/** 扇区射线采样数量，越高越不易漏检细柱与角落。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Range", meta = (ClampMin = "3", ClampMax = "31"))
	int32 FanTraceCount = 13;

	/** 单条射线允许穿透的 Pawn 上限。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Range", meta = (ClampMin = "0", ClampMax = "32"))
	int32 MaxPawnPenetrations = 8;

	/** 轻点未蓄力时的有界刀面全宽（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Charge", meta = (ForceUnits = cm, ClampMin = "50.0"))
	float MinSlashWidth = 260.0f;

	/** 蓄满时的有界刀面全宽（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Charge", meta = (ForceUnits = cm, ClampMin = "50.0"))
	float MaxSlashWidth = 1200.0f;

	/** 轻点未蓄力时从建筑入射点向内穿透的切割深度（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Charge", meta = (ForceUnits = cm, ClampMin = "30.0"))
	float MinSlashDepth = 200.0f;

	/** 蓄满时的穿透切割深度（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Charge", meta = (ForceUnits = cm, ClampMin = "30.0"))
	float MaxSlashDepth = 900.0f;

	/** 达到最大蓄力宽度与深度所需的按住时长（s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Charge", meta = (ForceUnits = s, ClampMin = "0.05"))
	float MaxChargeTime = 1.2f;

	/** 决定挥砍倾角的视角位移采样回看窗口（s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Direction", meta = (ForceUnits = s, ClampMin = "0.02"))
	float DirectionSampleWindow = 0.16f;

	/** 窗口内累计视角位移低于该阈值（度）时退化为水平横斩。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Direction", meta = (ForceUnits = deg, ClampMin = "0.0"))
	float MinSlashInputMagnitude = 1.2f;

	/** 切开 Chaos 碎块时沿切面推进方向赋予的基础速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Physics", meta = (ClampMin = "0.0"))
	float ShearSlideSpeed = 200.0f;

	/** 切开 Chaos 碎块时沿法线方向赋予的微小分离速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Physics", meta = (ClampMin = "0.0"))
	float SeparationSpeed = 50.0f;

	/** 是否具备解锁摩天楼上层锚点并触发整段坍塌的特殊权限（普通斩击默认关闭，供未来特殊大招子类开启）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Destruction")
	bool bAllowSkyscraperCollapse = false;

	/** 可选的专属 Chaos 破坏配置覆写；留空时自动读取关卡内 ASlashScarManager 绑定的配置资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Destruction")
	TObjectPtr<UChaosDestructionProfile> DestructionProfileOverride;

	/** 服务端防作弊校验：允许客户端上报斩击起点偏离服务端角色位置的最大距离（cm），需覆盖第三人称相机臂偏移。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Validation", meta = (ForceUnits = cm, ClampMin = "50.0"))
	float MaxAllowedOriginDeviationCm = 800.0f;

	/** 对斩击路径上命中的敌方 Pawn 施加的伤害 GameplayEffect；留空则仅破坏场景不扣血。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Damage")
	TSubclassOf<UGameplayEffect> SlashDamageEffect;

	/** 释放斩击时触发的刀光弧线 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Effects")
	FGameplayTag SlashArcCueTag;

	/** 命中 Chaos 可破坏建筑时在切口处触发的红痕/裂响 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Effects")
	FGameplayTag CutCrackCueTag;

	/** 斩击扫过不可破坏地面或道路留下斩痕时触发的 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Effects")
	FGameplayTag SurfaceScarCueTag;

	/** 蓄力期间是否在本地绘制实时有界斩击切面引导框，便于玩家把握倾角与蓄力范围。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Preview")
	bool bShowLocalChargePreview = true;

private:
	struct FSlashRotationSample
	{
		float TimeSeconds = 0.0f;
		FVector2D Delta = FVector2D::ZeroVector;
	};

	void StartRotationSampling();
	void StopRotationSampling();
	bool TickSampleRotation(float DeltaTime);

	// 聚合采样窗口内的视角位移，产出屏幕空间单位挥砍方向
	FVector2D ComputeSampledSlashDirection() const;

	// 计算当前视角下的原点、视线、挥砍方向与切面法线
	bool ResolveLocalViewFrame(FVector& OutOrigin, FVector& OutAimDir, FVector& OutSlashDir, FVector& OutPlaneNormal) const;

	// 本地端解算并提交 TargetData 至服务端
	void SubmitLocalSlashTargetData();

	// 服务端收到 TargetData 后的权威执行入口
	void HandleTargetDataReceived(const FGameplayAbilityTargetDataHandle& DataHandle, FGameplayTag ApplicationTag);

	// 在服务端扫描有界刀面，结算 Pawn 伤害、下发 Chaos 定向薄盒破坏场并在不可破坏表面落斩痕
	void ExecuteAuthoritativeSlash(const FSlashAbilityTargetData_Geometry& GeometryData);

	// 清理 ASC 上绑定的 TargetData 回调
	void UnbindTargetDataDelegate();

	TArray<FSlashRotationSample> RotationSamples;
	FRotator LastControlRotation = FRotator::ZeroRotator;
	FTSTicker::FDelegateHandle RotationSampleTickerHandle;
	FDelegateHandle TargetDataDelegateHandle;

	float ChargeElapsedTime = 0.0f;
	bool bSlashReleased = false;
	bool bSlashExecuted = false;
};

#undef UE_API
