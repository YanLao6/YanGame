#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "Components/PawnComponent.h"
#include "Core/CameraRigInstanceID.h"
#include "Core/CameraShakeInstanceID.h"
#include "Equipment/EquipmentPerspectiveProvider.h"
#include "Services/CameraActionInstanceID.h"
#include "CameraStateComponent.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;
class AYanPlayerState;
class UAbilitySystemComponent;
class UCameraCatalogDataAsset;
class UCharacterMoverComponent;
class UGameplayCameraComponentBase;
class UMoverComponent;
enum class EStanceMode : uint8;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnPerspectiveChanged, ECameraPerspective, EffectivePerspective, ECameraPerspective, LocalViewingPerspective);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCameraShotChanged, FGameplayTag, ActiveMainShotTag);

/**
 * 角色镜头与运镜意图的唯一真相源组件。
 *
 * 1. 仲裁玩家偏好视角（跨重生同步自 AYanPlayerState）、视角覆写栈、活跃运镜强制策略与 GAS 锁定标签，得到 EffectivePerspective；
 * 2. 通过 FFastArraySerializer 复制活跃运镜条目（ShotTag / Layer / Priority / FocusTarget / StartServerTime / ScalarParam）；
 * 3. 每帧向 UGameplayCameraComponent 的 InitialResult VariableTable 写入双精度玩法变量，并驱动 Global/Visual 修饰器、参数覆写、Action 与震屏；
 * 4. 桥接 Mover 的移动模式与姿态变化，自动映射 Global 修饰器 Rig；
 * 5. 基于 AGameplayCameraManager::IsPawnLocallyViewed 统一刷新 1P/3P 网格、CharacterParts 与装备渲染状态。
 */
UCLASS(MinimalAPI, Blueprintable, ClassGroup = (Camera), meta = (BlueprintSpawnableComponent))
class UCameraStateComponent : public UPawnComponent, public IEquipmentPerspectiveProvider
{
	GENERATED_BODY()

public:
	UE_API explicit UCameraStateComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 在指定 Actor 上查找 UCameraStateComponent；不存在时返回空指针。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera", meta = (DefaultToSelf = "Actor"))
	static UE_API UCameraStateComponent* FindCameraStateComponent(const AActor* Actor);

	/** 设置玩家偏好视角；本地控制端立即预测，并通过 Server RPC 同步权威端与 PlayerState。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetPreferredPerspective(ECameraPerspective NewPerspective);

	/** 在第一人称与第三人称偏好之间切换。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void TogglePreferredPerspective();

	/** 返回玩家偏好视角（未受临时运镜或观战环绕覆盖前的原始偏好）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	ECameraPerspective GetPreferredPerspective() const { return PreferredPerspective; }

	/** 返回经覆写栈、运镜策略与锁定标签仲裁后的有效视角。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	ECameraPerspective GetEffectivePerspective() const { return EffectivePerspective; }

	/** 返回当前本地观察视角；当本地观战端处于 OrbitTarget 模式观看本角色时强制返回第三人称。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API ECameraPerspective GetLocalViewingPerspective() const;

	/** 压入一条运镜或全局修饰器请求，返回用于配对回收的句柄。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraShotHandle PushCameraShot(const FCameraShotRequest& Request);

	/** 回收由 PushCameraShot 压入的运镜或修饰器请求。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void PopCameraShot(FCameraShotHandle Handle);

	/** 压入一条显式视角覆写（如技能、载具或模式强制指定 1P/3P）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraShotHandle PushPerspectiveOverride(ECameraPerspective Perspective, int32 Priority, const UObject* Source = nullptr);

	/** 回收由 PushPerspectiveOverride 压入的视角覆写。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void PopPerspectiveOverride(FCameraShotHandle Handle);

	/** 按目录标签启动一条 CameraAction（如 AimAtActor / AimAtKiller）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraActionInstanceID PlayCameraActionByTag(FGameplayTag ActionTag, AActor* TargetActor = nullptr);

	/** 停止由 PlayCameraActionByTag 启动的动作。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API bool StopCameraAction(FCameraActionInstanceID ActionID);

	/** 按目录标签触发震屏；内部按 IsPawnLocallyViewed 过滤，仅玩家本人及观战该角色的客户端生效。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraShakeInstanceID PlayCameraShakeByTag(FGameplayTag ShakeTag, float Scale = 1.0f, ECameraShakePlaySpace PlaySpace = ECameraShakePlaySpace::CameraLocal);

	/** 按目录预设标签压入一组平滑参数覆写。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraShotHandle PushParameterOverridePreset(FGameplayTag PresetTag);

	/** 压入自定义平滑参数覆写数组。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API FCameraShotHandle PushParameterOverrides(const TArray<FCameraParameterOverrideEntry>& Overrides);

	/** 停止并回收由 PushParameterOverridePreset / PushParameterOverrides 压入的参数覆写。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void PopParameterOverride(FCameraShotHandle Handle, bool bImmediately = false);

	/** 设置开镜瞄准意图，同步 ADS 修饰器、武器散布标签与瞄准权重目标。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|ADS")
	UE_API void SetADS(bool bInADS);

	/** 当前是否处于开镜瞄准意图。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera|ADS")
	bool IsADS() const { return bIsAimingDownSights; }

	/** 返回平滑后的瞄准权重（0~1）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera|ADS")
	float GetADSAlpha() const { return SmoothedADSAlpha; }

	/** 返回平滑后的蹲伏/滑铲姿态高度偏移（Z）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	float GetStanceCameraOffsetZ() const { return SmoothedCrouchOffsetZ; }

	/** 返回当前水平速度归一化比例（0~1+）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	float GetSpeedRatio() const { return CurrentSpeedRatio; }

	/** 返回贴墙滑行侧向符号（-1 左墙 / 0 无 / +1 右墙）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	float GetWallGrindSide() const { return CurrentWallGrindSide; }

	/** 获取当前最高优先级的 Main 层活跃运镜条目；无主层运镜时返回 false。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API bool GetActiveMainShot(FCameraShotEntry& OutEntry) const;

	/** 返回当前活跃主层运镜标签；无主层运镜时返回空 Tag。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API FGameplayTag GetActiveMainShotTag() const;

	/** 返回组件关联的镜头目录资产。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	const UCameraCatalogDataAsset* GetCameraCatalog() const { return CameraCatalog; }

	/** 运行时替换镜头目录资产。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetCameraCatalog(UCameraCatalogDataAsset* InCatalog);

	/** 幂等刷新本角色的 1P/3P 骨骼显隐、CharacterParts 与装备视觉。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void RefreshPerspectiveVisuals();

	/** 根据本地观察状态同步当前活跃的 Global / Visual 修饰器 Rig。 */
	UE_API void SyncActiveModifierRigs();

	/** 从关联 PlayerState 同步偏好视角并挂接变更委托。 */
	UE_API void SyncFromPlayerState();

	/** FastArray 复制回调入口，重新仲裁有效视角、修饰器并广播变化。 */
	UE_API void HandleReplicatedShotsChanged();

	/** 有效视角或本地观察视角变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FOnPerspectiveChanged OnPerspectiveChanged;

	/** 活跃主层运镜标签变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FOnCameraShotChanged OnCameraShotChanged;

	//~Begin IEquipmentPerspectiveProvider Interface
	UE_API virtual bool IsEquipmentFirstPersonViewed() const override;
	UE_API virtual float GetEquipmentAimingAlpha() const override;
	UE_API virtual USkeletalMeshComponent* GetEquipmentAttachMesh(bool bFirstPerson) const override;
	//~End IEquipmentPerspectiveProvider Interface

	//~Begin UActorComponent Interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~End UActorComponent Interface

public:
	/** 镜头目录资产（映射 Tag 到 Rig / Shake / Action / Mover 模式修饰器）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	TObjectPtr<UCameraCatalogDataAsset> CameraCatalog;

	/** 默认起始视角（无 PlayerState 或尚未覆盖时使用）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	ECameraPerspective DefaultPerspective = ECameraPerspective::ThirdPerson;

	/** 蹲伏或滑铲时的目标镜头高度偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	float CrouchCameraOffsetZ = -44.0f;

	/** 姿态高度偏移平滑速度（用于引擎变量与无节点插值回退）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float CrouchOffsetInterpSpeed = 8.0f;

	/** 开镜瞄准权重平滑速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float ADSInterpSpeed = 10.0f;

	/** 开镜瞄准默认目标 FOV（供 UHeroLensCameraNode 回退读取）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	float ADSFieldOfView = 70.0f;

	/** 用于归一化 SpeedRatio 的参考最大奔跑速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "1.0"))
	float ReferenceMaxSpeed = 800.0f;

	/** 3P 切入 1P 时，相机距离眼位小于等于该阈值才隐藏 3P 身体并显露 1P 手臂（cm）；小于等于 0 表示立即切换。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float FirstPersonVisualSwitchDistance = 55.0f;

protected:
	UFUNCTION(Server, Reliable)
	UE_API void ServerSetPreferredPerspective(ECameraPerspective NewPerspective);

	UFUNCTION(Server, Reliable)
	UE_API void ServerSetADS(bool bInADS);

private:
	struct FPerspectiveOverrideEntry
	{
		int32 HandleId = INDEX_NONE;
		ECameraPerspective Perspective = ECameraPerspective::ThirdPerson;
		int32 Priority = 0;
		TWeakObjectPtr<const UObject> SourceObject;
	};

	struct FActiveModifierInstance
	{
		int32 SourceEntryId = INDEX_NONE;
		FGameplayTag ShotTag;
		FCameraRigInstanceID RigInstanceID;
		int32 ParameterOverrideHandle = INDEX_NONE;
	};

	struct FActiveParameterHandleRecord
	{
		int32 PublicHandle = INDEX_NONE;
		int32 ManagerHandle = INDEX_NONE;
	};

	UFUNCTION()
	void OnRep_EffectivePerspective(ECameraPerspective OldEffectivePerspective);

	UFUNCTION()
	void OnRep_IsAimingDownSights();

	UFUNCTION()
	void HandlePlayerStatePreferredPerspectiveChanged(ECameraPerspective NewPerspective);

	UFUNCTION()
	void HandleMoverMovementModeChanged(const FName& PreviousMovementModeName, const FName& NewMovementModeName);

	UFUNCTION()
	void HandleMoverStanceChanged(EStanceMode OldStance, EStanceMode NewStance);

	// 绑定或解绑 Mover 与 PlayerState 委托
	void BindMoverDelegates();
	void UnbindMoverDelegates();
	void UnbindPlayerStateDelegate();

	// 仲裁有效视角、同步 GAS 标签并在变更时刷新表现与通知监听方
	void ReevaluateEffectivePerspective(bool bForceBroadcast = false);

	// 判断当前端是否负责本地仲裁 EffectivePerspective（远端 SimulatedProxy 服从权威复制值）
	bool ShouldLocallyArbitratePerspective() const;

	// 根据 GAS 视角锁、显式覆写、活跃运镜与偏好计算目标有效视角
	ECameraPerspective ComputeEffectivePerspective() const;

	// 同步 State.Perspective.* 与 EM.Weapon.SteadyAimingCamera 标签
	void SyncPerspectiveGameplayTags();
	void SyncADSGameplayTag();

	// 按当前 Mover 模式更新本地 Mover 修饰器与冲刺/贴墙修饰器
	void UpdateMoverCameraModifiers(FName CurrentMovementModeName, bool bIsSprinting, bool bIsWallGrinding);

	// 每帧采样速度、姿态、贴墙侧向并写入 GameplayCamera InitialResult 变量表
	void UpdateCameraVariables(float DeltaTime);

	// 判断在 1P 切入混合阶段当前是否已越过眼位切换阈值
	bool ShouldRenderFirstPersonMeshes(ECameraPerspective LocalViewingPerspective) const;

	// 将最终 1P/3P 显隐状态应用到网格、CharacterParts 与装备
	void ApplyVisualState(bool bRenderFirstPerson, ECameraPerspective LocalViewingPerspective);

	// 清理本组件在本地 CameraManager 上启动的全部修饰器 Rig 与参数覆写
	void StopAllLocalModifiersAndOverrides(bool bImmediately);

	// 通知活跃主运镜标签变化
	void BroadcastActiveMainShotIfChanged();

	// 聚合复制运镜条目与纯本地运镜条目
	void GatherAllActiveShots(TArray<FCameraShotEntry>& OutEntries) const;

	UPROPERTY(Transient)
	ECameraPerspective PreferredPerspective = ECameraPerspective::ThirdPerson;

	UPROPERTY(ReplicatedUsing = OnRep_EffectivePerspective)
	ECameraPerspective EffectivePerspective = ECameraPerspective::ThirdPerson;

	UPROPERTY(ReplicatedUsing = OnRep_IsAimingDownSights)
	bool bIsAimingDownSights = false;

	UPROPERTY(Replicated)
	FCameraShotArray ReplicatedShots;

	// 纯本地运镜条目（如 Mover 模式修饰器或本地预测修饰器）
	TArray<FCameraShotEntry> LocalOnlyShots;

	// 显式视角覆写栈
	TArray<FPerspectiveOverrideEntry> PerspectiveOverrides;

	// 本端当前正在运行的 Global / Visual 修饰器 Rig 映射
	TArray<FActiveModifierInstance> RunningModifiers;

	// 通过 PushParameterOverrides 注册的参数覆写句柄记录
	TArray<FActiveParameterHandleRecord> ActiveParameterHandles;

	int32 NextShotHandleId = 1;
	int32 NextLocalOnlyEntryId = -2;

	TWeakObjectPtr<AYanPlayerState> BoundPlayerState;
	TWeakObjectPtr<UMoverComponent> BoundMover;
	TWeakObjectPtr<UCharacterMoverComponent> BoundCharacterMover;
	TWeakObjectPtr<UAbilitySystemComponent> TaggedPerspectiveASC;
	TWeakObjectPtr<UAbilitySystemComponent> TaggedADSASC;

	FCameraShotHandle ActiveMoverModeModifierHandle;
	FGameplayTag ActiveMoverModeModifierTag;
	FCameraShotHandle ActiveSprintModifierHandle;
	FCameraShotHandle ActiveWallGrindModifierHandle;
	FCameraShotHandle ActiveADSModifierHandle;

	FGameplayTag LastBroadcastMainShotTag;
	ECameraPerspective LastBroadcastEffectivePerspective = ECameraPerspective::ThirdPerson;
	ECameraPerspective LastBroadcastLocalPerspective = ECameraPerspective::ThirdPerson;
	bool bHasBroadcastInitialPerspective = false;

	TOptional<bool> LastAppliedRenderFirstPerson;

	float SmoothedADSAlpha = 0.0f;
	float SmoothedCrouchOffsetZ = 0.0f;
	float TargetCrouchOffsetZ = 0.0f;
	float CurrentSpeedRatio = 0.0f;
	float CurrentWallGrindSide = 0.0f;
	bool bCrouchStance = false;
	bool bHasLocalPerspectiveSelection = false;
};

#undef UE_API
