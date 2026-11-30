#include "Hero/HeroPawn.h"

#include "AbilitySystemComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cosmetics/ModularPawnComponent_CharacterParts.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Hero/CharacterAnimationInstance.h"
#include "MoverLayeredMove/GrapplingMoveLogic.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeroPawn)

AHeroPawn::AHeroPawn(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	SetReplicateMovement(true);
	SetPhysicsReplicationMode(EPhysicsReplicationMode::Resimulation);
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	Capsule->SetEnableGravity(true);
	Capsule->SetSimulatePhysics(true);
	Capsule->SetUpdateKinematicFromSimulation(true);

	NetworkPhysicsSettingsComponent = CreateDefaultSubobject<UNetworkPhysicsSettingsComponent>(TEXT("NetworkPhysicsSettingsComponent"));

	SkeletalMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkeletalMesh"));
	SkeletalMesh->SetupAttachment(Capsule);
	SkeletalMesh->SetAnimInstanceClass(UCharacterAnimationInstance::StaticClass());
	SkeletalMesh->SetCastHiddenShadow(true);
	SkeletalMesh->SetCollisionProfileName(TEXT("YanPawnMesh"));
	SkeletalMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

	FirstPersonMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("FirstPersonMesh"));
	FirstPersonMesh->SetupAttachment(Capsule);
	FirstPersonMesh->SetOnlyOwnerSee(true);
	FirstPersonMesh->SetCastShadow(false);
	FirstPersonMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(Capsule);
	CameraBoom->bUsePawnControlRotation = true;
	CameraBoom->bDoCollisionTest = true;
	CameraBoom->bEnableCameraLag = false;

	GameplayCamera = CreateDefaultSubobject<UGameplayCameraComponent>(TEXT("GameplayCamera"));
	GameplayCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	GameplayCamera->SetAutoActivate(false);

	FirstPersonCamera = CreateDefaultSubobject<UGameplayCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCamera->SetupAttachment(FirstPersonMesh, TEXT("FPCamera"));
	FirstPersonCamera->SetAutoActivate(false);
	FirstPersonCamera->SetUsingAbsoluteRotation(true);
}

void AHeroPawn::BeginPlay()
{
	Super::BeginPlay();

	if (UMoverComponent* Mover = FindComponentByClass<UMoverComponent>())
	{
		// 注册的 Move Logic 由同一 Pawn 的 Mover 组件持有和销毁。
		UGrappleLayeredMoveLogic::RegisterWithMover(Mover);
		if (UCharacterMoverComponent* Character = Cast<UCharacterMoverComponent>(Mover))
		{
			CharacterMover = Character;
			bCrouchStance = Character->IsCrouching();
			Character->OnStanceChanged.AddUniqueDynamic(this, &ThisClass::HandleStanceChanged);
		}
	}

	SetupFirstPersonMeshFollower();
	if (UModularPawnComponent_CharacterParts* Parts = FindComponentByClass<UModularPawnComponent_CharacterParts>())
	{
		CharacterPartsComp = Parts;
		Parts->OnCharacterPartsChanged.AddUniqueDynamic(this, &ThisClass::HandleCharacterPartsChanged);
	}

	RefreshStanceCameraTarget();
	SetThirdPerson(bThirdPerson);
}

void AHeroPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UCharacterMoverComponent* Character = CharacterMover.Get())
	{
		Character->OnStanceChanged.RemoveDynamic(this, &ThisClass::HandleStanceChanged);
	}
	if (UModularPawnComponent_CharacterParts* Parts = CharacterPartsComp.Get())
	{
		Parts->OnCharacterPartsChanged.RemoveDynamic(this, &ThisClass::HandleCharacterPartsChanged);
	}
	SetADS(false);
	Super::EndPlay(EndPlayReason);
}

void AHeroPawn::NotifyRestarted()
{
	Super::NotifyRestarted();
	SetThirdPerson(bThirdPerson);
}

void AHeroPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	RefreshStanceCameraTarget();
	CurrentCameraOffsetZ = FMath::FInterpTo(CurrentCameraOffsetZ, TargetCameraOffsetZ, DeltaSeconds, CrouchCameraBlendSpeed);
	CameraBoom->SocketOffset = CameraSocketOffset + FVector(0.0, 0.0, CurrentCameraOffsetZ);
	CurrentADSAlpha = FMath::FInterpTo(CurrentADSAlpha, TargetADSAlpha, DeltaSeconds, ADSBlendSpeed);
	if (TargetADSAlpha > 0.f)
	{
		RefreshADSTag();
	}

	if (!bThirdPerson && FirstPersonCamera->IsActive())
	{
		FirstPersonCamera->SetWorldRotation(GetControlRotation());
	}
}

void AHeroPawn::SetThirdPerson(bool bInThirdPerson)
{
	bThirdPerson = bInThirdPerson;
	FirstPersonMesh->SetVisibility(!bThirdPerson);
	SkeletalMesh->SetOwnerNoSee(!bThirdPerson);
	CameraBoom->TargetArmLength = ThirdPersonArmLength;
	CameraBoom->SocketOffset = CameraSocketOffset + FVector(0.0, 0.0, CurrentCameraOffsetZ);
	ApplyPerspectiveToCharacterParts();
	ActivateGameplayCamera();
}

void AHeroPawn::TogglePersonPerspective()
{
	SetThirdPerson(!bThirdPerson);
}

void AHeroPawn::ActivateGameplayCamera()
{
	APlayerController* PC = GetController<APlayerController>();
	if (!PC || !PC->IsLocalController())
	{
		return;
	}

	UGameplayCameraComponent* ActiveCamera = bThirdPerson ? GameplayCamera.Get() : FirstPersonCamera.Get();
	UGameplayCameraComponent* InactiveCamera = bThirdPerson ? FirstPersonCamera.Get() : GameplayCamera.Get();
	InactiveCamera->Deactivate();
	if (!bThirdPerson)
	{
		FirstPersonCamera->SetWorldRotation(GetControlRotation());
	}
	ActiveCamera->ActivateCameraForPlayerController(PC);
}

void AHeroPawn::ApplyPerspectiveToCharacterParts()
{
	const UModularPawnComponent_CharacterParts* Parts = CharacterPartsComp.Get();
	if (!Parts)
	{
		return;
	}

	for (AActor* PartActor : Parts->GetCharacterPartActors())
	{
		if (IsValid(PartActor))
		{
			TInlineComponentArray<UPrimitiveComponent*> Primitives(PartActor);
			for (UPrimitiveComponent* Primitive : Primitives)
			{
				Primitive->SetOwnerNoSee(!bThirdPerson);
				Primitive->SetCastHiddenShadow(true);
			}
		}
	}
}

void AHeroPawn::HandleCharacterPartsChanged(UModularPawnComponent_CharacterParts* ComponentWithChangedParts)
{
	ApplyPerspectiveToCharacterParts();
}

void AHeroPawn::SetADS(bool bInADS)
{
	TargetADSAlpha = bInADS ? 1.f : 0.f;
	RefreshADSTag();
}

void AHeroPawn::RefreshADSTag()
{
	UAbilitySystemComponent* DesiredASC = TargetADSAlpha > 0.f ? GetAbilitySystemComponent() : nullptr;
	UAbilitySystemComponent* PreviousASC = TaggedAbilitySystem.Get();
	if (DesiredASC == PreviousASC)
	{
		return;
	}

	// 标签由 EquipManager 注册，Pawn 只拥有自己增加的一层计数。
	static const FGameplayTag SteadyAimingTag = FGameplayTag::RequestGameplayTag(TEXT("EM.Weapon.SteadyAimingCamera"), false);
	if (!SteadyAimingTag.IsValid())
	{
		return;
	}
	if (PreviousASC)
	{
		PreviousASC->RemoveLooseGameplayTag(SteadyAimingTag);
	}
	TaggedAbilitySystem = DesiredASC;
	if (DesiredASC)
	{
		DesiredASC->AddLooseGameplayTag(SteadyAimingTag);
	}
}

USkeletalMeshComponent* AHeroPawn::GetGameplayMesh_Implementation()
{
	return SkeletalMesh;
}

void AHeroPawn::SetupFirstPersonMeshFollower()
{
	if (!FirstPersonMesh->GetSkeletalMeshAsset())
	{
		FirstPersonMesh->SetSkeletalMeshAsset(SkeletalMesh->GetSkeletalMeshAsset());
	}
	FirstPersonMesh->SetRelativeTransform(SkeletalMesh->GetRelativeTransform());
	FirstPersonMesh->SetLeaderPoseComponent(SkeletalMesh);
}

void AHeroPawn::HandleStanceChanged(EStanceMode OldStance, EStanceMode NewStance)
{
	bCrouchStance = NewStance == EStanceMode::Crouch;
	RefreshStanceCameraTarget();
}

void AHeroPawn::RefreshStanceCameraTarget()
{
	static const FName SlidingMode(TEXT("Sliding"));
	const UCharacterMoverComponent* Mover = CharacterMover.Get();
	const bool bSliding = Mover && Mover->GetMovementModeName() == SlidingMode;
	TargetCameraOffsetZ = (bCrouchStance || bSliding) ? CrouchCameraOffsetZ : 0.f;
}
