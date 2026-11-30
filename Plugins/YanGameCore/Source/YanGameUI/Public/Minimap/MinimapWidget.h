#pragma once

#include "YanUserWidget.h"
#include "MinimapWidget.generated.h"


class UCanvasPanel;
class UImage;
class UTexture2D;
class UActorComponent;

/** 显示可跟随、拖动和缩放的场地地图。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UMinimapWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	/** 恢复对本地玩家的跟随。 */
	UFUNCTION(BlueprintCallable, Category = "Minimap")
	void RecenterOnSelf();

	/** 返回取景直径，单位为米。 */
	UFUNCTION(BlueprintPure, Category = "Minimap")
	float GetViewDiameterMeters() const;

protected:
	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UImage> TerrainImage;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCanvasPanel> MarkerContainer;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap")
	TObjectPtr<UTexture2D> TerrainTexture;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap")
	TSubclassOf<UUserWidget> OpponentMarkerClass;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|View", meta = (ClampMin = "1.0"))
	float ViewRadiusMeters = 12.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|View")
	bool bFollowSelf = true;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation")
	bool bAllowNavigation = false;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation", meta = (ClampMin = "1.0"))
	float MinViewRadiusMeters = 5.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation", meta = (ClampMin = "1.0"))
	float MaxViewRadiusMeters = 250.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation", meta = (ClampMin = "1.01"))
	float ZoomStepRatio = 1.25f;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation")
	bool bShowScaleBar = false;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Navigation")
	FLinearColor ScaleBarColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.9f);

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Layout")
	FVector2D MarkerSize = FVector2D(20.0f, 20.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Layout")
	FLinearColor OpponentColor = FLinearColor(1.0f, 0.28f, 0.16f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|Layout")
	FLinearColor OpponentOffMapColor = FLinearColor(1.0f, 0.28f, 0.16f, 0.45f);

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|SelfArrow")
	bool bRotateSelfArrow = true;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|SelfArrow", meta = (ClampMin = "4.0"))
	float SelfArrowSize = 11.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|SelfArrow")
	FLinearColor SelfArrowColor = FLinearColor(0.24f, 1.0f, 0.36f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Minimap|SelfArrow")
	FLinearColor SelfArrowOutlineColor = FLinearColor(0.02f, 0.08f, 0.03f, 1.0f);

private:
	void TryBindTerrainSource();
	void UpdateView(UActorComponent& Minimap);
	void EnforceViewBounds();
	void RefreshOpponents(UActorComponent& Minimap);
	void SyncOpponentPool(int32 DesiredCount);
	void DrawSelfArrow(FPaintContext& Context, const FVector2D& Center, float YawDegrees) const;
	void DrawScaleBar(FPaintContext& Context, const FVector2D& LocalSize) const;
	FVector2D NormalizedToView(const FVector2D& Normalized) const;
	float ClampRadius(float RadiusCm) const;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UUserWidget>> OpponentMarkers;

	TWeakObjectPtr<APlayerController> MouseCursorController;
	TWeakObjectPtr<AActor> TerrainCapture;
	double NextTerrainLookupTime = 0.0;
	FVector2D MapCenterCm = FVector2D::ZeroVector;
	FVector2D ViewCenterWorld = FVector2D::ZeroVector;
	FVector2D SelfWorldNormalized = FVector2D::ZeroVector;
	FVector2D AspectScale = FVector2D(1.0, 1.0);
	FVector2D LastDragLocal = FVector2D::ZeroVector;
	float ViewRadiusCm = 1200.0f;
	float MapExtentCm = 2500.0f;
	float SelfYawDegrees = 0.0f;
	double CachedSquareSize = 0.0;
	bool bRestoreMouseCursor = false;
	bool bViewCenterValid = false;
	bool bFollowingSelf = true;
	bool bHasSelf = false;
	bool bDragging = false;
};

