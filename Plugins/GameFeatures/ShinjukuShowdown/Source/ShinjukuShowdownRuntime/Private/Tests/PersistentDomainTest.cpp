#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Domain/DomainExpansionComponent.h"
#include "Domain/DomainExteriorActor.h"
#include "Domain/PersistentDomainActor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"

namespace
{
	UWorld* CreatePersistentDomainTestWorld()
	{
		const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
		                                                   .AllowAudioPlayback(false)
		                                                   .CreatePhysicsScene(true)
		                                                   .CreateNavigation(false)
		                                                   .CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Initialization);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		return World;
	}

	void DestroyPersistentDomainTestWorld(UWorld* World)
	{
		if (World != nullptr)
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersistentDomainSphereMappingTest,
                                 "YanGame.Domain.PersistentSphereMapping",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPersistentDomainSphereMappingTest::RunTest(const FString& Parameters)
{
	const FVector ExteriorGround(0.0, 0.0, 0.0);
	const FVector ExteriorCenter(0.0, 0.0, 750.0);
	const FVector InteriorGround(0.0, 0.0, 100000.0);
	constexpr float SphereRadius = 1200.0f;
	constexpr float TriggerInset = 30.0f;
	constexpr float ExitOffset = 160.0f;
	constexpr float InteriorExitRadius = 8000.0f;
	constexpr float InteriorEntryInset = 450.0f;

	// 地面高度 Z=90cm 处球壳真实水平半径应约为 sqrt(1200^2 - (90-750)^2) = 1002.2cm
	const float GroundSliceRadius = APersistentDomainActor::ComputeExteriorSphereSliceRadius(SphereRadius, 750.0f, 90.0f);
	TestTrue(TEXT("地面高度球面水平截面半径显著小于赤道半径"), FMath::IsNearlyEqual(GroundSliceRadius, 1002.2f, 1.0f));
	TestFalse(TEXT("地面距球心 1100cm 尚在黑球外侧不应提前触发"),
		APersistentDomainActor::ShouldEnterFromExterior(FVector(1100.0, 0.0, 90.0), ExteriorCenter, SphereRadius, TriggerInset));
	TestTrue(TEXT("地面距球心 950cm 已穿入黑球壳应触发进入"),
		APersistentDomainActor::ShouldEnterFromExterior(FVector(950.0, 0.0, 90.0), ExteriorCenter, SphereRadius, TriggerInset));

	// 从东侧向西穿入，应落在内景东侧边缘内侧且保持面朝西（Yaw=180）与地面高度
	const FTransform EnterInput(FRotator(0.0, 180.0, 0.0), FVector(950.0, 0.0, 95.0));
	const FTransform InteriorDest = APersistentDomainActor::ComputeExteriorToInteriorTransform(
		EnterInput, ExteriorGround, ExteriorCenter, InteriorGround, InteriorExitRadius, InteriorEntryInset);

	TestTrue(TEXT("进入内景落点位于东侧 7550cm 处"),
		FMath::IsNearlyEqual(InteriorDest.GetLocation().X, 7550.0, 1.0)
		&& FMath::IsNearlyEqual(InteriorDest.GetLocation().Y, 0.0, 1.0));
	TestTrue(TEXT("进入内景保持相对地面高度"), FMath::IsNearlyEqual(InteriorDest.GetLocation().Z, 100095.0, 1.0));
	TestTrue(TEXT("进入内景保持原始水平朝向"), FMath::IsNearlyZero(FRotator::NormalizeAxis(InteriorDest.Rotator().Yaw - 180.0), 0.1));
	TestFalse(TEXT("进入内景落点位于退出边界内侧不反向触发退出"),
		APersistentDomainActor::ShouldExitFromInterior(InteriorDest.GetLocation(), InteriorGround, InteriorExitRadius));

	// 从内景北侧 8050cm 越界走出，应按高度截面反算至外球北侧表面外侧
	const FTransform ExitInput(FRotator(0.0, 90.0, 0.0), FVector(0.0, 8050.0, 100090.0));
	TestTrue(TEXT("内景 8050cm 越过 8000cm 边界触发退出"),
		APersistentDomainActor::ShouldExitFromInterior(ExitInput.GetLocation(), InteriorGround, InteriorExitRadius));

	const FTransform ExteriorDest = APersistentDomainActor::ComputeInteriorToExteriorTransform(
		ExitInput, ExteriorGround, ExteriorCenter, SphereRadius, ExitOffset, InteriorGround);
	const double ExpectedExitY = static_cast<double>(GroundSliceRadius) + ExitOffset;
	TestTrue(TEXT("退出落点精准贴合北侧黑球表面外侧"),
		FMath::IsNearlyEqual(ExteriorDest.GetLocation().X, 0.0, 1.0)
		&& FMath::IsNearlyEqual(ExteriorDest.GetLocation().Y, ExpectedExitY, 2.0));
	TestTrue(TEXT("退出保持相对地面高度"), FMath::IsNearlyEqual(ExteriorDest.GetLocation().Z, 90.0, 1.0));
	TestTrue(TEXT("退出保持朝北水平朝向"), FMath::IsNearlyZero(FRotator::NormalizeAxis(ExteriorDest.Rotator().Yaw - 90.0), 0.1));
	TestFalse(TEXT("退出落点在黑球触发球外侧不反向吸入"),
		APersistentDomainActor::ShouldEnterFromExterior(ExteriorDest.GetLocation(), ExteriorCenter, SphereRadius, TriggerInset));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersistentDomainEnterExitTest,
                                 "YanGame.Domain.PersistentEnterExitAndCooldown",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPersistentDomainEnterExitTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreatePersistentDomainTestWorld();

	APersistentDomainActor* Domain = World->SpawnActor<APersistentDomainActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	TestEqual(TEXT("常驻领域组件默认在 TG_PostPhysics 判定最新物理位置"), Domain->PrimaryActorTick.TickGroup.GetValue(), TG_PostPhysics);
	TestFalse(TEXT("默认关闭跨界滤镜脉冲以避免额外明暗闪烁"), Domain->bEnableTransitionPulse);
	Domain->bAllowTransitionsWithoutStreamedLevels = true;
	Domain->TransitionCooldownSeconds = 0.5f;

	// 校验无碰撞外部黑球覆写逻辑不会破坏现有外景 Actor 展开态
	ADomainExteriorActor* ExteriorBarrier = World->SpawnActor<ADomainExteriorActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	ExteriorBarrier->ApplyPhaseState(EDomainExteriorPhase::Active, 0.0f);
	ExteriorBarrier->GetExteriorMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	TestEqual(TEXT("外景黑球处于常驻展开态"), ExteriorBarrier->GetExteriorPhase(), EDomainExteriorPhase::Active);
	TestEqual(TEXT("外景黑球保持无碰撞"), ExteriorBarrier->GetExteriorMeshComponent()->GetCollisionEnabled(), ECollisionEnabled::NoCollision);

	ADefaultPawn* PlayerPawn = World->SpawnActor<ADefaultPawn>(FVector(920.0, 0.0, 90.0), FRotator(0.0, 180.0, 0.0));
	PlayerPawn->bAlwaysRelevant = false;

	Domain->TickServerTransitions(1.0);
	TestTrue(TEXT("穿入黑球后 Pawn 登记为领域成员"), Domain->ContainsOccupant(PlayerPawn));
	TestTrue(TEXT("进入内景后临时开启 bAlwaysRelevant 保障联机首帧可见"), PlayerPawn->bAlwaysRelevant);
	TestTrue(TEXT("Pawn 已被平滑传送到高空内景区域"), PlayerPawn->GetActorLocation().Z > 99000.0);

	// 冷却时间内即使强行放到内景边界外也不应发生乒乓震荡
	PlayerPawn->SetActorLocation(FVector(0.0, 8200.0, 100090.0));
	Domain->TickServerTransitions(1.2);
	TestTrue(TEXT("冷却期内阻止立即反向退出防震荡"), Domain->ContainsOccupant(PlayerPawn));

	// 冷却结束后越界应顺滑返回主世界并还原 bAlwaysRelevant
	Domain->TickServerTransitions(1.6);
	TestFalse(TEXT("冷却结束后越过内景边界成功返回主世界"), Domain->ContainsOccupant(PlayerPawn));
	TestFalse(TEXT("离开常驻领域后恢复原始 bAlwaysRelevant 状态"), PlayerPawn->bAlwaysRelevant);
	TestTrue(TEXT("Pawn 已回到主世界高度"), FMath::Abs(PlayerPawn->GetActorLocation().Z) < 1000.0);

	DestroyPersistentDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersistentDomainIsolationLightingTest,
                                 "YanGame.Domain.PersistentSpaceIsolationAndLighting",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPersistentDomainIsolationLightingTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreatePersistentDomainTestWorld();
	AGameStateBase* GameState = World->SpawnActor<AGameStateBase>();
	World->SetGameState(GameState);

	UDomainExpansionComponent* Coordinator = NewObject<UDomainExpansionComponent>(GameState);
	GameState->AddInstanceComponent(Coordinator);
	Coordinator->RegisterComponent();

	ADirectionalLight* MainSun = World->SpawnActor<ADirectionalLight>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator);
	ASkyLight* MainSky = World->SpawnActor<ASkyLight>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator);
	ADirectionalLight* InteriorRim = World->SpawnActor<ADirectionalLight>(FVector(0.0, 0.0, 100500.0), FRotator::ZeroRotator);

	APersistentDomainActor* Domain = World->SpawnActor<APersistentDomainActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	Domain->bAllowTransitionsWithoutStreamedLevels = true;
	Domain->bEnableTransitionPulse = false;

	// 模拟主世界与内景两套光照注册，校验本地切换互不串光
	Domain->bMainWorldEnvCached = true;
	Domain->MainWorldEnvironmentComponents.Add({MainSun->GetLightComponent(), true});
	Domain->MainWorldEnvironmentComponents.Add({MainSky->GetLightComponent(), true});
	Domain->InteriorLightComponents.Add({InteriorRim->GetLightComponent(), true});

	Domain->ApplyLocalLightingIsolation(false);
	TestTrue(TEXT("位于主世界时主太阳光可见"), MainSun->GetLightComponent()->IsVisible());
	TestTrue(TEXT("位于主世界时主天光可见"), MainSky->GetLightComponent()->IsVisible());
	TestFalse(TEXT("位于主世界时内景轮廓光隐藏"), InteriorRim->GetLightComponent()->IsVisible());

	Domain->ApplyLocalLightingIsolation(true);
	TestFalse(TEXT("进入内景时主太阳光隐藏"), MainSun->GetLightComponent()->IsVisible());
	TestFalse(TEXT("进入内景时主天光隐藏"), MainSky->GetLightComponent()->IsVisible());
	TestTrue(TEXT("进入内景时内景轮廓光可见"), InteriorRim->GetLightComponent()->IsVisible());

	// 校验多人同场内外交互隔离与同空间交互放行
	ADefaultPawn* PawnOutside = World->SpawnActor<ADefaultPawn>(FVector(2000.0, 0.0, 90.0), FRotator::ZeroRotator);
	ADefaultPawn* PawnInsideA = World->SpawnActor<ADefaultPawn>(FVector(900.0, 0.0, 90.0), FRotator::ZeroRotator);
	ADefaultPawn* PawnInsideB = World->SpawnActor<ADefaultPawn>(FVector(-900.0, 0.0, 90.0), FRotator::ZeroRotator);

	TestTrue(TEXT("初始同在主世界允许交互"), Coordinator->CanInteract(PawnOutside, PawnInsideA));

	Domain->TickServerTransitions(1.0);
	TestFalse(TEXT("外部玩家仍在主世界"), Domain->ContainsOccupant(PawnOutside));
	TestTrue(TEXT("内部玩家 A 进入领域"), Domain->ContainsOccupant(PawnInsideA));
	TestTrue(TEXT("内部玩家 B 进入领域"), Domain->ContainsOccupant(PawnInsideB));
	TestFalse(TEXT("主世界玩家与常驻领域内玩家隔离不可交互"), Coordinator->CanInteract(PawnOutside, PawnInsideA));
	TestTrue(TEXT("同在常驻领域内的两名玩家允许交互"), Coordinator->CanInteract(PawnInsideA, PawnInsideB));

	DestroyPersistentDomainTestWorld(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersistentDomainCameraBlackoutTest,
                                 "YanGame.Domain.PersistentCameraBlackout",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPersistentDomainCameraBlackoutTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreatePersistentDomainTestWorld();

	APersistentDomainActor* Domain = World->SpawnActor<APersistentDomainActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	Domain->ExteriorSphereLocalOffset = FVector(0.0, 0.0, 750.0);
	Domain->ExteriorSphereRadiusCm = 1200.0f;
	Domain->CameraBlackoutMarginCm = 24.0f;
	Domain->bBlackoutCameraInsideExteriorSphere = true;

	APlayerController* PC = World->SpawnActor<APlayerController>();
	PC->SpawnPlayerCameraManager();
	APlayerCameraManager* CameraManager = PC->PlayerCameraManager;
	TestNotNull(TEXT("测试 PlayerCameraManager 创建成功"), CameraManager);
	if (CameraManager == nullptr)
	{
		DestroyPersistentDomainTestWorld(World);
		return false;
	}

	UPersistentDomainCameraBlackoutModifier* BlackoutMod = Cast<UPersistentDomainCameraBlackoutModifier>(
		CameraManager->AddNewCameraModifier(UPersistentDomainCameraBlackoutModifier::StaticClass()));
	TestNotNull(TEXT("黑球纯黑视野修饰器成功挂载"), BlackoutMod);
	if (BlackoutMod == nullptr)
	{
		DestroyPersistentDomainTestWorld(World);
		return false;
	}

	// 1. 相机在黑球外远端：画面正常不遮黑
	FMinimalViewInfo ViewInfo;
	ViewInfo.Location = FVector(1600.0, 0.0, 150.0);
	BlackoutMod->ModifyCamera(0.016f, ViewInfo);
	TestFalse(TEXT("黑球外侧远端不触发纯黑遮罩"), BlackoutMod->IsBlackoutActive());
	TestFalse(TEXT("黑球外侧不启用 CameraFade"), CameraManager->bEnableFading);

	// 2. 相机刚刚触及黑球近裁面缓冲区（距球心 1215cm <= 1224cm）或深入内部：当帧绝对纯黑
	ViewInfo.Location = FVector(1215.0, 0.0, 750.0);
	BlackoutMod->ModifyCamera(0.016f, ViewInfo);
	TestTrue(TEXT("相机探入近裁面缓冲立即触发纯黑遮罩"), BlackoutMod->IsBlackoutActive());
	TestTrue(TEXT("黑球内部启用 CameraFade"), CameraManager->bEnableFading);
	TestTrue(TEXT("黑球内部 FadeAmount 为 1.0 全黑"), FMath::IsNearlyEqual(CameraManager->FadeAmount, 1.0f, KINDA_SMALL_NUMBER));
	TestEqual(TEXT("黑球内部 FadeColor 为纯黑"), CameraManager->FadeColor, FLinearColor::Black);

	// 3. 相机转出黑球或瞬移进高空内景：当帧立即解除纯黑
	ViewInfo.Location = FVector(7550.0, 0.0, 100090.0);
	BlackoutMod->ModifyCamera(0.016f, ViewInfo);
	TestFalse(TEXT("进入内景当帧立即解除外部黑球纯黑遮罩"), BlackoutMod->IsBlackoutActive());
	TestFalse(TEXT("解除遮罩后立即关闭 CameraFade"), CameraManager->bEnableFading);

	DestroyPersistentDomainTestWorld(World);
	return true;
}
#endif
