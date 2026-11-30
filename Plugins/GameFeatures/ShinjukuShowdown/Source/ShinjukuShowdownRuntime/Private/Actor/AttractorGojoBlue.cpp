#include "Actor/AttractorGojoBlue.h"

#include "Components/OrbChargeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/AimControlComponent.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "ChaosMover/Backends/ChaosMoverBackendComponent.h"
#include "Engine/World.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "MoverMode/Attraction/YanAttractionState.h"
#include "MoverMode/Attraction/ChaosAttractionMode.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AttractorGojoBlue)

AAttractorGojoBlue::AAttractorGojoBlue()
{
	MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MeshComp"));
	MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MeshComp->SetCastShadow(false);
	CaptureSphere = CreateDefaultSubobject<USphereComponent>(TEXT("CaptureSphere"));
	CaptureSphere->InitSphereRadius(20.0f);
	CaptureSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CaptureSphere->SetCollisionObjectType(ECC_WorldDynamic);
	CaptureSphere->SetCollisionResponseToAllChannels(ECR_Ignore);
	CaptureSphere->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	CaptureSphere->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
	CaptureSphere->SetGenerateOverlapEvents(true);
	SetRootComponent(CaptureSphere);
	MeshComp->SetupAttachment(CaptureSphere);
	ChargeComponent = CreateDefaultSubobject<UOrbChargeComponent>(TEXT("ChargeComponent"));
	SetNetUpdateFrequency(60.0f);
}

void AAttractorGojoBlue::BeginPlay()
{
	Super::BeginPlay();
	ChargeComponent->InitializeVisual(MeshComp, ScaleRange, TierSounds);
	CaptureSphere->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandlePawnOverlap);
}

float AAttractorGojoBlue::GetAttractRadius_Implementation() const
{
	return FMath::Lerp(AttractRadiusRange.X, AttractRadiusRange.Y, ChargeComponent->GetChargeAlpha());
}

bool AAttractorGojoBlue::Launch(float ChargeAlpha)
{
	if (!HasAuthority() || bLaunched || !GetInstigator() || !GetInstigator()->FindComponentByClass<UChaosMoverBackendComponent>() || !FMath::IsFinite(ChargeAlpha))
	{
		return false;
	}
	AimControl = UAimControlComponent::FindOrAdd(GetInstigator());
	if (!AimControl || !AimControl->StartControl(this, PushAction, PullAction, ControlMappingContext))
	{
		return false;
	}
	const float Alpha = FMath::Clamp(ChargeAlpha, 0.0f, 1.0f);
	ChargeComponent->AuthSetCharge(Alpha, FMath::FloorToInt(Alpha * 2.0f));
	MaximumSpeed       = FMath::Max(FMath::Lerp(MaxSpeedRange.X, MaxSpeedRange.Y, Alpha), 0.0f);
	FlightAcceleration = FMath::Max(FMath::Lerp(AccelerationRange.X, AccelerationRange.Y, Alpha), 0.0f);
	FlightDirection    = GetActorForwardVector();
	bLaunched          = true;
	bAutonomous        = false;
	DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	SetLifeSpan(FMath::Max(FMath::Lerp(LifetimeRange.X, LifetimeRange.Y, Alpha), 0.01f));
	CaptureSphere->IgnoreActorWhenMoving(GetInstigator(), true);
	CaptureSphere->SetSphereRadius(FMath::Max(FMath::Lerp(CollisionRadiusRange.X, CollisionRadiusRange.Y, Alpha), 1.0f));
	CaptureSphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	SetActorTickEnabled(true);
	ForceNetUpdate();
	return true;
}

void AAttractorGojoBlue::ReleaseControl()
{
	if (!HasAuthority() || !IsAimControlled())
	{
		return;
	}
	if (UMoverComponent* Mover = CapturedMover.Get())
	{
		FlightVelocity = Mover->GetVelocity();
	}
	if (!FlightVelocity.IsNearlyZero())
	{
		FlightDirection = FlightVelocity.GetSafeNormal();
	}
	bAutonomous = true;
	if (AimControl)
	{
		AimControl->StopControl(this);
	}
	UpdateCapturedMovement(GetActorLocation());
	ForceNetUpdate();
}

void AAttractorGojoBlue::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority() || !bLaunched || DeltaSeconds <= 0.0f)
	{
		return;
	}
	if (!IsValid(GetInstigator()) || (bHasCapturedPawn && !CapturedMover.IsValid()))
	{
		Destroy();
		return;
	}
	FVector TargetLocation = GetActorLocation();
	if (bAutonomous)
	{
		if (!CapturedMover.IsValid())
		{
			const float Speed = FMath::Min(FlightVelocity.Size() + FlightAcceleration * DeltaSeconds, MaximumSpeed);
			FlightVelocity    = FlightDirection * Speed;
		}
	}
	else if (!AimControl || !AimControl->UpdateTarget(DeltaSeconds, GetActorLocation(), TargetLocation))
	{
		// 输入尚未抵达时保持当前目标，不使用身体朝向替代玩家视角。
		return;
	}

	if (CapturedMover.IsValid())
	{
		ControlRefreshElapsed += DeltaSeconds;
		if (!bAutonomous && ControlRefreshElapsed >= AttractionRefreshInterval)
		{
			ControlRefreshElapsed = 0.0f;
			UpdateCapturedMovement(TargetLocation);
		}
		return;
	}

	const FVector OldLocation = GetActorLocation();
	if (!bAutonomous)
	{
		const FVector DesiredVelocity = (TargetLocation - OldLocation).GetClampedToMaxSize(MaximumSpeed * DeltaSeconds) / DeltaSeconds;
		FlightVelocity                = FMath::VInterpConstantTo(FlightVelocity, DesiredVelocity, DeltaSeconds, FlightAcceleration);
	}
	SetActorLocation(OldLocation + FlightVelocity * DeltaSeconds, true);
	if (!CapturedMover.IsValid())
	{
		FlightVelocity = (GetActorLocation() - OldLocation) / DeltaSeconds;
		if (!FlightVelocity.IsNearlyZero())
		{
			FlightDirection = FlightVelocity.GetSafeNormal();
		}
	}
}

void AAttractorGojoBlue::HandlePawnOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	APawn* Pawn = Cast<APawn>(OtherActor);
	if (!HasAuthority() || !bLaunched || bHasCapturedPawn || !Pawn || Pawn == GetInstigator())
	{
		return;
	}
	UMoverComponent* Mover = Pawn->FindComponentByClass<UMoverComponent>();
	if (!Mover || !Pawn->FindComponentByClass<UChaosMoverBackendComponent>() || !Mover->FindMovementMode(UChaosAttractionMode::StaticClass()))
	{
		return;
	}
	CapturedMover = Mover;
	if (!UpdateCapturedMovement(GetActorLocation()))
	{
		CapturedMover.Reset();
		return;
	}
	bHasCapturedPawn = true;
	CaptureSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AttachToComponent(Pawn->GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
}

bool AAttractorGojoBlue::UpdateCapturedMovement(FVector TargetLocation)
{
	UMoverComponent* Mover = CapturedMover.Get();
	if (!Mover)
	{
		return false;
	}
	FYanAttractionSettings Settings;
	Settings.SourceId       = static_cast<int32>(GetUniqueID());
	Settings.UpdateSequence = ++ControlSequence;
	Settings.bDirectControl = true;
	Settings.bAutonomous    = bAutonomous;
	// 目标点针对球，挂接偏移须换算为 Pawn 的目标位置。
	Settings.Location       = TargetLocation - (GetActorLocation() - Mover->GetOwner()->GetActorLocation());
	Settings.CenterVelocity = FlightDirection;
	Settings.DirectVelocity = FlightVelocity;
	Settings.PullSpeed      = MaximumSpeed;
	Settings.Acceleration   = FlightAcceleration;
	Settings.Radius         = 1.0f;
	Settings.InnerRadius    = 0.0f;
	Settings.DurationMs     = bAutonomous ? FMath::Max(GetLifeSpan(), 0.01f) * 1000.0f : FMath::Max(AttractionRefreshInterval, 0.01f) * 5000.0f;
	return UMoverAuthorityLibrary::RefreshRadialAttraction(Mover, Settings, false);
}

void AAttractorGojoBlue::ReleaseCapturedPawn()
{
	if (UMoverComponent* Mover = CapturedMover.Get())
	{
		FYanAttractionSettings Settings;
		Settings.SourceId       = static_cast<int32>(GetUniqueID());
		Settings.UpdateSequence = ++ControlSequence;
		Settings.Radius         = 0.0f;
		UMoverAuthorityLibrary::RefreshRadialAttraction(Mover, Settings, false);
	}
	CapturedMover.Reset();
}

void AAttractorGojoBlue::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		if (AimControl)
		{
			AimControl->StopControl(this);
		}
		ReleaseCapturedPawn();
	}
	Super::EndPlay(EndPlayReason);
}

void AAttractorGojoBlue::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AAttractorGojoBlue, bLaunched);
	DOREPLIFETIME(AAttractorGojoBlue, bAutonomous);
}
