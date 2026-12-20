#pragma once

#include "CoreMinimal.h"
#include "Core/CameraVariableSetter.h"
#include "GameplayTagContainer.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "GameplayCameraTypes.generated.h"

#define UE_API YANGAMEPLAY_API

YANGAMEPLAY_API DECLARE_LOG_CATEGORY_EXTERN(LogYanCamera, Log, All);

class AActor;
class UBooleanCameraVariable;
class UCameraRigAsset;
class UCameraRigProxyAsset;
class UCameraStateComponent;
class UCameraVariableAsset;
class UDoubleCameraVariable;
class URotator3dCameraVariable;
class UVector3dCameraVariable;

/** 角色观察视角枚举。 */
UENUM(BlueprintType)
enum class ECameraPerspective : uint8
{
	FirstPerson UMETA(DisplayName = "第一人称"),
	ThirdPerson UMETA(DisplayName = "第三人称")
};

/** 观战客户端的观察模式。 */
UENUM(BlueprintType)
enum class ESpectatorViewMode : uint8
{
	/** 1:1 镜像被观战者的视角与运镜。 */
	MirrorTarget UMETA(DisplayName = "镜像视角"),
	/** 围绕被观战者自由环绕，强制以第三人称渲染目标。 */
	OrbitTarget UMETA(DisplayName = "自由环绕"),
	/** 脱离目标的自由飞行摄影机。 */
	FreeCamera UMETA(DisplayName = "自由飞行")
};

/** 运镜请求的求值层级。 */
UENUM(BlueprintType)
enum class ECameraShotLayer : uint8
{
	/** 主导演独占层：高优先级运镜覆盖基础 1P/3P Rig。 */
	Main UMETA(DisplayName = "Main"),
	/** 全局修饰层：与任意主镜头正交叠加（ADS / 冲刺 / 滑铲 / 贴墙倾角）。 */
	Global UMETA(DisplayName = "Global"),
	/** 视觉后处理与震动层。 */
	Visual UMETA(DisplayName = "Visual")
};

/** 运镜激活时的强制视角策略。 */
UENUM(BlueprintType)
enum class ECameraForcedPerspectivePolicy : uint8
{
	/** 不干预玩家当前偏好视角。 */
	None UMETA(DisplayName = "不强制"),
	/** 运镜期间强制切至第一人称。 */
	ForceFirstPerson UMETA(DisplayName = "强制第一人称"),
	/** 运镜期间强制切至第三人称。 */
	ForceThirdPerson UMETA(DisplayName = "强制第三人称")
};

/** 运镜或视角覆写请求句柄。 */
USTRUCT(BlueprintType)
struct FCameraShotHandle
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	int32 HandleId = INDEX_NONE;

	bool IsValid() const
	{
		return HandleId != INDEX_NONE && HandleId != 0;
	}

	void Reset()
	{
		HandleId = INDEX_NONE;
	}

	friend bool operator==(const FCameraShotHandle& A, const FCameraShotHandle& B)
	{
		return A.HandleId == B.HandleId;
	}

	friend bool operator!=(const FCameraShotHandle& A, const FCameraShotHandle& B)
	{
		return !(A == B);
	}

	friend uint32 GetTypeHash(const FCameraShotHandle& Handle)
	{
		return GetTypeHash(Handle.HandleId);
	}
};

/** 压入运镜或全局修饰器的请求参数。 */
USTRUCT(BlueprintType)
struct FCameraShotRequest
{
	GENERATED_BODY()

	/** 运镜或修饰器对应的 GameplayTag，用于查表解析资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FGameplayTag ShotTag;

	/** 可选导演机位锚点 Actor；留空时以镜头所属角色为锚点，双人特写时可统一锚定攻方实现攻守同机位演出。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	TObjectPtr<AActor> AnchorActor = nullptr;

	/** 可选聚焦目标 Actor（如处决对象、锁敌对手、击杀者）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	TObjectPtr<AActor> FocusTarget = nullptr;

	/** 层级覆写；未开启 bOverrideLayer 时使用目录资产默认层级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	ECameraShotLayer LayerOverride = ECameraShotLayer::Main;

	/** 是否使用 LayerOverride 覆盖目录默认层级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bOverrideLayer = false;

	/** 优先级覆写；小于 0 时使用目录默认优先级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	int32 PriorityOverride = INDEX_NONE;

	/** 附带标量参数（如强度、贴墙侧向符号、蓄力进度等）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	float ScalarParam = 0.0f;

	/** 仅本地生效而不走网络复制（如已由 Mover 自身同步的移动模式修饰器）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bLocalOnly = false;

	/** 请求来源对象，用于调试日志与归属追踪。 */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Yan|Camera")
	TWeakObjectPtr<const UObject> SourceObject;
};

/** 经 FastArray 复制到全端的活跃运镜条目。 */
USTRUCT(BlueprintType)
struct FCameraShotEntry : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** 唯一条目编号，供 PopCameraShot 精准回收。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	int32 EntryId = INDEX_NONE;

	/** 运镜标签。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	FGameplayTag ShotTag;

	/** 求值层级。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	ECameraShotLayer Layer = ECameraShotLayer::Main;

	/** 仲裁优先级，数值越大越优先。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	int32 Priority = 0;

	/** 可选导演机位锚点 Actor。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	TWeakObjectPtr<AActor> AnchorActor;

	/** 可选聚焦目标 Actor。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	TWeakObjectPtr<AActor> FocusTarget;

	/** 服务端记录的起始世界时间，用于两端同步计算已播时长。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	float StartServerTime = 0.0f;

	/** 附带标量参数。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Camera")
	float ScalarParam = 0.0f;
};

/** 活跃运镜条目的 FastArray 复制容器。 */
USTRUCT()
struct FCameraShotArray : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FCameraShotEntry> Items;

	UPROPERTY(NotReplicated)
	TObjectPtr<UCameraStateComponent> OwnerComponent = nullptr;

	UE_API void PreReplicatedRemove(const TArrayView<int32> RemovedIndices, int32 FinalSize);
	UE_API void PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize);
	UE_API void PostReplicatedChange(const TArrayView<int32> ChangedIndices, int32 FinalSize);

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FCameraShotEntry, FCameraShotArray>(Items, DeltaParams, *this);
	}
};

template<>
struct TStructOpsTypeTraits<FCameraShotArray> : public TStructOpsTypeTraitsBase2<FCameraShotArray>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

/** 平滑参数覆写配置条目，用于技能或瞬态冲击覆写相机变量表中的值。 */
USTRUCT(BlueprintType)
struct FCameraParameterOverrideEntry
{
	GENERATED_BODY()

	/** 目标相机变量资产（支持 Double / Float / Vector3d / Boolean）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> Variable;

	/** 标量目标值（用于 Double 与 Float 变量）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	double ScalarValue = 0.0;

	/** 向量目标值（用于 Vector3d 变量）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FVector VectorValue = FVector::ZeroVector;

	/** 布尔目标值（用于 Boolean 变量）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bBoolValue = false;

	/** 混入时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float BlendInTime = 0.15f;

	/** 混出时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float BlendOutTime = 0.2f;

	/** 混合曲线类型。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	ECameraVariableSetterBlendType BlendType = ECameraVariableSetterBlendType::SmoothStep;
};

/** 单条 Tag 对应的运镜目录配置。 */
USTRUCT(BlueprintType)
struct FCameraShotConfig
{
	GENERATED_BODY()

	/** 直接指定的 CameraRig 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> CameraRig;

	/** 可选 CameraRig Proxy，便于按英雄覆写表动态重定向。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraRigProxyAsset> CameraRigProxy;

	/** 默认求值层级。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	ECameraShotLayer DefaultLayer = ECameraShotLayer::Main;

	/** 默认仲裁优先级。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	int32 DefaultPriority = 100;

	/** 运镜期间的强制视角策略。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	ECameraForcedPerspectivePolicy ForcedPerspective = ECameraForcedPerspectivePolicy::None;

	/** 激活期间一并施加的平滑参数覆写列表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TArray<FCameraParameterOverrideEntry> ParameterOverrides;
};

/** 玩法变量与相机变量资产的绑定表，统一采用双精度优先，兼容节点上的浮点参数资产。 */
USTRUCT(BlueprintType)
struct FCameraVariableBindingTable
{
	GENERATED_BODY()

	/** 水平速度比例（0~1+），推荐 UDoubleCameraVariable。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> SpeedRatio;

	/** 目标瞄准权重（0 或 1），推荐 UDoubleCameraVariable。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> TargetADSAlpha;

	/** 平滑后的瞄准权重（0~1），可直接驱动镜头 FOV 与偏移。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> SmoothedADSAlpha;

	/** 目标蹲伏/滑铲高度偏移（Z），推荐 UDoubleCameraVariable。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> TargetCrouchOffsetZ;

	/** 平滑后的姿态高度偏移（Z）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> SmoothedCrouchOffsetZ;

	/** 贴墙滑行侧向（-1 左墙 / 0 无 / +1 右墙）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> WallGrindSide;

	/** 当前最高优先级主运镜已播时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> ShotElapsedTime;

	/** 当前最高优先级主运镜附带的标量参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> ShotScalarParam;

	/** 聚焦目标世界坐标（UVector3dCameraVariable）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UVector3dCameraVariable> FocusTargetLocation;

	/** 当前是否存在有效聚焦目标（UBooleanCameraVariable）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UBooleanCameraVariable> HasFocusTarget;

	/** 当前本地观察视角是否为第一人称（UBooleanCameraVariable）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UBooleanCameraVariable> IsFirstPerson;

	/** 观战自由环绕距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> SpectatorOrbitDistance;

	/** 观战自由飞行视场角。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableAsset> SpectatorFreeCamFOV;
};

#undef UE_API
