#include "Components/AimControlComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "Net/UnrealNetwork.h"
#include "Components/AimControlInputs.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AimControlComponent)

UAimControlComponent::UAimControlComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
}

UAimControlComponent* UAimControlComponent::FindOrAdd(APawn* Pawn)
{
	if (!Pawn || !Pawn->FindComponentByClass<UMoverComponent>())
	{
		return nullptr;
	}
	if (UAimControlComponent* Existing = Pawn->FindComponentByClass<UAimControlComponent>())
	{
		return Existing;
	}
	if (!Pawn->HasAuthority())
	{
		return nullptr;
	}
	UAimControlComponent* Component = NewObject<UAimControlComponent>(Pawn);
	Pawn->AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}

void UAimControlComponent::OnRegister()
{
	Super::OnRegister();
	CachedMover = GetOwner() ? GetOwner()->FindComponentByClass<UMoverComponent>() : nullptr;
	if (CachedMover)
	{
		CachedMover->InputProducers.AddUnique(this);
	}
}

void UAimControlComponent::OnUnregister()
{
	RemoveBindings();
	if (IsValid(CachedMover))
	{
		CachedMover->InputProducers.Remove(this);
	}
	CachedMover = nullptr;
	Super::OnUnregister();
}

bool UAimControlComponent::StartControl(AActor* Actor, UInputAction* InPushAction, UInputAction* InPullAction, UInputMappingContext* InControlMapping)
{
	if (!GetOwner()->HasAuthority() || !IsValid(Actor) || IsValid(ControlledActor) || !InPushAction || !InPullAction || InPushAction == InPullAction)
	{
		return false;
	}
	ControlledActor = Actor;
	PushAction      = InPushAction;
	PullAction      = InPullAction;
	ControlMapping  = InControlMapping;
	AimDistance     = FMath::Max(InitialDistance, 0.0f);
	GetOwner()->ForceNetUpdate();
	return true;
}

void UAimControlComponent::StopControl(AActor* Actor)
{
	if (GetOwner()->HasAuthority() && ControlledActor == Actor)
	{
		ControlledActor = nullptr;
		GetOwner()->ForceNetUpdate();
	}
}

FVector UAimControlComponent::ComputeTarget(FVector Origin, FVector Forward, FVector ActorLocation, int32 Throttle, float DeltaSeconds, float InPushSpeed, FVector2D InDistanceRange, float& InOutDistance)
{
	Forward = Forward.GetSafeNormal();
	if (Throttle == 0)
	{
		InOutDistance = FMath::Max(0.0, FVector::DotProduct(ActorLocation - Origin, Forward));
	}
	else
	{
		const float Minimum = FMath::Max(InDistanceRange.X, 0.0f);
		InOutDistance       = FMath::Clamp(InOutDistance + FMath::Clamp(Throttle, -1, 1) * FMath::Max(InPushSpeed, 0.0f) * FMath::Max(DeltaSeconds, 0.0f), Minimum, FMath::Max(InDistanceRange.Y, Minimum));
	}
	return Origin + Forward * InOutDistance;
}

bool UAimControlComponent::UpdateTarget(float DeltaSeconds, FVector ActorLocation, FVector& OutTarget)
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn || !Pawn->HasAuthority() || !CachedMover || !IsValid(ControlledActor) || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f)
	{
		return false;
	}
	const FMoverInputCmdContext& Cmd    = CachedMover->GetLastInputCmd();
	const FAimControlInputs*     Intent = Cmd.InputCollection.FindDataByType<FAimControlInputs>();
	if (!Intent || !Intent->bHasAimControl || Intent->AimCameraRotation.ContainsNaN() || Intent->AimCameraOffset.ContainsNaN() || Intent->AimControlThrottle < -1 || Intent->AimControlThrottle > 1)
	{
		return false;
	}
	const FVector Origin = Pawn->GetPawnViewLocation() + Intent->AimCameraOffset.GetClampedToMaxSize(FMath::Max(MaxCameraOffset, 0.0f));
	OutTarget            = ComputeTarget(Origin, Intent->AimCameraRotation.Vector(), ActorLocation, Intent->AimControlThrottle, DeltaSeconds, PushSpeed, DistanceRange, AimDistance);
	return !OutTarget.ContainsNaN();
}

void UAimControlComponent::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	FAimControlInputs& Intent     = InputCmdResult.InputCollection.FindOrAddMutableDataByType<FAimControlInputs>();
	Intent.bHasAimControl         = false;
	Intent.AimControlThrottle     = 0;
	Intent.AimCameraOffset        = FVector::ZeroVector;
	Intent.AimCameraRotation      = FRotator::ZeroRotator;
	const APawn*             Pawn = Cast<APawn>(GetOwner());
	const APlayerController* PC   = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!PC || !PC->IsLocalController() || !IsValid(ControlledActor) || !PC->PlayerCameraManager)
	{
		return;
	}
	FVector  CameraLocation;
	FRotator CameraRotation;
	PC->GetPlayerViewPoint(CameraLocation, CameraRotation);
	Intent.bHasAimControl     = true;
	Intent.AimControlThrottle = static_cast<int8>((bPushHeld ? 1 : 0) - (bPullHeld ? 1 : 0));
	Intent.AimCameraOffset    = (CameraLocation - Pawn->GetPawnViewLocation()).GetClampedToMaxSize(FMath::Max(MaxCameraOffset, 0.0f));
	Intent.AimCameraRotation  = CameraRotation;
}

void UAimControlComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	RefreshBindings();
}

void UAimControlComponent::RefreshBindings()
{
	const APawn*             Pawn  = Cast<APawn>(GetOwner());
	UEnhancedInputComponent* Input = Pawn && Pawn->IsLocallyControlled() && IsValid(ControlledActor) ? Cast<UEnhancedInputComponent>(Pawn->InputComponent) : nullptr;
	if (Input == BoundInput.Get() && (!Input || (BindingHandles.Num() > 0 && BoundPushAction == PushAction && BoundPullAction == PullAction && BoundMapping == ControlMapping)))
	{
		return;
	}
	RemoveBindings();
	if (!Input || !PushAction || !PullAction)
	{
		return;
	}
	BoundInput                                      = Input;
	BoundPushAction                                 = PushAction;
	BoundPullAction                                 = PullAction;
	BoundMapping                                    = ControlMapping;
	const APlayerController*            PC          = Cast<APlayerController>(Pawn->GetController());
	ULocalPlayer*                       LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* Subsystem   = LocalPlayer ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (Subsystem && ControlMapping)
	{
		Subsystem->AddMappingContext(ControlMapping, 100);
		BoundSubsystem = Subsystem;
	}
	BindingHandles.Add(Input->BindAction(PushAction, ETriggerEvent::Triggered, this, &ThisClass::PushPressed).GetHandle());
	BindingHandles.Add(Input->BindAction(PushAction, ETriggerEvent::Completed, this, &ThisClass::PushReleased).GetHandle());
	BindingHandles.Add(Input->BindAction(PushAction, ETriggerEvent::Canceled, this, &ThisClass::PushReleased).GetHandle());
	BindingHandles.Add(Input->BindAction(PullAction, ETriggerEvent::Triggered, this, &ThisClass::PullPressed).GetHandle());
	BindingHandles.Add(Input->BindAction(PullAction, ETriggerEvent::Completed, this, &ThisClass::PullReleased).GetHandle());
	BindingHandles.Add(Input->BindAction(PullAction, ETriggerEvent::Canceled, this, &ThisClass::PullReleased).GetHandle());
}

void UAimControlComponent::RemoveBindings()
{
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = BoundSubsystem.Get())
	{
		if (BoundMapping.IsValid())
		{
			Subsystem->RemoveMappingContext(BoundMapping.Get());
		}
	}
	BoundSubsystem.Reset();
	if (UEnhancedInputComponent* Input = BoundInput.Get())
	{
		for (uint32 Handle : BindingHandles)
		{
			Input->RemoveBindingByHandle(Handle);
		}
	}
	BindingHandles.Reset();
	BoundInput.Reset();
	BoundPushAction.Reset();
	BoundPullAction.Reset();
	BoundMapping.Reset();
	bPushHeld = false;
	bPullHeld = false;
}

void UAimControlComponent::PushPressed() { bPushHeld = true; }
void UAimControlComponent::PushReleased() { bPushHeld = false; }
void UAimControlComponent::PullPressed() { bPullHeld = true; }
void UAimControlComponent::PullReleased() { bPullHeld = false; }

void UAimControlComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UAimControlComponent, ControlledActor, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UAimControlComponent, PushAction, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UAimControlComponent, PullAction, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UAimControlComponent, ControlMapping, COND_OwnerOnly);
}
