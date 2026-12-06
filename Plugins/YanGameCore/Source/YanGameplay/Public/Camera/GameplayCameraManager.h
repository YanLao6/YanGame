#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "GameFramework/GameplayCamerasPlayerCameraManager.h"
#include "Services/CameraActionInstanceID.h"
#include "GameplayCameraManager.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;
class APawn;
class APlayerState;
class UCameraAction;
class UGameplayCameraComponentBase;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnResolvedViewTargetChanged, APawn*, OldPawn, APawn*, NewPawn);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnSpectatorViewModeChanged, ESpectatorViewMode, OldMode, ESpectatorViewMode, NewMode);

/**
 * 项目托管相机管理器。
 *
 * 统一在四层混合栈（Base / Main / Global / Visual）中求值所有角色与观战相机组件：
 * 1. 将 ViewTarget 中的 APlayerState 自动解析为当前存活 Pawn 并激活其托管 GameplayCameraComponent；
 * 2. 在 DoUpdateCamera 中追踪被观战 PlayerState 的 Pawn 更替，死亡重生时无缝重绑上下文；
 * 3. 管理观战三态（MirrorTarget / OrbitTarget / FreeCamera），并在目标切换或模式变化时触发 1P/3P 视觉刷新；
 * 4. 承载平滑参数覆写与镜头动作（如 AimAtActor）的本地执行。
 */
UCLASS(MinimalAPI, Blueprintable)
class AGameplayCameraManager : public AGameplayCamerasPlayerCameraManager
{
	GENERATED_BODY()

public:
	UE_API explicit AGameplayCameraManager(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 设置当前观战观察模式，并刷新被观战 Pawn 的 1P/3P 表现。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetSpectatorViewMode(ESpectatorViewMode Mode);

	/** 返回当前观战观察模式。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	ESpectatorViewMode GetSpectatorViewMode() const { return SpectatorViewMode; }

	/** 返回当前解析出的目标 Pawn（优先返回被观战 PlayerState 当前存活 Pawn 或当前 ViewTarget Pawn）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API APawn* GetResolvedViewTargetPawn() const;

	/** 返回当前正在追踪的 PlayerState（观战他人时跨重生保持有效）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	APlayerState* GetTrackedViewTargetPlayerState() const { return TrackedViewTargetPlayerState.Get(); }

	/** 判断指定 Pawn 当前是否由本相机管理器本地观看（玩家本人或正在观战该 Pawn）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API bool IsPawnLocallyViewed(const APawn* Pawn) const;

	/** 查询指定 Pawn 是否正被当前世界中任意本地玩家控制器观看。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	static UE_API bool IsPawnLocallyViewedByAnyPlayer(const APawn* Pawn);

	/** 查找拥有指定 Pawn 视觉呈现的本地 AGameplayCameraManager（若存在）。 */
	static UE_API AGameplayCameraManager* FindManagerViewingPawn(const APawn* Pawn);

	/** 查找指定世界中首个本地玩家的 AGameplayCameraManager。 */
	static UE_API AGameplayCameraManager* FindForLocalPlayer(const UObject* WorldContextObject);

	/** 在 OrbitTarget 模式下累加本地鼠标环绕旋转。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void AddSpectatorOrbitInput(float DeltaYaw, float DeltaPitch);

	/** 获取当前观战环绕旋转。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	FRotator GetSpectatorOrbitRotation() const { return SpectatorOrbitRotation; }

	/** 设置当前观战环绕旋转。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetSpectatorOrbitRotation(const FRotator& NewRotation);

	/** 获取当前观战环绕臂长距离。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	float GetSpectatorOrbitDistance() const { return SpectatorOrbitDistance; }

	/** 调整观战环绕臂长距离。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void AdjustSpectatorOrbitDistance(float DeltaDistance);

	/** 是否已至少完成一次相机求值（用于区分运行期过渡与未求值初始化状态）。 */
	bool HasEvaluatedCameraPose() const { return bHasEvaluatedCameraPose; }

	/** 返回上一帧求值完成的相机世界位置。 */
	FVector GetLastEvaluatedCameraLocation() const { return LastEvaluatedCameraLocation; }

	/** 启动一组平滑参数覆写，返回可用于提前停止的句柄。 */
	UE_API int32 StartParameterOverrides(const TArray<FCameraParameterOverrideEntry>& Entries);

	/** 停止指定句柄对应的平滑参数覆写。 */
	UE_API void StopParameterOverrides(int32 OverrideHandle, bool bImmediately = false);

	/** 启动一条托管镜头动作（支持 UAimAtActorCameraAction 等动作模板）。 */
	UE_API FCameraActionInstanceID StartManagedCameraAction(const UCameraAction* ActionTemplate, AActor* TargetActor = nullptr);

	/** 停止指定编号的托管镜头动作。 */
	UE_API bool StopManagedCameraAction(FCameraActionInstanceID ActionID);

	/** 在当前活跃托管相机上下文中启动 Global 修饰器 Rig（无活跃上下文时回退到 NullContext）。 */
	UE_API FCameraRigInstanceID StartManagedGlobalModifierRig(const UCameraRigAsset* CameraRig, int32 OrderKey = 0);

	/** 在当前活跃托管相机上下文中启动 Visual 修饰器 Rig（无活跃上下文时回退到 NullContext）。 */
	UE_API FCameraRigInstanceID StartManagedVisualModifierRig(const UCameraRigAsset* CameraRig, int32 OrderKey = 0);

	/** 当前解析出的 ViewTarget Pawn 发生变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FOnResolvedViewTargetChanged OnViewTargetPawnChanged;

	/** 观战观察模式发生变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FOnSpectatorViewModeChanged OnSpectatorViewModeChanged;

	//~Begin APlayerCameraManager Interface
	UE_API virtual void InitializeFor(APlayerController* PlayerController) override;
	UE_API virtual void SetViewTarget(AActor* NewViewTarget, FViewTargetTransitionParams TransitionParams = FViewTargetTransitionParams()) override;
	//~End APlayerCameraManager Interface

protected:
	//~Begin APlayerCameraManager Interface
	UE_API virtual void DoUpdateCamera(float DeltaTime) override;
	//~End APlayerCameraManager Interface

	//~Begin AActor Interface
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

	/** 观战自由环绕模式的最小俯仰角。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Camera|Spectate")
	float OrbitPitchMin = -80.0f;

	/** 观战自由环绕模式的最大俯仰角。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Camera|Spectate")
	float OrbitPitchMax = 80.0f;

	/** 观战自由环绕模式的最小距离。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Camera|Spectate", meta = (ClampMin = "50.0"))
	float OrbitMinDistance = 120.0f;

	/** 观战自由环绕模式的最大距离。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Camera|Spectate", meta = (ClampMin = "100.0"))
	float OrbitMaxDistance = 900.0f;

	/** 观战自由环绕模式的默认距离。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Camera|Spectate", meta = (ClampMin = "50.0"))
	float DefaultOrbitDistance = 380.0f;

private:
	struct FActiveParameterOverride
	{
		enum class EBlendState : uint8
		{
			BlendIn,
			Full,
			BlendOut
		};

		int32 Handle = INDEX_NONE;
		FCameraParameterOverrideEntry Config;
		EBlendState State = EBlendState::BlendIn;
		float ElapsedTime = 0.0f;
		float BlendOutStartWeight = 1.0f;

		float ComputeWeight() const;
	};

	struct FManagedAimAction
	{
		uint32 ActionId = 0;
		TWeakObjectPtr<AActor> TargetActor;
		FName TargetSocketName;
		FName TargetBoneName;
		float LockOnAngleTolerance = 0.5f;
		float TimeOut = 0.0f;
		float ElapsedTime = 0.0f;
		float InterpSpeed = 10.0f;
		bool bKeepLock = false;
	};

	// 从 PlayerState 解析当前有效 Pawn（兼顾服务端与远端客户端）
	static APawn* ResolvePawnForPlayerState(const APlayerState* InPlayerState);

	// 监测并同步被追踪 PlayerState 的最新 Pawn 或自由观战 SpectatorPawn
	void SyncTrackedViewTargetPawn();

	// 激活目标 Actor 上托管的 GameplayCameraComponent；若目标无托管组件返回 false
	bool TryActivateManagedCameraForActor(AActor* TargetActor, const FViewTargetTransitionParams& TransitionParams);

	// 摘除此前由本管理器激活的托管相机组件
	void DeactivateActiveManagedCamera(bool bDeactivateAllRigs = false);

	// 处理解析目标 Pawn 变更：刷新旧/新 Pawn 视觉并广播委托
	void NotifyResolvedViewTargetPawnChanged(APawn* OldPawn, APawn* NewPawn);

	// 刷新单个 Pawn 上的 UCameraStateComponent 表现
	void RefreshPawnCameraState(APawn* Pawn) const;

	// 推进并向当前活跃求值上下文的 VariableTable 应用平滑参数覆写
	void UpdateAndApplyParameterOverrides(float DeltaTime);

	// 推进托管镜头动作（如 AimAtActor）
	void UpdateManagedCameraActions(float DeltaTime);

	// 使用公开序列化接口构造与读取 FCameraActionInstanceID
	static FCameraActionInstanceID MakeActionInstanceID(uint32 RawId);
	static uint32 ExtractActionInstanceID(FCameraActionInstanceID InstanceID);

	// 优先把修饰器绑定到已拥有有效 InitialResult 的托管相机上下文，避免 NullContext 首帧命中 warning
	FCameraRigInstanceID StartManagedModifierRigOnLayer(const UCameraRigAsset* CameraRig, ECameraRigLayer Layer, int32 OrderKey);

	UPROPERTY(Transient)
	TWeakObjectPtr<APlayerState> TrackedViewTargetPlayerState;

	UPROPERTY(Transient)
	TWeakObjectPtr<APawn> ResolvedViewTargetPawn;

	UPROPERTY(Transient)
	TWeakObjectPtr<UGameplayCameraComponentBase> ActiveManagedCameraComponent;

	ESpectatorViewMode SpectatorViewMode = ESpectatorViewMode::MirrorTarget;
	FRotator SpectatorOrbitRotation = FRotator::ZeroRotator;
	float SpectatorOrbitDistance = 380.0f;

	bool bHasEvaluatedCameraPose = false;
	FVector LastEvaluatedCameraLocation = FVector::ZeroVector;

	TArray<FActiveParameterOverride> ActiveParameterOverrides;
	int32 NextParameterOverrideHandle = 1;

	TArray<FManagedAimAction> ActiveManagedActions;
	uint32 NextManagedActionId = 1;
};

#undef UE_API
