#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MoverTypes.h"
#include "YanMoverDataModelTypes.generated.h"

#define UE_API YANGAMEMOVER_API

namespace YanMoverInputs
{
	/** 贴墙折线的点数上限，兼作反制恶意客户端上传超长数组的闸门 */
	inline constexpr int32 MaxWallGrindPathPoints = 16;

	/** 3D 表面标架折线的点数上限，兼顾曲面/斜坡贴合精度与网络包体积 */
	inline constexpr int32 MaxWallDragSurfacePoints = 32;
}

/**
 * 角色移动意图输入包，由移动 Ability 写入，供 Mover 消费。
 *
 * 继承 FMoverDataStructBase，随每帧输入命令包（FMoverInputCmdContext）一起
 * 打包发往服务器，服务器重模拟时使用完全相同的数据求值 Transition，
 * 保证客户端与服务器在相同模拟步切换模式，消除预测回滚抖动。
 *
 * 接口契约（必须共同维护，否则破坏网络确定性）：
 *  - 写入方：仅本地受控端的 InputProducer（各 UMoverInputAbility 子类）在
 *    ProduceMoverInput 中写入。ProduceInput 只在 IsLocallyControlled 端调用，
 *    服务器对远程 Pawn 用复制来的本结构重放。
 *  - 读取方：sim 内的 MovementMode（GenerateMove）与 Transition（Evaluate）。
 *    禁止在读取方旁路读取摄像机、game-thread 状态或 Actor 引用；方向与位置可读仿真同步状态。
 *  - 决策来源：模式切换由读取方依据输入意图与仿真状态裁决，
 *    不使用一次性 FCharacterDefaultInputs::SuggestedMovementMode。
 *
 * 新增移动意图时在此结构体加字段，并同步维护 NetSerialize/ShouldReconcile/
 * Merge/Interpolate；无需修改 FCharacterDefaultInputs。
 */
USTRUCT(BlueprintType)
struct FYanCharacterInputs : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/** 玩家持续按住滑铲键 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToSlide = false;

	/** 冲刺键刚按下（单帧脉冲，不持续） */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bIsSprintJustPressed = false;

	/** 冲刺键持续按住 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bIsSprintPressed = false;

	/**
	 * 「本帧发起者应被钩锁牵引」的持续标志。写入：MoverGrapplingAbility；
	 * 读取：UChaosGrapplingEnterCheck（进入）与 UChaosGrapplingExitCheck（退出）。
	 * 进入与退出均依据本标志及视角水平前向的有效方向范围，形成对称闭环。
	 *
	 * 钩住墙壁时等价于「钩锁激活」；钩住 Pawn 时还取决于双方的离地状态——
	 * 发起者站在地上而对方悬空时本标志为 false，发起者因而留在原有移动模式，
	 * 只有对方被拉过来。离地状态中途变化时本标志随之翻转，模式跟着切换。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bIsGrapplingActive = false;

	/**
	 * 钩锁牵引的汇合点（世界坐标）。钩住墙壁时即命中点；钩住 Pawn 时是按双方离地状态
	 * 算出的会合位置——双方都该动取实时中点，只有一方该动则取不动那一方的位置。
	 * 双方朝同一点收敛，故发起者与被钩者共用本字段。
	 *
	 * 钩锁期间每帧随输入上传，服务器只信任本字段，不自行重算。
	 * 读取：UChaosGrapplingMode::GenerateMove 与 UYanGrappleAuthorityComponent。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector GrappleAnchorPoint = FVector::ZeroVector;

	/** 钩子位置快照（世界坐标），用于方向退出判定；钩住 Pawn 时跟随其位置，与牵引汇合点独立。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector GrappleHookLocation = FVector::ZeroVector;

	/**
	 * 「钩锁挂在某个 Pawn 上，且本帧该 Pawn 应被牵引」的持续标志。
	 * 写入：MoverGrapplingAbility；读取：服务器 game thread 的 UYanGrappleAuthorityComponent。
	 *
	 * 与 bWantsToClinch 同为持续标志而非脉冲：跨 Pawn 施力只能在 game thread 下发，
	 * 而 game tick 与仿真 tick 并非一一对应，脉冲会被采样漏掉。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bGrapplePullsTarget = false;

	/**
	 * 被钩 Pawn 的位置快照，仅供服务器就近认定「钩到了谁」。
	 *
	 * 只作认定用的坐标，不作牵引终点——终点是 GrappleAnchorPoint。
	 * 目标位置在发起端是插值外推的结果，与服务器上的真值本就不同，故认定须留出容差。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector GrappleTargetLocation = FVector::ZeroVector;

	/** 预留：激活时角色到锚点的初始距离（cm，绳长约束用）。当前 GenerateMove 采用拉力模型，暂未读取。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	float GrappleRopeLength = 0.f;

	/**
	 * 主动脱墙意图（下蹲键按住）。写入：MoverSlideAbility（与滑铲、蹲伏共用同一按键，
	 * 各意图由 sim 侧各自的 Transition 裁决）；读取：UChaosWallClimbExitCheck。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToDetachFromWall = false;

	/**
	 * 空中冲刺意图（单帧脉冲）。写入：UAS_CharacterDash；读取：UChaosCharacterAirDashCheck。
	 * 冲刺方向与速度均不随本结构上传：方向由 FCharacterDefaultInputs 推导，
	 * 速度取自 Transition 的配置值，两端各自求得同一结果。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToAirDash = false;

	/**
	 * 瞬移意图（单帧脉冲）。写入：UAS_CharacterBlink；读取：UChaosCharacterBlinkCheck。
	 * 与冲刺不同，方向不由 sim 侧推导——瞬移终点须经碰撞收敛，两端各自扫描不保证得到同一结果，
	 * 故终点随 BlinkTargetPoint 一并上传。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToBlink = false;

	/** 非零脉冲序号，只在对应的意图位为真时随输入复制。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 BlinkRequestId = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 AirDashRequestId = 0;

	/** GAS 激活预测键；本机权威的无键激活使用负数标识。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 BlinkActivationId = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 AirDashActivationId = 0;

	// 仅用于服务端清洗后的仿真副本，不接受网络输入直接设置。
	TOptional<FVector> AuthorizedAirDashDirection;
	bool bHasServerWallGrindInput = false;

	/**
	 * 瞬移终点世界坐标（发起帧扫描所得）。服务器只信任本字段，不自行重算终点，
	 * 与 GrappleAnchorPoint 同一契约。仅在 bWantsToBlink 为真的那一帧有意义。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector BlinkTargetPoint = FVector::ZeroVector;

	/**
	 * 贴身抓取意图（持续标志，抓取期间一直为真）。写入：抓取 Ability；
	 * 读取：UChaosCharacterClinchCheck 与服务器侧的 UYanClinchAuthorityComponent。
	 *
	 * 之所以是持续标志而非脉冲：服务器须在 game thread 读到本意图才能对被抓者下发效果
	 * （物理线程访问其他 Actor 不安全），而 game tick 与仿真 tick 并非一一对应，
	 * 单帧脉冲会被采样漏掉。重复入队则由 sim 侧按 Mover.IsClinched 标签判重。
	 *
	 * 仅发起方（A）写入本组字段，被抓者（B）的同名效果由服务器经 sim action 下发。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToClinch = false;

	/**
	 * 贴身落位点世界坐标（命中帧算定）。落位点依赖被抓者的位置，而该位置在发起端是
	 * 插值外推的结果，与服务器上的真值不同——两端各自重算必然分歧，故与 BlinkTargetPoint
	 * 同一契约：只信任发起端上传的坐标。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector ClinchAnchorPoint = FVector::ZeroVector;

	/**
	 * 贴身双方开始下落的绝对仿真时间（毫秒）。抓取双方的垂直运动必须严格同步，
	 * 否则高度差按 g·Δt·t 随时间线性拉大；而双方的效果生效时刻本就相差一个往返
	 * （一方本地入队、另一方经 sim action 下发），故不能各自计时，须共用本时间基准。
	 * 由发起方按 UMoverComponent::GetLastTimeStep 取定——该时间处于服务器仿真时间轴，
	 * 客户端预测时亦在同一轴上，两端因而可比。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	double ClinchFallStartSimTimeMs = 0.0;

	/**
	 * 挣脱贴身的意图（单帧脉冲）。写入：挣脱 Ability；读取：FYanLayeredMove_Clinch。
	 * 被抓者的钉制效果虽由服务器下发，挣脱却走本地输入包——按键当帧即可解除，
	 * 无需等待一个往返；服务器重模拟时读到同一输入位，在同一模拟步得到相同结果。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToBreakFree = false;

	/** 贴墙推进的持续意图；只有此标志通过网络输入传输。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsToWallGrind = false;

	/** 当前仿真端计算的贴墙折线，不经网络输入传输。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	TArray<FVector> WallGrindPath;

	/** 贴墙推进的沿墙初速（cm/s），由发起帧的速度在墙面上的投影取定 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	float WallGrindEntrySpeed = 0.f;

	/** 当前仿真端计算的绝对起滑时间（毫秒），不经网络输入传输。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	double WallGrindStartSimTimeMs = 0.0;

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void                  Merge(const FMoverDataStructBase& From) override;
	UE_API virtual void                  ToString(FAnsiStringBuilderBase& Out) const override;
	UE_API virtual void                  AddReferencedObjects(FReferenceCollector& Collector) override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FYanCharacterInputs> : public TStructOpsTypeTraitsBase2<FYanCharacterInputs>
{
	enum
	{
		WithNetSerializer = true
	};
};

/** 各脉冲授权通道的消费水位，随仿真回滚并独立于疲劳恢复。 */
USTRUCT()
struct FMoverPulseState : public FMoverDataStructBase
{
	GENERATED_BODY()

	/** 查询通道水位，尚未消费时返回 0。 */
	UE_API int32 GetLastRequestId(FGameplayTag Channel) const;

	/** 记录该通道的新请求，重复或无效的请求返回 false。 */
	UE_API bool TryConsume(FGameplayTag Channel, int32 RequestId);

	/** 判断正序号是否更新；0 无效，MAX_int32 后回到 1。 */
	static UE_API bool IsNewRequest(int32 RequestId, int32 LastRequestId);

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	//~End FMoverDataStructBase Interface

private:
	TMap<FGameplayTag, int32> LastRequests;
};

template <>
struct TStructOpsTypeTraits<FMoverPulseState> : public TStructOpsTypeTraitsBase2<FMoverPulseState>
{
	enum { WithNetSerializer = true };
};

#undef UE_API
