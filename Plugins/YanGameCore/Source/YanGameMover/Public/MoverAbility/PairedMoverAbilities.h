#pragma once

#include "MoverAbility/MoverInputAbility.h"

#include "PairedMoverAbilities.generated.h"

#define UE_API YANGAMEMOVER_API

class UGameplayEffect;

/** 本地接触预测通过后持续上报抓取意图，双方落位由服务端裁决。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverClinchInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverClinchInputAbility();

	/** 客户端目标搜索半径。 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SearchRadius = 400.f;

	/** 目标和发起者速度方向之间的最大夹角。 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float ImpactHalfAngle = 60.f;

	/** 双方胶囊表面之间的额外间隙。 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SurfaceClearance = 5.f;

	/** 本地预测允许发起抓取的最小水平速度。 */
	UPROPERTY(EditDefaultsOnly, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 700.f;

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	bool bClinchActive = false;
};

/** 请求服务端解除当前的抓取或贴墙推进会话。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverBreakFreeInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	//~End UMoverInputAbility Interface
};

/** 在 GAS 授权窗口内持续提交贴墙推进意图，由服务端扫描和调度双方。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverWallGrindInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverWallGrindInputAbility();

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SearchRadius = 400.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float ImpactHalfAngle = 60.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 700.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "1", ForceUnits = "cm"))
	float WallProbeDistance = 200.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm"))
	float PairSeparation = 100.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "10", ForceUnits = "cm"))
	float PathStepDistance = 120.f;

	/** 决定轨迹扫描长度，应与仿真侧的摩擦减速度一致。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0"))
	float Deceleration = 900.f;

	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "2", ClampMax = "16"))
	int32 MaxPathPoints = 12;

	/** 命中至开始滑行之间的定格时长。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "ms"))
	float GrindDelayMs = 400.f;

	/** 被推方的短暂眩晕效果；留空不施加。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind|Effects")
	TSubclassOf<UGameplayEffect> StunEffect;

	/** 被推方的持续抓取效果；留空时由会话维持 Status.Grabbed。 */
	UPROPERTY(EditDefaultsOnly, Category = "WallGrind|Effects")
	TSubclassOf<UGameplayEffect> GrabbedEffect;

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent* NewMoverComp) override;
	UE_API virtual void OnServerInputWindowOpenedNative() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	bool bGrindHeld = false;
};

#undef UE_API
