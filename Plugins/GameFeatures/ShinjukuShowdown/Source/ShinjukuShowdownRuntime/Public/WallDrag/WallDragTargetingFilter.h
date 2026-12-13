#pragma once

#include "GameplayTagContainer.h"
#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"

#include "WallDragTargetingFilter.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;

/**
 * 按墙摩擦目标过滤器：在前方 90°（默认半角 45°）扇区与距离范围内筛选合法 PVP 对手，
 * 依次校验视线遮挡、队伍敌我、领域交互边界、正面格挡以及抓取/摩擦/免疫互斥状态。
 */
UCLASS(MinimalAPI, meta = (DisplayName = "WallDrag Target Filter"))
class UWallDragTargetingFilter : public UTargetingFilterTask_BasicFilterTemplate
{
	GENERATED_BODY()

public:
	/** 常规水平选人距离上限（cm），Selection 广相半径应不小于远端权威距离上限。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float RangeCm = 500.0f;

	/** 权威端为远端控制客户端使用的距离宽限上限（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float RemoteAuthorityRangeCm = 580.0f;

	/** 常规前方扇区半角上限（度）；45° 对应前方 90° 夹角。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "1", ClampMax = "180", Units = "degrees"))
	float MaxHalfAngleDegrees = 45.0f;

	/** 权威端为远端控制客户端使用的前方扇区半角宽限（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "1", ClampMax = "180", Units = "degrees"))
	float RemoteAuthorityMaxHalfAngleDegrees = 55.0f;

	/** 允许攻守之间的最大高度差（cm），防止跨楼层误抓。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float MaxVerticalDeltaCm = 200.0f;

	/** 是否仅限玩家控制的 Pawn；关闭时同时支持测试关卡中的 AI / 假人 Pawn。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	bool bPlayersOnly = false;

	/** 是否要求攻守之间具备无障碍视线（防隔墙抓人）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	bool bRequireLineOfSight = true;

	/** 是否通过 ModularTeams 过滤同队友军（未分配队伍的测试对象默认放行）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	bool bFilterFriendlyTeams = true;

	/** 是否校验领域展开交互边界（DomainExpansionComponent::CanInteract）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	bool bCheckDomainBoundary = true;

	/** 是否在目标处于正面格挡姿态（Status.Blocking）时按目标朝向拦截抓取；默认关闭以保证触发与被抓方朝向无关。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	bool bRejectFrontBlocking = false;

	/** 正面格挡生效的半角范围（度），相对目标自身水平前向。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting", meta = (ClampMin = "5", ClampMax = "180", Units = "degrees"))
	float BlockFrontHalfAngleDegrees = 60.0f;

	/** 额外配置的目标互斥标签集合，命中任一标签的目标将被排除。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallDrag|Targeting")
	FGameplayTagContainer AdditionalExcludedTargetTags;

	/**
	 * 判断候选目标是否应当被过滤（返回 true 表示排除，false 表示保留）。
	 * 公开暴露供单元测试与业务层直接复用，与 ShouldFilterTarget 保持完全一致的判定逻辑。
	 */
	UE_API bool ShouldFilterCandidate(const APawn* Primary, const APawn* Candidate) const;

protected:
	//~Begin UTargetingFilterTask_BasicFilterTemplate Interface
	UE_API virtual bool ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const override;
	//~End UTargetingFilterTask_BasicFilterTemplate Interface
};

#undef UE_API
