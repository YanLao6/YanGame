#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"

#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/Crc.h"
#include "Misc/ScopeRWLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanWorldTriggerRegistry)

namespace YanWorldTriggerConstants
{
	constexpr float LaunchTargetXYBounds = 5500.0f;
	constexpr float LaunchTargetZBounds  = 500.0f;
	constexpr float MaxTargetLaunchSpeed = 12000.0f;
}

void FYanWorldTriggerRegistry::SetTeleporter(int32 TriggerId, const FYanTeleporterRegistration& Data)
{
	if (TriggerId == 0 || Data.Destinations.IsEmpty())
	{
		return;
	}

	FYanTeleporterRegistration Normalized = Data;
	Normalized.TriggerTransform.SetScale3D(FVector::OneVector);
	Normalized.TriggerBoxExtent   = Normalized.TriggerBoxExtent.GetAbs();
	Normalized.PortalNormal       = Normalized.PortalNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	Normalized.MaxRelativeOffsetZ = FMath::Max(0.0f, Normalized.MaxRelativeOffsetZ);
	for (FYanTeleporterDestination& Dest : Normalized.Destinations)
	{
		Dest.ExitForward = Dest.ExitForward.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	}

	Normalized.Destinations.Sort([](const FYanTeleporterDestination& A, const FYanTeleporterDestination& B)
	{
		return A.DestinationId < B.DestinationId;
	});
	UE::TWriteScopeLock WriteLock(Lock);
	Teleporters.Add(TriggerId, MoveTemp(Normalized));
}

void FYanWorldTriggerRegistry::SetLaunchPad(int32 TriggerId, const FYanLaunchPadRegistration& Data)
{
	if (TriggerId == 0)
	{
		return;
	}

	FYanLaunchPadRegistration Normalized = Data;
	Normalized.SphereRadius              = FMath::Max(0.0f, Normalized.SphereRadius);
	Normalized.Target.X                  = FMath::Clamp(Normalized.Target.X, -YanWorldTriggerConstants::LaunchTargetXYBounds, YanWorldTriggerConstants::LaunchTargetXYBounds);
	Normalized.Target.Y                  = 0.0;
	Normalized.Target.Z                  = FMath::Clamp(Normalized.Target.Z, -YanWorldTriggerConstants::LaunchTargetZBounds, YanWorldTriggerConstants::LaunchTargetZBounds);

	UE::TWriteScopeLock WriteLock(Lock);
	LaunchPads.Add(TriggerId, MoveTemp(Normalized));
}

void FYanWorldTriggerRegistry::RemoveTrigger(int32 TriggerId)
{
	if (TriggerId == 0)
	{
		return;
	}

	UE::TWriteScopeLock WriteLock(Lock);
	Teleporters.Remove(TriggerId);
	LaunchPads.Remove(TriggerId);
}

void FYanWorldTriggerRegistry::Reset()
{
	UE::TWriteScopeLock WriteLock(Lock);
	Teleporters.Empty();
	LaunchPads.Empty();
}

bool FYanWorldTriggerRegistry::FindTeleporter(int32 TriggerId, FYanTeleporterRegistration& OutData) const
{
	UE::TReadScopeLock ReadLock(Lock);
	if (const FYanTeleporterRegistration* Found = Teleporters.Find(TriggerId))
	{
		OutData = *Found;
		return true;
	}
	return false;
}

bool FYanWorldTriggerRegistry::FindLaunchPad(int32 TriggerId, FYanLaunchPadRegistration& OutData) const
{
	UE::TReadScopeLock ReadLock(Lock);
	if (const FYanLaunchPadRegistration* Found = LaunchPads.Find(TriggerId))
	{
		OutData = *Found;
		return true;
	}
	return false;
}

void FYanWorldTriggerRegistry::UpdatePortalEntries(TArray<FPortalEntry>& Entries, const FVector& Location, const FVector& Velocity,
	const float CapsuleRadius, const float CapsuleHalfHeight, const uint32 TeleportCount) const
{
	UE::TReadScopeLock ScopeLock(Lock);
	Entries.RemoveAll([&](const FPortalEntry& Entry)
	{
		const auto* Portal = Teleporters.Find(Entry.TriggerId);
		return !Portal || !IsCapsuleWithinBox(Location, CapsuleRadius, CapsuleHalfHeight,
			Portal->TriggerTransform, Portal->TriggerBoxExtent, 0.f);
	});

	for (const auto& [TriggerId, Portal] : Teleporters)
	{
		if (Portal.Destinations.IsEmpty()
		    || !IsCapsuleWithinBox(Location, CapsuleRadius, CapsuleHalfHeight, Portal.TriggerTransform, Portal.TriggerBoxExtent, 0.f)
		    || Entries.ContainsByPredicate([TriggerId](const FPortalEntry& Entry) { return Entry.TriggerId == TriggerId; }))
		{
			continue;
		}

		const uint32 PortalSeed = HashCombineFast(static_cast<uint32>(TriggerId), TeleportCount);
		const FRandomStream Random(static_cast<int32>(PortalSeed));
		const auto& Destination = Portal.Destinations[Random.RandRange(0, Portal.Destinations.Num() - 1)];
		const double Side = FVector::DotProduct(Location - Portal.PortalLocation, Portal.PortalNormal);
		const bool bFront = FMath::IsNearlyZero(Side) ? FVector::DotProduct(Velocity, Portal.PortalNormal) <= 0.0 : Side > 0.0;
		Entries.Add({TriggerId, Destination.DestinationId, bFront, false});
	}
	Entries.Sort([](const FPortalEntry& A, const FPortalEntry& B) { return A.TriggerId < B.TriggerId; });
}

bool FYanWorldTriggerRegistry::IsCapsuleWithinBox(const FVector& CapsuleCenter, float CapsuleRadius, float CapsuleHalfHeight, const FTransform& BoxTransform, const FVector& BoxExtent, float Tolerance)
{
	const float ExpandedRadius = FMath::Max(0.0f, CapsuleRadius + Tolerance);
	const float HalfSegment    = FMath::Max(0.0f, CapsuleHalfHeight - FMath::Max(0.0f, CapsuleRadius));

	const FVector WorldP0 = CapsuleCenter - FVector(0.0, 0.0, HalfSegment);
	const FVector WorldP1 = CapsuleCenter + FVector(0.0, 0.0, HalfSegment);

	const FVector LocalA = BoxTransform.InverseTransformPositionNoScale(WorldP0);
	const FVector LocalB = BoxTransform.InverseTransformPositionNoScale(WorldP1);
	const FVector Delta  = LocalB - LocalA;
	const FVector Extent = BoxExtent.GetAbs();

	auto EvalPointDistSq = [&LocalA, &Delta, &Extent](double T) -> double
		{
			const FVector P  = LocalA + Delta * T;
			const double  DX = FMath::Max(0.0, FMath::Abs(P.X) - Extent.X);
			const double  DY = FMath::Max(0.0, FMath::Abs(P.Y) - Extent.Y);
			const double  DZ = FMath::Max(0.0, FMath::Abs(P.Z) - Extent.Z);
			return DX * DX + DY * DY + DZ * DZ;
		};

	TArray<double, TInlineAllocator<8>> Breakpoints;
	Breakpoints.Add(0.0);
	Breakpoints.Add(1.0);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double D = Delta[Axis];
		if (FMath::Abs(D) > UE_DOUBLE_SMALL_NUMBER)
		{
			Breakpoints.Add(FMath::Clamp((-Extent[Axis] - LocalA[Axis]) / D, 0.0, 1.0));
			Breakpoints.Add(FMath::Clamp((+Extent[Axis] - LocalA[Axis]) / D, 0.0, 1.0));
		}
	}
	Breakpoints.Sort();

	double MinDistSq = FMath::Min(EvalPointDistSq(0.0), EvalPointDistSq(1.0));
	for (int32 Idx = 0; Idx + 1 < Breakpoints.Num(); ++Idx)
	{
		const double T0 = Breakpoints[Idx];
		const double T1 = Breakpoints[Idx + 1];
		if (T1 - T0 <= UE_DOUBLE_KINDA_SMALL_NUMBER)
		{
			continue;
		}

		const FVector Mid   = LocalA + Delta * (0.5 * (T0 + T1));
		double        QuadA = 0.0;
		double        QuadB = 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (Mid[Axis] > Extent[Axis])
			{
				const double C = LocalA[Axis] - Extent[Axis];
				QuadA          += Delta[Axis] * Delta[Axis];
				QuadB          += C * Delta[Axis];
			}
			else if (Mid[Axis] < -Extent[Axis])
			{
				const double C = LocalA[Axis] + Extent[Axis];
				QuadA          += Delta[Axis] * Delta[Axis];
				QuadB          += C * Delta[Axis];
			}
		}

		if (QuadA > UE_DOUBLE_SMALL_NUMBER)
		{
			const double TStar = FMath::Clamp(-QuadB / QuadA, T0, T1);
			MinDistSq          = FMath::Min(MinDistSq, EvalPointDistSq(TStar));
		}
		else
		{
			MinDistSq = FMath::Min(MinDistSq, EvalPointDistSq(T0));
		}
	}

	return MinDistSq <= FMath::Square(static_cast<double>(ExpandedRadius));
}

bool FYanWorldTriggerRegistry::IsCapsuleWithinSphere(const FVector& CapsuleCenter, float CapsuleRadius, float CapsuleHalfHeight, const FVector& SphereCenter, float SphereRadius, float Tolerance)
{
	const float CombinedRadius = FMath::Max(0.0f, SphereRadius) + FMath::Max(0.0f, CapsuleRadius) + Tolerance;
	if (CombinedRadius <= 0.0f)
	{
		return false;
	}

	const float   HalfSegment = FMath::Max(0.0f, CapsuleHalfHeight - FMath::Max(0.0f, CapsuleRadius));
	const FVector SegStart    = CapsuleCenter - FVector(0.0, 0.0, HalfSegment);
	const FVector SegEnd      = CapsuleCenter + FVector(0.0, 0.0, HalfSegment);
	const double  Dist        = FMath::PointDistToSegment(SphereCenter, SegStart, SegEnd);
	return Dist <= static_cast<double>(CombinedRadius);
}

FVector FYanWorldTriggerRegistry::ComputeLaunchPadVelocity(const FYanLaunchPadRegistration& Pad, const FVector& PawnForward)
{
	if (Pad.bVerticalOnly)
	{
		return FVector(PawnForward.X, PawnForward.Y, Pad.UpOverride);
	}

	if (!Pad.bUseTarget)
	{
		return FVector(PawnForward.X, PawnForward.Y, Pad.UpOverride) * Pad.Multiplier;
	}

	const float   HorizontalSpeed = static_cast<float>(Pad.Target.Size2D()) * 2.1f;
	const float   VerticalSpeed   = FMath::Clamp(static_cast<float>(Pad.Target.Z) * 2.0f, 250.0f, 850.0f);
	const FVector LaunchVelocity(PawnForward.X * HorizontalSpeed, PawnForward.Y * HorizontalSpeed, VerticalSpeed);
	return LaunchVelocity.GetClampedToMaxSize(YanWorldTriggerConstants::MaxTargetLaunchSpeed);
}

UYanWorldTriggerSubsystem::UYanWorldTriggerSubsystem()
	: Registry(MakeShared<FYanWorldTriggerRegistry>())
{}

void UYanWorldTriggerSubsystem::Deinitialize()
{
	Registry->Reset();
	Super::Deinitialize();
}

int32 UYanWorldTriggerSubsystem::ComputeTriggerIdFromPath(const FString& PathName)
{
	if (PathName.IsEmpty())
	{
		return 0;
	}

	FString CanonicalPath = PathName;
	while (true)
	{
		FString Stripped = UWorld::RemovePIEPrefix(CanonicalPath);
		if (Stripped == CanonicalPath)
		{
			break;
		}
		CanonicalPath = MoveTemp(Stripped);
	}

	CanonicalPath.ToLowerInline();
	const uint32 Hash      = FCrc::StrCrc32(*CanonicalPath);
	const int32  TriggerId = static_cast<int32>(Hash);
	return TriggerId != 0 ? TriggerId : 1;
}

int32 UYanWorldTriggerSubsystem::ComputeTriggerId(const AActor* TriggerActor)
{
	return IsValid(TriggerActor) ? ComputeTriggerIdFromPath(TriggerActor->GetPathName()) : 0;
}

int32 UYanWorldTriggerSubsystem::RegisterTeleporter(AActor* TeleporterActor, UBoxComponent* TriggerBox, const FYanTeleporterRegistration& Params)
{
	if (!IsValid(TeleporterActor) || Params.Destinations.IsEmpty())
	{
		return 0;
	}

	UWorld*                    World     = TeleporterActor->GetWorld();
	UYanWorldTriggerSubsystem* Subsystem = World ? World->GetSubsystem<UYanWorldTriggerSubsystem>() : nullptr;
	if (!Subsystem)
	{
		return 0;
	}

	const int32 TriggerId = ComputeTriggerId(TeleporterActor);
	if (TriggerId == 0)
	{
		return 0;
	}

	FYanTeleporterRegistration Snapshot = Params;
	if (IsValid(TriggerBox))
	{
		Snapshot.TriggerTransform = FTransform(TriggerBox->GetComponentQuat(), TriggerBox->GetComponentLocation(), FVector::OneVector);
		Snapshot.TriggerBoxExtent = TriggerBox->GetScaledBoxExtent();
	}

	Subsystem->Registry->SetTeleporter(TriggerId, Snapshot);
	return TriggerId;
}

int32 UYanWorldTriggerSubsystem::RegisterLaunchPad(AActor* LaunchPadActor, USphereComponent* TriggerSphere, const FYanLaunchPadRegistration& Params)
{
	if (!IsValid(LaunchPadActor))
	{
		return 0;
	}

	UWorld*                    World     = LaunchPadActor->GetWorld();
	UYanWorldTriggerSubsystem* Subsystem = World ? World->GetSubsystem<UYanWorldTriggerSubsystem>() : nullptr;
	if (!Subsystem)
	{
		return 0;
	}

	const int32 TriggerId = ComputeTriggerId(LaunchPadActor);
	if (TriggerId == 0)
	{
		return 0;
	}

	FYanLaunchPadRegistration Snapshot = Params;
	if (IsValid(TriggerSphere))
	{
		Snapshot.SphereCenter = TriggerSphere->GetComponentLocation();
		Snapshot.SphereRadius = TriggerSphere->GetScaledSphereRadius();
	}

	Subsystem->Registry->SetLaunchPad(TriggerId, Snapshot);
	return TriggerId;
}

void UYanWorldTriggerSubsystem::UnregisterTrigger(AActor* TriggerActor)
{
	if (!IsValid(TriggerActor))
	{
		return;
	}

	if (UWorld* World = TriggerActor->GetWorld())
	{
		if (UYanWorldTriggerSubsystem* Subsystem = World->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Subsystem->Registry->RemoveTrigger(ComputeTriggerId(TriggerActor));
		}
	}
}
