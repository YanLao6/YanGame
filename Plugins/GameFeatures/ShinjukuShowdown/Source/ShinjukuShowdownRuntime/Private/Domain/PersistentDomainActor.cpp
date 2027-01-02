#include "Domain/PersistentDomainActor.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AttributeSets/YanHealthSet.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "Domain/DomainExpansionTypes.h"
#include "Domain/DomainExteriorActor.h"
#include "Domain/DomainShadowFilterCameraModifier.h"
#include "Domain/LevelInstanceDefinition.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpectatorPawn.h"
#include "MoverComponent.h"
#include "MoverEffect/YanTeleportEffect.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "Net/UnrealNetwork.h"
#include "Tickable.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PersistentDomainActor)

DEFINE_LOG_CATEGORY_STATIC(LogPersistentDomain, Log, All);

namespace
{
	float GetPawnCapsuleHalfHeight(const APawn* Pawn)
	{
		if (!IsValid(Pawn))
		{
			return 88.0f;
		}
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn->GetRootComponent()))
		{
			return FMath::Max(Capsule->GetScaledCapsuleHalfHeight(), 20.0f);
		}
		const float SimpleHalfHeight = Pawn->GetSimpleCollisionHalfHeight();
		return SimpleHalfHeight > KINDA_SMALL_NUMBER ? SimpleHalfHeight : 88.0f;
	}

	float GetPawnCapsuleRadius(const APawn* Pawn)
	{
		if (!IsValid(Pawn))
		{
			return 34.0f;
		}
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn->GetRootComponent()))
		{
			return FMath::Max(Capsule->GetScaledCapsuleRadius(), 10.0f);
		}
		const float SimpleRadius = Pawn->GetSimpleCollisionRadius();
		return SimpleRadius > KINDA_SMALL_NUMBER ? SimpleRadius : 34.0f;
	}

	bool IsPawnAliveForTransition(APawn* Pawn)
	{
		if (!IsValid(Pawn) || Pawn->IsA<ASpectatorPawn>())
		{
			return false;
		}
		if (UAbilitySystemComponent* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn))
		{
			if (ASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute())
			    && ASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()) <= 0.0f)
			{
				return false;
			}
		}
		return true;
	}

	bool IsMainWorldEnvironmentComponent(const UActorComponent* Component)
	{
		return Component != nullptr
		       && (Component->IsA<UDirectionalLightComponent>()
		           || Component->IsA<USkyLightComponent>()
		           || Component->IsA<USkyAtmosphereComponent>()
		           || Component->IsA<UExponentialHeightFogComponent>()
		           || Component->IsA<UVolumetricCloudComponent>());
	}

	bool IsInteriorEnvironmentComponent(const UActorComponent* Component)
	{
		return Component != nullptr && Component->IsA<ULightComponent>();
	}

	const APawn* ResolveAvatarPawn(const AActor* Actor)
	{
		if (!IsValid(Actor))
		{
			return nullptr;
		}
		if (const APawn* DirectPawn = Cast<APawn>(Actor))
		{
			return DirectPawn;
		}
		if (UAbilitySystemComponent* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(const_cast<AActor*>(Actor)))
		{
			return Cast<APawn>(ASC->GetAvatarActor());
		}
		return nullptr;
	}
}

APersistentDomainActor::APersistentDomainActor()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicateMovement(false);

	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// 放在 TG_PostPhysics，确保服务端与客户端均基于最新物理仿真位姿判定进出。
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	RootScene = CreateDefaultSubobject<USceneComponent>(TEXT("RootScene"));
	RootComponent = RootScene;

	EditorPreviewSphere = CreateDefaultSubobject<USphereComponent>(TEXT("EditorPreviewSphere"));
	EditorPreviewSphere->SetupAttachment(RootScene);
	EditorPreviewSphere->SetRelativeLocation(ExteriorSphereLocalOffset);
	EditorPreviewSphere->SetSphereRadius(ExteriorSphereRadiusCm, false);
	EditorPreviewSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	EditorPreviewSphere->SetGenerateOverlapEvents(false);
	EditorPreviewSphere->SetHiddenInGame(true);
	EditorPreviewSphere->ShapeColor = FColor(30, 140, 255);
}

void APersistentDomainActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	if (EditorPreviewSphere != nullptr)
	{
		EditorPreviewSphere->SetRelativeLocation(ExteriorSphereLocalOffset);
		EditorPreviewSphere->SetSphereRadius(FMath::Max(ExteriorSphereRadiusCm, 100.0f), false);
	}
}

void APersistentDomainActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(APersistentDomainActor, InteriorOccupants);
}

float APersistentDomainActor::ComputeExteriorSphereSliceRadius(float SphereRadiusCm, float SphereCenterLocalZ, float PointLocalZ)
{
	const double Radius = FMath::Max(static_cast<double>(SphereRadiusCm), 0.0);
	const double DeltaZ = static_cast<double>(PointLocalZ) - static_cast<double>(SphereCenterLocalZ);
	const double SliceSq = Radius * Radius - DeltaZ * DeltaZ;
	if (SliceSq <= 0.0)
	{
		return 0.0f;
	}
	return static_cast<float>(FMath::Sqrt(SliceSq));
}

bool APersistentDomainActor::ShouldEnterFromExterior(
	const FVector& PawnLocation,
	const FVector& ExteriorSphereCenter,
	float          ExteriorSphereRadiusCm,
	float          ExteriorTriggerInsetCm)
{
	const double TriggerRadius = FMath::Max(static_cast<double>(ExteriorSphereRadiusCm) - static_cast<double>(ExteriorTriggerInsetCm), 50.0);
	return FVector::DistSquared(PawnLocation, ExteriorSphereCenter) <= FMath::Square(TriggerRadius);
}

bool APersistentDomainActor::ShouldExitFromInterior(
	const FVector& PawnLocation,
	const FVector& InteriorGroundOrigin,
	float          InteriorExitRadiusCm)
{
	const double ExitRadius = FMath::Max(static_cast<double>(InteriorExitRadiusCm), 100.0);
	return FVector::DistSquared2D(PawnLocation, InteriorGroundOrigin) >= FMath::Square(ExitRadius);
}

FTransform APersistentDomainActor::ComputeExteriorToInteriorTransform(
	const FTransform& PawnTransform,
	const FVector&    ExteriorGroundOrigin,
	const FVector&    ExteriorSphereCenter,
	const FVector&    InteriorGroundOrigin,
	float             InteriorExitRadiusCm,
	float             InteriorEntryInsetCm,
	float             CapsuleHalfHeightCm,
	float             MaxVerticalOffsetCm)
{
	const FVector PawnLoc = PawnTransform.GetLocation();
	FVector       RadialDir2D(PawnLoc.X - ExteriorSphereCenter.X, PawnLoc.Y - ExteriorSphereCenter.Y, 0.0);
	if (!RadialDir2D.Normalize())
	{
		FVector Backward2D = -PawnTransform.GetRotation().GetForwardVector();
		Backward2D.Z = 0.0;
		RadialDir2D = Backward2D.GetSafeNormal();
		if (RadialDir2D.IsNearlyZero())
		{
			RadialDir2D = FVector::ForwardVector;
		}
	}

	const double EntryRadius = FMath::Max(100.0, static_cast<double>(InteriorExitRadiusCm) - static_cast<double>(InteriorEntryInsetCm));
	const double MinLocalZ = FMath::Max(static_cast<double>(CapsuleHalfHeightCm) + 2.0, 20.0);
	const double ClampedMaxZ = FMath::Max(MinLocalZ, static_cast<double>(MaxVerticalOffsetCm));
	const double RelativeZ = FMath::Clamp(PawnLoc.Z - ExteriorGroundOrigin.Z, MinLocalZ, ClampedMaxZ);

	const FVector TargetLoc(
		InteriorGroundOrigin.X + RadialDir2D.X * EntryRadius,
		InteriorGroundOrigin.Y + RadialDir2D.Y * EntryRadius,
		InteriorGroundOrigin.Z + RelativeZ);
	const FRotator PreservedYaw(0.0, PawnTransform.Rotator().Yaw, 0.0);
	return FTransform(PreservedYaw, TargetLoc);
}

FTransform APersistentDomainActor::ComputeInteriorToExteriorTransform(
	const FTransform& PawnTransform,
	const FVector&    ExteriorGroundOrigin,
	const FVector&    ExteriorSphereCenter,
	float             ExteriorSphereRadiusCm,
	float             ExteriorExitOffsetCm,
	const FVector&    InteriorGroundOrigin,
	float             CapsuleHalfHeightCm,
	float             MaxVerticalOffsetCm)
{
	const FVector PawnLoc = PawnTransform.GetLocation();
	FVector       RadialDir2D(PawnLoc.X - InteriorGroundOrigin.X, PawnLoc.Y - InteriorGroundOrigin.Y, 0.0);
	if (!RadialDir2D.Normalize())
	{
		FVector Forward2D = PawnTransform.GetRotation().GetForwardVector();
		Forward2D.Z = 0.0;
		RadialDir2D = Forward2D.GetSafeNormal();
		if (RadialDir2D.IsNearlyZero())
		{
			RadialDir2D = FVector::ForwardVector;
		}
	}

	const double MinLocalZ = FMath::Max(static_cast<double>(CapsuleHalfHeightCm) + 2.0, 20.0);
	const double ClampedMaxZ = FMath::Max(MinLocalZ, static_cast<double>(MaxVerticalOffsetCm));
	const double RelativeZ = FMath::Clamp(PawnLoc.Z - InteriorGroundOrigin.Z, MinLocalZ, ClampedMaxZ);
	const double TargetZ = ExteriorGroundOrigin.Z + RelativeZ;

	const float SphereCenterLocalZ = static_cast<float>(ExteriorSphereCenter.Z - ExteriorGroundOrigin.Z);
	const float SliceRadius = ComputeExteriorSphereSliceRadius(ExteriorSphereRadiusCm, SphereCenterLocalZ, static_cast<float>(RelativeZ));
	const double ExitRadius = static_cast<double>(SliceRadius) + FMath::Max(static_cast<double>(ExteriorExitOffsetCm), 50.0);

	const FVector TargetLoc(
		ExteriorSphereCenter.X + RadialDir2D.X * ExitRadius,
		ExteriorSphereCenter.Y + RadialDir2D.Y * ExitRadius,
		TargetZ);
	const FRotator PreservedYaw(0.0, PawnTransform.Rotator().Yaw, 0.0);
	return FTransform(PreservedYaw, TargetLoc);
}

bool APersistentDomainActor::ContainsOccupant(const AActor* Actor) const
{
	const APawn* TargetPawn = ResolveAvatarPawn(Actor);
	if (!TargetPawn)
	{
		return false;
	}
	return InteriorOccupants.ContainsByPredicate([TargetPawn](const TObjectPtr<APawn>& Occupant)
	{
		return Occupant.Get() == TargetPawn;
	});
}

FVector APersistentDomainActor::GetExteriorSphereCenter() const
{
	return GetActorLocation() + GetActorQuat().RotateVector(ExteriorSphereLocalOffset);
}

FVector APersistentDomainActor::GetInteriorGroundOrigin() const
{
	if (bHasCachedInteriorOrigin)
	{
		return CachedInteriorGroundOrigin;
	}
	return GetActorLocation() + InteriorWorldOffset;
}

bool APersistentDomainActor::ShouldBlackoutCameraAtLocation(const FVector& CameraLocation) const
{
	if (!bBlackoutCameraInsideExteriorSphere)
	{
		return false;
	}
	const double BlackoutRadius = FMath::Max(
		static_cast<double>(ExteriorSphereRadiusCm) + static_cast<double>(CameraBlackoutMarginCm),
		50.0);
	return FVector::DistSquared(CameraLocation, GetExteriorSphereCenter()) <= FMath::Square(BlackoutRadius);
}

bool APersistentDomainActor::AreActorsInSameDomainSpace(UWorld* World, const AActor* Source, const AActor* Target)
{
	if (!World || !IsValid(Source) || !IsValid(Target))
	{
		return true;
	}

	const APersistentDomainActor* SourceDomain = nullptr;
	const APersistentDomainActor* TargetDomain = nullptr;
	for (TActorIterator<APersistentDomainActor> It(World); It; ++It)
	{
		const APersistentDomainActor* DomainActor = *It;
		if (!IsValid(DomainActor))
		{
			continue;
		}
		if (!SourceDomain && DomainActor->ContainsOccupant(Source))
		{
			SourceDomain = DomainActor;
		}
		if (!TargetDomain && DomainActor->ContainsOccupant(Target))
		{
			TargetDomain = DomainActor;
		}
	}
	return SourceDomain == TargetDomain;
}

/**
 * 在 UWorld::Tick 的 FTickableGameObject::TickObjects 阶段（严格位于 TG_PostPhysics 与 ChaosMover FinalizeFrame 之后，
 * 且位于 StartAsyncSendAllEndOfFrameUpdates 与 UpdateCameraManager 之前）同步驱动本地光照隔离与 CameraCut，
 * 消除跨空间瞬移当帧的 1 帧串光与未切镜闪屏。
 */
class APersistentDomainActor::FPreCameraPresentationTicker final : public FTickableGameObject
{
public:
	explicit FPreCameraPresentationTicker(APersistentDomainActor* InOwner)
		: Owner(InOwner)
	{
	}

	//~Begin FTickableGameObject Interface
	virtual void Tick(float DeltaTime) override
	{
		if (APersistentDomainActor* DomainActor = Owner.Get(); IsValid(DomainActor))
		{
			DomainActor->TickLocalPresentation();
		}
	}

	virtual TStatId GetStatId() const override
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(FPersistentDomainPreCameraTicker, STATGROUP_Tickables);
	}

	virtual UWorld* GetTickableGameObjectWorld() const override
	{
		const APersistentDomainActor* DomainActor = Owner.Get();
		return IsValid(DomainActor) ? DomainActor->GetWorld() : nullptr;
	}

	virtual ETickableTickType GetTickableTickType() const override
	{
		return ETickableTickType::Conditional;
	}

	virtual bool IsTickable() const override
	{
		const APersistentDomainActor* DomainActor = Owner.Get();
		return IsValid(DomainActor) && DomainActor->HasActorBegunPlay() && !DomainActor->IsActorBeingDestroyed()
		       && DomainActor->GetNetMode() != NM_DedicatedServer;
	}

	virtual bool IsTickableInEditor() const override
	{
		return false;
	}
	//~End FTickableGameObject Interface

private:
	TWeakObjectPtr<APersistentDomainActor> Owner;
};

APersistentDomainActor::~APersistentDomainActor() = default;

void APersistentDomainActor::BeginPlay()
{
	Super::BeginPlay();

	CachedInteriorGroundOrigin = GetActorLocation() + InteriorWorldOffset;
	bHasCachedInteriorOrigin = true;

	StartPersistentLevelStreaming();
	RefreshStreamedLevelsState();

	if (GetNetMode() != NM_DedicatedServer)
	{
		CacheMainWorldEnvironmentComponents();
		TickLocalPresentation();
		PreCameraPresentationTicker = MakeUnique<FPreCameraPresentationTicker>(this);
	}
}

void APersistentDomainActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	PreCameraPresentationTicker.Reset();

	RestoreAllOccupantRelevancy();
	InteriorOccupants.Reset();
	TransitionCooldownDeadlines.Reset();

	if (GetNetMode() != NM_DedicatedServer)
	{
		RestoreLocalLightingVisibility();
		CleanupLocalTransitionModifier();
		CleanupLocalCameraBlackoutModifier();
	}

	if (ExteriorStreamingLevel != nullptr)
	{
		ExteriorStreamingLevel->OnLevelShown.RemoveDynamic(this, &APersistentDomainActor::HandleStreamedLevelShown);
		ExteriorStreamingLevel->SetIsRequestingUnloadAndRemoval(true);
		ExteriorStreamingLevel = nullptr;
	}
	if (InteriorStreamingLevel != nullptr)
	{
		InteriorStreamingLevel->OnLevelShown.RemoveDynamic(this, &APersistentDomainActor::HandleStreamedLevelShown);
		InteriorStreamingLevel->SetIsRequestingUnloadAndRemoval(true);
		InteriorStreamingLevel = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void APersistentDomainActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	RefreshStreamedLevelsState();

	if (HasAuthority())
	{
		const UWorld* World = GetWorld();
		if (World != nullptr)
		{
			TickServerTransitions(World->GetTimeSeconds());
		}
	}

	if (GetNetMode() != NM_DedicatedServer)
	{
		TickLocalPresentation();
	}
}

void APersistentDomainActor::OnRep_InteriorOccupants()
{
	if (GetNetMode() != NM_DedicatedServer)
	{
		TickLocalPresentation();
	}
}

void APersistentDomainActor::HandleStreamedLevelShown()
{
	RefreshStreamedLevelsState();
}

void APersistentDomainActor::StartPersistentLevelStreaming()
{
	if (LevelDefinition == nullptr)
	{
		UE_LOGF(LogPersistentDomain, Warning, "PersistentDomainActor [%ls] missing LevelDefinition; skip persistent level streaming", *GetName());
		return;
	}

	const FString SafeBaseName = GetName();
	if (!LevelDefinition->ExteriorLevel.IsNull() && ExteriorStreamingLevel == nullptr)
	{
		bool bLoaded = false;
		const FString ExteriorInstanceName = FString::Printf(TEXT("PersistentDomain_%s_Exterior"), *SafeBaseName);
		ExteriorStreamingLevel = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
			this,
			LevelDefinition->ExteriorLevel,
			GetActorTransform(),
			bLoaded,
			ExteriorInstanceName);
		if (bLoaded && ExteriorStreamingLevel != nullptr)
		{
			ExteriorStreamingLevel->OnLevelShown.AddDynamic(this, &APersistentDomainActor::HandleStreamedLevelShown);
			UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] requested exterior level %ls at (%.1f, %.1f, %.1f)",
				*GetName(), *LevelDefinition->ExteriorLevel.ToString(),
				GetActorLocation().X, GetActorLocation().Y, GetActorLocation().Z);
		}
		else
		{
			UE_LOGF(LogPersistentDomain, Error, "PersistentDomainActor [%ls] failed to stream exterior level %ls",
				*GetName(), *LevelDefinition->ExteriorLevel.ToString());
		}
	}

	if (!LevelDefinition->InteriorLevel.IsNull() && InteriorStreamingLevel == nullptr)
	{
		bool bLoaded = false;
		const FString InteriorInstanceName = FString::Printf(TEXT("PersistentDomain_%s_Interior"), *SafeBaseName);
		const FTransform InteriorTransform(GetActorQuat(), GetActorLocation() + InteriorWorldOffset);
		InteriorStreamingLevel = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
			this,
			LevelDefinition->InteriorLevel,
			InteriorTransform,
			bLoaded,
			InteriorInstanceName);
		if (bLoaded && InteriorStreamingLevel != nullptr)
		{
			InteriorStreamingLevel->OnLevelShown.AddDynamic(this, &APersistentDomainActor::HandleStreamedLevelShown);
			UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] requested interior level %ls at (%.1f, %.1f, %.1f)",
				*GetName(), *LevelDefinition->InteriorLevel.ToString(),
				InteriorTransform.GetLocation().X, InteriorTransform.GetLocation().Y, InteriorTransform.GetLocation().Z);
		}
		else
		{
			UE_LOGF(LogPersistentDomain, Error, "PersistentDomainActor [%ls] failed to stream interior level %ls",
				*GetName(), *LevelDefinition->InteriorLevel.ToString());
		}
	}
}

void APersistentDomainActor::RefreshStreamedLevelsState()
{
	if (!bExteriorOverrideApplied && ExteriorStreamingLevel != nullptr && ExteriorStreamingLevel->IsLevelVisible())
	{
		ApplyExteriorNoCollisionOverride();
	}
	if (!bInteriorStateCached && InteriorStreamingLevel != nullptr && InteriorStreamingLevel->IsLevelVisible())
	{
		CacheInteriorLevelState();
		if (GetNetMode() != NM_DedicatedServer && bHasInitializedLocalView)
		{
			ApplyLocalLightingIsolation(bLocalViewInInterior);
		}
	}
}

void APersistentDomainActor::ApplyExteriorNoCollisionOverride()
{
	ULevel* LoadedExterior = ExteriorStreamingLevel ? ExteriorStreamingLevel->GetLoadedLevel() : nullptr;
	if (LoadedExterior == nullptr)
	{
		return;
	}

	int32 UpdatedBarriers = 0;
	for (AActor* Actor : LoadedExterior->Actors)
	{
		if (ADomainExteriorActor* ExteriorActor = Cast<ADomainExteriorActor>(Actor))
		{
			ExteriorActor->ApplyPhaseState(EDomainExteriorPhase::Active, 0.0f);
			if (UStaticMeshComponent* MeshComp = ExteriorActor->GetExteriorMeshComponent())
			{
				MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				MeshComp->SetCollisionResponseToAllChannels(ECR_Ignore);
			}
			++UpdatedBarriers;
		}
	}

	bExteriorOverrideApplied = true;
	UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] set %d exterior barrier(s) Active + NoCollision",
		*GetName(), UpdatedBarriers);
}

void APersistentDomainActor::CacheInteriorLevelState()
{
	ULevel* LoadedInterior = InteriorStreamingLevel ? InteriorStreamingLevel->GetLoadedLevel() : nullptr;
	if (LoadedInterior == nullptr)
	{
		return;
	}

	// 内景地面高度严格对齐流送关卡原点 Z（DomainFloor_Transparent 顶面位于局部 Z=0），XY 若存在对称入口点则取中点。
	FVector ResolvedOrigin = GetActorLocation() + InteriorWorldOffset;
	ADomainEntryPoint* EntryPoints[2] = {nullptr, nullptr};
	InteriorLightComponents.Reset();

	for (AActor* Actor : LoadedInterior->Actors)
	{
		if (!IsValid(Actor))
		{
			continue;
		}
		if (ADomainEntryPoint* Entry = Cast<ADomainEntryPoint>(Actor))
		{
			if (Entry->ParticipantIndex >= 0 && Entry->ParticipantIndex < 2)
			{
				EntryPoints[Entry->ParticipantIndex] = Entry;
			}
		}

		TInlineComponentArray<USceneComponent*> SceneComps(Actor);
		for (USceneComponent* SceneComp : SceneComps)
		{
			if (IsInteriorEnvironmentComponent(SceneComp))
			{
				FCachedVisibilityState EntryState;
				EntryState.Component = SceneComp;
				EntryState.bOriginalVisible = SceneComp->IsVisible();
				InteriorLightComponents.Add(EntryState);
			}
		}
	}

	if (EntryPoints[0] != nullptr && EntryPoints[1] != nullptr)
	{
		const FVector P0 = EntryPoints[0]->GetActorLocation();
		const FVector P1 = EntryPoints[1]->GetActorLocation();
		ResolvedOrigin.X = (P0.X + P1.X) * 0.5;
		ResolvedOrigin.Y = (P0.Y + P1.Y) * 0.5;
	}

	CachedInteriorGroundOrigin = ResolvedOrigin;
	bHasCachedInteriorOrigin = true;
	bInteriorStateCached = true;

	UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] cached interior origin=(%.1f, %.1f, %.1f), lights=%d",
		*GetName(), CachedInteriorGroundOrigin.X, CachedInteriorGroundOrigin.Y, CachedInteriorGroundOrigin.Z, InteriorLightComponents.Num());
}

void APersistentDomainActor::CacheMainWorldEnvironmentComponents()
{
	if (bMainWorldEnvCached)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	const ULevel* InteriorLevelPtr = InteriorStreamingLevel ? InteriorStreamingLevel->GetLoadedLevel() : nullptr;
	const ULevel* ExteriorLevelPtr = ExteriorStreamingLevel ? ExteriorStreamingLevel->GetLoadedLevel() : nullptr;

	MainWorldEnvironmentComponents.Reset();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		const ULevel* ActorLevel = Actor->GetLevel();
		if ((InteriorLevelPtr != nullptr && ActorLevel == InteriorLevelPtr)
		    || (ExteriorLevelPtr != nullptr && ActorLevel == ExteriorLevelPtr))
		{
			continue;
		}

		TInlineComponentArray<USceneComponent*> SceneComps(Actor);
		for (USceneComponent* SceneComp : SceneComps)
		{
			if (IsMainWorldEnvironmentComponent(SceneComp))
			{
				FCachedVisibilityState EntryState;
				EntryState.Component = SceneComp;
				EntryState.bOriginalVisible = SceneComp->IsVisible();
				MainWorldEnvironmentComponents.Add(EntryState);
			}
		}
	}

	bMainWorldEnvCached = true;
	UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] cached %d main-world environment component(s)",
		*GetName(), MainWorldEnvironmentComponents.Num());
}

void APersistentDomainActor::TickServerTransitions(double Now)
{
	const bool bLevelsReady = bAllowTransitionsWithoutStreamedLevels
	                          || (ExteriorStreamingLevel != nullptr && ExteriorStreamingLevel->IsLevelVisible()
	                              && InteriorStreamingLevel != nullptr && InteriorStreamingLevel->IsLevelVisible());
	if (!bLevelsReady)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	// 清理失效或死亡的领域内成员，避免残留脏引用或泄露临时相关性
	for (int32 Index = InteriorOccupants.Num() - 1; Index >= 0; --Index)
	{
		APawn* Occupant = InteriorOccupants[Index].Get();
		if (!IsPawnAliveForTransition(Occupant))
		{
			RemoveOccupant(Occupant);
		}
	}

	for (auto It = TransitionCooldownDeadlines.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || Now >= It.Value())
		{
			It.RemoveCurrent();
		}
	}

	const FVector ExteriorGroundOrigin = GetActorLocation();
	const FVector ExteriorSphereCenter = GetExteriorSphereCenter();
	const FVector InteriorGroundOrigin = GetInteriorGroundOrigin();

	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (!IsPawnAliveForTransition(Pawn) || Pawn->GetRootComponent() == nullptr)
		{
			continue;
		}
		if (const double* CooldownDeadline = TransitionCooldownDeadlines.Find(Pawn); CooldownDeadline != nullptr && Now < *CooldownDeadline)
		{
			continue;
		}

		const FTransform PawnTransform = Pawn->GetActorTransform();
		const FVector    PawnLoc       = PawnTransform.GetLocation();
		const float      HalfHeight    = GetPawnCapsuleHalfHeight(Pawn);
		const bool       bInInterior   = ContainsOccupant(Pawn);

		if (!bInInterior)
		{
			if (ShouldEnterFromExterior(PawnLoc, ExteriorSphereCenter, ExteriorSphereRadiusCm, ExteriorTriggerInsetCm))
			{
				const FTransform Destination = ComputeExteriorToInteriorTransform(
					PawnTransform,
					ExteriorGroundOrigin,
					ExteriorSphereCenter,
					InteriorGroundOrigin,
					InteriorExitRadiusCm,
					InteriorEntryInsetCm,
					HalfHeight,
					MaxRelativeHeightCm);

				if (ExecuteSmoothTeleport(Pawn, Destination))
				{
					AddOccupant(Pawn);
					TransitionCooldownDeadlines.Add(Pawn, Now + static_cast<double>(TransitionCooldownSeconds));
					UE_LOGF(LogPersistentDomain, Log, "Pawn [%ls] entered persistent domain [%ls] -> (%.1f, %.1f, %.1f)",
						*GetNameSafe(Pawn), *GetName(),
						Destination.GetLocation().X, Destination.GetLocation().Y, Destination.GetLocation().Z);
				}
			}
		}
		else
		{
			if (ShouldExitFromInterior(PawnLoc, InteriorGroundOrigin, InteriorExitRadiusCm))
			{
				const FTransform DesiredDestination = ComputeInteriorToExteriorTransform(
					PawnTransform,
					ExteriorGroundOrigin,
					ExteriorSphereCenter,
					ExteriorSphereRadiusCm,
					ExteriorExitOffsetCm,
					InteriorGroundOrigin,
					HalfHeight,
					MaxRelativeHeightCm);
				const FTransform SafeDestination = ResolveSafeExteriorExitTransform(Pawn, DesiredDestination);

				if (ExecuteSmoothTeleport(Pawn, SafeDestination))
				{
					RemoveOccupant(Pawn);
					TransitionCooldownDeadlines.Add(Pawn, Now + static_cast<double>(TransitionCooldownSeconds));
					UE_LOGF(LogPersistentDomain, Log, "Pawn [%ls] exited persistent domain [%ls] -> (%.1f, %.1f, %.1f)",
						*GetNameSafe(Pawn), *GetName(),
						SafeDestination.GetLocation().X, SafeDestination.GetLocation().Y, SafeDestination.GetLocation().Z);
				}
			}
		}
	}
}

bool APersistentDomainActor::ExecuteSmoothTeleport(APawn* Pawn, const FTransform& Destination) const
{
	if (!IsValid(Pawn))
	{
		return false;
	}

	const FVector  TargetLocation = Destination.GetLocation();
	const FRotator TargetRotation(0.0, Destination.Rotator().Yaw, 0.0);

	if (UMoverComponent* Mover = Pawn->FindComponentByClass<UMoverComponent>())
	{
		// 优先走 ChaosMover Authority sim action：保留入口动量、双端同一物理帧生效零回滚。
		if (UMoverAuthorityLibrary::ApplyTeleport(
			    Mover,
			    TargetLocation,
			    TargetRotation,
			    /*bOverrideVelocity=*/false,
			    FVector::ZeroVector,
			    bScheduleTeleportForSync))
		{
			return true;
		}

		// 无 NetworkPhysicsComponent 时（如单人离线或自动化测试 Mover）退回直接排队 FYanTeleportEffect。
		TSharedPtr<FYanTeleportEffect> Effect = MakeShared<FYanTeleportEffect>();
		Effect->TargetLocation                 = TargetLocation;
		Effect->TargetRotation                 = TargetRotation;
		Effect->bUseActorRotation              = false;
		Effect->bOverrideVelocityAfterTeleport = false;
		Mover->QueueInstantMovementEffect(FQueueInstantMovementEffectParams(Effect));
		return true;
	}

	return Pawn->TeleportTo(TargetLocation, TargetRotation, /*bIsATest=*/false, /*bNoCheck=*/false);
}

FTransform APersistentDomainActor::ResolveSafeExteriorExitTransform(APawn* Pawn, const FTransform& DesiredTransform) const
{
	const FRotator PreservedYaw(0.0, DesiredTransform.Rotator().Yaw, 0.0);
	UWorld*        World = GetWorld();
	if (World == nullptr || !IsValid(Pawn))
	{
		return FTransform(PreservedYaw, DesiredTransform.GetLocation());
	}

	const float CapsuleRadius = GetPawnCapsuleRadius(Pawn);
	const float CapsuleHalfHeight = GetPawnCapsuleHalfHeight(Pawn);
	const FCollisionShape CapsuleShape = FCollisionShape::MakeCapsule(CapsuleRadius, CapsuleHalfHeight);

	TArray<const AActor*> IgnoredActors;
	IgnoredActors.Add(Pawn);
	IgnoredActors.Add(this);
	GatherExteriorIgnoredActors(IgnoredActors);

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(PersistentDomainExitResolve), false);
	for (const AActor* Ignored : IgnoredActors)
	{
		if (IsValid(Ignored))
		{
			QueryParams.AddIgnoredActor(Ignored);
		}
	}

	FVector CandidateLoc = DesiredTransform.GetLocation();
	const FVector GroundOrigin = GetActorLocation();

	// 若出口接近主世界地面高度（非高空飞出），向下探测贴合斜坡/台阶，避免微小浮空或嵌地。
	const double HeightAboveGroundOrigin = CandidateLoc.Z - (GroundOrigin.Z + CapsuleHalfHeight);
	if (HeightAboveGroundOrigin <= 120.0)
	{
		const FVector TraceStart(CandidateLoc.X, CandidateLoc.Y, CandidateLoc.Z + 180.0);
		const FVector TraceEnd(CandidateLoc.X, CandidateLoc.Y, GroundOrigin.Z - 400.0);
		FHitResult GroundHit;
		if (World->SweepSingleByChannel(GroundHit, TraceStart, TraceEnd, FQuat::Identity, ECC_Pawn, CapsuleShape, QueryParams)
		    && !GroundHit.bStartPenetrating && GroundHit.ImpactNormal.Z > 0.5f)
		{
			CandidateLoc.Z = GroundHit.Location.Z + 2.0;
		}
	}

	FVector ValidatedLoc = CandidateLoc;
	if (World->FindTeleportSpot(Pawn, ValidatedLoc, PreservedYaw))
	{
		return FTransform(PreservedYaw, ValidatedLoc);
	}

	return FTransform(PreservedYaw, CandidateLoc);
}

void APersistentDomainActor::AddOccupant(APawn* Pawn)
{
	if (!IsValid(Pawn) || ContainsOccupant(Pawn))
	{
		return;
	}

	InteriorOccupants.Add(Pawn);

	if (bKeepOccupantsAlwaysRelevant && HasAuthority())
	{
		if (!OriginalAlwaysRelevantMap.Contains(Pawn))
		{
			OriginalAlwaysRelevantMap.Add(Pawn, Pawn->bAlwaysRelevant);
		}
		if (!Pawn->bAlwaysRelevant)
		{
			Pawn->bAlwaysRelevant = true;
			Pawn->ForceNetUpdate();
		}
	}
}

void APersistentDomainActor::RemoveOccupant(APawn* Pawn)
{
	InteriorOccupants.RemoveAll([Pawn](const TObjectPtr<APawn>& Entry)
	{
		return !IsValid(Entry) || Entry.Get() == Pawn;
	});

	if (Pawn != nullptr)
	{
		if (const bool* OriginalFlag = OriginalAlwaysRelevantMap.Find(Pawn))
		{
			if (IsValid(Pawn) && HasAuthority())
			{
				Pawn->bAlwaysRelevant = *OriginalFlag;
				Pawn->ForceNetUpdate();
			}
			OriginalAlwaysRelevantMap.Remove(Pawn);
		}
	}
}

void APersistentDomainActor::RestoreAllOccupantRelevancy()
{
	if (!HasAuthority())
	{
		OriginalAlwaysRelevantMap.Reset();
		return;
	}

	for (const TPair<TWeakObjectPtr<APawn>, bool>& Pair : OriginalAlwaysRelevantMap)
	{
		if (APawn* Pawn = Pair.Key.Get(); IsValid(Pawn))
		{
			Pawn->bAlwaysRelevant = Pair.Value;
		}
	}
	OriginalAlwaysRelevantMap.Reset();
}

void APersistentDomainActor::TickLocalPresentation()
{
	EnsureLocalCameraBlackoutModifier();

	AActor* ViewTargetActor = ResolveLocalViewTargetActor();
	if (!IsValid(ViewTargetActor))
	{
		return;
	}

	const FVector ViewTargetLoc = ViewTargetActor->GetActorLocation();
	const FVector InteriorOrigin = GetInteriorGroundOrigin();
	const bool    bNowInInterior = FVector::DistSquared(ViewTargetLoc, InteriorOrigin)
	                               <= FMath::Square(static_cast<double>(InteriorAtmosphereRadiusCm));

	if (!bHasInitializedLocalView)
	{
		bHasInitializedLocalView = true;
		bLocalViewInInterior = bNowInInterior;
		ApplyLocalLightingIsolation(bLocalViewInInterior);
		return;
	}

	if (bNowInInterior != bLocalViewInInterior)
	{
		bLocalViewInInterior = bNowInInterior;
		ApplyLocalLightingIsolation(bLocalViewInInterior);
		TriggerLocalCameraCut(ViewTargetActor);
		if (bEnableTransitionPulse)
		{
			TriggerLocalTransitionPulse();
		}

		UE_LOGF(LogPersistentDomain, Log, "PersistentDomainActor [%ls] local view switched -> InInterior=%d Target=%ls",
			*GetName(), bLocalViewInInterior ? 1 : 0, *GetNameSafe(ViewTargetActor));
	}
}

void APersistentDomainActor::ApplyLocalLightingIsolation(bool bInInterior)
{
	CacheMainWorldEnvironmentComponents();

	for (const FCachedVisibilityState& Entry : MainWorldEnvironmentComponents)
	{
		if (USceneComponent* Comp = Entry.Component.Get(); IsValid(Comp))
		{
			Comp->SetVisibility(bInInterior ? false : Entry.bOriginalVisible, false);
		}
	}

	for (const FCachedVisibilityState& Entry : InteriorLightComponents)
	{
		if (USceneComponent* Comp = Entry.Component.Get(); IsValid(Comp))
		{
			Comp->SetVisibility(bInInterior ? Entry.bOriginalVisible : false, false);
		}
	}
}

void APersistentDomainActor::RestoreLocalLightingVisibility()
{
	for (const FCachedVisibilityState& Entry : MainWorldEnvironmentComponents)
	{
		if (USceneComponent* Comp = Entry.Component.Get(); IsValid(Comp))
		{
			Comp->SetVisibility(Entry.bOriginalVisible, false);
		}
	}
	for (const FCachedVisibilityState& Entry : InteriorLightComponents)
	{
		if (USceneComponent* Comp = Entry.Component.Get(); IsValid(Comp))
		{
			Comp->SetVisibility(Entry.bOriginalVisible, false);
		}
	}
}

void APersistentDomainActor::TriggerLocalCameraCut(AActor* ViewTargetActor) const
{
	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalPlayerController() && PC->PlayerCameraManager != nullptr)
		{
			PC->PlayerCameraManager->SetGameCameraCutThisFrame();
		}
	}

	if (IsValid(ViewTargetActor))
	{
		TInlineComponentArray<UGameplayCameraComponentBase*> CameraComps(ViewTargetActor);
		for (UGameplayCameraComponentBase* CameraComp : CameraComps)
		{
			if (IsValid(CameraComp))
			{
				CameraComp->OnUpdateTransform(EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
			}
		}
	}
}

void APersistentDomainActor::TriggerLocalTransitionPulse()
{
	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	APlayerCameraManager* CameraManager = nullptr;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalPlayerController() && PC->PlayerCameraManager != nullptr)
		{
			CameraManager = PC->PlayerCameraManager;
			break;
		}
	}
	if (CameraManager == nullptr)
	{
		return;
	}

	UDomainShadowFilterCameraModifier* Modifier = LocalTransitionModifier.Get();
	if (!IsValid(Modifier))
	{
		Modifier = Cast<UDomainShadowFilterCameraModifier>(
			CameraManager->AddNewCameraModifier(UDomainShadowFilterCameraModifier::StaticClass()));
		LocalTransitionModifier = Modifier;
	}
	if (!IsValid(Modifier))
	{
		return;
	}

	FDomainTransitionStageConfig PulseConfig;
	PulseConfig.bEnabled = true;
	PulseConfig.ShadowFilterMaterial = TransitionFilterMaterial;
	PulseConfig.FilterFadeInDuration = TransitionPulseFadeIn;
	PulseConfig.FilterHoldDuration = TransitionPulseHold;
	PulseConfig.FilterFadeOutDuration = TransitionPulseFadeOut;
	PulseConfig.ShadowIntensity = TransitionPulseShadowIntensity;
	PulseConfig.VignetteIntensity = TransitionPulseVignetteIntensity;
	Modifier->StartShadowFilter(PulseConfig);
}

void APersistentDomainActor::CleanupLocalTransitionModifier()
{
	if (UDomainShadowFilterCameraModifier* Modifier = LocalTransitionModifier.Get(); IsValid(Modifier))
	{
		Modifier->StopShadowFilter(true);
		if (UWorld* World = GetWorld())
		{
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (PC != nullptr && PC->IsLocalPlayerController() && PC->PlayerCameraManager != nullptr)
				{
					PC->PlayerCameraManager->RemoveCameraModifier(Modifier);
				}
			}
		}
	}
	LocalTransitionModifier.Reset();
}

void APersistentDomainActor::EnsureLocalCameraBlackoutModifier()
{
	if (!bBlackoutCameraInsideExteriorSphere || LocalCameraBlackoutModifier.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalPlayerController() || PC->PlayerCameraManager == nullptr)
		{
			continue;
		}

		if (UPersistentDomainCameraBlackoutModifier* Existing = Cast<UPersistentDomainCameraBlackoutModifier>(
			    PC->PlayerCameraManager->FindCameraModifierByClass(UPersistentDomainCameraBlackoutModifier::StaticClass())))
		{
			LocalCameraBlackoutModifier = Existing;
			return;
		}

		if (UPersistentDomainCameraBlackoutModifier* Created = Cast<UPersistentDomainCameraBlackoutModifier>(
			    PC->PlayerCameraManager->AddNewCameraModifier(UPersistentDomainCameraBlackoutModifier::StaticClass())))
		{
			LocalCameraBlackoutModifier = Created;
			return;
		}
	}
}

void APersistentDomainActor::CleanupLocalCameraBlackoutModifier()
{
	if (UPersistentDomainCameraBlackoutModifier* Modifier = LocalCameraBlackoutModifier.Get(); IsValid(Modifier))
	{
		Modifier->ClearBlackout();
		if (UWorld* World = GetWorld())
		{
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (PC != nullptr && PC->IsLocalPlayerController() && PC->PlayerCameraManager != nullptr)
				{
					PC->PlayerCameraManager->RemoveCameraModifier(Modifier);
				}
			}
		}
	}
	LocalCameraBlackoutModifier.Reset();
}

UPersistentDomainCameraBlackoutModifier::UPersistentDomainCameraBlackoutModifier(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	AlphaInTime = 0.0f;
	AlphaOutTime = 0.0f;
	Priority = 250;
	bDisabled = false;
}

void UPersistentDomainCameraBlackoutModifier::ClearBlackout()
{
	if (bBlackoutActive && CameraOwner != nullptr)
	{
		CameraOwner->StopCameraFade();
	}
	bBlackoutActive = false;
}

void UPersistentDomainCameraBlackoutModifier::ModifyCamera(
	float     DeltaTime,
	FVector   ViewLocation,
	FRotator  ViewRotation,
	float     FOV,
	FVector&  NewViewLocation,
	FRotator& NewViewRotation,
	float&    NewFOV)
{
	NewViewLocation = ViewLocation;
	NewViewRotation = ViewRotation;
	NewFOV = FOV;

	bool bShouldBlackout = false;
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<APersistentDomainActor> It(World); It; ++It)
		{
			const APersistentDomainActor* DomainActor = *It;
			if (IsValid(DomainActor) && DomainActor->ShouldBlackoutCameraAtLocation(ViewLocation))
			{
				bShouldBlackout = true;
				break;
			}
		}
	}

	if (bShouldBlackout)
	{
		if (CameraOwner != nullptr)
		{
			CameraOwner->SetManualCameraFade(1.0f, FLinearColor::Black, /*bInFadeAudio=*/false);
		}
		bBlackoutActive = true;
	}
	else if (bBlackoutActive)
	{
		if (CameraOwner != nullptr)
		{
			CameraOwner->StopCameraFade();
		}
		bBlackoutActive = false;
	}
}

void UPersistentDomainCameraBlackoutModifier::ModifyPostProcess(
	float                 DeltaTime,
	float&                PostProcessBlendWeight,
	FPostProcessSettings& PostProcessSettings)
{
	if (!bBlackoutActive)
	{
		PostProcessBlendWeight = 0.0f;
		return;
	}

	PostProcessBlendWeight = 1.0f;
	PostProcessSettings.bOverride_ColorGain = true;
	PostProcessSettings.ColorGain = FVector4(0.0f, 0.0f, 0.0f, 1.0f);
	PostProcessSettings.bOverride_SceneColorTint = true;
	PostProcessSettings.SceneColorTint = FLinearColor::Black;
	PostProcessSettings.bOverride_BloomIntensity = true;
	PostProcessSettings.BloomIntensity = 0.0f;
}

void APersistentDomainActor::GatherExteriorIgnoredActors(TArray<const AActor*>& OutIgnoredActors) const
{
	if (ExteriorStreamingLevel == nullptr)
	{
		return;
	}
	if (const ULevel* LoadedExterior = ExteriorStreamingLevel->GetLoadedLevel())
	{
		for (const AActor* Actor : LoadedExterior->Actors)
		{
			if (IsValid(Actor))
			{
				OutIgnoredActors.Add(Actor);
			}
		}
	}
}

AActor* APersistentDomainActor::ResolveLocalViewTargetActor() const
{
	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}

	if (AGameplayCameraManager* ManagedCam = AGameplayCameraManager::FindForLocalPlayer(World))
	{
		if (APawn* ResolvedPawn = ManagedCam->GetResolvedViewTargetPawn(); IsValid(ResolvedPawn))
		{
			return ResolvedPawn;
		}
		if (AActor* ViewTarget = ManagedCam->GetViewTarget(); IsValid(ViewTarget))
		{
			return ViewTarget;
		}
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalPlayerController())
		{
			if (APawn* Possessed = PC->GetPawn(); IsValid(Possessed))
			{
				return Possessed;
			}
			if (AActor* ViewTarget = PC->GetViewTarget(); IsValid(ViewTarget))
			{
				return ViewTarget;
			}
		}
	}

	return nullptr;
}
