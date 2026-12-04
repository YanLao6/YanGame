#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Actions/AimAtActorCameraAction.h"
#include "Camera/CameraCatalogDataAsset.h"
#include "Camera/CameraGameplayTags.h"
#include "Camera/CameraStateComponent.h"
#include "Camera/GameplayCameraManager.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Hero/HeroPawn.h"
#include "Hero/YanHeroInputComponent.h"
#include "Player/YanPlayerController.h"
#include "Player/YanPlayerState.h"

namespace CameraSystemTest
{
	struct FScopedTestWorld
	{
		UWorld* World = nullptr;
		FWorldContext* WorldContext = nullptr;

		FScopedTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			if (World && GEngine)
			{
				WorldContext = &GEngine->CreateNewWorldContext(EWorldType::Game);
				WorldContext->SetCurrentWorld(World);
				World->InitializeActorsForPlay(FURL());
				World->BeginPlay();
			}
		}

		~FScopedTestWorld()
		{
			if (World)
			{
				World->EndPlay(EEndPlayReason::Destroyed);
				if (GEngine)
				{
					GEngine->DestroyWorldContext(World);
				}
				World->DestroyWorld(/*bInformEngineOfWorld=*/false);
				World = nullptr;
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraStateArbitrationTest, "YanGame.Camera.State.Arbitration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraStateArbitrationTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AHeroPawn* Pawn = TestWorld.World->SpawnActor<AHeroPawn>();
	if (!TestNotNull(TEXT("英雄角色生成成功"), Pawn))
	{
		return false;
	}

	UCameraStateComponent* CameraState = Pawn->GetCameraStateComponent();
	if (!TestNotNull(TEXT("镜头状态组件已挂载"), CameraState))
	{
		return false;
	}

	UCameraCatalogDataAsset* Catalog = NewObject<UCameraCatalogDataAsset>(Pawn);
	FCameraShotConfig ExecutionConfig;
	ExecutionConfig.DefaultLayer = ECameraShotLayer::Main;
	ExecutionConfig.DefaultPriority = 100;
	ExecutionConfig.ForcedPerspective = ECameraForcedPerspectivePolicy::ForceThirdPerson;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Shot_Execution_Orbit, ExecutionConfig);

	FCameraShotConfig DuelConfig;
	DuelConfig.DefaultLayer = ECameraShotLayer::Main;
	DuelConfig.DefaultPriority = 60;
	DuelConfig.ForcedPerspective = ECameraForcedPerspectivePolicy::None;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Shot_LockOn_Duel, DuelConfig);

	FCameraShotConfig ADSConfig;
	ADSConfig.DefaultLayer = ECameraShotLayer::Global;
	ADSConfig.DefaultPriority = 20;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Modifier_ADS, ADSConfig);

	CameraState->SetCameraCatalog(Catalog);

	// 1. 偏好切换
	CameraState->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	TestEqual(TEXT("偏好切入 1P 后有效视角为 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	CameraState->TogglePreferredPerspective();
	TestEqual(TEXT("再次切换偏好回到 3P"), CameraState->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	CameraState->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	TestEqual(TEXT("重新设回 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 2. 强制视角运镜覆盖 1P，回收后恢复 1P
	FCameraShotRequest DuelRequest;
	DuelRequest.ShotTag = CameraGameplayTags::Camera_Shot_LockOn_Duel;
	const FCameraShotHandle DuelHandle = CameraState->PushCameraShot(DuelRequest);
	TestEqual(TEXT("非强制视角运镜保持 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	TestEqual(TEXT("当前主运镜为 Duel"), CameraState->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_LockOn_Duel));

	FCameraShotRequest ExecRequest;
	ExecRequest.ShotTag = CameraGameplayTags::Camera_Shot_Execution_Orbit;
	const FCameraShotHandle ExecHandle = CameraState->PushCameraShot(ExecRequest);
	TestEqual(TEXT("高优先级强制 3P 运镜覆盖 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);
	TestEqual(TEXT("高优先级主运镜抢占 Duel"), CameraState->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_Execution_Orbit));

	// Global 修饰器不影响主层运镜结果
	FCameraShotRequest ADSRequest;
	ADSRequest.ShotTag = CameraGameplayTags::Camera_Modifier_ADS;
	const FCameraShotHandle ADSHandle = CameraState->PushCameraShot(ADSRequest);
	TestEqual(TEXT("Global 修饰器不抢占主层运镜"), CameraState->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_Execution_Orbit));

	CameraState->PopCameraShot(ExecHandle);
	TestEqual(TEXT("回收强制 3P 运镜后恢复 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	TestEqual(TEXT("回收高优先级主运镜后回落至 Duel"), CameraState->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_LockOn_Duel));

	CameraState->PopCameraShot(DuelHandle);
	CameraState->PopCameraShot(ADSHandle);
	TestFalse(TEXT("全部主运镜回收后无活跃主运镜"), CameraState->GetActiveMainShotTag().IsValid());

	// 3. 显式视角覆写按优先级仲裁
	const FCameraShotHandle LowOverride = CameraState->PushPerspectiveOverride(ECameraPerspective::ThirdPerson, 10, Pawn);
	TestEqual(TEXT("显式覆写 3P 生效"), CameraState->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	const FCameraShotHandle HighOverride = CameraState->PushPerspectiveOverride(ECameraPerspective::FirstPerson, 50, Pawn);
	TestEqual(TEXT("更高优先级 1P 覆写压过低优先级 3P 覆写"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	CameraState->PopPerspectiveOverride(HighOverride);
	TestEqual(TEXT("弹出高优先级覆写后退回低优先级 3P 覆写"), CameraState->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	CameraState->PopPerspectiveOverride(LowOverride);
	TestEqual(TEXT("全部覆写弹出后回到玩家偏好 1P"), CameraState->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraCatalogLookupTest, "YanGame.Camera.Catalog.Lookup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraCatalogLookupTest::RunTest(const FString& Parameters)
{
	UCameraCatalogDataAsset* Catalog = NewObject<UCameraCatalogDataAsset>();

	UCameraRigAsset* DummyRig = NewObject<UCameraRigAsset>(Catalog);
	UCameraShakeAsset* DummyShake = NewObject<UCameraShakeAsset>(Catalog);
	UAimAtActorCameraAction* DummyAction = NewObject<UAimAtActorCameraAction>(Catalog);

	FCameraShotConfig ShotConfig;
	ShotConfig.CameraRig = DummyRig;
	ShotConfig.DefaultLayer = ECameraShotLayer::Main;
	ShotConfig.DefaultPriority = 80;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Shot_DomainExpansion, ShotConfig);
	Catalog->ShakeAssets.Add(CameraGameplayTags::Camera_Shake_Hit_Heavy, DummyShake);
	Catalog->ActionTemplates.Add(CameraGameplayTags::Camera_Action_AimAtTarget, DummyAction);
	Catalog->MoverModeModifierTags.Add(FName(TEXT("Sliding")), CameraGameplayTags::Camera_Modifier_Slide);

	FCameraShotConfig OutConfig;
	TestTrue(TEXT("目录可查到已注册运镜配置"), Catalog->FindShotConfig(CameraGameplayTags::Camera_Shot_DomainExpansion, OutConfig));
	TestEqual(TEXT("运镜 Rig 匹配"), OutConfig.CameraRig.Get(), DummyRig);
	TestEqual(TEXT("运镜默认优先级匹配"), OutConfig.DefaultPriority, 80);

	TestFalse(TEXT("未注册运镜标签返回 false"), Catalog->FindShotConfig(CameraGameplayTags::Camera_Shot_Death, OutConfig));
	TestEqual(TEXT("震屏资产查询成功"), Catalog->FindShakeAsset(CameraGameplayTags::Camera_Shake_Hit_Heavy), static_cast<const UCameraShakeAsset*>(DummyShake));
	TestEqual(TEXT("动作模板查询成功"), Catalog->FindActionTemplate(CameraGameplayTags::Camera_Action_AimAtTarget), static_cast<const UCameraAction*>(DummyAction));
	TestEqual(TEXT("Mover 模式修饰器映射查询成功"), Catalog->FindMoverModifierTag(FName(TEXT("Sliding"))), FGameplayTag(CameraGameplayTags::Camera_Modifier_Slide));
	TestFalse(TEXT("未配置 Mover 模式返回空标签"), Catalog->FindMoverModifierTag(FName(TEXT("Walking"))).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraManagerViewTargetTest, "YanGame.Camera.Manager.ViewTargetAndSpectate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraManagerViewTargetTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AYanPlayerController* PC = TestWorld.World->SpawnActor<AYanPlayerController>();
	if (!TestNotNull(TEXT("控制器生成成功"), PC))
	{
		return false;
	}

	ULocalPlayer* TestLocalPlayer = NewObject<ULocalPlayer>(GEngine);
	PC->Player = TestLocalPlayer;
	TestTrue(TEXT("测试控制器具备本地玩家上下文"), PC->IsLocalPlayerController());

	TestEqual(TEXT("控制器默认使用 AGameplayCameraManager"), PC->PlayerCameraManagerClass.Get(), AGameplayCameraManager::StaticClass());

	AGameplayCameraManager* CameraManager = TestWorld.World->SpawnActor<AGameplayCameraManager>();
	if (!TestNotNull(TEXT("托管相机管理器生成成功"), CameraManager))
	{
		return false;
	}
	PC->PlayerCameraManager = CameraManager;
	CameraManager->InitializeFor(PC);

	AYanPlayerController* TargetController = TestWorld.World->SpawnActor<AYanPlayerController>();
	AYanPlayerState* TargetPS = TestWorld.World->SpawnActor<AYanPlayerState>();
	AHeroPawn* PawnA = TestWorld.World->SpawnActor<AHeroPawn>();
	AHeroPawn* PawnB = TestWorld.World->SpawnActor<AHeroPawn>();
	if (!TestNotNull(TEXT("目标控制器、PlayerState 与双角色生成成功"), TargetController)
		|| !TestNotNull(TEXT("TargetPS 有效"), TargetPS)
		|| !TestNotNull(TEXT("PawnA 有效"), PawnA)
		|| !TestNotNull(TEXT("PawnB 有效"), PawnB))
	{
		return false;
	}

	TargetController->PlayerState = TargetPS;
	TargetPS->SetOwner(TargetController);
	TargetController->Possess(PawnA);
	PawnA->GetCameraStateComponent()->SetPreferredPerspective(ECameraPerspective::FirstPerson);

	CameraManager->SetViewTarget(TargetPS);
	TestEqual(TEXT("SetViewTarget(PlayerState) 自动解析出存活 PawnA"), CameraManager->GetResolvedViewTargetPawn(), static_cast<APawn*>(PawnA));
	TestEqual(TEXT("追踪 PlayerState 保持有效"), CameraManager->GetTrackedViewTargetPlayerState(), static_cast<APlayerState*>(TargetPS));
	TestEqual(TEXT("控制器查询观战目标返回被追踪 PlayerState"), PC->GetSpectateTargetPlayerState(), static_cast<APlayerState*>(TargetPS));

	// 镜像模式遵循目标 1P；切换自由环绕后本地观察视角强制 3P
	TestEqual(TEXT("镜像观战下本地视角遵循目标 1P"), PawnA->GetCameraStateComponent()->GetLocalViewingPerspective(), ECameraPerspective::FirstPerson);
	CameraManager->SetSpectatorViewMode(ESpectatorViewMode::OrbitTarget);
	TestEqual(TEXT("自由环绕模式下本地观察视角强制 3P"), PawnA->GetCameraStateComponent()->GetLocalViewingPerspective(), ECameraPerspective::ThirdPerson);
	TestEqual(TEXT("自由环绕不篡改被观战者的有效视角"), PawnA->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 环绕旋转俯仰钳制与距离钳制
	CameraManager->SetSpectatorOrbitRotation(FRotator(150.0, 30.0, 0.0));
	TestTrue(TEXT("环绕俯仰角被钳制在合法范围"), CameraManager->GetSpectatorOrbitRotation().Pitch <= 80.0);
	CameraManager->AdjustSpectatorOrbitDistance(-10000.0f);
	TestTrue(TEXT("环绕距离不低于下限"), CameraManager->GetSpectatorOrbitDistance() >= 120.0f);

	// 目标 PlayerState 重生更换 PawnB 时，UpdateCamera 自动热重绑
	TargetController->Possess(PawnB);
	CameraManager->UpdateCamera(0.016f);
	TestEqual(TEXT("被观战者重生更换 Pawn 后热重绑到 PawnB"), CameraManager->GetResolvedViewTargetPawn(), static_cast<APawn*>(PawnB));

	PC->Player = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraHeroOrientationSyncTest, "YanGame.Camera.Input.OrientationSync", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraHeroOrientationSyncTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AHeroPawn* Pawn = TestWorld.World->SpawnActor<AHeroPawn>();
	if (!TestNotNull(TEXT("英雄角色生成成功"), Pawn))
	{
		return false;
	}

	UYanHeroInputComponent* InputComp = NewObject<UYanHeroInputComponent>(Pawn, TEXT("HeroInput"));
	InputComp->OrientationMode = EYanOrientationMode::FaceMovement;
	InputComp->RegisterComponent();

	UCameraStateComponent* CameraState = Pawn->GetCameraStateComponent();
	TestEqual(TEXT("初始 3P 保留 FaceMovement"), InputComp->OrientationMode, EYanOrientationMode::FaceMovement);

	CameraState->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	TestEqual(TEXT("切入 1P 自动强制 FaceCamera"), InputComp->OrientationMode, EYanOrientationMode::FaceCamera);

	CameraState->SetPreferredPerspective(ECameraPerspective::ThirdPerson);
	TestEqual(TEXT("切回 3P 自动恢复 FaceMovement"), InputComp->OrientationMode, EYanOrientationMode::FaceMovement);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
