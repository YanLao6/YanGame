#pragma once

#include "CoreMinimal.h"
#include "Domain/DomainExpansionTypes.h"
#include "GameFramework/Actor.h"
#include "DomainExteriorActor.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInstanceDynamic;
class USceneComponent;
class UStaticMeshComponent;

/** 外部领域表现模式：闭结界黑球膨胀/碎裂，或开放领域神龛破土升起/沉降。 */
UENUM(BlueprintType)
enum class EDomainExteriorPresentationMode : uint8
{
	ExpandSphere,
	RiseFromGround
};

/**
 * 领域外部场景（ExteriorLevel）中放置的轻量演出 Actor。
 *
 * 负责五条悟主世界黑球结界的膨胀、裂纹反馈与碎裂消散（坍塌瞬间立即关闭阻挡碰撞，防止返程卡模），
 * 以及宿傩伏魔御厨子在主世界的破土升起、范围光环显示与结束沉降。
 */
UCLASS(MinimalAPI, Blueprintable)
class ADomainExteriorActor : public AActor
{
	GENERATED_BODY()

public:
	UE_API ADomainExteriorActor();

	/** 启动展开演出（BeginPlay 自动触发，可重复安全调用）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Domain")
	UE_API void BeginExpand();

	/** 启动坍塌/碎裂演出，并在启用防卡模开关时立即关闭主体网格碰撞。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Domain")
	UE_API void BeginCollapse();

	/** 更新外结界裂纹强度 [0, 1]（驱动黑球材质的 CrackIntensity 参数）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Domain")
	UE_API void SetCrackIntensity(float InCrackAlpha);

	/** 根据同步阶段与裂纹参数统一切换状态。 */
	UE_API void ApplyPhaseState(EDomainExteriorPhase NewPhase, float InCrackAlpha);

	/** 返回当前外部演出阶段。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	EDomainExteriorPhase GetExteriorPhase() const { return CurrentPhase; }

	/** 返回当前裂纹强度 [0, 1]。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	float GetCrackIntensity() const { return CrackIntensity; }

	/** 返回当前碎裂溶解进度 [0, 1]。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	float GetDissolveAmount() const { return DissolveAmount; }

	/** 获取外部主体静态网格组件（黑球或伏魔御厨子）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UStaticMeshComponent* GetExteriorMeshComponent() const { return ExteriorMesh; }

	/** 获取可选的地面范围边界光环网格组件。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	UStaticMeshComponent* GetBoundaryRingMeshComponent() const { return BoundaryRingMesh; }

	/** 外部表现模式。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	EDomainExteriorPresentationMode PresentationMode = EDomainExteriorPresentationMode::ExpandSphere;

	/** 展开动画时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "0.01", ForceUnits = s))
	float ExpandDuration = 0.65f;

	/** 碎裂/沉降动画时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "0.01", ForceUnits = s))
	float CollapseDuration = 0.75f;

	/** 黑球模式初始缩放比例。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float InitialSphereScaleRatio = 0.05f;

	/** 神龛破土模式起始相对 Z 偏移（cm，通常为负值埋入地下）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain", meta = (ForceUnits = cm))
	float RiseStartZOffset = -1100.0f;

	/** 开始坍塌时是否立刻关闭主体网格碰撞，确保返程传送不会被外结界阻挡。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	bool bDisableCollisionDuringCollapse = true;

	/** 动态材质裂纹标量参数名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	FName CrackParameterName = TEXT("CrackIntensity");

	/** 动态材质溶解标量参数名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	FName DissolveParameterName = TEXT("DissolveAmount");

	/** 地面范围环不透明度标量参数名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Domain")
	FName RingOpacityParameterName = TEXT("RingOpacity");

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void Tick(float DeltaTime) override;
	//~End AActor Interface

private:
	// 缓存编辑器配置的目标位置与缩放，避免展开/坍塌覆盖基准变换
	void CacheTargetTransform();

	// 延迟构建动态材质实例以便驱动裂纹、溶解与范围环淡入淡出
	void EnsureDynamicMaterials();

	// 根据当前阶段与归一化进度应用网格变换与材质参数
	void ApplyAnimationAlpha(float Alpha, bool bExpanding);

	// 同步动态材质标量参数
	void PushMaterialParameters(float RingAlpha);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Domain", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USceneComponent> RootScene;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Domain", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> ExteriorMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Domain", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> BoundaryRingMesh;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ExteriorDynamicMaterials;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> RingDynamicMaterial;

	FVector TargetMeshRelativeLocation = FVector::ZeroVector;
	FVector TargetMeshRelativeScale    = FVector::OneVector;
	bool    bTargetTransformCached     = false;

	EDomainExteriorPhase CurrentPhase    = EDomainExteriorPhase::Expanding;
	float                PhaseElapsed    = 0.0f;
	float                CrackIntensity  = 0.0f;
	float                DissolveAmount  = 0.0f;
};

#undef UE_API
