#pragma once

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "InstantMovementEffect.h"
#include "MoverTypes.h"
#include "NativeGameplayTags.h"

#include "PairedMovementTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class UContextualAnimSceneAsset;
class UMoverComponent;
class UWorld;

/** 双人协同移动与交互系统原生 GameplayTag 集合。 */
namespace PairedMovementTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_GojoRedClamp);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_GojoRedClamp);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement_Leader);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement_Follower);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement_Wall);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup);
}

/** 通用双人交互导演特写镜头配置，供不同技能按演出阶段驱动双方本地特写。 */
USTRUCT(BlueprintType)
struct FPairedCameraShotConfig
{
	GENERATED_BODY()

	/** 导演特写镜头标签（Camera.Shot.*）；留空表示该阶段不切特写。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera", meta = (Categories = "Camera.Shot"))
	FGameplayTag ShotTag;

	/** 运镜优先级覆写（<0 使用目录默认优先级）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera")
	int32 PriorityOverride = 110;

	/** 特写镜头是否同步作用于跟随方（B）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera")
	bool bApplyToFollower = true;

	/** 传给 UDirectedShotCameraNode 的默认标量参数（未启用墙侧镜像时生效）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera")
	float ScalarParam = 0.0f;

	/** 是否在贴墙状态下自动将左右墙侧向符号（Left=-1, Right=+1）作为 ScalarParam。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera")
	bool bUseWallSideAsScalar = false;

	bool IsValid() const
	{
		return ShotTag.IsValid();
	}
};

/** 聚合描述单次双人交互会话的 CAS 资产映射与分阶段特写镜头配置，随 UPairedSceneActorComponent 复制。 */
USTRUCT(BlueprintType)
struct FPairedSceneSessionConfig
{
	GENERATED_BODY()

	/** 常规阶段播放的 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Scene")
	TObjectPtr<UContextualAnimSceneAsset> BaseSceneAsset = nullptr;

	/** 常规阶段是否循环维持 CAS 蒙太奇。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Scene")
	bool bLoopBaseScene = true;

	/** 非循环单次 CAS 播完前是否关闭 AutoBlendOut 并保持尾帧直至同步物理帧退场。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Scene")
	bool bHoldEndPoseUntilMoverExit = false;

	/** 常规阶段（Phase = Active）生效的导演特写镜头配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Camera")
	FPairedCameraShotConfig ActiveCameraShot;

	/** 左墙贴墙推进时切换播放的 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallSceneAsset = nullptr;

	/** 右墙贴墙推进时切换播放的 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> RightWallSceneAsset = nullptr;

	/** 左墙贴墙终结时切换播放的单次 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallFinishSceneAsset = nullptr;

	/** 右墙贴墙终结时切换播放的单次 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> RightWallFinishSceneAsset = nullptr;

	/** 贴墙终结阶段（Phase = WallFinish）生效的导演特写镜头配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|WallFinish")
	FPairedCameraShotConfig WallFinishCameraShot;

	bool HasWallSceneMapping() const
	{
		return LeftWallSceneAsset != nullptr
			|| RightWallSceneAsset != nullptr
			|| LeftWallFinishSceneAsset != nullptr
			|| RightWallFinishSceneAsset != nullptr;
	}

	void Reset()
	{
		*this = FPairedSceneSessionConfig();
	}
};

/** 双人协同移动所处演出阶段。 */
UENUM(BlueprintType)
enum class EPairedMovementPhase : uint8
{
	Active,
	WallFinish
};

/** 双人协同移动参与方角色。 */
UENUM(BlueprintType)
enum class EPairedMovementRole : uint8
{
	None,
	Leader,
	Follower
};

/** 双人协同移动贴墙侧方位（相对主导方沿墙前进方向）。 */
UENUM(BlueprintType)
enum class EPairedWallState : uint8
{
	None,
	LeftWall,
	RightWall
};

/**
 * 双人协同移动贴墙拖行纯值物理参数，随控制效果复制进入同步状态，物理线程无须访问 UObject/DataAsset。
 */
USTRUCT(BlueprintType)
struct FPairedWallDragParams
{
	GENERATED_BODY()

	/** 是否启用推到墙面后自动切换贴墙移动与左右手 CAS。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	bool bEnableWallDrag = false;

	/** 主导方沿前进方向探测墙面的球体扫掠距离（cm，应覆盖前方跟随方胶囊范围）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "30", ForceUnits = "cm"))
	float WallDetectDistanceCm = 135.0f;

	/** 墙面探测与持续追踪球体扫掠半径（cm），过滤砖缝与细小凹凸。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "6", ForceUnits = "cm"))
	float WallProbeRadiusCm = 24.0f;

	/** 判定为可贴墙面的最大法线竖直分量绝对值（|Nz| <= 此值视为墙面，排除地面/斜坡/天花板）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0.05", ClampMax = "0.85"))
	float WallMaxNormalZ = 0.45f;

	/** 进入贴墙所需的推进方向与墙外法线点积上限（负值表示朝墙内推进）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "-0.99", ClampMax = "0"))
	float WallMaxApproachDot = -0.15f;

	/** 贴墙沿面推进下限（起始）速度（cm/s）；从平地切入墙面时重置为此速度再逐步加速。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall|Speed", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float WallMinSpeed = 700.0f;

	/** 贴墙沿面推进上限速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall|Speed", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float WallMaxSpeed = 1800.0f;

	/** 贴墙沿面推进前向加速度（cm/s^2，0 表示保持 WallMinSpeed 匀速）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall|Speed", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float WallAcceleration = 900.0f;

	/** 贴墙期间玩家左右输入映射为墙面上下偏转的控制权重（0~1）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ClampMax = "1"))
	float WallControlRatio = 0.2f;

	/** 受 WallControlRatio 缩放的墙面切向偏转加速度（cm/s^2）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float WallControlAcceleration = 5000.0f;

	/** 贴墙推进允许相对水平切线的最大向上/向下俯仰角（度），防止垂直翻转或原地打转。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ClampMax = "75", ForceUnits = "degrees"))
	float MaxWallPitchDegrees = 40.0f;

	/** 贴墙时被推方胶囊与墙面之间的额外安全间隙（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ForceUnits = "cm"))
	float WallStandOffClearanceCm = 4.0f;

	/** 主导方沿墙外法线校正 Stand-off 距离的最大收敛速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float WallStandOffCorrectionSpeed = 900.0f;

	/** 贴墙持续追踪时超出目标 Stand-off 的附加侧向回探距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "10", ForceUnits = "cm"))
	float WallMaintainProbeExtraCm = 65.0f;

	/** 沿弧面或折角墙推进时单物理步允许的最大墙面法线偏转角（度），超限视为墙角断开并离墙。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "5", ClampMax = "85", ForceUnits = "degrees"))
	float MaxWallTurnDegreesPerStep = 35.0f;

	/** 侧向失墙连续宽限物理帧数（跨过细缝/门框时不抖动离墙）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "1", ClampMax = "20"))
	int32 WallLoseContactGraceFrames = 3;

	/** 离墙后重新吸附墙面的冷却物理帧数（防止墙角边缘反复回弹吸附）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ClampMax = "60"))
	int32 WallReenterCooldownFrames = 8;

	/** 从墙面脱离（墙尽头/失墙/死角）时是否直接结束配对移动并甩飞跟随方（B）；关闭则切回平地/空中继续推人并重置为平地下限速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	bool bEndSessionOnWallExit = true;

	/** 仍在墙面接触时结束技能（松开按键或达到最大时长）是否先原地贴墙悬停播放终结 CAS 与特写镜头，播完后再甩出跟随方（B）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	bool bEnableWallFinish = true;

	/** 贴墙终结悬停演出持续时长（秒；技能可自动由终结 CAS 有效播完时长覆写）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0.05", ForceUnits = "s"))
	float WallFinishDurationSeconds = 0.5f;

	/** 是否反转墙面上下偏转映射（默认 false：向墙侧输入向上偏转、离墙侧输入向下偏转）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	bool bInvertWallVerticalSteer = false;

	/** 左墙贴墙时跟随方（B）相对主导方（A）局部坐标系（X 前、Y 右、Z 上）的锚点偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ForceUnits = "cm"))
	FVector LeftWallFollowerOffset = FVector(-3.2, -41.4, 0.0);

	/** 左墙贴墙时跟随方（B）相对主导方（A）前进方向的朝向偏角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ForceUnits = "degrees"))
	float LeftWallFollowerYawDegrees = 0.0f;

	/** 右墙贴墙时跟随方（B）相对主导方（A）局部坐标系（X 前、Y 右、Z 上）的锚点偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ForceUnits = "cm"))
	FVector RightWallFollowerOffset = FVector(-3.2, 41.4, 0.0);

	/** 右墙贴墙时跟随方（B）相对主导方（A）前进方向的朝向偏角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ForceUnits = "degrees"))
	float RightWallFollowerYawDegrees = 0.0f;

	UE_API void NetSerialize(FArchive& Ar);
	UE_API bool operator==(const FPairedWallDragParams& Other) const;
};

/**
 * 跟随方（B）在技能结束或从墙面脱离时继承末速度并飞出的纯值物理参数（不影响主导方 A）。
 */
USTRUCT(BlueprintType)
struct FPairedFollowerLaunchParams
{
	GENERATED_BODY()

	/** 是否在技能结束或离墙脱离时让跟随方（B）获得退出击飞速度（A 由 LeaderExitVelocityScale 独立控制）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch")
	bool bEnableFollowerExitLaunch = true;

	/** 是否在飞出速度中叠加离开前的最后推进/残留速度；关闭时严格按 ExtraLaunchSpeed 与 LaunchUpwardBoost 输出定点击飞速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch")
	bool bInheritPriorSpeed = true;

	/** 在继承离开前最后推进速度的基础上，额外叠加的沿推进方向飞出速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float ExtraLaunchSpeed = 350.0f;

	/** 飞出时附加的向上抬升速度（cm/s；>0 可防止平地释放首帧立即触发着陆截停）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float LaunchUpwardBoost = 320.0f;

	/** 从墙面脱离或贴墙结束时，沿墙面外法线附加的离墙外推速度（cm/s，防止刚离墙就贴面摩擦卡住）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float WallOutwardBoost = 220.0f;

	/** 飞出总速度上限（cm/s，0 表示不设上限）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxLaunchSpeed = 3000.0f;

	/** 主导方（A）在技能结束或从墙面脱离时继承飞出速度的缩放比例（默认 0.1，即 B 飞出速度的 10%；0 表示 A 水平速度归零停稳）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch", meta = (ClampMin = "0", ClampMax = "2"))
	float LeaderExitVelocityScale = 0.1f;

	UE_API void NetSerialize(FArchive& Ar);
	UE_API bool operator==(const FPairedFollowerLaunchParams& Other) const;
};

/**
 * 双人协同移动纯值物理参数，随控制效果复制进入同步状态，物理线程无须访问 UObject/DataAsset。
 */
USTRUCT(BlueprintType)
struct FPairedMovementMotionParams
{
	GENERATED_BODY()

	/** 主导方（A）在平地/非贴墙阶段的推进下限（起始）速度（cm/s）；启动及从墙面切回平地时从此速度起速。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Speed", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float GroundMinSpeed = 600.0f;

	/** 主导方（A）在平地/非贴墙阶段的推进上限速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Speed", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float GroundMaxSpeed = 1500.0f;

	/** 主导方（A）在平地/非贴墙阶段的前向加速度（cm/s^2，0 表示保持 GroundMinSpeed 匀速）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Speed", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float GroundAcceleration = 600.0f;

	/** 主导方（A）玩家控制权比例（0~1），类比 Falling 模式的 AirControlPercentage。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ClampMax = "1"))
	float PlayerControlRatio = 0.2f;

	/** 受 PlayerControlRatio 缩放的水平操控加速度（cm/s^2），用于平滑弯折推进航向。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float ControlAcceleration = 5000.0f;

	/** 主导方胶囊朝向跟随移动航向转正的最大角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float MaxTurnRateDegPerSec = 540.0f;

	/** 主导方朝向跟随移动航向的指数平滑插值速率（0 表示线性满速直转；>0 时按角差自然缓出收尾）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ClampMax = "60"))
	float TurnInterpSpeed = 10.0f;

	/** 是否允许玩家通过反向输入按 PlayerControlRatio 适度减速；关闭时仅消费横向输入，防止急停或倒退。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement")
	bool bAllowBackwardSlowdown = false;

	/** 开启反向减速时的最低前进速度比例（相对当前阶段已加速到的前进速度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (EditCondition = "bAllowBackwardSlowdown", ClampMin = "0.1", ClampMax = "1"))
	float MinForwardSpeedRatio = 0.7f;

	/** 协同移动最长持续时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float MaxDurationSeconds = 2.5f;

	/** 跟随方（B）相对主导方（A）局部坐标系（X 前、Y 右、Z 上）的锚点偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ForceUnits = "cm"))
	FVector FollowerRelativeOffset = FVector(76.0, -7.0, 0.0);

	/** 跟随方（B）相对主导方（A）前进方向的朝向偏角（度；180 表示面向主导方）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ForceUnits = "degrees"))
	float FollowerRelativeYawDegrees = 180.0f;

	/** 跟随方追踪目标锚点的最大收敛速度（cm/s，运行时自动保底不低于平地/墙面最高上限速度的 1.6 倍）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FollowerMaxTrackingSpeed = 4800.0f;

	/** 跟随方对齐目标朝向的最大转向角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float FollowerTurnRateDegPerSec = 900.0f;

	/** 跟随方对齐目标朝向的指数平滑插值速率（0 表示线性满速直转；>0 时按角差自然缓出收尾）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ClampMin = "0", ClampMax = "60"))
	float FollowerTurnInterpSpeed = 12.0f;

	/** 推墙吸附与沿墙拖行物理参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall")
	FPairedWallDragParams WallParams;

	/** 跟随方（B）在技能结束或从墙面脱离时的飞出参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Launch")
	FPairedFollowerLaunchParams FollowerLaunchParams;

	UE_API void NetSerialize(FArchive& Ar);
	UE_API bool operator==(const FPairedMovementMotionParams& Other) const;
};

/**
 * 双人协同移动持久化同步状态：参与 ChaosMover 网络复制与回滚重模拟。
 * 通过可配置的 GroundModeName / AirModeName / ExitModeName 支持不同技能复用同一底座驱动任意自定义 MovementMode。
 */
USTRUCT(BlueprintType)
struct FPairedMovementSyncState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	/** 最近一次被显式或自然结束的会话编号（不参与 ShouldReconcile，仅用于客户端精准区分正常退出与回滚瞬态缺帧）。 */
	UPROPERTY()
	uint64 LastEndedSessionId = 0;

	/** 最近一次会话退出是否触发了跟随方（B）飞出速度（用于退出转换器强制路由至 Falling 避免平地首帧着陆截停）。 */
	UPROPERTY()
	bool bLastExitLaunched = false;

	/** 主导方（A）在本会话期间是否原地锁位不动（用于原地播 CAS 技能，关闭跟随前向外推并清零起播速度）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bLeaderStationary = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	EPairedMovementRole Role = EPairedMovementRole::None;

	/** 本参与方接地时使用的 MovementMode 名称。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName GroundModeName = NAME_None;

	/** 本参与方悬空时使用的 MovementMode 名称。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName AirModeName = NAME_None;

	/** 本参与方贴墙拖行时使用的 MovementMode 名称。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName WallModeName = NAME_None;

	/** 协同结束后切换到的模式名称；为 NAME_None 时按落地状态自动回落 Walking / Falling。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName ExitModeName = NAME_None;

	/** 当前贴墙侧方位（None 表示常规平地/空中协同推进）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	EPairedWallState WallState = EPairedWallState::None;

	/** 当前双人协同移动所处阶段（常规推进 vs 贴墙终结悬停锁位演出）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	EPairedMovementPhase Phase = EPairedMovementPhase::Active;

	/** 贴墙终结悬停演出的起始服务器物理帧号（用于回滚恢复与帧精确门控）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 WallFinishStartServerFrame = INDEX_NONE;

	/** 当前贴附墙面的单位外法线（指向空气侧）；未贴墙时为零向量。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector WallNormal = FVector::ZeroVector;

	/** 贴墙模式下连续未命中墙面的物理帧计数（用于跨越细缝防抖，参与网络回滚）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 WallLoseContactFrames = 0;

	/** 离墙后禁止立刻重吸附的剩余物理帧数（参与网络回滚）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 WallReenterCooldownFrames = 0;

	/** 全局同步的启动服务器物理帧号（ChaosMover 异步固定步长路径权威时间轴）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 StartServerFrame = INDEX_NONE;

	/** 全局同步的到期服务器物理帧号（优先于本地 BaseSimTimeMs 判定，确保多端确定性同帧超时且不因本地时钟差触发回滚）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 ExpirationServerFrame = INDEX_NONE;

	/** 非异步单机/单测回退用的本地仿真起始时刻（ms），在 StartServerFrame 有效时不参与网络回滚比对。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	double StartSimTimeMs = 0.0;

	/** 非异步单机/单测回退用的本地仿真到期时刻（ms），在 ExpirationServerFrame 有效时不参与网络回滚比对。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	double ExpirationSimTimeMs = 0.0;

	/** 主导方当前前进单位方向（平地/空中 Z = 0；贴墙时为沿墙切向 3D 单位向量），每物理步确定性演化并随状态回滚。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector TravelDirection = FVector::ForwardVector;

	/** 主导方当前沿航向的瞬时推进速度（cm/s），按平地/墙面各自上下限与加速度逐步递增，切面时重置为目标面下限速度并参与回滚。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	float CurrentSpeed = 0.0f;

	/** 首帧尚无同 Solver 历史记录时，跟随方用于启动收敛的兜底目标锚点。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector FallbackAnchorLocation = FVector::ZeroVector;

	/** 首帧兜底目标速度（用于轻量外推）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector FallbackAnchorVelocity = FVector::ZeroVector;

	/** 首帧兜底朝向 Yaw（度）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	float FallbackFacingYaw = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FPairedMovementMotionParams Params;

	/** 按全局 ServerFrame（优先）或本地 SimTimeMs 判定该配对会话是否仍活跃。 */
	UE_API bool IsActiveAt(int32 CurrentServerFrame, double CurrentSimTimeMs) const;

	/** 按 FMoverTimeStep 判定该配对会话是否仍活跃。 */
	UE_API bool IsActive(const FMoverTimeStep& TimeStep) const;

	/** 当前是否处于贴墙拖行状态。 */
	bool IsOnWall() const { return WallState != EPairedWallState::None; }

	/** 当前是否处于贴墙终结悬停锁位演出阶段。 */
	bool IsInWallFinish() const { return Phase == EPairedMovementPhase::WallFinish; }

	/** 确定性晋升至贴墙终结悬停阶段，冻结当前贴墙末态并延长到期物理帧与本地到期时刻。 */
	UE_API bool TryPromoteToWallFinish(int32 InStartServerFrame, double InStartSimTimeMs, float StepMs, float FinishDurationSeconds);

	/** 判断两个同步状态是否属于同一活跃配对会话的互补角色（Leader 与 Follower）。 */
	static UE_API bool IsComplementaryPair(
		const FPairedMovementSyncState& First,
		const FPairedMovementSyncState& Second,
		int32 CurrentServerFrame,
		double CurrentSimTimeMs);

	static UE_API bool IsComplementaryPair(
		const FPairedMovementSyncState& First,
		const FPairedMovementSyncState& Second,
		const FMoverTimeStep& TimeStep);

	/** 清空配对会话状态。 */
	UE_API void Clear();

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementSyncState> : public TStructOpsTypeTraitsBase2<FPairedMovementSyncState>
{
	enum
	{
		WithNetSerializer = true,
		WithCopy = true
	};
};

/** 服务端权威下发的双人协同移动启停控制效果。 */
USTRUCT()
struct FPairedMovementControlEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY()
	EPairedMovementRole Role = EPairedMovementRole::None;

	UPROPERTY()
	bool bEndSession = false;

	/** 本次会话启动时主导方是否原地锁位不动（清零初速且 CurrentSpeed 置 0）。 */
	UPROPERTY()
	bool bLeaderStationary = false;

	/** 是否请求进入贴墙终结悬停演出阶段；若到达目标物理帧时已不在墙面则退化为常规结束。 */
	UPROPERTY()
	bool bEnterWallFinish = false;

	/** 请求进入贴墙终结悬停时的有效持续时长（秒，<=0 时回退同步态参数）。 */
	UPROPERTY()
	float WallFinishDurationSeconds = 0.0f;

	/** 结束会话时是否使用下方显式覆写的最后运动态计算跟随方（B）飞出速度（用于墙面脱离联动退出）。 */
	UPROPERTY()
	bool bUseExitLaunchOverride = false;

	UPROPERTY()
	EPairedWallState ExitWallState = EPairedWallState::None;

	UPROPERTY()
	FVector ExitWallNormal = FVector::ZeroVector;

	UPROPERTY()
	float ExitLaunchSpeed = 0.0f;

	UPROPERTY()
	FName GroundModeName = NAME_None;

	UPROPERTY()
	FName AirModeName = NAME_None;

	UPROPERTY()
	FName WallModeName = NAME_None;

	UPROPERTY()
	FName ExitModeName = NAME_None;

	UPROPERTY()
	FVector InitialDirection = FVector::ForwardVector;

	UPROPERTY()
	FVector InitialAnchorLocation = FVector::ZeroVector;

	UPROPERTY()
	FVector InitialAnchorVelocity = FVector::ZeroVector;

	UPROPERTY()
	float InitialFacingYaw = 0.0f;

	UPROPERTY()
	FPairedMovementMotionParams Params;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FString ToSimpleString() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementControlEffect> : public TStructOpsTypeTraitsBase2<FPairedMovementControlEffect>
{
	enum
	{
		WithCopy = true
	};
};

/** 物理线程转换器内部入队的贴墙状态切换即时效果，确保同物理帧无空窗写入/清除并完整参与回滚。 */
USTRUCT()
struct FPairedMovementWallStateEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY()
	EPairedWallState NewWallState = EPairedWallState::None;

	UPROPERTY()
	FVector WallNormal = FVector::ZeroVector;

	UPROPERTY()
	FVector TravelDirection = FVector::ForwardVector;

	UPROPERTY()
	int32 WallReenterCooldownFrames = 0;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FString ToSimpleString() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementWallStateEffect> : public TStructOpsTypeTraitsBase2<FPairedMovementWallStateEffect>
{
	enum
	{
		WithCopy = true
	};
};

/** 客户端激活配对技能时随 GAS TargetData 上报的本地已 Finalize 服务端物理帧号。 */
USTRUCT()
struct FPairedMovementActivationTargetData : public FGameplayAbilityTargetData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 TargetServerFrame = INDEX_NONE;

	//~Begin FGameplayAbilityTargetData Interface
	UE_API bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	virtual UScriptStruct* GetScriptStruct() const override
	{
		return FPairedMovementActivationTargetData::StaticStruct();
	}
	//~End FGameplayAbilityTargetData Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementActivationTargetData> : public TStructOpsTypeTraitsBase2<FPairedMovementActivationTargetData>
{
	enum
	{
		WithNetSerializer = true
	};
};

/** 双人协同移动纯数学计算（确定性、无副作用，供物理线程与单元测试直接调用）。 */
namespace PairedMovementMath
{
	/** 按当前表面状态（平地/非贴墙 vs 贴墙）解析对应的速度下限、上限与前向加速度。 */
	UE_API void ResolveSpeedProfile(
		EPairedWallState WallState,
		const FPairedMovementMotionParams& Params,
		float& OutMinSpeed,
		float& OutMaxSpeed,
		float& OutAcceleration);

	/** 在 [MinSpeed, MaxSpeed] 范围内按 Acceleration * DeltaSeconds 确定性递增速度。 */
	UE_API float AdvanceSpeed(
		float CurrentSpeed,
		float MinSpeed,
		float MaxSpeed,
		float Acceleration,
		float DeltaSeconds);

	/** 解析平地与墙面配置中的最高可能推进速度（用于跟随方追踪速度保底）。 */
	UE_API float ResolveMaxPossibleSpeed(const FPairedMovementMotionParams& Params);

	/**
	 * 基于当前水平前进方向、当前推进速度、世界空间移动输入与 PlayerControlRatio（默认 0.2）计算本物理步的新水平航向、水平线速度与递增后的速度。
	 * 无输入时保持原水平航向按平地加速度平滑提速至上限；有输入时施加类 Falling 受控偏转。
	 */
	UE_API void ComputeControlledHorizontalStep(
		const FVector& CurrentDirection,
		float CurrentSpeed,
		const FVector& MoveInputWorld,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutHorizontalVelocity,
		float& OutNextSpeed);

	/**
	 * 判定碰撞表面法线是否属于可贴墙面（|Nz| <= MaxWallNormalZ，排除地面/可行走斜坡/天花板）。
	 */
	UE_API bool IsWallSurfaceNormal(const FVector& SurfaceNormal, float MaxWallNormalZ = 0.45f);

	/**
	 * 撞墙瞬间按入射推进方向（正面直撞时依次回退玩家输入、控制器朝向与默认左墙）裁决左右墙方位及初始沿墙切向。
	 */
	UE_API bool ResolveWallImpact(
		const FVector& TravelDirection,
		const FVector& WallNormal,
		const FVector& MoveInputWorld,
		const FVector& ControlForwardWorld,
		const FPairedWallDragParams& WallParams,
		EPairedWallState& OutWallState,
		FVector& OutInitialWallDirection);

	/**
	 * 贴墙推进受控步进：将主导方平地左右输入映射为墙面切平面内的斜向上/斜向下偏转（受最大俯仰角限制，不反向掉头），
	 * 随实时墙面法线重投影以平滑贴合弧面与平缓折角墙，并按墙面加速度从 WallMinSpeed 逐步加速至 WallMaxSpeed。
	 */
	UE_API void ComputeWallControlledStep(
		const FVector& CurrentDirection,
		float CurrentSpeed,
		const FVector& WallNormal,
		EPairedWallState WallState,
		const FVector& MoveInputWorld,
		const FVector& ControlRightWorld,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutWallVelocity,
		float& OutNextSpeed);

	/** 计算贴墙期间主导方胶囊中心相对墙面的期望外法线 Stand-off 距离（使被推方紧贴墙面且双方不重叠）。 */
	UE_API float ComputeLeaderWallStandOffDistance(float CapsuleRadius, EPairedWallState WallState, const FPairedWallDragParams& WallParams);

	/** 将贴墙侧方位映射为导演特写镜头的侧向镜像符号（LeftWall=-1，RightWall=+1，None=0）。 */
	UE_API float GetCameraWallSideSign(EPairedWallState WallState);

	/** 按当前贴墙侧方位解析跟随方相对主导方的局部偏移与朝向偏角。 */
	UE_API void ResolveFollowerRelativePose(
		EPairedWallState WallState,
		const FPairedMovementMotionParams& Params,
		FVector& OutRelativeOffset,
		float& OutRelativeYawDegrees);

	/**
	 * 按主导方（A）实时位姿、是否已在本帧完成 Tick 的补偿及贴墙状态，计算跟随方（B）本帧期望锚点与朝向 Yaw。
	 * 当 bLeaderStationary 为 true（如贴墙终结悬停锁位期）时，不按默认速度向前外推，严格对齐主导方原地坐标。
	 */
	UE_API void ComputeFollowerAnchor(
		const FVector& LeaderLocation,
		const FVector& LeaderVelocity,
		const FVector& LeaderDirection,
		bool bLeaderAlreadyTickedThisFrame,
		EPairedWallState LeaderWallState,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutLeaderEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw,
		bool bLeaderStationary = false);

	/**
	 * 按主导方（A）实时位姿与是否已在本帧完成 Tick 的补偿，计算跟随方（B）本帧期望锚点与朝向 Yaw（常规非贴墙便捷重载）。
	 */
	UE_API void ComputeFollowerAnchor(
		const FVector& LeaderLocation,
		const FVector& LeaderVelocity,
		const FVector& LeaderDirection,
		bool bLeaderAlreadyTickedThisFrame,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutLeaderEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw);

	/** 计算将当前 Yaw 平滑转至目标 Yaw 所需的角速度（度/秒），支持指数阻尼缓出、无超调与最大角速度钳制。 */
	UE_API float ComputeYawRateDegrees(
		float CurrentYaw,
		float TargetYaw,
		float MaxTurnRateDegPerSec,
		float DeltaSeconds,
		float DeadzoneDegrees = 0.05f,
		float InterpSpeed = 0.0f);

	/**
	 * 计算协同移动 CAS 角色骨骼网格体在自身 Actor 局部空间下的 3D 视觉倾角四元数（Pitch + 倾斜墙面 Roll），
	 * 使双人 CAS 朝向平滑跟随主导方（A）的 3D 移动方向并严格保持双人相对刚性对齐。
	 */
	UE_API FQuat ComputeVisualMeshTiltQuat(
		const FVector& LeaderMoveDirection,
		EPairedWallState WallState,
		const FVector& WallNormal,
		float ParticipantRelativeYawDegrees,
		float MaxPitchDegrees);

	/**
	 * 计算跟随方（B）在技能结束或从墙面脱离时的飞出速度：
	 * 沿最后推进方向继承最后速度并叠加 ExtraLaunchSpeed，附带可调的向上抬升；贴墙离开时额外叠加沿墙外法线的离墙分量。
	 */
	UE_API FVector ComputeFollowerExitLaunchVelocity(
		const FVector& PriorVelocity,
		const FVector& LastTravelDirection,
		float LastSpeed,
		EPairedWallState WallState,
		const FVector& WallNormal,
		const FPairedFollowerLaunchParams& LaunchParams);

	/**
	 * 计算主导方（A）在技能结束或从墙面脱离时按 LeaderExitVelocityScale 缩放后的继承飞出速度（Scale <= 0 时返回零向量）。
	 */
	UE_API FVector ComputeLeaderExitLaunchVelocity(
		const FVector& PriorVelocity,
		const FVector& LastTravelDirection,
		float LastSpeed,
		EPairedWallState WallState,
		const FVector& WallNormal,
		const FPairedFollowerLaunchParams& LaunchParams);

	/** 根据基础最小调度延迟与参与方 RTT，计算避免客户端错过目标物理帧的安全调度延迟（秒）。 */
	UE_API double ComputeSafeActionDelaySeconds(double BaseMinDelaySeconds, double MaxParticipantRttSeconds);
}

/** 双人协同移动的会话编号与 ChaosMover 同步帧调度工具。 */
namespace UE::PairedMovement
{
	/** 分配单调递增的非零配对会话编号。 */
	UE_API uint64 AllocateSessionId();

	/** 计算双端可在同一服务器物理帧同步生效的物理帧号与固定步长（毫秒）。 */
	UE_API bool ComputeSynchronizedStartFrame(UWorld* World, const AActor* Leader, const AActor* Follower, int32& OutServerFrame, double& OutStepMs);

	/** 通过 ChaosMover Authority sim action（联网）或本地仿真队列（单机）提交启停控制效果。 */
	UE_API bool SubmitControlEffect(UMoverComponent& Mover, const FPairedMovementControlEffect& Effect, int32 TargetServerFrame = INDEX_NONE);
}

#undef UE_API
