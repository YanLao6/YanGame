#pragma once

#include "CoreMinimal.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Subsystems/WorldSubsystem.h"

#include "YanWorldTriggerRegistry.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class UBoxComponent;
class USphereComponent;
struct FPortalEntry;

/** 传送门的单个候选出口快照（纯值数据，供物理线程直接读取） */
USTRUCT(BlueprintType)
struct FYanTeleporterDestination
{
	GENERATED_BODY()

	/** 目的门的跨端稳定标识，即使它只作接收端也有效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	int32 DestinationId = 0;

	/** 出口世界坐标（已叠加目的门 ExitOffset） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector ExitLocation = FVector::ZeroVector;

	/** 出口前向单位向量（世界空间） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector ExitForward = FVector::ForwardVector;
};

/** 传送门静态配置与入口几何快照 */
USTRUCT(BlueprintType)
struct FYanTeleporterRegistration
{
	GENERATED_BODY()

	/** 入口触发盒的无缩放世界变换（位置 + 旋转，Scale 恒为 1） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FTransform TriggerTransform = FTransform::Identity;

	/** 入口触发盒计入组件缩放后的半尺寸（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector TriggerBoxExtent = FVector::ZeroVector;

	/** 入口门根位置（世界空间），用于投影计算入口相对偏移 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector PortalLocation = FVector::ZeroVector;

	/** 入口门前向法线（世界空间单位向量） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector PortalNormal = FVector::ForwardVector;

	/** 入口相对偏移的竖直上限（TeleporterHeight - ExitHeightMargin，cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float MaxRelativeOffsetZ = 0.0f;

	/** 是否保留玩家在入口门面上的相对偏移 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bKeepRelativeEntryUponExit = false;

	/** 传送后是否将出口速度覆盖为沿出口方向的推出速度 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bLaunchOnTeleport = true;

	/** 传送完成时将视角旋转相同的偏航角。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bForceDirection = true;

	/** 出口推出速率（cm/s），仅 bLaunchOnTeleport 为真时生效 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float LaunchMultiplier = 1250.0f;

	/** 候选目的门快照，按稳定标识查找，不依赖列表顺序。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	TArray<FYanTeleporterDestination> Destinations;
};

/** 发射板静态配置与触发球快照 */
USTRUCT(BlueprintType)
struct FYanLaunchPadRegistration
{
	GENERATED_BODY()

	/** 触发球中心（世界空间） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector SphereCenter = FVector::ZeroVector;

	/** 触发球计入缩放后的半径（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float SphereRadius = 100.0f;

	/** true 对应 Up 模式（只设竖直分量为 UpOverride），false 对应 Push 模式 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bVerticalOnly = false;

	/** Push：竖直分量系数；Up：竖直速度本身（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float UpOverride = 0.3f;

	/** Push 模式的速度倍率 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float Multiplier = 1500.0f;

	/** Push 模式下是否改由 Target 落点反算发射速度 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bUseTarget = false;

	/** 期望落点（本地空间，X-Z 平面），仅 bUseTarget 为真时参与计算 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	FVector Target = FVector::ZeroVector;

	/** 高速下坠进入时是否拒绝触发 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	bool bDoNotActivateOnFallEntry = false;

	/** 允许触发的最低竖直速度（cm/s），仅 bDoNotActivateOnFallEntry 为真时生效 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Mover|WorldTrigger")
	float MinimumVerticalVelocityAllowed = -450.0f;
};

/**
 * 线程安全的世界触发器纯数据快照表。
 *
 * 游戏线程在触发器 BeginPlay / EndPlay 时加写锁维护；Chaos 物理线程在 Transition 的
 * Evaluate / Trigger 中加读锁查询，全程不触碰任何 UObject，既支持异步物理预测又保证服务端权威校验。
 */
class FYanWorldTriggerRegistry
{
public:
	UE_API void SetTeleporter(int32 TriggerId, const FYanTeleporterRegistration& Data);
	UE_API void SetLaunchPad(int32 TriggerId, const FYanLaunchPadRegistration& Data);
	UE_API void RemoveTrigger(int32 TriggerId);
	UE_API void Reset();

	UE_API bool FindTeleporter(int32 TriggerId, FYanTeleporterRegistration& OutData) const;
	UE_API bool FindLaunchPad(int32 TriggerId, FYanLaunchPadRegistration& OutData) const;

	/** 根据仿真胶囊更新各入口的驻留记录，出口与入门侧只在首次进入时确定。 */
	void UpdatePortalEntries(TArray<FPortalEntry>& Entries, const FVector& Location, const FVector& Velocity,
		float CapsuleRadius, float CapsuleHalfHeight, uint32 TeleportCount) const;

	/** 判定世界空间竖直胶囊体是否落在有向触发盒（外扩 Tolerance）之内 */
	static UE_API bool IsCapsuleWithinBox(const FVector& CapsuleCenter, float CapsuleRadius, float CapsuleHalfHeight, const FTransform& BoxTransform, const FVector& BoxExtent, float Tolerance);

	/** 判定世界空间竖直胶囊体是否落在触发球（外扩 Tolerance）之内 */
	static UE_API bool IsCapsuleWithinSphere(const FVector& CapsuleCenter, float CapsuleRadius, float CapsuleHalfHeight, const FVector& SphereCenter, float SphereRadius, float Tolerance);

	/** 按发射板配置与 Pawn 朝向求取叠加速度，双端同构复现脚本侧公式 */
	static UE_API FVector ComputeLaunchPadVelocity(const FYanLaunchPadRegistration& Pad, const FVector& PawnForward);

private:
	mutable FTransactionallySafeRWLock      Lock;
	TMap<int32, FYanTeleporterRegistration> Teleporters;
	TMap<int32, FYanLaunchPadRegistration>  LaunchPads;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FWorldTeleportPresented, APawn*, Pawn, int32, TriggerId, int32, DestinationId);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FWorldLaunchApplied, APawn*, Pawn, int32, TriggerId, int32, RequestId);

/**
 * 世界触发器登记子系统：每个 UWorld 独立持有一份线程安全快照表，供本世界的 Mover 仿真实例缓存读取。
 */
UCLASS(MinimalAPI)
class UYanWorldTriggerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API UYanWorldTriggerSubsystem();

	/** 已应用传送经游戏线程最终确认时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Mover|WorldTrigger")
	FWorldTeleportPresented OnTeleportPresented;

	/** 仅在权威仿真实际施加发射板速度后于游戏线程广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Mover|WorldTrigger")
	FWorldLaunchApplied OnLaunchApplied;

	//~Begin USubsystem Interface
	UE_API virtual void Deinitialize() override;
	//~End USubsystem Interface

	TSharedRef<const FYanWorldTriggerRegistry> GetRegistry() const
	{
		return Registry;
	}

	TSharedRef<FYanWorldTriggerRegistry> GetMutableRegistry()
	{
		return Registry;
	}

	/** 由路径名生成跨客户端、服务端与 PIE 实例一致的非零确定性标识；字符串为空时返回 0 */
	static UE_API int32 ComputeTriggerIdFromPath(const FString& PathName);

	/** 计算触发器 Actor 的跨端稳定非零标识；Actor 无效时返回 0 */
	UFUNCTION(BlueprintPure, Category = "Yan|Mover|WorldTrigger")
	static UE_API int32 ComputeTriggerId(const AActor* TriggerActor);

	/**
	 * 登记传送门快照并返回其 TriggerId（无效或无可用目的门时返回 0）。
	 * 传入 TriggerBox 时自动提取其世界无缩放变换与缩放后半尺寸。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	static UE_API int32 RegisterTeleporter(AActor* TeleporterActor, UBoxComponent* TriggerBox, const FYanTeleporterRegistration& Params);

	/**
	 * 登记发射板快照并返回其 TriggerId（无效时返回 0）。
	 * 传入 TriggerSphere 时自动提取其世界中心与缩放后半径。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	static UE_API int32 RegisterLaunchPad(AActor* LaunchPadActor, USphereComponent* TriggerSphere, const FYanLaunchPadRegistration& Params);

	/** 注销指定触发器 Actor 的快照记录 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WorldTrigger")
	static UE_API void UnregisterTrigger(AActor* TriggerActor);

private:
	TSharedRef<FYanWorldTriggerRegistry> Registry;
};

#undef UE_API
