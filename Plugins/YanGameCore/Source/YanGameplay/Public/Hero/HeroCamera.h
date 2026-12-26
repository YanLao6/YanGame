#pragma once

#include "Core/CameraDirector.h"
#include "Core/CameraNode.h"
#include "Directors/BlueprintCameraDirector.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Nodes/Input/Input2DCameraNode.h"
#include "Nodes/Utility/BlueprintCameraNode.h"
#include "HeroCamera.generated.h"

#define UE_API YANGAMEPLAY_API

class UCameraCatalogDataAsset;
class UCameraRigAsset;
class UCameraRigProxyAsset;
class UCameraVariableAsset;

/**
 * 主角色相机导演。
 *
 * 从 UCameraStateComponent 读取运镜与视角状态，按优先级仲裁 Main 层激活 Rig：
 * 高优先级 Main Shot > 观战 OrbitTarget 覆盖（SpectatorOrbitRig） > 基础 1P/3P Rig，
 * 并支持通过 CameraRigProxyRedirectTable 按英雄差异化重定向具体 Rig 资产。
 */
UCLASS(MinimalAPI, EditInlineNew, BlueprintType)
class UHeroCameraDirector : public UCameraDirector
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> FirstPersonRig;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> ThirdPersonRig;

	/** 观战者切入 OrbitTarget 模式时使用的环绕 Rig；留空时回退至 ThirdPersonRig。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> SpectatorOrbitRig;

	/** 可选第一人称代理资产，配合 CameraRigProxyRedirectTable 支持按英雄替换 Rig。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigProxyAsset> FirstPersonRigProxy;

	/** 可选第三人称代理资产，配合 CameraRigProxyRedirectTable 支持按英雄替换 Rig。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigProxyAsset> ThirdPersonRigProxy;

	/** 可选目录资产覆盖；未指定时优先读取角色 UCameraStateComponent 上的目录资产。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraCatalogDataAsset> CameraCatalog;

	/** 是否启用 CameraRigProxyRedirectTable 重定向。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bAllowProxyRedirect = true;

protected:
	//~Begin UCameraDirector Interface
	UE_API virtual FCameraDirectorEvaluatorPtr OnBuildEvaluator(FCameraDirectorEvaluatorBuilder& Builder) const override;
	UE_API virtual void OnGatherRigUsageInfo(FCameraDirectorRigUsageInfo& UsageInfo) const override;
	//~End UCameraDirector Interface
};

/**
 * 联机视角旋转解析节点。
 *
 * 继承自 UInput2DCameraNode，既可直接作为 UBoomArmCameraNode 的 InputSlot 提供 Yaw/Pitch，
 * 也可串联在 1P/3P Rig 节点树中直接写入 CameraPose 旋转与内置 YawPitch 变量：
 * - OrbitTarget 观战模式下读取本地观战环绕旋转；
 * - 本地拥有端直接读取 ControlRotation（零延迟）；
 * - 观战他人或远端代理读取 AYanPlayerState::ReplicatedViewRotation 并做平滑角速度插值。
 */
UCLASS(MinimalAPI, BlueprintType, meta = (CameraNodeCategories = "Input,Transform"))
class UResolvedViewRotationCameraNode : public UInput2DCameraNode
{
	GENERATED_BODY()

public:
	/** 观战端读取 ReplicatedViewRotation 时的角速度插值速率（<=0 表示不插值）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float SpectatorRotationInterpSpeed = 16.0f;

	/** 俯仰角下限（度）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera", meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float PitchMin = -85.0f;

	/** 俯仰角上限（度）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera", meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float PitchMax = 85.0f;

	/** 是否直接将解析后的旋转写入 CameraPose（作为 BoomArm InputSlot 使用时可关闭以避免重复应用）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bApplyToCameraPose = true;

protected:
	//~Begin UCameraNode Interface
	UE_API virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/**
 * 资产侧标量变量平滑插值节点。
 *
 * 读取 InputVariable（支持 Double / Float），按 InterpSpeed 平滑后写入 OutputVariable，
 * 供策划在 Rig 节点图中独立调节 ADS、蹲伏或倾角的平滑速度。
 */
UCLASS(MinimalAPI, BlueprintType, meta = (CameraNodeCategories = "Utility"))
class UInterpolateCameraVariableNode : public UCameraNode
{
	GENERATED_BODY()

public:
	/** 输入目标变量（支持 UDoubleCameraVariable 或 UFloatCameraVariable）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> InputVariable;

	/** 输出平滑后的变量（支持 UDoubleCameraVariable 或 UFloatCameraVariable）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> OutputVariable;

	/** 插值速率（<=0 表示立即跟随）。 */
	UPROPERTY(EditAnywhere, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float InterpSpeed = 10.0f;

protected:
	//~Begin UCameraNode Interface
	UE_API virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/** 把视场角、ADS 缩放、画幅约束和可选近裁剪面写入 Rig 的 CameraPose。 */
UCLASS(MinimalAPI, BlueprintType, meta = (CameraNodeCategories = "Common"))
class UHeroLensCameraNode : public UCameraNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float FieldOfView = 90.0f;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bApplyADSFieldOfView = true;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bConstrainAspectRatio = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float NearClippingPlane = -1.0f;

protected:
	//~Begin UCameraNode Interface
	UE_API virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/** 通过 IPerspectiveVisualTarget 读取第一人称骨骼眼位；插槽缺失时按骨骼原点与姿态偏移退化。 */
UCLASS(MinimalAPI, BlueprintType, meta = (CameraNodeCategories = "Transform"))
class UFirstPersonHeadCameraNode : public UCameraNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FName HeadSocketName = TEXT("head");

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FVector EyeOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bInheritHeadRotation = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FRotator HeadRotationCorrection = FRotator::ZeroRotator;

protected:
	//~Begin UCameraNode Interface
	UE_API virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/**
 * 导演定向特写机位节点（Main 层独占运镜专用）。
 *
 * 完全覆盖玩家鼠标/控制器输入旋转，依据活跃 Main Shot 的 AnchorActor（默认镜头所属角色）、
 * FocusTarget 与 ScalarParam（侧向镜像符号）在锚点水平坐标系中计算定向机位与 LookAt 朝向，
 * 并内置防穿墙球体扫掠，适用于双人交互特写、终结演出与定格运镜。
 */
UCLASS(MinimalAPI, BlueprintType, meta = (CameraNodeCategories = "Transform"))
class UDirectedShotCameraNode : public UCameraNode
{
	GENERATED_BODY()

public:
	/** 解析定向特写锚点世界位置（优先读取 AnchorSocketName 对应第三人称骨骼/插槽，缺省或缺失时回退至 ActorLocation）。 */
	static UE_API FVector ResolveAnchorLocation(const AActor* AnchorActor, FName AnchorSocketName);

	/** 依据锚点位置、水平朝向、目标点与侧向符号计算无碰撞时的定向机位位置与朝向。 */
	static UE_API void ComputeDirectedPose(
		const FVector& AnchorLocation,
		const FVector& AnchorForward,
		const FVector* OptionalFocusLocation,
		float          ShotScalarParam,
		const FVector& InLocalCameraOffset,
		const FVector& InLookAtOffset,
		float          InTargetBlendAlpha,
		float          InDutchRollDegrees,
		bool           bInMirrorLateralByShotScalar,
		FVector&       OutCameraLocation,
		FRotator&      OutCameraRotation,
		FVector&       OutLookAtPoint);

	/** 相机相对锚点水平基（X=前、Y=右、Z=上）的局部机位偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FVector LocalCameraOffset = FVector(155.0, -85.0, 18.0);

	/** 观察目标点相对锚点水平基的局部偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FVector LookAtOffset = FVector(0.0, 0.0, 42.0);

	/** 观察目标在 AnchorActor 与 FocusTarget 之间的混合比例（0=仅锚点，1=仅聚焦目标）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetBlendAlpha = 0.30f;

	/** 戏剧化倾角（Roll，度）；开启侧向镜像时随 ScalarParam 同步翻转。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "-45.0", ClampMax = "45.0"))
	float DutchRollDegrees = -8.0f;

	/** 是否根据活跃 Main Shot 的 ScalarParam 正负号自动镜像侧向 Y 偏移与 Roll 倾角。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bMirrorLateralByShotScalar = true;

	/** 防穿墙球体扫掠半径（cm，<=0 关闭碰撞推挤）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float CollisionProbeRadius = 12.0f;

	/** 防穿墙扫掠起点相对锚点的局部偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FVector SafeAnchorOffset = FVector(0.0, 0.0, 55.0);

	/** 激活后机位位置跟随平滑速度（<=0 表示完全锁紧锚点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float LocationInterpSpeed = 0.0f;

	/** 激活后机位朝向跟随平滑速度（<=0 表示实时锁定目标）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float RotationInterpSpeed = 0.0f;

	/** 可选锚点骨骼或插槽名（如 head）；非空时锁定该骨骼位置并保持角色水平前向，留空时以 ActorLocation 为锚点。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FName AnchorSocketName = NAME_None;

	/** 可选近裁剪面覆写（cm，<=0 沿用全局默认；极近特写可设为 2~3cm 防前景手印裁切）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	float NearClippingPlane = -1.0f;

protected:
	//~Begin UCameraNode Interface
	UE_API virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/** 保持已有相机资产的 Blueprint 求值器类型及序列化字段。 */
UCLASS(MinimalAPI, Blueprintable)
class UCompatibleHeroCameraDirector : public UBlueprintCameraDirectorEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> FirstPersonRig;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> ThirdPersonRig;

	UE_API virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	UE_API virtual UWorld* GetWorld() const override;
};

UCLASS(MinimalAPI, Blueprintable, EditInlineNew)
class UCompatibleHeroLensNode : public UBlueprintCameraNodeEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float FieldOfView = 90.0f;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bApplyADSFieldOfView = true;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bConstrainAspectRatio = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float NearClippingPlane = -1.0f;

	UE_API virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	UE_API virtual UWorld* GetWorld() const override;
};

UCLASS(MinimalAPI, Blueprintable, EditInlineNew)
class UCompatibleFirstPersonHeadNode : public UBlueprintCameraNodeEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FName HeadSocketName = TEXT("head");

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FVector EyeOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bInheritHeadRotation = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FRotator HeadRotationCorrection = FRotator::ZeroRotator;

	UE_API virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	UE_API virtual UWorld* GetWorld() const override;
};

#undef UE_API
