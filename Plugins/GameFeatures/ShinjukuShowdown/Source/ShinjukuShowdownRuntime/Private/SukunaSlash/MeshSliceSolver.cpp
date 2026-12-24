#include "SukunaSlash/MeshSliceSolver.h"

#include "ConstrainedDelaunay2.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshTriangleAttribute.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "Engine/StaticMesh.h"
#include "MeshBoundaryLoops.h"
#include "MeshQueries.h"
#include "Operations/MeshConvexHull.h"
#include "Operations/MeshPlaneCut.h"
#include "Operations/PlanarHoleFiller.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Selections/MeshConnectedComponents.h"
#include "StaticMeshResources.h"

DEFINE_LOG_CATEGORY_STATIC(LogMeshSliceSolver, Log, All);

namespace
{
	using namespace UE::Geometry;

	constexpr double PlaneCutToleranceCm = 1e-3;
	constexpr double CoincidentMergeToleranceCm = 0.05;
	constexpr double StaticMeshWeldGridScale = 100.0; // 0.01 cm 精度焊合硬边共位置顶点

	// 2D 线段 (A->B) 是否与轴对齐矩形 [MinU, MaxU] x [MinV, MaxV] 相交（Liang-Barsky 裁剪）
	bool DoesSegmentIntersectRect2D(
		const FVector2d& A,
		const FVector2d& B,
		const double MinU,
		const double MaxU,
		const double MinV,
		const double MaxV)
	{
		const FVector2d D = B - A;
		double T0 = 0.0;
		double T1 = 1.0;

		auto ClipEdge = [&T0, &T1](const double P, const double Q) -> bool
		{
			if (FMath::Abs(P) < UE_DOUBLE_KINDA_SMALL_NUMBER)
			{
				return Q >= 0.0;
			}
			const double Ratio = Q / P;
			if (P < 0.0)
			{
				if (Ratio > T1)
				{
					return false;
				}
				if (Ratio > T0)
				{
					T0 = Ratio;
				}
			}
			else
			{
				if (Ratio < T0)
				{
					return false;
				}
				if (Ratio < T1)
				{
					T1 = Ratio;
				}
			}
			return true;
		};

		return ClipEdge(-D.X, A.X - MinU)
			&& ClipEdge(D.X, MaxU - A.X)
			&& ClipEdge(-D.Y, A.Y - MinV)
			&& ClipEdge(D.Y, MaxV - A.Y)
			&& (T0 <= T1);
	}

	// 计算三角形在 XY 水平面上的投影面积
	double ComputeTriangleXYArea(const FVector3d& A, const FVector3d& B, const FVector3d& C)
	{
		const double CrossZ = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
		return 0.5 * FMath::Abs(CrossZ);
	}

	// 统计子块在锚定高度带内的底部支撑面积及接触状态
	bool EvaluateAnchorSupport(
		const FDynamicMesh3& SubMesh,
		const double AnchorPlaneZ,
		const double AnchorHeightCm,
		const double ReferenceBaseAreaCm2,
		const double MinAnchorContactRatio)
	{
		const double AnchorThresholdZ = AnchorPlaneZ + AnchorHeightCm;
		double AnchoredAreaCm2 = 0.0;
		bool bHasVertexOnAnchor = false;

		for (const int32 TID : SubMesh.TriangleIndicesItr())
		{
			FVector3d V0, V1, V2;
			SubMesh.GetTriVertices(TID, V0, V1, V2);

			const bool bV0In = (V0.Z <= AnchorThresholdZ);
			const bool bV1In = (V1.Z <= AnchorThresholdZ);
			const bool bV2In = (V2.Z <= AnchorThresholdZ);
			if (bV0In || bV1In || bV2In)
			{
				bHasVertexOnAnchor = true;
			}

			// 三个顶点均落在锚定高度带内的底面三角形（且法线偏向下方或近似水平）贡献真实底面支撑面积
			if (bV0In && bV1In && bV2In)
			{
				AnchoredAreaCm2 += ComputeTriangleXYArea(V0, V1, V2);
			}
		}

		if (!bHasVertexOnAnchor)
		{
			return false;
		}

		const double SafeRefArea = FMath::Max(ReferenceBaseAreaCm2, 1.0);
		return (AnchoredAreaCm2 >= SafeRefArea * MinAnchorContactRatio);
	}

	// 计算子块沿切面法线方向的真实投影跨度，避免 45 度斜切薄板靠 AABB 绕过最小厚度阈值
	double ComputeProjectionSpanAlongAxis(const FDynamicMesh3& Mesh, const FVector3d& UnitAxis)
	{
		double MinProj = TNumericLimits<double>::Max();
		double MaxProj = TNumericLimits<double>::Lowest();
		for (const int32 VID : Mesh.VertexIndicesItr())
		{
			const double Proj = Mesh.GetVertex(VID).Dot(UnitAxis);
			MinProj = FMath::Min(MinProj, Proj);
			MaxProj = FMath::Max(MaxProj, Proj);
		}
		return (MaxProj > MinProj) ? (MaxProj - MinProj) : 0.0;
	}

	// 判断边界环主体位于切平面的哪一侧，从而确定封口外法线的正确朝向
	double DetermineLoopCapNormalSign(
		const FDynamicMesh3& Mesh,
		const FEdgeLoop& Loop,
		const FVector3d& PlaneOrigin,
		const FVector3d& PlaneNormal)
	{
		double SignedDistSum = 0.0;
		int32 SampleCount = 0;

		for (const int32 EID : Loop.Edges)
		{
			if (!Mesh.IsEdge(EID))
			{
				continue;
			}
			const FIndex2i EdgeTris = Mesh.GetEdgeT(EID);
			const int32 TID = (EdgeTris.A != FDynamicMesh3::InvalidID) ? EdgeTris.A : EdgeTris.B;
			if (TID == FDynamicMesh3::InvalidID || !Mesh.IsTriangle(TID))
			{
				continue;
			}

			const FIndex2i EdgeVerts = Mesh.GetEdgeV(EID);
			const FIndex3i TriVerts = Mesh.GetTriangle(TID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VID = TriVerts[Corner];
				if (VID != EdgeVerts.A && VID != EdgeVerts.B)
				{
					SignedDistSum += (Mesh.GetVertex(VID) - PlaneOrigin).Dot(PlaneNormal);
					++SampleCount;
					break;
				}
			}
		}

		// 若邻接主体在切面负侧（SignedDistSum <= 0），切口外法线应指向 +PlaneNormal；反之指向 -PlaneNormal
		if (SampleCount > 0 && SignedDistSum > 0.0)
		{
			return -1.0;
		}
		return 1.0;
	}

	// 对子块网格中同一平面上的开放切口边界环执行 Constrained Delaunay 平面封口并设置截面材质与 UV
	bool CapSubMeshCutLoops(
		FDynamicMesh3& SubMesh,
		const FVector3d& PlaneOrigin,
		const FVector3d& PlaneNormal,
		const int32 CapMaterialID,
		const double CapUVWorldDimensionCm)
	{
		FMeshBoundaryLoops BoundaryLoops(&SubMesh, /*bAutoCompute=*/true);
		if (BoundaryLoops.bAborted || BoundaryLoops.GetSpanCount() > 0)
		{
			return false;
		}
		if (BoundaryLoops.GetLoopCount() == 0)
		{
			return true;
		}

		TArray<TArray<int32>> PositiveSideLoops;
		TArray<TArray<int32>> NegativeSideLoops;
		for (const FEdgeLoop& Loop : BoundaryLoops.Loops)
		{
			if (Loop.GetVertexCount() < 3)
			{
				return false;
			}

			const double NormalSign = DetermineLoopCapNormalSign(SubMesh, Loop, PlaneOrigin, PlaneNormal);
			if (NormalSign > 0.0)
			{
				PositiveSideLoops.Add(Loop.Vertices);
			}
			else
			{
				NegativeSideLoops.Add(Loop.Vertices);
			}
		}

		const float UVScale = 1.0f / static_cast<float>(FMath::Max(CapUVWorldDimensionCm, 1.0));
		auto FillGroup = [&](const TArray<TArray<int32>>& Loops, const FVector3d& CapNormal) -> bool
		{
			if (Loops.IsEmpty())
			{
				return true;
			}

			FPlanarHoleFiller Filler(&SubMesh, &Loops, ConstrainedDelaunayTriangulate<double>, PlaneOrigin, CapNormal);
			const int32 NewGroupID = SubMesh.HasTriangleGroups() ? SubMesh.AllocateTriangleGroup() : -1;
			const bool bFilled = Filler.Fill(NewGroupID);

			if (!Filler.NewTriangles.IsEmpty() && SubMesh.HasAttributes())
			{
				FDynamicMeshEditor Editor(&SubMesh);
				Editor.SetTriangleNormals(Filler.NewTriangles, static_cast<FVector3f>(CapNormal));

				const FFrame3d ProjectionFrame(PlaneOrigin, CapNormal);
				const int32 NumUVLayers = SubMesh.Attributes()->NumUVLayers();
				for (int32 UVLayerIdx = 0; UVLayerIdx < NumUVLayers; ++UVLayerIdx)
				{
					Editor.SetTriangleUVsFromProjection(Filler.NewTriangles, ProjectionFrame, UVScale, FVector2f::Zero(), true, UVLayerIdx);
				}

				if (CapMaterialID >= 0 && SubMesh.Attributes()->HasMaterialID())
				{
					FDynamicMeshMaterialAttribute* MatAttr = SubMesh.Attributes()->GetMaterialID();
					for (const int32 NewTID : Filler.NewTriangles)
					{
						MatAttr->SetValue(NewTID, CapMaterialID);
					}
				}
			}

			return bFilled;
		};

		const bool bPosOk = FillGroup(PositiveSideLoops, PlaneNormal);
		const bool bNegOk = FillGroup(NegativeSideLoops, -PlaneNormal);
		return bPosOk && bNegOk;
	}
}

void FMeshSliceSolver::BuildBoxMesh(const FVector& HalfExtents, const int32 MaterialID, UE::Geometry::FDynamicMesh3& OutMesh)
{
	using namespace UE::Geometry;

	OutMesh.Clear();
	OutMesh.EnableTriangleGroups();
	OutMesh.EnableAttributes();
	OutMesh.Attributes()->EnableMaterialID();

	const double HX = FMath::Max(static_cast<double>(HalfExtents.X), 1.0);
	const double HY = FMath::Max(static_cast<double>(HalfExtents.Y), 1.0);
	const double HZ = FMath::Max(static_cast<double>(HalfExtents.Z), 1.0);

	// 8 个共享拓扑顶点，保证严格封闭流形（IsClosed() == true）
	const int32 V0 = OutMesh.AppendVertex(FVector3d(-HX, -HY, -HZ));
	const int32 V1 = OutMesh.AppendVertex(FVector3d( HX, -HY, -HZ));
	const int32 V2 = OutMesh.AppendVertex(FVector3d( HX,  HY, -HZ));
	const int32 V3 = OutMesh.AppendVertex(FVector3d(-HX,  HY, -HZ));
	const int32 V4 = OutMesh.AppendVertex(FVector3d(-HX, -HY,  HZ));
	const int32 V5 = OutMesh.AppendVertex(FVector3d( HX, -HY,  HZ));
	const int32 V6 = OutMesh.AppendVertex(FVector3d( HX,  HY,  HZ));
	const int32 V7 = OutMesh.AppendVertex(FVector3d(-HX,  HY,  HZ));

	FDynamicMeshNormalOverlay* Normals = OutMesh.Attributes()->PrimaryNormals();
	FDynamicMeshUVOverlay* UVs = OutMesh.Attributes()->PrimaryUV();
	FDynamicMeshMaterialAttribute* MatAttr = OutMesh.Attributes()->GetMaterialID();

	const float UVScale = 1.0f / 200.0f;
	auto AppendQuadFace = [&](const int32 A, const int32 B, const int32 C, const int32 D, const FVector3f& Normal, const float UWidth, const float VHeight)
	{
		const int32 GroupID = OutMesh.AllocateTriangleGroup();
		const int32 T0 = OutMesh.AppendTriangle(A, B, C, GroupID);
		const int32 T1 = OutMesh.AppendTriangle(A, C, D, GroupID);

		const int32 N0 = Normals->AppendElement(Normal);
		const int32 N1 = Normals->AppendElement(Normal);
		const int32 N2 = Normals->AppendElement(Normal);
		const int32 N3 = Normals->AppendElement(Normal);
		Normals->SetTriangle(T0, FIndex3i(N0, N1, N2));
		Normals->SetTriangle(T1, FIndex3i(N0, N2, N3));

		const int32 UV0 = UVs->AppendElement(FVector2f(0.0f, 0.0f));
		const int32 UV1 = UVs->AppendElement(FVector2f(UWidth * UVScale, 0.0f));
		const int32 UV2 = UVs->AppendElement(FVector2f(UWidth * UVScale, VHeight * UVScale));
		const int32 UV3 = UVs->AppendElement(FVector2f(0.0f, VHeight * UVScale));
		UVs->SetTriangle(T0, FIndex3i(UV0, UV1, UV2));
		UVs->SetTriangle(T1, FIndex3i(UV0, UV2, UV3));

		MatAttr->SetValue(T0, MaterialID);
		MatAttr->SetValue(T1, MaterialID);
	};

	const float FullX = static_cast<float>(HX * 2.0);
	const float FullY = static_cast<float>(HY * 2.0);
	const float FullZ = static_cast<float>(HZ * 2.0);

	// 遵循 UE 左手系外法线绕序（确保 GetVolumeArea 返回正体积且法线朝外）
	AppendQuadFace(V0, V1, V2, V3, FVector3f( 0.0f,  0.0f, -1.0f), FullX, FullY); // -Z 底面
	AppendQuadFace(V4, V7, V6, V5, FVector3f( 0.0f,  0.0f,  1.0f), FullX, FullY); // +Z 顶面
	AppendQuadFace(V1, V5, V6, V2, FVector3f( 1.0f,  0.0f,  0.0f), FullY, FullZ); // +X 前面
	AppendQuadFace(V0, V3, V7, V4, FVector3f(-1.0f,  0.0f,  0.0f), FullY, FullZ); // -X 背面
	AppendQuadFace(V2, V6, V7, V3, FVector3f( 0.0f,  1.0f,  0.0f), FullX, FullZ); // +Y 右面
	AppendQuadFace(V0, V4, V5, V1, FVector3f( 0.0f, -1.0f,  0.0f), FullX, FullZ); // -Y 左面
}

bool FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(const UStaticMesh& StaticMesh, UE::Geometry::FDynamicMesh3& OutMesh)
{
	using namespace UE::Geometry;

	OutMesh.Clear();

	if (!StaticMesh.bAllowCPUAccess)
	{
		UE_LOGF(LogMeshSliceSolver, Warning,
			"FMeshSliceSolver::BuildDynamicMeshFromStaticMesh rejected asset without CPU access. StaticMesh=%ls",
			*StaticMesh.GetName());
		return false;
	}

	const FStaticMeshRenderData* RenderData = StaticMesh.GetRenderData();
	if (RenderData == nullptr || RenderData->LODResources.Num() == 0)
	{
		UE_LOGF(LogMeshSliceSolver, Warning,
			"FMeshSliceSolver::BuildDynamicMeshFromStaticMesh missing LODResources. StaticMesh=%ls",
			*StaticMesh.GetName());
		return false;
	}

	const FStaticMeshLODResources& LOD0 = RenderData->LODResources[0];
	const FPositionVertexBuffer& PosBuffer = LOD0.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& VertBuffer = LOD0.VertexBuffers.StaticMeshVertexBuffer;
	const int32 NumRenderVerts = static_cast<int32>(PosBuffer.GetNumVertices());
	if (NumRenderVerts < 3 || LOD0.Sections.IsEmpty())
	{
		return false;
	}

	OutMesh.EnableTriangleGroups();
	OutMesh.EnableAttributes();
	OutMesh.Attributes()->EnableMaterialID();

	FDynamicMeshNormalOverlay* Normals = OutMesh.Attributes()->PrimaryNormals();
	FDynamicMeshUVOverlay* UVs = OutMesh.Attributes()->PrimaryUV();
	FDynamicMeshMaterialAttribute* MatAttr = OutMesh.Attributes()->GetMaterialID();

	// 按 0.01 cm 精度焊合硬边/UV 接缝处的共位置顶点，使静态网格还原为拓扑连通流形
	TMap<FIntVector, int32> QuantizedPosToVID;
	QuantizedPosToVID.Reserve(NumRenderVerts);

	TArray<int32> RenderVertToMeshVID;
	TArray<int32> RenderVertToNormalElem;
	TArray<int32> RenderVertToUVElem;
	RenderVertToMeshVID.SetNumUninitialized(NumRenderVerts);
	RenderVertToNormalElem.SetNumUninitialized(NumRenderVerts);
	RenderVertToUVElem.SetNumUninitialized(NumRenderVerts);

	const bool bHasUVs = (VertBuffer.GetNumTexCoords() > 0);
	for (int32 VIdx = 0; VIdx < NumRenderVerts; ++VIdx)
	{
		const FVector3f RawPos = PosBuffer.VertexPosition(VIdx);
		const FIntVector Key(
			FMath::RoundToInt(static_cast<double>(RawPos.X) * StaticMeshWeldGridScale),
			FMath::RoundToInt(static_cast<double>(RawPos.Y) * StaticMeshWeldGridScale),
			FMath::RoundToInt(static_cast<double>(RawPos.Z) * StaticMeshWeldGridScale));

		int32* ExistingVID = QuantizedPosToVID.Find(Key);
		int32 MeshVID = FDynamicMesh3::InvalidID;
		if (ExistingVID != nullptr)
		{
			MeshVID = *ExistingVID;
		}
		else
		{
			MeshVID = OutMesh.AppendVertex(FVector3d(RawPos.X, RawPos.Y, RawPos.Z));
			QuantizedPosToVID.Add(Key, MeshVID);
		}

		RenderVertToMeshVID[VIdx] = MeshVID;
		RenderVertToNormalElem[VIdx] = Normals->AppendElement(VertBuffer.VertexTangentZ(VIdx));
		const FVector2f UV = bHasUVs ? VertBuffer.GetVertexUV(VIdx, 0) : FVector2f::Zero();
		RenderVertToUVElem[VIdx] = UVs->AppendElement(UV);
	}

	const FIndexArrayView Indices = LOD0.IndexBuffer.GetArrayView();
	int32 SkippedNonManifoldTriangles = 0;

	for (const FStaticMeshSection& Section : LOD0.Sections)
	{
		const int32 GroupID = OutMesh.AllocateTriangleGroup();
		const uint32 FirstIdx = Section.FirstIndex;
		const uint32 EndIdx = FirstIdx + Section.NumTriangles * 3;
		if (EndIdx > static_cast<uint32>(Indices.Num()))
		{
			continue;
		}

		for (uint32 Idx = FirstIdx; Idx + 2 < EndIdx; Idx += 3)
		{
			const int32 R0 = static_cast<int32>(Indices[Idx]);
			const int32 R1 = static_cast<int32>(Indices[Idx + 1]);
			const int32 R2 = static_cast<int32>(Indices[Idx + 2]);
			if (R0 >= NumRenderVerts || R1 >= NumRenderVerts || R2 >= NumRenderVerts)
			{
				continue;
			}

			const int32 V0 = RenderVertToMeshVID[R0];
			const int32 V1 = RenderVertToMeshVID[R1];
			const int32 V2 = RenderVertToMeshVID[R2];
			if (V0 == V1 || V1 == V2 || V2 == V0)
			{
				continue;
			}

			const int32 NewTID = OutMesh.AppendTriangle(V0, V1, V2, GroupID);
			if (NewTID < 0)
			{
				++SkippedNonManifoldTriangles;
				continue;
			}

			Normals->SetTriangle(NewTID, FIndex3i(RenderVertToNormalElem[R0], RenderVertToNormalElem[R1], RenderVertToNormalElem[R2]));
			UVs->SetTriangle(NewTID, FIndex3i(RenderVertToUVElem[R0], RenderVertToUVElem[R1], RenderVertToUVElem[R2]));
			MatAttr->SetValue(NewTID, Section.MaterialIndex);
		}
	}

	if (OutMesh.TriangleCount() == 0)
	{
		return false;
	}

	if (!OutMesh.IsClosed())
	{
		FMergeCoincidentMeshEdges Merger(&OutMesh);
		Merger.MergeVertexTolerance = CoincidentMergeToleranceCm;
		Merger.MergeSearchTolerance = CoincidentMergeToleranceCm * 2.0;
		Merger.Apply();
	}

	if (SkippedNonManifoldTriangles > 0)
	{
		UE_LOGF(LogMeshSliceSolver, Verbose,
			"FMeshSliceSolver::BuildDynamicMeshFromStaticMesh skipped %d non-manifold triangles on %ls (Closed=%d).",
			SkippedNonManifoldTriangles, *StaticMesh.GetName(), OutMesh.IsClosed() ? 1 : 0);
	}

	return true;
}

bool FMeshSliceSolver::TransformWorldSlashToLocalRequest(
	const FWorldBoundedSlash& WorldSlash,
	const FTransform& PieceWorldTransform,
	FBoundedSliceRequest& OutLocalRequest)
{
	const FVector WorldNormal = WorldSlash.PlaneNormal.GetSafeNormal();
	FVector WorldForward = WorldSlash.CutForward.GetSafeNormal();
	if (WorldNormal.IsNearlyZero() || WorldForward.IsNearlyZero())
	{
		return false;
	}

	// 将前向方向正交投影到切平面内
	WorldForward = (WorldForward - WorldNormal * FVector::DotProduct(WorldForward, WorldNormal)).GetSafeNormal();
	if (WorldForward.IsNearlyZero())
	{
		return false;
	}

	const FVector WorldRight = FVector::CrossProduct(WorldNormal, WorldForward).GetSafeNormal();

	const FVector LocalOrigin = PieceWorldTransform.InverseTransformPosition(WorldSlash.CutOrigin);
	// 平面法线在非均匀缩放下需要按逆转置变换，使用切向量叉积还原精确局部平面法线
	const FVector LocalForwardRaw = PieceWorldTransform.InverseTransformVector(WorldForward);
	const FVector LocalRightRaw = PieceWorldTransform.InverseTransformVector(WorldRight);
	const double ForwardScale = LocalForwardRaw.Size();
	const double RightScale = LocalRightRaw.Size();
	if (ForwardScale < UE_KINDA_SMALL_NUMBER || RightScale < UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}

	const FVector LocalForward = LocalForwardRaw / ForwardScale;
	const FVector LocalRight = LocalRightRaw / RightScale;
	const FVector LocalNormal = FVector::CrossProduct(LocalForward, LocalRight).GetSafeNormal();
	if (LocalNormal.IsNearlyZero())
	{
		return false;
	}

	// 保持局部法线与世界法线变换方向同向
	const FVector CheckLocalNormal = PieceWorldTransform.InverseTransformVectorNoScale(WorldNormal).GetSafeNormal();
	const FVector FinalLocalNormal = (FVector::DotProduct(LocalNormal, CheckLocalNormal) < 0.0) ? -LocalNormal : LocalNormal;

	OutLocalRequest.LocalPlaneOrigin = LocalOrigin;
	OutLocalRequest.LocalPlaneNormal = FinalLocalNormal;
	OutLocalRequest.LocalCutForward = LocalForward;
	OutLocalRequest.HalfWidthCm = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.HalfWidthCm * RightScale), 1, static_cast<int32>(MAX_uint16)));
	OutLocalRequest.DepthCm = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.DepthCm * ForwardScale), 1, static_cast<int32>(MAX_uint16)));
	OutLocalRequest.ShearSlideSpeed = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.ShearSlideSpeed), 0, static_cast<int32>(MAX_uint16)));
	OutLocalRequest.SeparationSpeed = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.SeparationSpeed), 0, static_cast<int32>(MAX_uint16)));

	OutLocalRequest.QuantizeInPlace();
	return OutLocalRequest.IsValid();
}

void FMeshSliceSolver::ComputeMeshMetrics(const UE::Geometry::FDynamicMesh3& Mesh, double& OutVolumeCm3, FVector& OutBoundsMin, FVector& OutBoundsMax)
{
	using namespace UE::Geometry;

	const FAxisAlignedBox3d Bounds = Mesh.GetBounds(/*bParallel=*/false);
	if (Bounds.IsEmpty())
	{
		OutVolumeCm3 = 0.0;
		OutBoundsMin = FVector::ZeroVector;
		OutBoundsMax = FVector::ZeroVector;
		return;
	}

	OutBoundsMin = FVector(Bounds.Min.X, Bounds.Min.Y, Bounds.Min.Z);
	OutBoundsMax = FVector(Bounds.Max.X, Bounds.Max.Y, Bounds.Max.Z);

	const FVector2d VolumeArea = TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh);
	OutVolumeCm3 = FMath::Abs(VolumeArea.X);
}

bool FMeshSliceSolver::BuildConvexCollisionForMesh(
	const UE::Geometry::FDynamicMesh3& Mesh,
	const int32 TargetFaceCount,
	const double MinDimensionCm,
	FKAggregateGeom& OutAggGeom)
{
	using namespace UE::Geometry;

	OutAggGeom.EmptyElements();
	if (Mesh.VertexCount() < 4 || Mesh.TriangleCount() < 4)
	{
		return false;
	}

	FMeshConvexHull HullBuilder(&Mesh);
	HullBuilder.bPostSimplify = (TargetFaceCount > 0);
	HullBuilder.SimplifyOptions.MaxTargetFaceCount = TargetFaceCount;
	HullBuilder.MinDimension = FMath::Max(MinDimensionCm, 1.0);

	FKConvexElem ConvexElem;
	if (HullBuilder.Compute() && HullBuilder.ConvexHull.VertexCount() >= 4)
	{
		ConvexElem.VertexData.Reserve(HullBuilder.ConvexHull.VertexCount());
		for (const int32 VID : HullBuilder.ConvexHull.VertexIndicesItr())
		{
			const FVector3d Pos = HullBuilder.ConvexHull.GetVertex(VID);
			ConvexElem.VertexData.Add(FVector(Pos.X, Pos.Y, Pos.Z));
		}
	}
	else
	{
		// 退化几何兜底：以局部包围盒 8 个角点构建有效凸包，确保 Interactive 大块永不缺失物理形体
		const FAxisAlignedBox3d Bounds = Mesh.GetBounds(false);
		if (Bounds.IsEmpty())
		{
			return false;
		}
		const FVector3d HalfMin = FVector3d(FMath::Max(MinDimensionCm * 0.5, 0.5));
		const FVector3d Center = Bounds.Center();
		const FVector3d HalfExtents = FVector3d(
			FMath::Max(Bounds.Extents().X, HalfMin.X),
			FMath::Max(Bounds.Extents().Y, HalfMin.Y),
			FMath::Max(Bounds.Extents().Z, HalfMin.Z));

		ConvexElem.VertexData.Reserve(8);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector3d CornerPos(
				Center.X + ((Corner & 1) ? HalfExtents.X : -HalfExtents.X),
				Center.Y + ((Corner & 2) ? HalfExtents.Y : -HalfExtents.Y),
				Center.Z + ((Corner & 4) ? HalfExtents.Z : -HalfExtents.Z));
			ConvexElem.VertexData.Add(FVector(CornerPos.X, CornerPos.Y, CornerPos.Z));
		}
	}

	ConvexElem.UpdateElemBox();
	OutAggGeom.ConvexElems.Add(MoveTemp(ConvexElem));
	return true;
}

bool FMeshSliceSolver::ExecuteBoundedSlice(
	const UE::Geometry::FDynamicMesh3& SourceMesh,
	const int32 SourceGeneration,
	const bool bSourceIsAnchored,
	const double AnchorPlaneZ,
	const double ReferenceBaseAreaCm2,
	const FBoundedSliceRequest& Request,
	const FMeshSliceSolverConfig& Config,
	TArray<FSlicedPieceResult>& OutResults)
{
	using namespace UE::Geometry;

	OutResults.Reset();
	if (SourceMesh.TriangleCount() < 4 || !Request.IsValid())
	{
		return false;
	}

	// 1. 构造有界刀面的正交局部标架（严格基于量化请求值）
	const FVector3d PlaneOrigin(Request.LocalPlaneOrigin.X, Request.LocalPlaneOrigin.Y, Request.LocalPlaneOrigin.Z);
	FVector3d PlaneNormal(Request.LocalPlaneNormal.X, Request.LocalPlaneNormal.Y, Request.LocalPlaneNormal.Z);
	if (!PlaneNormal.Normalize())
	{
		return false;
	}

	FVector3d CutForward(Request.LocalCutForward.X, Request.LocalCutForward.Y, Request.LocalCutForward.Z);
	CutForward -= PlaneNormal * CutForward.Dot(PlaneNormal);
	if (!CutForward.Normalize())
	{
		return false;
	}

	FVector3d CutRight = PlaneNormal.Cross(CutForward);
	if (!CutRight.Normalize())
	{
		return false;
	}

	const double Tol = FMath::Max(Config.EdgeBoundsToleranceCm, 0.5);
	const double BackTol = FMath::Max(Config.EntryBackToleranceCm, Tol);
	const double MinU = -static_cast<double>(Request.HalfWidthCm) - Tol;
	const double MaxU = static_cast<double>(Request.HalfWidthCm) + Tol;
	const double MinV = -BackTol;
	const double MaxV = static_cast<double>(Request.DepthCm) + Tol;

	// 2. 在副本上执行有界平面切割，绝不修改 SourceMesh
	FDynamicMesh3 WorkingMesh = SourceMesh;
	if (!WorkingMesh.HasTriangleGroups())
	{
		WorkingMesh.EnableTriangleGroups();
	}
	if (!WorkingMesh.HasAttributes())
	{
		WorkingMesh.EnableAttributes();
	}
	if (!WorkingMesh.Attributes()->HasMaterialID())
	{
		WorkingMesh.Attributes()->EnableMaterialID();
	}

	const FName TempSideAttribName(TEXT("SukunaSliceTempSide"));
	TDynamicMeshScalarTriangleAttribute<int32>* SideAttrib = new TDynamicMeshScalarTriangleAttribute<int32>(&WorkingMesh);
	SideAttrib->Initialize(0);
	WorkingMesh.Attributes()->AttachAttribute(TempSideAttribName, SideAttrib);

	FMeshPlaneCut PlaneCut(&WorkingMesh, PlaneOrigin, PlaneNormal);
	PlaneCut.PlaneTolerance = PlaneCutToleranceCm;
	PlaneCut.bCollapseDegenerateEdgesOnCut = true;
	PlaneCut.UVScaleFactor = 1.0f / static_cast<float>(FMath::Max(Config.CapUVWorldDimensionCm, 1.0));

	PlaneCut.EdgeFilterFunc = [&WorkingMesh, PlaneOrigin, PlaneNormal, CutRight, CutForward, MinU, MaxU, MinV, MaxV](const int32 EID) -> bool
	{
		if (!WorkingMesh.IsEdge(EID))
		{
			return false;
		}
		FVector3d A, B;
		WorkingMesh.GetEdgeV(EID, A, B);

		const double DistA = (A - PlaneOrigin).Dot(PlaneNormal);
		const double DistB = (B - PlaneOrigin).Dot(PlaneNormal);
		const bool bAOnPlane = (FMath::Abs(DistA) < PlaneCutToleranceCm);
		const bool bBOnPlane = (FMath::Abs(DistB) < PlaneCutToleranceCm);

		if (bAOnPlane && bBOnPlane)
		{
			const FVector3d RelA = A - PlaneOrigin;
			const FVector3d RelB = B - PlaneOrigin;
			const FVector2d UV_A(RelA.Dot(CutRight), RelA.Dot(CutForward));
			const FVector2d UV_B(RelB.Dot(CutRight), RelB.Dot(CutForward));
			return DoesSegmentIntersectRect2D(UV_A, UV_B, MinU, MaxU, MinV, MaxV);
		}

		if (bAOnPlane || bBOnPlane)
		{
			const FVector3d& P = bAOnPlane ? A : B;
			const FVector3d Rel = P - PlaneOrigin;
			const double U = Rel.Dot(CutRight);
			const double V = Rel.Dot(CutForward);
			return (U >= MinU && U <= MaxU && V >= MinV && V <= MaxV);
		}

		if (DistA * DistB > 0.0)
		{
			return false;
		}

		const double Alpha = DistA / (DistA - DistB);
		const FVector3d HitPos = A + (B - A) * Alpha;
		const FVector3d RelHit = HitPos - PlaneOrigin;
		const double U = RelHit.Dot(CutRight);
		const double V = RelHit.Dot(CutForward);
		return (U >= MinU && U <= MaxU && V >= MinV && V <= MaxV);
	};

	const bool bCutOpOk = PlaneCut.CutWithoutDelete(
		/*bSplitVerticesAtPlane=*/true,
		/*OffsetSeparatedPortion=*/0.0f,
		SideAttrib,
		/*NewLabelStartID=*/1,
		/*bAddBoundariesFirstHalf=*/false,
		/*bAddBoundariesSecondHalf=*/false);

	WorkingMesh.Attributes()->RemoveAttribute(TempSideAttribName);

	if (!bCutOpOk)
	{
		return false;
	}

	// 3. 连通分量检测：若未能把网格分离为至少 2 个独立拓扑岛，则未切穿、完全无效
	FMeshConnectedComponents Components(&WorkingMesh);
	Components.FindConnectedTriangles();
	const int32 NumComponents = Components.Num();
	if (NumComponents < 2)
	{
		return false;
	}

	// 4. 按连通分量完整拆分（自动保留法线、UV、材质 ID Overlay）
	TArray<int32> TriToComp;
	TriToComp.Init(INDEX_NONE, WorkingMesh.MaxTriangleID());
	for (int32 CompIdx = 0; CompIdx < NumComponents; ++CompIdx)
	{
		for (const int32 TID : Components.GetComponent(CompIdx).Indices)
		{
			if (TriToComp.IsValidIndex(TID))
			{
				TriToComp[TID] = CompIdx;
			}
		}
	}

	TArray<TUniquePtr<FDynamicMesh3>> SplitMeshes;
	FDynamicMeshEditor::SplitMesh(
		&WorkingMesh,
		SplitMeshes,
		/*bDeleteFromSource=*/false,
		[&TriToComp](const int32 TID)
		{
			return TriToComp.IsValidIndex(TID) ? TriToComp[TID] : INDEX_NONE;
		});

	if (SplitMeshes.Num() < 2)
	{
		return false;
	}

	// 5. 对每个独立子块执行：未切穿半裂口自动焊合 -> 平面封口 -> 体积/厚度分级 -> 地基锚定判定
	TArray<FSlicedPieceResult> CandidateResults;
	CandidateResults.Reserve(SplitMeshes.Num());

	const int32 NextGeneration = SourceGeneration + 1;
	bool bHasAnyUnanchored = false;

	for (TUniquePtr<FDynamicMesh3>& SubMeshPtr : SplitMeshes)
	{
		if (!SubMeshPtr.IsValid() || SubMeshPtr->TriangleCount() < 3)
		{
			continue;
		}

		FDynamicMesh3& SubMesh = *SubMeshPtr;

		// 焊合当前独立块内部被刀面顺带划进一半的重合开放裂口，保留真正切离的开放平面环
		FMergeCoincidentMeshEdges Merger(&SubMesh);
		Merger.MergeVertexTolerance = CoincidentMergeToleranceCm;
		Merger.MergeSearchTolerance = CoincidentMergeToleranceCm * 2.0;
		Merger.Apply();

		// 平面三角化封口并赋截面材质与 UV
		if (!CapSubMeshCutLoops(SubMesh, PlaneOrigin, PlaneNormal, Config.CapMaterialID, Config.CapUVWorldDimensionCm))
		{
			UE_LOGF(LogMeshSliceSolver, Verbose, "FMeshSliceSolver::ExecuteBoundedSlice failed to cap boundary loops on a sub-mesh.");
			continue;
		}

		// 若封口后仍存在未闭合非流形破口，则丢弃该异常子块
		if (!SubMesh.IsClosed())
		{
			UE_LOGF(LogMeshSliceSolver, Verbose, "FMeshSliceSolver::ExecuteBoundedSlice discarded non-watertight sub-mesh.");
			continue;
		}

		double VolumeCm3 = 0.0;
		FVector BoundsMin = FVector::ZeroVector;
		FVector BoundsMax = FVector::ZeroVector;
		ComputeMeshMetrics(SubMesh, VolumeCm3, BoundsMin, BoundsMax);

		// 过滤极小数值退化薄片
		if (VolumeCm3 < Config.DegenerateVolumeCm3)
		{
			continue;
		}

		const FVector BoundsExtent = BoundsMax - BoundsMin;
		const double PlaneNormalSpan = ComputeProjectionSpanAlongAxis(SubMesh, PlaneNormal);
		const double MinThickness = FMath::Min(static_cast<double>(BoundsExtent.GetMin()), PlaneNormalSpan);

		const bool bMeetsInteractiveSize =
			(VolumeCm3 >= Config.MinInteractiveVolumeCm3)
			&& (MinThickness >= Config.MinInteractiveThicknessCm)
			&& (NextGeneration < Config.MaxSliceGeneration);

		const bool bPieceAnchored = bSourceIsAnchored
			&& EvaluateAnchorSupport(SubMesh, AnchorPlaneZ, Config.AnchorHeightCm, ReferenceBaseAreaCm2, Config.MinAnchorContactRatio);

		if (!bPieceAnchored)
		{
			bHasAnyUnanchored = true;
		}

		FSlicedPieceResult& Result = CandidateResults.Emplace_GetRef();
		Result.Mesh = MoveTemp(SubMesh);
		Result.VolumeCm3 = VolumeCm3;
		Result.LocalBoundsMin = BoundsMin;
		Result.LocalBoundsMax = BoundsMax;
		Result.LocalBoundsExtent = BoundsExtent;
		Result.LocalCenter = (BoundsMin + BoundsMax) * 0.5;
		Result.Grade = bMeetsInteractiveSize ? ESlicePieceGrade::Interactive : ESlicePieceGrade::Debris;
		Result.bIsAnchored = bPieceAnchored;
		Result.Generation = NextGeneration;
	}

	// 6. 严格“不能被切除出去就完全无效”终审
	if (CandidateResults.Num() < 2)
	{
		return false;
	}

	if (bSourceIsAnchored && Config.bRequireUnanchoredPieceFromAnchoredSource && !bHasAnyUnanchored)
	{
		UE_LOGF(LogMeshSliceSolver, Verbose,
			"FMeshSliceSolver::ExecuteBoundedSlice rejected cut: all %d pieces remain anchored to ground.",
			CandidateResults.Num());
		return false;
	}

	// 7. 确定性排序（量化质心 + 体积字典序），确保服务端与所有客户端分配一致的 ChildPieceId
	CandidateResults.Sort([](const FSlicedPieceResult& A, const FSlicedPieceResult& B)
	{
		const int64 AX = FMath::RoundToInt64(A.LocalCenter.X * 10.0);
		const int64 BX = FMath::RoundToInt64(B.LocalCenter.X * 10.0);
		if (AX != BX)
		{
			return AX < BX;
		}
		const int64 AY = FMath::RoundToInt64(A.LocalCenter.Y * 10.0);
		const int64 BY = FMath::RoundToInt64(B.LocalCenter.Y * 10.0);
		if (AY != BY)
		{
			return AY < BY;
		}
		const int64 AZ = FMath::RoundToInt64(A.LocalCenter.Z * 10.0);
		const int64 BZ = FMath::RoundToInt64(B.LocalCenter.Z * 10.0);
		if (AZ != BZ)
		{
			return AZ < BZ;
		}
		return A.VolumeCm3 > B.VolumeCm3;
	});

	// 8. 仅为 Interactive 级大块构建 Chaos 简化凸包；Debris 小块跳过以节省 CPU 并保持无碰撞语义
	for (FSlicedPieceResult& Piece : CandidateResults)
	{
		if (Piece.Grade == ESlicePieceGrade::Interactive)
		{
			if (!BuildConvexCollisionForMesh(Piece.Mesh, Config.ConvexHullTargetFaceCount, Config.ConvexHullMinDimensionCm, Piece.ConvexCollision))
			{
				Piece.Grade = ESlicePieceGrade::Debris;
			}
		}
	}

	OutResults = MoveTemp(CandidateResults);
	return true;
}
