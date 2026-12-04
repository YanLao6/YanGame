#include "Hero/HeroPawn.h"

#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cosmetics/ModularPawnComponent_CharacterParts.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "Hero/CharacterAnimationInstance.h"
#include "MoverComponent.h"
#include "MoverLayeredMove/GrapplingMoveLogic.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeroPawn)

AHeroPawn::AHeroPawn(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = false;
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
	FirstPersonMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);

	GameplayCamera = CreateDefaultSubobject<UGameplayCameraComponent>(TEXT("GameplayCamera"));
	GameplayCamera->SetupAttachment(Capsule);
	GameplayCamera->bRunStandaloneCameraSystem = false;
	GameplayCamera->bAutoActivate = false;
}

void AHeroPawn::BeginPlay()
{
	Super::BeginPlay();

	if (UMoverComponent* Mover = FindComponentByClass<UMoverComponent>())
	{
		// 注册的 Move Logic 由同一 Pawn 的 Mover 组件持有和销毁。
		UGrappleLayeredMoveLogic::RegisterWithMover(Mover);
	}

	SetupFirstPersonMeshFollower();
	if (UModularPawnComponent_CharacterParts* Parts = FindComponentByClass<UModularPawnComponent_CharacterParts>())
	{
		CharacterPartsComp = Parts;
		Parts->OnCharacterPartsChanged.AddUniqueDynamic(this, &ThisClass::HandleCharacterPartsChanged);
	}

	if (CameraStateComponent)
	{
		CameraStateComponent->RefreshPerspectiveVisuals();
	}
}

void AHeroPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UModularPawnComponent_CharacterParts* Parts = CharacterPartsComp.Get())
	{
		Parts->OnCharacterPartsChanged.RemoveDynamic(this, &ThisClass::HandleCharacterPartsChanged);
	}
	SetADS(false);
	Super::EndPlay(EndPlayReason);
}

void AHeroPawn::SetThirdPerson(bool bInThirdPerson)
{
	if (CameraStateComponent)
	{
		CameraStateComponent->SetPreferredPerspective(bInThirdPerson ? ECameraPerspective::ThirdPerson : ECameraPerspective::FirstPerson);
	}
}

void AHeroPawn::TogglePersonPerspective()
{
	if (CameraStateComponent)
	{
		CameraStateComponent->TogglePreferredPerspective();
	}
}

void AHeroPawn::SetADS(bool bInADS)
{
	if (CameraStateComponent)
	{
		CameraStateComponent->SetADS(bInADS);
	}
}

float AHeroPawn::GetADSAlpha() const
{
	return CameraStateComponent ? CameraStateComponent->GetADSAlpha() : 0.0f;
}

float AHeroPawn::GetStanceCameraOffsetZ() const
{
	return CameraStateComponent ? CameraStateComponent->GetStanceCameraOffsetZ() : 0.0f;
}

bool AHeroPawn::IsFirstPersonView() const
{
	return CameraStateComponent && CameraStateComponent->GetLocalViewingPerspective() == ECameraPerspective::FirstPerson;
}

USkeletalMeshComponent* AHeroPawn::GetThirdPersonMesh() const
{
	return SkeletalMesh;
}

USkeletalMeshComponent* AHeroPawn::GetFirstPersonMesh() const
{
	return FirstPersonMesh;
}

FName AHeroPawn::GetFirstPersonEyeSocketName() const
{
	return FirstPersonEyeSocketName;
}

void AHeroPawn::OnPerspectiveVisualsApplied(ECameraPerspective LocalViewingPerspective)
{
	// 派生角色蓝图或子类可在此响应视觉刷新
}

void AHeroPawn::HandleCharacterPartsChanged(UModularPawnComponent_CharacterParts* ComponentWithChangedParts)
{
	if (CameraStateComponent)
	{
		CameraStateComponent->RefreshPerspectiveVisuals();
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
