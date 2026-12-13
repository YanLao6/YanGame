#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"

#include "Engine/NetSerialization.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragSurfaceTypes)

void FWallDragSurfacePoint::NetSerialize(FArchive& Ar)
{
	SerializePackedVector<10, 24>(Location, Ar);
	SerializePackedVector<100, 16>(SurfaceNormal, Ar);
	if (Ar.IsLoading())
	{
		SurfaceNormal = SurfaceNormal.GetSafeNormal();
		if (SurfaceNormal.IsNearlyZero())
		{
			SurfaceNormal = FVector::UpVector;
		}
	}
}

namespace WallDragSurface
{
	namespace
	{
		constexpr double AxisDegenerateThreshold = 1e-3;
	}

	ESurfaceDragType ClassifySurfaceNormal(const FVector& SurfaceNormal, const float GroundMinNormalZ, const float CeilingMaxNormalZ)
	{
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		if (UnitNormal.IsNearlyZero())
		{
			return ESurfaceDragType::Ceiling;
		}

		// Wall 区间为闭区间 [CeilingMaxNormalZ, GroundMinNormalZ]，留微小浮点容差避免 float/double 转换误越界
		constexpr double BoundaryEpsilon = 1e-5;
		const double NormalZ = UnitNormal.Z;
		if (NormalZ > static_cast<double>(GroundMinNormalZ) + BoundaryEpsilon)
		{
			return ESurfaceDragType::Ground;
		}
		if (NormalZ < static_cast<double>(CeilingMaxNormalZ) - BoundaryEpsilon)
		{
			return ESurfaceDragType::Ceiling;
		}
		return ESurfaceDragType::Wall;
	}

	float ComputeCapsuleSupportDistance(const float CapsuleRadius, const float CapsuleHalfHeight, const FVector& SurfaceNormal, const float Clearance)
	{
		const float SafeRadius = FMath::Max(0.0f, CapsuleRadius);
		const float SafeHalfHeight = FMath::Max(SafeRadius, CapsuleHalfHeight);
		const float SafeClearance = FMath::Max(0.0f, Clearance);
		const float CylinderHalfHeight = SafeHalfHeight - SafeRadius;

		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		const float AbsNormalZ = UnitNormal.IsNearlyZero() ? 0.0f : static_cast<float>(FMath::Abs(UnitNormal.Z));
		return SafeRadius + CylinderHalfHeight * AbsNormalZ + SafeClearance;
	}

	bool ComputeSurfaceFrame(const FVector& Tangent, const FVector& SurfaceNormal, FVector& OutTangent, FVector& OutNormal, FVector& OutBitangent)
	{
		OutTangent = Tangent.GetSafeNormal();
		if (OutTangent.IsNearlyZero())
		{
			OutTangent = FVector::ForwardVector;
			OutNormal = FVector::UpVector;
			OutBitangent = FVector::RightVector;
			return false;
		}

		// 将法线投影到垂直于切线的平面，保证 N ⊥ T 且与原法线同侧
		FVector ProjectedNormal = SurfaceNormal - FVector::DotProduct(SurfaceNormal, OutTangent) * OutTangent;
		if (ProjectedNormal.Size() <= AxisDegenerateThreshold)
		{
			const FVector ReferenceAxes[] = {FVector::UpVector, FVector::RightVector, FVector::ForwardVector};
			for (const FVector& ReferenceAxis : ReferenceAxes)
			{
				const FVector Candidate = ReferenceAxis - FVector::DotProduct(ReferenceAxis, OutTangent) * OutTangent;
				if (Candidate.Size() > AxisDegenerateThreshold)
				{
					ProjectedNormal = Candidate;
					break;
				}
			}
		}

		OutNormal = ProjectedNormal.GetSafeNormal();
		OutBitangent = FVector::CrossProduct(OutNormal, OutTangent).GetSafeNormal();
		return true;
	}

	FVector ProjectDirectionOntoSurface(const FVector& MoveDirection, const FVector& SurfaceNormal, const FVector& FallbackSlideDirection, const ESurfaceDragType SurfaceType, const float MaxWallPitchDegrees)
	{
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		if (UnitNormal.IsNearlyZero())
		{
			return FVector::ZeroVector;
		}

		auto ProjectCandidate = [&UnitNormal](const FVector& Candidate) -> FVector
		{
			if (Candidate.IsNearlyZero())
			{
				return FVector::ZeroVector;
			}
			const FVector Projected = Candidate - FVector::DotProduct(Candidate, UnitNormal) * UnitNormal;
			return Projected.GetSafeNormal();
		};

		FVector SlideDir = ProjectCandidate(MoveDirection);

		// 墙面正面直撞时，若沿墙水平切向分量极小，禁止把重力或微俯仰残留的 Z 漂移放大成垂直俯冲/爬墙，改用回退滑行方向。
		if (SurfaceType == ESurfaceDragType::Wall && !MoveDirection.IsNearlyZero())
		{
			const FVector HorizontalWallAxis = FVector::CrossProduct(FVector::UpVector, UnitNormal).GetSafeNormal();
			const FVector MoveHoriz = MoveDirection.GetSafeNormal2D();
			const bool bNearHeadOnWallHit = !HorizontalWallAxis.IsNearlyZero()
				&& (MoveHoriz.IsNearlyZero() || FMath::Abs(FVector::DotProduct(MoveHoriz, HorizontalWallAxis)) < 0.25);
			if (bNearHeadOnWallHit)
			{
				const FVector FallbackProjected = ProjectCandidate(FallbackSlideDirection);
				if (!FallbackProjected.IsNearlyZero())
				{
					SlideDir = FallbackProjected;
				}
				else if (!HorizontalWallAxis.IsNearlyZero())
				{
					SlideDir = HorizontalWallAxis;
				}
			}
		}

		if (SlideDir.IsNearlyZero())
		{
			SlideDir = ProjectCandidate(FallbackSlideDirection);
		}
		if (SlideDir.IsNearlyZero())
		{
			// 兜底：取表面水平切线（优先右侧），避免垂直正撞时无解
			const FVector HorizontalFallback = FVector::CrossProduct(FVector::UpVector, UnitNormal).GetSafeNormal();
			SlideDir = !HorizontalFallback.IsNearlyZero() ? HorizontalFallback : ProjectCandidate(FVector::ForwardVector);
		}

		if (SlideDir.IsNearlyZero())
		{
			return FVector::ZeroVector;
		}

		// 墙面模式下限制沿墙爬升/俯冲倾角，避免竖直墙面演变为纯垂直飞行
		if (SurfaceType == ESurfaceDragType::Wall)
		{
			const double MaxSinPitch = FMath::Sin(FMath::DegreesToRadians(FMath::Clamp(MaxWallPitchDegrees, 0.0f, 80.0f)));
			if (FMath::Abs(SlideDir.Z) > MaxSinPitch)
			{
				const FVector HorizontalTangent = FVector::CrossProduct(FVector::UpVector, UnitNormal).GetSafeNormal();
				if (!HorizontalTangent.IsNearlyZero())
				{
					const double HorizontalSign = FVector::DotProduct(SlideDir, HorizontalTangent) >= 0.0 ? 1.0 : -1.0;
					const FVector BaseHorizontal = HorizontalTangent * HorizontalSign;
					const FVector UpOnWall = (FVector::UpVector - FVector::DotProduct(FVector::UpVector, UnitNormal) * UnitNormal).GetSafeNormal();
					if (!UpOnWall.IsNearlyZero())
					{
						const double ClampedSin = FMath::Clamp(SlideDir.Z, -MaxSinPitch, MaxSinPitch);
						const double VerticalCoeff = ClampedSin / FMath::Max(FMath::Abs(UpOnWall.Z), 0.1);
						const double SafeVertical = FMath::Clamp(VerticalCoeff, -0.95, 0.95);
						const double HorizontalCoeff = FMath::Sqrt(FMath::Max(0.0, 1.0 - SafeVertical * SafeVertical));
						SlideDir = (BaseHorizontal * HorizontalCoeff + UpOnWall * SafeVertical).GetSafeNormal();
					}
				}
			}
		}

		return SlideDir;
	}
}
