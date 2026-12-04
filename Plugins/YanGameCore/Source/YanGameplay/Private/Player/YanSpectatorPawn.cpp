// Fill out your copyright notice in the Description page of Project Settings.

#include "Player/YanSpectatorPawn.h"

#include "Camera/GameplayCameraManager.h"
#include "Camera/GameplayCameraTypes.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableTable.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpectatorPawnMovement.h"
#include "InputActionValue.h"
#include "InputMappingContext.h"
#include "Player/YanPlayerController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanSpectatorPawn)

AYanSpectatorPawn::AYanSpectatorPawn(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;

	GameplayCamera = CreateDefaultSubobject<UGameplayCameraComponent>(TEXT("GameplayCamera"));
	if (GetRootComponent())
	{
		GameplayCamera->SetupAttachment(GetRootComponent());
	}
	GameplayCamera->bRunStandaloneCameraSystem = false;
	GameplayCamera->bAutoActivate = false;
}

void AYanSpectatorPawn::BeginPlay()
{
	Super::BeginPlay();

	CurrentFreeCamFOV = FMath::Clamp(DefaultFreeCamFOV, FreeCamMinFOV, FreeCamMaxFOV);
	if (const USpectatorPawnMovement* SpectatorMovement = Cast<USpectatorPawnMovement>(GetMovementComponent()))
	{
		BaseFreeMoveSpeed = FMath::Clamp(SpectatorMovement->MaxSpeed, MinMoveSpeed, MaxMoveSpeed);
	}
}

void AYanSpectatorPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (USpectatorPawnMovement* SpectatorMovement = Cast<USpectatorPawnMovement>(GetMovementComponent()))
	{
		const float DesiredSpeed = FMath::Clamp(
			bSprinting ? (BaseFreeMoveSpeed * SprintSpeedMultiplier) : BaseFreeMoveSpeed,
			MinMoveSpeed,
			MaxMoveSpeed * SprintSpeedMultiplier);

		SpectatorMovement->MaxSpeed = SpeedInterpRate > 0.0f
			? FMath::FInterpTo(SpectatorMovement->MaxSpeed, DesiredSpeed, DeltaSeconds, SpeedInterpRate)
			: DesiredSpeed;
	}

	SyncFreeCameraVariables();
}

void AYanSpectatorPawn::PawnClientRestart()
{
	Super::PawnClientRestart();

	if (GameplayCamera)
	{
		GameplayCamera->bRunStandaloneCameraSystem = false;
	}

	ApplySpectateInputMappings(/*bApply=*/true);
	RegisterSpectateWidget();
}

void AYanSpectatorPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnregisterSpectateWidget();
	ApplySpectateInputMappings(/*bApply=*/false);

	Super::EndPlay(EndPlayReason);
}

void AYanSpectatorPawn::RegisterSpectateWidget()
{
	if (SpectateWidgetClass == nullptr || !SpectateWidgetSlot.IsValid() || SpectateWidgetHandle.IsValid())
	{
		return;
	}

	const APlayerController* OwningPlayerController = Cast<APlayerController>(GetController());
	ULocalPlayer* LocalPlayer = OwningPlayerController != nullptr ? OwningPlayerController->GetLocalPlayer() : nullptr;
	if (LocalPlayer == nullptr)
	{
		return;
	}

	UUIExtensionSubsystem* ExtensionSubsystem = GetWorld() != nullptr ? GetWorld()->GetSubsystem<UUIExtensionSubsystem>() : nullptr;
	if (ExtensionSubsystem == nullptr)
	{
		return;
	}

	SpectateWidgetHandle = ExtensionSubsystem->RegisterExtensionAsWidgetForContext(SpectateWidgetSlot, LocalPlayer, SpectateWidgetClass, /*Priority=*/-1);
}

void AYanSpectatorPawn::UnregisterSpectateWidget()
{
	if (SpectateWidgetHandle.IsValid())
	{
		SpectateWidgetHandle.Unregister();
	}
}

void AYanSpectatorPawn::ApplySpectateInputMappings(bool bApply)
{
	const APlayerController* OwningPlayerController = Cast<APlayerController>(GetController());
	const ULocalPlayer* LocalPlayer = OwningPlayerController != nullptr ? OwningPlayerController->GetLocalPlayer() : nullptr;
	if (LocalPlayer == nullptr)
	{
		return;
	}

	UEnhancedInputLocalPlayerSubsystem* InputSubsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (InputSubsystem == nullptr)
	{
		return;
	}

	for (const TObjectPtr<UInputMappingContext>& Mapping : SpectateInputMappings)
	{
		if (Mapping == nullptr)
		{
			continue;
		}

		if (bApply)
		{
			InputSubsystem->AddMappingContext(Mapping, SpectateInputPriority);
		}
		else
		{
			InputSubsystem->RemoveMappingContext(Mapping);
		}
	}
}

void AYanSpectatorPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// 有意跳过 ADefaultPawn 的旧式 axis 绑定，观战输入统一走 EnhancedInput
	UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!ensureMsgf(EnhancedInputComponent, TEXT("观战 Pawn 需要 UEnhancedInputComponent，请检查 DefaultInputComponentClass 配置。")))
	{
		return;
	}

	if (MoveAction)
	{
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ThisClass::Input_Move);
	}
	if (LookAction)
	{
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &ThisClass::Input_Look);
	}
	if (MoveVerticalAction)
	{
		EnhancedInputComponent->BindAction(MoveVerticalAction, ETriggerEvent::Triggered, this, &ThisClass::Input_MoveVertical);
	}
	if (SprintAction)
	{
		EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Started, this, &ThisClass::Input_SprintStart);
		EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Completed, this, &ThisClass::Input_SprintStop);
		EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Canceled, this, &ThisClass::Input_SprintStop);
	}
	if (NextTargetAction)
	{
		EnhancedInputComponent->BindAction(NextTargetAction, ETriggerEvent::Started, this, &ThisClass::Input_NextTarget);
	}
	if (PreviousTargetAction)
	{
		EnhancedInputComponent->BindAction(PreviousTargetAction, ETriggerEvent::Started, this, &ThisClass::Input_PreviousTarget);
	}
	if (ToggleFreeCameraAction)
	{
		EnhancedInputComponent->BindAction(ToggleFreeCameraAction, ETriggerEvent::Started, this, &ThisClass::Input_ToggleFreeCamera);
	}
	if (CycleViewModeAction)
	{
		EnhancedInputComponent->BindAction(CycleViewModeAction, ETriggerEvent::Started, this, &ThisClass::Input_CycleViewMode);
	}
	if (AdjustSpeedAction)
	{
		EnhancedInputComponent->BindAction(AdjustSpeedAction, ETriggerEvent::Triggered, this, &ThisClass::Input_AdjustSpeed);
	}
	if (AdjustFOVAction)
	{
		EnhancedInputComponent->BindAction(AdjustFOVAction, ETriggerEvent::Triggered, this, &ThisClass::Input_AdjustFOV);
	}
	if (LockOnCrosshairTargetAction)
	{
		EnhancedInputComponent->BindAction(LockOnCrosshairTargetAction, ETriggerEvent::Started, this, &ThisClass::Input_LockOnCrosshairTarget);
	}
	if (LeaveSpectateAction)
	{
		EnhancedInputComponent->BindAction(LeaveSpectateAction, ETriggerEvent::Started, this, &ThisClass::Input_LeaveSpectate);
	}
}

void AYanSpectatorPawn::Input_Move(const FInputActionValue& InputActionValue)
{
	if (!CanAcceptFreeCameraMovement())
	{
		return;
	}

	const FVector2D MoveValue = InputActionValue.Get<FVector2D>();
	MoveRight(MoveValue.X);
	MoveForward(MoveValue.Y);
}

void AYanSpectatorPawn::Input_Look(const FInputActionValue& InputActionValue)
{
	const FVector2D LookValue = InputActionValue.Get<FVector2D>();
	if (AYanPlayerController* YanPC = GetYanPlayerController())
	{
		YanPC->RouteSpectatorLookInput(LookValue.X, LookValue.Y);
		return;
	}

	AddControllerYawInput(LookValue.X);
	AddControllerPitchInput(LookValue.Y);
}

void AYanSpectatorPawn::Input_MoveVertical(const FInputActionValue& InputActionValue)
{
	if (!CanAcceptFreeCameraMovement())
	{
		return;
	}

	MoveUp_World(InputActionValue.Get<float>());
}

void AYanSpectatorPawn::Input_SprintStart()
{
	bSprinting = true;
}

void AYanSpectatorPawn::Input_SprintStop()
{
	bSprinting = false;
}

void AYanSpectatorPawn::Input_NextTarget()
{
	if (AYanPlayerController* YanPlayerController = GetYanPlayerController())
	{
		YanPlayerController->SpectateNextPlayer();
	}
}

void AYanSpectatorPawn::Input_PreviousTarget()
{
	if (AYanPlayerController* YanPlayerController = GetYanPlayerController())
	{
		YanPlayerController->SpectatePreviousPlayer();
	}
}

void AYanSpectatorPawn::Input_ToggleFreeCamera()
{
	AYanPlayerController* YanPlayerController = GetYanPlayerController();
	if (YanPlayerController == nullptr)
	{
		return;
	}

	if (YanPlayerController->GetSpectatorViewMode() != ESpectatorViewMode::FreeCamera
		&& YanPlayerController->GetSpectateTargetPlayerState() != nullptr)
	{
		YanPlayerController->SpectateFreeCamera();
	}
	else
	{
		YanPlayerController->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
	}
}

void AYanSpectatorPawn::Input_CycleViewMode()
{
	if (AYanPlayerController* YanPlayerController = GetYanPlayerController())
	{
		YanPlayerController->CycleSpectatorViewMode();
	}
}

void AYanSpectatorPawn::Input_AdjustSpeed(const FInputActionValue& InputActionValue)
{
	const float AxisValue = InputActionValue.Get<float>();
	if (FMath::IsNearlyZero(AxisValue))
	{
		return;
	}

	AYanPlayerController* YanPC = GetYanPlayerController();
	if (YanPC && YanPC->GetSpectatorViewMode() == ESpectatorViewMode::OrbitTarget)
	{
		if (AGameplayCameraManager* CameraManager = Cast<AGameplayCameraManager>(YanPC->PlayerCameraManager))
		{
			CameraManager->AdjustSpectatorOrbitDistance(-AxisValue * OrbitDistanceStep);
		}
		return;
	}

	const float Multiplier = FMath::Pow(SpeedStepMultiplier, AxisValue);
	BaseFreeMoveSpeed = FMath::Clamp(BaseFreeMoveSpeed * Multiplier, MinMoveSpeed, MaxMoveSpeed);
}

void AYanSpectatorPawn::Input_AdjustFOV(const FInputActionValue& InputActionValue)
{
	const float AxisValue = InputActionValue.Get<float>();
	if (FMath::IsNearlyZero(AxisValue))
	{
		return;
	}

	CurrentFreeCamFOV = FMath::Clamp(CurrentFreeCamFOV - AxisValue * FreeCamFOVStep, FreeCamMinFOV, FreeCamMaxFOV);
	SyncFreeCameraVariables();
}

void AYanSpectatorPawn::Input_LockOnCrosshairTarget()
{
	AYanPlayerController* YanPC = GetYanPlayerController();
	UWorld* World = GetWorld();
	if (!YanPC || !World || !CanAcceptFreeCameraMovement())
	{
		return;
	}

	FVector ViewLocation = FVector::ZeroVector;
	FRotator ViewRotation = FRotator::ZeroRotator;
	YanPC->GetPlayerViewPoint(ViewLocation, ViewRotation);

	const FVector TraceEnd = ViewLocation + ViewRotation.Vector() * CrosshairLockDistance;
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SpectatorCrosshairLock), /*bTraceComplex=*/false, this);

	FHitResult HitResult;
	if (World->LineTraceSingleByChannel(HitResult, ViewLocation, TraceEnd, ECC_Pawn, QueryParams))
	{
		if (APawn* HitPawn = Cast<APawn>(HitResult.GetActor()))
		{
			if (APlayerState* TargetPS = HitPawn->GetPlayerState())
			{
				UE_LOGF(LogYanCamera, Log, "YanSpectatorPawn 准星锁定观战目标 [%ls]", *TargetPS->GetPlayerName());
				YanPC->SpectatePlayerState(TargetPS);
			}
		}
	}
}

void AYanSpectatorPawn::Input_LeaveSpectate()
{
	if (AYanPlayerController* YanPlayerController = GetYanPlayerController())
	{
		YanPlayerController->LeaveSpectate();
	}
}

AYanPlayerController* AYanSpectatorPawn::GetYanPlayerController() const
{
	return Cast<AYanPlayerController>(GetController());
}

bool AYanSpectatorPawn::CanAcceptFreeCameraMovement() const
{
	const AYanPlayerController* YanPC = GetYanPlayerController();
	if (!YanPC)
	{
		return true;
	}

	return YanPC->GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera
		|| YanPC->GetSpectateTargetPlayerState() == nullptr;
}

void AYanSpectatorPawn::SyncFreeCameraVariables()
{
	if (GameplayCamera && FreeCamFOVVariable && GameplayCamera->HasEvaluationContext())
	{
		if (TSharedPtr<UE::Cameras::FCameraEvaluationContext> Context = GameplayCamera->GetEvaluationContext())
		{
			Context->GetInitialResult().VariableTable.SetValue<UDoubleCameraVariable>(
				FreeCamFOVVariable,
				static_cast<double>(CurrentFreeCamFOV),
				/*bCreateIfMissing=*/true);
		}
	}
}
