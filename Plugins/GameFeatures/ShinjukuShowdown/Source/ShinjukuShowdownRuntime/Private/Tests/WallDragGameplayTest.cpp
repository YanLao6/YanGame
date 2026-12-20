#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Abilities/StateMachine/AbilityStateTransition.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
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
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "WallDrag/States/GameplayAbility_WallDragCarry.h"
#include "WallDrag/States/GameplayAbility_WallDragFling.h"
#include "WallDrag/States/GameplayAbility_WallDragSurfaceDrag.h"
#include "WallDrag/States/WallDragStateTypes.h"
#include "WallDrag/States/WallDragTransitions.h"
#include "WallDrag/UGameplayAbility_WallDrag.h"
#include "WallDrag/WallDragGameplayTags.h"
#include "WallDrag/WallDragTargetingFilter.h"

namespace
{
	UWorld* CreateWallDragTestWorld()
	{
		UWorld::InitializationValues IVS;
		IVS.bInitializeScenes = true;
		IVS.bCreatePhysicsScene = true;
		IVS.bEnableTraceCollision = true;
		IVS.bAllowAudioPlayback = false;
		IVS.bRequiresHitProxies = false;
		IVS.bTransactional = false;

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
		UInteractionSessionComponent* Session = nullptr;
		UMoverContextualAnimSceneActorComponent* SceneComp = nullptr;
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

		Rig.Session = NewObject<UInteractionSessionComponent>(Rig.Pawn, TEXT("TestInteractionSession"));
		Rig.Session->RegisterComponent();

		Rig.SceneComp = NewObject<UMoverContextualAnimSceneActorComponent>(Rig.Pawn, TEXT("TestMoverCAS"));
		Rig.SceneComp->RegisterComponent();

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

	FInteractionSessionInitParams MakeDefaultWallDragSessionParams(APawn* Victim)
	{
		FInteractionSessionInitParams Params;
		Params.Victim = Victim;
		Params.TrackedReleaseInputTag = WallDragGameplayTags::InputTag_ShinjukuShowdown_WallDrag;
		Params.AttackerActiveLooseTag = WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active;
		Params.VictimGrabbedLooseTag = Status_Grabbed;
		Params.AttackerInterruptTags.AddTag(Status_Grabbed);
		Params.AttackerInterruptTags.AddTag(Mover_IsClinched);
		Params.bAttackerKeepPreferredPerspective = true;
		Params.bVictimForceThirdPerson = true;
		Params.CameraPerspectiveOverridePriority = 50;
		return Params;
	}

	void GrantWallDragStateAbilities(UModularAbilitySystemComponent& ASC)
	{
		ASC.GiveAbility(FGameplayAbilitySpec(UGameplayAbility_WallDragCarry::StaticClass(), 1));
		ASC.GiveAbility(FGameplayAbilitySpec(UGameplayAbility_WallDragSurfaceDrag::StaticClass(), 1));
		ASC.GiveAbility(FGameplayAbilitySpec(UGameplayAbility_WallDragFling::StaticClass(), 1));
	}

	bool TriggerStateAbility(UModularAbilitySystemComponent& ASC, const FGameplayTag& StateTag, AActor* Target)
	{
		FGameplayEventData EventData;
		EventData.EventTag = StateTag;
		EventData.Instigator = ASC.GetAvatarActor();
		EventData.Target = Target;
		return ASC.HandleGameplayEvent(StateTag, &EventData) > 0;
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
	const FWallDragTestPawnRig Victim = SpawnWallDragTestPawn(*World, FVector(450.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成攻方 Pawn"), Attacker.Pawn) || !TestNotNull(TEXT("生成守方 Pawn"), Victim.Pawn))
	{
		return false;
	}

	UWallDragTargetingFilter* Filter = NewObject<UWallDragTargetingFilter>();
	TestEqual(TEXT("默认选人距离为 500cm"), Filter->RangeCm, 500.0f);
	TestEqual(TEXT("默认半角为 45 度（前方 90 度）"), Filter->MaxHalfAngleDegrees, 45.0f);
	TestFalse(TEXT("默认不依赖目标面向方向拦截"), Filter->bRejectFrontBlocking);

	TestTrue(TEXT("不能选中自身"), Filter->ShouldFilterCandidate(Attacker.Pawn, Attacker.Pawn));
	TestFalse(TEXT("正前方 4.5m 内目标可选中"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	const float CandidateYaws[] = { 180.0f, 0.0f, 90.0f, -90.0f };
	for (const float CandidateYaw : CandidateYaws)
	{
		Victim.Pawn->SetActorRotation(FRotator(0.0f, CandidateYaw, 0.0f));
		TestFalse(FString::Printf(TEXT("目标朝向 %.0f 度时均可触发"), CandidateYaw),
			Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	}

	const double Radius = 450.0;
	const double Rad44 = FMath::DegreesToRadians(44.0);
	const double Rad46 = FMath::DegreesToRadians(46.0);
	Victim.Pawn->SetActorLocation(FVector(FMath::Cos(Rad44) * Radius, FMath::Sin(Rad44) * Radius, 100.0));
	TestFalse(TEXT("前方 44° 在 90° 扇区内可选中"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocation(FVector(FMath::Cos(Rad46) * Radius, FMath::Sin(Rad46) * Radius, 100.0));
	TestTrue(TEXT("前方 46° 超出 90° 扇区被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocation(FVector(520.0, 0.0, 100.0));
	TestTrue(TEXT("超出 500cm 水平距离上限被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocation(FVector(300.0, 0.0, 320.0));
	TestTrue(TEXT("超出高度差上限被排除"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Victim.Pawn->SetActorLocationAndRotation(FVector(300.0, 0.0, 100.0), FRotator(0.0, 180.0, 0.0));

	Victim.ASC->AddLooseGameplayTag(Status_Blocking);
	TestFalse(TEXT("默认配置下与目标面向无关"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));

	Filter->bRejectFrontBlocking = true;
	TestTrue(TEXT("显式开启正面格挡校验时拦截正面格挡"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	Victim.Pawn->SetActorRotation(FRotator::ZeroRotator);
	TestFalse(TEXT("显式开启正面格挡校验时绕后仍可抓取"), Filter->ShouldFilterCandidate(Attacker.Pawn, Victim.Pawn));
	Filter->bRejectFrontBlocking = false;
	Victim.ASC->RemoveLooseGameplayTag(Status_Blocking);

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
	FWallDragMirrorAndFlingMathTest,
	"YanGame.ShinjukuShowdown.WallDrag.MirrorAndFlingMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragMirrorAndFlingMathTest::RunTest(const FString& Parameters)
{
	// 1. 左右墙镜像判别与镜头侧向符号
	TestEqual(TEXT("沿 +X 推进且法线指向 +Y（墙在左侧）判为 LeftWall"),
		WallDragMath::ComputeWallSide(FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0)),
		EWallDragWallSide::LeftWall);
	TestEqual(TEXT("沿 +X 推进且法线指向 -Y（墙在右侧）判为 RightWall"),
		WallDragMath::ComputeWallSide(FVector(1.0, 0.0, 0.0), FVector(0.0, -1.0, 0.0)),
		EWallDragWallSide::RightWall);

	const FVector OverhangLeftNormal = FVector(0.0, 0.9165, -0.40).GetSafeNormal();
	const FVector OverhangRightNormal = FVector(0.0, -0.9165, -0.40).GetSafeNormal();
	TestEqual(TEXT("倒斜左墙（Nz=-0.4）仍正确判为 LeftWall"),
		WallDragMath::ComputeWallSide(FVector(1.0, 0.0, 0.0), OverhangLeftNormal),
		EWallDragWallSide::LeftWall);
	TestEqual(TEXT("倒斜右墙（Nz=-0.4）仍正确判为 RightWall"),
		WallDragMath::ComputeWallSide(FVector(1.0, 0.0, 0.0), OverhangRightNormal),
		EWallDragWallSide::RightWall);
	TestEqual(TEXT("沿 +Y 推进且法线指向 -X（墙在左侧）判为 LeftWall"),
		WallDragMath::ComputeWallSide(FVector(0.0, 1.0, 0.0), FVector(-1.0, 0.0, 0.0)),
		EWallDragWallSide::LeftWall);

	TestEqual(TEXT("LeftWall 特写镜头侧向符号为 -1"), WallDragMath::GetCameraWallSideSign(EWallDragWallSide::LeftWall), -1.0f);
	TestEqual(TEXT("RightWall 特写镜头侧向符号为 +1"), WallDragMath::GetCameraWallSideSign(EWallDragWallSide::RightWall), 1.0f);

	// 2. 左右镜像 CAS 资产解析及单侧缺失回退
	UContextualAnimSceneAsset* LeftLoop = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* RightLoop = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* GroundLoop = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* LeftEnd = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* RightEnd = NewObject<UContextualAnimSceneAsset>();

	TestEqual(TEXT("LeftWall 选中左墙镜像 CAS"), WallDragMath::ResolveMirroredSceneAsset(EWallDragWallSide::LeftWall, LeftLoop, RightLoop), LeftLoop);
	TestEqual(TEXT("RightWall 选中右墙镜像 CAS"), WallDragMath::ResolveMirroredSceneAsset(EWallDragWallSide::RightWall, LeftLoop, RightLoop), RightLoop);
	TestEqual(TEXT("右墙资产缺失时自动回退左墙 CAS"), WallDragMath::ResolveMirroredSceneAsset(EWallDragWallSide::RightWall, LeftLoop, nullptr), LeftLoop);
	TestEqual(TEXT("左墙资产缺失时自动回退右墙 CAS"), WallDragMath::ResolveMirroredSceneAsset(EWallDragWallSide::LeftWall, nullptr, RightLoop), RightLoop);

	UGameplayAbility_WallDragSurfaceDrag* SurfaceDrag = NewObject<UGameplayAbility_WallDragSurfaceDrag>();
	SurfaceDrag->LeftWallDragLoopSceneAsset = LeftLoop;
	SurfaceDrag->RightWallDragLoopSceneAsset = RightLoop;
	SurfaceDrag->bUseWallSceneFallbackForGround = true;

	TestEqual(TEXT("贴墙左墙选用 LeftWallDragLoopSceneAsset"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Wall, EWallDragWallSide::LeftWall), LeftLoop);
	TestEqual(TEXT("贴墙右墙选用 RightWallDragLoopSceneAsset"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Wall, EWallDragWallSide::RightWall), RightLoop);
	TestEqual(TEXT("地面无独立资产且允许回退时复用墙面镜像资产"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground, EWallDragWallSide::RightWall), RightLoop);
	SurfaceDrag->bUseWallSceneFallbackForGround = false;
	TestNull(TEXT("禁用地面回退且未配置地面资产时返回空"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground, EWallDragWallSide::LeftWall));
	SurfaceDrag->GroundDragLoopSceneAsset = GroundLoop;
	TestEqual(TEXT("配置独立地面资产后优先返回地面资产"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Ground, EWallDragWallSide::LeftWall), GroundLoop);
	TestNull(TEXT("天花板不支持摩擦循环资产"), SurfaceDrag->ResolveDragLoopSceneAsset(ESurfaceDragType::Ceiling, EWallDragWallSide::LeftWall));

	TestTrue(TEXT("未配置物理材质映射时回落默认摩擦 Cue"),
		SurfaceDrag->ResolveScrapeCueTag(SurfaceType1) == WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default);
	SurfaceDrag->SurfaceScrapeCueTags.Add(SurfaceType1, WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass);
	TestTrue(TEXT("配置物理材质映射后返回对应材质摩擦 Cue"),
		SurfaceDrag->ResolveScrapeCueTag(SurfaceType1) == WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass);

	UGameplayAbility_WallDragFling* FlingAbility = NewObject<UGameplayAbility_WallDragFling>();
	FlingAbility->LeftWallFlingSceneAsset = LeftEnd;
	FlingAbility->RightWallFlingSceneAsset = RightEnd;
	TestEqual(TEXT("Fling 左墙解析 LeftWallFlingSceneAsset"), FlingAbility->ResolveFlingSceneAsset(EWallDragWallSide::LeftWall), LeftEnd);
	TestEqual(TEXT("Fling 右墙解析 RightWallFlingSceneAsset"), FlingAbility->ResolveFlingSceneAsset(EWallDragWallSide::RightWall), RightEnd);
	FlingAbility->RightWallFlingSceneAsset = nullptr;
	TestEqual(TEXT("Fling 右墙缺失回退 LeftWallFlingSceneAsset"), FlingAbility->ResolveFlingSceneAsset(EWallDragWallSide::RightWall), LeftEnd);
	TestTrue(TEXT("仅贴墙摩擦末端进入贴墙终结蓄力节拍"), FlingAbility->ShouldUseWallWindupBeat(true, ESurfaceDragType::Wall));
	TestFalse(TEXT("空飞直甩跳过贴墙终结蓄力节拍"), FlingAbility->ShouldUseWallWindupBeat(false, ESurfaceDragType::Wall));
	TestFalse(TEXT("地面摩擦结束跳过贴墙终结蓄力节拍"), FlingAbility->ShouldUseWallWindupBeat(true, ESurfaceDragType::Ground));
	TestFalse(TEXT("天花板直甩跳过贴墙终结蓄力节拍"), FlingAbility->ShouldUseWallWindupBeat(true, ESurfaceDragType::Ceiling));
	TestNull(TEXT("脱手收势 Montage 槽位默认留空返回空"), FlingAbility->ResolveReleaseAnimMontage(EWallDragWallSide::LeftWall));

	// 3. 决策表全分支覆盖
	TestEqual(TEXT("墙面有效折线进入墙面摩擦"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Wall, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterWallDrag);
	TestEqual(TEXT("地面 + GroundDrag + 可用动画/回退进入地面摩擦"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterGroundDrag);
	TestEqual(TEXT("地面 + GroundDrag 但无动画且禁用回退时转直甩"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::GroundDrag, true, false),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("地面 + DirectFling 直接转甩飞"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Ground, EGroundImpactBehavior::DirectFling, true, true),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("天花板直接转甩飞"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Ceiling, EGroundImpactBehavior::GroundDrag, true, true),
		EWallDragCarryImpactDecision::EnterDirectFling);
	TestEqual(TEXT("无有效表面折线时兜底直甩"),
		WallDragMath::EvaluateCarryImpactDecision(ESurfaceDragType::Wall, EGroundImpactBehavior::GroundDrag, false, true),
		EWallDragCarryImpactDecision::EnterDirectFling);

	// 4. CAS 第 0 帧偏移到 3D 表面标架换算
	const FTransform AttackerSceneRoot(FQuat::Identity, FVector(41.4, -3.2, 0.0));
	const FTransform VictimSceneRoot(FQuat::Identity, FVector::ZeroVector);
	FVector AttackerOffset = FVector::ZeroVector;
	FVector VictimOffset = FVector::ZeroVector;
	float AttackerYaw = 0.0f;
	float VictimYaw = 0.0f;

	WallDragMath::ComputeSurfaceFrameFormationOffsets(
		ESurfaceDragType::Wall, AttackerSceneRoot, VictimSceneRoot,
		34.0f, 34.0f, 6.0f, 54.0f, -42.0f, true, 0.0f, 0.0f,
		AttackerOffset, VictimOffset, AttackerYaw, VictimYaw);
	TestTrue(TEXT("墙面摩擦守方紧贴支撑面零偏移"), VictimOffset.IsNearlyZero());
	TestTrue(TEXT("墙面摩擦攻方严格位于外法线外侧防止穿墙"), AttackerOffset.Y >= 40.0);
	TestTrue(TEXT("墙面摩擦攻方位于守方切向后侧"), AttackerOffset.X < 0.0);

	WallDragMath::ComputeSurfaceFrameFormationOffsets(
		ESurfaceDragType::Ground, AttackerSceneRoot, VictimSceneRoot,
		34.0f, 34.0f, 6.0f, 54.0f, -42.0f, true, 0.0f, 0.0f,
		AttackerOffset, VictimOffset, AttackerYaw, VictimYaw);
	TestTrue(TEXT("地面摩擦守方紧贴地面支撑面"), VictimOffset.IsNearlyZero());
	TestTrue(TEXT("地面摩擦攻方法线偏移为 0 不叠罗汉"), FMath::IsNearlyZero(AttackerOffset.Y, 1e-4));
	TestEqual(TEXT("地面摩擦攻方采用水平侧向偏移"), AttackerOffset.Z, 54.0);
	TestEqual(TEXT("地面摩擦攻方采用切向后置偏移"), AttackerOffset.X, -42.0);

	// 5. 甩飞安全方向合成与竖直速度上限校验
	FWallDragFlingMathConfig MathConfig;
	MathConfig.FlingWallLaunchSpeed = 1400.0f;
	MathConfig.FlingAirLaunchSpeed = 1100.0f;
	MathConfig.MaxFlingUpwardSpeed = 320.0f;

	const FVector VerticalWallNormal(-1.0, 0.0, 0.0);
	const FVector SteepUpWallTangent = FVector(0.0, 0.819, 0.574).GetSafeNormal();
	const FVector WallFlingVel = WallDragMath::ComputeSafeFlingVelocity(true, ESurfaceDragType::Wall, SteepUpWallTangent, VerticalWallNormal, MathConfig);
	TestTrue(TEXT("竖直墙甩飞速度等于配置值"), FMath::IsNearlyEqual(WallFlingVel.Size(), 1400.0, 1.5));
	TestTrue(TEXT("竖直墙甩飞严格朝向墙外侧"), FVector::DotProduct(WallFlingVel.GetSafeNormal(), VerticalWallNormal) > 0.25);
	TestTrue(TEXT("竖直墙甩飞竖直速度受物理上限约束"), WallFlingVel.Z <= static_cast<double>(MathConfig.MaxFlingUpwardSpeed) + 1.0);

	const FVector OverhangNormal = FVector(-0.9165, 0.0, -0.40).GetSafeNormal();
	const FVector OverhangVel = WallDragMath::ComputeSafeFlingVelocity(true, ESurfaceDragType::Wall, FVector(0.0, 1.0, 0.0), OverhangNormal, MathConfig);
	TestTrue(TEXT("倒斜墙甩飞保证正外法线分量绝不穿墙"), FVector::DotProduct(OverhangVel.GetSafeNormal(), OverhangNormal) >= 0.25);
	TestTrue(TEXT("倒斜墙甩飞竖直速度受上限约束"), OverhangVel.Z <= static_cast<double>(MathConfig.MaxFlingUpwardSpeed) + 1.0);

	const FVector FlatGroundFlingVel = WallDragMath::ComputeSafeFlingVelocity(true, ESurfaceDragType::Ground, FVector::ForwardVector, FVector::UpVector, MathConfig);
	TestTrue(TEXT("水平地面甩飞微抬离地不钻地"), FVector::DotProduct(FlatGroundFlingVel.GetSafeNormal(), FVector::UpVector) >= 0.15 && FlatGroundFlingVel.Z > 0.0);
	TestTrue(TEXT("水平地面甩飞竖直速度受物理上限约束"), FlatGroundFlingVel.Z <= static_cast<double>(MathConfig.MaxFlingUpwardSpeed) + 1.0);

	const FVector CeilingFlingVel = WallDragMath::ComputeSafeFlingVelocity(true, ESurfaceDragType::Ceiling, FVector::ForwardVector, FVector(0.0, 0.0, -1.0), MathConfig);
	TestTrue(TEXT("天花板弹出方向朝下"), CeilingFlingVel.Z < 0.0);
	TestTrue(TEXT("天花板弹出采用基础直甩速度"), FMath::IsNearlyEqual(CeilingFlingVel.Size(), 1100.0, 1.5));

	const FVector AirFlingVel = WallDragMath::ComputeSafeFlingVelocity(false, ESurfaceDragType::Wall, FVector::ForwardVector, FVector::UpVector, MathConfig);
	TestTrue(TEXT("空飞直甩速度等于空甩配置值"), FMath::IsNearlyEqual(AirFlingVel.Size(), 1100.0, 1.5));
	TestTrue(TEXT("空飞直甩向前方平缓抛出"), AirFlingVel.X > 900.0 && AirFlingVel.Z > 0.0 && AirFlingVel.Z <= static_cast<double>(MathConfig.MaxFlingUpwardSpeed) + 1.0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragStateMachineFlowTest,
	"YanGame.ShinjukuShowdown.WallDrag.StateMachineFlowAndInputRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragStateMachineFlowTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建状态机流转测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator);
	const FWallDragTestPawnRig Victim = SpawnWallDragTestPawn(*World, FVector(120.0, 0.0, 120.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成攻方"), Attacker.Pawn) || !TestNotNull(TEXT("生成守方"), Victim.Pawn))
	{
		return false;
	}

	Attacker.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	Victim.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	GrantWallDragStateAbilities(*Attacker.ASC);

	int32 FinishedCount = 0;
	bool bLastAborted = false;
	Attacker.Session->OnSessionFinished.AddLambda([&](const bool bAborted)
	{
		++FinishedCount;
		bLastAborted = bAborted;
	});

	// 场景 1：Carry 期间松开技能键立即中止飞行并直甩（无特写镜头，正常结束零残留）
	TestTrue(TEXT("场景 1 启动交互会话"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	TestTrue(TEXT("激活 Carry 状态"), TriggerStateAbility(*Attacker.ASC, WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry, Victim.Pawn));
	TestEqual(TEXT("会话活跃状态为 Carry"), Attacker.Session->GetActiveStateTag(), WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry.GetTag());
	TestTrue(TEXT("Carry 期间守方持有 Status.Grabbed"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("Carry 期间攻方保持 1P 偏好"), Attacker.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	TestEqual(TEXT("Carry 期间守方强制 3P 防眩晕"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);
	TestFalse(TEXT("Carry 期间不推送特写镜头"), Attacker.Session->HasActiveSessionCameraShot());

	Attacker.Session->NotifyInputReleased();
	TestFalse(TEXT("Carry 松键直甩后会话结束"), Attacker.Session->IsSessionActive());
	TestEqual(TEXT("Carry 松键直甩正常结束回调广播一次"), FinishedCount, 1);
	TestFalse(TEXT("Carry 松键直甩属于正常结束而非中止"), bLastAborted);
	TestFalse(TEXT("Carry 松键直甩后无特写镜头残留"), Attacker.Session->HasActiveSessionCameraShot());
	TestFalse(TEXT("Carry 松键直甩后守方 Status.Grabbed 已释放"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestFalse(TEXT("Carry 松键直甩后攻方活跃标签已清理"), Attacker.ASC->HasMatchingGameplayTag(WallDragGameplayTags::Status_ShinjukuShowdown_WallDrag_Active));
	TestEqual(TEXT("Carry 松键直甩后守方视角覆写已回收"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 场景 2：Carry -> WallDrag -> 松键转 Fling 跨状态零空窗校验（且 WallDrag 不触发特写）
	FinishedCount = 0;
	bLastAborted = true;
	int32 GrabbedRemovedCount = 0;
	const FDelegateHandle GrabbedWatchHandle = Victim.ASC->RegisterGameplayTagEvent(Status_Grabbed, EGameplayTagEventType::NewOrRemoved)
		.AddLambda([&](FGameplayTag, const int32 NewCount)
		{
			if (NewCount == 0 && Attacker.Session->IsSessionActive()
				&& Attacker.Session->GetActiveStateTag() != WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling)
			{
				++GrabbedRemovedCount;
			}
		});
	ON_SCOPE_EXIT
	{
		Victim.ASC->RegisterGameplayTagEvent(Status_Grabbed, EGameplayTagEventType::NewOrRemoved).Remove(GrabbedWatchHandle);
	};

	TestTrue(TEXT("场景 2 启动交互会话"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	TestTrue(TEXT("场景 2 激活 Carry"), TriggerStateAbility(*Attacker.ASC, WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry, Victim.Pawn));

	FWallDragSurfaceTransitionData SurfaceData;
	SurfaceData.TraceResult.SurfaceType = ESurfaceDragType::Wall;
	SurfaceData.TraceResult.InitialTangent = FVector(1.0, 0.0, 0.0);
	SurfaceData.TraceResult.InitialSurfaceNormal = FVector(0.0, -1.0, 0.0);
	SurfaceData.ImpactNormal = FVector(0.0, -1.0, 0.0);
	SurfaceData.WallSide = EWallDragWallSide::RightWall;

	FAbilityStateTransitionPayload ToWallPayload;
	ToWallPayload.TargetActor = Victim.Pawn;
	ToWallPayload.ExtraData.InitializeAs<FWallDragSurfaceTransitionData>(SurfaceData);

	UAbilityStateBase* CarryState = Attacker.Session->GetActiveState();
	if (TestNotNull(TEXT("获取活跃 Carry 状态"), CarryState))
	{
		TestTrue(TEXT("Carry 无空窗切换至 WallDrag"),
			CarryState->TransitionToState(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_WallDrag, ToWallPayload));
	}

	TestEqual(TEXT("会话当前活跃状态为 WallDrag"), Attacker.Session->GetActiveStateTag(), WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_WallDrag.GetTag());
	TestEqual(TEXT("Carry -> WallDrag 切换期间 Status.Grabbed 零空窗期"), GrabbedRemovedCount, 0);
	TestTrue(TEXT("WallDrag 期间守方持续持有 Status.Grabbed"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("WallDrag 期间守方持续强制 3P 零空窗"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::ThirdPerson);
	TestFalse(TEXT("WallDrag 期间不做特写镜头"), Attacker.Session->HasActiveSessionCameraShot());
	TestFalse(TEXT("WallDrag 期间攻方无主层特写运镜"), Attacker.Camera->GetActiveMainShotTag().IsValid());

	// WallDrag 期间松开技能键 -> 经 InputRelease 触发转入 Fling 并完成释放
	Attacker.Session->NotifyInputReleased();
	TestFalse(TEXT("WallDrag 松键转 Fling 后会话正常完成"), Attacker.Session->IsSessionActive());
	TestEqual(TEXT("WallDrag 松键转 Fling 结束回调广播一次"), FinishedCount, 1);
	TestFalse(TEXT("WallDrag 松键转 Fling 属于正常结束"), bLastAborted);
	TestFalse(TEXT("WallDrag 松键转 Fling 后守方 Grabbed 已释放"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("WallDrag 松键转 Fling 后守方视角覆写已回收"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 场景 3：第三方打断与死亡中止校验（零残留）
	FinishedCount = 0;
	bLastAborted = false;
	TestTrue(TEXT("场景 3 启动交互会话"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	TestTrue(TEXT("场景 3 激活 Carry"), TriggerStateAbility(*Attacker.ASC, WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry, Victim.Pawn));
	Attacker.ASC->AddLooseGameplayTag(Status_Grabbed);
	TestFalse(TEXT("攻方被第三方抓取打断后会话立即中止"), Attacker.Session->IsSessionActive());
	TestTrue(TEXT("第三方打断标记为异常中止"), bLastAborted);
	TestFalse(TEXT("中止后守方 Grabbed 零残留"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("中止后守方视角覆写已回收"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);
	Attacker.ASC->RemoveLooseGameplayTag(Status_Grabbed);

	FinishedCount = 0;
	bLastAborted = false;
	TestTrue(TEXT("场景 4 启动交互会话"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	TestTrue(TEXT("场景 4 激活 Carry"), TriggerStateAbility(*Attacker.ASC, WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry, Victim.Pawn));
	Victim.Health->StartDeath();
	TestFalse(TEXT("守方死亡立即中止会话"), Attacker.Session->IsSessionActive());
	TestTrue(TEXT("死亡中止标记为异常中止"), bLastAborted);
	TestFalse(TEXT("死亡中止后守方 Grabbed 零残留"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));

	// 场景 5：EWallGrindEndReason::ReleasedByAttacker 枚举契约校验
	TestTrue(TEXT("ReleasedByAttacker 与 CancelledByAuthority 为独立结束原因"),
		EWallGrindEndReason::ReleasedByAttacker != EWallGrindEndReason::CancelledByAuthority);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragFlingDualCloseupTest,
	"YanGame.ShinjukuShowdown.WallDrag.FlingDualCloseupLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragFlingDualCloseupTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建双特写测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator);
	const FWallDragTestPawnRig Victim = SpawnWallDragTestPawn(*World, FVector(120.0, 0.0, 120.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成攻方"), Attacker.Pawn) || !TestNotNull(TEXT("生成守方"), Victim.Pawn))
	{
		return false;
	}

	Attacker.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	Victim.Camera->SetPreferredPerspective(ECameraPerspective::FirstPerson);
	GrantWallDragStateAbilities(*Attacker.ASC);

	// 1. 正常双特写全流程：特写 1（贴墙蓄力）-> 物理击飞释放 -> 特写 2（脱手抛出第一瞬间，收势槽位留空安全跳过）-> 回收零残留
	TestTrue(TEXT("启动双特写会话"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));

	// 模拟贴墙进入 Fling 并主动驱动蓄力特写节拍
	FWallDragFlingTransitionData FlingData;
	FlingData.bFromSurfaceDrag = true;
	FlingData.SurfaceType = ESurfaceDragType::Wall;
	FlingData.WallSide = EWallDragWallSide::RightWall;
	FlingData.ForwardOrTangent = FVector(1.0, 0.0, 0.0);
	FlingData.SurfaceNormal = FVector(0.0, -1.0, 0.0);
	FlingData.EndLocation = Victim.Pawn->GetActorLocation();

	FAbilityStateTransitionPayload FlingPayload;
	FlingPayload.TargetActor = Victim.Pawn;
	FlingPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(FlingData);

	// 通过会话直接验证双特写切换与配对回收契约
	TestTrue(TEXT("推入特写镜头 1（贴墙蓄力）"),
		Attacker.Session->PushSessionCameraShot(
			WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup,
			110,
			WallDragMath::GetCameraWallSideSign(EWallDragWallSide::RightWall),
			/*bApplyToVictim=*/true));
	TestEqual(TEXT("攻方主运镜切换为特写 1"), Attacker.Camera->GetActiveMainShotTag(), WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup.GetTag());
	TestEqual(TEXT("守方同步切入特写 1"), Victim.Camera->GetActiveMainShotTag(), WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup.GetTag());

	FCameraShotEntry AttackerShotEntry;
	if (TestTrue(TEXT("读取攻方特写 1 运镜条目"), Attacker.Camera->GetActiveMainShot(AttackerShotEntry)))
	{
		TestEqual(TEXT("特写 1 聚焦目标为守方"), AttackerShotEntry.FocusTarget.Get(), static_cast<AActor*>(Victim.Pawn));
		TestEqual(TEXT("特写 1 携带右墙侧向符号 +1"), AttackerShotEntry.ScalarParam, 1.0f);
	}

	// 特写 1 平滑替换为特写 2（脱手抛出第一瞬间）
	TestTrue(TEXT("无缝替换为特写镜头 2（脱手释放）"),
		Attacker.Session->PushSessionCameraShot(
			WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingRelease,
			115,
			WallDragMath::GetCameraWallSideSign(EWallDragWallSide::RightWall),
			/*bApplyToVictim=*/true));
	TestEqual(TEXT("攻方主运镜切换为特写 2"), Attacker.Camera->GetActiveMainShotTag(), WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingRelease.GetTag());
	TestEqual(TEXT("守方同步切换为特写 2"), Victim.Camera->GetActiveMainShotTag(), WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingRelease.GetTag());

	// 正常收尾：全部特写与视角覆写零残留
	Attacker.Session->FinishSession(/*bWasAborted=*/false);
	TestFalse(TEXT("正常收尾后无会话特写残留"), Attacker.Session->HasActiveSessionCameraShot());
	TestFalse(TEXT("正常收尾后攻方主运镜清空"), Attacker.Camera->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("正常收尾后守方主运镜清空"), Victim.Camera->GetActiveMainShotTag().IsValid());
	TestEqual(TEXT("正常收尾后守方视角覆写恢复 1P"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 2. 任意特写期间 AbortSession -> 立即回收全部特写句柄与状态零残留
	TestTrue(TEXT("再次启动会话测试特写中途 Abort"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	TestTrue(TEXT("推入特写 1"),
		Attacker.Session->PushSessionCameraShot(WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup, 110, -1.0f, true));
	TestTrue(TEXT("特写 1 激活中"), Attacker.Session->HasActiveSessionCameraShot());
	Attacker.Session->AbortSession(TEXT("MidCloseupAbort"));
	TestFalse(TEXT("Abort 后会话特写句柄清空"), Attacker.Session->HasActiveSessionCameraShot());
	TestFalse(TEXT("Abort 后攻方主运镜零残留"), Attacker.Camera->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("Abort 后守方主运镜零残留"), Victim.Camera->GetActiveMainShotTag().IsValid());
	TestFalse(TEXT("Abort 后守方 Grabbed 零残留"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));
	TestEqual(TEXT("Abort 后守方视角覆写恢复 1P"), Victim.Camera->GetEffectivePerspective(), ECameraPerspective::FirstPerson);

	// 3. Fling 状态实体完整驱动：WindupCloseup -> CompleteWindupAndExecuteRelease -> ReleaseCloseup -> CompleteReleaseCloseupBeat
	TestTrue(TEXT("第三次启动会话验证 Fling 节拍推进"), Attacker.Session->BeginSession(MakeDefaultWallDragSessionParams(Victim.Pawn)));
	Attacker.Session->SetPendingTransitionPayload(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling, FlingPayload);
	// 在无网格测试环境激活 Fling（默认无 CAS 资源时走直甩；若显式驱动双节拍也应严格配对清理）
	TestTrue(TEXT("激活 Fling 状态能力"), TriggerStateAbility(*Attacker.ASC, WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling, Victim.Pawn));
	TestFalse(TEXT("未配置 Fling CAS 时安全走直甩并自动收尾会话"), Attacker.Session->IsSessionActive());
	TestFalse(TEXT("直甩收尾后无特写残留"), Attacker.Session->HasActiveSessionCameraShot());
	TestFalse(TEXT("直甩收尾后守方 Grabbed 已释放"), Victim.ASC->HasMatchingGameplayTag(Status_Grabbed));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCASExternalTrajectoryTest,
	"YanGame.ShinjukuShowdown.WallDrag.CASExternalTrajectoryGating",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragCASExternalTrajectoryTest::RunTest(const FString& Parameters)
{
	UContextualAnimSceneAsset* DragStartScene = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* DragLoopLeft = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* DragLoopRight = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* DragEndLeft = NewObject<UContextualAnimSceneAsset>();
	UContextualAnimSceneAsset* Unmapped = NewObject<UContextualAnimSceneAsset>();

	UMoverContextualSceneModeDataAsset* ModeData = NewObject<UMoverContextualSceneModeDataAsset>();
	FContextualSceneRoleModeMap ExternalMap;
	ExternalMap.DriveMode = EContextualSceneDriveMode::ExternalTrajectory;
	ModeData->SceneMovementModes.Add(DragStartScene, ExternalMap);
	ModeData->SceneMovementModes.Add(DragLoopLeft, ExternalMap);
	ModeData->SceneMovementModes.Add(DragLoopRight, ExternalMap);

	FContextualSceneRoleModeMap RootMotionMap;
	RootMotionMap.DriveMode = EContextualSceneDriveMode::RootMotion;
	ModeData->SceneMovementModes.Add(DragEndLeft, RootMotionMap);

	TestEqual(TEXT("DragStart 映射为 ExternalTrajectory"), ModeData->GetDriveModeForScene(DragStartScene), EContextualSceneDriveMode::ExternalTrajectory);
	TestEqual(TEXT("DragLoop_Left 映射为 ExternalTrajectory"), ModeData->GetDriveModeForScene(DragLoopLeft), EContextualSceneDriveMode::ExternalTrajectory);
	TestEqual(TEXT("DragLoop_Right 映射为 ExternalTrajectory"), ModeData->GetDriveModeForScene(DragLoopRight), EContextualSceneDriveMode::ExternalTrajectory);
	TestEqual(TEXT("DragEnd_Left 映射为 RootMotion"), ModeData->GetDriveModeForScene(DragEndLeft), EContextualSceneDriveMode::RootMotion);
	TestEqual(TEXT("未配置资产默认回落 RootMotion"), ModeData->GetDriveModeForScene(Unmapped), EContextualSceneDriveMode::RootMotion);

	// 校验 WallDragCarry 外源轨迹会话门控识别
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建外源轨迹门控测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	const FWallDragTestPawnRig PawnRig = SpawnWallDragTestPawn(*World, FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("生成门控测试 Pawn"), PawnRig.Pawn) || !TestNotNull(TEXT("生成门控 CAS 组件"), PawnRig.SceneComp))
	{
		return false;
	}

	TestFalse(TEXT("未进入 Carry 时 WallDragCarry 外源门控返回 false"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(42u, EContextualSceneExternalTrajectorySource::WallDragCarry));

	// 注入活跃的 FWallDragCarrySyncState 至 Mover 同步状态验证精确 SessionId 门控
	FMoverSyncState& MutableSyncState = const_cast<FMoverSyncState&>(PawnRig.Mover->GetSyncState());
	FWallDragCarrySyncState& CarrySyncState = MutableSyncState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragCarrySyncState>();
	CarrySyncState.SessionId = 42u;
	CarrySyncState.Role = EWallDragCarryRole::Attacker;
	CarrySyncState.ExpirationSimTimeMs = 0.0;

	TestTrue(TEXT("匹配 SessionId=42 的 WallDragCarry 外源门控返回 true"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(42u, EContextualSceneExternalTrajectorySource::WallDragCarry));
	TestTrue(TEXT("通配 SessionId=0 的 WallDragCarry 外源门控返回 true"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(0u, EContextualSceneExternalTrajectorySource::WallDragCarry));
	TestFalse(TEXT("不匹配 SessionId=99 的 WallDragCarry 外源门控返回 false"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(99u, EContextualSceneExternalTrajectorySource::WallDragCarry));
	TestFalse(TEXT("Carry 同步状态不误判为 WallGrind 外源门控"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(42u, EContextualSceneExternalTrajectorySource::WallGrind));

	CarrySyncState.Clear();
	TestFalse(TEXT("清除 Carry 同步状态后外源门控恢复 false"),
		PawnRig.SceneComp->IsExternalTrajectoryActiveForSession(42u, EContextualSceneExternalTrajectorySource::WallDragCarry));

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

	Attacker.ASC->TryActivateAbility(SpecHandle);
	const FGameplayAbilitySpec* FoundSpec = Attacker.ASC->FindAbilitySpecFromHandle(SpecHandle);
	if (TestNotNull(TEXT("查询已授予能力规格"), FoundSpec))
	{
		TestFalse(TEXT("空目标/失败结束时不保持激活状态"), FoundSpec->IsActive());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWallDragCarryAnchorPredictionTest,
	"YanGame.ShinjukuShowdown.WallDrag.CarryAnchorPrediction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWallDragCarryAnchorPredictionTest::RunTest(const FString& Parameters)
{
	UWorld* World = CreateWallDragTestWorld();
	if (!TestNotNull(TEXT("创建锚点预测测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { DestroyWallDragTestWorld(World); };

	// 生成位于 Z = 0 的水平地面（顶面在 Z = 0）
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* FloorActor = World->SpawnActor<AActor>(AActor::StaticClass(), FVector(500.0, 0.0, -50.0), FRotator::ZeroRotator, SpawnParams);
	if (!TestNotNull(TEXT("生成测试地面"), FloorActor))
	{
		return false;
	}
	UBoxComponent* FloorBox = NewObject<UBoxComponent>(FloorActor);
	FloorBox->SetBoxExtent(FVector(3000.0, 3000.0, 50.0), /*bUpdateOverlaps=*/false);
	FloorBox->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	FloorBox->SetCollisionObjectType(ECC_WorldStatic);
	FloorBox->SetCollisionResponseToAllChannels(ECR_Block);
	FloorActor->SetRootComponent(FloorBox);
	FloorBox->SetWorldLocation(FVector(500.0, 0.0, -50.0));
	FloorBox->RegisterComponent();

	// 攻方站在地面上（胶囊半高 90，中心 Z = 90），以轻微低头方向高速前冲（与实测日志一致）
	const FWallDragTestPawnRig Attacker = SpawnWallDragTestPawn(*World, FVector(0.0, 0.0, 90.0), FRotator::ZeroRotator);
	const FWallDragTestPawnRig Victim = SpawnWallDragTestPawn(*World, FVector(120.0, 0.0, 90.0), FRotator(0.0, 180.0, 0.0));
	if (!TestNotNull(TEXT("生成测试攻方"), Attacker.Pawn) || !TestNotNull(TEXT("生成测试守方"), Victim.Pawn))
	{
		return false;
	}

	const FVector DownwardCarryDir = FVector(0.97, 0.12, -0.20).GetSafeNormal();
	const FVector CarryVelocity = DownwardCarryDir * 2800.0;
	constexpr double NetLeadSeconds = 0.316;

	FVector AnchorLoc = FVector::ZeroVector;
	FVector AnchorVel = FVector::ZeroVector;
	FVector ForwardDir = FVector::ForwardVector;
	UGameplayAbility_WallDragCarry::ComputePredictedCarryAnchor(
		World,
		*Attacker.Pawn,
		*Victim.Pawn,
		Attacker.Pawn->GetActorLocation(),
		DownwardCarryDir,
		CarryVelocity,
		NetLeadSeconds,
		/*ForwardOffset=*/76.0f,
		/*LateralOffset=*/-7.0f,
		/*VerticalOffset=*/0.0f,
		/*bIncludeDestructible=*/true,
		AnchorLoc,
		AnchorVel,
		ForwardDir);

	// 攻方在 0.316s 内沿地面水平滑行约 2800 * 0.97 * 0.316 ≈ 858 cm，守方锚点必须位于其前方 76 cm（> 900 cm），而非被地板球扫截断在 200 cm 后方
	const double ExpectedAttackerX = CarryVelocity.X * NetLeadSeconds;
	TestTrue(TEXT("低头贴地前瞻时守方锚点严格位于预测攻方位置前方"), AnchorLoc.X > ExpectedAttackerX + 50.0);
	TestTrue(TEXT("低头贴地前瞻时守方锚点保持地面以上安全高度"), AnchorLoc.Z >= 85.0);
	TestTrue(TEXT("低头贴地前瞻后锚点速度已消除向下入地分量"), AnchorVel.Z >= -1.0);

	// 在预测位置前方 40 cm 处放置竖直墙体，验证短偏移段防穿墙钳制仍然生效
	AActor* WallActor = World->SpawnActor<AActor>(AActor::StaticClass(), FVector(ExpectedAttackerX + 60.0, 100.0, 200.0), FRotator::ZeroRotator, SpawnParams);
	if (TestNotNull(TEXT("生成前方测试墙体"), WallActor))
	{
		UBoxComponent* WallBox = NewObject<UBoxComponent>(WallActor);
		WallBox->SetBoxExtent(FVector(20.0, 1000.0, 400.0), /*bUpdateOverlaps=*/false);
		WallBox->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		WallBox->SetCollisionObjectType(ECC_WorldStatic);
		WallBox->SetCollisionResponseToAllChannels(ECR_Block);
		WallActor->SetRootComponent(WallBox);
		WallBox->SetWorldLocation(FVector(ExpectedAttackerX + 60.0, 100.0, 200.0));
		WallBox->RegisterComponent();

		FVector ClampedAnchorLoc = FVector::ZeroVector;
		FVector ClampedAnchorVel = FVector::ZeroVector;
		FVector ClampedForwardDir = FVector::ForwardVector;
		UGameplayAbility_WallDragCarry::ComputePredictedCarryAnchor(
			World,
			*Attacker.Pawn,
			*Victim.Pawn,
			Attacker.Pawn->GetActorLocation(),
			FVector::ForwardVector,
			FVector(2800.0, 0.0, 0.0),
			NetLeadSeconds,
			/*ForwardOffset=*/76.0f,
			/*LateralOffset=*/-7.0f,
			/*VerticalOffset=*/0.0f,
			/*bIncludeDestructible=*/true,
			ClampedAnchorLoc,
			ClampedAnchorVel,
			ClampedForwardDir);

		// 墙体内侧表面在 ExpectedAttackerX + 40，短段防穿墙钳制后守方锚点不得穿透墙体
		TestTrue(TEXT("短距离守方偏移段遇墙时正确钳制在墙前"), ClampedAnchorLoc.X <= ExpectedAttackerX + 40.0);
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
