#include "Domain/DomainExteriorActor.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DomainExteriorActor)

DEFINE_LOG_CATEGORY_STATIC(LogDomainExterior, Log, All);

ADomainExteriorActor::ADomainExteriorActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	RootScene = CreateDefaultSubobject<USceneComponent>(TEXT("RootScene"));
	RootComponent = RootScene;

	ExteriorMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ExteriorMesh"));
	ExteriorMesh->SetupAttachment(RootScene);
	ExteriorMesh->SetMobility(EComponentMobility::Movable);
	ExteriorMesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);

	BoundaryRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BoundaryRingMesh"));
	BoundaryRingMesh->SetupAttachment(RootScene);
	BoundaryRingMesh->SetMobility(EComponentMobility::Movable);
	BoundaryRingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BoundaryRingMesh->SetCastShadow(false);

	Tags.AddUnique(TEXT("IgnoreCameraCollision"));
}

void ADomainExteriorActor::BeginPlay()
{
	Super::BeginPlay();

	// 领域外部结界始终忽略相机碰撞探测，防止展开/存在期间遮挡 CameraBoom 将镜头推近角色。
	if (ExteriorMesh != nullptr)
	{
		ExteriorMesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	}
	Tags.AddUnique(TEXT("IgnoreCameraCollision"));

	CacheTargetTransform();
	EnsureDynamicMaterials();
	BeginExpand();
}

void ADomainExteriorActor::BeginExpand()
{
	CacheTargetTransform();
	EnsureDynamicMaterials();

	CurrentPhase = EDomainExteriorPhase::Expanding;
	PhaseElapsed = 0.0f;
	DissolveAmount = 0.0f;

	if (ExteriorMesh != nullptr)
	{
		ExteriorMesh->SetHiddenInGame(false);
	}
	if (BoundaryRingMesh != nullptr)
	{
		BoundaryRingMesh->SetHiddenInGame(BoundaryRingMesh->GetStaticMesh() == nullptr);
	}

	ApplyAnimationAlpha(0.0f, true);
	UE_LOGF(LogDomainExterior, Verbose, "ADomainExteriorActor::BeginExpand Actor=%ls Mode=%d",
		*GetNameSafe(this), static_cast<int32>(PresentationMode));
}

void ADomainExteriorActor::BeginCollapse()
{
	if (CurrentPhase == EDomainExteriorPhase::Collapsing || CurrentPhase == EDomainExteriorPhase::Collapsed)
	{
		return;
	}

	CacheTargetTransform();
	EnsureDynamicMaterials();

	CurrentPhase = EDomainExteriorPhase::Collapsing;
	PhaseElapsed = 0.0f;

	// 坍塌瞬间立即关闭碰撞，避免返程传送或主世界玩家被正在消散的结界阻挡。
	if (bDisableCollisionDuringCollapse && ExteriorMesh != nullptr)
	{
		ExteriorMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}

	ApplyAnimationAlpha(0.0f, false);
	UE_LOGF(LogDomainExterior, Log, "ADomainExteriorActor::BeginCollapse Actor=%ls Mode=%d DisableCollision=%d",
		*GetNameSafe(this), static_cast<int32>(PresentationMode), bDisableCollisionDuringCollapse ? 1 : 0);
}

void ADomainExteriorActor::SetCrackIntensity(float InCrackAlpha)
{
	CrackIntensity = FMath::Clamp(InCrackAlpha, 0.0f, 1.0f);
	EnsureDynamicMaterials();

	const float RingAlpha = (CurrentPhase == EDomainExteriorPhase::Collapsed) ? 0.0f : 1.0f;
	PushMaterialParameters(RingAlpha);
}

void ADomainExteriorActor::ApplyPhaseState(EDomainExteriorPhase NewPhase, float InCrackAlpha)
{
	SetCrackIntensity(InCrackAlpha);

	switch (NewPhase)
	{
	case EDomainExteriorPhase::Expanding:
		if (CurrentPhase != EDomainExteriorPhase::Expanding && CurrentPhase != EDomainExteriorPhase::Active)
		{
			BeginExpand();
		}
		break;

	case EDomainExteriorPhase::Active:
		CacheTargetTransform();
		EnsureDynamicMaterials();
		CurrentPhase = EDomainExteriorPhase::Active;
		DissolveAmount = 0.0f;
		ApplyAnimationAlpha(1.0f, true);
		break;

	case EDomainExteriorPhase::Collapsing:
		BeginCollapse();
		break;

	case EDomainExteriorPhase::Collapsed:
		BeginCollapse();
		CurrentPhase = EDomainExteriorPhase::Collapsed;
		DissolveAmount = 1.0f;
		ApplyAnimationAlpha(1.0f, false);
		if (ExteriorMesh != nullptr)
		{
			ExteriorMesh->SetHiddenInGame(true);
		}
		if (BoundaryRingMesh != nullptr)
		{
			BoundaryRingMesh->SetHiddenInGame(true);
		}
		break;

	default:
		break;
	}
}

void ADomainExteriorActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (DeltaTime <= 0.0f)
	{
		return;
	}

	if (CurrentPhase == EDomainExteriorPhase::Expanding)
	{
		PhaseElapsed += DeltaTime;
		const float Alpha = (ExpandDuration > KINDA_SMALL_NUMBER) ? FMath::Clamp(PhaseElapsed / ExpandDuration, 0.0f, 1.0f) : 1.0f;
		ApplyAnimationAlpha(Alpha, true);

		if (Alpha >= 1.0f)
		{
			CurrentPhase = EDomainExteriorPhase::Active;
		}
	}
	else if (CurrentPhase == EDomainExteriorPhase::Collapsing)
	{
		PhaseElapsed += DeltaTime;
		const float Alpha = (CollapseDuration > KINDA_SMALL_NUMBER) ? FMath::Clamp(PhaseElapsed / CollapseDuration, 0.0f, 1.0f) : 1.0f;
		ApplyAnimationAlpha(Alpha, false);

		if (Alpha >= 1.0f)
		{
			CurrentPhase = EDomainExteriorPhase::Collapsed;
			if (ExteriorMesh != nullptr)
			{
				ExteriorMesh->SetHiddenInGame(true);
			}
			if (BoundaryRingMesh != nullptr)
			{
				BoundaryRingMesh->SetHiddenInGame(true);
			}
		}
	}
}

void ADomainExteriorActor::CacheTargetTransform()
{
	if (bTargetTransformCached || ExteriorMesh == nullptr)
	{
		return;
	}

	TargetMeshRelativeLocation = ExteriorMesh->GetRelativeLocation();
	TargetMeshRelativeScale = ExteriorMesh->GetRelativeScale3D();
	bTargetTransformCached = true;
}

void ADomainExteriorActor::EnsureDynamicMaterials()
{
	if (ExteriorMesh != nullptr && ExteriorDynamicMaterials.IsEmpty())
	{
		const int32 NumMaterials = ExteriorMesh->GetNumMaterials();
		ExteriorDynamicMaterials.Reserve(NumMaterials);
		for (int32 Index = 0; Index < NumMaterials; ++Index)
		{
			if (UMaterialInterface* BaseMaterial = ExteriorMesh->GetMaterial(Index))
			{
				if (UMaterialInstanceDynamic* MID = ExteriorMesh->CreateDynamicMaterialInstance(Index, BaseMaterial))
				{
					ExteriorDynamicMaterials.Add(MID);
				}
			}
		}
	}

	if (BoundaryRingMesh != nullptr && RingDynamicMaterial == nullptr && BoundaryRingMesh->GetStaticMesh() != nullptr)
	{
		if (UMaterialInterface* RingBase = BoundaryRingMesh->GetMaterial(0))
		{
			RingDynamicMaterial = BoundaryRingMesh->CreateDynamicMaterialInstance(0, RingBase);
		}
	}
}

void ADomainExteriorActor::ApplyAnimationAlpha(float Alpha, bool bExpanding)
{
	const float ClampedAlpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
	const float EaseOut = 1.0f - FMath::Pow(1.0f - ClampedAlpha, 3.0f);
	const float EaseIn = ClampedAlpha * ClampedAlpha;

	if (ExteriorMesh != nullptr)
	{
		if (PresentationMode == EDomainExteriorPresentationMode::ExpandSphere)
		{
			if (bExpanding)
			{
				const float ScaleRatio = FMath::Lerp(InitialSphereScaleRatio, 1.0f, EaseOut);
				ExteriorMesh->SetRelativeScale3D(TargetMeshRelativeScale * ScaleRatio);
				ExteriorMesh->SetRelativeLocation(TargetMeshRelativeLocation);
				DissolveAmount = 0.0f;
			}
			else
			{
				const float ExpandBurst = 1.0f + 0.06f * ClampedAlpha;
				ExteriorMesh->SetRelativeScale3D(TargetMeshRelativeScale * ExpandBurst);
				DissolveAmount = ClampedAlpha;
			}
		}
		else
		{
			if (bExpanding)
			{
				const float CurrentZOffset = FMath::Lerp(RiseStartZOffset, 0.0f, EaseOut);
				ExteriorMesh->SetRelativeLocation(TargetMeshRelativeLocation + FVector(0.0, 0.0, CurrentZOffset));
				ExteriorMesh->SetRelativeScale3D(TargetMeshRelativeScale);
				DissolveAmount = 0.0f;
			}
			else
			{
				const float CurrentZOffset = FMath::Lerp(0.0f, RiseStartZOffset, EaseIn);
				ExteriorMesh->SetRelativeLocation(TargetMeshRelativeLocation + FVector(0.0, 0.0, CurrentZOffset));
				DissolveAmount = ClampedAlpha;
			}
		}
	}

	const float RingAlpha = bExpanding ? EaseOut : (1.0f - ClampedAlpha);
	PushMaterialParameters(RingAlpha);
}

void ADomainExteriorActor::PushMaterialParameters(float RingAlpha)
{
	for (UMaterialInstanceDynamic* MID : ExteriorDynamicMaterials)
	{
		if (MID == nullptr)
		{
			continue;
		}
		if (!CrackParameterName.IsNone())
		{
			MID->SetScalarParameterValue(CrackParameterName, CrackIntensity);
		}
		if (!DissolveParameterName.IsNone())
		{
			MID->SetScalarParameterValue(DissolveParameterName, DissolveAmount);
		}
	}

	if (RingDynamicMaterial != nullptr && !RingOpacityParameterName.IsNone())
	{
		RingDynamicMaterial->SetScalarParameterValue(RingOpacityParameterName, FMath::Clamp(RingAlpha, 0.0f, 1.0f));
	}
}
