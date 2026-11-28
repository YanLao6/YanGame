#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanWorldTriggerEffects.h"
#include "MoverMode/WorldTrigger/ChaosCharacterLaunchPadCheck.h"
#include "MoverMode/WorldTrigger/ChaosCharacterTeleporterCheck.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "WorldTrigger/WorldTriggerInputComponent.h"
#include "WorldTrigger/WorldTriggerInputs.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanChaosMoverSimulation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FYanWorldTriggerSecurityTest,
	"YanGame.Mover.WorldTriggerSecurity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FYanWorldTriggerSecurityTest::RunTest(const FString& Parameters)
{
	// 1. PIE 路径前缀剥离一致性校验
	const int32 ServerTriggerId = UYanWorldTriggerSubsystem::ComputeTriggerIdFromPath(
		TEXT("/Game/Maps/UEDPIE_0_Arena.Arena:PersistentLevel.BP_TeleportActor_C_1"));
	const int32 ClientTriggerId = UYanWorldTriggerSubsystem::ComputeTriggerIdFromPath(
		TEXT("/Game/Maps/UEDPIE_2_Arena.Arena:PersistentLevel.BP_TeleportActor_C_1"));
	const int32 StandaloneTriggerId = UYanWorldTriggerSubsystem::ComputeTriggerIdFromPath(
		TEXT("/Game/Maps/Arena.Arena:PersistentLevel.BP_TeleportActor_C_1"));
	TestTrue(TEXT("TriggerId 非零"), ServerTriggerId != 0);
	TestEqual(TEXT("PIE 服务端与客户端计算相同 TriggerId"), ServerTriggerId, ClientTriggerId);
	TestEqual(TEXT("PIE 与独立包路径计算相同 TriggerId"), ServerTriggerId, StandaloneTriggerId);

	// 2. 构造纯数据快照注册表与仿真实例
	TSharedRef<FYanWorldTriggerRegistry> Registry = MakeShared<FYanWorldTriggerRegistry>();

	constexpr int32 PortalTriggerId = 1001;
	FYanTeleporterRegistration PortalReg;
	PortalReg.TriggerTransform          = FTransform(FRotator::ZeroRotator, FVector(1000.0, 0.0, 100.0));
	PortalReg.TriggerBoxExtent          = FVector(50.0, 200.0, 400.0);
	PortalReg.PortalLocation            = FVector(1000.0, 0.0, 100.0);
	PortalReg.PortalNormal              = FVector::ForwardVector;
	PortalReg.MaxRelativeOffsetZ        = 700.0f;
	PortalReg.bKeepRelativeEntryUponExit = false;
	PortalReg.bLaunchOnTeleport         = true;
	PortalReg.LaunchMultiplier          = 1250.0f;
	constexpr int32 FirstDestinationId = 1002;
	constexpr int32 SelectedDestinationId = -9001;
	FYanTeleporterDestination Dest0;
	Dest0.DestinationId = FirstDestinationId;
	Dest0.ExitLocation = FVector(8000.0, 2000.0, 300.0);
	Dest0.ExitForward  = FVector(0.0, 1.0, 0.0);
	FYanTeleporterDestination Dest1 = Dest0;
	Dest1.DestinationId = SelectedDestinationId;
	Dest1.ExitLocation = FVector(9000.0, 3000.0, 300.0);
	PortalReg.Destinations = {Dest0, Dest1};
	Registry->SetTeleporter(PortalTriggerId, PortalReg);

	constexpr int32 PadTriggerId  = 2001;
	constexpr int32 Pad2TriggerId = 2002;
	FYanLaunchPadRegistration PadReg;
	PadReg.SphereCenter                  = FVector(-2000.0, 500.0, 100.0);
	PadReg.SphereRadius                  = 100.0f;
	PadReg.bVerticalOnly                 = false;
	PadReg.UpOverride                    = 0.5f;
	PadReg.Multiplier                    = 1600.0f;
	PadReg.bDoNotActivateOnFallEntry     = true;
	PadReg.MinimumVerticalVelocityAllowed = -450.0f;
	Registry->SetLaunchPad(PadTriggerId, PadReg);

	FYanLaunchPadRegistration Pad2Reg = PadReg;
	Pad2Reg.SphereCenter = FVector(-1850.0, 500.0, 250.0);
	Registry->SetLaunchPad(Pad2TriggerId, Pad2Reg);

	UYanChaosMoverSimulation* Simulation = NewObject<UYanChaosMoverSimulation>();
	Simulation->SetWorldTriggerRegistry(Registry);

	UChaosCharacterTeleporterCheck* TeleporterCheck = NewObject<UChaosCharacterTeleporterCheck>();
	TeleporterCheck->SetSimulation(Simulation);

	UChaosCharacterLaunchPadCheck* LaunchPadCheck = NewObject<UChaosCharacterLaunchPadCheck>();
	LaunchPadCheck->SetSimulation(Simulation);

	// 仿真先记录入门，随后用登记出口解析请求。
	FSimulationTickParams Params;
	Params.TimeStep.StepMs = 16.67f;
	Params.TimeStep.ServerFrame = 10;
	FMoverDefaultSyncState& SyncState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	FWorldTriggerInputs&    Inputs    = Params.StartState.InputCmd.InputCollection.FindOrAddMutableDataByType<FWorldTriggerInputs>();

	auto& TriggerState = Params.StartState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanWorldTriggerState>();
	const auto ObservePortals = [&]()
	{
		Registry->UpdatePortalEntries(TriggerState.PortalEntries, SyncState.GetLocation_WorldSpace(),
			SyncState.GetVelocity_WorldSpace(), 42.f, 96.f, TriggerState.TeleportCount);
	};
	const auto ObserveRequest = [&]()
	{
		UChaosCharacterTeleporterCheck::UpdatePendingRequest(*Simulation, Params.TimeStep, &Inputs, Params.StartState.SyncState);
	};
	const auto LeavePortal = [&]()
	{
		SyncState.SetTransforms_WorldSpace(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
		ObservePortals();
	};

	Inputs.bWantsWorldTeleport            = true;
	Inputs.WorldTeleportRequestId         = 1;
	Inputs.WorldTeleportTriggerId         = PortalTriggerId;

	// 作弊场景 A：角色远在出生点 (0, 0, 100)，伪造距其 1000cm 的传送门请求
	SyncState.SetTransforms_WorldSpace(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	ObserveRequest();
	TestEqual(TEXT("远处请求不建立等待记录"), TriggerState.PendingTeleport.RequestId, 0);
	TestEqual(TEXT("远处伪造传送请求被服务端距离复核拦截"), TeleporterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

	// 客户端脉冲先到，服务端下一步才发现真实重叠。
	SyncState.SetTransforms_WorldSpace(FVector(1120.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	ObservePortals();
	ObserveRequest();
	TestEqual(TEXT("近门请求先登记"), TriggerState.PendingTeleport.RequestId, 1);
	const int32 ExpiresAt = TriggerState.PendingTeleport.ExpiresAtFrame;
	TestEqual(TEXT("只在容差区等待，不能传送"), TeleporterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	++Params.TimeStep.ServerFrame;
	ObserveRequest();
	TestEqual(TEXT("重复序号不会展期"), TriggerState.PendingTeleport.ExpiresAtFrame, ExpiresAt);
	Inputs.bWantsWorldTeleport = false;
	ObserveRequest();

	// 正常场景：角色位于传送门触发盒内 (1020, 0, 100)
	SyncState.SetTransforms_WorldSpace(FVector(1020.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	ObservePortals();
	TestEqual(TEXT("门内合法传送请求通过校验"), TeleporterCheck->Evaluate_Implementation(Params).NextMode, TeleporterCheck->TransitionToMode);

	FYanWorldTeleportEffect FrontExit;
	TestTrue(TEXT("正面入口生成传送结果"), TeleporterCheck->ResolveTeleport(Params, FrontExit));
	TestTrue(TEXT("正面入门偏航与镜头一致"), FMath::IsNearlyEqual(FrontExit.CameraYawDelta, -90.f));
	Swap(PortalReg.Destinations[0], PortalReg.Destinations[1]);
	Registry->SetTeleporter(PortalTriggerId, PortalReg);
	Inputs.bWantsWorldTeleport = true;
	Inputs.WorldTeleportRequestId = 200;
	Params.TimeStep.ServerFrame += 7;
	ObservePortals();
	ObserveRequest();
	FYanWorldTeleportEffect RepeatedExit;
	TestTrue(TEXT("重演同一同步状态可解析出口"), TeleporterCheck->ResolveTeleport(Params, RepeatedExit));
	TestEqual(TEXT("同次驻留的请求帧、请求序号与候选登记顺序均不改变出口"), RepeatedExit.DestinationId, FrontExit.DestinationId);
	TestEqual(TEXT("相同同步状态生成相同落点"), RepeatedExit.TargetLocation, FrontExit.TargetLocation);

	TriggerState.PortalEntries[0].bConsumed = true;
	TestFalse(TEXT("同一次驻留只能传送一次"), TeleporterCheck->ResolveTeleport(Params, RepeatedExit));
	LeavePortal();
	SyncState.SetTransforms_WorldSpace(FVector(980.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	ObservePortals();
	FYanWorldTeleportEffect BackExit;
	TestTrue(TEXT("背面入口生成传送结果"), TeleporterCheck->ResolveTeleport(Params, BackExit));
	TestTrue(TEXT("背面入门的偏航差由角色位置决定"), FMath::IsNearlyEqual(BackExit.CameraYawDelta, 90.f));
	LeavePortal();
	SyncState.SetTransforms_WorldSpace(PortalReg.PortalLocation, FRotator::ZeroRotator, FVector(-300.0, 0.0, 0.0), FVector::ZeroVector);
	ObservePortals();
	FYanWorldTeleportEffect CrossingExit;
	TestTrue(TEXT("门面上的穿越生成传送结果"), TeleporterCheck->ResolveTeleport(Params, CrossingExit));
	TestEqual(TEXT("门面上按穿越方向推导入门侧"), CrossingExit.CameraYawDelta, FrontExit.CameraYawDelta);

	TSet<int32> DestinationsAcrossFrames;
	for (int32 Frame = Params.TimeStep.ServerFrame + 1, LastFrame = Frame + 15; Frame <= LastFrame; ++Frame)
	{
		LeavePortal();
		Params.TimeStep.ServerFrame = Frame;
		SyncState.SetTransforms_WorldSpace(PortalReg.PortalLocation, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
		ObservePortals();
		++Inputs.WorldTeleportRequestId;
		ObserveRequest();
		FYanWorldTeleportEffect FrameExit;
		if (TeleporterCheck->ResolveTeleport(Params, FrameExit))
		{
			DestinationsAcrossFrames.Add(FrameExit.DestinationId);
		}
	}
	TestEqual(TEXT("同一传送计数在不同仿真帧重新入门仍选同一出口"), DestinationsAcrossFrames.Num(), 1);
	TestTrue(TEXT("重叠帧不同仍与原预测出口相同"), DestinationsAcrossFrames.Contains(FrontExit.DestinationId));

	TSet<int32> DestinationsAcrossTeleports;
	for (uint32 Count = 0; Count < 16; ++Count)
	{
		TArray<FPortalEntry> Entries;
		Registry->UpdatePortalEntries(Entries, PortalReg.PortalLocation, FVector::ZeroVector, 42.f, 96.f, Count);
		if (TestEqual(TEXT("新驻留只记录对应的入口"), Entries.Num(), 1))
		{
			DestinationsAcrossTeleports.Add(Entries[0].DestinationId);
		}
	}
	TestEqual(TEXT("不同传送计数仍可分流到两个出口"), DestinationsAcrossTeleports.Num(), 2);

	// 过期之后，原始序号即使仍出现在输入中也不能复活。
	Params.TimeStep.ServerFrame = TriggerState.PendingTeleport.ExpiresAtFrame + 1;
	ObserveRequest();
	TestEqual(TEXT("过期请求在真实入门后也不会被重发唤醒"), TeleporterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	TestEqual(TEXT("过期后保留已登记序号水位"), TriggerState.LastAdmittedTeleportRequestId, Inputs.WorldTeleportRequestId);
	++Inputs.WorldTeleportRequestId;

	// 作弊场景 C：伪造未登记的 TriggerId
	Inputs.WorldTeleportTriggerId = 999999;
	ObserveRequest();
	TestEqual(TEXT("未登记传送门 ID 被拒绝"), TeleporterCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	Inputs.bWantsWorldTeleport = false;

	// 发射板安全复核：远处请求、高速坠入、同板驻留与跨板触发。
	constexpr int32 FirstLaunchRequestId = 256;
	constexpr int32 SecondLaunchRequestId = FirstLaunchRequestId + 1;
	Inputs.bWantsWorldLaunch    = true;
	Inputs.WorldLaunchRequestId = FirstLaunchRequestId;
	Inputs.WorldLaunchTriggerId = PadTriggerId;

	SyncState.SetTransforms_WorldSpace(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestEqual(TEXT("远处伪造发射板请求被拦截"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

	// 高速下坠进入（-900 < -450 - 100）被拒绝
	SyncState.SetTransforms_WorldSpace(FVector(-2000.0, 500.0, 120.0), FRotator::ZeroRotator, FVector(0.0, 0.0, -900.0), FVector::ZeroVector);
	TestEqual(TEXT("高速下坠强触发发射板被拦截"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

	// 合法踩入发射板
	SyncState.SetTransforms_WorldSpace(FVector(-2000.0, 500.0, 120.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestEqual(TEXT("球内合法发射板请求通过校验"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, LaunchPadCheck->TransitionToMode);

	// 速度容差仍能放行时序偏差，但不算作真实几何驻留。
	const FVector MarginLocation = PadReg.SphereCenter + FVector(400.0, 0.0, 0.0);
	SyncState.SetTransforms_WorldSpace(MarginLocation, FRotator::ZeroRotator, FVector(8000.0, 0.0, 0.0), FVector::ZeroVector);
	TestEqual(TEXT("速度容差带内的发射请求通过校验"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, LaunchPadCheck->TransitionToMode);
	SyncState.SetTransforms_WorldSpace(MarginLocation, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestFalse(TEXT("速度容差带不属于真实驻留边界"), UChaosCharacterLaunchPadCheck::IsWithinReleaseBounds(SyncState, nullptr, PadReg));
	SyncState.SetTransforms_WorldSpace(PadReg.SphereCenter + FVector(600.0, 0.0, 0.0), FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestFalse(TEXT("完全离开接受范围后可解锁"), UChaosCharacterLaunchPadCheck::IsWithinReleaseBounds(SyncState, nullptr, PadReg));
	SyncState.SetTransforms_WorldSpace(MarginLocation, FRotator::ZeroRotator, FVector(8000.0, 0.0, 0.0), FVector::ZeroVector);

	Simulation->GetLocalSimInput_Mutable().FindOrAddMutableDataByType<FChaosMoverSimulationDefaultInputs>();
	FMoverTickStartData EffectStartState;
	FApplyMovementEffectParams_Async ApplyParams{.Simulation = Simulation, .StartState = &EffectStartState, .TimeStep = &Params.TimeStep};
	for (const int32 RequestId : {FirstLaunchRequestId, SecondLaunchRequestId})
	{
		const bool bFirstPad = RequestId == FirstLaunchRequestId;
		const int32 TriggerId = bFirstPad ? PadTriggerId : Pad2TriggerId;
		const FYanLaunchPadRegistration& Pad = bFirstPad ? PadReg : Pad2Reg;
		SyncState.SetTransforms_WorldSpace(Pad.SphereCenter, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
		Inputs.WorldLaunchRequestId = RequestId;
		Inputs.WorldLaunchTriggerId = TriggerId;
		TestEqual(TEXT("新的发射序号可触发当前发射板，不受其他板驻留锁阻挡"),
			LaunchPadCheck->Evaluate_Implementation(Params).NextMode, LaunchPadCheck->TransitionToMode);

		EffectStartState = Params.StartState;
		FYanWorldLaunchEffect Effect;
		Effect.TriggerId = TriggerId;
		Effect.RequestId = RequestId;
		Effect.Mode = EChaosMoverVelocityEffectMode::AdditiveVelocity;
		Effect.VelocityOrImpulseToApply = FYanWorldTriggerRegistry::ComputeLaunchPadVelocity(Pad, FVector::ForwardVector);
		TestTrue(TEXT("合法发射效果成功施加"), Effect.ApplyMovementEffect_Async(ApplyParams, Params.StartState.SyncState));
		TestEqual(TEXT("发射后推进消费水位"), TriggerState.LastLaunchRequestId, RequestId);
		TestEqual(TEXT("发射效果施加预期速度"), SyncState.GetVelocity_WorldSpace(), Effect.VelocityOrImpulseToApply);
		const auto& Events = Simulation->GetEvents();
		const auto* LaunchResult = !Events.IsEmpty() ? Events.Last()->CastTo<FMovementRequestResult>() : nullptr;
		TestTrue(TEXT("施力成功时发布真实触发器与请求序号"), LaunchResult && LaunchResult->TriggerId == TriggerId && LaunchResult->RequestId == RequestId);

		++Inputs.WorldLaunchRequestId;
		TestEqual(TEXT("未离开同一发射板时，新序号也不能叠速"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	}

	Inputs.WorldLaunchRequestId = SecondLaunchRequestId + 1;
	TestEqual(TEXT("重叠区域内第二块发射板保持驻留锁"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	Inputs.WorldLaunchTriggerId = PadTriggerId;
	TestEqual(TEXT("触发第二块后第一块仍保持驻留锁"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);

	// 网络位序列化往返须保留所有驻留锁和已执行的传送结果。
	TriggerState.TeleportCount = 1;
	TriggerState.LastTeleportTriggerId = FrontExit.TriggerId;
	TriggerState.LastTeleportDestinationId = FrontExit.DestinationId;
	TriggerState.TeleportCameraYaw = FrontExit.CameraYawDelta;
	SyncState.SetTransforms_WorldSpace(PortalReg.PortalLocation, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	Inputs.WorldTeleportTriggerId = PortalTriggerId;
	Inputs.bWantsWorldTeleport = true;
	ObserveRequest();
	TestEqual(TEXT("网络往返前已建立等待记录"), TriggerState.PendingTeleport.RequestId, Inputs.WorldTeleportRequestId);
	Inputs.bWantsWorldTeleport = false;
	FBitWriter StateWriter(768);
	bool bStateSuccess = false;
	TriggerState.NetSerialize(StateWriter, nullptr, bStateSuccess);
	TestTrue(TEXT("触发器同步状态序列化成功"), bStateSuccess);
	FBitReader StateReader(StateWriter.GetData(), StateWriter.GetNumBits());
	FYanWorldTriggerState ReceivedState;
	ReceivedState.NetSerialize(StateReader, nullptr, bStateSuccess);
	TestTrue(TEXT("触发器同步状态反序列化成功"), bStateSuccess);
	TestFalse(TEXT("同步状态往返保留驻留锁与传送结果"), TriggerState.ShouldReconcile(ReceivedState));
	TestEqual(TEXT("同步状态往返保留 8 位范围外的发射水位"), ReceivedState.LastLaunchRequestId, SecondLaunchRequestId);

	FTeleportPresentationState Presentation;
	TestTrue(TEXT("首次看到预测传送时播放 Cue"), Presentation.Update(&ReceivedState));
	TestFalse(TEXT("重复最终化不重播 Cue"), Presentation.Update(&ReceivedState));
	const FYanWorldTriggerState BeforeTeleport;
	TestFalse(TEXT("回退不会重播 Cue"), Presentation.Update(&BeforeTeleport));
	TestTrue(TEXT("撤销预测后同一门对的真实传送重新播放 Cue"), Presentation.Update(&ReceivedState));

	// 真实驻留不受速度影响；离开真实球面即解锁，原地停在容差带则不算重新踩入。
	const FVector OutsidePad = PadReg.SphereCenter - FVector(160.0, 0.0, 0.0);
	SyncState.SetTransforms_WorldSpace(PadReg.SphereCenter, FRotator::ZeroRotator, FVector(800.0, 0.0, 0.0), FVector::ZeroVector);
	UChaosCharacterLaunchPadCheck::UpdateLaunchResidencies(TriggerState, SyncState, nullptr, *Registry);
	SyncState.SetTransforms_WorldSpace(PadReg.SphereCenter, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	UChaosCharacterLaunchPadCheck::UpdateLaunchResidencies(TriggerState, SyncState, nullptr, *Registry);
	TestTrue(TEXT("球内原地减速后仍保留驻留锁"), TriggerState.ActiveLaunchTriggerIds.Contains(PadTriggerId));
	SyncState.SetTransforms_WorldSpace(OutsidePad, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	UChaosCharacterLaunchPadCheck::UpdateLaunchResidencies(TriggerState, SyncState, nullptr, *Registry);
	TestFalse(TEXT("离开真实边界但仍在容差带内时解除驻留锁"), TriggerState.ActiveLaunchTriggerIds.Contains(PadTriggerId));
	TestTrue(TEXT("容差带内保留防重记录"), TriggerState.LaunchExitGuardTriggerIds.Contains(PadTriggerId));
	Inputs.WorldLaunchTriggerId = PadTriggerId;
	TestEqual(TEXT("仅停在容差带内不能用新序号再次触发"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
	SyncState.SetTransforms_WorldSpace(PadReg.SphereCenter, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestEqual(TEXT("未离开外层容差仍可真实折返并用新序号触发"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, LaunchPadCheck->TransitionToMode);
	FYanWorldLaunchEffect ReplayEffect;
	ReplayEffect.TriggerId = PadTriggerId;
	ReplayEffect.Mode = EChaosMoverVelocityEffectMode::AdditiveVelocity;
	ReplayEffect.VelocityOrImpulseToApply = FVector(0.0, 0.0, 500.0);
	const auto TestRejectedLaunch = [&](const int32 RequestId, const int32 ExpectedWatermark, const TCHAR* Case)
	{
		Inputs.WorldLaunchRequestId = RequestId;
		ReplayEffect.RequestId = RequestId;
		TestEqual(Case, LaunchPadCheck->Evaluate_Implementation(Params).NextMode, NAME_None);
		TestFalse(Case, ReplayEffect.ApplyMovementEffect_Async(ApplyParams, Params.StartState.SyncState));
		TestEqual(TEXT("被拒绝的效果不会更改发射水位"), TriggerState.LastLaunchRequestId, ExpectedWatermark);
		TestFalse(TEXT("被拒绝的效果不会重新锁板"), TriggerState.ActiveLaunchTriggerIds.Contains(PadTriggerId));
		TestEqual(TEXT("被拒绝的效果不会改变速度"), SyncState.GetVelocity_WorldSpace(), FVector::ZeroVector);
	};
	TestRejectedLaunch(SecondLaunchRequestId, SecondLaunchRequestId, TEXT("重复序号不能换板重放"));
	TestRejectedLaunch(FirstLaunchRequestId, SecondLaunchRequestId, TEXT("过期序号不能在已解锁的板上重放"));
	TestRejectedLaunch(0, SecondLaunchRequestId, TEXT("拒绝零序号"));
	TestRejectedLaunch(-1, SecondLaunchRequestId, TEXT("拒绝负序号"));

	TriggerState.LastLaunchRequestId = MAX_int32;
	Inputs.WorldLaunchRequestId = 1;
	TestEqual(TEXT("MAX_int32 后回绕到 1 仍可发射"), LaunchPadCheck->Evaluate_Implementation(Params).NextMode, LaunchPadCheck->TransitionToMode);
	EffectStartState = Params.StartState;
	ReplayEffect.RequestId = 1;
	TestTrue(TEXT("施加阶段接受回绕序号"), ReplayEffect.ApplyMovementEffect_Async(ApplyParams, Params.StartState.SyncState));
	TestEqual(TEXT("回绕后将水位推进到 1"), TriggerState.LastLaunchRequestId, 1);
	TriggerState.ActiveLaunchTriggerIds.Remove(PadTriggerId);
	SyncState.SetTransforms_WorldSpace(PadReg.SphereCenter, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	TestRejectedLaunch(MAX_int32, 1, TEXT("回绕后拒绝上一圈的最大序号"));

	// 保留一次性脉冲契约：速度施加失败也会消费新序号并锁定该板。
	const FMoverTickStartData EmptyEffectStartState;
	ApplyParams.StartState = &EmptyEffectStartState;
	ReplayEffect.RequestId = 2;
	const int32 EventsBeforeFailure = Simulation->GetEvents().Num();
	TestFalse(TEXT("缺少起始运动状态时不施加速度"), ReplayEffect.ApplyMovementEffect_Async(ApplyParams, Params.StartState.SyncState));
	TestEqual(TEXT("未施力不发布弹射结果"), Simulation->GetEvents().Num(), EventsBeforeFailure);
	TestEqual(TEXT("施加失败仍消费合法脉冲"), TriggerState.LastLaunchRequestId, 2);
	TestTrue(TEXT("施加失败仍保留驻留锁"), TriggerState.ActiveLaunchTriggerIds.Contains(PadTriggerId));

	// 输入仍只携带触发器标识与请求序号。
	FWorldTriggerInputs SentInputs;
	SentInputs.bWantsWorldLaunch              = true;
	SentInputs.WorldLaunchRequestId           = MAX_int32;
	SentInputs.WorldLaunchTriggerId           = PadTriggerId;
	SentInputs.bWantsWorldTeleport            = true;
	SentInputs.WorldTeleportRequestId         = 12;
	SentInputs.WorldTeleportTriggerId         = PortalTriggerId;

	FBitWriter Writer(256);
	bool       bOutSuccess = false;
	SentInputs.NetSerialize(Writer, nullptr, bOutSuccess);
	TestTrue(TEXT("输入包位序列化成功"), bOutSuccess && !Writer.IsError());

	FWorldTriggerInputs RecvInputs;
	FBitReader          Reader(Writer.GetData(), Writer.GetNumBits());
	RecvInputs.NetSerialize(Reader, nullptr, bOutSuccess);
	TestTrue(TEXT("输入包位反序列化成功"), bOutSuccess && !Reader.IsError());
	TestFalse(TEXT("网络往返后无需校正"), SentInputs.ShouldReconcile(RecvInputs));
	TestEqual(TEXT("输入包往返保留完整发射序号"), RecvInputs.WorldLaunchRequestId, MAX_int32);

	// 合并只保留最新的发射脉冲，序号与板 ID 必须一起替换。
	FWorldTriggerInputs Merged;
	FWorldTriggerInputs Incoming;
	Incoming.bWantsWorldLaunch = true;
	Incoming.WorldLaunchTriggerId = Pad2TriggerId;
	Merged.Merge(Incoming);
	TestFalse(TEXT("零序号不能在空输入中建立发射脉冲"), Merged.bWantsWorldLaunch);
	Merged.Merge(SentInputs);
	TestTrue(TEXT("空输入接受首个有效脉冲"), Merged.bWantsWorldLaunch);
	TestEqual(TEXT("首个脉冲保留完整序号"), Merged.WorldLaunchRequestId, MAX_int32);
	Incoming.WorldLaunchRequestId = MAX_int32 - 1;
	Merged.Merge(Incoming);
	TestEqual(TEXT("倒序合并保留较新的序号"), Merged.WorldLaunchRequestId, MAX_int32);
	TestEqual(TEXT("倒序合并不能改换发射板"), Merged.WorldLaunchTriggerId, PadTriggerId);
	Incoming.WorldLaunchRequestId = MAX_int32;
	Merged.Merge(Incoming);
	TestEqual(TEXT("相同序号不能改换合并后的发射板"), Merged.WorldLaunchTriggerId, PadTriggerId);
	Incoming.WorldLaunchRequestId = 1;
	Merged.Merge(Incoming);
	TestEqual(TEXT("合并接受回绕后的新序号"), Merged.WorldLaunchRequestId, 1);
	TestEqual(TEXT("合并时同时更新新序号对应的板 ID"), Merged.WorldLaunchTriggerId, Pad2TriggerId);
	Merged.Merge(SentInputs);
	TestEqual(TEXT("回绕后合并不能回退到上一圈的序号"), Merged.WorldLaunchRequestId, 1);
	TestEqual(TEXT("回绕后合并不能回退到上一圈的板 ID"), Merged.WorldLaunchTriggerId, Pad2TriggerId);

	// 输入组件生成的序号应跨过旧的 8 位上限，且只投递一次脉冲。
	UWorldTriggerInputComponent* InputComponent = NewObject<UWorldTriggerInputComponent>();
	for (int32 Index = 0; Index < FirstLaunchRequestId; ++Index)
	{
		InputComponent->RequestLaunch(PadTriggerId);
	}
	FMoverInputCmdContext ProducedCmd;
	InputComponent->ProduceInput_Implementation(0, ProducedCmd);
	if (const FWorldTriggerInputs* ProducedInputs = ProducedCmd.InputCollection.FindDataByType<FWorldTriggerInputs>();
		TestNotNull(TEXT("输入组件写入世界触发器输入"), ProducedInputs))
	{
		TestTrue(TEXT("待投递的发射请求写入脉冲"), ProducedInputs->bWantsWorldLaunch);
		TestEqual(TEXT("输入组件序号跨过 255 时不截断"), ProducedInputs->WorldLaunchRequestId, FirstLaunchRequestId);
		InputComponent->ProduceInput_Implementation(0, ProducedCmd);
		TestFalse(TEXT("发射脉冲仅投递一次"), ProducedInputs->bWantsWorldLaunch);
	}

	return true;
}

#endif
