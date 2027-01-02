#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Abilities/GameplayAbility_GojoBlue.h"
#include "Abilities/GameplayAbility_GojoRed.h"
#include "Actor/GojoAttractOrb.h"
#include "Actor/GojoChargeOrb.h"
#include "Components/OrbChargeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"

namespace GojoBlueRedTest
{
	UWorld* CreateTestWorld()
	{
		const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
			.AllowAudioPlayback(false)
			.CreatePhysicsScene(false)
			.CreateNavigation(false)
			.CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Initialization);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());
		World->GetWorldSettings()->NotifyBeginPlay();
		return World;
	}

	void DestroyTestWorld(UWorld* World)
	{
		if (!World)
		{
			return;
		}
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGojoAttractOrbChargeAndDetonateTest, "YanGame.ShinjukuShowdown.GojoBlue.ChargeAndDetonate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGojoAttractOrbChargeAndDetonateTest::RunTest(const FString& Parameters)
{
	UWorld* World = GojoBlueRedTest::CreateTestWorld();
	AGojoAttractOrb* Orb = World->SpawnActor<AGojoAttractOrb>();
	TestNotNull(TEXT("生成苍吸引球成功"), Orb);
	if (Orb)
	{
		UOrbChargeComponent* Charge = Orb->FindComponentByClass<UOrbChargeComponent>();
		TestNotNull(TEXT("苍复用共享蓄力组件"), Charge);

		Orb->AuthSetCharge(-1.0f, -1);
		TestEqual(TEXT("负蓄力截断为零"), Orb->GetChargeAlpha(), 0.0f);
		const float MinRadius = Orb->GetAttractRadius();
		TestEqual(TEXT("零蓄力吸引半径为 100"), MinRadius, 100.0f);

		Orb->AuthSetCharge(2.0f, 99);
		TestEqual(TEXT("超满蓄力截断为一"), Orb->GetChargeAlpha(), 1.0f);
		TestEqual(TEXT("满蓄力吸引半径为 500"), Orb->GetAttractRadius(), 500.0f);
		TestFalse(TEXT("蓄力期间不自动进入操控阶段"), Orb->IsControlled());

		Orb->AuthDetonate(FVector(100.0, 200.0, 300.0));
		TestTrue(TEXT("引爆后销毁吸引球"), Orb->IsActorBeingDestroyed());
	}

	GojoBlueRedTest::DestroyTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGojoChargeOrbFlyTest, "YanGame.ShinjukuShowdown.GojoRed.ChargeOrbFly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGojoChargeOrbFlyTest::RunTest(const FString& Parameters)
{
	UWorld* World = GojoBlueRedTest::CreateTestWorld();

	// 1. 绑定 OnArrived 时到达触发回调而非自毁
	AGojoChargeOrb* TrackedOrb = World->SpawnActor<AGojoChargeOrb>(AGojoChargeOrb::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
	bool bArrived = false;
	TrackedOrb->OnArrived.BindLambda([&bArrived]() { bArrived = true; });
	TrackedOrb->AuthFlyTo(FVector(400.0, 0.0, 0.0));
	TrackedOrb->Tick(0.05f);
	TestFalse(TEXT("未飞抵前不触发到达回调"), bArrived);
	TrackedOrb->Tick(0.2f);
	TestTrue(TEXT("飞抵目标后触发到达回调"), bArrived);
	TestFalse(TEXT("绑定回调时到达不自动销毁"), TrackedOrb->IsActorBeingDestroyed());

	// 2. 未绑定 OnArrived 时到达自动销毁
	AGojoChargeOrb* UnboundOrb = World->SpawnActor<AGojoChargeOrb>(AGojoChargeOrb::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
	UnboundOrb->AuthFlyTo(FVector(100.0, 0.0, 0.0));
	UnboundOrb->Tick(0.1f);
	TestTrue(TEXT("未绑定回调时到达自动销毁"), UnboundOrb->IsActorBeingDestroyed());

	GojoBlueRedTest::DestroyTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGojoRedTierAndTraceTest, "YanGame.ShinjukuShowdown.GojoRed.TierAndAttractOrbTrace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGojoRedTierAndTraceTest::RunTest(const FString& Parameters)
{
	const UGameplayAbility_GojoRed* RedCDO = GetDefault<UGameplayAbility_GojoRed>();
	TestEqual(TEXT("最低档射程为 1000"), RedCDO->GetRangeForTier(0), 1000.0f);
	TestEqual(TEXT("最高档射程为 6000"), RedCDO->GetRangeForTier(5), 6000.0f);
	TestEqual(TEXT("超界档位截断至最高档射程"), RedCDO->GetRangeForTier(99), 6000.0f);
	TestEqual(TEXT("最低档击飞速度为 1000"), RedCDO->GetLaunchSpeedForTier(0), 1000.0f);
	TestEqual(TEXT("最高档击飞速度为 2000"), RedCDO->GetLaunchSpeedForTier(5), 2000.0f);

	UWorld* World = GojoBlueRedTest::CreateTestWorld();
	AGojoAttractOrb* AttractOrb = World->SpawnActor<AGojoAttractOrb>(AGojoAttractOrb::StaticClass(), FVector(500.0, 0.0, 0.0), FRotator::ZeroRotator);
	if (UStaticMeshComponent* MeshComp = AttractOrb ? AttractOrb->FindComponentByClass<UStaticMeshComponent>() : nullptr)
	{
		if (UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
		{
			MeshComp->SetStaticMesh(SphereMesh);
			MeshComp->UpdateBounds();
		}
	}

	// 射线原本命中远处墙面，穿过更近的吸引球时应替换为吸引球
	FHitResult Hit(FVector::ZeroVector, FVector(2000.0, 0.0, 0.0));
	Hit.bBlockingHit = true;
	Hit.ImpactPoint = FVector(1500.0, 0.0, 0.0);
	Hit.Location = Hit.ImpactPoint;
	UGameplayAbility_GojoRed::TraceAttractOrbsInWorld(World, Hit);
	TestEqual(TEXT("射线穿过更近的吸引球时替换为吸引球命中"), Hit.GetActor(), static_cast<AActor*>(AttractOrb));
	TestTrue(TEXT("吸引球命中距离小于原墙面距离"), Hit.Distance < 500.0f);

	// 偏离射线方向的球不应被命中
	FHitResult MissHit(FVector::ZeroVector, FVector(0.0, 2000.0, 0.0));
	MissHit.bBlockingHit = false;
	MissHit.ImpactPoint = MissHit.TraceEnd;
	UGameplayAbility_GojoRed::TraceAttractOrbsInWorld(World, MissHit);
	TestNull(TEXT("射线未穿过吸引球时保持未命中"), MissHit.GetActor());

	GojoBlueRedTest::DestroyTestWorld(World);
	return true;
}

#endif
