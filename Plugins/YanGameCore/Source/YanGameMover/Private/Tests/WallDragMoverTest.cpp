#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Components/BoxComponent.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "MoverComponent.h"
#include "MovementMode.h"
#include "MovementModeTransition.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanBlinkToMove.h"
#include "MoverLayeredMove/YanNoLandingMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/ChaosWallDragCarryMode.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "YanChaosMoverBackend.h"
#include "YanChaosMoverSimulation.h"

namespace WallDragMoverTestHelper
{
	struct FScopedTestWorld
	{
		UWorld* World = nullptr;
		TArray<AActor*> SpawnedActors;

		explicit FScopedTestWorld(const FName WorldName = FName(TEXT("WallDragMoverTestWorld")))
		{
			const UWorld::InitializationValues InitValues = UWorld::InitializationValues()
				.ShouldSimulatePhysics(false)
				.AllowAudioPlayback(false)
				.RequiresHitProxies(false)
				.CreatePhysicsScene(true)
				.CreateNavigation(false)
				.CreateAISystem(false);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, WorldName, nullptr, /*bAddToRoot=*/true, EShaderPlatform::SP_NumPlatforms, &InitValues);
			if (World)
			{
				World->InitializeActorsForPlay(FURL());
			}
		}

		~FScopedTestWorld()
		{
			SpawnedActors.Reset();
			if (World)
			{
				World->RemoveFromRoot();
				World->DestroyWorld(false);
				World = nullptr;
			}
		}

		static void DisableActorCollision(AActor* Actor)
		{
			if (UPrimitiveComponent* RootPrim = Actor ? Cast<UPrimitiveComponent>(Actor->GetRootComponent()) : nullptr)
			{
				RootPrim->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
		}

		AActor* SpawnBoxWall(const FVector& Center, const FVector& BoxExtent, const FRotator& Rotation = FRotator::ZeroRotator, ECollisionChannel ObjectChannel = ECC_WorldStatic)
		{
			if (!World)
			{
				return nullptr;
			}
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Center, Rotation, Params);
			if (!Actor)
			{
				return nullptr;
			}
			UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
			Box->SetBoxExtent(BoxExtent, /*bUpdateOverlaps=*/false);
			Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			Box->SetCollisionObjectType(ObjectChannel);
			Box->SetCollisionResponseToAllChannels(ECR_Block);
			Actor->SetRootComponent(Box);
			Box->SetWorldLocationAndRotation(Center, Rotation);
			Box->RegisterComponent();
			SpawnedActors.Add(Actor);
			return Actor;
		}
	};

	FMoverTickStartData MakeStartData(const FVector& Location, const FRotator& Rotation = FRotator::ZeroRotator, const FVector& Velocity = FVector::ZeroVector)
	{
		FMoverTickStartData Start;
		Start.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>()
			.SetTransforms_WorldSpace(Location, Rotation, Velocity, FVector::ZeroVector);
		return Start;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragSurfaceClassifyAndSupportTest,
	"YanGame.Mover.WallDrag.SurfaceClassifyAndSupport",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragSurfaceClassifyAndSupportTest::RunTest(const FString& Parameters)
{
	// 表面法线倾角分类：覆盖竖直墙、斜墙、边界相等、地面、天花板及退化零向量
	TestEqual(TEXT("竖直墙法线判为 Wall"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, 1.0, 0.0)), ESurfaceDragType::Wall);
	TestEqual(TEXT("上倾斜墙判为 Wall"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, 0.866, 0.5)), ESurfaceDragType::Wall);
	TestEqual(TEXT("微倒悬斜墙判为 Wall"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, 0.954, -0.3)), ESurfaceDragType::Wall);
	TestEqual(TEXT("地面阈值边界判为 Wall"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, FMath::Sqrt(1.0 - 0.65 * 0.65), 0.65)), ESurfaceDragType::Wall);
	TestEqual(TEXT("天花板阈值边界判为 Wall"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, FMath::Sqrt(1.0 - 0.45 * 0.45), -0.45)), ESurfaceDragType::Wall);
	TestEqual(TEXT("缓坡超过地面阈值判为 Ground"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, 0.74, 0.67)), ESurfaceDragType::Ground);
	TestEqual(TEXT("水平地面判为 Ground"), WallDragSurface::ClassifySurfaceNormal(FVector::UpVector), ESurfaceDragType::Ground);
	TestEqual(TEXT("过陡倒悬判为 Ceiling"), WallDragSurface::ClassifySurfaceNormal(FVector(0.0, 0.88, -0.47)), ESurfaceDragType::Ceiling);
	TestEqual(TEXT("纯天花板判为 Ceiling"), WallDragSurface::ClassifySurfaceNormal(FVector::DownVector), ESurfaceDragType::Ceiling);
	TestEqual(TEXT("零法线退化判为 Ceiling"), WallDragSurface::ClassifySurfaceNormal(FVector::ZeroVector), ESurfaceDragType::Ceiling);

	// 任意倾角下的解析胶囊支撑距：d_support(N) = R + (H - R) * |Nz| + Clearance
	constexpr float Radius = 34.0f;
	constexpr float HalfHeight = 90.0f;
	constexpr float Clearance = 5.0f;
	constexpr float CylinderHalfHeight = HalfHeight - Radius;

	TestEqual(TEXT("竖直墙退化为 R + Clearance"),
		WallDragSurface::ComputeCapsuleSupportDistance(Radius, HalfHeight, FVector(0.0, 1.0, 0.0), Clearance),
		Radius + Clearance, 1e-4f);
	TestEqual(TEXT("水平地面退化为 H + Clearance"),
		WallDragSurface::ComputeCapsuleSupportDistance(Radius, HalfHeight, FVector::UpVector, Clearance),
		HalfHeight + Clearance, 1e-4f);
	TestEqual(TEXT("45 度斜墙补足端盖外扩量"),
		WallDragSurface::ComputeCapsuleSupportDistance(Radius, HalfHeight, FVector(0.0, 1.0, 1.0), Clearance),
		Radius + CylinderHalfHeight * UE_INV_SQRT_2 + Clearance, 1e-3f);

	// 全倾角几何零穿模校验：竖直胶囊上下半球心到平面的最小距离必须精确等于 R + Clearance
	for (int32 AngleDeg = 0; AngleDeg <= 180; AngleDeg += 10)
	{
		const double Rad = FMath::DegreesToRadians(static_cast<double>(AngleDeg));
		const FVector Normal(0.0, FMath::Sin(Rad), FMath::Cos(Rad));
		const float SupportDist = WallDragSurface::ComputeCapsuleSupportDistance(Radius, HalfHeight, Normal, Clearance);
		const FVector CapsuleCenter = Normal * SupportDist;
		const FVector TopHemisphere = CapsuleCenter + FVector(0.0, 0.0, CylinderHalfHeight);
		const FVector BottomHemisphere = CapsuleCenter - FVector(0.0, 0.0, CylinderHalfHeight);
		const double MinSurfaceGap = FMath::Min(
			FVector::DotProduct(TopHemisphere, Normal) - Radius,
			FVector::DotProduct(BottomHemisphere, Normal) - Radius);
		TestEqual(FString::Printf(TEXT("倾角 %d 度下胶囊最小离面间隙等于 Clearance"), AngleDeg),
			MinSurfaceGap, static_cast<double>(Clearance), 1e-3);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragSurfaceFrameAndPolylineTest,
	"YanGame.Mover.WallDrag.SurfaceFrameAndPolyline",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragSurfaceFrameAndPolylineTest::RunTest(const FString& Parameters)
{
	// 3D 正交标架：斜墙与斜坡
	{
		const FVector SlopedNormal = FVector(0.0, 1.0, 1.0).GetSafeNormal();
		const FVector DiagonalTangent = FVector(1.0, 0.2, -0.2).GetSafeNormal();
		FVector T, N, B;
		TestTrue(TEXT("斜墙标架构造成功"), WallDragSurface::ComputeSurfaceFrame(DiagonalTangent, SlopedNormal, T, N, B));
		TestEqual(TEXT("T 为单位向量"), T.Size(), 1.0, 1e-5);
		TestEqual(TEXT("N 为单位向量"), N.Size(), 1.0, 1e-5);
		TestEqual(TEXT("B 为单位向量"), B.Size(), 1.0, 1e-5);
		TestEqual(TEXT("T 与 N 正交"), FVector::DotProduct(T, N), 0.0, 1e-5);
		TestEqual(TEXT("T 与 B 正交"), FVector::DotProduct(T, B), 0.0, 1e-5);
		TestEqual(TEXT("N 与 B 正交"), FVector::DotProduct(N, B), 0.0, 1e-5);
		TestTrue(TEXT("正交化后的法线与原法线同侧"), FVector::DotProduct(N, SlopedNormal) > 0.0);
	}

	// 退化情形：切线与法线平行时仍应输出合法单位正交基，不含 NaN
	{
		FVector T, N, B;
		TestTrue(TEXT("切线平行法线时兜底成功"), WallDragSurface::ComputeSurfaceFrame(FVector::UpVector, FVector::UpVector, T, N, B));
		TestFalse(TEXT("标架不含 NaN"), T.ContainsNaN() || N.ContainsNaN() || B.ContainsNaN());
		TestEqual(TEXT("退化兜底 T·N = 0"), FVector::DotProduct(T, N), 0.0, 1e-5);
		TestEqual(TEXT("退化兜底 N·B = 0"), FVector::DotProduct(N, B), 0.0, 1e-5);
	}

	// 3D 表面折线插值与偏移换算
	TArray<FWallDragSurfacePoint> SurfacePath;
	SurfacePath.Add({FVector(0.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0)});
	SurfacePath.Add({FVector(100.0, 0.0, 50.0), FVector(0.0, 0.8, 0.6).GetSafeNormal()});
	SurfacePath.Add({FVector(200.0, 100.0, 50.0), FVector(-1.0, 1.0, 0.0).GetSafeNormal()});

	const double TotalLength = YanWallGrindPath::ComputeTotalLength(SurfacePath);
	const double ExpectedLength = FVector::Distance(SurfacePath[0].Location, SurfacePath[1].Location)
		+ FVector::Distance(SurfacePath[1].Location, SurfacePath[2].Location);
	TestEqual(TEXT("3D 折线总弧长"), TotalLength, ExpectedLength, 1e-4);

	FVector EvalLocation, EvalTangent, EvalNormal;
	TestTrue(TEXT("3D 折线中段求值成功"), YanWallGrindPath::EvaluateSurfaceAtDistance(SurfacePath, ExpectedLength * 0.25, EvalLocation, EvalTangent, EvalNormal));
	TestEqual(TEXT("插值切线与插值法线正交"), FVector::DotProduct(EvalTangent, EvalNormal), 0.0, 1e-4);
	TestTrue(TEXT("斜向折线支持 3D Z 轴上升"), EvalLocation.Z > 10.0);

	const FVector WorldOffset = YanWallGrindPath::TransformSurfaceFrameOffset(EvalTangent, EvalNormal, FVector(10.0, 45.0, 0.0));
	TestEqual(TEXT("偏移在切线方向的投影"), FVector::DotProduct(WorldOffset, EvalTangent), 10.0, 1e-3);
	TestEqual(TEXT("偏移在表面外法线方向的投影"), FVector::DotProduct(WorldOffset, EvalNormal), 45.0, 1e-3);

	// 不平墙面法线低通平滑：交替尖刺法线经平滑后方差显著收敛
	TArray<FWallDragSurfacePoint> BumpyPath;
	for (int32 Index = 0; Index < 7; ++Index)
	{
		const double Spike = (Index % 2 == 0) ? 0.35 : -0.35;
		BumpyPath.Add({FVector(Index * 60.0, 0.0, 0.0), FVector(Spike, 1.0, 0.0).GetSafeNormal()});
	}
	const double PreSmoothJitter = FMath::Abs(BumpyPath[3].SurfaceNormal.X);
	YanWallGrindPath::SmoothSurfaceNormals(BumpyPath, /*Iterations=*/2, /*NeighborWeight=*/0.25f);
	const double PostSmoothJitter = FMath::Abs(BumpyPath[3].SurfaceNormal.X);
	TestTrue(TEXT("平滑后中段法线尖刺明显收敛"), PostSmoothJitter < PreSmoothJitter * 0.5);
	for (const FWallDragSurfacePoint& Point : BumpyPath)
	{
		TestEqual(TEXT("平滑后每个法线仍为单位向量"), Point.SurfaceNormal.Size(), 1.0, 1e-4);
	}

	// FWallDragSurfacePoint 网络量化序列化往返
	FWallDragSurfacePoint OriginalPoint{FVector(1234.5, -567.25, 89.75), FVector(0.3, 0.7, 0.648).GetSafeNormal()};
	FBitWriter Writer(256, /*bAllowResize=*/true);
	OriginalPoint.NetSerialize(Writer);
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FWallDragSurfacePoint RestoredPoint;
	RestoredPoint.NetSerialize(Reader);
	TestFalse(TEXT("表面点序列化无错误"), Writer.IsError() || Reader.IsError());
	TestTrue(TEXT("表面点位置在量化精度内还原"), RestoredPoint.Location.Equals(OriginalPoint.Location, 0.25));
	TestTrue(TEXT("表面点法线在量化精度内还原"), RestoredPoint.SurfaceNormal.Equals(OriginalPoint.SurfaceNormal, 0.02));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragSurfaceTraceGeometryTest,
	"YanGame.Mover.WallDrag.SurfaceTraceGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragSurfaceTraceGeometryTest::RunTest(const FString& Parameters)
{
	WallDragMoverTestHelper::FScopedTestWorld Env;
	if (!TestNotNull(TEXT("测试世界创建成功"), Env.World))
	{
		return false;
	}

	FWallDragSurfaceTraceParams BaseParams;
	BaseParams.SphereRadius = 24.0f;
	BaseParams.ProbeDistance = 180.0f;
	BaseParams.CapsuleRadius = 34.0f;
	BaseParams.CapsuleHalfHeight = 90.0f;
	BaseParams.SurfaceClearance = 5.0f;
	BaseParams.StepDistance = 60.0f;
	BaseParams.MaxDistance = 600.0f;
	BaseParams.MaxPoints = 24;
	BaseParams.MaxGapBridgeDistance = 110.0f;
	BaseParams.MaxConvexStepDegrees = 35.0f;
	BaseParams.MaxConcaveCornerDegrees = 45.0f;

	// 1. 窗洞桥接：80cm 缺口可桥接，220cm 大缺口在尽头截断并标记 bEndedAtGap
	{
		// 墙位于 Y = -10，面向 +Y；第一段 X=[0..240]，缺口 X=(240..320) 宽 80cm，第二段 X=[320..620]
		AActor* Seg1 = Env.SpawnBoxWall(FVector(120.0, -20.0, 150.0), FVector(120.0, 10.0, 200.0));
		AActor* Seg2 = Env.SpawnBoxWall(FVector(470.0, -20.0, 150.0), FVector(150.0, 10.0, 200.0));

		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(40.0, 45.0, 150.0),
			FVector(1000.0, -400.0, 0.0),
			FVector(1.0, 0.0, 0.0),
			BaseParams,
			{},
			Result);
		TestTrue(TEXT("含 80cm 窗洞的墙面采样成功"), bTraced);
		TestEqual(TEXT("竖直墙分类为 Wall"), Result.SurfaceType, ESurfaceDragType::Wall);
		TestTrue(TEXT("桥接 80cm 窗洞后路径延伸至第二段墙面"), Result.SurfacePath.Num() >= 2 && Result.SurfacePath.Last().Location.X > 360.0);

		Env.DisableActorCollision(Seg1);
		Env.DisableActorCollision(Seg2);
	}

	{
		// 仅保留短墙 X=[0..200]，后方完全悬空 -> 应触发 bEndedAtGap
		AActor* ShortWall = Env.SpawnBoxWall(FVector(100.0, -20.0, 150.0), FVector(100.0, 10.0, 200.0));
		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(40.0, 45.0, 150.0),
			FVector(1000.0, -400.0, 0.0),
			FVector(1.0, 0.0, 0.0),
			BaseParams,
			{},
			Result);
		TestTrue(TEXT("短墙采样成功"), bTraced);
		TestTrue(TEXT("墙面到尽头标记 bEndedAtGap"), Result.bEndedAtGap);
		TestTrue(TEXT("路径在墙尽头附近收尾"), Result.SurfacePath.Last().Location.X < 260.0);
		Env.DisableActorCollision(ShortWall);
	}

	// 2. 内凹急转障碍截断：主墙沿 X，X=260 处有垂直挡墙阻断前路
	{
		AActor* MainWall = Env.SpawnBoxWall(FVector(200.0, -20.0, 150.0), FVector(200.0, 10.0, 200.0));
		AActor* CornerBlock = Env.SpawnBoxWall(FVector(270.0, 100.0, 150.0), FVector(10.0, 120.0, 200.0));
		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(40.0, 45.0, 150.0),
			FVector(1000.0, -400.0, 0.0),
			FVector(1.0, 0.0, 0.0),
			BaseParams,
			{},
			Result);
		TestTrue(TEXT("带内凹障碍墙面采样成功"), bTraced);
		TestTrue(TEXT("内凹障碍标记 bEndedAtObstacle"), Result.bEndedAtObstacle);
		TestTrue(TEXT("折线在障碍前安全截断"), Result.SurfacePath.Last().Location.X < 255.0);
		Env.DisableActorCollision(MainWall);
		Env.DisableActorCollision(CornerBlock);
	}

	// 3. 斜坡地面 + 可破坏通道：分类为 Ground 且精确按 H + Clearance 贴合
	{
		AActor* DestructibleRamp = Env.SpawnBoxWall(FVector(300.0, 0.0, 0.0), FVector(400.0, 200.0, 10.0), FRotator(15.0, 0.0, 0.0), ECC_Destructible);
		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(150.0, 0.0, 70.0),
			FVector(900.0, 0.0, -700.0),
			FVector(1.0, 0.0, 0.0),
			BaseParams,
			{},
			Result);
		TestTrue(TEXT("可破坏通道斜坡地面采样成功"), bTraced);
		TestEqual(TEXT("15 度斜坡判为 Ground"), Result.SurfaceType, ESurfaceDragType::Ground);
		TestTrue(TEXT("斜坡折线沿坡度爬升"), Result.SurfacePath.Num() >= 2 && Result.SurfacePath.Last().Location.Z > Result.SurfacePath[0].Location.Z + 20.0);
		Env.DisableActorCollision(DestructibleRamp);
	}

	// 4. 倒悬天花板：命中后分类为 Ceiling 且拒绝生成摩擦路径
	{
		AActor* CeilingSlab = Env.SpawnBoxWall(FVector(200.0, 0.0, 300.0), FVector(300.0, 300.0, 10.0));
		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(100.0, 0.0, 200.0),
			FVector(400.0, 0.0, 900.0),
			FVector(1.0, 0.0, 0.0),
			BaseParams,
			{},
			Result);
		TestFalse(TEXT("倒悬天花板不生成贴面折线"), bTraced);
		TestEqual(TEXT("天花板返回 Ceiling 分类"), Result.SurfaceType, ESurfaceDragType::Ceiling);
		Env.DisableActorCollision(CeilingSlab);
	}

	// 5. 正面垂直撞击长墙 + MinEntrySpeed 保底：切向投影接近零时仍应按保底初速采样完整长折线
	{
		AActor* LongWall = Env.SpawnBoxWall(FVector(200.0, 600.0, 150.0), FVector(20.0, 1200.0, 200.0));
		FWallDragSurfaceTraceParams HeadOnParams = BaseParams;
		HeadOnParams.MinEntrySpeed = 950.0f;
		HeadOnParams.Deceleration = 320.0f;
		HeadOnParams.StepDistance = 60.0f;
		HeadOnParams.MaxPoints = 24;
		FWallDragSurfaceTraceResult Result;
		const bool bTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(80.0, 0.0, 150.0),
			FVector(1400.0, 0.001, 0.0),
			FVector(0.0, 1.0, 0.0),
			HeadOnParams,
			{},
			Result);
		TestTrue(TEXT("正面垂直撞墙按保底初速采样成功"), bTraced);
		TestEqual(TEXT("保底初速生效"), Result.EntrySpeed, 950.0f);
		TestTrue(TEXT("正面垂直撞墙折线采样点数充足"), Result.SurfacePath.Num() >= 12);
		TestTrue(TEXT("正面垂直撞墙折线覆盖足够滑行距离"), YanWallGrindPath::ComputeTotalLength(Result.SurfacePath) >= 600.0);

		// 5b. 带微重力/微俯仰的正面直撞：切向投影不应把微小 Z 漂移放大为垂直砸地或冲天
		FWallDragSurfaceTraceResult DriftResult;
		const bool bDriftTraced = UMoverTargetingLibrary::TraceWallDragSurfacePath(
			Env.World,
			FVector(80.0, 0.0, 150.0),
			FVector(1400.0, 0.0, -90.0),
			FVector(0.0, 1.0, 0.0),
			HeadOnParams,
			{},
			DriftResult);
		TestTrue(TEXT("带微重力正面撞墙采样成功"), bDriftTraced);
		TestTrue(TEXT("带微重力正面撞墙采用水平回退切线而非俯冲"),
			FMath::Abs(DriftResult.InitialTangent.Z) < 0.15 && DriftResult.InitialTangent.Y > 0.95);
		TestTrue(TEXT("带微重力正面撞墙折线采样点数充足"), DriftResult.SurfacePath.Num() >= 12);
		Env.DisableActorCollision(LongWall);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragWallGrind3DMoveTest,
	"YanGame.Mover.WallDrag.WallGrind3DMove",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragWallGrind3DMoveTest::RunTest(const FString& Parameters)
{
	FYanLayeredMove_WallGrind Move;
	Move.SessionId = 42;
	Move.bIsAttacker = true;
	Move.SurfaceType = ESurfaceDragType::Wall;
	Move.SurfacePath = {
		{FVector(0.0, 0.0, 100.0), FVector(0.0, 1.0, 0.25).GetSafeNormal()},
		{FVector(500.0, 0.0, 200.0), FVector(0.0, 1.0, 0.25).GetSafeNormal()},
		{FVector(1000.0, 0.0, 300.0), FVector(0.0, 1.0, 0.25).GetSafeNormal()}
	};
	Move.StartLocation = FVector(0.0, 50.0, 100.0);
	Move.PathFrameOffset = FVector(0.0, 50.0, 0.0);
	Move.EntrySpeed = 1000.0f;
	Move.Deceleration = 200.0f;
	Move.MaxGrindDurationSeconds = 0.6f; // 自然耗时 > 1s，受硬上限 0.6s 截断
	Move.StartSimTimeMs = 1000.0;
	Move.GrindStartSimTimeMs = 1000.0;
	Move.PullDurationMs = 0.0f;

	TestEqual(TEXT("最大时长硬上限生效"), Move.ComputeEffectiveDurationSeconds(), 0.6, 1e-5);

	// 序列化往返保留 3D 表面点与新字段
	FBitWriter Writer(4096, /*bAllowResize=*/true);
	Move.NetSerialize(Writer);
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FYanLayeredMove_WallGrind Restored;
	Restored.NetSerialize(Reader);
	TestFalse(TEXT("3D WallGrind Move 序列化无错误"), Writer.IsError() || Reader.IsError());
	TestEqual(TEXT("保留 3D 表面点数量"), Restored.SurfacePath.Num(), 3);
	TestEqual(TEXT("保留表面类型"), Restored.SurfaceType, ESurfaceDragType::Wall);
	TestEqual(TEXT("保留最大时长上限"), Restored.MaxGrindDurationSeconds, 0.6f, 1e-4f);
	TestTrue(TEXT("保留攻方角色标志"), Restored.bIsAttacker);

	// 在有效时长内产生 3D 沿面速度；超过硬上限后停止
	FMoverTickStartData Start = WallDragMoverTestHelper::MakeStartData(FVector(0.0, 50.0, 100.0));
	FMoverTimeStep TimeStep;
	TimeStep.StepMs = 16.0f;
	TimeStep.BaseSimTimeMs = 1200.0; // GrindElapsed = 0.2s < 0.6s
	FProposedMove Proposed;
	TestTrue(TEXT("有效时长内生成 3D 沿面移动"), Restored.GenerateMove_Async(Start, TimeStep, nullptr, Proposed));
	TestTrue(TEXT("3D 沿面移动包含正向 X 与上升 Z 分量"), Proposed.LinearVelocity.X > 100.0 && Proposed.LinearVelocity.Z > 10.0);

	TimeStep.BaseSimTimeMs = 1650.0; // GrindElapsed = 0.65s > 0.6s
	TestFalse(TEXT("超过 MaxGrindDurationSeconds 后自动终止"), Restored.GenerateMove_Async(Start, TimeStep, nullptr, Proposed));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCarryModeAndAirControlTest,
	"YanGame.Mover.WallDrag.CarryModeAndAirControl",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragCarryModeAndAirControlTest::RunTest(const FString& Parameters)
{
	FWallDragCarryParams Params;
	Params.CarrySpeed = 1400.0f;
	Params.CarryAirControlRatio = 0.5f;
	Params.MaxCarryTurnRateDegPerSec = 120.0f;
	Params.MaxTotalSteerAngleDegrees = 60.0f;
	Params.MaxPitchDegrees = 30.0f;
	Params.MaxCarryDurationSeconds = 1.5f;
	Params.VictimFollowMaxSpeed = 2200.0f;
	Params.SnapshotExtrapolationMaxSeconds = 0.1f;

	const FVector InitialDir = FVector::ForwardVector;

	// 1. 横向输入受 CarryAirControlRatio 与角速度上限约束
	{
		const FVector Steered = UChaosWallDragCarryMode::ComputeSteeredCarryDirection(
			InitialDir, InitialDir, FVector::RightVector, FRotator::ZeroRotator, Params, 0.1f);
		const float TurnedYaw = FRotator::NormalizeAxis(Steered.Rotation().Yaw);
		// 期望单步偏转：1.0 * 0.5 * 120 * 0.1 = 6 度
		TestEqual(TEXT("单步横向空控偏转角精确受 Ratio 与角速度约束"), TurnedYaw, 6.0f, 0.15f);
	}

	// 2. 持续右转 3 秒不得超过 MaxTotalSteerAngleDegrees（60 度）
	{
		FVector CurrentDir = InitialDir;
		for (int32 Step = 0; Step < 300; ++Step)
		{
			const FVector RightOfCurrent = FVector::CrossProduct(FVector::UpVector, CurrentDir.GetSafeNormal2D()).GetSafeNormal();
			CurrentDir = UChaosWallDragCarryMode::ComputeSteeredCarryDirection(
				InitialDir, CurrentDir, RightOfCurrent, FRotator::ZeroRotator, Params, 0.01f);
		}
		const float FinalYaw = FRotator::NormalizeAxis(CurrentDir.Rotation().Yaw);
		TestEqual(TEXT("总偏转角严格钳制在 MaxTotalSteerAngleDegrees"), FinalYaw, 60.0f, 0.25f);
	}

	// 3. 后退输入不减速、不掉头
	{
		const FVector AfterBackward = UChaosWallDragCarryMode::ComputeSteeredCarryDirection(
			InitialDir, InitialDir, -InitialDir, FRotator::ZeroRotator, Params, 0.1f);
		TestTrue(TEXT("后退输入被忽略，保持原方向"), AfterBackward.Equals(InitialDir, 1e-4));
	}

	// 4. 俯仰角受 MaxPitchDegrees 钳制
	{
		FVector CurrentDir = InitialDir;
		for (int32 Step = 0; Step < 200; ++Step)
		{
			CurrentDir = UChaosWallDragCarryMode::ComputeSteeredCarryDirection(
				InitialDir, CurrentDir, FVector::ZeroVector, FRotator(-80.0f, 0.0f, 0.0f), Params, 0.02f);
		}
		const float FinalPitch = FRotator::NormalizeAxis(CurrentDir.Rotation().Pitch);
		TestEqual(TEXT("下压俯仰角钳制在 -MaxPitchDegrees"), FinalPitch, -30.0f, 0.5f);
	}

	// 5. FWallDragCarryControlEffect 写入、刷新、结束与序列化往返
	{
		FMoverTimeStep TimeStep;
		TimeStep.BaseSimTimeMs = 1000.0;
		TimeStep.StepMs = 16.0f;
		FApplyMovementEffectParams_Async EffectParams{};
		EffectParams.TimeStep = &TimeStep;

		FMoverSyncState SyncState = WallDragMoverTestHelper::MakeStartData(FVector::ZeroVector).SyncState;
		FWallDragCarryControlEffect StartEffect;
		StartEffect.SessionId = 99;
		StartEffect.Role = EWallDragCarryRole::Victim;
		StartEffect.UpdateSequence = 1;
		StartEffect.TargetAnchorLocation = FVector(100.0, 0.0, 50.0);
		StartEffect.TargetAnchorVelocity = FVector(1000.0, 0.0, 0.0);
		StartEffect.TargetFacingYaw = 180.0f;
		StartEffect.Params = Params;

		TestTrue(TEXT("首次下发 Carry 控制效果成功"), StartEffect.ApplyMovementEffect_Async(EffectParams, SyncState));
		const FWallDragCarrySyncState* State = SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
		if (!TestNotNull(TEXT("同步状态已写入 FWallDragCarrySyncState"), State))
		{
			return false;
		}
		TestEqual(TEXT("会话编号一致"), State->SessionId, static_cast<uint64>(99));
		TestEqual(TEXT("到期时刻正确"), State->ExpirationSimTimeMs, 2500.0, 1e-3);

		// 外推上限钳制在 SnapshotExtrapolationMaxSeconds（0.1s -> +100cm）
		const FVector Extrapolated = State->ComputeExtrapolatedAnchor(2000.0);
		TestEqual(TEXT("守方快照外推受时间上限钳制"), Extrapolated, FVector(200.0, 0.0, 50.0));

		// 旧序号刷新被忽略
		TestFalse(TEXT("重复或旧序号刷新被忽略"), StartEffect.ApplyMovementEffect_Async(EffectParams, SyncState));

		// 序列化往返
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, true);
		bool bNetOk = false;
		const_cast<FWallDragCarrySyncState*>(State)->NetSerialize(Writer, nullptr, bNetOk);
		TestTrue(TEXT("Carry 同步状态写出成功"), bNetOk);
		FMemoryReader Reader(Bytes, true);
		FWallDragCarrySyncState RestoredState;
		RestoredState.NetSerialize(Reader, nullptr, bNetOk);
		TestTrue(TEXT("Carry 同步状态读回成功"), bNetOk);
		TestFalse(TEXT("往返不触发误校正"), State->ShouldReconcile(RestoredState));

		// EnterCheck 按角色路由到 Carry / Carried 模式
		UChaosWallDragCarryEnterCheck* EnterCheck = NewObject<UChaosWallDragCarryEnterCheck>();
		FSimulationTickParams TickParams;
		TickParams.TimeStep = TimeStep;
		TickParams.StartState.SyncState = SyncState;
		TestEqual(TEXT("守方自动切入 WallDragCarried 模式"),
			EnterCheck->Evaluate_Implementation(TickParams).NextMode, UChaosWallDragCarriedMode::ModeName);

		// 结束会话效果清除状态并触发退出
		FWallDragCarryControlEffect EndEffect;
		EndEffect.SessionId = 99;
		EndEffect.bEndSession = true;
		TestTrue(TEXT("结束会话效果生效"), EndEffect.ApplyMovementEffect_Async(EffectParams, SyncState));
		TickParams.StartState.SyncState = SyncState;
		TestTrue(TEXT("结束后 EnterCheck 不再触发"), EnterCheck->Evaluate_Implementation(TickParams).NextMode.IsNone());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragPairContactDisableTest,
	"YanGame.Mover.WallDrag.PairContactDisable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragPairContactDisableTest::RunTest(const FString& Parameters)
{
	FWallDragPairContactState AttackerA;
	AttackerA.SessionId = 7;
	AttackerA.bIsAttacker = true;
	AttackerA.bHasRole = true;

	FWallDragPairContactState VictimA;
	VictimA.SessionId = 7;
	VictimA.bIsAttacker = false;
	VictimA.bHasRole = true;

	FWallDragPairContactState VictimB;
	VictimB.SessionId = 8;
	VictimB.bIsAttacker = false;
	VictimB.bHasRole = true;

	FWallDragPairContactState EmptyState;

	TestTrue(TEXT("同会话攻守双方禁用胶囊接触"), FWallDragPairContactState::ShouldDisableContact(AttackerA, VictimA));
	TestFalse(TEXT("不同会话不禁用接触"), FWallDragPairContactState::ShouldDisableContact(AttackerA, VictimB));
	TestFalse(TEXT("零会话不禁用接触"), FWallDragPairContactState::ShouldDisableContact(EmptyState, VictimA));
	TestFalse(TEXT("同角色不禁用接触"), FWallDragPairContactState::ShouldDisableContact(AttackerA, AttackerA));

	// NetSerialize 往返
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	bool bSuccess = false;
	AttackerA.NetSerialize(Writer, nullptr, bSuccess);
	FMemoryReader Reader(Bytes, true);
	FWallDragPairContactState Restored;
	Restored.NetSerialize(Reader, nullptr, bSuccess);
	TestTrue(TEXT("PairContactState 序列化往返成功"), bSuccess);
	TestFalse(TEXT("PairContactState 往返无差异"), AttackerA.ShouldReconcile(Restored));

	// UYanChaosMoverSimulation::ResolveActivePairContactState 覆盖 Carry 与 WallGrind 两种状态源
	FMoverSyncState SyncFromWallGrind;
	auto GrindMove = MakeShared<FYanLayeredMove_WallGrind>();
	GrindMove->SessionId = 55;
	GrindMove->bIsAttacker = false;
	SyncFromWallGrind.LayeredMoves.QueueLayeredMove(GrindMove);
	FMoverTimeStep TimeStep;
	TimeStep.BaseSimTimeMs = 100.0;
	TimeStep.StepMs = 16.0f;
	SyncFromWallGrind.LayeredMoves.GenerateActiveMoves_Async(TimeStep, nullptr);
	const FWallDragPairContactState Resolved = UYanChaosMoverSimulation::ResolveActivePairContactState(SyncFromWallGrind, TimeStep.BaseSimTimeMs);
	TestEqual(TEXT("从活跃 WallGrind 分层移动解析出配对 SessionId"), Resolved.SessionId, static_cast<uint64>(55));
	TestFalse(TEXT("从活跃 WallGrind 解析出守方角色"), Resolved.bIsAttacker);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragNoLandingEffectTest,
	"YanGame.Mover.WallDrag.NoLandingEffect",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragNoLandingEffectTest::RunTest(const FString& Parameters)
{
	FMoverSyncState OutputState;
	OutputState.MovementMode = DefaultModeNames::Walking;

	FMoverTickStartData StartData;
	StartData.SyncState = OutputState;
	FMoverTimeStep TimeStep;
	TimeStep.BaseSimTimeMs = 200.0;
	TimeStep.StepMs = 16.0f;

	FApplyMovementEffectParams_Async EffectParams;
	EffectParams.StartState = &StartData;
	EffectParams.TimeStep = &TimeStep;

	FYanNoLandingEffect Effect;
	Effect.DurationMs = 250.0f;
	Effect.ForceMovementMode = DefaultModeNames::Falling;

	TestTrue(TEXT("FYanNoLandingEffect 异步应用成功"), Effect.ApplyMovementEffect_Async(EffectParams, OutputState));
	TestEqual(TEXT("瞬时禁落地效果将输出模式切入 Falling"), OutputState.MovementMode, DefaultModeNames::Falling);

	const TArray<TSharedPtr<FLayeredMoveBase>> ActiveMoves = OutputState.LayeredMoves.GenerateActiveMoves_Async(TimeStep, nullptr);
	TestEqual(TEXT("挂入一条 FYanLayeredMove_NoLanding 分层移动"), ActiveMoves.Num(), 1);
	if (ActiveMoves.Num() == 1 && ActiveMoves[0].IsValid())
	{
		TestTrue(TEXT("分层移动暴露 Mover.DisableLanding 标签"), ActiveMoves[0]->HasGameplayTag(Mover_DisableLanding, true));
		FProposedMove MoveStep;
		TestFalse(TEXT("由效果挂入的禁落地分层移动不再重复提议 PreferredMode"), ActiveMoves[0]->GenerateMove_Async(StartData, TimeStep, nullptr, MoveStep));
	}

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	Effect.NetSerialize(Writer);
	FMemoryReader Reader(Bytes, true);
	FYanNoLandingEffect Restored;
	Restored.DurationMs = 0.0f;
	Restored.ForceMovementMode = NAME_None;
	Restored.NetSerialize(Reader);
	TestEqual(TEXT("NetSerialize 还原 DurationMs"), Restored.DurationMs, 250.0f);
	TestEqual(TEXT("NetSerialize 还原 ForceMovementMode"), Restored.ForceMovementMode, DefaultModeNames::Falling);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCarriedSpeedFloorTest,
	"YanGame.Mover.WallDrag.CarriedSpeedFloor",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FWallDragCarriedSpeedFloorTest::RunTest(const FString& Parameters)
{
	UChaosWallDragCarriedMode* CarriedMode = NewObject<UChaosWallDragCarriedMode>(GetTransientPackage());
	if (!TestNotNull(TEXT("创建 UChaosWallDragCarriedMode"), CarriedMode))
	{
		return false;
	}

	FMoverTickStartData StartData = WallDragMoverTestHelper::MakeStartData(FVector(0.0, 0.0, 100.0));
	FWallDragCarrySyncState& CarryState = StartData.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragCarrySyncState>();
	CarryState.SessionId = 42;
	CarryState.Role = EWallDragCarryRole::Victim;
	CarryState.StartSimTimeMs = 0.0;
	CarryState.ExpirationSimTimeMs = 2000.0;
	CarryState.SnapshotSimTimeMs = 100.0;
	CarryState.TargetAnchorLocation = FVector(300.0, 0.0, 100.0);
	CarryState.TargetAnchorVelocity = FVector(2800.0, 0.0, 0.0);
	CarryState.TargetFacingYaw = 180.0f;
	CarryState.Params.CarrySpeed = 2800.0f;
	// 故意将 VictimFollowMaxSpeed 配置为低于 CarrySpeed，验证运行时仍按 CarrySpeed * 1.6 保底防反超
	CarryState.Params.VictimFollowMaxSpeed = 2400.0f;

	FMoverTimeStep TimeStep;
	TimeStep.BaseSimTimeMs = 100.0;
	TimeStep.StepMs = 16.0f;

	FMoverSimContext SimContext;
	FProposedMove OutMove;
	CarriedMode->GenerateMove_Implementation(SimContext, StartData, TimeStep, OutMove);

	TestTrue(TEXT("守方追赶速度严格高于攻方 CarrySpeed 防止落后到攻方身后"), OutMove.LinearVelocity.X > 2800.0);
	TestTrue(TEXT("守方追赶速度达到 CarrySpeed * 1.6 保底上限"), FMath::IsNearlyEqual(OutMove.LinearVelocity.X, 2800.0 * 1.6, 5.0));

	// 同 Solver 实时耦合锚点计算：验证 Tick 先后顺序无关与精确前向/横向偏移
	{
		FWallDragCarryParams CoupledParams;
		CoupledParams.CarrySpeed = 2800.0f;
		CoupledParams.VictimForwardOffset = 76.0f;
		CoupledParams.VictimLateralOffset = -7.0f;
		CoupledParams.VictimVerticalOffset = 0.0f;
		CoupledParams.VictimYawOffsetFromDirection = 180.0f;

		constexpr float StepSec = 1.0f / 60.0f;
		const FVector AttackerStart(100.0, 20.0, 90.0);
		const FVector AttackerVel(2800.0, 0.0, 0.0);
		const FVector AttackerEndExpected = AttackerStart + AttackerVel * StepSec;

		FVector EndBefore = FVector::ZeroVector, AnchorBefore = FVector::ZeroVector;
		float YawBefore = 0.0f;
		UChaosWallDragCarriedMode::ComputeCoupledAnchorFromAttacker(
			AttackerStart, AttackerVel, FVector::ForwardVector, /*bAttackerAlreadyTickedThisFrame=*/false,
			CoupledParams, StepSec, EndBefore, AnchorBefore, YawBefore);

		FVector EndAfter = FVector::ZeroVector, AnchorAfter = FVector::ZeroVector;
		float YawAfter = 0.0f;
		UChaosWallDragCarriedMode::ComputeCoupledAnchorFromAttacker(
			AttackerEndExpected, AttackerVel, FVector::ForwardVector, /*bAttackerAlreadyTickedThisFrame=*/true,
			CoupledParams, StepSec, EndAfter, AnchorAfter, YawAfter);

		TestTrue(TEXT("同帧 Tick 先后顺序无关：攻方末位置一致"), EndBefore.Equals(EndAfter, 1e-2));
		TestTrue(TEXT("同帧 Tick 先后顺序无关：守方目标锚点一致"), AnchorBefore.Equals(AnchorAfter, 1e-2));
		TestEqual(TEXT("守方锚点精确位于攻方正前方 76 cm"), AnchorBefore.X - EndBefore.X, 76.0, 1e-2);
		TestEqual(TEXT("守方锚点精确位于攻方左侧 7 cm（对齐 CAS_WallDrag_DragStart）"), AnchorBefore.Y - EndBefore.Y, -7.0, 1e-2);
		TestEqual(TEXT("守方朝向面向攻方（180 度）"), FMath::Abs(YawBefore), 180.0f, 1e-2f);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragAsyncPhysicsThreadSafetyTest,
	"YanGame.Mover.WallDrag.AsyncPhysicsThreadSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragAsyncPhysicsThreadSafetyTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosMover;

	auto* Simulation = NewObject<UYanChaosMoverSimulation>(GetTransientPackage());
	auto* NullMode = NewObject<UNullMovementMode>(Simulation);
	auto* DefaultMode = NewObject<UNullMovementMode>(Simulation);

	UChaosMoverSimulation::FInitParams InitParams;
	InitParams.NullMovementMode = NullMode;
	InitParams.ImmediateModeTransition = NewObject<UImmediateMovementModeTransition>(Simulation);
	InitParams.StartingMovementMode = DefaultModeNames::Walking;
	InitParams.ModesToRegister.Add(DefaultModeNames::Walking, DefaultMode);
	Simulation->Init(InitParams);

	// 预先在 GT 写入 LocalSimInput 与待测本地队列，验证 PT 全程只读且不触碰 GT 写接口。
	{
		FMoverDataCollection& LocalSimInput = Simulation->GetLocalSimInput_Mutable();
		auto& SimInputs = LocalSimInput.FindOrAddMutableDataByType<FChaosMoverSimulationDefaultInputs>();
		SimInputs.CollisionQueryParams = FCollisionQueryParams(SCENE_QUERY_STAT(WallDragAsyncThreadTest), false);

		auto& EffectsQueue = LocalSimInput.FindOrAddMutableDataByType<FChaosNetInstantMovementEffectsQueue>();
		FChaosNetInstantMovementEffect NonSceneEffect;
		NonSceneEffect.IssuanceServerFrame = 1;
		NonSceneEffect.ExecutionServerFrame = 100;
		NonSceneEffect.UniqueID = 1;
		NonSceneEffect.Effect.InitializeAs<FYanNoLandingEffect>();
		EffectsQueue.Effects.Add(MoveTemp(NonSceneEffect));

		auto& MovesQueue = LocalSimInput.FindOrAddMutableDataByType<FChaosNetLayeredMovesQueue>();
		FChaosNetLayeredMove NonMontageMove;
		NonMontageMove.IssuanceServerFrame = 1;
		NonMontageMove.ExecutionServerFrame = 100;
		NonMontageMove.UniqueID = 2;
		NonMontageMove.Move.InitializeAs<FYanLayeredMove_BlinkTo>();
		MovesQueue.Moves.Add(MoveTemp(NonMontageMove));

		auto& MoveInstancesQueue = LocalSimInput.FindOrAddMutableDataByType<FChaosNetLayeredMoveInstancesQueue>();
		FChaosNetLayeredMoveInstance InstanceEntry;
		InstanceEntry.IssuanceServerFrame = 1;
		InstanceEntry.ExecutionServerFrame = 100;
		InstanceEntry.UniqueID = 3;
		InstanceEntry.Move = MakeShared<FLayeredMoveInstance>();
		MoveInstancesQueue.Moves.Add(MoveTemp(InstanceEntry));
	}

	auto RunPhysicsTick = [&](const int32 Frame, const FSimulationInputData& Input)
	{
		// 冻结 GT 上下文并进入 PT 上下文，严格复现 Chaos 异步物理工作线程环境。
		Chaos::FFrozenGameThreadContextScope FreezeGTScope;
		Chaos::FPhysicsThreadContextScope PhysicsScope(true);

		FMoverTimeStep Step;
		Step.ServerFrame = Frame;
		Step.BaseSimTimeMs = Frame * 16.0;
		Step.StepMs = 16.0f;
		FSimulationInputData StepInput = Input;
		StepInput.bInputProduced = true;
		FSimulationOutputData Output;
		Simulation->SimulationTick(Step, StepInput, Output);
		return Output;
	};

	const FSimulationInputData NormalInput;
	const FSimulationOutputData NormalOutput = RunPhysicsTick(1, NormalInput);
	TestTrue(TEXT("普通物理步在非 GT 上下文正常运行"), NormalOutput.IsValid());

	FSimulationInputData SceneInput;
	SceneInput.InputCmd.InputCollection.FindOrAddMutableDataByType<FContextualScenePrediction>().RequestId = 1;
	const FSimulationOutputData SceneOutput = RunPhysicsTick(2, SceneInput);
	TestTrue(TEXT("场景锁物理步在非 GT 上下文正常运行"), SceneOutput.IsValid());

	// 核验 PT 期间 LocalSimInput 未被物理线程篡改
	const FMoverDataCollection& LocalSimInputAfter = Simulation->GetLocalSimInput();
	const auto* EffectsAfter = LocalSimInputAfter.FindDataByType<FChaosNetInstantMovementEffectsQueue>();
	const auto* MovesAfter = LocalSimInputAfter.FindDataByType<FChaosNetLayeredMovesQueue>();
	const auto* MoveInstancesAfter = LocalSimInputAfter.FindDataByType<FChaosNetLayeredMoveInstancesQueue>();
	TestTrue(TEXT("物理线程不得修改 LocalSimInput 即时效果队列"), EffectsAfter && EffectsAfter->Effects.Num() == 1);
	TestTrue(TEXT("物理线程不得修改 LocalSimInput 分层移动队列"), MovesAfter && MovesAfter->Moves.Num() == 1);
	TestTrue(TEXT("物理线程不得删除 LocalSimInput 实例化分层移动队列"), MoveInstancesAfter && MoveInstancesAfter->Moves.Num() == 1);

	Simulation->Deinit();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragPairCollisionIgnoreGameThreadTest,
	"YanGame.Mover.WallDrag.PairCollisionIgnoreGameThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragPairCollisionIgnoreGameThreadTest::RunTest(const FString& Parameters)
{
	WallDragMoverTestHelper::FScopedTestWorld WorldA(TEXT("WallDragPairIgnoreWorldA"));
	WallDragMoverTestHelper::FScopedTestWorld WorldB(TEXT("WallDragPairIgnoreWorldB"));
	if (!TestNotNull(TEXT("创建世界 A"), WorldA.World) || !TestNotNull(TEXT("创建世界 B"), WorldB.World))
	{
		return false;
	}

	struct FTestBackendActor
	{
		AActor* Actor = nullptr;
		UMoverComponent* Mover = nullptr;
		UYanChaosMoverBackend* Backend = nullptr;
	};

	auto CreateBackendActor = [&](UWorld* TargetWorld)
	{
		FTestBackendActor Entry;
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Entry.Actor = TargetWorld->SpawnActor<AActor>(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		Entry.Mover = NewObject<UMoverComponent>(Entry.Actor);
		Entry.Backend = NewObject<UYanChaosMoverBackend>(Entry.Actor);
		Entry.Backend->SetMoverComponent(Entry.Mover);
		Entry.Backend->InitializeBackend();
		Entry.Backend->StartBackend();
		return Entry;
	};

	FTestBackendActor Attacker = CreateBackendActor(WorldA.World);
	FTestBackendActor Victim = CreateBackendActor(WorldA.World);
	FTestBackendActor Bystander = CreateBackendActor(WorldA.World);
	FTestBackendActor OtherWorldVictim = CreateBackendActor(WorldB.World);

	auto PublishPairState = [](FTestBackendActor& Entry, const uint64 SessionId, const bool bIsAttacker, const double SimTimeMs)
	{
		FMoverTimeStep TimeStep;
		TimeStep.ServerFrame = 1;
		TimeStep.BaseSimTimeMs = SimTimeMs;
		TimeStep.StepMs = 16.0f;

		UE::ChaosMover::FSimulationOutputData Output;
		Output.bIsValid = true;
		Output.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		if (SessionId != 0)
		{
			FWallDragPairContactState& Contact = Output.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragPairContactState>();
			Contact.SessionId = SessionId;
			Contact.bIsAttacker = bIsAttacker;
			Contact.bHasRole = true;
		}
		Entry.Backend->ConsumeOutputData(TimeStep, Output);
	};

	auto ResetBaseQueryParams = [](FTestBackendActor& Entry)
	{
		auto& SimInputs = Entry.Backend->GetSimulation()->GetLocalSimInput_Mutable().FindOrAddMutableDataByType<FChaosMoverSimulationDefaultInputs>();
		SimInputs.CollisionQueryParams = FCollisionQueryParams(SCENE_QUERY_STAT(WallDragPairIgnoreBase), false, Entry.Actor);
	};

	PublishPairState(Attacker, 7, true, 100.0);
	PublishPairState(Victim, 7, false, 100.0);
	PublishPairState(Bystander, 9, false, 100.0);
	PublishPairState(OtherWorldVictim, 7, false, 100.0);

	ResetBaseQueryParams(Attacker);
	ResetBaseQueryParams(Victim);
	ResetBaseQueryParams(Bystander);
	ResetBaseQueryParams(OtherWorldVictim);

	Attacker.Backend->SyncPairCollisionIgnoreToLocalSimInput(100.0);
	Victim.Backend->SyncPairCollisionIgnoreToLocalSimInput(100.0);
	Bystander.Backend->SyncPairCollisionIgnoreToLocalSimInput(100.0);

	const auto& AttackerIgnored = Attacker.Backend->GetSimulation()->GetLocalSimInput()
		.FindDataByType<FChaosMoverSimulationDefaultInputs>()->CollisionQueryParams.GetIgnoredSourceObjects();
	const auto& VictimIgnored = Victim.Backend->GetSimulation()->GetLocalSimInput()
		.FindDataByType<FChaosMoverSimulationDefaultInputs>()->CollisionQueryParams.GetIgnoredSourceObjects();
	const auto& BystanderIgnored = Bystander.Backend->GetSimulation()->GetLocalSimInput()
		.FindDataByType<FChaosMoverSimulationDefaultInputs>()->CollisionQueryParams.GetIgnoredSourceObjects();

	TestTrue(TEXT("攻方忽略同会话守方 Actor"), AttackerIgnored.Contains(Victim.Actor->GetUniqueID()));
	TestFalse(TEXT("攻方不忽略不同会话的第三方 Actor"), AttackerIgnored.Contains(Bystander.Actor->GetUniqueID()));
	TestFalse(TEXT("攻方不忽略跨世界的同会话 Actor"), AttackerIgnored.Contains(OtherWorldVictim.Actor->GetUniqueID()));
	TestTrue(TEXT("守方忽略同会话攻方 Actor"), VictimIgnored.Contains(Attacker.Actor->GetUniqueID()));
	TestFalse(TEXT("第三方不忽略攻方 Actor"), BystanderIgnored.Contains(Attacker.Actor->GetUniqueID()));

	// 会话结束后，新帧重建基础查询参数不应再包含旧配对对象
	PublishPairState(Attacker, 0, false, 200.0);
	PublishPairState(Victim, 0, false, 200.0);
	ResetBaseQueryParams(Attacker);
	ResetBaseQueryParams(Victim);
	Attacker.Backend->SyncPairCollisionIgnoreToLocalSimInput(200.0);
	Victim.Backend->SyncPairCollisionIgnoreToLocalSimInput(200.0);

	const auto& AttackerIgnoredAfter = Attacker.Backend->GetSimulation()->GetLocalSimInput()
		.FindDataByType<FChaosMoverSimulationDefaultInputs>()->CollisionQueryParams.GetIgnoredSourceObjects();
	const auto& VictimIgnoredAfter = Victim.Backend->GetSimulation()->GetLocalSimInput()
		.FindDataByType<FChaosMoverSimulationDefaultInputs>()->CollisionQueryParams.GetIgnoredSourceObjects();
	TestFalse(TEXT("会话结束后攻方不再忽略守方"), AttackerIgnoredAfter.Contains(Victim.Actor->GetUniqueID()));
	TestFalse(TEXT("会话结束后守方不再忽略攻方"), VictimIgnoredAfter.Contains(Attacker.Actor->GetUniqueID()));

	Attacker.Backend->StopBackend(EEndPlayReason::EndPlayInEditor);
	Victim.Backend->StopBackend(EEndPlayReason::EndPlayInEditor);
	Bystander.Backend->StopBackend(EEndPlayReason::EndPlayInEditor);
	OtherWorldVictim.Backend->StopBackend(EEndPlayReason::EndPlayInEditor);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSceneLockGameThreadLocalSimInputFilterTest,
	"YanGame.Mover.SceneLock.GameThreadLocalSimInputFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSceneLockGameThreadLocalSimInputFilterTest::RunTest(const FString& Parameters)
{
	// 1. 纯过滤函数验证
	{
		FMoverDataCollection LocalInputs;
		auto& Effects = LocalInputs.FindOrAddMutableDataByType<FChaosNetInstantMovementEffectsQueue>();

		FChaosNetInstantMovementEffect AlignEntry;
		AlignEntry.Effect.InitializeAs<FContextualSceneAlignmentEffect>();
		AlignEntry.Effect.GetMutable<FContextualSceneAlignmentEffect>().DurationMs = 500.0f;
		Effects.Effects.Add(MoveTemp(AlignEntry));

		FChaosNetInstantMovementEffect PairContactEntry;
		PairContactEntry.Effect.InitializeAs<FWallDragPairContactEffect>();
		Effects.Effects.Add(MoveTemp(PairContactEntry));

		FChaosNetInstantMovementEffect DisallowedEffect;
		DisallowedEffect.Effect.InitializeAs<FYanNoLandingEffect>();
		Effects.Effects.Add(MoveTemp(DisallowedEffect));

		auto& Moves = LocalInputs.FindOrAddMutableDataByType<FChaosNetLayeredMovesQueue>();
		FChaosNetLayeredMove MontageMove;
		MontageMove.Move.InitializeAs<FLayeredMove_AnimRootMotion>();
		Moves.Moves.Add(MoveTemp(MontageMove));

		FChaosNetLayeredMove DisallowedMove;
		DisallowedMove.Move.InitializeAs<FYanLayeredMove_BlinkTo>();
		Moves.Moves.Add(MoveTemp(DisallowedMove));

		auto& MoveInstances = LocalInputs.FindOrAddMutableDataByType<FChaosNetLayeredMoveInstancesQueue>();
		FChaosNetLayeredMoveInstance InstanceEntry;
		InstanceEntry.Move = MakeShared<FLayeredMoveInstance>();
		MoveInstances.Moves.Add(MoveTemp(InstanceEntry));

		UYanChaosMoverSimulation::FilterLocalSimInputForScene(LocalInputs);

		TestEqual(TEXT("即时效果仅保留场景对齐与允许的结束控制效果"), Effects.Effects.Num(), 2);
		TestEqual(TEXT("分层移动仅保留带蒙太奇根运动标签的条目"), Moves.Moves.Num(), 1);
		if (Moves.Moves.Num() == 1)
		{
			TestEqual(TEXT("保留的分层移动为蒙太奇根运动"), Moves.Moves[0].Move.GetScriptStruct(), static_cast<const UScriptStruct*>(FLayeredMove_AnimRootMotion::StaticStruct()));
		}
		TestEqual(TEXT("实例化分层移动队列在场景锁下被清空"), MoveInstances.Moves.Num(), 0);
	}

	// 2. Backend GT 触发条件验证：未锁保留，场景锁定后过滤
	{
		WallDragMoverTestHelper::FScopedTestWorld TestWorld(TEXT("SceneLockFilterWorld"));
		if (!TestNotNull(TEXT("创建场景锁测试世界"), TestWorld.World))
		{
			return false;
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* Actor = TestWorld.World->SpawnActor<AActor>(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		UMoverComponent* Mover = NewObject<UMoverComponent>(Actor);
		UYanChaosMoverBackend* Backend = NewObject<UYanChaosMoverBackend>(Actor);
		Backend->SetMoverComponent(Mover);
		Backend->InitializeBackend();
		Backend->StartBackend();

		auto SeedDisallowedLocalQueues = [&]()
		{
			FMoverDataCollection& LocalInputs = Backend->GetSimulation()->GetLocalSimInput_Mutable();
			auto& Effects = LocalInputs.FindOrAddMutableDataByType<FChaosNetInstantMovementEffectsQueue>();
			Effects.Effects.Reset();
			FChaosNetInstantMovementEffect DisallowedEffect;
			DisallowedEffect.Effect.InitializeAs<FYanNoLandingEffect>();
			Effects.Effects.Add(MoveTemp(DisallowedEffect));

			auto& Moves = LocalInputs.FindOrAddMutableDataByType<FChaosNetLayeredMovesQueue>();
			Moves.Moves.Reset();
			FChaosNetLayeredMove DisallowedMove;
			DisallowedMove.Move.InitializeAs<FYanLayeredMove_BlinkTo>();
			Moves.Moves.Add(MoveTemp(DisallowedMove));
		};

		FMoverTimeStep TimeStep;
		TimeStep.ServerFrame = 1;
		TimeStep.BaseSimTimeMs = 100.0;
		TimeStep.StepMs = 16.0f;
		UE::ChaosMover::FSimulationInputData EmptyInput;

		SeedDisallowedLocalQueues();
		Backend->FilterSceneLocalSimInput(TimeStep, EmptyInput);
		TestEqual(TEXT("未处场景锁时保留 LocalSimInput 即时效果"),
			Backend->GetSimulation()->GetLocalSimInput().FindDataByType<FChaosNetInstantMovementEffectsQueue>()->Effects.Num(), 1);
		TestEqual(TEXT("未处场景锁时保留 LocalSimInput 分层移动"),
			Backend->GetSimulation()->GetLocalSimInput().FindDataByType<FChaosNetLayeredMovesQueue>()->Moves.Num(), 1);

		// 消费场景锁定状态后再次过滤
		UE::ChaosMover::FSimulationOutputData LockedOutput;
		LockedOutput.bIsValid = true;
		LockedOutput.SyncState.MovementMode = UContextualSceneMovementMode::ModeName;
		auto& SceneState = LockedOutput.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FContextualSceneMovementState>();
		SceneState.SceneId = 11;
		SceneState.ReleaseTimeMs = 1000.0;
		Backend->ConsumeOutputData(TimeStep, LockedOutput);

		Backend->FilterSceneLocalSimInput(TimeStep, EmptyInput);
		TestEqual(TEXT("场景锁激活后 GT 过滤掉非允许即时效果"),
			Backend->GetSimulation()->GetLocalSimInput().FindDataByType<FChaosNetInstantMovementEffectsQueue>()->Effects.Num(), 0);
		TestEqual(TEXT("场景锁激活后 GT 过滤掉非蒙太奇分层移动"),
			Backend->GetSimulation()->GetLocalSimInput().FindDataByType<FChaosNetLayeredMovesQueue>()->Moves.Num(), 0);

		Backend->StopBackend(EEndPlayReason::EndPlayInEditor);
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
