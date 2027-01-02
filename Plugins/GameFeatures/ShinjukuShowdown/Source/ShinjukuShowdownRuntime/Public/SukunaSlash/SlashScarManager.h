#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SlashScarManager.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UChaosDestructionProfile;
class UDecalComponent;

/**
 * 关卡唯一轻量宿傩静态表面斩痕同步管理器与 Chaos 配置持有者。
 *
 * 负责：
 * - 在不可破坏静态基底（地面 DEM、道路、桥梁、远景）上经 FastArray 增量同步池化宿傩斩痕 Decal；
 * - 为关卡提供全局数据驱动的 UChaosDestructionProfile 配置入口（C++ 零硬编码资产路径）。
 */
UCLASS(Blueprintable, MinimalAPI)
class ASlashScarManager : public AActor
{
	GENERATED_BODY()

public:
	UE_API ASlashScarManager(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 查找指定世界中当前活跃的斩痕管理器（无则返回 nullptr）。 */
	static UE_API ASlashScarManager* FindInWorld(const UWorld* World);

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	/** 权威端在不可破坏静态表面记入一条同步宿傩斩痕 Decal。 */
	UE_API void RecordSurfaceScar(
		const FVector& ScarLocation,
		const FVector& SurfaceNormal,
		const FVector& SlashDirection,
		float ScarLengthCm,
		float ScarWidthCm);

	/** 客户端由 FSlashScarEventRecord 复制回调触发，按序重放新增斩痕。 */
	UE_API void NotifyScarLogUpdated();

	/** 获取生效的 Chaos 破坏配置资产（未指定时回退默认 CDO）。 */
	UE_API const UChaosDestructionProfile* GetEffectiveProfile() const;

	/** 返回当前已记录的斩痕事件总数。 */
	int32 GetRecordedScarEventCount() const
	{
		return ScarLog.Items.Num();
	}

	/** 返回当前对象池中活跃的斩痕 Decal 组件数量。 */
	int32 GetActiveSlashScarCount() const
	{
		return ActiveScarDecals.Num();
	}

	/** 返回最近一次生成的斩痕 Decal 组件（供自动化测试校验朝向与轴向尺寸）。 */
	UE_API const UDecalComponent* GetMostRecentScarDecal() const;

	/** 权威端更新联机同步的碎块时间暂停/慢动作状态，并立即驱动服务端本地与广播至全部客户端。 */
	UE_API void SetDebrisTimeDilationState(const FChaosDebrisTimeDilationState& NewState);

	/** 获取当前同步的碎块时间暂停/慢动作状态。 */
	const FChaosDebrisTimeDilationState& GetDebrisTimeDilationState() const
	{
		return DebrisTimeDilationState;
	}

	/** 关卡级 Chaos 破坏与静态表面斩痕配置资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Chaos")
	TObjectPtr<UChaosDestructionProfile> DestructionProfile;

protected:
	/** 服务端权威维护并增量复制到所有客户端的静态表面斩痕日志。 */
	UPROPERTY(Replicated)
	FSlashScarLog ScarLog;

	/** 服务端权威维护并复制到所有客户端的碎块时间暂停/慢动作场状态。 */
	UPROPERTY(ReplicatedUsing = OnRep_DebrisTimeDilationState)
	FChaosDebrisTimeDilationState DebrisTimeDilationState;

private:
	UFUNCTION()
	void OnRep_DebrisTimeDilationState();

	// 将当前复制状态同步推入本世界 UChaosSlashDestructionSubsystem
	void PushDebrisTimeDilationStateToSubsystem();

	// 在客户端或 ListenServer 本地按 UE6 ProjectedDecal 的 ZYX 映射生成/复用池化 Decal
	void SpawnPooledSlashScarDecal(const FSlashScarEventRecord& Record);

	// 客户端按 EventId 顺序重放尚未应用的斩痕日志
	void ReplayPendingClientScars();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDecalComponent>> ActiveScarDecals;

	TObjectPtr<UDecalComponent> MostRecentScarDecal = nullptr;
	int32 NextScarPoolIndex = 0;
	int32 NextEventId = 1;
	int32 LastReplayedClientEventId = 0;
};

#undef UE_API
