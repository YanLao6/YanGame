#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "NativeGameplayTags.h"

#include "YanClinchAuthorityComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class FYanMoverAbilityAuth;
class UGameplayEffect;
class UMoverComponent;
struct FActiveGameplayEffectHandle;

/**
 * 被抓状态标签，由 GrabbedEffect 授予。
 *
 * 与 Mover.IsClinched 分属两层且不可互换：后者随 LayeredMove 存在于仿真状态，管的是「能否移动」；
 * 本标签存在于 ASC，管的是「能否放技能」。挣脱须同时解除两者。
 */
YANGAMEMOVER_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_Grabbed);

/** 贴身抓取的服务器裁决器。按 GAS 激活核销，并从同一选人结果向双方调度运动。 */
UCLASS(MinimalAPI, Blueprintable, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UYanClinchAuthorityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UYanClinchAuthorityComponent();

	//~Begin UActorComponent Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~End UActorComponent Interface

	/** 发起方 GAS 激活关闭时立即结束当前会话。 */
	static void OnClinchAbilityEnded(const AActor* Instigator);

	/** 服务端挣脱能力请求结束目标当前参与的抓取。 */
	static void BreakFree(AActor* Target);

	/** Actor 已被待提交、活动或待停止的 Clinch 会话占用。 */
	static UE_API bool IsParticipant(const AActor* Actor);

protected:
	/**
	 * 复检搜索半径（cm）。取值应略大于发起端的搜索半径：发起端看到的目标位置是插值外推的结果，
	 * 与服务器上的真值有出入，口径完全一致会让边界处的合法抓取被误判为无效。
	 */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float VerifyRadius = 500.f;

	/** 复检时与速度方向的夹角上限（度），同样比发起端放宽 */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float VerifyHalfAngle = 90.f;

	/** 被抓方水平回正的速度上限（cm/s） */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 600.f;

	/** 被抓方被扳向发起方的转向速率上限（度/秒） */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "1"))
	float TurnRateDegrees = 720.f;

	/** 被抓方钉制效果的存续上限（秒），到期强制解除 */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float MaxDurationSeconds = 8.f;

	/** 服务端复核发起端所需的最小水平速度（cm/s），防止原地静止伪造抓取 */
	UPROPERTY(EditAnywhere, Category = "Clinch|Security", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 600.f;

	/** 服务端允许的下落起始延迟上限（毫秒），阻断伪造极大时间戳把被抓方定死在空中 */
	UPROPERTY(EditAnywhere, Category = "Clinch|Security", meta = (ClampMin = "0", ForceUnits = "ms"))
	float MaxFallDelayMs = 600.f;

	/** 两侧运动生效后等待共同下落的时长（毫秒）。 */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "ms"))
	float FallDelayMs = 400.f;

	/** 计算发起方锚点时额外保留的胶囊间隙（厘米）。 */
	UPROPERTY(EditAnywhere, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SurfaceClearance = 5.f;

	/** 会话生效后施加短时眩晕，眩晕期间禁止挣脱。留空则跳过。 */
	UPROPERTY(EditAnywhere, Category = "Clinch|Effects")
	TSubclassOf<UGameplayEffect> StunEffect;

	/**
	 * 被抓效果：与钉制同寿，仅放行挣脱技能。
	 * 放行由 UModularAbilityTagRelationshipMapping 集中配置，无须逐个技能填写激活条件。
	 * 会话结束时清理本次施加的效果。留空则跳过。
	 */
	UPROPERTY(EditAnywhere, Category = "Clinch|Effects")
	TSubclassOf<UGameplayEffect> GrabbedEffect;

private:
	struct FClinchSession;

	void ResolveClinch(FYanMoverAbilityAuth& Auth, FGameplayTag Channel);
	void UpdateClinch();
	void EndClinch();
	void ClearClinch();
	FActiveGameplayEffectHandle ApplyClinchEffect(FClinchSession& Current, TSubclassOf<UGameplayEffect> EffectClass) const;

	UFUNCTION()
	void OnTargetEndPlay(AActor* Target, EEndPlayReason::Type EndPlayReason);

	TSharedPtr<FClinchSession> Session;

	UPROPERTY(Transient)
	TObjectPtr<UMoverComponent> CachedMoverComp;
};

#undef UE_API
