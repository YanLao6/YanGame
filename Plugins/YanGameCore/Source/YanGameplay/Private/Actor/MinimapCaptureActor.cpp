#include "Actor/MinimapCaptureActor.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Player/YanMinimapComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MinimapCaptureActor)

AMinimapCaptureActor::AMinimapCaptureActor()
{
	Capture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("Capture"));
	SetRootComponent(Capture);
	Capture->ProjectionType = ECameraProjectionMode::Orthographic;
	// FinalColorLDR 保留 Slate 底图所需的不透明 Alpha。
	Capture->CaptureSource = SCS_FinalColorLDR;
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
}

void AMinimapCaptureActor::BeginPlay()
{
	Super::BeginPlay();
	if (IsNetMode(NM_DedicatedServer))
	{
		return;
	}

	CaptureTick();
	GetWorldTimerManager().SetTimer(CaptureTimer, this, &ThisClass::CaptureTick, FMath::Max(CaptureInterval, 0.01f), true);
}

void AMinimapCaptureActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(CaptureTimer);
	Capture->TextureTarget = nullptr;
	RenderTarget = nullptr;
	bAligned = false;
	Super::EndPlay(EndPlayReason);
}

void AMinimapCaptureActor::CaptureTick()
{
	if (!bAligned && !TryAlignToMinimapBounds())
	{
		return;
	}

	if (!RenderTarget)
	{
		RenderTarget = UKismetRenderingLibrary::CreateRenderTarget2D(this, Resolution, Resolution);
		if (!RenderTarget)
		{
			return;
		}
		Capture->TextureTarget = RenderTarget;
	}
	Capture->CaptureScene();
}

bool AMinimapCaptureActor::TryAlignToMinimapBounds()
{
	const APlayerController* LocalController = UGameplayStatics::GetPlayerController(this, 0);
	if (!LocalController || !LocalController->IsLocalController())
	{
		return false;
	}

	const UYanMinimapComponent* Minimap = LocalController->FindComponentByClass<UYanMinimapComponent>();
	if (!Minimap)
	{
		return false;
	}

	const FVector2D MapCenter = Minimap->GetMapCenter();
	// 屏幕右方为世界 +Y、上方为世界 +X，与小地图标记共用坐标约定。
	SetActorLocationAndRotation(FVector(MapCenter.X, MapCenter.Y, CaptureHeight), FRotator(-90.f, 0.f, 0.f));
	Capture->OrthoWidth = Minimap->GetMapExtent() * 2.f;
	bAligned = true;
	return true;
}
