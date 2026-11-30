#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "MinimapCaptureActor.generated.h"


class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

/** 按本地玩家的小地图范围定时捕获正北朝上的地形底图。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API AMinimapCaptureActor : public AActor
{
	GENERATED_BODY()

public:
	AMinimapCaptureActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Minimap")
	TObjectPtr<USceneCaptureComponent2D> Capture;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Minimap", meta = (ClampMin = "64"))
	int32 Resolution = 1024;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Minimap")
	float CaptureHeight = 5000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Minimap", meta = (ClampMin = "0.0"))
	float CaptureInterval = 0.5f;

	/** 本地运行时创建的正方形渲染目标，可能尚未就绪。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Minimap")
	TObjectPtr<UTextureRenderTarget2D> RenderTarget;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void CaptureTick();

	bool TryAlignToMinimapBounds();

	FTimerHandle CaptureTimer;
	bool bAligned = false;
};

