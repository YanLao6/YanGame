#pragma once

#include "Components/ActorComponent.h"
#include "MoverSimulationTypes.h"
#include "AimControlComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UEnhancedInputComponent;
class UInputAction;
class UInputMappingContext;
class UMoverComponent;

/** Pawn 上的视角操控输入源。只提供服务器计算的目标点，Actor 与 Mover 各自负责实际位移。 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Mover), meta = (BlueprintSpawnableComponent))
class UAimControlComponent : public UActorComponent, public IMoverInputProducerInterface
{
	GENERATED_BODY()

public:
	UE_API UAimControlComponent();

	/** 复用 Pawn 上的组件；仅服务器创建，随后复制到拥有端。 */
	UFUNCTION(BlueprintCallable, Category = "Yan")
	static UE_API UAimControlComponent* FindOrAdd(APawn* Pawn);

	/** 开始唯一操控会话，输入 Action 由玩法资产提供。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Yan")
	UE_API bool StartControl(AActor* Actor, UInputAction* InPushAction, UInputAction* InPullAction, UInputMappingContext* InControlMapping = nullptr);

	/** 仅解除匹配的会话；Actor 的脱手行为由玩法负责。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Yan")
	UE_API void StopControl(AActor* Actor);

	/** 使用最近的 Mover 输入推进纵深，无输入则取 Actor 在射线上的投影。 */
	UE_API bool UpdateTarget(float DeltaSeconds, FVector ActorLocation, FVector& OutTarget);

	/** 纯几何求值：初始距离仅在建立会话时使用；零推拉时立即回到射线投影。 */
	static UE_API FVector ComputeTarget(FVector Origin, FVector Forward, FVector ActorLocation, int32 Throttle, float DeltaSeconds, float PushSpeed, FVector2D DistanceRange, float& InOutDistance);

	//~Begin UActorComponent Interface
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

	//~Begin IMoverInputProducerInterface
	UE_API virtual void ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult) override;
	//~End IMoverInputProducerInterface

public:
	UFUNCTION(BlueprintPure, Category = "Yan")
	AActor* GetControlledActor() const { return ControlledActor; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan", meta = (ClampMin = "0"))
	float InitialDistance = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan", meta = (ClampMin = "0"))
	float PushSpeed = 600.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector2D DistanceRange = FVector2D(0.0f, 5000.0f);

	/** 限制客户端相机相对 Pawn 视点的偏移；不接受客户端的世界坐标或目标点。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan", meta = (ClampMin = "0"))
	float MaxCameraOffset = 600.0f;

private:
	void RefreshBindings();
	void RemoveBindings();
	void PushPressed();
	void PushReleased();
	void PullPressed();
	void PullReleased();

private:
	UPROPERTY(Replicated)
	TObjectPtr<AActor> ControlledActor;

	UPROPERTY(Replicated)
	TObjectPtr<UInputAction> PushAction;

	UPROPERTY(Replicated)
	TObjectPtr<UInputAction> PullAction;

	UPROPERTY(Replicated)
	TObjectPtr<UInputMappingContext> ControlMapping;

	UPROPERTY(Transient)
	TObjectPtr<UMoverComponent> CachedMover;

	TWeakObjectPtr<UEnhancedInputComponent>                  BoundInput;
	TWeakObjectPtr<UInputAction>                             BoundPushAction;
	TWeakObjectPtr<UInputAction>                             BoundPullAction;
	TWeakObjectPtr<UInputMappingContext>                     BoundMapping;
	TWeakObjectPtr<class UEnhancedInputLocalPlayerSubsystem> BoundSubsystem;
	TArray<uint32>                                           BindingHandles;
	bool                                                     bPushHeld   = false;
	bool                                                     bPullHeld   = false;
	float                                                    AimDistance = 200.0f;
};

#undef UE_API
