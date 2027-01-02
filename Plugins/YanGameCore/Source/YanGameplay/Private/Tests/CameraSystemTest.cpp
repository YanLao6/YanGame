#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "Actions/AimAtActorCameraAction.h"
#include "Animation/AnimNotifyQueue.h"
#include "Camera/CameraAssetAuthoringLibrary.h"
#include "Camera/CameraCatalogDataAsset.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraCueLibrary.h"
#include "Camera/CameraGameplayTags.h"
#include "Camera/CameraStateComponent.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/Notifies/AnimNotifyState_CameraShot.h"
#include "Camera/Notifies/AnimNotify_CameraShake.h"
#include "Camera/Tasks/AbilityTask_ApplyCameraModifier.h"
#include "Camera/Tasks/AbilityTask_PlayCameraShot.h"
#include "Camera/Tasks/AbilityTask_SetCameraParameters.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/CameraAsset.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraEvaluationContextStack.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraSystemEvaluator.h"
#include "Core/CameraVariableCollection.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/WorldSettings.h"
#include "GameMode/YanGameMode.h"
#include "GameMode/YanGameState.h"
#include "Hero/HeroCamera.h"
#include "Hero/HeroPawn.h"
#include "Hero/YanHeroInputComponent.h"
#include "Nodes/Blends/PopBlendCameraNode.h"
#include "Nodes/Common/ArrayCameraNode.h"
#include "Nodes/Common/DampenPositionCameraNode.h"
#include "Nodes/Common/DampenRotationCameraNode.h"
#include "Player/YanPlayerController.h"
#include "Player/YanPlayerState.h"
#include "Player/YanSpectatorPawn.h"
#include "Spectate/SpectateStatusSource.h"

namespace CameraSystemTest
{
	struct FScopedTestWorld
	{
		UWorld* World = nullptr;
		FWorldContext* WorldContext = nullptr;
		UGameInstance* GameInstance = nullptr;

		FScopedTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			if (World && GEngine)
			{
				GameInstance = NewObject<UGameInstance>(GEngine);
				GameInstance->Init();

				WorldContext = &GEngine->CreateNewWorldContext(EWorldType::Game);
				WorldContext->SetCurrentWorld(World);
				WorldContext->OwningGameInstance = GameInstance;
				World->SetGameInstance(GameInstance);

				World->InitializeActorsForPlay(FURL());
				AYanGameState* GameState = World->SpawnActor<AYanGameState>();
				World->SetGameState(GameState);
				if (AWorldSettings* Settings = World->GetWorldSettings())
				{
					Settings->NotifyBeginPlay();
					Settings->NotifyMatchStarted();
				}
			}
		}

		~FScopedTestWorld()
		{
			if (World)
			{
				World->EndPlay(EEndPlayReason::Destroyed);
				World->DestroyWorld(/*bInformEngineOfWorld=*/false);
				if (GEngine)
				{
					GEngine->DestroyWorldContext(World);
				}
				World = nullptr;
			}
			if (GameInstance)
			{
				GameInstance->Shutdown();
				GameInstance = nullptr;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraAnimNotifyIsolationTest, "YanGame.Camera.Notify.ConcurrentShotIsolation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraAnimNotifyIsolationTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AHeroPawn* PawnA = TestWorld.World->SpawnActor<AHeroPawn>();
	AHeroPawn* PawnB = TestWorld.World->SpawnActor<AHeroPawn>();
	if (!TestNotNull(TEXT("PawnA 有效"), PawnA) || !TestNotNull(TEXT("PawnB 有效"), PawnB))
	{
		return false;
	}

	UCameraCatalogDataAsset* Catalog = NewObject<UCameraCatalogDataAsset>(TestWorld.World);
	FCameraShotConfig ExecConfig;
	ExecConfig.DefaultLayer = ECameraShotLayer::Main;
	ExecConfig.DefaultPriority = 100;
	ExecConfig.ForcedPerspective = ECameraForcedPerspectivePolicy::ForceThirdPerson;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Shot_Execution_Orbit, ExecConfig);

	PawnA->GetCameraStateComponent()->SetCameraCatalog(Catalog);
	PawnB->GetCameraStateComponent()->SetCameraCatalog(Catalog);
	PawnA->GetCameraStateComponent()->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	PawnB->GetCameraStateComponent()->SetPreferredPerspective(ECameraPerspective::FirstPerson);

	UAnimNotifyState_CameraShot* SharedNotifyState = NewObject<UAnimNotifyState_CameraShot>();
	SharedNotifyState->ShotTag = CameraGameplayTags::Camera_Shot_Execution_Orbit;
	SharedNotifyState->bAutoResolveContextualTarget = false;

	const FAnimNotifyEventReference DummyRef;
	SharedNotifyState->NotifyBegin(PawnA->SkeletalMesh, nullptr, 1.0f, DummyRef);
	SharedNotifyState->NotifyBegin(PawnB->SkeletalMesh, nullptr, 1.0f, DummyRef);

	TestEqual(TEXT("PawnA 激活共享处决通知后主运镜生效"), PawnA->GetCameraStateComponent()->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_Execution_Orbit));
	TestEqual(TEXT("PawnB 激活共享处决通知后主运镜生效"), PawnB->GetCameraStateComponent()->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_Execution_Orbit));
	TestEqual(TEXT("PawnA 被处决运镜强制切至 3P"), PawnA->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);
	TestEqual(TEXT("PawnB 被处决运镜强制切至 3P"), PawnB->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	// 结束 PawnA 不得误回收 PawnB
	SharedNotifyState->NotifyEnd(PawnA->SkeletalMesh, nullptr, DummyRef);
	TestFalse(TEXT("PawnA 结束通知后主运镜已回收"), PawnA->GetCameraStateComponent()->GetActiveMainShotTag().IsValid());
	TestEqual(TEXT("PawnA 结束通知后恢复偏好 1P"), PawnA->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	TestEqual(TEXT("PawnB 仍独立保持处决运镜"), PawnB->GetCameraStateComponent()->GetActiveMainShotTag(), FGameplayTag(CameraGameplayTags::Camera_Shot_Execution_Orbit));
	TestEqual(TEXT("PawnB 仍独立保持 3P"), PawnB->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	SharedNotifyState->NotifyEnd(PawnB->SkeletalMesh, nullptr, DummyRef);
	TestFalse(TEXT("PawnB 结束通知后主运镜已回收"), PawnB->GetCameraStateComponent()->GetActiveMainShotTag().IsValid());
	TestEqual(TEXT("PawnB 结束通知后恢复偏好 1P"), PawnB->GetCameraStateComponent()->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraCueViewedFilterTest, "YanGame.Camera.Cue.ViewedTargetFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraCueViewedFilterTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AYanPlayerController* ViewerPC = TestWorld.World->SpawnActor<AYanPlayerController>();
	AGameplayCameraManager* CameraManager = TestWorld.World->SpawnActor<AGameplayCameraManager>();
	AHeroPawn* ViewedPawn = TestWorld.World->SpawnActor<AHeroPawn>();
	AHeroPawn* UnviewedPawn = TestWorld.World->SpawnActor<AHeroPawn>();
	if (!TestNotNull(TEXT("对象创建成功"), ViewerPC) || !TestNotNull(TEXT("Manager 有效"), CameraManager)
		|| !TestNotNull(TEXT("ViewedPawn 有效"), ViewedPawn) || !TestNotNull(TEXT("UnviewedPawn 有效"), UnviewedPawn))
	{
		return false;
	}

	ULocalPlayer* TestLocalPlayer = NewObject<ULocalPlayer>(GEngine);
	ViewerPC->Player = TestLocalPlayer;
	ViewerPC->PlayerCameraManager = CameraManager;
	CameraManager->InitializeFor(ViewerPC);
	CameraManager->SetViewTarget(ViewedPawn);

	UCameraCatalogDataAsset* Catalog = NewObject<UCameraCatalogDataAsset>(TestWorld.World);
	FCameraShotConfig TransientModConfig;
	TransientModConfig.DefaultLayer = ECameraShotLayer::Global;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Modifier_Sprint, TransientModConfig);

	ViewedPawn->GetCameraStateComponent()->SetCameraCatalog(Catalog);
	UnviewedPawn->GetCameraStateComponent()->SetCameraCatalog(Catalog);

	const bool bUnviewedTriggered = UCameraCueLibrary::PlayCameraImpulseForViewedTarget(
		UnviewedPawn,
		FGameplayTag(),
		1.0f,
		CameraGameplayTags::Camera_Modifier_Sprint,
		0.1f);
	TestFalse(TEXT("未被本地观看的角色不会触发冲击反馈"), bUnviewedTriggered);

	const bool bViewedTriggered = UCameraCueLibrary::PlayCameraImpulseForViewedTarget(
		ViewedPawn,
		FGameplayTag(),
		1.0f,
		CameraGameplayTags::Camera_Modifier_Sprint,
		0.1f);
	TestTrue(TEXT("正被本地观看的角色成功触发冲击修饰器"), bViewedTriggered);

	ViewerPC->Player = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpectateControllerModesAndStatusTest, "YanGame.Camera.Spectate.ModesAndStatusSource", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSpectateControllerModesAndStatusTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AYanPlayerController* ViewerPC = TestWorld.World->SpawnActor<AYanPlayerController>();
	AGameplayCameraManager* CameraManager = TestWorld.World->SpawnActor<AGameplayCameraManager>();
	AYanPlayerController* TargetPC = TestWorld.World->SpawnActor<AYanPlayerController>();
	AYanPlayerState* TargetPS = TestWorld.World->SpawnActor<AYanPlayerState>();
	AYanPlayerState* KillerPS = TestWorld.World->SpawnActor<AYanPlayerState>();
	AHeroPawn* TargetPawn = TestWorld.World->SpawnActor<AHeroPawn>();
	AYanSpectatorPawn* SpectatorPawn = TestWorld.World->SpawnActor<AYanSpectatorPawn>();

	if (!TestNotNull(TEXT("观战控制器创建成功"), ViewerPC)
		|| !TestNotNull(TEXT("相机管理器创建成功"), CameraManager)
		|| !TestNotNull(TEXT("目标控制器创建成功"), TargetPC)
		|| !TestNotNull(TEXT("目标 PlayerState 创建成功"), TargetPS)
		|| !TestNotNull(TEXT("击杀者 PlayerState 创建成功"), KillerPS)
		|| !TestNotNull(TEXT("目标 Pawn 创建成功"), TargetPawn)
		|| !TestNotNull(TEXT("观战 Pawn 创建成功"), SpectatorPawn))
	{
		return false;
	}

	// 验证观战 Pawn 挂载托管 GameplayCamera
	TestNotNull(TEXT("观战 Pawn 挂载 GameplayCamera 组件"), SpectatorPawn->GameplayCamera.Get());
	if (SpectatorPawn->GameplayCamera)
	{
		TestFalse(TEXT("观战 Pawn 的相机组件关闭独立求值模式"), SpectatorPawn->GameplayCamera->bRunStandaloneCameraSystem);
	}

	// 验证击杀者记录
	TargetPS->SetLastKillerPlayerState(KillerPS);
	TestEqual(TEXT("PlayerState 正确记录击杀者"), TargetPS->GetLastKillerPlayerState(), static_cast<APlayerState*>(KillerPS));

	ULocalPlayer* TestLocalPlayer = NewObject<ULocalPlayer>(GEngine);
	ViewerPC->Player = TestLocalPlayer;
	ViewerPC->PlayerCameraManager = CameraManager;
	CameraManager->InitializeFor(ViewerPC);

	TargetPC->PlayerState = TargetPS;
	TargetPS->SetOwner(TargetPC);
	TargetPS->SetPlayerName(TEXT("TargetPlayer"));
	TargetPC->Possess(TargetPawn);

	// 订阅事件驱动的 ISpectateStatusSource
	int32 StatusEventCount = 0;
	FSpectateDisplayStatus LatestStatus;
	ISpectateStatusSource* StatusSource = Cast<ISpectateStatusSource>(ViewerPC);
	if (!TestNotNull(TEXT("AYanPlayerController 实现 ISpectateStatusSource"), StatusSource))
	{
		ViewerPC->Player = nullptr;
		return false;
	}

	const FDelegateHandle Handle = StatusSource->GetOnSpectateDisplayStatusChanged().AddLambda(
		[&StatusEventCount, &LatestStatus](const FSpectateDisplayStatus& InStatus)
		{
			++StatusEventCount;
			LatestStatus = InStatus;
		});

	ViewerPC->ChangeState(NAME_Spectating);
	CameraManager->SetViewTarget(TargetPS);
	TestEqual(TEXT("SetViewTarget(PlayerState) 同步更新基类 ViewTarget.PlayerState"), CameraManager->ViewTarget.GetPlayerState(), static_cast<APlayerState*>(TargetPS));
	TestEqual(TEXT("SetViewTarget(PlayerState) 正确解析目标 Pawn"), CameraManager->GetResolvedViewTargetPawn(), static_cast<APawn*>(TargetPawn));
	TestTrue(TEXT("视角切换防抖冷却标签已注册"), CameraGameplayTags::Cooldown_TogglePerspective.GetTag().IsValid());
	ViewerPC->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
	TargetPawn->GetCameraStateComponent()->SetPreferredPerspective(ECameraPerspective::FirstPerson);

	const FSpectateDisplayStatus Mirror1PStatus = StatusSource->GetSpectateDisplayStatus();
	TestEqual(TEXT("镜像 1P 快照目标名正确"), Mirror1PStatus.TargetPlayerName, FString(TEXT("TargetPlayer")));
	TestTrue(TEXT("状态变更事件已推送而无需轮询"), StatusEventCount > 0);

	// OrbitTarget 下鼠标旋转路由至 SpectatorOrbitRotation
	ViewerPC->SetSpectatorViewMode(ESpectatorViewMode::OrbitTarget);
	TestEqual(TEXT("切换自由环绕模式成功"), ViewerPC->GetSpectatorViewMode(), ESpectatorViewMode::OrbitTarget);
	const FRotator OrbitBefore = CameraManager->GetSpectatorOrbitRotation();
	ViewerPC->RouteSpectatorLookInput(15.0f, -10.0f);
	const FRotator OrbitAfter = CameraManager->GetSpectatorOrbitRotation();
	TestFalse(TEXT("OrbitTarget 下鼠标输入驱动观战环绕旋转"), OrbitAfter.Equals(OrbitBefore, 0.01f));

	// 模式循环 OrbitTarget -> FreeCamera -> MirrorTarget
	ViewerPC->CycleSpectatorViewMode();
	TestEqual(TEXT("CycleSpectatorViewMode 从 OrbitTarget 切到 FreeCamera"), ViewerPC->GetSpectatorViewMode(), ESpectatorViewMode::FreeCamera);
	ViewerPC->CycleSpectatorViewMode();
	TestEqual(TEXT("CycleSpectatorViewMode 从 FreeCamera 回到 MirrorTarget"), ViewerPC->GetSpectatorViewMode(), ESpectatorViewMode::MirrorTarget);

	// MirrorTarget 下鼠标输入不篡改环绕旋转
	const FRotator OrbitLocked = CameraManager->GetSpectatorOrbitRotation();
	ViewerPC->RouteSpectatorLookInput(25.0f, 10.0f);
	TestTrue(TEXT("MirrorTarget 下观战鼠标输入不篡改环绕角"), CameraManager->GetSpectatorOrbitRotation().Equals(OrbitLocked, 0.01f));

	StatusSource->GetOnSpectateDisplayStatusChanged().Remove(Handle);
	ViewerPC->Player = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpectateEnterDefaultsAndToggleTest, "YanGame.Camera.Spectate.EnterDefaultsAndToggle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSpectateEnterDefaultsAndToggleTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	TestWorld.World->GetWorldSettings()->DefaultGameMode = AYanGameMode::StaticClass();
	TestWorld.World->SetGameMode(FURL());
	AYanGameMode* GameMode = TestWorld.World->GetAuthGameMode<AYanGameMode>();
	AGameStateBase* GameState = TestWorld.World->GetGameState();
	if (!TestNotNull(TEXT("GameMode 创建成功"), GameMode) || !TestNotNull(TEXT("GameState 存在"), GameState))
	{
		return false;
	}

	AYanPlayerController* PlayerAPC = TestWorld.World->SpawnActor<AYanPlayerController>();
	AYanPlayerController* PlayerBPC = TestWorld.World->SpawnActor<AYanPlayerController>();
	if (!PlayerAPC || !PlayerBPC)
	{
		return false;
	}
	if (!PlayerAPC->PlayerState)
	{
		PlayerAPC->InitPlayerState();
	}
	if (!PlayerBPC->PlayerState)
	{
		PlayerBPC->InitPlayerState();
	}

	AYanPlayerState* PlayerAPS = PlayerAPC->GetYanPlayerState();
	AYanPlayerState* PlayerBPS = PlayerBPC->GetYanPlayerState();
	AHeroPawn* PawnA = TestWorld.World->SpawnActor<AHeroPawn>();
	AHeroPawn* PawnB = TestWorld.World->SpawnActor<AHeroPawn>();
	AGameplayCameraManager* CamMgrA = TestWorld.World->SpawnActor<AGameplayCameraManager>();

	if (!PlayerAPS || !PlayerBPS || !PawnA || !PawnB || !CamMgrA)
	{
		return false;
	}

	ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
	PlayerAPC->Player = LocalPlayer;
	PlayerAPC->PlayerCameraManager = CamMgrA;
	CamMgrA->InitializeFor(PlayerAPC);

	PlayerAPC->Possess(PawnA);
	PlayerBPC->Possess(PawnB);
	if (UAbilitySystemComponent* PlayerAASC = PlayerAPS->GetAbilitySystemComponent())
	{
		PlayerAASC->InitAbilityActorInfo(PlayerAPS, PawnA);
	}

	// 默认偏好视角为第三人称
	TestEqual(TEXT("默认偏好视角为第三人称"), PlayerAPS->GetPreferredPerspective(), ECameraPerspective::ThirdPerson);

	// 有其他可观战玩家时，主动进入观战默认看对方 MirrorTarget
	PlayerAPC->EnterSpectate();
	TestTrue(TEXT("EnterSpectate 成功进入观战"), PlayerAPC->IsSpectating());
	TestEqual(TEXT("默认锁定另一位玩家为观战目标"), PlayerAPC->GetSpectateTargetPlayerState(), static_cast<APlayerState*>(PlayerBPS));
	TestEqual(TEXT("默认观战模式为 MirrorTarget"), PlayerAPC->GetSpectatorViewMode(), ESpectatorViewMode::MirrorTarget);

	// 模拟客户端收到 OnRep_Pawn(nullptr) 触发 AutoManageActiveCameraTarget(this)：不能覆盖已锁定的观战目标
	PlayerAPC->AutoManageActiveCameraTarget(PlayerAPC);
	TestEqual(TEXT("AutoManageActiveCameraTarget 不得覆盖已追踪玩家 PlayerState"), PlayerAPC->GetSpectateTargetPlayerState(), static_cast<APlayerState*>(PlayerBPS));
	TestEqual(TEXT("AutoManageActiveCameraTarget 不得覆盖 ViewTarget"), PlayerAPC->GetViewTarget(), static_cast<AActor*>(PawnB));

	// 从观战模式切至游离自由视角
	PlayerAPC->SpectateFreeCamera();
	TestEqual(TEXT("SpectateFreeCamera 切换为 FreeCamera"), PlayerAPC->GetSpectatorViewMode(), ESpectatorViewMode::FreeCamera);
	TestNull(TEXT("FreeCamera 模式下无追踪目标 PlayerState"), PlayerAPC->GetSpectateTargetPlayerState());

	// 退出观战恢复自己原 Pawn，并保留/还原 ASC Avatar 与 bRetainAbilitySystemOnUnpossess
	PlayerAPC->LeaveSpectate();
	TestFalse(TEXT("LeaveSpectate 成功退出观战"), PlayerAPC->IsSpectating());
	TestEqual(TEXT("退出观战回到原 Pawn"), PlayerAPC->GetPawn().Get(), static_cast<APawn*>(PawnA));
	TestFalse(TEXT("退出观战后还原 bRetainAbilitySystemOnUnpossess"), PawnA->bRetainAbilitySystemOnUnpossess);
	if (const UAbilitySystemComponent* PlayerAASC = PlayerAPS->GetAbilitySystemComponent())
	{
		TestEqual(TEXT("退出观战后 ASC AvatarActor 保持为原 Pawn"), PlayerAASC->GetAvatarActor(), static_cast<AActor*>(PawnA));
	}

	// 无其他玩家时进入观战回退 FreeCamera
	GameState->RemovePlayerState(PlayerBPS);
	TestEqual(TEXT("移除其他玩家后 PlayerArray 仅剩本地玩家"), GameState->PlayerArray.Num(), 1);
	PlayerAPC->EnterSpectate();
	TestTrue(TEXT("单人EnterSpectate 仍能进入观战"), PlayerAPC->IsSpectating());
	TestNull(TEXT("无其他玩家时观战目标为空"), PlayerAPC->GetSpectateTargetPlayerState());
	TestEqual(TEXT("无其他玩家时回退为 FreeCamera"), PlayerAPC->GetSpectatorViewMode(), ESpectatorViewMode::FreeCamera);
	PlayerAPC->LeaveSpectate();

	PlayerAPC->Player = nullptr;
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraAuthoringResponsiveDampingTest, "YanGame.Camera.Authoring.ResponsiveDamping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraAuthoringResponsiveDampingTest::RunTest(const FString& Parameters)
{
	UCameraVariableCollection* VarCollection = NewObject<UCameraVariableCollection>(GetTransientPackage());
	const FCameraVariableBindingTable Bindings = UCameraAssetAuthoringLibrary::PopulateDefaultVariableCollection(VarCollection);

	UCameraRigAsset* ThirdPersonRig = NewObject<UCameraRigAsset>(GetTransientPackage());
	TestTrue(TEXT("ConfigureThirdPersonRig 成功"), UCameraAssetAuthoringLibrary::ConfigureThirdPersonRig(ThirdPersonRig, Bindings));

	UArrayCameraNode* ThirdPersonRoot = Cast<UArrayCameraNode>(ThirdPersonRig->RootNode);
	TestNotNull(TEXT("ThirdPersonRoot 为 ArrayCameraNode"), ThirdPersonRoot);
	bool bFoundThirdPersonDamping = false;
	if (ThirdPersonRoot)
	{
		for (UCameraNode* Child : ThirdPersonRoot->Children)
		{
			if (const UDampenPositionCameraNode* Dampen = Cast<UDampenPositionCameraNode>(Child))
			{
				bFoundThirdPersonDamping = true;
				TestTrue(TEXT("3P 前向阻尼频率 W0 >= 10 rad/s 防止相机定死原地"), Dampen->ForwardDampingFactor.Value >= 10.0f);
				TestTrue(TEXT("3P 侧向阻尼频率 W0 >= 10 rad/s"), Dampen->LateralDampingFactor.Value >= 10.0f);
			}
		}
	}
	TestTrue(TEXT("3P Rig 包含 DampenPosition 节点"), bFoundThirdPersonDamping);

	UCameraRigAsset* FreeRig = NewObject<UCameraRigAsset>(GetTransientPackage());
	TestTrue(TEXT("ConfigureSpectatorFreeRig 成功"), UCameraAssetAuthoringLibrary::ConfigureSpectatorFreeRig(FreeRig));

	UArrayCameraNode* FreeRoot = Cast<UArrayCameraNode>(FreeRig->RootNode);
	TestNotNull(TEXT("FreeRoot 为 ArrayCameraNode"), FreeRoot);
	bool bFoundFreeRotation = false;
	bool bFoundFreePosDamp = false;
	bool bFoundFreeRotDamp = false;
	if (FreeRoot)
	{
		for (UCameraNode* Child : FreeRoot->Children)
		{
			if (const UResolvedViewRotationCameraNode* RotNode = Cast<UResolvedViewRotationCameraNode>(Child))
			{
				bFoundFreeRotation = true;
				TestTrue(TEXT("FreeCamera 旋转节点直接驱动 CameraPose"), RotNode->bApplyToCameraPose);
			}
			else if (const UDampenPositionCameraNode* DampenPos = Cast<UDampenPositionCameraNode>(Child))
			{
				bFoundFreePosDamp = true;
				TestTrue(TEXT("FreeCamera 位置阻尼频率 W0 >= 10 rad/s"), DampenPos->ForwardDampingFactor.Value >= 10.0f);
			}
			else if (const UDampenRotationCameraNode* DampenRot = Cast<UDampenRotationCameraNode>(Child))
			{
				bFoundFreeRotDamp = true;
				TestTrue(TEXT("FreeCamera 旋转阻尼频率 W0 >= 10 rad/s"), DampenRot->YawDampingFactor.Value >= 10.0f);
			}
		}
	}
	TestTrue(TEXT("FreeCamera Rig 包含 UResolvedViewRotationCameraNode"), bFoundFreeRotation);
	TestTrue(TEXT("FreeCamera Rig 包含位置阻尼"), bFoundFreePosDamp);
	TestTrue(TEXT("FreeCamera Rig 包含旋转阻尼"), bFoundFreeRotDamp);

	// 校验导演定向特写 Rig：包含 UDirectedShotCameraNode 且不包含读取玩家鼠标输入的 UResolvedViewRotationCameraNode
	UCameraRigAsset* DirectedRig = NewObject<UCameraRigAsset>(GetTransientPackage());
	TestTrue(TEXT("ConfigureDirectedShotRig 成功"),
		UCameraAssetAuthoringLibrary::ConfigureDirectedShotRig(
			DirectedRig,
			FVector(155.0, -85.0, 18.0),
			FVector(0.0, 0.0, 42.0),
			0.30f,
			-8.0f,
			true,
			55.0f));

	UArrayCameraNode* DirectedRoot = Cast<UArrayCameraNode>(DirectedRig->RootNode);
	TestNotNull(TEXT("DirectedRoot 为 ArrayCameraNode"), DirectedRoot);
	bool bFoundDirectedNode = false;
	bool bFoundPlayerInputNode = false;
	if (DirectedRoot)
	{
		for (UCameraNode* Child : DirectedRoot->Children)
		{
			if (Cast<UDirectedShotCameraNode>(Child))
			{
				bFoundDirectedNode = true;
			}
			if (Cast<UResolvedViewRotationCameraNode>(Child))
			{
				bFoundPlayerInputNode = true;
			}
		}
	}
	TestTrue(TEXT("DirectedShotRig 包含 UDirectedShotCameraNode"), bFoundDirectedNode);
	TestFalse(TEXT("DirectedShotRig 不包含玩家输入旋转节点"), bFoundPlayerInputNode);

	// 校验 ComputeDirectedPose 左右侧向镜像数学
	const FVector AnchorLoc(0.0, 0.0, 100.0);
	const FVector AnchorFwd(1.0, 0.0, 0.0);
	const FVector LeftWallVictim(0.0, -41.4, 100.0);
	const FVector RightWallVictim(0.0, 41.4, 100.0);

	FVector CamLocLeft = FVector::ZeroVector;
	FRotator CamRotLeft = FRotator::ZeroRotator;
	FVector LookAtLeft = FVector::ZeroVector;
	UDirectedShotCameraNode::ComputeDirectedPose(
		AnchorLoc, AnchorFwd, &LeftWallVictim, -1.0f,
		FVector(155.0, -85.0, 18.0), FVector(0.0, 0.0, 42.0),
		0.30f, -8.0f, true,
		CamLocLeft, CamRotLeft, LookAtLeft);

	FVector CamLocRight = FVector::ZeroVector;
	FRotator CamRotRight = FRotator::ZeroRotator;
	FVector LookAtRight = FVector::ZeroVector;
	UDirectedShotCameraNode::ComputeDirectedPose(
		AnchorLoc, AnchorFwd, &RightWallVictim, 1.0f,
		FVector(155.0, -85.0, 18.0), FVector(0.0, 0.0, 42.0),
		0.30f, -8.0f, true,
		CamLocRight, CamRotRight, LookAtRight);

	TestTrue(TEXT("左墙特写机位位于攻方右侧开放空间 (+Y)"), CamLocLeft.Y > 80.0);
	TestTrue(TEXT("右墙特写机位位于攻方左侧开放空间 (-Y)"), CamLocRight.Y < -80.0);
	TestTrue(TEXT("左右墙特写机位 Y 轴精确对称"), FMath::IsNearlyEqual(CamLocLeft.Y, -CamLocRight.Y, 0.01));
	TestTrue(TEXT("左右墙特写 Dutch Roll 精确反向"), FMath::IsNearlyEqual(CamRotLeft.Roll, -CamRotRight.Roll, 0.01));
	TestTrue(TEXT("前方特写机位朝向回看角色 (-X 分量)"), CamRotLeft.Vector().X < -0.5);

	// 校验 BlendTime=0 装配 UPopBlendCameraNode 0 帧硬切，以及 AnchorSocketName / NearClippingPlane 透传
	UCameraRigAsset* HardCutRig = NewObject<UCameraRigAsset>(GetTransientPackage());
	TestTrue(TEXT("ConfigureDirectedShotRig 0s 硬切配置成功"),
		UCameraAssetAuthoringLibrary::ConfigureDirectedShotRig(
			HardCutRig,
			FVector(52.0, 0.0, 10.0),
			FVector(0.0, 0.0, 10.0),
			0.0f,
			0.0f,
			false,
			20.0f,
			0.0f,
			0.0f,
			0.0f,
			false,
			0.0f,
			0.0f,
			TEXT("head"),
			3.0f));

	TestEqual(TEXT("EnterBlendTime=0 生成 1 条硬切 EnterTransition"), HardCutRig->EnterTransitions.Num(), 1);
	TestEqual(TEXT("ExitBlendTime=0 生成 1 条硬切 ExitTransition"), HardCutRig->ExitTransitions.Num(), 1);
	if (HardCutRig->EnterTransitions.Num() == 1)
	{
		TestNotNull(TEXT("EnterTransition 装配 UPopBlendCameraNode"), Cast<UPopBlendCameraNode>(HardCutRig->EnterTransitions[0]->Blend));
	}
	if (HardCutRig->ExitTransitions.Num() == 1)
	{
		TestNotNull(TEXT("ExitTransition 装配 UPopBlendCameraNode"), Cast<UPopBlendCameraNode>(HardCutRig->ExitTransitions[0]->Blend));
	}

	const UArrayCameraNode* HardCutRoot = Cast<UArrayCameraNode>(HardCutRig->RootNode);
	const UDirectedShotCameraNode* HardCutDirected = nullptr;
	if (HardCutRoot)
	{
		for (UCameraNode* Child : HardCutRoot->Children)
		{
			if (const UDirectedShotCameraNode* Typed = Cast<UDirectedShotCameraNode>(Child))
			{
				HardCutDirected = Typed;
				break;
			}
		}
	}
	TestNotNull(TEXT("HardCutRig 包含 UDirectedShotCameraNode"), HardCutDirected);
	if (HardCutDirected)
	{
		TestEqual(TEXT("AnchorSocketName 透传为 head"), HardCutDirected->AnchorSocketName, FName(TEXT("head")));
		TestTrue(TEXT("NearClippingPlane 透传为 3.0cm"), FMath::IsNearlyEqual(HardCutDirected->NearClippingPlane, 3.0f, 0.01f));
	}

	// 校验 ResolveAnchorLocation 在缺少指定插槽时安全回退至 ActorLocation
	CameraSystemTest::FScopedTestWorld AnchorWorld;
	if (AnchorWorld.World)
	{
		AHeroPawn* DummyPawn = AnchorWorld.World->SpawnActor<AHeroPawn>(FVector(120.0, 340.0, 560.0), FRotator::ZeroRotator);
		const FVector FallbackLoc = UDirectedShotCameraNode::ResolveAnchorLocation(DummyPawn, TEXT("NonExistentSocket"));
		TestTrue(TEXT("缺失指定骨骼插槽时 ResolveAnchorLocation 安全回退至 ActorLocation"),
			FVector::Dist(FallbackLoc, FVector(120.0, 340.0, 560.0)) < 0.5);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraSwitchToUnmanagedCameraWithGlobalModifierTest, "YanGame.Camera.Manager.SwitchToUnmanagedCameraWithGlobalModifier", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCameraSwitchToUnmanagedCameraWithGlobalModifierTest::RunTest(const FString& Parameters)
{
	CameraSystemTest::FScopedTestWorld TestWorld;
	if (!TestNotNull(TEXT("测试世界创建成功"), TestWorld.World))
	{
		return false;
	}

	AYanPlayerController* PC = TestWorld.World->SpawnActor<AYanPlayerController>();
	AGameplayCameraManager* CameraManager = TestWorld.World->SpawnActor<AGameplayCameraManager>();
	AHeroPawn* HeroPawn = TestWorld.World->SpawnActor<AHeroPawn>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	APawn* UnmanagedPawn = TestWorld.World->SpawnActor<APawn>(FVector(2000.0, 0.0, 100.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("控制器创建成功"), PC)
		|| !TestNotNull(TEXT("相机管理器创建成功"), CameraManager)
		|| !TestNotNull(TEXT("托管相机角色创建成功"), HeroPawn)
		|| !TestNotNull(TEXT("传统相机角色创建成功"), UnmanagedPawn))
	{
		return false;
	}

	UCameraComponent* LegacyCamera = NewObject<UCameraComponent>(UnmanagedPawn, TEXT("LegacyCamera"));
	LegacyCamera->RegisterComponent();
	UnmanagedPawn->SetRootComponent(LegacyCamera);
	UnmanagedPawn->SetActorLocation(FVector(2000.0, 0.0, 100.0));

	UCameraVariableCollection* VarCollection = NewObject<UCameraVariableCollection>(TestWorld.World);
	const FCameraVariableBindingTable Bindings = UCameraAssetAuthoringLibrary::PopulateDefaultVariableCollection(VarCollection);

	UCameraRigAsset* FirstPersonRig = NewObject<UCameraRigAsset>(TestWorld.World);
	UCameraRigAsset* ThirdPersonRig = NewObject<UCameraRigAsset>(TestWorld.World);
	UCameraRigAsset* SprintModifierRig = NewObject<UCameraRigAsset>(TestWorld.World);
	TestTrue(TEXT("1P Rig 构建成功"), UCameraAssetAuthoringLibrary::ConfigureFirstPersonRig(FirstPersonRig, Bindings));
	TestTrue(TEXT("3P Rig 构建成功"), UCameraAssetAuthoringLibrary::ConfigureThirdPersonRig(ThirdPersonRig, Bindings));
	TestTrue(TEXT("冲刺 Global 修饰器 Rig 构建成功"),
		UCameraAssetAuthoringLibrary::ConfigureModifierRig(SprintModifierRig, FVector(-30.0, 0.0, 0.0), FRotator::ZeroRotator, 98.0f, 0.1f, 0.25f));

	UCameraCatalogDataAsset* Catalog = NewObject<UCameraCatalogDataAsset>(TestWorld.World);
	FCameraShotConfig SprintConfig;
	SprintConfig.CameraRig = SprintModifierRig;
	SprintConfig.DefaultLayer = ECameraShotLayer::Global;
	SprintConfig.DefaultPriority = 15;
	Catalog->ShotConfigs.Add(CameraGameplayTags::Camera_Modifier_Sprint, SprintConfig);

	UCameraAsset* HeroCameraAsset = NewObject<UCameraAsset>(TestWorld.World);
	TestTrue(TEXT("HeroCameraAsset 构建成功"),
		UCameraAssetAuthoringLibrary::ConfigureHeroCameraAsset(HeroCameraAsset, FirstPersonRig, ThirdPersonRig, nullptr, Catalog));

	HeroPawn->GameplayCamera->CameraReference.SetCameraAsset(HeroCameraAsset);
	HeroPawn->GameplayCamera->bRunStandaloneCameraSystem = false;
	HeroPawn->GetCameraStateComponent()->SetCameraCatalog(Catalog);

	ULocalPlayer* TestLocalPlayer = NewObject<ULocalPlayer>(GEngine);
	PC->Player = TestLocalPlayer;
	PC->PlayerCameraManager = CameraManager;
	CameraManager->InitializeFor(PC);

	// 1. 先切至托管角色并开启 Global 修饰器（模拟冲刺状态）
	CameraManager->SetViewTarget(HeroPawn);
	FCameraShotRequest SprintRequest;
	SprintRequest.ShotTag = CameraGameplayTags::Camera_Modifier_Sprint;
	SprintRequest.LayerOverride = ECameraShotLayer::Global;
	SprintRequest.bOverrideLayer = true;
	SprintRequest.bLocalOnly = true;
	HeroPawn->GetCameraStateComponent()->PushCameraShot(SprintRequest);

	HeroPawn->GameplayCamera->TickComponent(0.016f, LEVELTICK_All, nullptr);
	CameraManager->UpdateCamera(0.016f);
	TestTrue(TEXT("初始镜头位于托管角色附近"), CameraManager->GetCameraLocation().X < 500.0);

	// 2. 切至仅挂 UCameraComponent 的角色，并模拟旧托管相机组件失活；镜头必须正确切至目标而非被冻结修饰器锁死在原角色
	CameraManager->SetViewTarget(UnmanagedPawn);
	HeroPawn->GameplayCamera->Deactivate();
	for (int32 Step = 0; Step < 12; ++Step)
	{
		CameraManager->UpdateCamera(0.05f);
	}

	const FVector UnmanagedCamLoc = CameraManager->GetCameraLocation();
	TestEqual(TEXT("ViewTarget 已切换为传统相机角色"), CameraManager->GetViewTarget(), static_cast<AActor*>(UnmanagedPawn));
	TestEqual(TEXT("解析目标 Pawn 已切换为传统相机角色"), CameraManager->GetResolvedViewTargetPawn(), UnmanagedPawn);
	TestTrue(FString::Printf(TEXT("切换后镜头世界位置已跟随传统相机角色 (Actual=%s)"), *UnmanagedCamLoc.ToCompactString()), UnmanagedCamLoc.X > 1500.0);

	if (TSharedPtr<UE::Cameras::FCameraSystemEvaluator> Evaluator = CameraManager->GetCameraSystemEvaluator())
	{
		TSharedPtr<UE::Cameras::FCameraEvaluationContext> ActiveContext;
		Evaluator->GetEvaluationContextStack().FindContextByPredicate(
			[&ActiveContext](TSharedRef<UE::Cameras::FCameraEvaluationContext> Context)
			{
				ActiveContext = Context;
				return false;
			});
		if (ActiveContext.IsValid())
		{
			TestTrue(TEXT("非托管目标求值上下文的 InitialResult 已标记为有效"), ActiveContext->GetInitialResult().bIsValid);
		}
	}

	// 3. 切回托管角色后镜头能正常恢复跟随
	CameraManager->SetViewTarget(HeroPawn);
	for (int32 Step = 0; Step < 12; ++Step)
	{
		HeroPawn->GameplayCamera->TickComponent(0.05f, LEVELTICK_All, nullptr);
		CameraManager->UpdateCamera(0.05f);
	}
	const FVector ReturnedCamLoc = CameraManager->GetCameraLocation();
	TestEqual(TEXT("ViewTarget 已切回托管角色"), CameraManager->GetViewTarget(), static_cast<AActor*>(HeroPawn));
	TestTrue(FString::Printf(TEXT("切回后镜头世界位置恢复至托管角色附近 (Actual=%s)"), *ReturnedCamLoc.ToCompactString()), ReturnedCamLoc.X < 500.0);

	PC->Player = nullptr;
	return true;
}
#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
