// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/Character/ChaosCharacterMoverComponent.h"
#include "YanMoverComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class UMoverSet;
class UPawnDataFragment_MoverSets;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBlinkFinished, int32, RequestId);

/**
 * 项目角色 Mover 组件。
 *
 * 继承 UChaosCharacterMoverComponent，模拟运行在 Chaos 物理线程（异步）。
 *
 * 无 MoverSet Fragment 时使用组件蓝图 Class Defaults；配置集合在模拟初始化前独立实例化。
 * 默认运动模式、转换、共享设置只允许在组件蓝图的 Class Defaults 上编辑；
 * 挂到 Pawn 上的组件模板与关卡实例一律只读。内联子对象若散落在各 Pawn 蓝图的组件模板上，
 * 子蓝图的继承覆写会与父模板共享同一批私有对象，保存时报 Illegal reference to private object。
 */
UCLASS(MinimalAPI, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class UYanMoverComponent : public UChaosCharacterMoverComponent
{
	GENERATED_BODY()

public:
	UE_API UYanMoverComponent();

	/** 仅在权威仿真结束技能 Blink 后于游戏线程广播。 */
	UPROPERTY(BlueprintAssignable)
	FBlinkFinished OnBlinkFinished;

	/** 等待 PawnData 并安装移动配置；返回 true 后才允许初始化物理状态机。 */
	UE_API bool PrepareMovementConfiguration();

	/** 首次模拟初始化前扩展组件配置；重复安装同一配置不产生新实例。 */
	UE_API bool InstallMoverSets(const UPawnDataFragment_MoverSets& Configuration);

	//~Begin UActorComponent Interface
	UE_API virtual void BeginPlay() override;
	//~End UActorComponent Interface

	//~Begin UMoverComponent Interface
	UE_API virtual void GetDefaultInputAndState(FMoverInputCmdContext& OutInputCmd, FMoverSyncState& OutSyncState, FMoverAuxStateContext& OutAuxState) const override;
	//~End UMoverComponent Interface

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMoverSet>> InstalledMoverSets;

	TWeakObjectPtr<const UPawnDataFragment_MoverSets> AppliedMoverConfiguration;
	bool bMovementConfigurationReady = false;
	bool bMovementConfigurationRejected = false;
};

#undef UE_API
