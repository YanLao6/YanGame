#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "UObject/ObjectKey.h"

#include "WallGrindAuthorityComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class FYanMoverAbilityAuth;
class UAbilitySystemComponent;
class UGameplayEffect;
class UMoverComponent;
class UNetworkPhysicsComponent;

/** 双人贴面推进会话的结束原因。 */
UENUM(BlueprintType)
enum class EWallGrindEndReason : uint8
{
	/** 已沿折线滑至终点（墙体尽头、障碍前安全截断或墙底碰地）。 */
	CompletedPath,

	/** 摩擦减速使沿面速度归零。 */
	SpeedExhausted,

	/** 达到配置的最大摩擦时长上限。 */
	DurationExpired,

	/** 攻方在按面摩擦期间主动松开技能键提前终止并转入甩飞。 */
	ReleasedByAttacker,

	/** 由权威端主动关闭或外部业务请求终止。 */
	CancelledByAuthority,

	/** 受击方在眩晕结束后触发挣脱。 */
	VictimBrokeFree,

	/** 参与方失效、被场景锁定、权限撤销或同步启动超时。 */
	ParticipantInvalid
};

/** 摩擦推进步进里程碑快照，供业务层结算步进伤害、负荷、定向断裂与 GameplayCue。 */
USTRUCT(BlueprintType)
struct FWallGrindDistanceStepSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	ESurfaceDragType SurfaceType = ESurfaceDragType::Wall;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	int32 StepIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double TraveledDistance = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector SurfaceLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector Tangent = FVector::ForwardVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector SurfaceNormal = FVector::UpVector;
};

/** 摩擦推进结束时的末端位姿与边界状态快照，供甩飞方向合成与墙底转地决策使用。 */
USTRUCT(BlueprintType)
struct FWallGrindEndSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	ESurfaceDragType SurfaceType = ESurfaceDragType::Wall;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector EndLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector EndTangent = FVector::ForwardVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector EndSurfaceNormal = FVector::UpVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double TotalTraveledDistance = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double TotalElapsedSeconds = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bPathEndedAtGap = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bPathEndedAtObstacle = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bPathEndedAtGroundTransition = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector GroundTransitionPoint = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector GroundTransitionNormal = FVector::UpVector;
};

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnWallGrindPairStarted, uint64 /*SessionId*/, AActor* /*Target*/, ESurfaceDragType /*SurfaceType*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnWallGrindPairDistanceStep, AActor* /*Target*/, const FWallGrindDistanceStepSnapshot& /*StepSnapshot*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnWallGrindPairEnded, AActor* /*Target*/, EWallGrindEndReason /*Reason*/, const FWallGrindEndSnapshot& /*EndSnapshot*/);

/** 服务端按住窗口及双人贴面推进的生命周期。由技能首次授权时添加，无须挂载到 Pawn 资产。 */
UCLASS(NotBlueprintable, Transient)
class UE_API UWallGrindAuthorityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	struct FSettings
	{
		float SearchRadius;
		float HalfAngleDegrees;
		float MinImpactSpeed;
		float WallProbeDistance;
		float PairSeparation;
		float StepDistance;
		float Deceleration;
		int32 MaxPoints;
		float GrindDelayMs;
	};

	/** 外部业务层基于预采样 3D 表面折线启动双人贴面推进的完整参数。 */
	struct FExternalPairStartParams
	{
		AActor* Target = nullptr;
		FWallDragSurfaceTraceResult TraceResult;
		FVector AttackerFrameOffset = FVector::ZeroVector;
		FVector VictimFrameOffset = FVector::ZeroVector;
		float EntrySpeed = 0.0f;
		float Deceleration = 600.0f;
		float MaxGrindDurationSeconds = 2.5f;
		float PullDurationMs = 60.0f;
		float EaseExponent = 0.5f;
		float MaxHoldSpeed = 800.0f;
		float GrindDelayMs = 60.0f;
		float DistanceStepIntervalCm = 110.0f;
		bool bControlAttackerOrientation = true;
		float AttackerYawOffsetFromTangent = 0.0f;
		bool bControlVictimOrientation = true;
		float VictimYawOffsetFromTangent = 0.0f;
		float TurnRateDegrees = 720.0f;
		FName PreferredGrindMode = FName(TEXT("Falling"));
		bool bRequireHoldInput = false;
		bool bRequireAbilityAuthWindow = false;
		TSubclassOf<UGameplayEffect> StunEffect;
		TSubclassOf<UGameplayEffect> GrabbedEffect;
	};

	UWallGrindAuthorityComponent();

	/** 查找或按需创建挂载于 Owner 上的权威贴面推进组件。 */
	static UWallGrindAuthorityComponent* FindOrCreate(AActor* Owner);

	/** 开始等待输入与命中；仅首次有效命中消耗当前激活。 */
	static bool OpenWindow(UMoverComponent* Mover, const FSettings& InSettings,
		TSubclassOf<UGameplayEffect> InStunEffect, TSubclassOf<UGameplayEffect> InGrabbedEffect);

	/** GAS 解除发起方的按住窗口。 */
	static void CloseWindow(UMoverComponent* Mover);

	/** 服务端挣脱能力只允许当前被推方解除推进。 */
	static void BreakFree(AActor* Target);

	/** 双方从成功调度到清理期间均保有占用。 */
	static bool IsParticipant(const AActor* Actor);

	/**
	 * 基于外部预采样的 3D 表面折线立即在权威端成对调度攻守双方贴面推进。
	 * @return 成功调度返回非零 SessionId，失败返回 0。
	 */
	uint64 StartPreSampledPair(UMoverComponent* InAttackerMover, const FExternalPairStartParams& Params);

	/** 主动终止当前活跃的贴面推进会话。 */
	void StopActivePair(EWallGrindEndReason Reason = EWallGrindEndReason::CancelledByAuthority);

	/** 返回当前活跃或待确认会话的 SessionId，无会话时返回 0。 */
	uint64 GetActiveSessionId() const;

	/** 返回当前会话调度起滑的服务器物理帧号，无会话时返回 INDEX_NONE。 */
	int32 GetScheduledStartFrame() const;

	/** 当前双人贴面推进是否已进入仿真活跃阶段。 */
	bool IsPairStarted() const;

	/** 查询当前帧的实时表面位置、切线、外法线与累计滑行距离。 */
	bool GetCurrentSurfaceSnapshot(FWallGrindDistanceStepSnapshot& OutSnapshot) const;

	/** 双方在仿真中确认同步起滑时广播。 */
	FOnWallGrindPairStarted OnPairStarted;

	/** 沿表面推进每跨越一次 DistanceStepIntervalCm 时广播。 */
	FOnWallGrindPairDistanceStep OnPairDistanceStep;

	/** 会话结束（自然完成、时长上限、挣脱或异常中断）时广播，每次会话保证至多触发一次。 */
	FOnWallGrindPairEnded OnPairEnded;

	//~Begin UActorComponent Interface
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~End UActorComponent Interface

private:
	struct FPair
	{
		uint64 Id = 0;
		FObjectKey TargetKey;
		TWeakObjectPtr<AActor> Target;
		TWeakObjectPtr<UMoverComponent> TargetMover;
		TWeakObjectPtr<UNetworkPhysicsComponent> AttackerPhysics;
		TWeakObjectPtr<UNetworkPhysicsComponent> TargetPhysics;
		TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
		TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> Effects;
		FYanLayeredMove_WallGrind ReferenceMove;
		FWallGrindEndSnapshot EndSnapshot;
		EWallGrindEndReason EndReason = EWallGrindEndReason::CompletedPath;
		float DistanceStepIntervalCm = 0.0f;
		int32 LastBroadcastStepIndex = 0;
		int32 StartFrame = INDEX_NONE;
		int32 EndFrame = INDEX_NONE;
		double StartDeadline = 0.0;
		double EndDeadline = 0.0;
		double BreakFreeAt = 0.0;
		bool bStarted = false;
		bool bEnding = false;
		bool bEndedBroadcast = false;
		bool bOwnsLooseGrabbedTag = false;
		bool bRequireHoldInput = true;
		bool bRequireAbilityAuthWindow = true;

		void RemoveEffects();
	};

	void TryStartPair(FYanMoverAbilityAuth& Auth, FGameplayTag Channel);
	void UpdatePair(FYanMoverAbilityAuth* Auth, FGameplayTag Channel);
	void UpdateDistanceProgress(FPair& Current, const UMoverComponent& Attacker);
	void RefreshEndSnapshot(FPair& Current, double GrindElapsedSeconds) const;
	void ApplyPairEffects(FPair& Current);
	void EndPair(EWallGrindEndReason Reason = EWallGrindEndReason::CancelledByAuthority);
	void ClearPair();
	void BroadcastPairEnded(const TSharedPtr<FPair>& EndedPair);

	UFUNCTION()
	void OnTargetEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	bool bWaitingForHit = false;
	FSettings Settings{};
	TSharedPtr<FPair> Pair;
	TWeakObjectPtr<UMoverComponent> AttackerMover;

	UPROPERTY(Transient)
	TSubclassOf<UGameplayEffect> StunEffect;

	UPROPERTY(Transient)
	TSubclassOf<UGameplayEffect> GrabbedEffect;
};

#undef UE_API
