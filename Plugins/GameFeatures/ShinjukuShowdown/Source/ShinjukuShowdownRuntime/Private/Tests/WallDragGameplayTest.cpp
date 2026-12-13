#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Abilities/YanBlockAbility.h"
#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "Camera/CameraStateComponent.h"
#include "Clinch/YanClinchAuthorityComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "Misc/ScopeExit.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "WallDrag/UGameplayAbility_WallDrag.h"
#include "WallDrag/WallDragConfigDataAsset.h"
#include "WallDrag/WallDragGameplayTags.h"
#include "WallDrag/WallDragSessionComponent.h"
#include "WallDrag/WallDragTargetingFilter.h"

namespace
{
	UWorld* CreateWallDragTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes       = true;
		IVS.bCreatePhysicsScene     = true;
		IVS.bEnableTraceCollision   = true;
		IVS.bAllowAudioPlayback     = false;
		IVS.bRequiresHitProxies     = false;
		IVS.bTransactional          = false;

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, NAME_None, nullptr, true, EShaderPlatform::SP_NumPlatforms, &IVS);
		if (World)
		{
			World->AddToRoot();
			World->InitializeActorsForPlay(FURL());
		}
		return World;
	}

	void DestroyWallDragTestWorld(UWorld* World)
	{
		if (World)
		{
			World->RemoveFromRoot();
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}

	struct FWallDragTestPawnRig
	{
		APawn* Pawn = nullptr;
		UCapsuleComponent* Capsule = nullptr;
		UModularAbilitySystemComponent* ASC = nullptr;
		UCharacterMoverComponent* Mover = nullptr;
		UYanHealthComponent* Health = nullptr;
		UCameraStateComponent* Camera = nullptr;
	};

	FWallDragTestPawnRig SpawnWallDragTestPawn(UWorld& World, const FVector& Location, const FRotator& Rotation)
	{
		FWallDragTestPawnRig Rig;
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Rig.Pawn = World.SpawnActor<APawn>(Location, Rotation, SpawnParams);
		if (!Rig.Pawn)
		{
			return Rig;
		}

		Rig.Capsule = NewObject<UCapsuleComponent>(Rig.Pawn, TEXT("TestCapsule"));
		Rig.Capsule->InitCapsuleSize(34.0f, 90.0f);
		Rig.Capsule->SetCollisionObjectType(ECC_Pawn);
		Rig.Capsule->SetCollisionResponseToAllChannels(ECR_Block);
		Rig.Pawn->SetRootComponent(Rig.Capsule);
		Rig.Capsule->RegisterComponent();
		Rig.Pawn->SetActorLocationAndRotation(Location, Rotation);

		Rig.ASC = NewObject<UModularAbilitySystemComponent>(Rig.Pawn, TEXT("TestASC"));
		Rig.ASC->RegisterComponent();
		Rig.ASC->InitAbilityActorInfo(Rig.Pawn, Rig.Pawn);

		Rig.Mover = NewObject<UCharacterMoverComponent>(Rig.Pawn, TEXT("TestMover"));
		Rig.Mover->RegisterComponent();

		Rig.Health = NewObject<UYanHealthComponent>(Rig.Pawn, TEXT("TestHealth"));
		Rig.Health->RegisterComponent();

		Rig.Camera = NewObject<UCameraStateComponent>(Rig.Pawn, TEXT("TestCamera"));
		Rig.Camera->DefaultPerspective = ECameraPerspective::FirstPerson;
		Rig.Camera->RegisterComponent();

		return Rig;
	}

	AActor* SpawnBlockingBox(UWorld& World, const FVector& Center, const FVector& HalfExtent)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* BoxActor = World.SpawnActor<AActor>(Center, FRotator::ZeroRotator, SpawnParams);
		if (!BoxActor)
		{
			return nullptr;
		}

		UBoxComponent* Box = NewObject<UBoxComponent>(BoxActor, TEXT("BlockingBox"));
		Box->SetBoxExtent(HalfExtent, /*bUpdateOverlaps=*/false);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Box->SetCollisionObjectType(ECC_WorldStatic);
		Box->SetCollisionResponseToAllChannels(ECR_Block);
		BoxActor->SetRootComponent(Box);
		Box->RegisterComponent();
		Box->SetWorldLocation(Center);
		return BoxActor;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragTargetingFilterTest,
	"YanGame.ShinjukuShowdown.WallDrag.TargetingFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragTargetingFilterTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建选人测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	const FWallDragTestPawnRig Victim   = SpawnWallDragTestPawn(*World, FVector(450.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成攻方 Pawn"), Attacker.Pawn) || !TestNotNull(TEXT("生成守方 Pawn"), Victim.Pawn))
	{
		return false;
	}

	// 验证默认配置即为前方 90°（半角 45°）、5m（500cm）且不依赖目标面向方向
	UWallDragTargetingFilter* Filter = NewObject<UWallDragTargetingFilter>();
	TestEqual(TEXT("默认选人距离为 500cm"), Filter->RangeCm, 500.0f);
	TestEqual(TEXT("默认半角为 45 度（前方 90 度）"), Filter->MaxHalfAngleDegrees, 45.0f);
	TestFalse(TEXT("默认不依赖目标面向方向拦截"), Filter->bRejectFrontBlocking);

	TestTrue(TEXT("不能选中自身"), Filter->ShouldFilterCandidate(Attacker.Pawn, Attacker.Pawn));
	TestFalse(TEXT("正前方 4.5m 内目标可选中"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	// 与被抓玩家的面向方向无关：正面、背面、左侧、右侧均须命中
	const float CandidateYaws[] = { 180.0f, 0.0f, 90.0f, -90.0f };
	for (const float CandidateYaw : CandidateYaws)
	{
		Victim.Pawn->SetActorRotation(FRotator(0.0f, CandidateYaw, 0.0f));
		TestFalse(FString::Printf(TEXT("目标朝向 %.0f 度时均可触发"), CandidateYaw),
			Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	}

	// 前方 90° 边界：44° 通过，46° 排除
	const double Radius = 450.0;
	const double Rad44  = FMath::DegreesToRadians(44.0);
	const double Rad46  = FMath::DegreesToRadians(46.0);
	Victim.Pawn->SetActorLocation(FVector(FMath::Cos(Rad44) * Radius, FMath::Sin(Rad44) * Radius, 100.0));
	TestFalse(TEXT("前方 44° 在 90° 扇区内可选中"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocation(FVector(FMath::Cos(Rad46) * Radius, FMath::Sin(Rad46) * Radius, 100.0));
	TestTrue(TEXT("前方 46° 超出 90° 扇区被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	// 5m 距离与高度差测试
	Victim.Pawn->SetActorLocation(FVector(520.0, 0.0, 100.0));
	TestTrue(TEXT("超出 500cm 水平距离上限被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocation(FVector(300.0, 0.0, 320.0));
	TestTrue(TEXT("超出高度差上限被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	// 恢复到正前方 300cm
	Victim.Pawn->SetActorLocationAndRotation(FVector(300.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));

	// 默认关闭正面格挡拦截时，即使目标正面对向且带格挡标签仍不依赖面向过滤；显式开启时才拦截正面格挡
	Victim.ASC->AddLooseGameplayTag(Status_Blocking);
	TestFalse(TEXT("默认配置下与目标面向无关"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Filter->bRejectFrontBlocking = true;
	TestTrue(TEXT("显式开启正面格挡校验时拦截正面格挡"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	Victim.Pawn->SetActorRotation(FRotator::ZeroRotator);
	TestFalse(TEXT("显式开启正面格挡校验时绕后仍可抓取"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	Filter->bRejectFrontBlocking = false;
	Victim.ASC->RemoveLooseGameplayTag(Status_Blocking);

	// 互斥状态与免疫标签校验
	const FGameplayTag ExclusiveTags[] = {
		Status_Grabbed,
		Mover_IsWallGrinding,
		Mover_IsWallDragCarrying,
		WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Immunity
	};
	for (const FGameplayTag& Tag : ExclusiveTags)
	{
		Victim.ASC->AddLooseGameplayTag(Tag);
		TestTrue(FString::Printf(TEXT("持有互斥标签 %s 时应被过滤"), *Tag.ToString()),
			Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
		Victim.ASC->RemoveLooseGameplayTag(Tag);
	}
	TestFalse(TEXT("清除互斥标签后恢复可选"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	// 视线遮挡校验：中间放一堵实墙
	AActor* BlockerWall = SpawnBlockingBox(*World, FVector(150.0, 0.0, 120.0), FVector(10.0, 120.0, 160.0));
	if (TestNotNull(TEXT("生成视线遮挡墙"), BlockerWall))
	{
		TestTrue(TEXT("隔墙目标被视线校验拦截"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
		Filter->bRequireLineOfSight = false;
		TestFalse(TEXT("关闭视线校验后允许穿透选中"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
		Filter->bRequireLineOfSight = true;
		BlockerWall->Destroy();
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCASOffsetAndFlingMathTest,
	"YanGame.ShinjukuShowdown.WallDrag.CASFrameOffsetAndFlingMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragCASOffsetAndFlingMathTest::RunTest(const FString& Parameters)
{
	// 1. CAS 第 0 帧偏移到 3D 表面标架换算（墙面 vs 地面）
	const FTransform AttackerSceneRoot(FQuat::Identity, FVector(41.4, -3.2, 0.0));
	const FTransform VictimSceneRoot(FQuat::Identity, FVector::ZeroVector);

	FVector AttackerOffset = FVector::ZeroVector;
	FVector VictimOffset   = FVector::ZeroVector;
	float AttackerYaw      = 0.0f;
	float VictimYaw        = 0.0f;

	UWallDragSessionComponent::ComputeSurfaceFrameFormationOffsets(
		ESurfaceDragType::Wall,
		AttackerSceneRoot,
		VictimSceneRoot,
		34.0f,
		34.0f,
		6.0f,
		54.0f,
		-42.0f,
		/*bDeriveWallOffsetFromCAS=*/true,
		0.0f,
		0.0f,
		AttackerOffset,
		VictimOffset,
		AttackerYaw,
		VictimYaw);

	TestTrue(TEXT("墙面摩擦守方紧贴支撑面零偏移"), VictimOffset.IsNearlyZero());
	TestTrue(TEXT("墙面摩擦攻方严格位于外法线外侧防止穿墙"), AttackerOffset.Y >= 40.0);
	TestTrue(TEXT("墙面摩擦攻方位于守方切向后侧"), AttackerOffset.X < 0.0);

	UWallDragSessionComponent::ComputeSurfaceFrameFormationOffsets(
		ESurfaceDragType::Ground,
		AttackerSceneRoot,
		VictimSceneRoot,
		34.0f,
		34.0f,
		6.0f,
		54.0f,
		-42.0f,
		/*bDeriveWallOffsetFromCAS=*/true,
		0.0f,
		0.0f,
		AttackerOffset,
		VictimOffset,
		AttackerYaw,
		VictimYaw);

	TestTrue(TEXT("地面摩擦守方紧贴地面支撑面"), VictimOffset.IsNearlyZero());
	TestTrue(TEXT("地面摩擦攻方法线偏移为 0 不叠罗汉"), FMath::IsNearlyZero(AttackerOffset.Y, 1e-4));
	TestEqual(TEXT("地面摩擦攻方采用水平侧向偏移"), AttackerOffset.Z, 54.0);
	TestEqual(TEXT("地面摩擦攻方采用切向后置偏移"), AttackerOffset.X, -42.0);

	// 2. 甩飞安全方向合成与竖直速度上限校验（避免冲天失真）
	UWallDragConfigDataAsset* Config = NewObject<UWallDragConfigDataAsset>();
	Config->FlingWallLaunchSpeed     = 1400.0f;
	Config->FlingAirLaunchSpeed      = 1100.0f;
	Config->MaxFlingUpwardSpeed      = 320.0f;

	// 竖直墙面（含向上 35° 切线时仍应钳制竖直抛升，避免垂直飞天）
	const FVector VerticalWallNormal(-1.0, 0.0, 0.0);
	const FVector SteepUpWallTangent = FVector(0.0, 0.819, 0.574).GetSafeNormal();
	const FVector WallFlingVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		true, ESurfaceDragType::Wall, SteepUpWallTangent, VerticalWallNormal, Config);
	TestTrue(TEXT("竖直墙甩飞速度等于配置值"), FMath::IsNearlyEqual(WallFlingVel.Size(), 1400.0, 1.5));
	TestTrue(TEXT("竖直墙甩飞严格朝向墙外侧"), FVector::DotProduct(WallFlingVel.GetSafeNormal(), VerticalWallNormal) > 0.25);
	TestTrue(TEXT("竖直墙甩飞竖直速度受物理上限约束"), WallFlingVel.Z <= static_cast<double>(Config->MaxFlingUpwardSpeed) + 1.0);

	// 倒斜墙（法线略朝下 Nz = -0.40）
	const FVector OverhangNormal = FVector(-0.9165, 0.0, -0.40).GetSafeNormal();
	const FVector OverhangVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		true, ESurfaceDragType::Wall, FVector(0.0, 1.0, 0.0), OverhangNormal, Config);
	TestTrue(TEXT("倒斜墙甩飞保证正外法线分量绝不穿墙"), FVector::DotProduct(OverhangVel.GetSafeNormal(), OverhangNormal) >= 0.25);
	TestTrue(TEXT("倒斜墙甩飞竖直速度受上限约束"), OverhangVel.Z <= static_cast<double>(Config->MaxFlingUpwardSpeed) + 1.0);

	// 水平地面（保持贴地前冲微抬弧线，竖直速度受物理上限约束）
	const FVector FlatGroundFlingVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		true, ESurfaceDragType::Ground, FVector::ForwardVector, FVector::UpVector, Config);
	TestTrue(TEXT("水平地面甩飞微抬离地不钻地"),
		FVector::DotProduct(FlatGroundFlingVel.GetSafeNormal(), FVector::UpVector) >= 0.15 && FlatGroundFlingVel.Z > 0.0);
	TestTrue(TEXT("水平地面甩飞竖直速度受物理上限约束"), FlatGroundFlingVel.Z <= static_cast<double>(Config->MaxFlingUpwardSpeed) + 1.0);

	// 上坡地面斜坡（保证沿斜坡上方脱出不钻入斜坡）
	const FVector GroundNormal = FVector(-0.25, 0.0, 0.968).GetSafeNormal();
	const FVector GroundTangent = FVector(0.968, 0.0, 0.25).GetSafeNormal();
	const FVector GroundFlingVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		true, ESurfaceDragType::Ground, GroundTangent, GroundNormal, Config);
	TestTrue(TEXT("上坡地面甩飞朝向表面外侧不钻地"),
		FVector::DotProduct(GroundFlingVel.GetSafeNormal(), GroundNormal) >= 0.15 && GroundFlingVel.Z > 0.0);

	// 天花板（向下弹出）
	const FVector CeilingNormal(0.0, 0.0, -1.0);
	const FVector CeilingFlingVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		true, ESurfaceDragType::Ceiling, FVector::ForwardVector, CeilingNormal, Config);
	TestTrue(TEXT("天花板弹出方向朝下"), CeilingFlingVel.Z < 0.0);
	TestTrue(TEXT("天花板弹出采用基础直甩速度"), FMath::IsNearlyEqual(CeilingFlingVel.Size(), 1100.0, 1.5));

	// 空中飞行超时直甩
	const FVector AirFlingVel = UWallDragSessionComponent::ComputeSafeFlingVelocity(
		false, ESurfaceDragType::Wall, FVector::ForwardVector, FVector::UpVector, Config);
	TestTrue(TEXT("空飞超时直甩速度等于空甩配置值"), FMath::IsNearlyEqual(AirFlingVel.Size(), 1100.0, 1.5));
	TestTrue(TEXT("空飞超时直甩向前方平缓抛出"),
		AirFlingVel.X > 900.0 && AirFlingVel.Z > 0.0 && AirFlingVel.Z <= static_cast<double>(Config->MaxFlingUpwardSpeed) + 1.0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragSessionStateMachineTest,
	"YanGame.ShinjukuShowdown.WallDrag.SessionStateMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragSessionStateMachineTest::RunTest(const FString& Parameters)
{
	// 1. 决策表全分支覆盖
	TestEqual(TEXT("墙面有效折线进入墙面摩擦"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Wall, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterWallDrag);
	TestEqual(TEXT("地面 + GroundDrag + 可用动画/回退进入地面摩擦"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterGroundDrag);
	TestEqual(TEXT("地面 + GroundDrag 但无动画且禁用回退时转直甩"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::GroundDrag, true, false),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("地面 + DirectFling 直接转甩飞"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::DirectFling, true, true),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("天花板直接转甩飞"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Ceiling, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("无有效表面折线时兜底直甩"),
		UWallDragSessionComponent::EvaluateCarryImpactDecision(ESurfaceDragType::Wall, EGroundImpactBehavior::GroundDrag, false, true),
		EWallDragCarryImpactDecision::EnterDirectFling);

	// 2. 真实组件会话状态流转、镜头覆写与异常清理测试
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建状态机测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator);
	const FWallDragTestPawnRig Victim   = SpawnWallDragTestPawn(*World, FVector(120.0, 0.0, 120.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成攻方"), Attacker.Pawn) || !TestNotNull(TEXT("生成守方"), Victim.Pawn))
	{
		return false;
	}

	Attacker.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	Victim.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);

	UWallDragConfigDataAsset* Config = NewObject<UWallDragConfigDataAsset>();
	Config->CarryParams.MaxCarryDurationSeconds = 0.05f;
	Config->bVictimForceThirdPerson             = true;
	Config->bAttackerKeepPreferredPerspective   = true;

	UWallDragSessionComponent* Session = UWallDragSessionComponent::FindOrCreate(Attacker.Pawn);
	if (!TestNotNull(TEXT("创建会话组件"), Session))
	{
		return false;
	}

	int32 FinishedCount = 0;
	bool bLastAborted   = false;
	Session->OnSessionFinished.AddLambda([&](const bool bAborted)
	{
		++FinishedCount;
		bLastAborted = bAborted;
	});

	// 分支 A：正常启动 Carrying -> 第三方打断 -> Aborted 零残留
	TestTrue(TEXT("服务端成功启动 Carrying 会话"), Session->BeginSession(Victim.Pawn, Config));
	TestEqual(TEXT("进入 Carrying 阶段"), Session->GetPhase(), EWallDragPhase::Carrying);
	TestTrue(TEXT("攻方挂上活跃标签"), Attacker.ASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active));
	TestTrue(TEXT("守方挂上 Status.Grabbed"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("攻方保持第一人称偏好"), Attacker.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	TestEqual(TEXT("守方被强制切换第三人称防眩晕"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);

	// 模拟第三方对攻方施加抓取打断
	Attacker.ASC->AddLooseGameplayTag(Status_Grabbed);
	TestEqual(TEXT("第三方打断立即回到 Idle"), Session->GetPhase(), EWallDragPhase::Idle);
	TestEqual(TEXT("结束回调仅广播一次"), FinishedCount, 1);
	TestTrue(TEXT("结束标记为异常中止"), bLastAborted);
	TestFalse(TEXT("中止后攻方活跃标签已清理"), Attacker.ASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active));
	TestFalse(TEXT("中止后守方 Grabbed 标签已清理"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("中止后守方镜头视角覆写已回收"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	Attacker.ASC->RemoveLooseGameplayTag(Status_Grabbed);

	// 分支 B：飞行超时未撞面 -> 直接 Fling 降级释放 -> Idle 零残留
	FinishedCount = 0;
	bLastAborted  = true;
	TestTrue(TEXT("二次启动 Carrying 会话"), Session->BeginSession(Victim.Pawn, Config));
	World->TimeSeconds += 0.1;
	Session->TickComponent(0.02f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("飞行超时未撞面完成直甩并回到 Idle"), Session->GetPhase(), EWallDragPhase::Idle);
	TestEqual(TEXT("超时直甩完成回调广播一次"), FinishedCount, 1);
	TestFalse(TEXT("超时直甩属于正常结束而非异常中止"), bLastAborted);
	TestFalse(TEXT("超时直甩后守方 Grabbed 已释放"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestFalse(TEXT("超时直甩后攻方活跃标签已清理"), Attacker.ASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active));

	// 分支 C：飞行期间守方死亡 -> Aborted 零残留
	FinishedCount = 0;
	bLastAborted  = false;
	Config->CarryParams.MaxCarryDurationSeconds = 5.0f;
	TestTrue(TEXT("三次启动 Carrying 会话"), Session->BeginSession(Victim.Pawn, Config));
	Victim.Health->StartDeath();
	TestEqual(TEXT("守方死亡立即中止回到 Idle"), Session->GetPhase(), EWallDragPhase::Idle);
	TestEqual(TEXT("死亡中止回调广播一次"), FinishedCount, 1);
	TestTrue(TEXT("死亡中止标记为异常中止"), bLastAborted);
	TestFalse(TEXT("死亡中止后守方 Grabbed 已释放"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCASDriveModeTest,
	"YanGame.ShinjukuShowdown.WallDrag.CASDriveMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragCASDriveModeTest::RunTest(const FString& Parameters)
{
	UContextualAnimSceneAsset* DragScene  = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* FlingScene = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* GroundDrag = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* Unmapped   = NewObject<UContextualAnimSceneAsset>();

	UMoverContextualSceneModeDataAsset* ModeData = NewObject<UMoverContextualSceneModeDataAsset>();
	FContextualSceneRoleModeMap DragMap;
	DragMap.DriveMode = EContextualSceneDriveMode::ExternalTrajectory;
	ModeData->SceneMovementModes.Add(DragScene, DragMap);

	FContextualSceneRoleModeMap FlingMap;
	FlingMap.DriveMode = EContextualSceneDriveMode::RootMotion;
	ModeData->SceneMovementModes.Add(FlingScene, FlingMap);

	TestEqual(TEXT("DragLoop 资产映射为外源轨迹驱动模式"),
		ModeData->GetDriveModeForScene(DragScene),
		EContextualSceneDriveMode::ExternalTrajectory);
	TestEqual(TEXT("Fling 资产映射为 RootMotion 驱动模式"),
		ModeData->GetDriveModeForScene(FlingScene),
		EContextualSceneDriveMode::RootMotion);
	TestEqual(TEXT("未配置资产默认回落为 RootMotion 驱动模式"),
		ModeData->GetDriveModeForScene(Unmapped),
		EContextualSceneDriveMode::RootMotion);

	// 校验配置资产的地面动画解析与回退策略
	UWallDragConfigDataAsset* Config = NewObject<UWallDragConfigDataAsset>();
	Config->WallDragLoopSceneAsset   = DragScene;
	Config->WallFlingSceneAsset      = FlingScene;
	Config->bUseWallSceneFallbackForGround = true;

	TestEqual(TEXT("未配置地面摩擦动画且允许回退时复用墙面循环资产"),
		Config->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground),
		DragScene);

	Config->bUseWallSceneFallbackForGround = false;
	TestNull(TEXT("禁用回退且未配置地面动画时返回空"),
		Config->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground));

	Config->GroundDragSceneAsset = GroundDrag;
	TestEqual(TEXT("配置独立地面摩擦资产后优先使用地面资产"),
		Config->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground),
		GroundDrag);

	TestEqual(TEXT("天花板不支持摩擦循环资产"),
		static_cast<UObject*>(Config->ResolveDragLoopSceneAsset(ESurfaceDragType::Ceiling)),
		static_cast<UObject*>(nullptr));

	TestTrue(TEXT("未配置物理材质映射时回落默认摩擦 Cue"),
		Config->ResolveScrapeCueTag(SurfaceType1) == WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default);

	Config->SurfaceScrapeCueTags.Add(SurfaceType1, WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass);
	TestTrue(TEXT("配置物理材质映射后返回对应材质摩擦 Cue"),
		Config->ResolveScrapeCueTag(SurfaceType1) == WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragNoCooldownOnMissTest,
	"YanGame.ShinjukuShowdown.WallDrag.NoCooldownOnMiss",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragNoCooldownOnMissTest::RunTest(const FString& Parameters)
{
	const UGameplayAbility_WallDrag* DefaultAbility = GetDefault<UGameplayAbility_WallDrag>();
	if (!TestNotNull(TEXT("获取 UGameplayAbility_WallDrag CDO"), DefaultAbility))
	{
		return false;
	}

	TestFalse(TEXT("WallDrag 禁用 UYanGameplayAbility 结束自动冷却，防止未命中锁技能"),
		DefaultAbility->ShouldAutoCommitCooldownOnEnd());

	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建未命中冷却测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("生成测试攻方"), Attacker.Pawn) || !TestNotNull(TEXT("生成测试 ASC"), Attacker.ASC))
	{
		return false;
	}

	FGameplayAbilitySpec Spec(UGameplayAbility_WallDrag::StaticClass(), 1);
	const FGameplayAbilitySpecHandle SpecHandle = Attacker.ASC->GiveAbility(Spec);
	TestTrue(TEXT("授予 UGameplayAbility_WallDrag 句柄有效"), SpecHandle.IsValid());

	// 无配置直接触发会立即失败并 EndAbility，绝不应留下激活或冷却阻止标志
	Attacker.ASC->TryActivateAbility(SpecHandle);
	const FGameplayAbilitySpec* FoundSpec = Attacker.ASC->FindAbilitySpecFromHandle(SpecHandle);
	if (TestNotNull(TEXT("查询已授予能力规格"), FoundSpec))
	{
		TestFalse(TEXT("空目标/失败结束时不保持激活状态"), FoundSpec->IsActive());
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
