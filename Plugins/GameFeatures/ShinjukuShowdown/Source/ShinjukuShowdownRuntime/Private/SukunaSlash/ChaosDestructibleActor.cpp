#include "SukunaSlash/ChaosDestructibleActor.h"

#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Engine/World.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "PBDRigidsSolver.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Physics/Experimental/ChaosEventType.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosDistanceFieldProxyComponent.h"
#include "SukunaSlash/ChaosDistanceFieldProxyDataAsset.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDestructibleActor)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDestructibleActor, Log, All);

AChaosDestructibleActor::AChaosDestructibleActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = false;

	bReplicates = true;
	bAlwaysRelevant = false;
	SetNetDormancy(DORM_Initial);
	SetNetCullDistanceSquared(FMath::Square(SpatialNetCullDistanceCm));

	if (UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent())
	{
		GCComp->ObjectType = EObjectStateTypeEnum::Chaos_Object_Sleeping;
		GCComp->BodyInstance.bStartAwake = false;
		GCComp->SetCollisionObjectType(ECC_Destructible);
		GCComp->SetEnableReplication(true);
		GCComp->SetReplicationAbandonAfterLevel(1);
		GCComp->bEnableDamageFromCollision = false;
		GCComp->SetUseRootProxyForNavigation(true);
		GCComp->SetNotifyBreaks(true);

		DistanceFieldProxyComponent = CreateDefaultSubobject<UChaosDistanceFieldProxyComponent>(TEXT("DistanceFieldProxyComponent"));
		DistanceFieldProxyComponent->SetupAttachment(GCComp);
	}
}

void AChaosDestructibleActor::PreRegisterAllComponents()
{
	Super::PreRegisterAllComponents();

	if (UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent())
	{
		GCComp->ObjectType = EObjectStateTypeEnum::Chaos_Object_Sleeping;
		GCComp->BodyInstance.bStartAwake = false;
		GCComp->SetUseRootProxyForNavigation(true);
	}

	SyncDamageDefaultsFromRestCollection();
}

void AChaosDestructibleActor::BeginPlay()
{
	Super::BeginPlay();

	ConnectionCutLog.OwnerActor = this;
	SetNetCullDistanceSquared(FMath::Square(SpatialNetCullDistanceCm));

	if (UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent())
	{
		GCComp->SetCollisionObjectType(ECC_Destructible);
		GCComp->SetEnableReplication(true);
		GCComp->SetReplicationAbandonAfterLevel(1);
		GCComp->bEnableDamageFromCollision = false;
		GCComp->SetUseRootProxyForNavigation(true);
		GCComp->SetNotifyBreaks(true);
		GCComp->OnChaosBreakEvent.RemoveDynamic(this, &ThisClass::HandleChaosBreakEvent);
		GCComp->OnChaosBreakEvent.AddDynamic(this, &ThisClass::HandleChaosBreakEvent);
	}

	SyncDamageDefaultsFromRestCollection();
	RebuildDistanceFieldProxies();
	ApplyStructuralAnchors();

	if (!HasAuthority())
	{
		ReplayPendingClientConnectionCuts();
	}
}

void AChaosDestructibleActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent())
	{
		GCComp->OnChaosBreakEvent.RemoveDynamic(this, &ThisClass::HandleChaosBreakEvent);
	}

	if (IsValid(DistanceFieldProxyComponent))
	{
		DistanceFieldProxyComponent->ClearProxies();
	}

	Super::EndPlay(EndPlayReason);
}

void AChaosDestructibleActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(AChaosDestructibleActor, ConnectionCutLog);
}

void AChaosDestructibleActor::SyncDamageDefaultsFromRestCollection()
{
	UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	if (!IsValid(GCComp))
	{
		return;
	}

	const UGeometryCollection* RestCollection = GCComp->GetRestCollection();
	if (RestCollection == nullptr)
	{
		return;
	}

	const bool bNeedsSync = (GCComp->DamageThreshold != RestCollection->DamageThreshold)
		|| (GCComp->DamageModel != RestCollection->DamageModel)
		|| (GCComp->bUseSizeSpecificDamageThreshold != RestCollection->bUseSizeSpecificDamageThreshold)
		|| GCComp->DamagePropagationData.bEnabled;
	if (bNeedsSync)
	{
		GCComp->ApplyAssetDefaults();
		GCComp->SetDamageModel(GCComp->DamageModel);
		GCComp->SetDamageThreshold(GCComp->DamageThreshold);

		// 强制关闭伤害传播，确保斩击仅断开切口局部连接而不会沿连接图引发全物体连锁震碎
		GCComp->DamagePropagationData.bEnabled = false;
		GCComp->DamagePropagationData.BreakDamagePropagationFactor = 0.0f;
		GCComp->DamagePropagationData.ShockDamagePropagationFactor = 0.0f;
		GCComp->SetDamagePropagationData(GCComp->DamagePropagationData);
	}

	if (RestCollection->bRemoveOnMaxSleep && RestCollection->bAutomaticCrumblePartialClusters)
	{
		UE_LOGF(LogChaosDestructibleActor, Warning,
			"RestCollection %ls on %ls has both bRemoveOnMaxSleep and bAutomaticCrumblePartialClusters enabled; detached dynamic clusters will crumble on next tick.",
			*RestCollection->GetName(), *GetName());
	}
}

void AChaosDestructibleActor::RecordAuthoritativeConnectionCut(
	const TArray<uint32>& SeveredEdgePairs,
	const FVector& PlaneOrigin,
	const FVector& PlaneNormal,
	const FVector& CutForward,
	const float ShearSlideSpeed,
	const float SeparationSpeed,
	const float TumbleSpeedRad)
{
	if (!HasAuthority() || SeveredEdgePairs.IsEmpty())
	{
		return;
	}

	FChaosConnectionCutRecord& Record = ConnectionCutLog.Items.Emplace_GetRef();
	Record.CutId = NextConnectionCutId++;
	Record.SeveredEdgePairs = SeveredEdgePairs;
	Record.PlaneOrigin = PlaneOrigin;
	Record.PlaneNormal = PlaneNormal.GetSafeNormal();
	Record.CutForward = CutForward.GetSafeNormal();
	Record.ShearSlideSpeed = ShearSlideSpeed;
	Record.SeparationSpeed = SeparationSpeed;
	Record.TumbleSpeedRad = TumbleSpeedRad;

	ConnectionCutLog.MarkItemDirty(Record);
	FlushNetDormancy();
	ForceNetUpdate();

	UE_LOGF(LogChaosDestructibleActor, Verbose,
		"Recorded authoritative connection cut #%d on %ls with %d severed edges.",
		Record.CutId, *GetName(), Record.SeveredEdgePairs.Num());
}

void AChaosDestructibleActor::NotifyConnectionCutLogUpdated()
{
	if (!HasAuthority())
	{
		ReplayPendingClientConnectionCuts();
	}
}

void AChaosDestructibleActor::NotifyChunksDetachedFromCut(const TConstArrayView<int32> DetachedTransformIndices)
{
	if (IsValid(DistanceFieldProxyComponent) && !DetachedTransformIndices.IsEmpty())
	{
		DistanceFieldProxyComponent->NotifyChunksDetached(DetachedTransformIndices);
	}
}

void AChaosDestructibleActor::RebuildDistanceFieldProxies()
{
	if (!IsValid(DistanceFieldProxyComponent))
	{
		return;
	}

	if (!bEnableDistanceFieldProxy)
	{
		DistanceFieldProxyComponent->ClearProxies();
		return;
	}

	const UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	const UGeometryCollection* RestCollection = IsValid(GCComp) ? GCComp->GetRestCollection() : nullptr;
	if (RestCollection == nullptr)
	{
		DistanceFieldProxyComponent->ClearProxies();
		return;
	}

	const UWorld* World = GetWorld();
	const UChaosSlashDestructionSubsystem* Subsystem = (World != nullptr)
		? World->GetSubsystem<UChaosSlashDestructionSubsystem>()
		: nullptr;
	const UChaosDestructionProfile* Profile = (Subsystem != nullptr)
		? Subsystem->ResolveEffectiveProfile(nullptr)
		: GetDefault<UChaosDestructionProfile>();

	if (Profile == nullptr || !Profile->bEnableDistanceFieldProxy)
	{
		DistanceFieldProxyComponent->ClearProxies();
		return;
	}

	UMaterialInterface* FallbackMaterial = (RestCollection->Materials.Num() > 0) ? RestCollection->Materials[0].Get() : nullptr;
	DistanceFieldProxyComponent->RebuildFromRestCollection(
		RestCollection,
		Profile->DefaultUnitBoxProxyMesh.Get(),
		DistanceFieldProxyDataAsset.Get(),
		FallbackMaterial,
		Profile->MinChunkExtentCmForProxy,
		Profile->DistanceFieldSyncMode);
}

void AChaosDestructibleActor::HandleChaosBreakEvent(const FChaosBreakEvent& BreakEvent)
{
	if (IsValid(DistanceFieldProxyComponent) && BreakEvent.Index != INDEX_NONE)
	{
		DistanceFieldProxyComponent->NotifyChunkDetached(BreakEvent.Index);
	}

	UWorld* World = GetWorld();
	UChaosSlashDestructionSubsystem* Subsystem = (World != nullptr)
		? World->GetSubsystem<UChaosSlashDestructionSubsystem>()
		: nullptr;
	if (Subsystem == nullptr)
	{
		return;
	}

	FChaosSecondaryDebrisBurst Burst;
	Burst.Origin = BreakEvent.Location;
	Burst.PlaneNormal = BreakEvent.Velocity.IsNearlyZero() ? FVector::UpVector : BreakEvent.Velocity.GetSafeNormal();
	Burst.ShearForward = Burst.PlaneNormal;
	Burst.HalfWidthCm = FMath::Max(static_cast<float>(BreakEvent.Extents.GetMax()), 25.0f);
	Burst.HalfDepthCm = Burst.HalfWidthCm;
	Burst.InheritedVelocity = BreakEvent.Velocity;
	Burst.BurstCount = FMath::Clamp(FMath::RoundToInt(Burst.HalfWidthCm * 0.12f), 6, 24);
	Burst.DebrisScale = FMath::Clamp(static_cast<float>(BreakEvent.Extents.GetMax()) / 120.0f, 0.5f, 1.8f);
	Burst.SurfaceType = ResolveDestructibleSurfaceType();
	Burst.bFromConnectionCut = false;

	Subsystem->SubmitSecondaryDebrisBurst(Burst);
}

EPhysicalSurface AChaosDestructibleActor::ResolveDestructibleSurfaceType() const
{
	const UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	const UGeometryCollection* RestCollection = IsValid(GCComp) ? GCComp->GetRestCollection() : nullptr;
	if (RestCollection != nullptr)
	{
		if (const UPhysicalMaterial* PhysMat = RestCollection->PhysicsMaterial.Get())
		{
			return UPhysicalMaterial::DetermineSurfaceType(PhysMat);
		}
	}

	return SurfaceType_Default;
}

void AChaosDestructibleActor::ReplayPendingClientConnectionCuts()
{
	if (HasAuthority())
	{
		return;
	}

	UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	if (!IsValid(GCComp) || GCComp->GetPhysicsProxy() == nullptr)
	{
		return;
	}

	TArray<FChaosConnectionCutRecord> PendingRecords;
	for (const FChaosConnectionCutRecord& Record : ConnectionCutLog.Items)
	{
		if (Record.CutId > LastReplayedClientCutId)
		{
			PendingRecords.Add(Record);
		}
	}

	if (PendingRecords.IsEmpty())
	{
		return;
	}

	PendingRecords.Sort([](const FChaosConnectionCutRecord& A, const FChaosConnectionCutRecord& B)
	{
		return A.CutId < B.CutId;
	});

	for (const FChaosConnectionCutRecord& Record : PendingRecords)
	{
		UChaosSlashDestructionSubsystem::ApplyReplicatedConnectionCutToComponent(GCComp, Record);
		LastReplayedClientCutId = Record.CutId;
	}
}

bool AChaosDestructibleActor::CanBeSliced() const
{
	if (!IsValid(this) || IsActorBeingDestroyed())
	{
		return false;
	}

	const UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	return IsValid(GCComp) && (GCComp->GetRestCollection() != nullptr);
}

bool AChaosDestructibleActor::TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash)
{
	if (!HasAuthority() || !CanBeSliced())
	{
		return false;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return false;
	}

	UChaosSlashDestructionSubsystem* DestructionSubsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>();
	if (DestructionSubsystem == nullptr)
	{
		return false;
	}

	TArray<FChaosSlashDirectHit> EmptyDirectHits;
	TArray<AActor*> TargetActors;
	TargetActors.Add(this);
	return DestructionSubsystem->ApplySlashField(WorldSlash, TargetActors, EmptyDirectHits);
}

void AChaosDestructibleActor::ApplyStructuralAnchors()
{
	bStructuralAnchorsApplied = false;

	if (AnchorMode == EChaosDestructibleAnchorMode::None)
	{
		return;
	}

	UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	if (!IsValid(GCComp))
	{
		return;
	}

	TArray<FBox> LocalAnchorBoxes;
	ComputeLocalAnchorBoxes(LocalAnchorBoxes);
	if (LocalAnchorBoxes.IsEmpty())
	{
		return;
	}

	// UE6 FGeometryCollectionPhysicsProxy::SetAnchoredByTransformedBox_External 内部用 FRigidTransform3 丢弃了 Scale，
	// 因此先将局部锚定盒预乘组件 Scale，再传入无缩放的刚体世界变换，确保任意缩放下锚定范围精准匹配
	const FTransform ComponentWorldTM = GCComp->GetComponentTransform();
	const FVector ComponentScale = ComponentWorldTM.GetScale3D();
	const FTransform RigidWorldTM(ComponentWorldTM.GetRotation(), ComponentWorldTM.GetLocation());
	for (const FBox& LocalBox : LocalAnchorBoxes)
	{
		const FVector ScaledMin = LocalBox.Min * ComponentScale;
		const FVector ScaledMax = LocalBox.Max * ComponentScale;
		const FBox ScaledLocalBox(
			FVector::Min(ScaledMin, ScaledMax),
			FVector::Max(ScaledMin, ScaledMax));
		GCComp->SetAnchoredByTransformedBox(ScaledLocalBox, RigidWorldTM, /*bAnchored=*/true, /*MaxLevel=*/-1);
	}

	// 将被锚定的叶粒子自身同步为 Kinematic，避免单块锚定碎块（如细树桩）独立解绑后失去父集群约束而坠落
	if (FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy())
	{
		if (Chaos::FPBDRigidsSolver* Solver = Proxy->GetSolver<Chaos::FPBDRigidsSolver>())
		{
			Solver->EnqueueCommandImmediate([Proxy, Solver]()
			{
				Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
				if (Evolution == nullptr)
				{
					return;
				}
				const TArray<Chaos::FPBDRigidClusteredParticleHandle*> Particles = Proxy->GetUnorderedParticles_Internal();
				for (Chaos::FPBDRigidClusteredParticleHandle* Particle : Particles)
				{
					if (Particle != nullptr && Particle->IsAnchored())
					{
						Evolution->SetParticleObjectState(Particle, Chaos::EObjectStateType::Kinematic);
						Particle->SetPreObjectStateLowLevel(Chaos::EObjectStateType::Kinematic);
					}
				}
			});
		}
	}

	bStructuralAnchorsApplied = true;
}

void AChaosDestructibleActor::ReleaseAllStructuralAnchors()
{
	UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	if (!IsValid(GCComp))
	{
		return;
	}

	GCComp->RemoveAllAnchors();
	bStructuralAnchorsApplied = false;

	if (HasAuthority())
	{
		FlushNetDormancy();
		ForceNetUpdate();
	}

	UE_LOGF(LogChaosDestructibleActor, Verbose,
		"Released structural anchors on %ls (SkyscraperId=%ls).",
		*GetName(), *SkyscraperBuildingId.ToString());
}

void AChaosDestructibleActor::ComputeLocalAnchorBoxes(TArray<FBox>& OutLocalBoxes) const
{
	OutLocalBoxes.Reset();
	if (AnchorMode == EChaosDestructibleAnchorMode::None)
	{
		return;
	}

	const FBox LocalBounds = ResolveLocalRestBounds();
	if (!LocalBounds.IsValid)
	{
		return;
	}

	const FVector Size = LocalBounds.GetSize();
	if (Size.X < 1.0 || Size.Y < 1.0 || Size.Z < 1.0)
	{
		return;
	}

	// 兼顾中小物件的最小锚定带与大型墙体/建筑的碎块尺度，按比例缩放并钳制，保证外框碎块质心稳定锚定且中段留有充足可斩空间
	const double BaseBand = static_cast<double>(AnchorBandThicknessCm);
	const double SafeZBand = FMath::Clamp(FMath::Max(BaseBand, Size.Z * 0.16), 10.0, Size.Z * 0.24);
	const double SafeXBand = FMath::Clamp(FMath::Max(BaseBand, Size.X * 0.08), 10.0, Size.X * 0.18);
	const double SafeYBand = FMath::Clamp(FMath::Max(BaseBand, Size.Y * 0.08), 10.0, Size.Y * 0.18);
	constexpr double PadCm = 15.0;

	// 1. 摩天楼单层核心承重锚定：仅锁中央 40% 核心筒（留出四周外立面与退台皮层自由斩碎），薄幕墙板退化为仅锁底缘
	if (AnchorMode == EChaosDestructibleAnchorMode::SkyscraperFloorBand)
	{
		const double CoreInsetX = FMath::Max(Size.X * 0.30, 120.0);
		const double CoreInsetY = FMath::Max(Size.Y * 0.30, 120.0);
		if (Size.X > CoreInsetX * 2.2 && Size.Y > CoreInsetY * 2.2)
		{
			OutLocalBoxes.Add(FBox(
				FVector(LocalBounds.Min.X + CoreInsetX, LocalBounds.Min.Y + CoreInsetY, LocalBounds.Min.Z - PadCm),
				FVector(LocalBounds.Max.X - CoreInsetX, LocalBounds.Max.Y - CoreInsetY, LocalBounds.Max.Z + PadCm)));
		}
		else
		{
			const double ThinSillBand = FMath::Clamp(Size.Z * 0.14, 10.0, 60.0);
			OutLocalBoxes.Add(FBox(
				FVector(LocalBounds.Min.X - PadCm, LocalBounds.Min.Y - PadCm, LocalBounds.Min.Z - PadCm),
				FVector(LocalBounds.Max.X + PadCm, LocalBounds.Max.Y + PadCm, LocalBounds.Min.Z + ThinSillBand)));
		}
		return;
	}

	// 2. 底部地基锚定带（BottomBase 与 PerimeterFrame 均包含）
	OutLocalBoxes.Add(FBox(
		FVector(LocalBounds.Min.X - PadCm, LocalBounds.Min.Y - PadCm, LocalBounds.Min.Z - PadCm),
		FVector(LocalBounds.Max.X + PadCm, LocalBounds.Max.Y + PadCm, LocalBounds.Min.Z + SafeZBand)));

	if (AnchorMode == EChaosDestructibleAnchorMode::BottomBase)
	{
		return;
	}

	// 3. 长轴两侧边框锚定带（PerimeterFrame）：仅固定底边与左右端承重边框（不锚顶边），避免纯断连横斩后上半截悬停在空中
	if (Size.X >= Size.Y)
	{
		OutLocalBoxes.Add(FBox(
			FVector(LocalBounds.Min.X - PadCm, LocalBounds.Min.Y - PadCm, LocalBounds.Min.Z - PadCm),
			FVector(LocalBounds.Min.X + SafeXBand, LocalBounds.Max.Y + PadCm, LocalBounds.Max.Z + PadCm)));
		OutLocalBoxes.Add(FBox(
			FVector(LocalBounds.Max.X - SafeXBand, LocalBounds.Min.Y - PadCm, LocalBounds.Min.Z - PadCm),
			FVector(LocalBounds.Max.X + PadCm, LocalBounds.Max.Y + PadCm, LocalBounds.Max.Z + PadCm)));
	}
	else
	{
		OutLocalBoxes.Add(FBox(
			FVector(LocalBounds.Min.X - PadCm, LocalBounds.Min.Y - PadCm, LocalBounds.Min.Z - PadCm),
			FVector(LocalBounds.Max.X + PadCm, LocalBounds.Min.Y + SafeYBand, LocalBounds.Max.Z + PadCm)));
		OutLocalBoxes.Add(FBox(
			FVector(LocalBounds.Min.X - PadCm, LocalBounds.Max.Y - SafeYBand, LocalBounds.Min.Z - PadCm),
			FVector(LocalBounds.Max.X + PadCm, LocalBounds.Max.Y + PadCm, LocalBounds.Max.Z + PadCm)));
	}
}

FBox AChaosDestructibleActor::ResolveLocalRestBounds() const
{
	const UGeometryCollectionComponent* GCComp = GetGeometryCollectionComponent();
	if (!IsValid(GCComp))
	{
		return FBox(ForceInit);
	}

	if (const UGeometryCollection* RestCollection = GCComp->GetRestCollection())
	{
		const FBoxSphereBounds LocalSphereBounds = GCComp->CalcBounds(FTransform::Identity);
		const FBox LocalBox = LocalSphereBounds.GetBox();
		if (LocalBox.IsValid && !LocalBox.GetSize().IsNearlyZero())
		{
			return LocalBox;
		}
		if (RestCollection->GetGeometryCollection().IsValid())
		{
			return GCComp->Bounds.GetBox().InverseTransformBy(GCComp->GetComponentTransform());
		}
	}

	const FBox WorldBox = GCComp->Bounds.GetBox();
	if (WorldBox.IsValid && !WorldBox.GetSize().IsNearlyZero())
	{
		return WorldBox.InverseTransformBy(GCComp->GetComponentTransform());
	}

	return FBox(ForceInit);
}
