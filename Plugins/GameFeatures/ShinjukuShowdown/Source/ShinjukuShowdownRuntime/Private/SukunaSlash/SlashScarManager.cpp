#include "SukunaSlash/SlashScarManager.h"

#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlashScarManager)

ASlashScarManager::ASlashScarManager(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = false;

	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicateMovement(false);

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("RootComponent"));
	SetRootComponent(Root);
}

ASlashScarManager* ASlashScarManager::FindInWorld(const UWorld* World)
{
	if (World == nullptr)
	{
		return nullptr;
	}

	for (TActorIterator<ASlashScarManager> It(World); It; ++It)
	{
		ASlashScarManager* Candidate = *It;
		if (IsValid(Candidate))
		{
			return Candidate;
		}
	}

	return nullptr;
}

void ASlashScarManager::BeginPlay()
{
	Super::BeginPlay();

	ScarLog.OwnerManager = this;

	if (!HasAuthority())
	{
		ReplayPendingClientScars();
	}

	if (DebrisTimeDilationState.FieldId > 0)
	{
		PushDebrisTimeDilationStateToSubsystem();
	}
}

void ASlashScarManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	for (UDecalComponent* Decal : ActiveScarDecals)
	{
		if (IsValid(Decal))
		{
			Decal->DestroyComponent();
		}
	}
	ActiveScarDecals.Reset();
	MostRecentScarDecal = nullptr;

	Super::EndPlay(EndPlayReason);
}

void ASlashScarManager::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASlashScarManager, ScarLog);
	DOREPLIFETIME(ASlashScarManager, DebrisTimeDilationState);
}

void ASlashScarManager::RecordSurfaceScar(
	const FVector& ScarLocation,
	const FVector& SurfaceNormal,
	const FVector& SlashDirection,
	const float ScarLengthCm,
	const float ScarWidthCm)
{
	if (!HasAuthority())
	{
		return;
	}

	const FVector SafeNormal = SurfaceNormal.IsNearlyZero() ? FVector::UpVector : SurfaceNormal.GetSafeNormal();
	FVector ProjectedAxis = (SlashDirection - SafeNormal * FVector::DotProduct(SlashDirection, SafeNormal)).GetSafeNormal();
	if (ProjectedAxis.IsNearlyZero())
	{
		ProjectedAxis = FVector::CrossProduct(SafeNormal, FMath::Abs(SafeNormal.Z) < 0.9 ? FVector::UpVector : FVector::RightVector).GetSafeNormal();
	}

	FSlashScarEventRecord& Record = ScarLog.Items.Emplace_GetRef();
	Record.EventId = NextEventId++;
	Record.WorldLocation = ScarLocation;
	Record.SurfaceNormal = SafeNormal;
	Record.SlashAxis = ProjectedAxis;
	Record.LengthCm = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(ScarLengthCm), 20, 4000));
	Record.WidthCm = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(ScarWidthCm), 5, 500));
	ScarLog.MarkItemDirty(Record);
	ForceNetUpdate();

	if (GetNetMode() != NM_DedicatedServer)
	{
		SpawnPooledSlashScarDecal(Record);
	}
}

void ASlashScarManager::NotifyScarLogUpdated()
{
	if (!HasAuthority())
	{
		ReplayPendingClientScars();
	}

	if (DebrisTimeDilationState.FieldId > 0)
	{
		PushDebrisTimeDilationStateToSubsystem();
	}
}

const UChaosDestructionProfile* ASlashScarManager::GetEffectiveProfile() const
{
	if (IsValid(DestructionProfile))
	{
		return DestructionProfile;
	}
	return GetDefault<UChaosDestructionProfile>();
}

const UDecalComponent* ASlashScarManager::GetMostRecentScarDecal() const
{
	return IsValid(MostRecentScarDecal) ? MostRecentScarDecal.Get() : nullptr;
}

void ASlashScarManager::SetDebrisTimeDilationState(const FChaosDebrisTimeDilationState& NewState)
{
	if (!HasAuthority())
	{
		return;
	}

	DebrisTimeDilationState = NewState;
	ForceNetUpdate();
	PushDebrisTimeDilationStateToSubsystem();
}

void ASlashScarManager::OnRep_DebrisTimeDilationState()
{
	PushDebrisTimeDilationStateToSubsystem();
}

void ASlashScarManager::PushDebrisTimeDilationStateToSubsystem()
{
	if (UWorld* World = GetWorld())
	{
		if (UChaosSlashDestructionSubsystem* Subsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>())
		{
			Subsystem->ApplyReplicatedDebrisTimeDilationState(DebrisTimeDilationState);
		}
	}
}

void ASlashScarManager::SpawnPooledSlashScarDecal(const FSlashScarEventRecord& Record)
{
	const UChaosDestructionProfile* Profile = GetEffectiveProfile();
	const int32 MaxScars = (Profile != nullptr) ? FMath::Max(Profile->MaxActiveSlashScars, 1) : 128;
	const float ProjectionDepth = (Profile != nullptr) ? Profile->DefaultScarProjectionDepthCm : 90.0f;
	UMaterialInterface* ScarMat = (Profile != nullptr) ? Profile->SlashScarDecalMaterial.Get() : nullptr;

	UDecalComponent* DecalComp = nullptr;
	if (ActiveScarDecals.Num() < MaxScars)
	{
		DecalComp = NewObject<UDecalComponent>(this);
		if (DecalComp == nullptr)
		{
			return;
		}
		DecalComp->RegisterComponent();
		ActiveScarDecals.Add(DecalComp);
	}
	else
	{
		const int32 ReuseIdx = NextScarPoolIndex % ActiveScarDecals.Num();
		NextScarPoolIndex = (NextScarPoolIndex + 1) % ActiveScarDecals.Num();
		DecalComp = ActiveScarDecals[ReuseIdx];
		if (!IsValid(DecalComp))
		{
			DecalComp = NewObject<UDecalComponent>(this);
			if (DecalComp == nullptr)
			{
				return;
			}
			DecalComp->RegisterComponent();
			ActiveScarDecals[ReuseIdx] = DecalComp;
		}
	}

	// UE Deferred Decal 按 DecalVector.zyx 映射 UV：局部 X 为投射深度，局部 Z 为 UV.x（斩痕长轴），局部 Y 为 UV.y（斩痕宽轴）
	const FVector SafeNormal = FVector(Record.SurfaceNormal).GetSafeNormal();
	const FVector SafeSlashAxis = FVector(Record.SlashAxis).GetSafeNormal();
	const FMatrix DecalMatrix = FRotationMatrix::MakeFromXZ(-SafeNormal, SafeSlashAxis);

	const float HalfLength = static_cast<float>(FMath::Max<uint16>(Record.LengthCm, 40)) * 0.5f;
	const float HalfWidth = static_cast<float>(FMath::Max<uint16>(Record.WidthCm, 10)) * 0.5f;

	DecalComp->DecalSize = FVector(ProjectionDepth * 0.5f, HalfWidth, HalfLength);
	if (ScarMat != nullptr)
	{
		DecalComp->SetDecalMaterial(ScarMat);
	}
	DecalComp->SetWorldLocationAndRotation(FVector(Record.WorldLocation), DecalMatrix.Rotator());
	DecalComp->SetFadeScreenSize(0.0005f);
	DecalComp->MarkRenderStateDirty();

	MostRecentScarDecal = DecalComp;
}

void ASlashScarManager::ReplayPendingClientScars()
{
	if (HasAuthority())
	{
		return;
	}

	TArray<FSlashScarEventRecord> PendingRecords;
	for (const FSlashScarEventRecord& Record : ScarLog.Items)
	{
		if (Record.EventId > LastReplayedClientEventId)
		{
			PendingRecords.Add(Record);
		}
	}

	if (PendingRecords.IsEmpty())
	{
		return;
	}

	PendingRecords.Sort([](const FSlashScarEventRecord& A, const FSlashScarEventRecord& B)
	{
		return A.EventId < B.EventId;
	});

	for (const FSlashScarEventRecord& Record : PendingRecords)
	{
		if (GetNetMode() != NM_DedicatedServer)
		{
			SpawnPooledSlashScarDecal(Record);
		}
		LastReplayedClientEventId = Record.EventId;
	}
}
