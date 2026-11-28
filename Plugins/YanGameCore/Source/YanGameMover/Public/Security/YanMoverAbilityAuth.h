#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GameplayTagContainer.h"
#include "HAL/PlatformTime.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Subsystems/WorldSubsystem.h"

#include "YanMoverAbilityAuth.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class UWorld;
struct FChaosMoverSimulationDefaultInputs;
struct FCharacterDefaultInputs;
struct FMoverPulseState;
struct FYanCharacterInputs;

/** 授权规则；具体通道由 Gameplay Tag 标识。 */
enum class EMoverInputAuthRule : uint8
{
	None,
	Pulse,
	Window
};

/**
 * 原生输入绑定，由技能所在编译单元静态登记。账本在游戏线程构造时解析标签并复制回调。
 * 回调只读写输入数据，不得访问 UObject、调用反射或重入账本；提供回调的模块须与仿真同寿命。
 */
class UE_API FMoverInputAuthRegistration
{
public:
	/** Pulse 返回请求序号（0 表示无意图）；Window 返回 0 或 1。 */
	using FReadIntent = int32 (*)(const FYanCharacterInputs&);
	using FClearIntent = void (*)(FYanCharacterInputs&);

	struct FPulseInput
	{
		int32 RequestId = 0;
		int32 ActivationId = 0;
		FVector Payload = FVector::ZeroVector;
	};
	using FReadPulse = FPulseInput (*)(const FYanCharacterInputs&, const struct FCharacterDefaultInputs*);
	using FWritePulse = void (*)(FYanCharacterInputs&, const FPulseInput&);

	FMoverInputAuthRegistration(const TCHAR* TagName, FReadPulse ReadPulse, FWritePulse WritePulse);
	FMoverInputAuthRegistration(const TCHAR* TagName, EMoverInputAuthRule Rule, FReadIntent ReadIntent, FClearIntent ClearIntent);
	~FMoverInputAuthRegistration();
	FMoverInputAuthRegistration(const FMoverInputAuthRegistration&) = delete;
	FMoverInputAuthRegistration& operator=(const FMoverInputAuthRegistration&) = delete;

private:
	friend class FYanMoverAbilityAuth;

	const TCHAR* TagName;
	EMoverInputAuthRule Rule;
	FReadIntent ReadIntent = nullptr;
	FClearIntent ClearIntent = nullptr;
	FReadPulse ReadPulse = nullptr;
	FWritePulse WritePulse = nullptr;
};

/**
 * 单个角色的服务端机动技能授权账本（Game Thread 签发，Physics Thread 核销）。
 *
 * 纯 C++ 值结构，由 UYanMoverSecuritySubsystem 与 UYanChaosMoverSimulation 通过 TSharedPtr 共享，
 * 物理线程全程不触碰任何 UObject 或 AActor。
 */
class UE_API FYanMoverAbilityAuth : public TSharedFromThis<FYanMoverAbilityAuth>
{
public:
	/** 结束持续型技能后保留的输入排空宽限时长（秒），容忍 ServerEndAbility 早于网络物理抖动缓冲到达 */
	static constexpr double EndWindowGraceSeconds = 0.25;

	/** 脉冲配额的最长待核销有效期（秒），防止异常未消费配额永久囤积 */
	static constexpr double DefaultPulseExpireSeconds = 2.0;

	/** 念力控制会话按住时长校验容忍的网络包抖动余量（秒），吸收按下与松开 RPC 的传输抖动 */
	static constexpr double KinesisEngageJitterSlackSeconds = 0.05;

	/** 念力控制会话的最长保活上限（秒），防止异常未收尾会话永久滞留 */
	static constexpr double MaxKinesisSessionSeconds = 30.0;

	FYanMoverAbilityAuth();

	/** 仅接受精确登记且无冲突的通道。 */
	EMoverInputAuthRule GetChannelRule(FGameplayTag Channel) const;

	/** 游戏线程按角色及通道分配本地脉冲序号。 */
	int32 AllocateLocalPulseRequestId(FGameplayTag Channel);

	/** 服务端 GAS 技能成功扣除消耗并激活时调用：发放一次脉冲配额 */
	void GrantPulse(FGameplayTag Channel, int32 ActivationId, double ExpireDurationSeconds = DefaultPulseExpireSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 服务端 GAS 持续型技能成功激活时调用：开启授权时间窗 */
	void OpenWindow(FGameplayTag Channel, double MaxDurationSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 服务端 GAS 持续型技能结束时调用：将时间窗收紧至排空宽限期，不越过激活时的硬上限 */
	void CloseWindow(FGameplayTag Channel, double GraceSeconds = EndWindowGraceSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 立即撤销指定通道的全部配额与时间窗（如技能被移除时） */
	void RevokeImmediate(FGameplayTag Channel);

	/** Game Thread 裁决器（如钩锁/抓取权威组件）查询持续通道当前是否获准生效 */
	bool IsWindowAuthorized(FGameplayTag Channel, double NowSeconds = FPlatformTime::Seconds()) const;

	/** 查询本次 GAS 激活能否提交裁决，不消耗资格。 */
	bool CanConsumeWindowActivation(FGameplayTag Channel, double NowSeconds = FPlatformTime::Seconds()) const;

	/** 持续通道在本次 GAS 激活内只允许一次游戏线程裁决。 */
	bool TryConsumeWindowActivation(FGameplayTag Channel, double NowSeconds = FPlatformTime::Seconds());

	/** 服务端念力控制会话（UAS_KinesisControl）开始时登记按住门槛与单次待核销配额 */
	void BeginKinesisSession(double MinEngageSeconds, double MaxSessionSeconds = MaxKinesisSessionSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 服务端念力控制会话结束：被取消或未满按住门槛时立即废止，正常松手时保留短排空期以兼容 RPC 乱序 */
	void EndKinesisSession(bool bWasCancelled, double GraceSeconds = EndWindowGraceSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 预留念力执行许可，提交成功后核销，提交失败则释放。 */
	bool ReserveKinesisExecution(bool bRequireSession, bool bFromSessionEvent, double NowSeconds = FPlatformTime::Seconds());
	void FinishKinesisExecution(bool bCommitted, double MinIntervalSeconds, double NowSeconds = FPlatformTime::Seconds());

	/** 服务端念力推拉执行（UYanKinesisAbility）核销单次会话配额与最小触发间隔 */
	bool TryConsumeKinesisExecution(bool bRequireSession, bool bFromSessionEvent, double MinIntervalSeconds, double NowSeconds = FPlatformTime::Seconds());

	/**
	 * 物理线程在服务端输入进入仿真前清洗未获 GAS 授权的机动意图位。
	 * 裁决按帧重放；仅等待授权的脉冲可缓冲，场景过滤帧拒绝脉冲。
	 */
	void SanitizeServerInputs(int32 ServerFrame, FYanCharacterInputs& InOutInputs, double NowSeconds = FPlatformTime::Seconds(), bool bIsResimulating = false,
		const FCharacterDefaultInputs* CharacterInputs = nullptr, bool bRemoteInput = false, bool bAllowPulse = true);

	struct FGrappleInput
	{
		FVector HookLocation = FVector::ZeroVector;
		FVector AnchorPoint = FVector::ZeroVector;
		bool bPullSelf = false;
	};

	/** 发布服务端投射物命中后计算的自身牵引。 */
	void SetServerGrappleInput(const FGrappleInput& Input);

	/** 同帧与重模拟复用第一次实际采用的服务端牵引。 */
	void ApplyServerGrappleInput(int32 ServerFrame, bool bIsResimulating, FYanCharacterInputs& InOutInputs);

private:
	struct FGrappleInputFrame
	{
		int32 ServerFrame = INDEX_NONE;
		FGrappleInput Input;
	};

	static constexpr int32 GrappleInputHistorySize = 256;
	static constexpr uint32 PulseHistorySize = 256;
	using FPulseInput = FMoverInputAuthRegistration::FPulseInput;

	struct FPulseAdmission
	{
		int32 ServerFrame = INDEX_NONE;
		FPulseInput Input;
	};

	struct FPendingPulse
	{
		FPulseInput Input;
		double ExpiresAt = 0.0;
	};

	struct FPulseSlot
	{
		TMap<int32, double> Grants;
		TArray<FPendingPulse, TInlineAllocator<4>> Pending;
		int32 LastEvaluatedFrame = INDEX_NONE;
		int32 LastObservedRequestId = 0;
		int32 LocalRequestSerial = 0;
		TMap<uint32, FPulseAdmission> RecentAdmissions;
	};

	struct FWindowSlot
	{
		bool   bOpen               = false;
		bool   bActivationConsumed = false;
		bool   bClosing = false;

		bool CanConsumeActivation(double NowSeconds) const
		{
			return bOpen && !bClosing && !bActivationConsumed && NowSeconds <= HardExpireAtSeconds;
		}
		double HardExpireAtSeconds = 0.0;
		double SoftExpireAtSeconds = 0.0;
		int32  LastEvaluatedFrame  = INDEX_NONE;
		TMap<uint32, int32> RecentAllowedFrames;
	};

	struct FKinesisSessionSlot
	{
		bool   bActive              = false;
		bool   bConsumed            = false;
		double EngageReadyAtSeconds = 0.0;
		double ExpireAtSeconds      = 0.0;
	};

	struct FBinding
	{
		EMoverInputAuthRule Rule;
		FMoverInputAuthRegistration::FReadIntent ReadIntent;
		FMoverInputAuthRegistration::FClearIntent ClearIntent;
		FMoverInputAuthRegistration::FReadPulse ReadPulse;
		FMoverInputAuthRegistration::FWritePulse WritePulse;
		int32 SlotIndex = INDEX_NONE;
	};

	static FPulseInput EvaluatePulse_Locked(FPulseSlot& Slot, int32 ServerFrame, const FPulseInput& Input, double NowSeconds, bool bIsResimulating, bool bAllowPulse);
	static bool EvaluateWindow_Locked(FWindowSlot& Slot, int32 ServerFrame, bool bInputFlag, double NowSeconds, bool bIsResimulating);
	const FBinding* FindBinding(FGameplayTag Channel) const;

	// 绑定和索引构造后不再修改；Lock 只保护授权状态。
	TArray<FBinding> Bindings;
	TMap<FGameplayTag, int32> BindingIndices;
	mutable FTransactionallySafeRWLock Lock;
	TArray<FPulseSlot>                 PulseSlots;
	TArray<FWindowSlot>                WindowSlots;
	FGrappleInput                      ServerGrappleInput;
	TMap<uint32, FGrappleInputFrame>   GrappleInputHistory;
	FKinesisSessionSlot                KinesisSession;
	uint64                             KinesisSessionGeneration = 0;
	TOptional<uint64>                  ReservedKinesisSession;
	bool                               bKinesisExecutionReserved = false;
	double                             NextKinesisAllowedAtSeconds = 0.0;
};

/**
 * 供物理线程与仿真 Transition 复用的纯数据/物理查询防作弊工具函数。
 */
namespace YanMoverSecurity
{
	/** 向量所有分量均为有限实数（不含 NaN / Inf） */
	inline bool IsFiniteVector(const FVector& Vec)
	{
		return FMath::IsFinite(Vec.X) && FMath::IsFinite(Vec.Y) && FMath::IsFinite(Vec.Z);
	}

	/** 物理线程球体探测：给定坐标半径内是否存在指定目标类型（如 ECC_Pawn 或 ECC_WorldStatic）的阻挡形体 */
	YANGAMEMOVER_API bool HasBlockingObjectNear_PhysicsThread(const FChaosMoverSimulationDefaultInputs& SimInputs, const FVector& Center, float Radius, ECollisionChannel ObjectType);

	/** 物理线程球体扫掠收敛：沿 Start -> DesiredEnd 扫掠角色半径球体，若遇世界几何阻挡则停在障碍前 */
	YANGAMEMOVER_API FVector SweepClampedTarget_PhysicsThread(const FChaosMoverSimulationDefaultInputs& SimInputs, const FVector& Start, const FVector& DesiredEnd, float SurfaceClearance = 2.0f);
}

/**
 * 按角色维护服务端 FYanMoverAbilityAuth 实例的世界子系统，桥接 Game Thread 技能与 Physics Thread 仿真。
 */
UCLASS(MinimalAPI)
class UYanMoverSecuritySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual void Deinitialize() override;

	/** 在游戏线程获取或创建指定 Actor 的授权账本；Actor 无效时返回 nullptr。 */
	UE_API TSharedPtr<FYanMoverAbilityAuth> FindOrCreateAuth(AActor* Actor);

	/** 查询已登记 Actor 的授权账本；不存在时返回 nullptr */
	UE_API TSharedPtr<FYanMoverAbilityAuth> FindAuth(const AActor* Actor) const;

private:
	UFUNCTION()
	void HandleActorEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason);

	UFUNCTION()
	void HandleActorDestroyed(AActor* Actor);

	mutable FTransactionallySafeRWLock                 MapLock;
	TMap<FObjectKey, TSharedPtr<FYanMoverAbilityAuth>> AuthByActor;
};

#undef UE_API
