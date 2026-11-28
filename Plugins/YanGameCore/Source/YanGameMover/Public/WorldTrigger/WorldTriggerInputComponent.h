#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MoverSimulationTypes.h"

#include "WorldTriggerInputComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class APawn;
class UMoverComponent;

/**
 * 把世界触发器（发射板、传送门）的请求写进 Mover 输入包，使其走本地预测并接受服务端权威复核。
 *
 * 输入包只携带触发器标识（TriggerId）与离散参数，不携带目标坐标与速度向量；
 * sim 侧凭 TriggerId 在 FYanWorldTriggerRegistry 快照中复核角色空间范围并独立算出位移结果。
 */
UCLASS(MinimalAPI, ClassGroup = (Mover))
class UWorldTriggerInputComponent : public UActorComponent, public IMoverInputProducerInterface
{
	GENERATED_BODY()

public:
	/** 取 Pawn 上的本组件，没有则创建并登记到其 MoverComponent；Pawn 无 Mover 时返回 null */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	static UE_API UWorldTriggerInputComponent* FindOrAdd(APawn* Pawn);

	/** 请求在下一次输入采样时触发指定发射板 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	UE_API void RequestLaunch(int32 TriggerId);

	/** 请求在下一次输入采样时触发指定入口。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	UE_API void RequestTeleport(int32 TriggerId);

	//~Begin UActorComponent Interface
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	//~End UActorComponent Interface

	//~Begin IMoverInputProducerInterface
	UE_API virtual void ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult) override;
	//~End IMoverInputProducerInterface

private:
	// 取下一个请求序号；0 保留给「尚未有过请求」，回绕时跳过
	static int32 NextRequestId(int32 Serial);

	// 待投递的请求；投递后即清空，脉冲只出现在一帧输入包里
	bool  bPendingLaunch                  = false;
	int32 LaunchRequestSerial             = 0;
	int32 PendingLaunchTriggerId          = 0;
	bool  bPendingTeleport                = false;
	int32 TeleportRequestSerial           = 0;
	int32 PendingTeleportTriggerId        = 0;

	UPROPERTY(Transient)
	TObjectPtr<UMoverComponent> CachedMoverComp;
};

#undef UE_API
