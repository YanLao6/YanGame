#include "Minimap/MinimapWidget.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameplayWidgetBindings.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MinimapWidget)

namespace
{
	FVector2D ToMinimapScreen(const FVector2D& WorldAxis)
	{
		return FVector2D(WorldAxis.Y, -WorldAxis.X);
	}

	bool IsMinimapCapture(const AActor& Actor)
	{
		for (const UClass* Type = Actor.GetClass(); Type; Type = Type->GetSuperClass())
		{
			if (Type->GetFName() == FName(TEXT("MinimapCaptureActor")))
			{
				return true;
			}
		}
		return false;
	}

	const FStructProperty* FindMarkerPosition(const UStruct* MarkerType)
	{
		const FStructProperty* Position = FindFProperty<FStructProperty>(MarkerType, TEXT("NormalizedPosition"));
		return Position && Position->Struct == TBaseStructure<FVector2D>::Get() ? Position : nullptr;
	}

	void FillMinimapTriangle(FPaintContext& Context, const FVector2D& Apex, const FVector2D& BaseStart, const FVector2D& BaseEnd, const FLinearColor& Color)
	{
		const FVector2D Span = BaseEnd - BaseStart;
		const int32 Steps = FMath::Max(4, FMath::CeilToInt(Span.Size()));
		TArray<FVector2D> Segment{ Apex, BaseStart };
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			Segment[1] = BaseStart + Span * (static_cast<double>(Step) / Steps);
			UWidgetBlueprintLibrary::DrawLines(Context, Segment, Color, true, 2.0f);
		}
	}
}

void UMinimapWidget::NativePreConstruct()
{
	if (TerrainImage && TerrainTexture)
	{
		TerrainImage->SetBrushFromTexture(TerrainTexture);
	}
	Super::NativePreConstruct();
}

void UMinimapWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ViewRadiusCm = ClampRadius(ViewRadiusMeters * 100.0f);
	bFollowingSelf = bFollowSelf;
	bViewCenterValid = false;
	bHasSelf = false;
	bDragging = false;
	NextTerrainLookupTime = 0.0;
	TerrainCapture.Reset();
	SetClipping(EWidgetClipping::ClipToBounds);
	if (bAllowNavigation)
	{
		SetVisibility(ESlateVisibility::Visible);
		if (APlayerController* Controller = GetOwningPlayer())
		{
			MouseCursorController = Controller;
			bRestoreMouseCursor = Controller->bShowMouseCursor;
			Controller->SetShowMouseCursor(true);
		}
	}
}

void UMinimapWidget::NativeDestruct()
{
	if (APlayerController* Controller = MouseCursorController.Get())
	{
		Controller->SetShowMouseCursor(bRestoreMouseCursor);
	}
	MouseCursorController.Reset();
	SyncOpponentPool(0);
	bDragging = false;
	Super::NativeDestruct();
}

void UMinimapWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	TryBindTerrainSource();
	UActorComponent* Minimap = GameplayWidgetBindings::FindComponent(GetOwningPlayer(), TEXT("YanMinimapComponent"));
	if (!Minimap)
	{
		bHasSelf = false;
		SyncOpponentPool(0);
		return;
	}
	const FVector2D LocalSize(MyGeometry.GetLocalSize());
	if (LocalSize.X <= 0.0 || LocalSize.Y <= 0.0)
	{
		return;
	}
	CachedSquareSize = FMath::Min(LocalSize.X, LocalSize.Y);
	AspectScale = FVector2D(CachedSquareSize / LocalSize.X, CachedSquareSize / LocalSize.Y);
	UpdateView(*Minimap);
	if (TerrainImage)
	{
		TerrainImage->SetRenderScale(AspectScale * (MapExtentCm / ViewRadiusCm));
		TerrainImage->SetRenderTranslation(ToMinimapScreen(NormalizedToView(FVector2D::ZeroVector)) * (CachedSquareSize * 0.5));
	}
	RefreshOpponents(*Minimap);
}

void UMinimapWidget::TryBindTerrainSource()
{
	UWorld* World = GetWorld();
	if (!TerrainImage || !World || TerrainCapture.IsValid() || World->GetTimeSeconds() < NextTerrainLookupTime)
	{
		return;
	}
	NextTerrainLookupTime = World->GetTimeSeconds() + 0.25;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsMinimapCapture(*Actor))
		{
			continue;
		}
		const FObjectPropertyBase* RenderTarget = FindFProperty<FObjectPropertyBase>(Actor->GetClass(), TEXT("RenderTarget"));
		UTextureRenderTarget2D* Texture = RenderTarget ? Cast<UTextureRenderTarget2D>(RenderTarget->GetObjectPropertyValue_InContainer(Actor)) : nullptr;
		if (Texture)
		{
			TerrainImage->SetBrushResourceObject(Texture);
			TerrainCapture = Actor;
			return;
		}
	}
	if (TerrainCapture.IsStale())
	{
		TerrainImage->SetBrushFromTexture(TerrainTexture);
		TerrainCapture.Reset();
	}
}

void UMinimapWidget::UpdateView(UActorComponent& Minimap)
{
	const FStructProperty* Center = FindFProperty<FStructProperty>(Minimap.GetClass(), TEXT("MapCenter"));
	if (Center && Center->Struct == TBaseStructure<FVector2D>::Get())
	{
		MapCenterCm = *Center->ContainerPtrToValuePtr<FVector2D>(&Minimap);
	}
	if (const FFloatProperty* Extent = FindFProperty<FFloatProperty>(Minimap.GetClass(), TEXT("MapExtent")))
	{
		MapExtentCm = FMath::Max(Extent->GetPropertyValue_InContainer(&Minimap), 1.0f);
	}

	UActorComponent* MutableMinimap = const_cast<UActorComponent*>(&Minimap);
	GameplayWidgetBindings::FCall SelfMarker(MutableMinimap, TEXT("GetSelfMarker"));
	const FStructProperty* Marker = SelfMarker.Find<FStructProperty>(TEXT("OutMarker"));
	const FStructProperty* Position = Marker ? FindMarkerPosition(Marker->Struct) : nullptr;
	SelfMarker.Invoke();
	bHasSelf = Position && SelfMarker.BoolResult();
	if (bHasSelf)
	{
		SelfWorldNormalized = *Position->ContainerPtrToValuePtr<FVector2D>(Marker->ContainerPtrToValuePtr<void>(SelfMarker.Data()));
		GameplayWidgetBindings::FCall Yaw(MutableMinimap, TEXT("GetViewYawDegrees"));
		Yaw.Invoke();
		SelfYawDegrees = Yaw.FloatResult();
	}
	if (!bViewCenterValid || (bFollowingSelf && bHasSelf))
	{
		ViewCenterWorld = bHasSelf ? MapCenterCm + SelfWorldNormalized * MapExtentCm : MapCenterCm;
		bViewCenterValid = true;
	}
	EnforceViewBounds();
}

void UMinimapWidget::EnforceViewBounds()
{
	if (bAllowNavigation)
	{
		ViewRadiusCm = FMath::Min(ViewRadiusCm, MapExtentCm);
		const double Limit = FMath::Max(MapExtentCm - ViewRadiusCm, 0.0f);
		ViewCenterWorld.X = FMath::Clamp(ViewCenterWorld.X, MapCenterCm.X - Limit, MapCenterCm.X + Limit);
		ViewCenterWorld.Y = FMath::Clamp(ViewCenterWorld.Y, MapCenterCm.Y - Limit, MapCenterCm.Y + Limit);
	}
}

void UMinimapWidget::RefreshOpponents(UActorComponent& Minimap)
{
	GameplayWidgetBindings::FCall Call(const_cast<UActorComponent*>(&Minimap), TEXT("GetOtherMarkers"));
	const FArrayProperty* Markers = Call.Find<FArrayProperty>(TEXT("OutMarkers"));
	const FStructProperty* Marker = Markers ? CastField<FStructProperty>(Markers->Inner) : nullptr;
	const FStructProperty* Position = Marker ? FindMarkerPosition(Marker->Struct) : nullptr;
	if (!Position)
	{
		SyncOpponentPool(0);
		return;
	}
	Call.Invoke();
	FScriptArrayHelper MarkerArray(Markers, Markers->ContainerPtrToValuePtr<void>(Call.Data()));
	SyncOpponentPool(MarkerArray.Num());
	for (int32 Index = 0; Index < OpponentMarkers.Num(); ++Index)
	{
		UUserWidget* Widget = OpponentMarkers[Index];
		const FVector2D World = *Position->ContainerPtrToValuePtr<FVector2D>(MarkerArray.GetRawPtr(Index));
		const FVector2D View = NormalizedToView(World);
		const FVector2D Clamped(FMath::Clamp(View.X, -1.0, 1.0), FMath::Clamp(View.Y, -1.0, 1.0));
		const FVector2D Screen = ToMinimapScreen(Clamped);
		const FVector2D Anchor(0.5 + Screen.X * 0.5 * AspectScale.X, 0.5 + Screen.Y * 0.5 * AspectScale.Y);
		if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Widget->Slot))
		{
			FAnchors Anchors;
			Anchors.Minimum = Anchor;
			Anchors.Maximum = Anchor;
			CanvasSlot->SetAnchors(Anchors);
		}
		Widget->SetColorAndOpacity(View.Equals(Clamped, 0.001) ? OpponentColor : OpponentOffMapColor);
	}
}

void UMinimapWidget::SyncOpponentPool(int32 DesiredCount)
{
	while (OpponentMarkers.Num() > DesiredCount)
	{
		UUserWidget* Widget = OpponentMarkers.Pop(EAllowShrinking::No);
		Widget->RemoveFromParent();
	}
	APlayerController* Controller = GetOwningPlayer();
	if (!MarkerContainer || !OpponentMarkerClass || !Controller)
	{
		return;
	}
	while (OpponentMarkers.Num() < DesiredCount)
	{
		UUserWidget* Widget = CreateWidget<UUserWidget>(Controller, OpponentMarkerClass);
		if (!Widget)
		{
			return;
		}
		Widget->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UCanvasPanelSlot* CanvasSlot = MarkerContainer->AddChildToCanvas(Widget))
		{
			CanvasSlot->SetAlignment(FVector2D(0.5, 0.5));
			CanvasSlot->SetSize(MarkerSize);
			CanvasSlot->SetPosition(FVector2D::ZeroVector);
		}
		OpponentMarkers.Add(Widget);
	}
}

FVector2D UMinimapWidget::NormalizedToView(const FVector2D& Normalized) const
{
	return (MapCenterCm + Normalized * MapExtentCm - ViewCenterWorld) / ViewRadiusCm;
}

float UMinimapWidget::ClampRadius(float RadiusCm) const
{
	const float MinRadius = FMath::Max(1.0f, MinViewRadiusMeters) * 100.0f;
	return FMath::Clamp(RadiusCm, MinRadius, FMath::Max(MinRadius, MaxViewRadiusMeters * 100.0f));
}

void UMinimapWidget::RecenterOnSelf()
{
	bFollowingSelf = true;
	bViewCenterValid = false;
}

float UMinimapWidget::GetViewDiameterMeters() const
{
	return ViewRadiusCm * 0.02f;
}

FReply UMinimapWidget::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bAllowNavigation)
	{
		return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
	}
	const float WheelDelta = InMouseEvent.GetWheelDelta();
	if (!FMath::IsNearlyZero(WheelDelta))
	{
		const int32 Steps = FMath::Max(1, FMath::Abs(FMath::TruncToInt(WheelDelta)));
		const float Factor = FMath::Pow(FMath::Max(ZoomStepRatio, 1.01f), static_cast<float>(Steps));
		ViewRadiusCm = ClampRadius(WheelDelta > 0.0f ? ViewRadiusCm / Factor : ViewRadiusCm * Factor);
		EnforceViewBounds();
	}
	return FReply::Handled();
}

FReply UMinimapWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bAllowNavigation || InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
	}
	if (const TSharedPtr<SWidget> SlateWidget = GetCachedWidget())
	{
		bDragging = true;
		LastDragLocal = FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		return FReply::Handled().CaptureMouse(SlateWidget.ToSharedRef());
	}
	return FReply::Unhandled();
}

FReply UMinimapWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bDragging)
	{
		return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
	}
	const FVector2D Current(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
	const FVector2D Delta = Current - LastDragLocal;
	LastDragLocal = Current;
	if (CachedSquareSize > 0.0)
	{
		bFollowingSelf = false;
		ViewCenterWorld += FVector2D(Delta.Y, -Delta.X) * (ViewRadiusCm * 2.0 / CachedSquareSize);
		EnforceViewBounds();
	}
	return FReply::Handled();
}

FReply UMinimapWidget::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bDragging && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

void UMinimapWidget::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	bDragging = false;
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

int32 UMinimapWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 BaseLayer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const FVector2D LocalSize(AllottedGeometry.GetLocalSize());
	const double SquareSize = FMath::Min(LocalSize.X, LocalSize.Y);
	if (SquareSize <= 0.0)
	{
		return BaseLayer;
	}
	FPaintContext Context(AllottedGeometry, MyCullingRect, OutDrawElements, BaseLayer, InWidgetStyle, bParentEnabled);
	if (bHasSelf)
	{
		const FVector2D View = NormalizedToView(SelfWorldNormalized);
		if (FMath::Abs(View.X) <= 1.0 && FMath::Abs(View.Y) <= 1.0)
		{
			DrawSelfArrow(Context, LocalSize * 0.5 + ToMinimapScreen(View) * (SquareSize * 0.5), bRotateSelfArrow ? SelfYawDegrees : 0.0f);
		}
	}
	if (bShowScaleBar)
	{
		DrawScaleBar(Context, LocalSize);
	}
	return Context.MaxLayer;
}

void UMinimapWidget::DrawSelfArrow(FPaintContext& Context, const FVector2D& Center, float YawDegrees) const
{
	const auto Point = [Center, YawDegrees, this](double X, double Y)
	{
		return Center + FVector2D(X, Y).GetRotated(YawDegrees) * SelfArrowSize;
	};
	const FVector2D Tip = Point(0.0, -1.0);
	const FVector2D Left = Point(-0.62, 0.72);
	const FVector2D Notch = Point(0.0, 0.30);
	const FVector2D Right = Point(0.62, 0.72);
	UWidgetBlueprintLibrary::DrawLines(Context, { Tip, Left, Notch, Right, Tip }, SelfArrowOutlineColor, true, FMath::Max(SelfArrowSize * 0.28f, 2.0f));
	FillMinimapTriangle(Context, Tip, Left, Notch, SelfArrowColor);
	FillMinimapTriangle(Context, Tip, Notch, Right, SelfArrowColor);
}

void UMinimapWidget::DrawScaleBar(FPaintContext& Context, const FVector2D& LocalSize) const
{
	const double PixelsPerMeter = FMath::Min(LocalSize.X, LocalSize.Y) * 0.5 / (ViewRadiusCm * 0.01);
	const double Target = 120.0 / FMath::Max(PixelsPerMeter, 0.0001);
	double Magnitude = 1.0;
	for (int32 Step = 0; Step < 8 && Target / Magnitude >= 10.0; ++Step)
	{
		Magnitude *= 10.0;
	}
	const double Ratio = Target / Magnitude;
	const double Meters = Magnitude * (Ratio >= 5.0 ? 5.0 : (Ratio >= 2.0 ? 2.0 : 1.0));
	const double Margin = 20.0;
	const double Y = LocalSize.Y - Margin;
	const double EndX = Margin + Meters * PixelsPerMeter;
	UWidgetBlueprintLibrary::DrawLines(Context, { FVector2D(Margin, Y - 7.0), FVector2D(Margin, Y), FVector2D(EndX, Y), FVector2D(EndX, Y - 7.0) }, ScaleBarColor, true, 2.0f);
	UWidgetBlueprintLibrary::DrawText(Context, FString::Printf(TEXT("%d m"), FMath::RoundToInt32(Meters)), FVector2D(Margin, Y - 27.0), ScaleBarColor);
}
