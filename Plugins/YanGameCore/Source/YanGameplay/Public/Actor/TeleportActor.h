#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "TeleportActor.generated.h"


class APawn;
class UBoxComponent;
class UPrimitiveComponent;

/** 传送门：蓝图提供出口与门面，Mover 双端仿真使用入口和候选出口的快照。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ATeleportActor : public AActor
{
	GENERATED_BODY()

public:
	ATeleportActor();

	/** 候选目的门；为空时本门不提交传送请求。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	TArray<TObjectPtr<ATeleportActor>> TeleportingTarget;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	bool bForceDirection = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	bool bLaunchOnTeleport = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter", meta = (EditCondition = "bLaunchOnTeleport", ForceUnits = "cm/s"))
	float LaunchMultiplier = 1250.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	bool bKeepRelativeEntryUponExit = false;

	/** 在出口箭头坐标系中的偏移；用于使落点离开目的门触发区。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter", meta = (ForceUnits = "cm"))
	FVector ExitOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	bool bReceiverOnly = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Teleporter")
	FGameplayTag ActivateCueTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterHeight = 800.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterWidth = 400.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterEdgeWidth = 10.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	int32 TeleporterNumPlanes = 500;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterSpread = 100.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterPhase = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	bool bTeleporterInwardMotion = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter Size")
	float TeleporterBrightness = 1.f;

	/** 最近一次由仿真确认的目的门，可由 GameplayCue 点亮。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Teleporter")
	TObjectPtr<ATeleportActor> TeleporterDestination;

	UPROPERTY(BlueprintReadOnly, Transient, Category = "Teleporter")
	int32 TeleporterEntered = 0;

	/** 返回叠加了 ExitOffset 的世界空间出口点。 */
	FVector GetExitLocation() const;

	/** 返回世界空间出口方向。 */
	FVector GetExitForward() const;

	/** 按入口或出口方向推进 Niagara 门面动画。 */
	UFUNCTION(BlueprintCallable, Category = "Teleporter")
	void NotifyTeleporterEntry(bool bEnter);

protected:
	//~Begin AActor Interface
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	void RegisterToWorldTriggerSubsystem(UBoxComponent* Box);

	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Hit);

	UFUNCTION()
	void HandleTeleportPresented(APawn* Pawn, int32 TriggerId, int32 DestinationId);

	TWeakObjectPtr<UBoxComponent> BoundBox;
	int32 RegisteredTriggerId = 0;
	TMap<int32, TWeakObjectPtr<ATeleportActor>> RegisteredDestinations;
};

