#include "ChaosPipeline/StaticMeshManifoldAnalyzer.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Rendering/PositionVertexBuffer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshResources.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StaticMeshManifoldAnalyzer)

namespace ManifoldAnalyzerInternal
{
	struct FQuantizedPositionKey
	{
		int64 X = 0;
		int64 Y = 0;
		int64 Z = 0;

		bool operator==(const FQuantizedPositionKey& Other) const
		{
			return X == Other.X && Y == Other.Y && Z == Other.Z;
		}
	};

	uint32 GetTypeHash(const FQuantizedPositionKey& Key)
	{
		return HashCombineFast(HashCombineFast(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y)), ::GetTypeHash(Key.Z));
	}

	struct FUndirectedEdgeKey
	{
		int32 MinV = 0;
		int32 MaxV = 0;

		FUndirectedEdgeKey() = default;
		FUndirectedEdgeKey(int32 A, int32 B)
			: MinV(FMath::Min(A, B))
			, MaxV(FMath::Max(A, B))
		{
		}

		bool operator==(const FUndirectedEdgeKey& Other) const
		{
			return MinV == Other.MinV && MaxV == Other.MaxV;
		}
	};

	uint32 GetTypeHash(const FUndirectedEdgeKey& Key)
	{
		return HashCombineFast(::GetTypeHash(Key.MinV), ::GetTypeHash(Key.MaxV));
	}

	struct FSortedTriKey
	{
		int32 V0 = 0;
		int32 V1 = 0;
		int32 V2 = 0;

		FSortedTriKey(int32 A, int32 B, int32 C)
		{
			int32 Arr[3] = { A, B, C };
			if (Arr[0] > Arr[1]) { Swap(Arr[0], Arr[1]); }
			if (Arr[1] > Arr[2]) { Swap(Arr[1], Arr[2]); }
			if (Arr[0] > Arr[1]) { Swap(Arr[0], Arr[1]); }
			V0 = Arr[0];
			V1 = Arr[1];
			V2 = Arr[2];
		}

		bool operator==(const FSortedTriKey& Other) const
		{
			return V0 == Other.V0 && V1 == Other.V1 && V2 == Other.V2;
		}
	};

	uint32 GetTypeHash(const FSortedTriKey& Key)
	{
		return HashCombineFast(HashCombineFast(::GetTypeHash(Key.V0), ::GetTypeHash(Key.V1)), ::GetTypeHash(Key.V2));
	}

	struct FEdgeUsage
	{
		TArray<int32, TInlineAllocator<4>> IncidentValidTriangles;
		int32 ForwardCount = 0;
		int32 BackwardCount = 0;
	};
}

FStaticMeshManifoldAuditReport FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(
	const TConstArrayView<FVector3d> Vertices,
	const TConstArrayView<FIntVector> Triangles,
	const double PositionWeldToleranceCm)
{
	using namespace ManifoldAnalyzerInternal;

	FStaticMeshManifoldAuditReport Report;
	Report.VertexCount = Vertices.Num();
	Report.TriangleCount = Triangles.Num();

	if (Vertices.IsEmpty() || Triangles.IsEmpty())
	{
		Report.bIsFractureReady = false;
		Report.Summary = TEXT("网格为空，无法进行 Chaos 切割。");
		Report.ErrorMessages.Add(Report.Summary);
		return Report;
	}

	const double SafeTol = FMath::Max(PositionWeldToleranceCm, 1.0e-6);
	const double InvTol = 1.0 / SafeTol;

	// 1. 按空间位置容差焊接顶点（合并因硬边/UV 接缝拆分的同位顶点），还原真实几何拓扑
	TArray<int32> OriginalToWelded;
	OriginalToWelded.SetNumUninitialized(Vertices.Num());
	TArray<FVector3d> WeldedPositions;
	WeldedPositions.Reserve(Vertices.Num());
	TMap<FQuantizedPositionKey, int32> SpatialHash;
	SpatialHash.Reserve(Vertices.Num());

	for (int32 VIdx = 0; VIdx < Vertices.Num(); ++VIdx)
	{
		const FVector3d& P = Vertices[VIdx];
		const FQuantizedPositionKey Key{
			FMath::RoundToInt64(P.X * InvTol),
			FMath::RoundToInt64(P.Y * InvTol),
			FMath::RoundToInt64(P.Z * InvTol)
		};

		if (const int32* ExistingWelded = SpatialHash.Find(Key))
		{
			OriginalToWelded[VIdx] = *ExistingWelded;
		}
		else
		{
			const int32 NewWeldedIdx = WeldedPositions.Add(P);
			SpatialHash.Add(Key, NewWeldedIdx);
			OriginalToWelded[VIdx] = NewWeldedIdx;
		}
	}

	// 2. 过滤退化三角形与重复重合面，收集有效三角形及其边/顶点邻接表
	TArray<FIntVector> ValidTriangles;
	ValidTriangles.Reserve(Triangles.Num());
	TSet<FSortedTriKey> SeenTriKeys;
	SeenTriKeys.Reserve(Triangles.Num());

	TMap<FUndirectedEdgeKey, FEdgeUsage> EdgeMap;
	EdgeMap.Reserve(Triangles.Num() * 2);

	TArray<TArray<int32>> VertexToValidTriangles;
	VertexToValidTriangles.SetNum(WeldedPositions.Num());

	constexpr double MinDoubleAreaSq = 1.0e-8;

	for (int32 TriIdx = 0; TriIdx < Triangles.Num(); ++TriIdx)
	{
		const FIntVector& RawTri = Triangles[TriIdx];
		if (!OriginalToWelded.IsValidIndex(RawTri.X)
			|| !OriginalToWelded.IsValidIndex(RawTri.Y)
			|| !OriginalToWelded.IsValidIndex(RawTri.Z))
		{
			++Report.DegenerateTriangleCount;
			continue;
		}

		const int32 A = OriginalToWelded[RawTri.X];
		const int32 B = OriginalToWelded[RawTri.Y];
		const int32 C = OriginalToWelded[RawTri.Z];
		if (A == B || B == C || C == A)
		{
			++Report.DegenerateTriangleCount;
			continue;
		}

		const FVector3d EdgeAB = WeldedPositions[B] - WeldedPositions[A];
		const FVector3d EdgeAC = WeldedPositions[C] - WeldedPositions[A];
		if (FVector3d::CrossProduct(EdgeAB, EdgeAC).SquaredLength() < MinDoubleAreaSq)
		{
			++Report.DegenerateTriangleCount;
			continue;
		}

		const FSortedTriKey TriKey(A, B, C);
		bool bAlreadyExists = false;
		SeenTriKeys.Add(TriKey, &bAlreadyExists);
		if (bAlreadyExists)
		{
			++Report.InternalFaceCount;
			continue;
		}

		const int32 ValidTriIdx = ValidTriangles.Add(FIntVector(A, B, C));
		VertexToValidTriangles[A].Add(ValidTriIdx);
		VertexToValidTriangles[B].Add(ValidTriIdx);
		VertexToValidTriangles[C].Add(ValidTriIdx);

		const int32 HalfEdges[3][2] = { { A, B }, { B, C }, { C, A } };
		for (int32 EdgeSlot = 0; EdgeSlot < 3; ++EdgeSlot)
		{
			const int32 U = HalfEdges[EdgeSlot][0];
			const int32 V = HalfEdges[EdgeSlot][1];
			FEdgeUsage& Usage = EdgeMap.FindOrAdd(FUndirectedEdgeKey(U, V));
			Usage.IncidentValidTriangles.Add(ValidTriIdx);
			if (U < V)
			{
				++Usage.ForwardCount;
			}
			else
			{
				++Usage.BackwardCount;
			}
		}
	}

	// 3. 统计开放边、T 型非流形边与相反法线相邻边
	for (const TPair<FUndirectedEdgeKey, FEdgeUsage>& EdgeEntry : EdgeMap)
	{
		const FEdgeUsage& Usage = EdgeEntry.Value;
		const int32 IncidentCount = Usage.IncidentValidTriangles.Num();
		if (IncidentCount == 1)
		{
			++Report.OpenBoundaryEdgeCount;
		}
		else if (IncidentCount == 2)
		{
			if (Usage.ForwardCount != 1 || Usage.BackwardCount != 1)
			{
				++Report.InconsistentOrientationEdgeCount;
			}
		}
		else if (IncidentCount >= 3)
		{
			++Report.TTypeNonManifoldEdgeCount;
		}
	}

	// 4. 检测搭接在闭合壳体非流形边上的内部多余隔断面（至少 2 条边为度 >= 3 的 T 型边）
	for (int32 ValidTriIdx = 0; ValidTriIdx < ValidTriangles.Num(); ++ValidTriIdx)
	{
		const FIntVector& Tri = ValidTriangles[ValidTriIdx];
		const FUndirectedEdgeKey TriEdges[3] = {
			FUndirectedEdgeKey(Tri.X, Tri.Y),
			FUndirectedEdgeKey(Tri.Y, Tri.Z),
			FUndirectedEdgeKey(Tri.Z, Tri.X)
		};

		int32 TTypeEdgeCountOnTri = 0;
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			if (const FEdgeUsage* Usage = EdgeMap.Find(TriEdges[Slot]))
			{
				if (Usage->IncidentValidTriangles.Num() >= 3)
				{
					++TTypeEdgeCountOnTri;
				}
			}
		}

		if (TTypeEdgeCountOnTri >= 2)
		{
			++Report.InternalFaceCount;
		}
	}

	// 5. 检测共顶点分离面（领结型非流形顶点）：顶点邻接三角形经共享包含该顶点的边无法构成单一连通扇面
	for (int32 WeldedV = 0; WeldedV < VertexToValidTriangles.Num(); ++WeldedV)
	{
		const TArray<int32>& StarTris = VertexToValidTriangles[WeldedV];
		if (StarTris.Num() <= 1)
		{
			continue;
		}

		TSet<int32> StarTriSet;
		StarTriSet.Reserve(StarTris.Num());
		for (const int32 TriIdx : StarTris)
		{
			StarTriSet.Add(TriIdx);
		}

		TSet<int32> Visited;
		Visited.Reserve(StarTris.Num());
		TArray<int32, TInlineAllocator<16>> Queue;
		Queue.Add(StarTris[0]);
		Visited.Add(StarTris[0]);

		while (!Queue.IsEmpty())
		{
			const int32 CurTriIdx = Queue.Pop(EAllowShrinking::No);
			const FIntVector& CurTri = ValidTriangles[CurTriIdx];
			const int32 Verts[3] = { CurTri.X, CurTri.Y, CurTri.Z };
			for (int32 Slot = 0; Slot < 3; ++Slot)
			{
				const int32 OtherV = Verts[Slot];
				if (OtherV == WeldedV)
				{
					continue;
				}

				if (const FEdgeUsage* Usage = EdgeMap.Find(FUndirectedEdgeKey(WeldedV, OtherV)))
				{
					for (const int32 NeighborTri : Usage->IncidentValidTriangles)
					{
						if (StarTriSet.Contains(NeighborTri) && !Visited.Contains(NeighborTri))
						{
							Visited.Add(NeighborTri);
							Queue.Add(NeighborTri);
						}
					}
				}
			}
		}

		if (Visited.Num() < StarTris.Num())
		{
			++Report.BowtieNonManifoldVertexCount;
		}
	}

	// 6. 汇总错误明细
	if (Report.TTypeNonManifoldEdgeCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 条 T 型非流形边（被 >=3 个三角形共享）"), Report.TTypeNonManifoldEdgeCount));
	}
	if (Report.OpenBoundaryEdgeCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 条非封闭开放边（网格未完全闭合）"), Report.OpenBoundaryEdgeCount));
	}
	if (Report.InternalFaceCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 个内部多余面或重复重合面"), Report.InternalFaceCount));
	}
	if (Report.InconsistentOrientationEdgeCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 条相反法线相邻边（相邻三角面绕序不一致）"), Report.InconsistentOrientationEdgeCount));
	}
	if (Report.BowtieNonManifoldVertexCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 个共顶点分离面（领结型非流形顶点）"), Report.BowtieNonManifoldVertexCount));
	}
	if (Report.DegenerateTriangleCount > 0)
	{
		Report.ErrorMessages.Add(FString::Printf(TEXT("检测到 %d 个零面积退化三角形"), Report.DegenerateTriangleCount));
	}

	Report.bIsFractureReady = (ValidTriangles.Num() > 0) && (Report.GetTotalIssueCount() == 0);
	Report.Summary = Report.bIsFractureReady
		? FString::Printf(TEXT("流形校验通过（%d 顶点，%d 三角形，零拓扑缺陷）"), Report.VertexCount, Report.TriangleCount)
		: FString::Printf(TEXT("流形校验未通过（共 %d 处缺陷：T型边=%d, 开放边=%d, 内部/重复面=%d, 反法线边=%d, 共顶点分离面=%d, 退化面=%d）"),
			Report.GetTotalIssueCount(),
			Report.TTypeNonManifoldEdgeCount,
			Report.OpenBoundaryEdgeCount,
			Report.InternalFaceCount,
			Report.InconsistentOrientationEdgeCount,
			Report.BowtieNonManifoldVertexCount,
			Report.DegenerateTriangleCount);

	return Report;
}

FStaticMeshManifoldAuditReport FStaticMeshManifoldAnalyzer::AnalyzeMeshDescription(
	const FMeshDescription& MeshDescription,
	const double PositionWeldToleranceCm)
{
	FStaticMeshConstAttributes Attributes(MeshDescription);
	const TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();

	const int32 MaxVertexId = MeshDescription.Vertices().GetArraySize();
	TArray<FVector3d> Vertices;
	Vertices.SetNumZeroed(MaxVertexId);
	for (const FVertexID VertexID : MeshDescription.Vertices().GetElementIDs())
	{
		Vertices[VertexID.GetValue()] = FVector3d(VertexPositions[VertexID]);
	}

	TArray<FIntVector> Triangles;
	Triangles.Reserve(MeshDescription.Triangles().Num());
	for (const FTriangleID TriID : MeshDescription.Triangles().GetElementIDs())
	{
		const TArrayView<const FVertexInstanceID> TriVertInstances = MeshDescription.GetTriangleVertexInstances(TriID);
		if (TriVertInstances.Num() != 3)
		{
			continue;
		}

		const int32 V0 = MeshDescription.GetVertexInstanceVertex(TriVertInstances[0]).GetValue();
		const int32 V1 = MeshDescription.GetVertexInstanceVertex(TriVertInstances[1]).GetValue();
		const int32 V2 = MeshDescription.GetVertexInstanceVertex(TriVertInstances[2]).GetValue();
		Triangles.Emplace(V0, V1, V2);
	}

	return AnalyzeTriangleSoup(Vertices, Triangles, PositionWeldToleranceCm);
}

FStaticMeshManifoldAuditReport FStaticMeshManifoldAnalyzer::AnalyzeDynamicMesh(
	const UE::Geometry::FDynamicMesh3& Mesh,
	const double PositionWeldToleranceCm)
{
	TArray<FVector3d> Vertices;
	Vertices.SetNumZeroed(Mesh.MaxVertexID());
	for (const int32 VID : Mesh.VertexIndicesItr())
	{
		Vertices[VID] = Mesh.GetVertex(VID);
	}

	TArray<FIntVector> Triangles;
	Triangles.Reserve(Mesh.TriangleCount());
	for (const int32 TID : Mesh.TriangleIndicesItr())
	{
		const UE::Geometry::FIndex3i Tri = Mesh.GetTriangle(TID);
		Triangles.Emplace(Tri.A, Tri.B, Tri.C);
	}

	return AnalyzeTriangleSoup(Vertices, Triangles, PositionWeldToleranceCm);
}

FStaticMeshManifoldAuditReport FStaticMeshManifoldAnalyzer::AnalyzeStaticMesh(
	const UStaticMesh* StaticMesh,
	const int32 LODIndex,
	const double PositionWeldToleranceCm)
{
	FStaticMeshManifoldAuditReport EmptyReport;
	if (!IsValid(StaticMesh))
	{
		EmptyReport.Summary = TEXT("传入的 StaticMesh 为空。");
		EmptyReport.ErrorMessages.Add(EmptyReport.Summary);
		return EmptyReport;
	}

	if (const FMeshDescription* MeshDesc = StaticMesh->GetPartial<FStaticMeshEditorData>().GetMeshDescription(LODIndex))
	{
		return AnalyzeMeshDescription(*MeshDesc, PositionWeldToleranceCm);
	}

	const FStaticMeshRenderData* RenderData = StaticMesh->GetRenderData();
	if (RenderData == nullptr || !RenderData->LODResources.IsValidIndex(LODIndex))
	{
		EmptyReport.Summary = FString::Printf(TEXT("StaticMesh %s 缺少 LOD %d 几何数据。"), *StaticMesh->GetName(), LODIndex);
		EmptyReport.ErrorMessages.Add(EmptyReport.Summary);
		return EmptyReport;
	}

	const FStaticMeshLODResources& LODRes = RenderData->LODResources[LODIndex];
	const FPositionVertexBuffer& PosBuffer = LODRes.VertexBuffers.PositionVertexBuffer;
	const uint32 NumVerts = PosBuffer.GetNumVertices();

	TArray<FVector3d> Vertices;
	Vertices.Reserve(static_cast<int32>(NumVerts));
	for (uint32 VIdx = 0; VIdx < NumVerts; ++VIdx)
	{
		Vertices.Add(FVector3d(PosBuffer.VertexPosition(VIdx)));
	}

	TArray<uint32> RawIndices;
	LODRes.IndexBuffer.GetCopy(RawIndices);
	TArray<FIntVector> Triangles;
	Triangles.Reserve(RawIndices.Num() / 3);
	for (int32 Idx = 0; Idx + 2 < RawIndices.Num(); Idx += 3)
	{
		Triangles.Emplace(
			static_cast<int32>(RawIndices[Idx]),
			static_cast<int32>(RawIndices[Idx + 1]),
			static_cast<int32>(RawIndices[Idx + 2]));
	}

	return AnalyzeTriangleSoup(Vertices, Triangles, PositionWeldToleranceCm);
}
