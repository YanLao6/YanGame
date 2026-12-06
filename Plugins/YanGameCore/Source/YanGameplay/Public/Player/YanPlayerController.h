// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "ModularTeamAgentInterface.h"
#include "Player/ModularAbilityPlayerController.h"
#include "Spectate/SpectateStatusSource.h"
#include "TimerManager.h"
#include "YanPlayerController.generated.h"

#define UE_API YANGAMEPLAY_API

class AGameplayCameraManager;
class APawn;
class AYanPlayerState;
class UCameraStateComponent;
class UYanHealthComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnSpectateStateChanged, APlayerState*, TargetPlayerState, ESpectatorViewMode, ViewMode);

/**
 * 项目 PlayerController。
 *
 * 1. 队伍归属只读转发自 PlayerState，并在 PlayerState 更替时把队伍变化广播给监听者；
 * 2. 统一驱动 AGameplayCameraManager、联机观战三态（MirrorTarget / OrbitTarget / FreeCamera）、
 *    击杀者/存活目标自动接续，以及事件驱动的 ISpectateStatusSource 通知。
 */
UCLASS(MinimalAPI)
class AYanPlayerController : public AModularAbilityPlayerController, public IModularTeamAgentInterface, public ISpectateStatusSource
{
	GENERATED_BODY()

public:
	UE_API explicit AYanPlayerController(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 取得 AYanPlayerState（可为 nullptr）。 */
	UE_API AYanPlayerState* GetYanPlayerState() const;

	/**
	 * 进入观战：解除对当前 Pawn 的控制，转入可逆观战状态。
	 *
	 * 与引擎 StartSpectatingOnly 的区别在于本状态可逆，玩家仍可经 LeaveSpectate 回到战斗。
	 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void EnterSpectate();

	/** 退出观战：原 Pawn 仍有效时恢复控制，否则请求重生。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void LeaveSpectate();

	/** 当前是否处于观战状态。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	UE_API bool IsSpectating() const;

	/** 切到下一个可观战玩家，无可观战对象时维持原样。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void SpectateNextPlayer();

	/** 切到上一个可观战玩家。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void SpectatePreviousPlayer();

	/** 指名观战某位玩家，由服务端按 GameMode 的 CanSpectate 校验。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Spectate")
	UE_API void SpectatePlayerState(APlayerState* TargetPlayerState);

	/** 脱离被观战者，转为自由视角（受 GameMode 观战策略约束）。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void SpectateFreeCamera();

	/** 请求切换观战观察模式（MirrorTarget / OrbitTarget / FreeCamera），经服务端 GameMode 策略校验后生效。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void SetSpectatorViewMode(ESpectatorViewMode Mode);

	/** 在允许的观战观察模式间循环切换（MirrorTarget -> OrbitTarget -> FreeCamera）。 */
	UFUNCTION(BlueprintCallable, Exec, Category = "Yan|Spectate")
	UE_API void CycleSpectatorViewMode();

	/** 返回当前生效的观战观察模式。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	UE_API ESpectatorViewMode GetSpectatorViewMode() const;

	/** 延迟后优先切换至击杀者，否则切换至下一个可观战存活玩家。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Spectate")
	UE_API void SpectateKillerOrNextAlive(float DelaySeconds = 0.0f);

	/** 观战状态下路由鼠标观察输入：OrbitTarget 驱动环绕旋转，FreeCamera 驱动自由飞行转向，MirrorTarget 屏蔽。 */
	UE_API void RouteSpectatorLookInput(float DeltaYaw, float DeltaPitch);

	/** 当前被观战者的 PlayerState，自由视角下为 nullptr。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	UE_API APlayerState* GetSpectateTargetPlayerState() const;

	/**
	 * 把观战视角放到指定位置，仅在服务端调用。
	 *
	 * 远程客户端的 SpectatorPawn 由客户端自行生成，早于 SpawnLocation 复制到达，
	 * 只在服务端设置会使其停在原点，故同时经 Client RPC 在拥有者客户端上重放一次。
	 */
	UE_API void SetSpectatorStartLocation(const FVector& Location, const FRotator& Rotation);

	/** 观战目标、观战模式、视角或活跃主运镜发生变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Spectate")
	FOnSpectateStateChanged OnSpectateStateChanged;

	//~Begin ISpectateStatusSource Interface
	UE_API virtual FSpectateDisplayStatus GetSpectateDisplayStatus() const override;
	UE_API virtual FOnSpectateDisplayStatusChanged& GetOnSpectateDisplayStatusChanged() override;
	//~End ISpectateStatusSource Interface

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin APlayerController Interface
	UE_API virtual void SpawnPlayerCameraManager() override;
	UE_API virtual void PlayerTick(float DeltaTime) override;
	UE_API virtual void AutoManageActiveCameraTarget(AActor* SuggestedTarget) override;
	UE_API virtual void BeginSpectatingState() override;
	UE_API virtual void EndSpectatingState() override;
	//~End APlayerController Interface

	//~Begin AController Interface
	UE_API virtual void InitPlayerState() override;
	UE_API virtual void CleanupPlayerState() override;
	UE_API virtual void OnRep_PlayerState() override;
	//~End AController Interface

	//~Begin IModularTeamAgentInterface Interface
	UE_API virtual void SetGenericTeamId(const FGenericTeamId& NewTeamID) override;
	UE_API virtual FGenericTeamId GetGenericTeamId() const override;
	UE_API virtual FOnModularTeamIndexChangedDelegate* GetOnTeamIndexChangedDelegate() override;
	//~End IModularTeamAgentInterface Interface

	/**
	 * 由对局流程调用，在满足条件时开始自动录制客户端回放。
	 * 仅首个本地玩家会录制，并把自身 PlayerState 登记为回放的观察目标。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|PlayerController")
	UE_API bool TryToRecordClientReplay();

	/** 是否应当录制客户端回放；派生类可改写此判断。 */
	UE_API virtual bool ShouldRecordClientReplay();

protected:
	/** PlayerState 发生更替后的扩展点，派生类无需重复挂接各个来源事件。 */
	UE_API virtual void OnPlayerStateChanged();

	/** 被观战目标死亡后自动切换至击杀者或下一目标前的默认延迟（秒）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "0.0"))
	float AutoSwitchAfterTargetDeathDelay = 2.0f;

	/** 被观战目标阵亡且未能立刻重生时，是否自动切向击杀者或下一存活目标。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate")
	bool bAutoSwitchOnSpectatedTargetDeath = true;

private:
	// 观战状态切换的服务端实现，本地与远程入口都收敛到这里
	void AuthEnterSpectate();
	void AuthLeaveSpectate();
	void AuthSetSpectatorViewMode(ESpectatorViewMode RequestedMode);
	void ApplyApprovedSpectatorViewMode(ESpectatorViewMode ApprovedMode);
	void ExecuteSpectateKillerOrNextAlive();

	// 切入观战时挑选默认观战对象（优先另一位存活玩家）；无目标时返回 nullptr
	APlayerState* FindDefaultSpectateTargetPlayerState();

	// 本地进入 FreeCamera 前，把 SpectatorPawn 与 ControlRotation 对齐到当前观看视角
	void SeedFreeCameraTransformFromCurrentView();

	UFUNCTION(Server, Reliable)
	UE_API void ServerEnterSpectate();

	UFUNCTION(Server, Reliable)
	UE_API void ServerLeaveSpectate();

	UFUNCTION(Server, Reliable)
	UE_API void ServerSpectatePlayerState(APlayerState* TargetPlayerState);

	UFUNCTION(Server, Reliable)
	UE_API void ServerRequestSpectatorViewMode(ESpectatorViewMode RequestedMode);

	UFUNCTION(Client, Reliable)
	UE_API void ClientApplySpectatorViewMode(ESpectatorViewMode ApprovedMode);

	UFUNCTION(Client, Reliable)
	UE_API void ClientSetSpectatorStartLocation(FVector Location, FRotator Rotation);

	// 观战他人时把 SpectatorPawn 拖到目标身边，避免服务端按陈旧位置剔除被观战者
	void FollowSpectateTargetWithSpectatorPawn(const APawn* TargetPawn);

	// 绑定 / 解绑相机管理器与被观战 Pawn 的事件通知
	void BindCameraManagerDelegates();
	void UnbindCameraManagerDelegates();
	void BindObservedPawnDelegates(APawn* NewPawn);
	void UnbindObservedPawnDelegates();
	void NotifySpectateStatusChanged();

	UFUNCTION()
	void HandleCameraManagerViewTargetPawnChanged(APawn* PreviousPawn, APawn* NewPawn);

	UFUNCTION()
	void HandleCameraManagerSpectatorViewModeChanged(ESpectatorViewMode OldMode, ESpectatorViewMode NewMode);

	UFUNCTION()
	void HandleObservedPawnPerspectiveChanged(ECameraPerspective EffectivePerspective, ECameraPerspective LocalViewingPerspective);

	UFUNCTION()
	void HandleObservedPawnCameraShotChanged(FGameplayTag ActiveMainShotTag);

	UFUNCTION()
	void HandleObservedPawnDeathFinished(AActor* OwningActor);

	// 进入观战前所控 Pawn，退出观战时优先恢复对它的控制
	TWeakObjectPtr<APawn> SpectateReturnPawn;

	// 进入观战前临时保留原 Pawn 的 ASC 与队伍属性，退出回到原 Pawn 后恢复原值
	bool bSavedRetainAbilitySystemOnReturnPawn = false;

	// 重新绑定队伍变更监听，并在队伍确实变化时广播
	void BroadcastOnPlayerStateChanged();

	UFUNCTION()
	void OnPlayerStateChangedTeam(UObject* TeamAgent, int32 OldTeam, int32 NewTeam);

	UPROPERTY()
	FOnModularTeamIndexChangedDelegate OnTeamChangedDelegate;

	FOnSpectateDisplayStatusChanged OnSpectateDisplayStatusChangedDelegate;

	// 上一次已绑定的 PlayerState，用于摘除旧监听
	TObjectPtr<APlayerState> LastSeenPlayerState;

	TWeakObjectPtr<AGameplayCameraManager> BoundCameraManager;
	TWeakObjectPtr<UCameraStateComponent> ObservedCameraState;
	TWeakObjectPtr<UYanHealthComponent> ObservedHealthComponent;
	FTimerHandle AutoSpectateSwitchTimerHandle;
};

#undef UE_API
