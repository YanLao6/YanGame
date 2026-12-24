#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SukunaSlash/MeshSliceSolver.h"
#include "SukunaSlash/SliceableBuildingActor.h"
#include "SukunaSlash/SliceableBuildingPieceActor.h"
#include "SukunaSlash/SliceableBuildingProfile.h"
#include "SukunaSlash/SukunaSlashTypes.h"

namespace
{
	UWorld* CreateSukunaSlashTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes = true;
		IVS.bCreatePhysicsScene = true;
		IVS.bEnableTraceCollision = true;
		IVS.bAllowAudioPlayback = false;
		IVS.bRequiresHitProxies = false;
		IVS.bTransactional = false;

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, NAME_None, nullptr, true, EShaderPlatform::SP_NumPlatforms, &IVS);
		if (World != nullptr)
		{
			World->AddToRoot();
			World->InitializeActorsForPlay(FURL());
		}
		return World;
	}

	void DestroySukunaSlashTestWorld(UWorld* World)
	{
		if (World != nullptr)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}

	FMeshSliceSolverConfig MakeDefaultTestConfig()
	{
		FMeshSliceSolverConfig Config;
		Config.MinInteractiveVolumeCm3 = 600000.0;
		Config.MinInteractiveThicknessCm = 35.0;
		Config.DegenerateVolumeCm3 = 2000.0;
		Config.MaxSliceGeneration = 4;
		Config.AnchorHeightCm = 25.0;
		Config.MinAnchorContactRatio = 0.03;
		Config.bRequireUnanchoredPieceFromAnchoredSource = true;
		Config.CapMaterialID = 1;
		Config.CapUVWorldDimensionCm = 200.0;
		Config.EdgeBoundsToleranceCm = 2.0;
		Config.ConvexHullTargetFaceCount = 24;
		Config.ConvexHullMinDimensionCm = 5.0;
		return Config;
	}

	// 构建一个底面位于 Z = 0、高 2*HalfZ 的封闭流形长方体
	void BuildGroundedBoxMesh(const FVector& HalfExtents, UE::Geometry::FDynamicMesh3& OutMesh)
	{
		FMeshSliceSolver::BuildBoxMesh(HalfExtents, /*MaterialID=*/0, OutMesh);
		for (const int32 VID : OutMesh.VertexIndicesItr())
		{
			FVector3d Pos = OutMesh.GetVertex(VID);
			Pos.Z += HalfExtents.Z;
			OutMesh.SetVertex(VID, Pos);
		}
	}

	// 构建一个由左右两座塔楼共享底部裙楼构成的 U 形封闭流形网格（底面位于 Z = 0）
	// 范围：X in [-200, 200], Y in [-500, 500], 底座 Z in [0, 200], 左塔 Y in [-500, -200] Z in [200, 800], 右塔 Y in [200, 500] Z in [200, 800]
	void BuildTwoTowerUShapeMesh(UE::Geometry::FDynamicMesh3& OutMesh)
	{
		OutMesh.Clear();
		OutMesh.EnableTriangleGroups();
		OutMesh.EnableAttributes();
		OutMesh.Attributes()->EnableMaterialID();

		const TArray<FVector2D> CleanProfileYZ = {
			FVector2D(-500.0, 0.0),    // 0
			FVector2D(500.0, 0.0),     // 1
			FVector2D(500.0, 200.0),   // 2
			FVector2D(500.0, 800.0),   // 3
			FVector2D(200.0, 800.0),   // 4
			FVector2D(200.0, 200.0),   // 5
			FVector2D(-200.0, 200.0),  // 6
			FVector2D(-200.0, 800.0),  // 7
			FVector2D(-500.0, 800.0),  // 8
			FVector2D(-500.0, 200.0)   // 9
		};

		const int32 M = CleanProfileYZ.Num();
		TArray<int32> BackVerts;
		TArray<int32> FrontVerts;
		BackVerts.Reserve(M);
		FrontVerts.Reserve(M);
		for (const FVector2D& Pt : CleanProfileYZ)
		{
			BackVerts.Add(OutMesh.AppendVertex(FVector3d(-200.0, Pt.X, Pt.Y)));
			FrontVerts.Add(OutMesh.AppendVertex(FVector3d(200.0, Pt.X, Pt.Y)));
		}

		auto AddQuad = [&OutMesh](int32 A, int32 B, int32 C, int32 D)
		{
			OutMesh.AppendTriangle(A, B, C);
			OutMesh.AppendTriangle(A, C, D);
		};

		// 侧面环（逆时针朝外）
		for (int32 i = 0; i < M; ++i)
		{
			const int32 Next = (i + 1) % M;
			AddQuad(FrontVerts[i], FrontVerts[Next], BackVerts[Next], BackVerts[i]);
		}

		// Front (+X) 面板：底座 (0,1,2,5,6,9) + 左塔 (9,6,7,8) + 右塔 (5,2,3,4)
		// 底座由 (0,1,2,9) 经内部顶点 5,6 细分为 3 个无 T-Junction 的矩形/三角形：
		// 0-1-2, 0-2-5, 0-5-6, 0-6-9
		OutMesh.AppendTriangle(FrontVerts[0], FrontVerts[2], FrontVerts[1]);
		OutMesh.AppendTriangle(FrontVerts[0], FrontVerts[5], FrontVerts[2]);
		OutMesh.AppendTriangle(FrontVerts[0], FrontVerts[6], FrontVerts[5]);
		OutMesh.AppendTriangle(FrontVerts[0], FrontVerts[9], FrontVerts[6]);
		// 左塔 (+X)
		OutMesh.AppendTriangle(FrontVerts[9], FrontVerts[7], FrontVerts[6]);
		OutMesh.AppendTriangle(FrontVerts[9], FrontVerts[8], FrontVerts[7]);
		// 右塔 (+X)
		OutMesh.AppendTriangle(FrontVerts[5], FrontVerts[3], FrontVerts[2]);
		OutMesh.AppendTriangle(FrontVerts[5], FrontVerts[4], FrontVerts[3]);

		// Back (-X) 面板（反向绕序）
		OutMesh.AppendTriangle(BackVerts[0], BackVerts[1], BackVerts[2]);
		OutMesh.AppendTriangle(BackVerts[0], BackVerts[2], BackVerts[5]);
		OutMesh.AppendTriangle(BackVerts[0], BackVerts[5], BackVerts[6]);
		OutMesh.AppendTriangle(BackVerts[0], BackVerts[6], BackVerts[9]);
		OutMesh.AppendTriangle(BackVerts[9], BackVerts[6], BackVerts[7]);
		OutMesh.AppendTriangle(BackVerts[9], BackVerts[7], BackVerts[8]);
		OutMesh.AppendTriangle(BackVerts[5], BackVerts[2], BackVerts[3]);
		OutMesh.AppendTriangle(BackVerts[5], BackVerts[3], BackVerts[4]);

		if (UE::Geometry::FDynamicMeshMaterialAttribute* MatAttr = OutMesh.Attributes()->GetMaterialID())
		{
			for (const int32 TID : OutMesh.TriangleIndicesItr())
			{
				MatAttr->SetValue(TID, 0);
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashBoundedCutValidityTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.BoundedCutValidity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashBoundedCutValidityTest::RunTest(const FString& Parameters)
{
	// 建筑尺寸：400(X厚) x 400(Y宽) x 1000(Z高)，底面位于 Z=0
	const FVector HalfExtents(200.0, 200.0, 500.0);
	UE::Geometry::FDynamicMesh3 BuildingMesh;
	BuildGroundedBoxMesh(HalfExtents, BuildingMesh);

	double OriginalVolume = 0.0;
	FVector OriginalMin = FVector::ZeroVector;
	FVector OriginalMax = FVector::ZeroVector;
	FMeshSliceSolver::ComputeMeshMetrics(BuildingMesh, OriginalVolume, OriginalMin, OriginalMax);
	const double ExpectedVolume = (HalfExtents.X * 2.0) * (HalfExtents.Y * 2.0) * (HalfExtents.Z * 2.0);
	TestTrue(TEXT("初始封闭盒体体积应与理论值吻合"), FMath::IsNearlyEqual(OriginalVolume, ExpectedVolume, ExpectedVolume * 0.01));

	const FMeshSliceSolverConfig Config = MakeDefaultTestConfig();
	const double BaseArea = (HalfExtents.X * 2.0) * (HalfExtents.Y * 2.0);

	// 1. 深度不足（仅从 -X 表面切入 180cm，无法切穿 400cm 厚建筑）-> 必须完全无效
	{
		FBoundedSliceRequest ShallowRequest;
		ShallowRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		ShallowRequest.LocalPlaneNormal = FVector::UpVector;
		ShallowRequest.LocalCutForward = FVector::ForwardVector;
		ShallowRequest.HalfWidthCm = 500;
		ShallowRequest.DepthCm = 180;
		ShallowRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, /*AnchorPlaneZ=*/0.0, BaseArea, ShallowRequest, Config, Results);
		TestFalse(TEXT("穿透深度不足未切穿整栋建筑时应判定完全无效"), bCut);
		TestEqual(TEXT("无效切割不应产出任何子块"), Results.Num(), 0);
	}

	// 2. 宽度不足（刀面只覆盖中间 160cm，未切穿左右竖棱）-> 必须完全无效
	{
		FBoundedSliceRequest NarrowRequest;
		NarrowRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		NarrowRequest.LocalPlaneNormal = FVector::UpVector;
		NarrowRequest.LocalCutForward = FVector::ForwardVector;
		NarrowRequest.HalfWidthCm = 80;
		NarrowRequest.DepthCm = 600;
		NarrowRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, /*AnchorPlaneZ=*/0.0, BaseArea, NarrowRequest, Config, Results);
		TestFalse(TEXT("刀面宽度不足未切穿左右棱边时应判定完全无效"), bCut);
		TestEqual(TEXT("宽度不足无效切割不应产出子块"), Results.Num(), 0);
	}

	// 3. 45° 完整斜斩 -> 精确产出 2 个封闭流形子块，体积守恒，一锚定一脱离地基
	{
		FBoundedSliceRequest DiagonalRequest;
		DiagonalRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		DiagonalRequest.LocalPlaneNormal = FVector(0.0, -1.0, 1.0).GetSafeNormal();
		DiagonalRequest.LocalCutForward = FVector::ForwardVector;
		DiagonalRequest.HalfWidthCm = 800;
		DiagonalRequest.DepthCm = 600;
		DiagonalRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, /*AnchorPlaneZ=*/0.0, BaseArea, DiagonalRequest, Config, Results);
		TestTrue(TEXT("45 度完整斜斩应成功切离建筑"), bCut);
		TestEqual(TEXT("完整斜斩应产出 2 个子块"), Results.Num(), 2);

		if (Results.Num() == 2)
		{
			const double CombinedVolume = Results[0].VolumeCm3 + Results[1].VolumeCm3;
			TestTrue(TEXT("切开后两子块总体积应与原建筑守恒"), FMath::IsNearlyEqual(CombinedVolume, ExpectedVolume, ExpectedVolume * 0.02));
			TestTrue(TEXT("子块 0 应为封闭流形网格"), Results[0].Mesh.IsClosed());
			TestTrue(TEXT("子块 1 应为封闭流形网格"), Results[1].Mesh.IsClosed());

			int32 AnchoredCount = 0;
			int32 UnanchoredCount = 0;
			for (const FSlicedPieceResult& Piece : Results)
			{
				TestEqual(TEXT("大斜切子块均应为 Interactive 级"), Piece.Grade, ESlicePieceGrade::Interactive);
				TestTrue(TEXT("Interactive 子块必须生成有效简化凸包"), Piece.ConvexCollision.ConvexElems.Num() > 0);
				if (Piece.bIsAnchored)
				{
					++AnchoredCount;
				}
				else
				{
					++UnanchoredCount;
				}
			}
			TestEqual(TEXT("斜切高楼后应有 1 块锚定底座"), AnchoredCount, 1);
			TestEqual(TEXT("斜切高楼后应有 1 块脱离地基"), UnanchoredCount, 1);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashStrictAnchorRuleTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.StrictAnchorRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashStrictAnchorRuleTest::RunTest(const FString& Parameters)
{
	const FVector HalfExtents(200.0, 300.0, 500.0);
	UE::Geometry::FDynamicMesh3 BuildingMesh;
	BuildGroundedBoxMesh(HalfExtents, BuildingMesh);

	const FMeshSliceSolverConfig Config = MakeDefaultTestConfig();
	const double BaseArea = (HalfExtents.X * 2.0) * (HalfExtents.Y * 2.0);

	// 1. 对连地建筑正中竖劈：左右两半仍各自牢牢接触地基 -> 按已确认规则必须判定完全无效
	{
		FBoundedSliceRequest VerticalRequest;
		VerticalRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		VerticalRequest.LocalPlaneNormal = FVector::RightVector;
		VerticalRequest.LocalCutForward = FVector::ForwardVector;
		VerticalRequest.HalfWidthCm = 800;
		VerticalRequest.DepthCm = 600;
		VerticalRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, /*AnchorPlaneZ=*/0.0, BaseArea, VerticalRequest, Config, Results);
		TestFalse(TEXT("竖劈连地建筑但两半均连着地基时应视为未切离并判定无效"), bCut);
		TestEqual(TEXT("未脱离地基的竖劈不应产出任何子块"), Results.Num(), 0);
	}

	// 2. 同样一刀竖劈，作用在已经脱离地基的自由大块（bSourceIsAnchored=false）上 -> 必须生效
	{
		FBoundedSliceRequest VerticalRequest;
		VerticalRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		VerticalRequest.LocalPlaneNormal = FVector::RightVector;
		VerticalRequest.LocalCutForward = FVector::ForwardVector;
		VerticalRequest.HalfWidthCm = 800;
		VerticalRequest.DepthCm = 600;
		VerticalRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/1, /*bSourceIsAnchored=*/false, /*AnchorPlaneZ=*/0.0, BaseArea, VerticalRequest, Config, Results);
		TestTrue(TEXT("对已脱离地基的动态大块竖劈应成功一分为二"), bCut);
		TestEqual(TEXT("自由大块竖劈应产出 2 块"), Results.Num(), 2);
		for (const FSlicedPieceResult& Piece : Results)
		{
			TestFalse(TEXT("自由块切出的子块不应重新获得地基锚定"), Piece.bIsAnchored);
			TestEqual(TEXT("递归代数应递增"), Piece.Generation, 2);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashSizeGradingAndRecursiveTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.SizeGradingAndRecursive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashSizeGradingAndRecursiveTest::RunTest(const FString& Parameters)
{
	const FVector HalfExtents(200.0, 200.0, 500.0);
	UE::Geometry::FDynamicMesh3 BuildingMesh;
	BuildGroundedBoxMesh(HalfExtents, BuildingMesh);

	FMeshSliceSolverConfig Config = MakeDefaultTestConfig();
	Config.MinInteractiveVolumeCm3 = 20000000.0; // 20 m³，方便精准检验大块与小块边界
	Config.MinInteractiveThicknessCm = 40.0;
	Config.MaxSliceGeneration = 3;
	const double BaseArea = (HalfExtents.X * 2.0) * (HalfExtents.Y * 2.0);

	// 1. 削掉楼顶薄片（厚度 25cm < MinInteractiveThicknessCm 40cm）-> 顶片应降级为 Debris 无凸包，底座保持 Interactive
	{
		FBoundedSliceRequest TopThinRequest;
		TopThinRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 975.0);
		TopThinRequest.LocalPlaneNormal = FVector::UpVector;
		TopThinRequest.LocalCutForward = FVector::ForwardVector;
		TopThinRequest.HalfWidthCm = 500;
		TopThinRequest.DepthCm = 600;
		TopThinRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, 0, true, 0.0, BaseArea, TopThinRequest, Config, Results);
		TestTrue(TEXT("削掉楼顶薄片应切离成功"), bCut);
		TestEqual(TEXT("应产出 2 块"), Results.Num(), 2);

		int32 InteractiveCount = 0;
		int32 DebrisCount = 0;
		for (const FSlicedPieceResult& Piece : Results)
		{
			if (Piece.Grade == ESlicePieceGrade::Interactive)
			{
				++InteractiveCount;
				TestTrue(TEXT("Interactive 底座应具备凸包碰撞"), Piece.ConvexCollision.ConvexElems.Num() > 0);
				TestTrue(TEXT("底座应保持地基锚定"), Piece.bIsAnchored);
			}
			else if (Piece.Grade == ESlicePieceGrade::Debris)
			{
				++DebrisCount;
				TestEqual(TEXT("Debris 小块不应生成阻挡凸包"), Piece.ConvexCollision.ConvexElems.Num(), 0);
				TestFalse(TEXT("楼顶薄片应脱离地基"), Piece.bIsAnchored);
			}
		}
		TestEqual(TEXT("应有 1 个 Interactive 大块"), InteractiveCount, 1);
		TestEqual(TEXT("应有 1 个 Debris 无碰撞小块"), DebrisCount, 1);
	}

	// 2. 达到最大递归代数 MaxSliceGeneration 时，即使体积很大也应强制降级为 Debris
	{
		FBoundedSliceRequest MidCutRequest;
		MidCutRequest.LocalPlaneOrigin = FVector(-200.0, 0.0, 500.0);
		MidCutRequest.LocalPlaneNormal = FVector::UpVector;
		MidCutRequest.LocalCutForward = FVector::ForwardVector;
		MidCutRequest.HalfWidthCm = 500;
		MidCutRequest.DepthCm = 600;
		MidCutRequest.QuantizeInPlace();

		TArray<FSlicedPieceResult> Results;
		const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
			BuildingMesh, /*SourceGeneration=*/Config.MaxSliceGeneration - 1, /*bSourceIsAnchored=*/false, 0.0, BaseArea, MidCutRequest, Config, Results);
		TestTrue(TEXT("末代递归切割本身应成功执行"), bCut);
		for (const FSlicedPieceResult& Piece : Results)
		{
			TestEqual(TEXT("达到 MaxSliceGeneration 的子块必须降级为 Debris"), Piece.Grade, ESlicePieceGrade::Debris);
			TestEqual(TEXT("降级 Debris 不应生成凸包"), Piece.ConvexCollision.ConvexElems.Num(), 0);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashConcaveHealTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.ConcavePartialCutAutoHeal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashConcaveHealTest::RunTest(const FString& Parameters)
{
	// 双塔 U 形建筑：左塔 Y in [-500,-200]，右塔 Y in [200,500]，在 Z=500 处横斩，
	// 刀面覆盖 Y in [-600, 350]（完全切穿左塔，但只划进右塔一半！）。
	UE::Geometry::FDynamicMesh3 UShapeMesh;
	BuildTwoTowerUShapeMesh(UShapeMesh);
	TestTrue(TEXT("初始 U 形双塔网格应为严格封闭流形"), UShapeMesh.IsClosed());

	const FMeshSliceSolverConfig Config = MakeDefaultTestConfig();
	const double BaseArea = 400.0 * 1000.0;

	FBoundedSliceRequest LeftTowerCut;
	LeftTowerCut.LocalPlaneOrigin = FVector(-200.0, -125.0, 500.0);
	LeftTowerCut.LocalPlaneNormal = FVector::UpVector;
	LeftTowerCut.LocalCutForward = FVector::ForwardVector;
	LeftTowerCut.HalfWidthCm = 475; // 覆盖 Y in [-600, 350]：左塔全切穿，右塔 [200,500] 只划到 350
	LeftTowerCut.DepthCm = 600;
	LeftTowerCut.QuantizeInPlace();

	TArray<FSlicedPieceResult> Results;
	const bool bCut = FMeshSliceSolver::ExecuteBoundedSlice(
		UShapeMesh, 0, true, 0.0, BaseArea, LeftTowerCut, Config, Results);
	TestTrue(TEXT("切穿左塔并仅擦伤右塔一半时，应成功切下左塔上半截"), bCut);
	TestEqual(TEXT("应只分离出 2 块（左塔上半截 + 完好底座含右塔）"), Results.Num(), 2);

	for (const FSlicedPieceResult& Piece : Results)
	{
		TestTrue(TEXT("包含未切穿右塔的残余主块也必须自动愈合为严格封闭流形"), Piece.Mesh.IsClosed());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashDeterminismAndNetSerializeTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.DeterminismAndNetSerialize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashDeterminismAndNetSerializeTest::RunTest(const FString& Parameters)
{
	const FVector HalfExtents(250.0, 250.0, 600.0);
	UE::Geometry::FDynamicMesh3 ServerMesh;
	UE::Geometry::FDynamicMesh3 ClientMesh;
	BuildGroundedBoxMesh(HalfExtents, ServerMesh);
	BuildGroundedBoxMesh(HalfExtents, ClientMesh);

	const FMeshSliceSolverConfig Config = MakeDefaultTestConfig();
	const double BaseArea = (HalfExtents.X * 2.0) * (HalfExtents.Y * 2.0);

	// 构造非对齐世界空间斩击（起点位于旋转建筑前侧入射前沿，带随机斜角）
	FWorldBoundedSlash WorldSlash;
	WorldSlash.CutOrigin = FVector(-60.0, -150.0, 712.34);
	WorldSlash.PlaneNormal = FVector(0.18, -0.42, 0.89).GetSafeNormal();
	WorldSlash.CutForward = FVector::CrossProduct(FVector::RightVector, WorldSlash.PlaneNormal).GetSafeNormal();
	WorldSlash.HalfWidthCm = 913.6f;
	WorldSlash.DepthCm = 987.4f;

	const FTransform BuildingWorldTransform(FRotator(0.0, 33.5, 0.0), FVector(300.0, -150.0, 10.0));
	FBoundedSliceRequest ServerReq;
	const bool bTransformed = FMeshSliceSolver::TransformWorldSlashToLocalRequest(WorldSlash, BuildingWorldTransform, ServerReq);
	TestTrue(TEXT("世界空间斩击应成功转换至局部量化请求"), bTransformed);

	// 通过 NetSerialize 往返模拟服务端 -> 客户端网络传输
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	bool bWriteSuccess = false;
	ServerReq.NetSerialize(Writer, nullptr, bWriteSuccess);
	TestTrue(TEXT("FBoundedSliceRequest 序列化应成功"), bWriteSuccess);

	FBoundedSliceRequest ClientReq;
	FMemoryReader Reader(Bytes);
	bool bReadSuccess = false;
	ClientReq.NetSerialize(Reader, nullptr, bReadSuccess);
	TestTrue(TEXT("FBoundedSliceRequest 反序列化应成功"), bReadSuccess);

	TArray<FSlicedPieceResult> ServerResults;
	TArray<FSlicedPieceResult> ClientResults;
	const bool bServerCut = FMeshSliceSolver::ExecuteBoundedSlice(ServerMesh, 0, true, 0.0, BaseArea, ServerReq, Config, ServerResults);
	const bool bClientCut = FMeshSliceSolver::ExecuteBoundedSlice(ClientMesh, 0, true, 0.0, BaseArea, ClientReq, Config, ClientResults);

	TestTrue(TEXT("服务端应切割成功"), bServerCut);
	TestEqual(TEXT("服务端与客户端切割成败必须一致"), bServerCut, bClientCut);
	TestEqual(TEXT("服务端与客户端子块数量必须一致"), ServerResults.Num(), ClientResults.Num());

	for (int32 i = 0; i < FMath::Min(ServerResults.Num(), ClientResults.Num()); ++i)
	{
		TestEqual(TEXT("同序号子块分级必须一致"), ServerResults[i].Grade, ClientResults[i].Grade);
		TestEqual(TEXT("同序号子块锚定态必须一致"), ServerResults[i].bIsAnchored, ClientResults[i].bIsAnchored);
		TestEqual(TEXT("同序号子块位图编码必须一致"), ServerResults[i].EncodeStateBits(), ClientResults[i].EncodeStateBits());
		TestTrue(TEXT("同序号子块体积必须高度一致"), FMath::IsNearlyEqual(ServerResults[i].VolumeCm3, ClientResults[i].VolumeCm3, 1.0));
		TestTrue(TEXT("同序号子块质心必须高度一致"), ServerResults[i].LocalCenter.Equals(ClientResults[i].LocalCenter, 0.05));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSukunaSlashBuildingActorIntegrationTest,
	"YanGame.ShinjukuShowdown.SukunaSlash.BuildingActorIntegration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSukunaSlashBuildingActorIntegrationTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateSukunaSlashTestWorld();
	TestNotNull(TEXT("应成功创建自动化测试世界"), World);
	if (World == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		DestroySukunaSlashTestWorld(World);
	};

	USliceableBuildingProfile* Profile = NewObject<USliceableBuildingProfile>(World);
	Profile->MinInteractiveVolumeCm3 = 20000000.0; // 20 m³
	Profile->MinInteractiveThicknessCm = 40.0;
	Profile->MaxSliceGeneration = 3;
	Profile->SlideDelaySeconds = 0.0f; // 单测关闭延迟，立即校验物理状态
	Profile->AnchorHeightCm = 25.0;

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASliceableBuildingActor* Building = World->SpawnActor<ASliceableBuildingActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	TestNotNull(TEXT("应成功生成可斩击建筑 Actor"), Building);
	if (Building == nullptr)
	{
		return false;
	}

	Building->bUseAsyncSlicing = false;
	Building->InitializeProceduralBoxForTest(FVector(200.0, 200.0, 500.0), Profile);
	TestTrue(TEXT("初始化后的建筑应具备可斩击资格"), Building->CanBeSliced());
	TestEqual(TEXT("初始切割日志数应为 0"), Building->GetAppliedOperationCount(), 0);

	// 1. 浅斩未切穿 -> 完全无效，日志不变、无动态子块
	{
		FWorldBoundedSlash ShallowSlash;
		ShallowSlash.CutOrigin = FVector(-200.0, 0.0, 500.0);
		ShallowSlash.PlaneNormal = FVector::UpVector;
		ShallowSlash.CutForward = FVector::ForwardVector;
		ShallowSlash.HalfWidthCm = 500.0f;
		ShallowSlash.DepthCm = 150.0f;

		Building->TrySubmitWorldSlice(ShallowSlash);
		TestEqual(TEXT("浅斩未切穿后切割日志必须仍为 0"), Building->GetAppliedOperationCount(), 0);
	}

	// 2. 连地竖劈 -> 两半仍锚定，完全无效
	{
		FWorldBoundedSlash VerticalSlash;
		VerticalSlash.CutOrigin = FVector(-200.0, 0.0, 500.0);
		VerticalSlash.PlaneNormal = FVector::RightVector;
		VerticalSlash.CutForward = FVector::ForwardVector;
		VerticalSlash.HalfWidthCm = 800.0f;
		VerticalSlash.DepthCm = 600.0f;

		Building->TrySubmitWorldSlice(VerticalSlash);
		TestEqual(TEXT("未脱离地基的竖劈后切割日志必须仍为 0"), Building->GetAppliedOperationCount(), 0);
	}

	// 3. 有效横斩中段 -> 日志 +1，生成 1 个可再切的 Interactive 脱离大块，底座仍保留碰撞且可切
	{
		FWorldBoundedSlash MidSlash;
		MidSlash.CutOrigin = FVector(-200.0, 0.0, 500.0);
		MidSlash.PlaneNormal = FVector::UpVector;
		MidSlash.CutForward = FVector::ForwardVector;
		MidSlash.HalfWidthCm = 600.0f;
		MidSlash.DepthCm = 600.0f;

		Building->TrySubmitWorldSlice(MidSlash);
		TestEqual(TEXT("有效中段横斩后切割日志应为 1"), Building->GetAppliedOperationCount(), 1);

		TArray<ASliceableBuildingPieceActor*> Pieces;
		Building->GetActiveDynamicPieces(Pieces);
		TestEqual(TEXT("中段横斩应生成 1 个脱离地基的大块刚体 Actor"), Pieces.Num(), 1);

		if (Pieces.Num() == 1)
		{
			ASliceableBuildingPieceActor* UpperPiece = Pieces[0];
			TestTrue(TEXT("大块应保留可再斩击资格"), UpperPiece->CanBeSliced());
			TestTrue(TEXT("大块碰撞应处于启用状态"), UpperPiece->GetDynamicMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics);
			TestEqual(TEXT("大块应显式阻挡 Pawn 通道"), UpperPiece->GetDynamicMeshComponent()->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);

			// 4. 对切下来的大块再次递归竖劈（大块已脱离地基，应成功分成 2 块）
			FWorldBoundedSlash RecursiveSlash;
			RecursiveSlash.CutOrigin = UpperPiece->GetActorTransform().TransformPosition(FVector(-200.0, 0.0, 750.0));
			RecursiveSlash.PlaneNormal = UpperPiece->GetActorTransform().TransformVectorNoScale(FVector::RightVector).GetSafeNormal();
			RecursiveSlash.CutForward = UpperPiece->GetActorTransform().TransformVectorNoScale(FVector::ForwardVector).GetSafeNormal();
			RecursiveSlash.HalfWidthCm = 600.0f;
			RecursiveSlash.DepthCm = 600.0f;

			UpperPiece->TrySubmitWorldSlice(RecursiveSlash);
			TestEqual(TEXT("对脱离大块二次竖劈后切割日志应为 2"), Building->GetAppliedOperationCount(), 2);

			TArray<ASliceableBuildingPieceActor*> SecondGenPieces;
			Building->GetActiveDynamicPieces(SecondGenPieces);
			TestEqual(TEXT("二次竖劈应产出 2 个新大块刚体"), SecondGenPieces.Num(), 2);
		}
	}

	// 5. 削掉底座顶上一片极薄碎块（厚度 20cm < 40cm）-> 日志 +1，小块降级为 Debris（不产生服务端 PieceActor、客户端无碰撞视觉碎屑）
	{
		TArray<ASliceableBuildingPieceActor*> BeforePieces;
		Building->GetActiveDynamicPieces(BeforePieces);
		const int32 PieceCountBefore = BeforePieces.Num();

		FWorldBoundedSlash ThinChipSlash;
		ThinChipSlash.CutOrigin = FVector(-200.0, 0.0, 480.0);
		ThinChipSlash.PlaneNormal = FVector::UpVector;
		ThinChipSlash.CutForward = FVector::ForwardVector;
		ThinChipSlash.HalfWidthCm = 600.0f;
		ThinChipSlash.DepthCm = 600.0f;

		Building->TrySubmitWorldSlice(ThinChipSlash);
		TestEqual(TEXT("削薄片后切割日志应为 3"), Building->GetAppliedOperationCount(), 3);

		TArray<ASliceableBuildingPieceActor*> AfterPieces;
		Building->GetActiveDynamicPieces(AfterPieces);
		TestEqual(TEXT("降级为 Debris 的小块不应新增服务端 Interactive 刚体 Actor"), AfterPieces.Num(), PieceCountBefore);
		TestTrue(TEXT("客户端应生成至少 1 个无碰撞视觉 Debris 碎屑"), Building->GetActiveDebrisVisualCount() >= 1);
	}

	return true;
}

#endif
