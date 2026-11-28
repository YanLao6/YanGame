#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Actor/YanHookProjectile.h"
#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionWarpingTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GE/MoverLaunchExecutionCalculation.h"
#include "GE/MoverLaunchGameplayEffect.h"
#include "Grapple/YanGrappleAuthorityComponent.h"
#include "Misc/ScopeExit.h"
#include "MoverAbility/ChaosMoverLaunchAbility.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanFatigueEffects.h"
#include "WorldTrigger/WorldTriggerInputs.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/Blink/ChaosCharacterBlinkCheck.h"
#include "MoverMode/Clinch/ChaosCharacterClinchCheck.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "MoverMode/Grappling/ChaosGrapplingEnterCheck.h"
#include "MoverMode/Grappling/ChaosGrapplingExitCheck.h"
#include "MoverMode/Grappling/ChaosGrapplingMode.h"
#include "MoverMode/Grappling/YanGrappleState.h"
#include "MoverMode/WallGrind/ChaosCharacterWallGrindCheck.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "UObject/CoreNet.h"
#include "UObject/UnrealType.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanChaosMoverSimulation.h"
#include "YanMoverDataModelTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRemoteMoverIntentFilterTest,
	"YanGame.Mover.RemoteIntentFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRemoteMoverIntentFilterTest::RunTest(const FString& Parameters)
{
	FMoverDataCollection Remote;
	FMoverDataCollection TrustedLocal;
	FMoverDataCollection Filtered;
	Remote.FindOrAddMutableDataByType<FChaosNetInstantMovementEffectsQueue>();
	Remote.FindOrAddMutableDataByType<FChaosNetLayeredMovesQueue>();
	Remote.FindOrAddMutableDataByType<FChaosNetLayeredMoveInstancesQueue>();
	Remote.FindOrAddMutableDataByType<FChaosMoverLaunchInputs>().LaunchVelocityOrImpulse = FVector(0.0, 0.0, 2000.0);
	Remote.FindOrAddMutableDataByType<FMoverMotionWarpingInputs>();
	UYanChaosMoverSimulation::BuildServerInputCollection(Remote, TrustedLocal, Filtered);
	TestEqual(TEXT("仅包含服务端状态或效果的输入集合被完整剥离"), Filtered.GetDataArray().Num(), 0);

	auto& DefaultInputs = Remote.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
	DefaultInputs.SuggestedMovementMode = FName(TEXT("Grappling"));
	DefaultInputs.SetMoveInput(EMoveInputType::DirectionalIntent, FVector::ForwardVector * 0.75);
	Remote.FindOrAddMutableDataByType<FYanCharacterInputs>().bWantsToSlide = true;
	Remote.FindOrAddMutableDataByType<FWorldTriggerInputs>();
	UYanChaosMoverSimulation::BuildServerInputCollection(Remote, TrustedLocal, Filtered);
	TestEqual(TEXT("混合包中只接受三种意图类型"), Filtered.GetDataArray().Num(), 3);
	const auto* Character = Filtered.FindDataByType<FCharacterDefaultInputs>();
	const auto* Yan = Filtered.FindDataByType<FYanCharacterInputs>();
	TestTrue(TEXT("基础输入可用且客户端不能直排模式"), Character && Character->SuggestedMovementMode.IsNone());
	TestTrue(TEXT("方向输入保留模拟摇杆幅值"), Character && Character->GetMoveInput().Equals(FVector::ForwardVector * 0.75, 0.001));
	TestTrue(TEXT("保留正常滑铲意图"), Yan && Yan->bWantsToSlide);
	TestNotNull(TEXT("仍允许向场景触发器提交意图"), Filtered.FindDataByType<FWorldTriggerInputs>());

	const FVector LocalLaunch(0.0, 0.0, 300.0);
	TrustedLocal.FindOrAddMutableDataByType<FChaosMoverLaunchInputs>().LaunchVelocityOrImpulse = LocalLaunch;
	TrustedLocal.FindOrAddMutableDataByType<FMoverMotionWarpingInputs>();
	UYanChaosMoverSimulation::BuildServerInputCollection(Remote, TrustedLocal, Filtered);
	const auto* Launch = Filtered.FindDataByType<FChaosMoverLaunchInputs>();
	TestTrue(TEXT("保留服务端下发的 Launch 数值"), Launch && Launch->LaunchVelocityOrImpulse == LocalLaunch);
	TestNotNull(TEXT("保留服务端采集的 Motion Warping 数据"), Filtered.FindDataByType<FMoverMotionWarpingInputs>());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChaosLaunchAuthorityTest,
	"YanGame.Mover.ChaosLaunchAuthority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosLaunchAuthorityTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
	if (!TestNotNull(TEXT("创建击飞测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(/*bInformEngineOfWorld=*/false); };

	APawn* Shooter = World->SpawnActor<APawn>();
	APawn* Target = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("生成施法 Pawn"), Shooter) || !TestNotNull(TEXT("生成目标 Pawn"), Target))
	{
		return false;
	}
	// 发射仅需读 Mover 输入，不启动实机仿真后端。
	NewObject<UCharacterMoverComponent>(Shooter);
	const auto CreateASC = [](APawn* Pawn)
	{
		auto* ASC = NewObject<UModularAbilitySystemComponent>(Pawn);
		ASC->RegisterComponent();
		ASC->InitAbilityActorInfo(Pawn, Pawn);
		return ASC;
	};
	UModularAbilitySystemComponent* SourceASC = CreateASC(Shooter);
	UModularAbilitySystemComponent* TargetASC = CreateASC(Target);
	const FGameplayAbilitySpecHandle Handle = SourceASC->GiveAbility(FGameplayAbilitySpec(UChaosMoverLaunchAbility::StaticClass()));
	FGameplayAbilitySpec* Spec = SourceASC->FindAbilitySpecFromHandle(Handle);
	UChaosMoverLaunchAbility* Ability = Spec ? Cast<UChaosMoverLaunchAbility>(Spec->GetPrimaryInstance()) : nullptr;
	const FClassProperty* ProjectileClass = FindFProperty<FClassProperty>(UChaosMoverLaunchAbility::StaticClass(), TEXT("ProjectileClass"));
	const FClassProperty* EffectClass = FindFProperty<FClassProperty>(UChaosMoverLaunchAbility::StaticClass(), TEXT("LaunchGameplayEffect"));
	if (!TestNotNull(TEXT("授予实际 Chaos 击飞技能"), Ability)
		|| !TestNotNull(TEXT("技能有投射物配置"), ProjectileClass) || !TestNotNull(TEXT("技能有击飞效果配置"), EffectClass))
	{
		return false;
	}
	ProjectileClass->SetObjectPropertyValue_InContainer(Ability, AYanHookProjectile::StaticClass());
	EffectClass->SetObjectPropertyValue_InContainer(Ability, UMoverLaunchGameplayEffect::StaticClass());

	int32 AppliedCount = 0;
	FVector AppliedVelocity = FVector::ZeroVector;
	const FDelegateHandle Applied = TargetASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
		[&](UAbilitySystemComponent*, const FGameplayEffectSpec& EffectSpec, FActiveGameplayEffectHandle)
		{
			if (EffectSpec.Def == GetDefault<UMoverLaunchGameplayEffect>())
			{
				++AppliedCount;
				AppliedVelocity = FVector(EffectSpec.GetSetByCallerMagnitude(NAME_Mover_Launch_VelocityX),
					EffectSpec.GetSetByCallerMagnitude(NAME_Mover_Launch_VelocityY), EffectSpec.GetSetByCallerMagnitude(NAME_Mover_Launch_VelocityZ));
			}
		});
	ON_SCOPE_EXIT { TargetASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Applied); };

	const auto FindProjectile = [World, Shooter]() -> AYanHookProjectile*
	{
		for (TActorIterator<AYanHookProjectile> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetOwner() == Shooter)
			{
				return *It;
			}
		}
		return nullptr;
	};
	const auto ActivateAndRelease = [&]() -> AYanHookProjectile*
	{
		Spec->InputPressed = true;
		if (!TestTrue(TEXT("按下激活技能"), SourceASC->TryActivateAbility(Handle)))
		{
			return nullptr;
		}
		TestNull(TEXT("按下只瞄准，不生成投射物"), FindProjectile());
		Spec->InputPressed = false;
		SourceASC->InvokeReplicatedEvent(EAbilityGenericReplicatedEvent::InputReleased, Handle,
			Ability->GetCurrentActivationInfo().GetActivationPredictionKey());
		return FindProjectile();
	};
	AYanHookProjectile* MissedProjectile = ActivateAndRelease();
	if (!TestNotNull(TEXT("松开才生成服务端投射物"), MissedProjectile))
	{
		return false;
	}
	// 此处验证技能响应服务端投射物的裁决；物理碰撞和射程不是本用例的测试边界。
	MissedProjectile->OnHookMissed.Broadcast(MissedProjectile);
	TestEqual(TEXT("未命中时不施加击飞效果"), AppliedCount, 0);
	TestFalse(TEXT("未命中时结束本次激活"), Spec->IsActive());

	AYanHookProjectile* Projectile = ActivateAndRelease();
	if (!TestNotNull(TEXT("再次松开生成新投射物"), Projectile))
	{
		return false;
	}
	const FVector ExpectedVelocity = (Projectile->GetActorForwardVector() + FVector::UpVector * 0.4).GetSafeNormal() * 800.0;
	FHitResult Hit(Target, nullptr, Projectile->GetActorLocation() + FVector::ForwardVector * 1000.0, -FVector::ForwardVector);
	Hit.bBlockingHit = true;
	Projectile->OnHookHit.Broadcast(Projectile, Hit);
	TestEqual(TEXT("收到服务端命中裁决后只对目标施加一次击飞 GE"), AppliedCount, 1);
	TestTrue(TEXT("传给 GE 的速度由投射物朝向和服务器技能默认参数计算"), AppliedVelocity.Equals(ExpectedVelocity, 0.01));
	TestFalse(TEXT("命中结束本次激活"), Spec->IsActive());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FServerGrappleSnapshotTest,
	"YanGame.Mover.ServerGrappleSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FServerGrappleSnapshotTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
	if (!TestNotNull(TEXT("创建钩锁测试世界"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(/*bInformEngineOfWorld=*/false); };

	auto* Security = World->GetSubsystem<UYanMoverSecuritySubsystem>();
	APawn* Owner = World->SpawnActor<APawn>();
	APawn* Target = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("授权子系统存在"), Security) || !TestNotNull(TEXT("生成钩锁发起方"), Owner)
		|| !TestNotNull(TEXT("生成被钩目标"), Target))
	{
		return false;
	}
	auto* OwnerMover = NewObject<UCharacterMoverComponent>(Owner);
	NewObject<UCharacterMoverComponent>(Target);
	auto* TargetRoot = NewObject<USceneComponent>(Target);
	Target->SetRootComponent(TargetRoot);
	TargetRoot->RegisterComponent();
	const FVector TargetLocation(400.0, 80.0, 100.0);
	Target->SetActorLocation(TargetLocation);

	UE::Mover::FSimulationOutputData OwnerOutput;
	OwnerOutput.LastUsedInputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>().ControlRotation = FRotator::ZeroRotator;
	OwnerOutput.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>()
		.SetTransforms_WorldSpace(Owner->GetActorLocation(), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	OwnerMover->SetSimulationOutput(FMoverTimeStep{}, OwnerOutput);

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = Owner;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AYanHookProjectile* Projectile = World->SpawnActor<AYanHookProjectile>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	if (!TestNotNull(TEXT("生成服务器钩头"), Projectile))
	{
		return false;
	}
	const TSharedPtr<FYanMoverAbilityAuth> Auth = Security->FindOrCreateAuth(Owner);
	if (!TestTrue(TEXT("发起方授权账本存在"), Auth.IsValid()))
	{
		return false;
	}
	const FGameplayTag GrappleTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Grapple"));
	Auth->OpenWindow(GrappleTag, 60.0);
	UYanGrappleAuthorityComponent* Authority = UYanGrappleAuthorityComponent::TrackServerProjectile(Projectile, 2.f, 0.f);
	if (!TestNotNull(TEXT("服务器组件跟踪本次钩头"), Authority))
	{
		return false;
	}
	const auto ReadSnapshot = [&](const int32 Frame, const bool bResimulating = false)
	{
		FYanCharacterInputs Intent;
		Intent.bIsGrapplingActive = true;
		Intent.bGrapplePullsTarget = true;
		Intent.GrappleHookLocation = FVector(900.0, 900.0, -999999.0);
		Intent.GrappleAnchorPoint = Intent.GrappleHookLocation;
		Intent.GrappleTargetLocation = Intent.GrappleHookLocation;
		Auth->ApplyServerGrappleInput(Frame, bResimulating, Intent);
		return Intent;
	};
	const auto TickAuthority = [Authority]
	{
		Authority->TickComponent(0.f, LEVELTICK_All, &Authority->PrimaryComponentTick);
	};
	const auto ReportHit = [Projectile, Target](const FVector& ImpactPoint)
	{
		FHitResult Hit(Target, nullptr, ImpactPoint, -FVector::ForwardVector);
		Hit.bBlockingHit = true;
		Hit.ImpactPoint = ImpactPoint;
		Projectile->OnHookHit.Broadcast(Projectile, Hit);
	};

	TickAuthority();
	const FYanCharacterInputs BeforeHit = ReadSnapshot(100);
	TestFalse(TEXT("激活窗口内也必须等服务端命中"), BeforeHit.bIsGrapplingActive);
	TestFalse(TEXT("跨 Pawn 牵引不接受客户端意图"), BeforeHit.bGrapplePullsTarget);
	TestTrue(TEXT("客户端上传的三个坐标均被清除"), BeforeHit.GrappleHookLocation.IsZero()
		&& BeforeHit.GrappleAnchorPoint.IsZero() && BeforeHit.GrappleTargetLocation.IsZero());

	ReportHit(FVector(5000.0, 0.0, 0.0));
	ReportHit(TargetLocation);
	TickAuthority();
	TestFalse(TEXT("首次命中超射程，重复命中不能挽救此钩头"), ReadSnapshot(101).bIsGrapplingActive);

	if (!TestTrue(TEXT("新会话重新跟踪钩头"), UYanGrappleAuthorityComponent::TrackServerProjectile(Projectile, 2.f, 0.f) == Authority))
	{
		return false;
	}
	ReportHit(TargetLocation + FVector(30.0, 0.0, 0.0));
	TickAuthority();
	TestFalse(TEXT("同帧命中结果不会改写已裁决的输入"), ReadSnapshot(101).bIsGrapplingActive);
	const FVector MeetPoint = (Owner->GetActorLocation() + TargetLocation) * 0.5;
	const FYanCharacterInputs Confirmed = ReadSnapshot(102);
	TestTrue(TEXT("动态钩点来自服务器目标当前位置，汇合点来自两端位置"), Confirmed.bIsGrapplingActive
		&& Confirmed.GrappleHookLocation == TargetLocation && Confirmed.GrappleAnchorPoint == MeetPoint);

	Auth->CloseWindow(GrappleTag, 0.0);
	Authority->StopTrackingProjectile(Projectile);
	const FYanCharacterInputs Replayed = ReadSnapshot(102, true);
	TestTrue(TEXT("结束后重模拟复用原帧确认结果"), Replayed.bIsGrapplingActive && Replayed.GrappleAnchorPoint == MeetPoint);
	TestFalse(TEXT("没有历史裁决的回滚帧不补发牵引"), ReadSnapshot(99, true).bIsGrapplingActive);
	TestFalse(TEXT("技能结束后不再签发新帧牵引"), ReadSnapshot(103).bIsGrapplingActive);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMoverAuthLifecycleTest,
	"YanGame.Mover.AuthLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverAuthLifecycleTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
	if (!TestNotNull(TEXT("创建账本生命周期测试世界"), TestWorld))
	{
		return false;
	}
	UYanMoverSecuritySubsystem* Security = TestWorld->GetSubsystem<UYanMoverSecuritySubsystem>();
	APawn* Pawn = TestWorld->SpawnActor<APawn>();
	if (TestNotNull(TEXT("授权子系统存在"), Security) && TestNotNull(TEXT("生成测试 Pawn"), Pawn))
	{
		const TSharedPtr<FYanMoverAbilityAuth> SimReference = Security->FindOrCreateAuth(Pawn);
		TestTrue(TEXT("Pawn 的账本已登记"), SimReference.IsValid() && Security->FindAuth(Pawn) == SimReference);
		TestTrue(TEXT("Pawn 可被销毁"), Pawn->Destroy());
		TestFalse(TEXT("同一个 World 中销毁 Pawn 后移除登记"), Security->FindAuth(Pawn).IsValid());
		TestTrue(TEXT("移除登记不影响仿真持有的引用"), SimReference.IsValid());
	}
	TestWorld->DestroyWorld(/*bInformEngineOfWorld=*/false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FYanMoverHighRiskSecurityTest,
	"YanGame.Mover.HighRiskSecurity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FYanMoverHighRiskSecurityTest::RunTest(const FString& Parameters)
{
	// =========================================================================
	// 1. 服务端 GAS 授权账本（FYanMoverAbilityAuth）：未激活技能篡改输入包一律剥离
	// =========================================================================
	{
		FYanMoverAbilityAuth Auth;
		const FGameplayTag BlinkTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth.Blink")));
		const FGameplayTag AirDashTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth.AirDash")));
		const FGameplayTag GrappleTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth.Grapple")));
		const FGameplayTag ParentTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth")));
		TestTrue(TEXT("闪现与空冲是独立的脉冲通道"), Auth.GetChannelRule(BlinkTag) == EMoverInputAuthRule::Pulse
			&& Auth.GetChannelRule(AirDashTag) == EMoverInputAuthRule::Pulse);
		TestTrue(TEXT("钩锁提供窗口授权"), Auth.GetChannelRule(GrappleTag) == EMoverInputAuthRule::Window);
		TestTrue(TEXT("未绑定的父标签没有授权规则"), Auth.GetChannelRule(ParentTag) == EMoverInputAuthRule::None);
		Auth.GrantPulse(ParentTag, 101, 2.0, 100.0);
		Auth.GrantPulse(GrappleTag, 101, 2.0, 100.0);
		Auth.OpenWindow(BlinkTag, 2.0, 100.0);
		TestFalse(TEXT("脉冲绑定不能开启窗口"), Auth.IsWindowAuthorized(BlinkTag, 100.0));
		FYanCharacterInputs ForgedInputs;
		ForgedInputs.bWantsToBlink          = true;
		ForgedInputs.BlinkTargetPoint       = FVector(50000.0, 0.0, 100.0);
		ForgedInputs.bWantsToAirDash        = true;
		ForgedInputs.BlinkRequestId          = 10;
		ForgedInputs.AirDashRequestId        = 10;
		ForgedInputs.bIsGrapplingActive     = true;
		ForgedInputs.bGrapplePullsTarget    = true;
		ForgedInputs.GrappleAnchorPoint     = FVector(1000.0, 0.0, 500.0);
		ForgedInputs.bWantsToClinch         = true;
		ForgedInputs.ClinchAnchorPoint      = FVector(300.0, 0.0, 100.0);
		ForgedInputs.bWantsToWallGrind      = true;
		ForgedInputs.WallGrindPath          = {FVector::ZeroVector, FVector(100.0, 0.0, 0.0)};
		ForgedInputs.WallGrindEntrySpeed    = 800.f;

		Auth.SanitizeServerInputs(/*ServerFrame=*/10, ForgedInputs, /*NowSeconds=*/100.0);
		TestFalse(TEXT("未获 GAS 授权的瞬移输入被剥离"), ForgedInputs.bWantsToBlink);
		TestFalse(TEXT("未获 GAS 授权的空中冲刺输入被剥离"), ForgedInputs.bWantsToAirDash);
		TestFalse(TEXT("未获 GAS 授权的钩锁自身牵引被剥离"), ForgedInputs.bIsGrapplingActive);
		TestFalse(TEXT("未获 GAS 授权的钩锁跨 Pawn 牵引被剥离"), ForgedInputs.bGrapplePullsTarget);
		TestFalse(TEXT("未获 GAS 授权的抓取输入被剥离"), ForgedInputs.bWantsToClinch);
		TestFalse(TEXT("未获 GAS 授权的贴墙推进输入被剥离"), ForgedInputs.bWantsToWallGrind);
		TestEqual(TEXT("未获授权时贴墙路径被清空"), ForgedInputs.WallGrindPath.Num(), 0);

		// 首次准入核销本次授权，同一帧重放不会重复核销。
		Auth.GrantPulse(BlinkTag, 101, /*ExpireDurationSeconds=*/2.0, /*NowSeconds=*/100.0);
		FYanCharacterInputs BlinkInputsA;
		BlinkInputsA.bWantsToBlink    = true;
		BlinkInputsA.BlinkRequestId = 11;
		BlinkInputsA.BlinkActivationId = 101;
		BlinkInputsA.BlinkTargetPoint = FVector(600.0, 0.0, 100.0);
		BlinkInputsA.bWantsToAirDash = true;
		BlinkInputsA.AirDashRequestId = 11;
		BlinkInputsA.AirDashActivationId = 101;
		Auth.SanitizeServerInputs(11, BlinkInputsA, 100.05);
		TestTrue(TEXT("PreSim 放行已授权的瞬移意图"), BlinkInputsA.bWantsToBlink);
		TestFalse(TEXT("同序号的空中冲刺不能借用闪现配额"), BlinkInputsA.bWantsToAirDash);
		TestEqual(TEXT("拒绝空冲时清除请求序号"), BlinkInputsA.AirDashRequestId, 0);

		FYanCharacterInputs BlinkInputsSameFrame = BlinkInputsA;
		Auth.SanitizeServerInputs(11, BlinkInputsSameFrame, 100.05);
		TestTrue(TEXT("同一 ServerFrame 二次求值保持幂等放行"), BlinkInputsSameFrame.bWantsToBlink);

		FYanCharacterInputs HeldBlink = BlinkInputsA;
		Auth.SanitizeServerInputs(12, HeldBlink, 102.1);
		TestFalse(TEXT("同一请求保持到配额过期之后也不能跨帧再次放行"), HeldBlink.bWantsToBlink);

		FYanCharacterInputs ReplayedBlink = BlinkInputsA;
		Auth.SanitizeServerInputs(11, ReplayedBlink, 102.1, /*bIsResimulating=*/true);
		TestTrue(TEXT("回滚到批准帧可以重放原裁决"), ReplayedBlink.bWantsToBlink);

		FYanCharacterInputs SecondBlink = BlinkInputsA;
		SecondBlink.BlinkRequestId = 12;
		SecondBlink.BlinkActivationId = 102;
		SecondBlink.BlinkTargetPoint = FVector(1200.0, 0.0, 100.0);
		FYanCharacterInputs NoCreditBlink = SecondBlink;
		Auth.SanitizeServerInputs(13, NoCreditBlink, 102.2);
		TestFalse(TEXT("闪现输入先到时当帧不执行"), NoCreditBlink.bWantsToBlink);

		Auth.GrantPulse(BlinkTag, 103, 2.0, 102.25);
		FYanCharacterInputs NoMatch;
		Auth.SanitizeServerInputs(14, NoMatch, 102.25);
		TestFalse(TEXT("不同 GAS 激活的授权不能配对"), NoMatch.bWantsToBlink);
		Auth.GrantPulse(BlinkTag, 102, 2.0, 102.3);
		FYanCharacterInputs RejectedFrame = SecondBlink;
		Auth.SanitizeServerInputs(13, RejectedFrame, 102.3, true);
		TestFalse(TEXT("晚到授权不补判历史请求帧"), RejectedFrame.bWantsToBlink);
		FYanCharacterInputs DeferredBlink;
		Auth.SanitizeServerInputs(15, DeferredBlink, 102.4);
		TestTrue(TEXT("即使没有重复上传，输入先到仍会在新帧放行"), DeferredBlink.bWantsToBlink);
		TestEqual(TEXT("缓冲保留原瞬移落点"), DeferredBlink.BlinkTargetPoint, SecondBlink.BlinkTargetPoint);
		FYanCharacterInputs ReplayWithoutPulse;
		Auth.SanitizeServerInputs(15, ReplayWithoutPulse, 103.0, true);
		TestEqual(TEXT("批准帧回滚恢复原脉冲载荷"), ReplayWithoutPulse.BlinkTargetPoint, SecondBlink.BlinkTargetPoint);
		FYanCharacterInputs EmptyAfterAdmission;
		Auth.SanitizeServerInputs(16, EmptyAfterAdmission, 102.41);
		TestFalse(TEXT("脉冲准入后即使未执行，也不在下一帧自动重试"), EmptyAfterAdmission.bWantsToBlink);
		Auth.SanitizeServerInputs(16, SecondBlink, 103.0);
		TestFalse(TEXT("已核销的输入不能跨帧再次执行"), SecondBlink.bWantsToBlink);

		FCharacterDefaultInputs DashDirection;
		DashDirection.SetMoveInput(EMoveInputType::DirectionalIntent, FVector::RightVector);
		FYanCharacterInputs Dash;
		Dash.bWantsToAirDash = true;
		Dash.AirDashRequestId = 13;
		Dash.AirDashActivationId = 104;
		Auth.SanitizeServerInputs(17, Dash, 103.0, false, &DashDirection, true);
		TestFalse(TEXT("空冲输入先到时当帧不执行"), Dash.bWantsToAirDash);
		Auth.GrantPulse(AirDashTag, 104, 2.0, 103.1);
		DashDirection.SetMoveInput(EMoveInputType::DirectionalIntent, FVector::ForwardVector);
		Auth.SanitizeServerInputs(18, Dash, 103.1, false, &DashDirection, true);
		TestTrue(TEXT("空冲延迟配对使用原始帧方向"), Dash.bWantsToAirDash && Dash.AuthorizedAirDashDirection.IsSet()
			&& Dash.AuthorizedAirDashDirection.GetValue().Equals(FVector::RightVector));

		FYanCharacterInputs ExpiringBlink = BlinkInputsA;
		ExpiringBlink.BlinkRequestId = 14;
		ExpiringBlink.BlinkActivationId = 105;
		FYanCharacterInputs ExpiringCopy = ExpiringBlink;
		Auth.SanitizeServerInputs(19, ExpiringCopy, 104.0);
		Auth.GrantPulse(BlinkTag, 105, 2.0, 106.1);
		Auth.SanitizeServerInputs(20, ExpiringBlink, 106.1);
		TestFalse(TEXT("过期请求即使重复上传也不能配对"), ExpiringBlink.bWantsToBlink);

		// 持续型窗口：激活期内及结束后的排空宽限期内放行，超过宽限期或硬上限后拦截
		Auth.OpenWindow(GrappleTag, /*MaxDurationSeconds=*/2.0, /*NowSeconds=*/200.0);
		TestTrue(TEXT("钩锁授权窗口开启期间有效"), Auth.IsWindowAuthorized(GrappleTag, 201.0));
		FYanCharacterInputs WindowIntent;
		WindowIntent.bIsGrapplingActive = true;
		auto EvaluateWindowFrame = [&](int32 Frame, double Now, bool bResimulating)
		{
			FYanCharacterInputs Inputs = WindowIntent;
			Auth.SanitizeServerInputs(Frame, Inputs, Now, bResimulating);
			return Inputs.bIsGrapplingActive;
		};
		TestTrue(TEXT("首次前向帧记录窗口放行"), EvaluateWindowFrame(30, 201.0, false));
		Auth.CloseWindow(GrappleTag, /*GraceSeconds=*/0.25, /*NowSeconds=*/201.0);
		TestTrue(TEXT("结束技能后抖动排空宽限期内仍有效"), Auth.IsWindowAuthorized(GrappleTag, 201.15));
		TestFalse(TEXT("排空宽限期结束后窗口关闭"), Auth.IsWindowAuthorized(GrappleTag, 201.30));
		TestFalse(TEXT("窗口关闭后的前向帧拒绝"), EvaluateWindowFrame(31, 201.30, false));
		TestTrue(TEXT("窗口关闭后重演仍复用历史放行"), EvaluateWindowFrame(30, 201.30, true));
		Auth.OpenWindow(GrappleTag, 2.0, 202.0);
		TestFalse(TEXT("重开的窗口不会改写历史拒绝"), EvaluateWindowFrame(31, 202.0, true));
		TestFalse(TEXT("重开的窗口不会补判无记录的重演帧"), EvaluateWindowFrame(32, 202.0, true));
		TestTrue(TEXT("重演求值不阻挡后续第一次前向求值"), EvaluateWindowFrame(32, 202.0, false));
		Auth.RevokeImmediate(GrappleTag);
		TestFalse(TEXT("立即撤销后拒绝新帧"), EvaluateWindowFrame(33, 202.0, false));
		TestTrue(TEXT("立即撤销后仍可重演原放行帧"), EvaluateWindowFrame(32, 202.0, true));
	}

	// =========================================================================
	// 2. 钩锁防作弊：超射程拦截、超时强退、静态锚点漂移限制
	// =========================================================================
	{
		// EnterCheck 射程、时长上限与冷却复核
		UChaosGrapplingEnterCheck* EnterCheck = NewObject<UChaosGrapplingEnterCheck>();
		UChaosGrapplingExitCheck*  ExitCheck  = NewObject<UChaosGrapplingExitCheck>();
		FSimulationTickParams      Params;
		Params.TimeStep.BaseSimTimeMs = 5000.0;
		Params.TimeStep.StepMs        = 16.67f;

		FMoverDefaultSyncState&  SyncState  = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		FYanCharacterInputs&     YanInputs  = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
		FCharacterDefaultInputs& CharInputs = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();

		SyncState.SetTransforms_WorldSpace(FVector::ZeroVector, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
		CharInputs.ControlRotation  = FRotator::ZeroRotator;
		YanInputs.bIsGrapplingActive = true;

		// 伪造 10000cm 全图钩点被拒
		YanInputs.GrappleHookLocation = FVector(10000.0, 0.0, 200.0);
		YanInputs.GrappleAnchorPoint  = FVector(10000.0, 0.0, 200.0);
		TestEqual(TEXT("超射程钩点被拒绝进入钩锁"), EnterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		// 射程内合法钩点放行
		YanInputs.GrappleHookLocation = FVector(2000.0, 0.0, 200.0);
		YanInputs.GrappleAnchorPoint  = FVector(2000.0, 0.0, 200.0);
		TestEqual(TEXT("射程内合法钩点获准进入"), EnterCheck->Evaluate_Implementation(Params).NextMode, EnterCheck->TransitionToMode);

		// 会话持续超过 MaxGrapplingDurationMs（2100ms）后：ExitCheck 强制切回 Falling 且 EnterCheck 拒绝重入
		FYanGrappleState& GrappleState     = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanGrappleState>();
		GrappleState.GrappleStartSimTimeMs = 2000.0; // 当前 5000ms，已持续 3000ms > 2100ms
		GrappleState.InitialAnchorPoint    = FVector(2000.0, 0.0, 200.0);
		GrappleState.InitialHookLocation   = FVector(2000.0, 0.0, 200.0);
		GrappleState.bHookedDynamicTarget  = false;
		TestEqual(TEXT("钩锁超时强制退出到 Falling"), ExitCheck->Evaluate_Implementation(Params).NextMode, ExitCheck->TransitionToMode);
		TestEqual(TEXT("钩锁超时未松手期间禁止重入"), EnterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		// 2c. UChaosGrapplingMode 静态锚点漂移锁死验证（作弊者把锚点挪到后方/高空也只能钳在初始锚点邻域内）
		UChaosGrapplingMode* GrappleMode = NewObject<UChaosGrapplingMode>();
		GrappleState.InitialAnchorPoint  = FVector(1000.0, 0.0, 0.0);
		GrappleState.bHookedDynamicTarget = false;
		const FVector EffectiveAnchor = GrappleMode->ComputeEffectiveAnchor(
			Params.StartState.SyncState,
			FVector::ZeroVector,
			FVector(-50000.0, 0.0, 50000.0));
		TestTrue(TEXT("静态墙体钩锁锚点漂移被严格钳在 StaticAnchorMaxDrift 半径内"),
			FVector::Dist(EffectiveAnchor, GrappleState.InitialAnchorPoint) <= GrappleMode->StaticAnchorMaxDrift + 0.1);
		TestTrue(TEXT("钳制后的有效锚点仍位于角色正前方"), EffectiveAnchor.X > 800.0);
	}

	// =========================================================================
	// 3. 闪现防作弊：全图瞬移/飞天坐标钳制、NaN 拦截、仿真冷却防连刷
	// =========================================================================
	{
		UYanChaosMoverSimulation*   Sim        = NewObject<UYanChaosMoverSimulation>();
		UChaosCharacterBlinkCheck*  BlinkCheck = NewObject<UChaosCharacterBlinkCheck>();
		BlinkCheck->SetSimulation(Sim);

		const FVector StartPos(100.0, 200.0, 96.0);
		const FVector SkyHackTarget(50000.0, 200.0, 99999.0);
		const FVector Sanitized = BlinkCheck->ComputeSanitizedTarget(StartPos, SkyHackTarget);

		TestTrue(TEXT("闪现水平距离被严格钳制在射程上限内"), FVector::Dist2D(StartPos, Sanitized) <= BlinkCheck->MaxBlinkDistance + 16.0);
		TestTrue(TEXT("闪现竖直高度被严格钳制在水平容差内"), FMath::Abs(Sanitized.Z - StartPos.Z) <= BlinkCheck->MaxVerticalOffset + 0.1);

		FSimulationTickParams Params;
		FMoverDefaultSyncState& SyncState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		FYanCharacterInputs&    YanInputs = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
		SyncState.SetTransforms_WorldSpace(StartPos, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);

		YanInputs.bWantsToBlink    = true;
		YanInputs.BlinkRequestId   = 1;
		YanInputs.BlinkTargetPoint = FVector(NAN, 0.0, 0.0);
		TestEqual(TEXT("NaN 闪现终点被拒绝"), BlinkCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		YanInputs.BlinkTargetPoint = StartPos + FVector(600.0, 0.0, 0.0);
		TestEqual(TEXT("合法闪现请求通过校验"), BlinkCheck->Evaluate_Implementation(Params).NextMode, BlinkCheck->TransitionToMode);

		Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanFatigueState>()
			.Accumulate(MoverFatigueTags::Blink, 1.f, 5.f, false);
		TestEqual(TEXT("仿真层最小间隔内连续伪造闪现被拦截"), BlinkCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		FMoverSyncState& State = Params.StartState.SyncState;
		State.SyncStateCollection.RemoveDataByType(FYanFatigueState::StaticStruct());
		const FMoverSyncState BeforePulse = State;
		FApplyMovementEffectParams_Async EffectParams{};
		FYanFatigueCostEffect ConsumeBlink;
		ConsumeBlink.PulseChannel = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth.Blink")));
		ConsumeBlink.PulseRequestId = YanInputs.BlinkRequestId;
		ConsumeBlink.FatigueCost = 0.f;
		TestTrue(TEXT("即使没有疲劳也记录首次消费"), ConsumeBlink.ApplyMovementEffect_Async(EffectParams, State));
		TestFalse(TEXT("同一个效果不能重复消费"), ConsumeBlink.ApplyMovementEffect_Async(EffectParams, State));

		FYanFatigueCostEffect OtherPulse = ConsumeBlink;
		OtherPulse.PulseChannel = FGameplayTag::RequestGameplayTag(FName(TEXT("Mover.Auth.AirDash")));
		FNetBitWriter EffectWriter(nullptr, 2048);
		OtherPulse.NetSerialize(EffectWriter);
		FNetBitReader EffectReader(nullptr, EffectWriter.GetData(), EffectWriter.GetNumBits());
		FYanFatigueCostEffect ReceivedEffect;
		ReceivedEffect.NetSerialize(EffectReader);
		TestTrue(TEXT("疲劳效果的通道和请求序号随网络序列化往返"),
			!EffectWriter.IsError() && !EffectReader.IsError()
			&& ReceivedEffect.Channel == OtherPulse.Channel
			&& ReceivedEffect.PulseChannel == OtherPulse.PulseChannel
			&& ReceivedEffect.PulseRequestId == OtherPulse.PulseRequestId);
		TestTrue(TEXT("共享疲劳通道的不同脉冲可以各自消费相同序号"), ReceivedEffect.ApplyMovementEffect_Async(EffectParams, State));

		FMoverPulseState& ConsumedPulses = State.SyncStateCollection.FindOrAddMutableDataByType<FMoverPulseState>();
		FNetBitWriter PulseWriter(nullptr, 2048);
		bool bPulseSuccess = false;
		ConsumedPulses.NetSerialize(PulseWriter, nullptr, bPulseSuccess);
		TestTrue(TEXT("脉冲水位序列化成功"), bPulseSuccess && !PulseWriter.IsError());
		FNetBitReader PulseReader(nullptr, PulseWriter.GetData(), PulseWriter.GetNumBits());
		FMoverPulseState ReceivedPulses;
		ReceivedPulses.NetSerialize(PulseReader, nullptr, bPulseSuccess);
		TestTrue(TEXT("两条脉冲水位往返后仍能独立拒绝旧请求"),
			bPulseSuccess && !PulseReader.IsError() && !ConsumedPulses.ShouldReconcile(ReceivedPulses)
			&& !ReceivedPulses.TryConsume(ConsumeBlink.PulseChannel, ConsumeBlink.PulseRequestId)
			&& !ReceivedPulses.TryConsume(OtherPulse.PulseChannel, OtherPulse.PulseRequestId));
		TestEqual(TEXT("没有疲劳时同一瞬移请求仍不可再次触发"), BlinkCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		State = BeforePulse;
		TestEqual(TEXT("回滚到消费之前可再次模拟同一瞬移请求"), BlinkCheck->Evaluate_Implementation(Params).NextMode, BlinkCheck->TransitionToMode);
		TestTrue(TEXT("序号从最大值绕回 1 后仍是新请求"), FMoverPulseState::IsNewRequest(1, MAX_int32));

		YanInputs.bWantsToAirDash = true;
		YanInputs.AirDashRequestId = 2;
		YanInputs.BlinkActivationId = 21;
		YanInputs.AirDashActivationId = 22;
		YanInputs.AuthorizedAirDashDirection = FVector::RightVector;
		YanInputs.bHasServerWallGrindInput = true;
		YanInputs.bWantsToWallGrind = true;
		YanInputs.WallGrindPath = {FVector::ZeroVector, FVector::RightVector};
		YanInputs.WallGrindEntrySpeed = 500.f;
		YanInputs.WallGrindStartSimTimeMs = 10200.0;
		FBitWriter Writer(2048);
		bool bOutSuccess = false;
		YanInputs.NetSerialize(Writer, nullptr, bOutSuccess);
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		FYanCharacterInputs Received;
		Received.NetSerialize(Reader, nullptr, bOutSuccess);
		TestTrue(TEXT("机动脉冲的序号随输入往返"), bOutSuccess && !Reader.IsError() && !YanInputs.ShouldReconcile(Received));
		TestEqual(TEXT("闪现序号保持不变"), Received.BlinkRequestId, YanInputs.BlinkRequestId);
		TestEqual(TEXT("空冲序号保持不变"), Received.AirDashRequestId, YanInputs.AirDashRequestId);
		TestEqual(TEXT("闪现激活标识随输入往返"), Received.BlinkActivationId, YanInputs.BlinkActivationId);
		TestEqual(TEXT("空冲激活标识随输入往返"), Received.AirDashActivationId, YanInputs.AirDashActivationId);
		TestFalse(TEXT("服务端裁决标记和空冲方向不接受网络输入"), Received.bHasServerWallGrindInput || Received.AuthorizedAirDashDirection.IsSet());
		TestTrue(TEXT("贴墙只传按住意图，不传预测运动数据"), Received.bWantsToWallGrind && Received.WallGrindPath.IsEmpty()
			&& Received.WallGrindEntrySpeed == 0.f && Received.WallGrindStartSimTimeMs == 0.0);
	}

	// =========================================================================
	// 4. 贴身抓取、贴墙推进与眩晕期挣脱（BreakFree）防作弊校验
	// =========================================================================
	{
		UYanChaosMoverSimulation*       Sim         = NewObject<UYanChaosMoverSimulation>();
		UChaosCharacterClinchCheck*     ClinchCheck = NewObject<UChaosCharacterClinchCheck>();
		UChaosCharacterWallGrindCheck*  GrindCheck  = NewObject<UChaosCharacterWallGrindCheck>();
		ClinchCheck->SetSimulation(Sim);
		GrindCheck->SetSimulation(Sim);

		FSimulationTickParams Params;
		Params.TimeStep.BaseSimTimeMs = 10000.0;
		Params.TimeStep.StepMs        = 16.67f;
		FMoverDefaultSyncState& SyncState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		FYanCharacterInputs&    YanInputs = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();

		// 4a. Clinch：静止状态或超远落位点被拒绝
		YanInputs.bWantsToClinch           = true;
		YanInputs.ClinchAnchorPoint        = FVector(200.0, 0.0, 100.0);
		YanInputs.ClinchFallStartSimTimeMs = 10400.0;
		SyncState.SetTransforms_WorldSpace(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
		TestFalse(TEXT("原地静止伪造贴身抓取被拦截"), ClinchCheck->CanClinchTo(SyncState.GetLocation_WorldSpace(), SyncState.GetVelocity_WorldSpace(), YanInputs.ClinchAnchorPoint));

		// 速度达标但落位点在 5000cm 外被拒绝
		SyncState.SetTransforms_WorldSpace(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, FVector(900.0, 0.0, 0.0), FVector::ZeroVector);
		YanInputs.ClinchAnchorPoint = FVector(5000.0, 0.0, 100.0);
		TestFalse(TEXT("超远抓取落位点瞬移被拦截"), ClinchCheck->CanClinchTo(SyncState.GetLocation_WorldSpace(), SyncState.GetVelocity_WorldSpace(), YanInputs.ClinchAnchorPoint));

		YanInputs.ClinchAnchorPoint = FVector(250.0, 0.0, 100.0);
		TestTrue(TEXT("高速近距合法抓取通过校验"), ClinchCheck->CanClinchTo(SyncState.GetLocation_WorldSpace(), SyncState.GetVelocity_WorldSpace(), YanInputs.ClinchAnchorPoint));
		YanInputs.bWantsToClinch = false;

		TestEqual(TEXT("输入不能直接产生抓取移动"), ClinchCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
		FYanMoverAbilityAuth ClinchAuth;
		const auto ClinchTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Clinch"));
		ClinchAuth.OpenWindow(ClinchTag, 2.0, 20.0);
		TestTrue(TEXT("候选失败前可查询裁决资格"), ClinchAuth.CanConsumeWindowActivation(ClinchTag, 20.1));
		TestTrue(TEXT("候选检查失败后仍可继续检查"), ClinchAuth.CanConsumeWindowActivation(ClinchTag, 20.2));
		TestTrue(TEXT("校验通过后才核销本次激活"), ClinchAuth.TryConsumeWindowActivation(ClinchTag, 20.3));
		TestFalse(TEXT("同一激活的后续意图不可重新裁决"), ClinchAuth.TryConsumeWindowActivation(ClinchTag, 20.2));
		ClinchAuth.OpenWindow(ClinchTag, 2.0, 21.0);
		ClinchAuth.CloseWindow(ClinchTag, 0.25, 21.1);
		TestTrue(TEXT("结束后仍可排空已授权输入"), ClinchAuth.IsWindowAuthorized(ClinchTag, 21.2));
		TestFalse(TEXT("排空宽限内不能新建抓取会话"), ClinchAuth.TryConsumeWindowActivation(ClinchTag, 21.2));
		ClinchAuth.OpenWindow(ClinchTag, 2.0, 22.0);
		TestTrue(TEXT("新的 GAS 激活可以重新裁决"), ClinchAuth.TryConsumeWindowActivation(ClinchTag, 22.1));

		// 4b. WallGrind：伪造高空爬升折线、超长步长或超额初速均被拒绝
		YanInputs.bWantsToWallGrind        = true;
		YanInputs.WallGrindStartSimTimeMs  = 10400.0;
		YanInputs.WallGrindEntrySpeed      = 850.f;
		YanInputs.WallGrindPath            = {FVector(100.0, 0.0, 100.0), FVector(220.0, 0.0, 900.0)}; // 竖直飞天
		const auto CanStartGrind = [&]()
		{
			return GrindCheck->CanStartWallGrind(SyncState.GetLocation_WorldSpace(), SyncState.GetVelocity_WorldSpace(),
				YanInputs.WallGrindPath, YanInputs.WallGrindEntrySpeed);
		};
		TestFalse(TEXT("贴墙权威裁决拒绝过大的高度差"), CanStartGrind());

		YanInputs.WallGrindPath       = {FVector(100.0, 0.0, 100.0), FVector(220.0, 0.0, 100.0)};
		YanInputs.WallGrindEntrySpeed = 99999.f;
		TestFalse(TEXT("贴墙权威裁决拒绝超高速初速"), CanStartGrind());

		YanInputs.WallGrindEntrySpeed = 850.f;
		TestTrue(TEXT("速度与折线几何合法时可提交权威裁决"), CanStartGrind());
		TestEqual(TEXT("输入不再直接触发单边移动"), GrindCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

		FYanMoverAbilityAuth WallAuth;
		const FGameplayTag WallTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.WallGrind"));
		WallAuth.OpenWindow(WallTag, 8.5);
		const FYanCharacterInputs ClientWall = YanInputs;
		WallAuth.SanitizeServerInputs(40, YanInputs);
		TestTrue(TEXT("授权窗口仅保留贴墙按住意图，不接受客户端折线、初速或时间"),
			YanInputs.bWantsToWallGrind && YanInputs.WallGrindPath.IsEmpty() && !YanInputs.bHasServerWallGrindInput
			&& YanInputs.WallGrindEntrySpeed == 0.f && YanInputs.WallGrindStartSimTimeMs == 0.0);
		WallAuth.RevokeImmediate(WallTag);
		YanInputs = ClientWall;
		WallAuth.SanitizeServerInputs(41, YanInputs);
		TestFalse(TEXT("撤销窗口后不接受贴墙按住意图"), YanInputs.bWantsToWallGrind);

		// 同一权威会话的双方共享调度时钟，复制各自路径偏移，并可用一份停止裁决清理。
		FYanLayeredMove_WallGrind SourceGrind;
		SourceGrind.SessionId = 127;
		SourceGrind.Path = ClientWall.WallGrindPath;
		SourceGrind.StartFrame = 600;
		SourceGrind.ServerStepMs = 16.0;
		SourceGrind.ScheduledStartSimTimeMs = 9600.0;
		SourceGrind.GrindStartSimTimeMs = 10000.0;
		SourceGrind.PreferredGrindMode = TEXT("Falling");
		FYanLayeredMove_WallGrind TargetGrind = SourceGrind;
		TargetGrind.PathFrameOffset = FVector(0.0, -100.0, 0.0);
		FBitWriter GrindWriter(4096, /*bAllowResize=*/true);
		TargetGrind.NetSerialize(GrindWriter);
		FBitReader GrindReader(GrindWriter.GetData(), GrindWriter.GetNumBits());
		const auto ReceivedGrind = MakeShared<FYanLayeredMove_WallGrind>();
		ReceivedGrind->NetSerialize(GrindReader);
		TestFalse(TEXT("贴墙目标动作能完整往返"), GrindWriter.IsError() || GrindReader.IsError());
		TestEqual(TEXT("双方会话 ID 相同"), ReceivedGrind->SessionId, SourceGrind.SessionId);
		TestEqual(TEXT("目标按同一服务器帧启动"), ReceivedGrind->StartFrame, SourceGrind.StartFrame);
		TestEqual(TEXT("目标与发起方同时起滑"), ReceivedGrind->GrindStartSimTimeMs, SourceGrind.GrindStartSimTimeMs);
		TestEqual(TEXT("目标保留独立的沿墙偏移"), ReceivedGrind->PathFrameOffset, TargetGrind.PathFrameOffset);
		TestEqual(TEXT("目标保留切换模式"), ReceivedGrind->PreferredGrindMode, TargetGrind.PreferredGrindMode);
		FMoverSyncState GrinderState;
		FMoverSyncState GrindedState;
		const auto QueuedGrind = MakeShared<FYanLayeredMove_WallGrind>(SourceGrind);
		GrinderState.LayeredMoves.QueueLayeredMove(QueuedGrind);
		GrindedState.LayeredMoves.QueueLayeredMove(ReceivedGrind);
		GrindedState.LayeredMoves.GenerateActiveMoves_Async(Params.TimeStep, nullptr);
		FApplyMovementEffectParams_Async GrindEffectParams{};
		FWallGrindEndEffect GrindEnd;
		GrindEnd.SessionId = SourceGrind.SessionId + 1;
		TestFalse(TEXT("旧会话的结束不影响本次推进"), GrindEnd.ApplyMovementEffect_Async(GrindEffectParams, GrindedState));
		GrindEnd.SessionId = SourceGrind.SessionId;
		TestTrue(TEXT("停止裁决取消排队中的发起方移动"), GrindEnd.ApplyMovementEffect_Async(GrindEffectParams, GrinderState));
		TestTrue(TEXT("同一停止裁决停止已活跃的被推方移动"), GrindEnd.ApplyMovementEffect_Async(GrindEffectParams, GrindedState));
		TestTrue(TEXT("停止后双方不再推进"), QueuedGrind->bSessionEnded && ReceivedGrind->bSessionEnded);

		// 4c. 被抓方眩晕窗口内常驻/连点 bWantsToBreakFree 秒解防御 + 网络位序列化往返
		FYanLayeredMove_Clinch VictimClinch;
		VictimClinch.StartLocation            = FVector(250.0, 0.0, 100.0);
		VictimClinch.AnchorLocation           = FVector(250.0, 0.0, 100.0);
		VictimClinch.FallStartSimTimeMs       = 10200.0;
		VictimClinch.BreakFreeUnlockSimTimeMs = 11000.0; // 眩晕至 11000ms
		VictimClinch.bCanBreakFree            = true;

		FBitWriter Writer(4096, /*bAllowResize=*/true);
		VictimClinch.NetSerialize(Writer);
		TestFalse(TEXT("Clinch 位序列化无溢出错误"), Writer.IsError());
		FYanLayeredMove_Clinch DeserializedClinch;
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		DeserializedClinch.NetSerialize(Reader);
		TestFalse(TEXT("Clinch 位反序列化无错误"), Reader.IsError());
		TestEqual(TEXT("BreakFreeUnlockSimTimeMs 随 LayeredMove 正确序列化"), DeserializedClinch.BreakFreeUnlockSimTimeMs, 11000.0);

		YanInputs.bWantsToBreakFree   = true;
		Params.TimeStep.BaseSimTimeMs = 10500.0; // 仍在眩晕保护期内
		FProposedMove ClinchProposed;
		TestTrue(TEXT("眩晕保护期内置 bWantsToBreakFree 无法提前挣脱"),
			DeserializedClinch.GenerateMove_Async(Params.StartState, Params.TimeStep, nullptr, ClinchProposed));

		// 作弊者一直按住 bWantsToBreakFree = true 跨过 11000ms（上一帧已有 FYanBreakFreePulseState）：无上升沿仍不得自动秒解
		Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanBreakFreePulseState>();
		Params.TimeStep.BaseSimTimeMs = 11050.0;
		TestTrue(TEXT("常驻置 true 无上升沿在眩晕结束帧仍不自动挣脱"),
			DeserializedClinch.GenerateMove_Async(Params.StartState, Params.TimeStep, nullptr, ClinchProposed));

		// 松开后再按下产生真实上升沿：在眩晕结束后正常当帧解除
		Params.StartState.SyncState.SyncStateCollection.RemoveDataByType(FYanBreakFreePulseState::StaticStruct());
		TestFalse(TEXT("眩晕结束后合法按键上升沿当帧解除钉制"),
			DeserializedClinch.GenerateMove_Async(Params.StartState, Params.TimeStep, nullptr, ClinchProposed));

		// 同一结束裁决既能取消未生效的动作，也能停止已生效的动作。
		constexpr uint64 SessionId = 77;
		FMoverSyncState AttackerState;
		FMoverSyncState VictimState;
		const auto AttackerMove = MakeShared<FYanLayeredMove_Clinch>();
		const auto VictimMove = MakeShared<FYanLayeredMove_Clinch>();
		const auto UnrelatedMove = MakeShared<FYanLayeredMove_Clinch>();
		AttackerMove->SessionId = SessionId;
		VictimMove->SessionId = SessionId;
		UnrelatedMove->SessionId = SessionId + 1;
		AttackerState.LayeredMoves.QueueLayeredMove(AttackerMove);
		VictimState.LayeredMoves.QueueLayeredMove(VictimMove);
		VictimState.LayeredMoves.QueueLayeredMove(UnrelatedMove);
		VictimState.LayeredMoves.GenerateActiveMoves_Async(Params.TimeStep, nullptr);
		FClinchEndEffect End;
		End.SessionId = SessionId;
		FApplyMovementEffectParams_Async EffectParams{};
		TestTrue(TEXT("结束裁决取消尚未生效的发起方动作"), End.ApplyMovementEffect_Async(EffectParams, AttackerState));
		TestTrue(TEXT("同一结束裁决停止已生效的目标动作"), End.ApplyMovementEffect_Async(EffectParams, VictimState));
		TestFalse(TEXT("重复结束裁决无副作用"), End.ApplyMovementEffect_Async(EffectParams, VictimState));
		TestFalse(TEXT("同帧取消的发起方不再产生覆盖移动"), AttackerMove->GenerateMove_Async(Params.StartState, Params.TimeStep, nullptr, ClinchProposed));
		TestTrue(TEXT("目标动作结束"), VictimMove->IsFinished(Params.TimeStep.BaseSimTimeMs));
		TestFalse(TEXT("结束旧会话不影响另一会话"), UnrelatedMove->IsFinished(Params.TimeStep.BaseSimTimeMs));

		// 同步验证 FYanLayeredMove_WallGrind 的眩晕期挣脱锁（取足够长的折线避免在测试时刻自然滑完）
		FYanLayeredMove_WallGrind VictimGrind;
		VictimGrind.StartSimTimeMs           = 10000.0;
		VictimGrind.Path                     = {FVector(100.0, 0.0, 100.0), FVector(1600.0, 0.0, 100.0)};
		VictimGrind.EntrySpeed               = 800.f;
		VictimGrind.GrindStartSimTimeMs      = 10200.0;
		VictimGrind.BreakFreeUnlockSimTimeMs = 11000.0;
		VictimGrind.bCanBreakFree            = true;
		Params.TimeStep.BaseSimTimeMs        = 10500.0;
		FProposedMove GrindProposed;
		TestTrue(TEXT("贴墙推进眩晕保护期内无法提前挣脱"),
			VictimGrind.GenerateMove_Async(Params.StartState, Params.TimeStep, nullptr, GrindProposed));
	}

	return !HasAnyErrors();
}

#endif
