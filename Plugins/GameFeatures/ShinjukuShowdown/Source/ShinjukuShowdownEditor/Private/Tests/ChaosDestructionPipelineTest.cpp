#include "Misc/AutomationTest.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ChaosPipeline/ChaosFractureMeshValidator.h"
#include "ChaosPipeline/ChaosFracturePipelineLibrary.h"
#include "ChaosPipeline/MultiMaterialFractureDataflowNodes.h"
#include "ChaosPipeline/StaticMeshManifoldAnalyzer.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionUVFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/DataValidation.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace ChaosPipelineTestHelpers
{
	/** 构造闭合且法线朝外的标准单位立方体（8 顶点、12 三角形）。 */
	void BuildClosedUnitCube(
		const FVector3d& Offset,
		const FVector3d& HalfExtent,
		TArray<FVector3d>& OutVertices,
		TArray<FIntVector>& OutTriangles)
	{
		const int32 BaseV = OutVertices.Num();
		OutVertices.Add(Offset + FVector3d(-HalfExtent.X, -HalfExtent.Y, -HalfExtent.Z)); // 0
		OutVertices.Add(Offset + FVector3d( HalfExtent.X, -HalfExtent.Y, -HalfExtent.Z)); // 1
		OutVertices.Add(Offset + FVector3d( HalfExtent.X,  HalfExtent.Y, -HalfExtent.Z)); // 2
		OutVertices.Add(Offset + FVector3d(-HalfExtent.X,  HalfExtent.Y, -HalfExtent.Z)); // 3
		OutVertices.Add(Offset + FVector3d(-HalfExtent.X, -HalfExtent.Y,  HalfExtent.Z)); // 4
		OutVertices.Add(Offset + FVector3d( HalfExtent.X, -HalfExtent.Y,  HalfExtent.Z)); // 5
		OutVertices.Add(Offset + FVector3d( HalfExtent.X,  HalfExtent.Y,  HalfExtent.Z)); // 6
		OutVertices.Add(Offset + FVector3d(-HalfExtent.X,  HalfExtent.Y,  HalfExtent.Z)); // 7

		auto AddQuad = [&](int32 A, int32 B, int32 C, int32 D)
		{
			// UE 左手坐标系（FDynamicMesh3 / PlanarCut）中，(V2 - V0) x (V1 - V0) 朝外对应顺时针绕序
			OutTriangles.Add(FIntVector(BaseV + A, BaseV + C, BaseV + B));
			OutTriangles.Add(FIntVector(BaseV + A, BaseV + D, BaseV + C));
		};

		// 外法线统一朝外的 6 个面（在任意右手/左手坐标系下每条无向边均被一对反向半边共享）
		AddQuad(0, 3, 2, 1); // -Z
		AddQuad(4, 5, 6, 7); // +Z
		AddQuad(0, 1, 5, 4); // -Y
		AddQuad(2, 3, 7, 6); // +Y
		AddQuad(0, 4, 7, 3); // -X
		AddQuad(1, 2, 6, 5); // +X
	}

	/** 构造包含双材质区域（混凝土区 + 木质区）及额外 UV 标记通道的 FManagedArrayCollection。 */
	FManagedArrayCollection BuildDualMaterialCollectionWithExtraUV(
		const int32 ExtraUVChannel,
		const int32 BucketCount)
	{
		FGeometryCollection Collection;
		const int32 RootIdx = Collection.AddElements(1, FTransformCollection::TransformGroup);
		Collection.Transform[RootIdx] = FTransform3f::Identity;
		Collection.Parent[RootIdx] = FGeometryCollection::Invalid;
		Collection.BoneName[RootIdx] = TEXT("RootBuilding");
		Collection.SimulationType[RootIdx] = FGeometryCollection::ESimulationTypes::FST_Rigid;

		TArray<FVector3d> Vertices;
		TArray<FIntVector> Triangles;
		// 混凝土底座（-X 半区，FractureType = 0）与木质阁楼（+X 半区，FractureType = 1），保持两个封闭组件共属同一初始网格节点
		BuildClosedUnitCube(FVector3d(-120.0, 0.0, 100.0), FVector3d(100.0, 100.0, 100.0), Vertices, Triangles);
		const int32 ConcreteTriCount = Triangles.Num();
		BuildClosedUnitCube(FVector3d(120.0, 0.0, 100.0), FVector3d(100.0, 100.0, 100.0), Vertices, Triangles);

		const int32 GeoIdx = Collection.AddElements(1, FGeometryCollection::GeometryGroup);
		Collection.TransformIndex[GeoIdx] = RootIdx;
		Collection.TransformToGeometryIndex[RootIdx] = GeoIdx;
		Collection.VertexStart[GeoIdx] = 0;
		Collection.VertexCount[GeoIdx] = Vertices.Num();
		Collection.FaceStart[GeoIdx] = 0;
		Collection.FaceCount[GeoIdx] = Triangles.Num();

		Collection.AddElements(Vertices.Num(), FGeometryCollection::VerticesGroup);
		FBox Bounds(ForceInit);
		for (int32 VIdx = 0; VIdx < Vertices.Num(); ++VIdx)
		{
			const FVector3f V3f(Vertices[VIdx]);
			Collection.Vertex[VIdx] = V3f;
			Collection.Normal[VIdx] = FVector3f::UpVector;
			Collection.TangentU[VIdx] = FVector3f::ForwardVector;
			Collection.TangentV[VIdx] = FVector3f::RightVector;
			Collection.Color[VIdx] = FLinearColor::White;
			Collection.BoneMap[VIdx] = RootIdx;
			Bounds += FVector(Vertices[VIdx]);
		}
		Collection.BoundingBox[GeoIdx] = Bounds;

		Collection.AddElements(Triangles.Num(), FGeometryCollection::FacesGroup);
		for (int32 FIdx = 0; FIdx < Triangles.Num(); ++FIdx)
		{
			Collection.Indices[FIdx] = Triangles[FIdx];
			Collection.Visible[FIdx] = true;
			Collection.MaterialIndex[FIdx] = (FIdx < ConcreteTriCount) ? 0 : 1;
			Collection.MaterialID[FIdx] = (FIdx < ConcreteTriCount) ? 0 : 1;
			Collection.Internal[FIdx] = false;
		}

		GeometryCollection::Facades::FCollectionUVFacade UVFacade(Collection);
		UVFacade.SetNumUVLayers(ExtraUVChannel + 1);
		if (TManagedArray<FVector2f>* UV0 = UVFacade.FindUVLayer(0))
		{
			UV0->Fill(FVector2f(0.5f, 0.5f));
		}
		if (TManagedArray<FVector2f>* MarkerUV = UVFacade.FindUVLayer(ExtraUVChannel))
		{
			const float ConcreteU = UChaosFracturePipelineLibrary::EncodeFractureTypeToU(0, BucketCount);
			const float WoodU = UChaosFracturePipelineLibrary::EncodeFractureTypeToU(1, BucketCount);
			for (int32 VIdx = 0; VIdx < Vertices.Num(); ++VIdx)
			{
				const bool bConcrete = (Vertices[VIdx].X < 0.0);
				(*MarkerUV)[VIdx] = FVector2f(bConcrete ? ConcreteU : WoodU, 0.5f);
			}
		}

		// 将 FGeometryCollection 深拷贝至独立 FManagedArrayCollection，避免外部属性指向已析构栈对象
		FManagedArrayCollection OutCollection;
		Collection.CopyTo(&OutCollection);
		return OutCollection;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosPipelineManifoldAnalyzerTest,
	"YanGame.ShinjukuShowdown.ChaosPipeline.ManifoldAnalyzerDetectsAllDefects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FChaosPipelineManifoldAnalyzerTest::RunTest(const FString& Parameters)
{
	// 1. 合法封闭流形立方体应零缺陷通过
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d::ZeroVector, FVector3d(50.0), Verts, Tris);
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestTrue(TEXT("合法封闭立方体应判定为 bIsFractureReady"), Report.bIsFractureReady);
		TestEqual(TEXT("合法封闭立方体总缺陷数应为 0"), Report.GetTotalIssueCount(), 0);
	}

	// 2. 非封闭几何（删除一个顶面三角面）
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d::ZeroVector, FVector3d(50.0), Verts, Tris);
		Tris.Pop();
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestFalse(TEXT("缺面开放立方体不应通过流形校验"), Report.bIsFractureReady);
		TestEqual(TEXT("缺少 1 个三角形的立方体应检出 3 条开放边"), Report.OpenBoundaryEdgeCount, 3);
	}

	// 3. T 型非流形边与内部多余隔断片
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d::ZeroVector, FVector3d(50.0), Verts, Tris);
		// 在立方体边 (0, 1) 上额外挂接一块外伸翅片，并在内部插入一张对角隔断面 (0, 2, 6)
		const int32 FinTipIdx = Verts.Add(FVector3d(0.0, -100.0, -50.0));
		Tris.Add(FIntVector(0, 1, FinTipIdx));
		Tris.Add(FIntVector(0, 2, 6));
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestFalse(TEXT("含 T 型非流形边与内部隔断面的网格不应通过校验"), Report.bIsFractureReady);
		TestTrue(TEXT("应检出至少 1 条 T 型非流形边"), Report.TTypeNonManifoldEdgeCount >= 1);
		TestTrue(TEXT("应检出至少 1 个内部多余面"), Report.InternalFaceCount >= 1);
	}

	// 4. 相反法线相邻边（翻转其中一个三角形的绕序）
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d::ZeroVector, FVector3d(50.0), Verts, Tris);
		Swap(Tris[0].Y, Tris[0].Z);
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestFalse(TEXT("含翻转法线面的网格不应通过校验"), Report.bIsFractureReady);
		TestEqual(TEXT("翻转 1 个三角形绕序应检出 3 条朝向不一致边"), Report.InconsistentOrientationEdgeCount, 3);
	}

	// 5. 共顶点分离面（两个独立封闭立方体仅在原点共享唯一顶点）
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d(-50.0, -50.0, -50.0), FVector3d(50.0), Verts, Tris);
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d( 50.0,  50.0,  50.0), FVector3d(50.0), Verts, Tris);
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestFalse(TEXT("共顶点接触的双立方体不应通过流形校验"), Report.bIsFractureReady);
		TestEqual(TEXT("仅在原点共顶点的双立方体应检出 1 个领结型非流形顶点"), Report.BowtieNonManifoldVertexCount, 1);
	}

	// 6. 退化零面积三角形
	{
		TArray<FVector3d> Verts;
		TArray<FIntVector> Tris;
		ChaosPipelineTestHelpers::BuildClosedUnitCube(FVector3d::ZeroVector, FVector3d(50.0), Verts, Tris);
		Tris.Add(FIntVector(0, 0, 1));
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeTriangleSoup(Verts, Tris);
		TestFalse(TEXT("含退化面的网格不应通过流形校验"), Report.bIsFractureReady);
		TestEqual(TEXT("应检出 1 个退化三角形"), Report.DegenerateTriangleCount, 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosPipelineUVMultiMaterialFractureTest,
	"YanGame.ShinjukuShowdown.ChaosPipeline.UVMultiMaterialFractureAndCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FChaosPipelineUVMultiMaterialFractureTest::RunTest(const FString& Parameters)
{
	// 校验额外 UV 编解码双向互逆与整数直写兼容
	for (int32 TypeId = 0; TypeId < 8; ++TypeId)
	{
		const float EncodedU = UChaosFracturePipelineLibrary::EncodeFractureTypeToU(TypeId, 8);
		const int32 DecodedId = UChaosFracturePipelineLibrary::DecodeFractureTypeFromU(EncodedU, 8);
		TestEqual(FString::Printf(TEXT("UV 编码桶 #%d 应精确可逆解码"), TypeId), DecodedId, TypeId);
	}
	TestEqual(TEXT("直接整值 UV.x >= 1.0 应向下取整解码为对应类型"), UChaosFracturePipelineLibrary::DecodeFractureTypeFromU(2.0f, 8), 2);

	// 构造含混凝土（Type 0）与木质（Type 1）额外 UV 标记的复合建筑 Collection
	constexpr int32 MarkerUVChannel = 1;
	constexpr int32 BucketCount = 8;
	FManagedArrayCollection Collection = ChaosPipelineTestHelpers::BuildDualMaterialCollectionWithExtraUV(MarkerUVChannel, BucketCount);

	TArray<int32> DetectedTypes;
	const int32 SplitCount = FChaosMultiMaterialFractureCore::ExtractFractureTypesAndSplitTopology(
		Collection,
		MarkerUVChannel,
		BucketCount,
		/*bFallbackToMaterialIndex=*/false,
		/*bRemoveSourceUVChannel=*/true,
		DetectedTypes);

	TestEqual(TEXT("应从额外 UV 精确解析出 2 种材质类型"), DetectedTypes.Num(), 2);
	TestTrue(TEXT("解析出的类型应包含 0(混凝土) 与 1(木质)"), DetectedTypes.Contains(0) && DetectedTypes.Contains(1));
	TestTrue(TEXT("应将双材质拓扑拆分为至少 2 个独立一级节点"), SplitCount >= 2);
	TestEqual(TEXT("解析完成后应自动删除临时额外 UV 通道，仅保留 UV0"), GeometryCollection::Facades::FCollectionUVFacade(Collection).GetNumUVLayers(), 1);

	UMaterialInterface* ExteriorMat0 = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInstanceConstant* ConcreteCutMat = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), TEXT("TestConcreteCutCap"));
	UMaterialInstanceConstant* WoodCutMat = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), TEXT("TestWoodCutCap"));
	TArray<TObjectPtr<UMaterialInterface>> Materials = { ExteriorMat0, ExteriorMat0 };

	FChaosFractureMaterialPreset ConcretePreset;
	ConcretePreset.FractureTypeId = 0;
	ConcretePreset.Pattern = EChaosFractureMaterialPattern::UniformVoronoi;
	ConcretePreset.SiteCount = 6;
	ConcretePreset.NoiseAmplitude = 2.0f;
	ConcretePreset.InternalMaterial = ConcreteCutMat;

	FChaosFractureMaterialPreset WoodPreset;
	WoodPreset.FractureTypeId = 1;
	WoodPreset.Pattern = EChaosFractureMaterialPattern::WoodSplinter;
	WoodPreset.SiteCount = 10;
	WoodPreset.NoiseAmplitude = 1.0f;
	WoodPreset.WoodStretchAxis = FVector::UpVector;
	WoodPreset.WoodStretchScale = 5.0f;
	WoodPreset.InternalMaterial = WoodCutMat;

	TArray<FChaosFractureMaterialPreset> Presets = { ConcretePreset, WoodPreset };
	const int32 TotalPieces = FChaosMultiMaterialFractureCore::ExecuteMultiMaterialFracture(
		Collection,
		Materials,
		Presets,
		ExteriorMat0,
		/*RandomSeed=*/1337,
		/*bRemoveSourceUVChannel=*/false,
		/*SourceUVChannelToRemove=*/-1);

	TestTrue(TEXT("混合多材质切割应生成充足的一级破碎块（>= 10）"), TotalPieces >= 10);
	const int32 ConcreteMatIdx = Materials.IndexOfByKey(ConcreteCutMat);
	const int32 WoodMatIdx = Materials.IndexOfByKey(WoodCutMat);
	TestTrue(TEXT("混凝土与木质的专属内部断面材质均应追加到 Materials 数组"),
		ConcreteMatIdx != INDEX_NONE && WoodMatIdx != INDEX_NONE && ConcreteMatIdx != WoodMatIdx);

	// 核实内部断面确实分别分配到了混凝土断面材质与木质断面材质
	int32 ConcreteInternalFaces = 0;
	int32 WoodInternalFaces = 0;
	const GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(Collection);
	if (MeshFacade.IsValid())
	{
		const TManagedArray<bool>& Internal = MeshFacade.InternalAttribute.Get();
		const TManagedArray<int32>& MaterialID = MeshFacade.MaterialIDAttribute.Get();
		for (int32 FIdx = 0; FIdx < Internal.Num(); ++FIdx)
		{
			if (!Internal[FIdx])
			{
				continue;
			}
			if (MaterialID[FIdx] == ConcreteMatIdx)
			{
				++ConcreteInternalFaces;
			}
			else if (MaterialID[FIdx] == WoodMatIdx)
			{
				++WoodInternalFaces;
			}
		}
	}

	AddInfo(FString::Printf(TEXT("MultiMaterialFracture result: Pieces=%d ConcreteMatIdx=%d(Faces=%d) WoodMatIdx=%d(Faces=%d) MeshFacadeValid=%d"),
		TotalPieces, ConcreteMatIdx, ConcreteInternalFaces, WoodMatIdx, WoodInternalFaces, MeshFacade.IsValid() ? 1 : 0));

	TestTrue(TEXT("混凝土区域应产生绑定混凝土断面材质的内部断面"), ConcreteInternalFaces > 0);
	TestTrue(TEXT("木质区域应产生绑定木质断面材质的内部断面"), WoodInternalFaces > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosPipelineAllGCStripOnCookAuditTest,
	"YanGame.ShinjukuShowdown.ChaosPipeline.AllTochomaeGCStripOnCookAudit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FChaosPipelineAllGCStripOnCookAuditTest::RunTest(const FString& Parameters)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	FARFilter Filter;
	Filter.ClassPaths.Add(UGeometryCollection::StaticClass()->GetClassPathName());
	Filter.PackagePaths.Add(FName(TEXT("/ShinjukuShowdown/Environment/Tochomae/Chaos")));
	Filter.bRecursivePaths = true;

	TArray<FAssetData> Assets;
	AssetRegistryModule.Get().GetAssets(Filter, Assets);
	TestTrue(TEXT("ShinjukuShowdown/Environment/Tochomae/Chaos 下应存在至少 60 个 GC 资产"), Assets.Num() >= 60);

	UChaosFractureMeshValidator* Validator = NewObject<UChaosFractureMeshValidator>();
	int32 CheckedCount = 0;
	int32 FailedStripCount = 0;
	int32 ValidatorFailedCount = 0;

	for (const FAssetData& AssetData : Assets)
	{
		UGeometryCollection* GC = Cast<UGeometryCollection>(AssetData.GetAsset());
		if (GC == nullptr)
		{
			continue;
		}
		++CheckedCount;
		if (!GC->bStripOnCook || GC->bStripRenderDataOnCook)
		{
			++FailedStripCount;
			AddError(FString::Printf(
				TEXT("GC %s Strip 配置不合规: bStripOnCook=%d bStripRenderDataOnCook=%d"),
				*GC->GetPathName(), GC->bStripOnCook ? 1 : 0, GC->bStripRenderDataOnCook ? 1 : 0));
		}

		FDataValidationContext ValidationContext(false, EDataValidationUsecase::Manual, {});
		if (Validator->ValidateLoadedAsset(AssetData, GC, ValidationContext) == EDataValidationResult::Invalid)
		{
			++ValidatorFailedCount;
			AddError(FString::Printf(TEXT("Validator 判定 GC %s 不合规"), *GC->GetPathName()));
		}
	}

	AddInfo(FString::Printf(TEXT("Audited %d Tochomae GC assets: StripFailures=%d ValidatorErrors=%d"),
		CheckedCount, FailedStripCount, ValidatorFailedCount));
	TestEqual(TEXT("全部 Tochomae GC 资产应开启 Strip Source Data On Cook 且保留 Render Data"), FailedStripCount, 0);
	TestEqual(TEXT("全部 Tochomae GC 资产应通过 UChaosFractureMeshValidator 校验"), ValidatorFailedCount, 0);
	return true;
}

#endif
