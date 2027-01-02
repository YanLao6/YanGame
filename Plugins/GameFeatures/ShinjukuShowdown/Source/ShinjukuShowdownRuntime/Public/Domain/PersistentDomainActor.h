#pragma once

#include "Camera/CameraModifier.h"
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Templates/UniquePtr.h"
#include "PersistentDomainActor.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UDomainShadowFilterCameraModifier;
class ULevelStreamingDynamic;
class ULevelInstanceDefinition;
class UMaterialInterface;
class UPersistentDomainCameraBlackoutModifier;
class USceneComponent;
class USphereComponent;
class UWorld;

/**
 * 联机常驻领域展开协调器（外观小黑球 + 内部大世界双关卡无缝进出）。
 *
 * 放置于主关卡中，服务端与客户端在 BeginPlay 同步预流送外景（无碰撞常驻黑球）与内景（高空独立领域世界），
 * 任意多名玩家跨过外球表面时保持朝向与速度丝滑映射至内景边缘，走出内景边界时按高度截面反算外球表面平滑返回，
 * 并在本地按观察目标所处空间零延迟执行 CameraCut、双世界光照/大气隔离与短促穿膜滤镜。
 */
UCLASS(MinimalAPI, Blueprintable)
class APersistentDomainActor : public AActor
{
	GENERATED_BODY()

public:
	UE_API APersistentDomainActor();
	UE_API virtual ~APersistentDomainActor() override;

	/** 计算给定高度相对球心偏移处，外球球面的水平截面半径（cm）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API float ComputeExteriorSphereSliceRadius(float SphereRadiusCm, float SphereCenterLocalZ, float PointLocalZ);

	/** 判断处于主世界的点是否已跨入外部黑球 3D 触发球内。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API bool ShouldEnterFromExterior(
		const FVector& PawnLocation,
		const FVector& ExteriorSphereCenter,
		float          ExteriorSphereRadiusCm,
		float          ExteriorTriggerInsetCm);

	/** 判断处于内景世界的点是否已越过内景水平退出边界。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API bool ShouldExitFromInterior(
		const FVector& PawnLocation,
		const FVector& InteriorGroundOrigin,
		float          InteriorExitRadiusCm);

	/** 由外部黑球跨入点映射至内景边缘内侧的目标位姿（保持水平方位、相对地面高度与水平朝向）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API FTransform ComputeExteriorToInteriorTransform(
		const FTransform& PawnTransform,
		const FVector&    ExteriorGroundOrigin,
		const FVector&    ExteriorSphereCenter,
		const FVector&    InteriorGroundOrigin,
		float             InteriorExitRadiusCm,
		float             InteriorEntryInsetCm,
		float             CapsuleHalfHeightCm = 88.0f,
		float             MaxVerticalOffsetCm = 2500.0f);

	/** 由内景退出点按当前高度截面映射回外部黑球外表面的目标位姿（保持水平方位、相对地面高度与水平朝向）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API FTransform ComputeInteriorToExteriorTransform(
		const FTransform& PawnTransform,
		const FVector&    ExteriorGroundOrigin,
		const FVector&    ExteriorSphereCenter,
		float             ExteriorSphereRadiusCm,
		float             ExteriorExitOffsetCm,
		const FVector&    InteriorGroundOrigin,
		float             CapsuleHalfHeightCm = 88.0f,
		float             MaxVerticalOffsetCm = 2500.0f);

	/** 判断指定 Pawn 当前是否处于本常驻领域内部空间。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UE_API bool ContainsOccupant(const AActor* Actor) const;

	/** 返回当前处于本常驻领域内部空间的 Pawn 数量。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	int32 GetOccupantCount() const { return InteriorOccupants.Num(); }

	/** 返回外景黑球 3D 球心的世界坐标。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UE_API FVector GetExteriorSphereCenter() const;

	/** 返回内景地面基准中心的世界坐标。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UE_API FVector GetInteriorGroundOrigin() const;

	/** 判断给定渲染相机世界坐标是否位于外部黑球纯黑遮罩范围内（含近裁面缓冲）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UE_API bool ShouldBlackoutCameraAtLocation(const FVector& CameraLocation) const;

	/** 跨全部常驻领域实例查询两个 Actor 是否位于同一空间（同在主世界或同在同一个常驻领域内）。 */
	static UE_API bool AreActorsInSameDomainSpace(UWorld* World, const AActor* Source, const AActor* Target);

	/** 双关卡定义（外景黑球 + 内景无量空处），由编辑器资产配置，代码无硬编码路径。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	TObjectPtr<ULevelInstanceDefinition> LevelDefinition;

	/** 外部黑球球心相对本 Actor 地面原点的局部偏移（cm，适配 L_DomainExterior_Gojo 默认 (0,0,750)）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	FVector ExteriorSphereLocalOffset = FVector(0.0, 0.0, 750.0);

	/** 外部黑球真实球体半径（cm，适配 L_DomainExterior_Gojo 默认 1200cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "100.0", ForceUnits = cm))
	float ExteriorSphereRadiusCm = 1200.0f;

	/** 外球穿入触发相对球面的向内缩进量（cm），避免尚未触球提前传送。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "0.0", ForceUnits = cm))
	float ExteriorTriggerInsetCm = 30.0f;

	/** 退出回主世界时相对外球表面的向外安全余量（cm），配合冷却形成迟滞带防震荡。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "50.0", ForceUnits = cm))
	float ExteriorExitOffsetCm = 160.0f;

	/** 内景关卡相对本 Actor 的世界偏移（cm），默认高空 1000m 实现物理与视觉完全隔离。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	FVector InteriorWorldOffset = FVector(0.0, 0.0, 100000.0);

	/** 内景水平退出触发半径（cm），须小于内景外圈空气墙内缘（8900cm）以实现无撞墙丝滑退出。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "500.0", ForceUnits = cm))
	float InteriorExitRadiusCm = 8000.0f;

	/** 进入内景时相对退出边界的向内安全缩进量（cm），防止入场瞬间反向触发退出。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "100.0", ForceUnits = cm))
	float InteriorEntryInsetCm = 450.0f;

	/** 判定本地观察目标处于内景光照/渲染覆盖域内的 3D 半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "1000.0", ForceUnits = cm))
	float InteriorAtmosphereRadiusCm = 45000.0f;

	/** 进出映射允许保留的最大相对地面高度差（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "200.0", ForceUnits = cm))
	float MaxRelativeHeightCm = 2500.0f;

	/** 单个 Pawn 完成一次跨界传送后的最小冷却时长（s），防止贴边微抖反复横跳。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "0.05", ForceUnits = s))
	float TransitionCooldownSeconds = 0.35f;

	/** 是否对 ChaosMover 启用同步物理帧延迟调度，使客户端与服务器同帧传送零回滚。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	bool bScheduleTeleportForSync = true;

	/** 是否在 Pawn 处于内景期间临时提升 bAlwaysRelevant，保证新进入玩家首帧即见内部他人。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	bool bKeepOccupantsAlwaysRelevant = true;

	/** 相机伸入外部黑球内部（含近裁面缓冲）时是否将画面压为绝对纯黑（RGB 0,0,0）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation")
	bool bBlackoutCameraInsideExteriorSphere = true;

	/** 外部黑球纯黑遮罩相对球面的近裁面外扩余量（cm），避免镜头贴壳切出地板或角色缝隙。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.0", ForceUnits = cm))
	float CameraBlackoutMarginCm = 24.0f;

	/** 穿入/穿出时是否在本地触发短促黑色结界膜滤镜（默认关闭，保持纯洁无缝切场零闪烁）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation")
	bool bEnableTransitionPulse = false;

	/** 跨界短促穿膜滤镜材质（可绑定 MI_PP_Domain_GojoShadowFilter，留空则退化为轻量暗角）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation")
	TObjectPtr<UMaterialInterface> TransitionFilterMaterial;

	/** 穿膜滤镜淡入时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.01", ForceUnits = s))
	float TransitionPulseFadeIn = 0.05f;

	/** 穿膜滤镜保持总时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.02", ForceUnits = s))
	float TransitionPulseHold = 0.09f;

	/** 穿膜滤镜淡出时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.01", ForceUnits = s))
	float TransitionPulseFadeOut = 0.22f;

	/** 穿膜滤镜阴影压暗峰值 [0, 1]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TransitionPulseShadowIntensity = 0.72f;

	/** 穿膜滤镜暗角峰值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain|Presentation", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float TransitionPulseVignetteIntensity = 1.25f;

	//~Begin AActor Interface
	UE_API virtual void OnConstruction(const FTransform& Transform) override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void Tick(float DeltaTime) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

protected:
	UFUNCTION()
	UE_API void OnRep_InteriorOccupants();

	UFUNCTION()
	UE_API void HandleStreamedLevelShown();

private:
	friend class FPersistentDomainEnterExitTest;
	friend class FPersistentDomainIsolationLightingTest;

	struct FCachedVisibilityState
	{
		TWeakObjectPtr<USceneComponent> Component;
		bool                            bOriginalVisible = true;
	};

	class FPreCameraPresentationTicker;

	// 启动常驻外景与内景流送加载
	void StartPersistentLevelStreaming();

	// 幂等检查外景与内景流送可见状态并应用无碰撞覆写与灯光缓存
	void RefreshStreamedLevelsState();

	// 将流送出的外景黑球强制置为 Active 常驻展开状态并关闭碰撞（保留原资产不改）
	void ApplyExteriorNoCollisionOverride();

	// 从已流送内景中提取基准中心并缓存内景灯光组件
	void CacheInteriorLevelState();

	// 收集主世界全局光照、天空大气与高度雾组件，供本地双世界隔离切换
	void CacheMainWorldEnvironmentComponents();

	// 服务端轮询存活 Pawn 并执行进出判定与丝滑传送
	void TickServerTransitions(double Now);

	// 为单个 Pawn 执行保留动量的联机传送（优先 ChaosMover Authority Teleport）
	bool ExecuteSmoothTeleport(APawn* Pawn, const FTransform& Destination) const;

	// 对退出回主世界的落点做防穿墙扫掠与贴地修正，忽略外景黑球避免阻挡
	FTransform ResolveSafeExteriorExitTransform(APawn* Pawn, const FTransform& DesiredTransform) const;

	// 登记或移出领域内玩家并同步维护其临时相关性开关
	void AddOccupant(APawn* Pawn);
	void RemoveOccupant(APawn* Pawn);
	void RestoreAllOccupantRelevancy();

	// 本地按观察目标所在空间执行 CameraCut、光照隔离与短促穿膜滤镜
	void TickLocalPresentation();

	// 仅在本地渲染端切换主世界与内景的全局灯光/大气/雾可见性
	void ApplyLocalLightingIsolation(bool bInInterior);

	// 还原缓存的全部主世界与内景环境组件原始可见性
	void RestoreLocalLightingVisibility();

	// 通知本地相机管理器与托管相机组件本帧跳切，防止跨千米插值飞跃
	void TriggerLocalCameraCut(AActor* ViewTargetActor) const;

	// 在本地相机管理器上播放短促黑色结界穿膜过渡脉冲
	void TriggerLocalTransitionPulse();

	// 清理本地挂接的黑膜过渡修饰器
	void CleanupLocalTransitionModifier();

	// 确保本地相机管理器已挂载黑球纯黑遮罩修饰器，并在 EndPlay 时回收
	void EnsureLocalCameraBlackoutModifier();
	void CleanupLocalCameraBlackoutModifier();

	// 收集外景黑球关卡内需要被防穿墙扫掠忽略的 Actor
	void GatherExteriorIgnoredActors(TArray<const AActor*>& OutIgnoredActors) const;

	// 返回本 Actor 对应的本地观察目标（优先 AGameplayCameraManager 解析目标）
	AActor* ResolveLocalViewTargetActor() const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Domain", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USceneComponent> RootScene;

	/** 编辑器下用于直观标示外部黑球 3D 尺寸的参考球体（无碰撞，游戏内隐藏）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Domain", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USphereComponent> EditorPreviewSphere;

	/** 当前处于本常驻领域内景中的 Pawn 列表（服务端权威维护并复制）。 */
	UPROPERTY(ReplicatedUsing = OnRep_InteriorOccupants)
	TArray<TObjectPtr<APawn>> InteriorOccupants;

	UPROPERTY(Transient)
	TObjectPtr<ULevelStreamingDynamic> ExteriorStreamingLevel;

	UPROPERTY(Transient)
	TObjectPtr<ULevelStreamingDynamic> InteriorStreamingLevel;

	TWeakObjectPtr<UDomainShadowFilterCameraModifier> LocalTransitionModifier;
	TWeakObjectPtr<UPersistentDomainCameraBlackoutModifier> LocalCameraBlackoutModifier;

	TMap<TWeakObjectPtr<APawn>, double> TransitionCooldownDeadlines;
	TMap<TWeakObjectPtr<APawn>, bool>   OriginalAlwaysRelevantMap;

	TArray<FCachedVisibilityState> MainWorldEnvironmentComponents;
	TArray<FCachedVisibilityState> InteriorLightComponents;
	TUniquePtr<FPreCameraPresentationTicker> PreCameraPresentationTicker;

	FVector CachedInteriorGroundOrigin = FVector::ZeroVector;
	bool    bHasCachedInteriorOrigin   = false;
	bool    bExteriorOverrideApplied   = false;
	bool    bInteriorStateCached       = false;
	bool    bMainWorldEnvCached        = false;
	bool    bHasInitializedLocalView   = false;
	bool    bLocalViewInInterior       = false;

	/** 仅自动化测试使用：允许在无真实磁盘子关卡流送的纯内存 UWorld 中运行状态机。 */
	bool bAllowTransitionsWithoutStreamedLevels = false;
};

/**
 * 外部黑球纯黑视野修饰器：在 ApplyCameraModifiers 阶段基于本帧最终渲染相机位置实时检测，
 * 当相机探入外部黑球（含近裁面缓冲）时当帧输出绝对纯黑（RGB 0,0,0），转出或进入内景当帧立即解除。
 */
UCLASS(MinimalAPI)
class UPersistentDomainCameraBlackoutModifier : public UCameraModifier
{
	GENERATED_BODY()

public:
	using Super::ModifyCamera;

	UE_API explicit UPersistentDomainCameraBlackoutModifier(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 返回当前帧是否处于外部黑球纯黑遮罩激活态。 */
	bool IsBlackoutActive() const { return bBlackoutActive; }

	/** 主动解除当前由本修饰器持有的纯黑遮罩状态（组件销毁或离开世界时调用）。 */
	UE_API void ClearBlackout();

protected:
	//~Begin UCameraModifier Interface
	UE_API virtual void ModifyCamera(float DeltaTime, FVector ViewLocation, FRotator ViewRotation, float FOV, FVector& NewViewLocation, FRotator& NewViewRotation, float& NewFOV) override;
	UE_API virtual void ModifyPostProcess(float DeltaTime, float& PostProcessBlendWeight, FPostProcessSettings& PostProcessSettings) override;
	//~End UCameraModifier Interface

private:
	bool bBlackoutActive = false;
};

#undef UE_API
