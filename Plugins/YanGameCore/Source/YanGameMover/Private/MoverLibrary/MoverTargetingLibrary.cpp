#include "MoverLibrary/MoverTargetingLibrary.h"

#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "GameFramework/Pawn.h"
#include "Components/CapsuleComponent.h"
#include "Messages/VerbMessageHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverTargetingLibrary)

bool UMoverTargetingLibrary::LineTraceForGrapple(UMoverComponent* MoverComp, float MaxDistance, FVector& OutImpactPoint)
{
	if (!MoverComp)
	{
		return false;
	}
	const APawn* Pawn = Cast<APawn>(MoverComp->GetOwner());
	if (!Pawn)
	{
		return false;
	}
	// 取位口径与 GetOwnerViewLocationAndForward 一致：原点用 Pawn 视点、方向用输入 ControlRotation，
	// 与其他瞄准逻辑共享取位规则；历史命中校验仍需对应模拟帧的快照。
	const FVector                  Start       = Pawn->GetPawnViewLocation();
	const FCharacterDefaultInputs* CharInputs  = MoverComp->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FRotator                 AimRotation = CharInputs ? CharInputs->ControlRotation : Pawn->GetActorRotation();
	const FVector                  Forward     = AimRotation.Vector();
	const FVector                  End         = Start + Forward * MaxDistance;

	FHitResult            HitResult;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GrappleTrace), false);
	Params.AddIgnoredActor(Pawn);

	const bool bHit = MoverComp->GetWorld()->LineTraceSingleByChannel(HitResult, Start, End, ECC_Visibility, Params);
	if (bHit)
	{
		OutImpactPoint = HitResult.ImpactPoint;
	}
	return bHit;
}

bool UMoverTargetingLibrary::SweepBlinkTarget(UMoverComponent* MoverComp, FVector Direction, float MaxDistance, FVector& OutTargetLocation)
{
	if (!MoverComp || MaxDistance <= 0.f)
	{
		return false;
	}

	const UPrimitiveComponent* UpdatedPrimitive = Cast<UPrimitiveComponent>(MoverComp->GetUpdatedComponent());
	if (!UpdatedPrimitive)
	{
		return false;
	}

	const FVector BlinkDir = Direction.GetSafeNormal();
	if (BlinkDir.IsNearlyZero())
	{
		return false;
	}

	// 用角色自身的胶囊做扫描，落点才保证容得下角色；取不到胶囊时退化为射线，
	// 此时落点仅保证视线可达，可能贴得过近
	const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(UpdatedPrimitive);
	const FCollisionShape    Shape   = Capsule
		                                   ? FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight())
		                                   : FCollisionShape::MakeSphere(1.f);

	const FVector Start = UpdatedPrimitive->GetComponentLocation();
	const FVector End   = Start + BlinkDir * MaxDistance;

	FHitResult            HitResult;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BlinkTargetSweep), false);
	Params.AddIgnoredActor(MoverComp->GetOwner());

	const bool bBlocked = MoverComp->GetWorld()->SweepSingleByChannel(
		HitResult,
		Start,
		End,
		UpdatedPrimitive->GetComponentQuat(),
		UpdatedPrimitive->GetCollisionObjectType(),
		Shape,
		Params);

	// 命中时 HitResult.Location 已是形状停靠位置，再沿反向退开一点，
	// 避免终点紧贴表面导致后续移动被判定为持续碰撞
	constexpr float SurfaceClearance = 2.f;
	OutTargetLocation                = bBlocked ? (HitResult.Location - BlinkDir * SurfaceClearance) : End;

	return true;
}

APawn* UMoverTargetingLibrary::FindClinchTarget(UMoverComponent* MoverComp,
                                                     float            SearchRadius,
                                                     float            HalfAngleDegrees,
                                                     float            SurfaceClearance,
                                                     FVector&         OutAnchorPoint)
{
	AActor* OwnerActor = MoverComp ? MoverComp->GetOwner() : nullptr;
	UWorld* World      = OwnerActor ? OwnerActor->GetWorld() : nullptr;
	if (!World || SearchRadius <= 0.f)
	{
		return nullptr;
	}

	// 撞上去才算命中，故以速度为方向基准；速度过小时无从判断撞击方向，退化到角色朝向
	FVector ImpactDir = MoverComp->GetVelocity().GetSafeNormal2D();
	if (ImpactDir.IsNearlyZero())
	{
		ImpactDir = OwnerActor->GetActorForwardVector().GetSafeNormal2D();
	}

	const FVector Origin = OwnerActor->GetActorLocation();

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ClinchTargetGather), /*bTraceComplex=*/false);
	QueryParams.AddIgnoredActor(OwnerActor);

	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByObjectType(Overlaps,
	                                Origin,
	                                FQuat::Identity,
	                                FCollisionObjectQueryParams(ECC_Pawn),
	                                FCollisionShape::MakeSphere(SearchRadius),
	                                QueryParams);

	const float MinImpactDot = FMath::Cos(FMath::DegreesToRadians(HalfAngleDegrees));

	APawn* BestTarget      = nullptr;
	float  BestDistSquared = TNumericLimits<float>::Max();

	for (const FOverlapResult& Overlap : Overlaps)
	{
		APawn* Candidate = Cast<APawn>(Overlap.GetActor());

		// 同一 Actor 可能有多个组件落在球内，命中最近者即可，无须去重
		if (!Candidate || Candidate == OwnerActor)
		{
			continue;
		}

		if (!UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Candidate))
		{
			continue;
		}

		const FVector ToTarget    = Candidate->GetActorLocation() - Origin;
		const FVector ToTargetDir = ToTarget.GetSafeNormal2D();
		if (ToTargetDir.IsNearlyZero() || FVector::DotProduct(ImpactDir, ToTargetDir) < MinImpactDot)
		{
			continue;
		}

		// 视线遮挡校验：禁止隔着实体墙壁发起贴身抓取或贴墙推进
		FCollisionQueryParams LOSParams(SCENE_QUERY_STAT(ClinchTargetLOS), /*bTraceComplex=*/false);
		LOSParams.AddIgnoredActor(OwnerActor);
		LOSParams.AddIgnoredActor(Candidate);
		FHitResult BlockingHit;
		if (World->LineTraceSingleByChannel(BlockingHit, Origin, Candidate->GetActorLocation(), ECC_Visibility, LOSParams))
		{
			continue;
		}

		const float DistSquared = ToTarget.SizeSquared();
		if (DistSquared < BestDistSquared)
		{
			BestDistSquared = DistSquared;
			BestTarget      = Candidate;
		}
	}

	if (!BestTarget)
	{
		return nullptr;
	}

	// 贴身距离取双方胶囊半径之和：小于此值两个物理体即产生穿透，
	// 接触约束会持续把贴住的双方推开
	float ClinchDistance = SurfaceClearance;
	if (const UCapsuleComponent* OwnCapsule = Cast<UCapsuleComponent>(MoverComp->GetUpdatedComponent()))
	{
		ClinchDistance += OwnCapsule->GetScaledCapsuleRadius();
	}
	if (const UCapsuleComponent* TargetCapsule = BestTarget->FindComponentByClass<UCapsuleComponent>())
	{
		ClinchDistance += TargetCapsule->GetScaledCapsuleRadius();
	}

	const FVector TargetLocation = BestTarget->GetActorLocation();

	// 从目标指向发起方的水平方向：抓取者停在自己冲来的那一侧，而非穿到对面
	FVector AwayDir = (Origin - TargetLocation).GetSafeNormal2D();
	if (AwayDir.IsNearlyZero())
	{
		AwayDir = -ImpactDir;
	}

	// 与目标等高：双方靠同一运动方程保持同步下落，存在高度差则一方先落地，守恒即被打破
	OutAnchorPoint = TargetLocation + AwayDir * ClinchDistance;

	return BestTarget;
}

bool UMoverTargetingLibrary::TraceWallGrindPath(UMoverComponent* MoverComp,
                                                     FVector          TargetLocation,
                                                     float            WallProbeDistance,
                                                     float            PairSeparation,
                                                     float            StepDistance,
                                                     float            Deceleration,
                                                     int32            MaxPoints,
                                                     TArray<FVector>& OutPath,
                                                     float&           OutEntrySpeed)
{
	FVector UnusedWallNormal;
	return TraceWallGrindPathWithNormal(MoverComp, TargetLocation, WallProbeDistance, PairSeparation, StepDistance,
		Deceleration, MaxPoints, OutPath, OutEntrySpeed, UnusedWallNormal);
}

bool UMoverTargetingLibrary::TraceWallGrindPathWithNormal(UMoverComponent* MoverComp, FVector TargetLocation, float WallProbeDistance,
	float WallClearance, float StepDistance, float Deceleration, int32 MaxPoints, TArray<FVector>& OutPath,
	float& OutEntrySpeed, FVector& OutWallNormal)
{
	AActor* OwnerActor = MoverComp ? MoverComp->GetOwner() : nullptr;
	UWorld* World      = OwnerActor ? OwnerActor->GetWorld() : nullptr;
	if (!World || WallProbeDistance <= 0.f || StepDistance <= 0.f)
	{
		return false;
	}

	// 推进方向以速度为基准：本机制由撞击触发，判定的是「往哪撞」而非「往哪看」
	const FVector PushDir = MoverComp->GetVelocity().GetSafeNormal2D();
	if (PushDir.IsNearlyZero())
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallGrindPathTrace), /*bTraceComplex=*/false);
	QueryParams.AddIgnoredActor(OwnerActor);
	const FCollisionObjectQueryParams StaticWalls(ECC_WorldStatic);

	// 从目标位置向前只探查静态墙体，不能把 Pawn 或其他动态实体当成墙。
	FHitResult WallHit;
	if (!World->LineTraceSingleByObjectType(WallHit, TargetLocation, TargetLocation + PushDir * WallProbeDistance, StaticWalls, QueryParams))
	{
		return false;
	}

	// 只取水平分量：本机制限定竖直墙面，斜面与天花板不在覆盖范围内
	FVector WallNormal = WallHit.ImpactNormal.GetSafeNormal2D();
	if (WallNormal.IsNearlyZero())
	{
		return false;
	}

	OutWallNormal = WallNormal;

	// 沿墙方向为推进方向在墙面内的投影；正面垂直撞墙时无侧向分量，不构成推进
	FVector SlideDir = (PushDir - PushDir.Dot(WallNormal) * WallNormal).GetSafeNormal2D();
	if (SlideDir.IsNearlyZero())
	{
		return false;
	}

	OutEntrySpeed = static_cast<float>(FVector::DotProduct(MoverComp->GetVelocity(), SlideDir));
	if (OutEntrySpeed <= 0.f)
	{
		return false;
	}

	// 折线只需覆盖到理论停止距离；不减速时退化为按点数上限铺满
	const double StopDistance = (Deceleration > 0.f)
	                                ? FMath::Square(static_cast<double>(OutEntrySpeed)) / (2.0 * Deceleration)
	                                : static_cast<double>(StepDistance) * MaxPoints;

	const int32 PointBudget = FMath::Clamp(MaxPoints, 2, YanMoverInputs::MaxWallGrindPathPoints);

	OutPath.Reset();

	// 折线取发起方的行进位置：贴墙点再沿法线外推一个身位
	FVector CurrentPoint = WallHit.ImpactPoint + WallNormal * WallClearance;
	CurrentPoint.Z       = TargetLocation.Z;
	OutPath.Add(CurrentPoint);

	FVector CurrentNormal = WallNormal;
	FVector CurrentDir    = SlideDir;
	double  Accumulated   = 0.0;

	while (Accumulated < StopDistance && OutPath.Num() < PointBudget)
	{
		const FVector ProbeOrigin = CurrentPoint + CurrentDir * StepDistance;

		// 前方被挡即到此为止：内凹角或柱子处继续采样会让折线穿墙
		FHitResult ForwardHit;
		if (World->LineTraceSingleByChannel(ForwardHit, CurrentPoint, ProbeOrigin, ECC_WorldStatic, QueryParams))
		{
			break;
		}

		// 自前进后的位置回探墙面，法线随之更新，折线因而贴合曲面而非一路直线
		FHitResult SideHit;
		if (!World->LineTraceSingleByObjectType(SideHit, ProbeOrigin, ProbeOrigin - CurrentNormal * (WallClearance + WallProbeDistance), StaticWalls, QueryParams))
		{
			break;
		}

		const FVector NextNormal = SideHit.ImpactNormal.GetSafeNormal2D();
		if (NextNormal.IsNearlyZero())
		{
			break;
		}

		FVector NextPoint = SideHit.ImpactPoint + NextNormal * WallClearance;
		NextPoint.Z       = CurrentPoint.Z;

		const double StepLength = FVector::Distance(CurrentPoint, NextPoint);
		if (StepLength <= UE_DOUBLE_KINDA_SMALL_NUMBER)
		{
			break;
		}

		// 方向随新法线重新投影，转角处才不会切进墙里
		const FVector NextDir = (CurrentDir - CurrentDir.Dot(NextNormal) * NextNormal).GetSafeNormal2D();
		if (NextDir.IsNearlyZero())
		{
			break;
		}

		OutPath.Add(NextPoint);
		Accumulated += StepLength;

		CurrentPoint  = NextPoint;
		CurrentNormal = NextNormal;
		CurrentDir    = NextDir;
	}

	return OutPath.Num() >= 2;
}

bool UMoverTargetingLibrary::TraceWallDragSurfacePath(
	const UWorld* World,
	const FVector& Origin,
	const FVector& MoveVelocity,
	const FVector& FallbackSlideDirection,
	const FWallDragSurfaceTraceParams& Params,
	TConstArrayView<const AActor*> IgnoredActors,
	FWallDragSurfaceTraceResult& OutResult)
{
	OutResult = FWallDragSurfaceTraceResult();
	if (!World || Params.ProbeDistance <= 0.0f || Params.StepDistance <= 0.0f || Params.SphereRadius <= 0.0f)
	{
		return false;
	}

	FVector ProbeDir = MoveVelocity.GetSafeNormal();
	if (ProbeDir.IsNearlyZero())
	{
		ProbeDir = FallbackSlideDirection.GetSafeNormal();
	}
	if (ProbeDir.IsNearlyZero())
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragSurfaceInitialProbe), /*bTraceComplex=*/false);
	for (const AActor* Ignored : IgnoredActors)
	{
		if (IsValid(Ignored))
		{
			QueryParams.AddIgnoredActor(Ignored);
		}
	}

	FCollisionObjectQueryParams SurfaceObjects;
	SurfaceObjects.AddObjectTypesToQuery(ECC_WorldStatic);
	if (Params.bIncludeDestructible)
	{
		SurfaceObjects.AddObjectTypesToQuery(ECC_Destructible);
	}

	FHitResult InitialHit;
	const bool bHit = World->SweepSingleByObjectType(
		InitialHit,
		Origin,
		Origin + ProbeDir * Params.ProbeDistance,
		FQuat::Identity,
		SurfaceObjects,
		FCollisionShape::MakeSphere(Params.SphereRadius),
		QueryParams);

	if (!bHit)
	{
		return false;
	}

	return TraceWallDragSurfacePathFromHit(World, InitialHit, MoveVelocity, FallbackSlideDirection, Params, IgnoredActors, OutResult);
}

bool UMoverTargetingLibrary::TraceWallDragSurfacePathFromHit(
	const UWorld* World,
	const FHitResult& InitialHit,
	const FVector& MoveVelocity,
	const FVector& FallbackSlideDirection,
	const FWallDragSurfaceTraceParams& Params,
	TConstArrayView<const AActor*> IgnoredActors,
	FWallDragSurfaceTraceResult& OutResult)
{
	OutResult = FWallDragSurfaceTraceResult();
	if (!World || !InitialHit.bBlockingHit || Params.StepDistance <= 0.0f || Params.SphereRadius <= 0.0f)
	{
		return false;
	}

	const FVector InitialNormal = InitialHit.ImpactNormal.GetSafeNormal();
	OutResult.InitialImpactPoint   = InitialHit.ImpactPoint;
	OutResult.InitialSurfaceNormal = InitialNormal;
	OutResult.SurfaceType          = WallDragSurface::ClassifySurfaceNormal(InitialNormal, Params.GroundMinNormalZ, Params.CeilingMaxNormalZ);

	// 天花板或过陡倒悬不执行贴面拖拽，由调用方直接转入弹出甩飞
	if (OutResult.SurfaceType == ESurfaceDragType::Ceiling)
	{
		return false;
	}

	const FVector InitialTangent = WallDragSurface::ProjectDirectionOntoSurface(
		MoveVelocity,
		InitialNormal,
		FallbackSlideDirection,
		OutResult.SurfaceType,
		Params.MaxWallPitchDegrees);
	if (InitialTangent.IsNearlyZero())
	{
		return false;
	}

	OutResult.InitialTangent = InitialTangent;
	OutResult.EntrySpeed     = FMath::Max(Params.MinEntrySpeed, static_cast<float>(FVector::DotProduct(MoveVelocity, InitialTangent)));

	const double StopDistance = (Params.Deceleration > 0.0f && OutResult.EntrySpeed > 0.0f)
		? YanWallGrindPath::ComputeStopDistance(OutResult.EntrySpeed, Params.Deceleration)
		: static_cast<double>(Params.MaxDistance);
	const double TargetDistance = FMath::Min(static_cast<double>(Params.MaxDistance), StopDistance);
	const int32  PointBudget    = FMath::Clamp(Params.MaxPoints, 2, YanMoverInputs::MaxWallDragSurfacePoints);

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragSurfacePolyline), /*bTraceComplex=*/false);
	for (const AActor* Ignored : IgnoredActors)
	{
		if (IsValid(Ignored))
		{
			QueryParams.AddIgnoredActor(Ignored);
		}
	}

	FCollisionObjectQueryParams SurfaceObjects;
	SurfaceObjects.AddObjectTypesToQuery(ECC_WorldStatic);
	if (Params.bIncludeDestructible)
	{
		SurfaceObjects.AddObjectTypesToQuery(ECC_Destructible);
	}

	const FCollisionShape SideProbeShape = FCollisionShape::MakeSphere(Params.SphereRadius);
	const float ForwardRadius = FMath::Max(4.0f, FMath::Min(Params.SphereRadius, Params.CapsuleRadius - 4.0f));
	const FCollisionShape ForwardSweepShape = FCollisionShape::MakeSphere(ForwardRadius);

	auto ComputeAngleDeg = [](const FVector& NormalA, const FVector& NormalB) -> double
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(NormalA, NormalB), -1.0, 1.0)));
	};

	auto ProbeSurfaceFromOrigin = [&](const FVector& OriginPoint, const FVector& NormalDir, const float SupportDistance, FHitResult& OutSideHit) -> bool
	{
		const FVector SweepStart = OriginPoint + NormalDir * 12.0f;
		const FVector SweepEnd   = OriginPoint - NormalDir * (SupportDistance + Params.ProbeDistance);
		return World->SweepSingleByObjectType(OutSideHit, SweepStart, SweepEnd, FQuat::Identity, SurfaceObjects, SideProbeShape, QueryParams)
			&& !OutSideHit.bStartPenetrating;
	};

	const float InitialSupport = WallDragSurface::ComputeCapsuleSupportDistance(
		Params.CapsuleRadius, Params.CapsuleHalfHeight, InitialNormal, Params.SurfaceClearance);
	FVector CurrentPoint  = InitialHit.ImpactPoint + InitialNormal * InitialSupport;
	FVector CurrentNormal = InitialNormal;
	FVector CurrentDir    = InitialTangent;
	double  Accumulated   = 0.0;

	OutResult.SurfacePath.Add({CurrentPoint, CurrentNormal});

	while (Accumulated < TargetDistance && OutResult.SurfacePath.Num() < PointBudget)
	{
		const double RemainingDist = TargetDistance - Accumulated;
		const double EffectiveStep = FMath::Min(static_cast<double>(Params.StepDistance), FMath::Max(RemainingDist, 10.0));
		const FVector ProbeOrigin  = CurrentPoint + CurrentDir * EffectiveStep;

		// 1. 前向净空扫描：识别内凹障碍、柱子与墙底碰地转接
		FHitResult ForwardHit;
		if (World->SweepSingleByObjectType(ForwardHit, CurrentPoint, ProbeOrigin, FQuat::Identity, SurfaceObjects, ForwardSweepShape, QueryParams))
		{
			const FVector HitNormal = ForwardHit.ImpactNormal.GetSafeNormal();
			const ESurfaceDragType HitType = WallDragSurface::ClassifySurfaceNormal(HitNormal, Params.GroundMinNormalZ, Params.CeilingMaxNormalZ);

			if (OutResult.SurfaceType == ESurfaceDragType::Wall
				&& HitType == ESurfaceDragType::Ground
				&& Params.bDetectGroundTransition)
			{
				OutResult.bEndedAtGroundTransition = true;
				OutResult.GroundTransitionPoint    = ForwardHit.ImpactPoint;
				OutResult.GroundTransitionNormal   = HitNormal;
				if (ForwardHit.Distance > 15.0f && OutResult.SurfacePath.Num() < PointBudget)
				{
					const FVector SafeEnd = CurrentPoint + CurrentDir * FMath::Max(0.0f, ForwardHit.Distance - Params.SurfaceClearance);
					OutResult.SurfacePath.Add({SafeEnd, CurrentNormal});
				}
				break;
			}

			const double CornerAngleDeg = ComputeAngleDeg(CurrentNormal, HitNormal);
			if (HitType == OutResult.SurfaceType
				&& CornerAngleDeg <= static_cast<double>(Params.MaxConcaveCornerDegrees)
				&& !ForwardHit.bStartPenetrating)
			{
				const float NextSupport = WallDragSurface::ComputeCapsuleSupportDistance(
					Params.CapsuleRadius, Params.CapsuleHalfHeight, HitNormal, Params.SurfaceClearance);
				const FVector NextPoint = ForwardHit.ImpactPoint + HitNormal * NextSupport;
				const double StepLen = FVector::Distance(CurrentPoint, NextPoint);
				const FVector NextDir = WallDragSurface::ProjectDirectionOntoSurface(
					CurrentDir, HitNormal, FallbackSlideDirection, OutResult.SurfaceType, Params.MaxWallPitchDegrees);

				if (StepLen > 5.0 && !NextDir.IsNearlyZero())
				{
					OutResult.SurfacePath.Add({NextPoint, HitNormal});
					Accumulated   += StepLen;
					CurrentPoint  = NextPoint;
					CurrentNormal = HitNormal;
					CurrentDir    = NextDir;
					continue;
				}
			}

			OutResult.bEndedAtObstacle = true;
			if (ForwardHit.Distance > 15.0f && OutResult.SurfacePath.Num() < PointBudget)
			{
				const FVector SafeEnd = CurrentPoint + CurrentDir * FMath::Max(0.0f, ForwardHit.Distance - Params.SurfaceClearance);
				OutResult.SurfacePath.Add({SafeEnd, CurrentNormal});
			}
			break;
		}

		// 2. 侧向回探贴面（球体扫掠过滤微小棱线与凹陷）
		const float CurrentSupport = WallDragSurface::ComputeCapsuleSupportDistance(
			Params.CapsuleRadius, Params.CapsuleHalfHeight, CurrentNormal, Params.SurfaceClearance);
		FHitResult SideHit;
		bool bAcquiredSurface = ProbeSurfaceFromOrigin(ProbeOrigin, CurrentNormal, CurrentSupport, SideHit);

		// 3. 回探落空时尝试窗洞/小断口桥接
		if (!bAcquiredSurface && Params.MaxGapBridgeDistance > 0.0f)
		{
			const double BridgeIncrement = FMath::Clamp(static_cast<double>(Params.StepDistance) * 0.5, 15.0, 40.0);
			bool bBridged = false;
			bool bBlockedDuringBridge = false;

			for (double ExtraDist = BridgeIncrement; ExtraDist <= static_cast<double>(Params.MaxGapBridgeDistance) + UE_DOUBLE_KINDA_SMALL_NUMBER; ExtraDist += BridgeIncrement)
			{
				const double ClampedExtra = FMath::Min(ExtraDist, static_cast<double>(Params.MaxGapBridgeDistance));
				const FVector BridgeOrigin = ProbeOrigin + CurrentDir * ClampedExtra;

				FHitResult BridgeForwardHit;
				if (World->SweepSingleByObjectType(BridgeForwardHit, CurrentPoint, BridgeOrigin, FQuat::Identity, SurfaceObjects, ForwardSweepShape, QueryParams))
				{
					bBlockedDuringBridge = true;
					break;
				}

				FHitResult BridgeSideHit;
				if (ProbeSurfaceFromOrigin(BridgeOrigin, CurrentNormal, CurrentSupport, BridgeSideHit))
				{
					const FVector CandidateNormal = BridgeSideHit.ImpactNormal.GetSafeNormal();
					const ESurfaceDragType CandidateType = WallDragSurface::ClassifySurfaceNormal(CandidateNormal, Params.GroundMinNormalZ, Params.CeilingMaxNormalZ);
					if (CandidateType == OutResult.SurfaceType
						&& ComputeAngleDeg(CurrentNormal, CandidateNormal) <= static_cast<double>(Params.MaxConvexStepDegrees))
					{
						SideHit = BridgeSideHit;
						bAcquiredSurface = true;
						bBridged = true;
						break;
					}
				}

				if (ClampedExtra >= static_cast<double>(Params.MaxGapBridgeDistance) - UE_DOUBLE_KINDA_SMALL_NUMBER)
				{
					break;
				}
			}

			if (!bBridged)
			{
				if (bBlockedDuringBridge)
				{
					OutResult.bEndedAtObstacle = true;
				}
				else
				{
					OutResult.bEndedAtGap = true;
				}
				break;
			}
		}

		if (!bAcquiredSurface)
		{
			OutResult.bEndedAtGap = true;
			break;
		}

		const FVector NextNormal = SideHit.ImpactNormal.GetSafeNormal();
		const ESurfaceDragType NextType = WallDragSurface::ClassifySurfaceNormal(NextNormal, Params.GroundMinNormalZ, Params.CeilingMaxNormalZ);
		if (NextType == ESurfaceDragType::Ceiling)
		{
			OutResult.bEndedAtObstacle = true;
			break;
		}
		if (OutResult.SurfaceType == ESurfaceDragType::Wall
			&& NextType == ESurfaceDragType::Ground
			&& Params.bDetectGroundTransition)
		{
			OutResult.bEndedAtGroundTransition = true;
			OutResult.GroundTransitionPoint    = SideHit.ImpactPoint;
			OutResult.GroundTransitionNormal   = NextNormal;
			break;
		}
		if (NextType != OutResult.SurfaceType)
		{
			OutResult.bEndedAtGap = true;
			break;
		}

		const double NormalStepDeg = ComputeAngleDeg(CurrentNormal, NextNormal);
		if (NormalStepDeg > static_cast<double>(Params.MaxConvexStepDegrees))
		{
			OutResult.bEndedAtGap = true;
			break;
		}

		const float NextSupport = WallDragSurface::ComputeCapsuleSupportDistance(
			Params.CapsuleRadius, Params.CapsuleHalfHeight, NextNormal, Params.SurfaceClearance);
		const FVector NextPoint = SideHit.ImpactPoint + NextNormal * NextSupport;
		const double StepLength = FVector::Distance(CurrentPoint, NextPoint);
		if (StepLength <= 2.0)
		{
			break;
		}

		const FVector NextDir = WallDragSurface::ProjectDirectionOntoSurface(
			CurrentDir, NextNormal, FallbackSlideDirection, OutResult.SurfaceType, Params.MaxWallPitchDegrees);
		if (NextDir.IsNearlyZero())
		{
			break;
		}

		OutResult.SurfacePath.Add({NextPoint, NextNormal});
		Accumulated   += StepLength;
		CurrentPoint  = NextPoint;
		CurrentNormal = NextNormal;
		CurrentDir    = NextDir;
	}

	if (OutResult.SurfacePath.Num() >= 3 && Params.NormalSmoothIterations > 0 && Params.NormalSmoothWeight > 0.0f)
	{
		YanWallGrindPath::SmoothSurfaceNormals(OutResult.SurfacePath, Params.NormalSmoothIterations, Params.NormalSmoothWeight);
	}

	return OutResult.SurfacePath.Num() >= 2;
}

bool UMoverTargetingLibrary::OpenWallGrindWindow(UMoverComponent* MoverComp, float SearchRadius, float HalfAngleDegrees, float MinImpactSpeed,
	float WallProbeDistance, float PairSeparation, float StepDistance, float Deceleration, int32 MaxPoints, float GrindDelayMs,
	TSubclassOf<UGameplayEffect> StunEffect, TSubclassOf<UGameplayEffect> GrabbedEffect)
{
	return UWallGrindAuthorityComponent::OpenWindow(MoverComp,
		{SearchRadius, HalfAngleDegrees, MinImpactSpeed, WallProbeDistance, PairSeparation, StepDistance, Deceleration, MaxPoints, GrindDelayMs},
		StunEffect, GrabbedEffect);
}

void UMoverTargetingLibrary::CloseWallGrindWindow(UMoverComponent* MoverComp)
{
	UWallGrindAuthorityComponent::CloseWindow(MoverComp);
}

bool UMoverTargetingLibrary::HasLineOfSightToTarget(const AActor* OriginActor, const FVector ViewLocation, const AActor* TargetActor, const FVector TargetPoint)
{
	if (!YanMoverSecurity::IsFiniteVector(ViewLocation) || !YanMoverSecurity::IsFiniteVector(TargetPoint))
	{
		return false;
	}

	const UWorld* World = OriginActor ? OriginActor->GetWorld() : TargetActor ? TargetActor->GetWorld() : nullptr;
	if (!World)
	{
		return false;
	}

	FCollisionQueryParams OcclusionParams(SCENE_QUERY_STAT(MoverTargetLineOfSight), /*bTraceComplex=*/false);
	if (OriginActor)
	{
		OcclusionParams.AddIgnoredActor(OriginActor);
	}
	if (TargetActor)
	{
		OcclusionParams.AddIgnoredActor(TargetActor);
	}

	FHitResult OcclusionHit;
	if (!World->LineTraceSingleByChannel(OcclusionHit, ViewLocation, TargetPoint, ECC_Visibility, OcclusionParams))
	{
		return true;
	}

	// 若目标为 Pawn 且锚点/中心被半身掩体挡住，补测其视点位置，避免露头可见的角色被误拒，同时严防隔墙施力
	if (const APawn* TargetPawn = Cast<APawn>(TargetActor))
	{
		if (const FVector TargetEyeLocation = TargetPawn->GetPawnViewLocation();
		    YanMoverSecurity::IsFiniteVector(TargetEyeLocation)
		    && !TargetEyeLocation.Equals(TargetPoint, 1.0f)
		    && !World->LineTraceSingleByChannel(OcclusionHit, ViewLocation, TargetEyeLocation, ECC_Visibility, OcclusionParams))
		{
			return true;
		}
	}

	return false;
}
