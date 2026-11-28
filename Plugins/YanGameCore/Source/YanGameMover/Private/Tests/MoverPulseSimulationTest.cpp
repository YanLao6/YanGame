#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Framework/Threading.h"
#include "MoveLibrary/MovementMixer.h"
#include "MovementMode.h"
#include "MovementModeTransition.h"
#include "MoverLayeredMove/YanBlinkToMove.h"
#include "MoverMode/Blink/ChaosCharacterBlinkCheck.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/Dash/ChaosCharacterAirDashCheck.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanChaosMoverSimulation.h"
#include "YanMoverDataModelTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverPulseSimulationTest, "YanGame.Mover.PulseSimulation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverPulseSimulationTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::ChaosMover;
	const FGameplayTag BlinkTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Blink"));
	const FGameplayTag AirDashTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.AirDash"));
	const auto Auth = MakeShared<FYanMoverAbilityAuth>();
	const auto OtherActorAuth = MakeShared<FYanMoverAbilityAuth>();
	TestEqual(TEXT("首个角色的首个请求从 1 开始"), Auth->AllocateLocalPulseRequestId(BlinkTag), 1);
	TestEqual(TEXT("另一角色独立分配请求序号"), OtherActorAuth->AllocateLocalPulseRequestId(BlinkTag), 1);
	TestEqual(TEXT("同一角色的不同脉冲通道独立分配序号"), Auth->AllocateLocalPulseRequestId(AirDashTag), 1);
	Auth->RevokeImmediate(BlinkTag);
	const int32 RequestId = Auth->AllocateLocalPulseRequestId(BlinkTag);
	TestEqual(TEXT("撤销技能授权不会重置角色的序号"), RequestId, 2);

	const FName BlockedMode(TEXT("PulseBlocked"));
	const FName EnabledMode(TEXT("PulseEnabled"));
	auto* Simulation = NewObject<UYanChaosMoverSimulation>();
	auto* NullMode = NewObject<UNullMovementMode>(Simulation);
	auto* NoBlink = NewObject<UNullMovementMode>(Simulation);
	auto* CanBlink = NewObject<UNullMovementMode>(Simulation);
	auto* Blink = NewObject<UChaosCharacterBlinkCheck>(CanBlink);
	Blink->SetSimulation(Simulation);
	Blink->TransitionToMode = EnabledMode;
	CanBlink->Transitions.Add(Blink);
	auto* Dash = NewObject<UChaosCharacterAirDashCheck>(CanBlink);
	Dash->SetSimulation(Simulation);
	Dash->TransitionToMode = EnabledMode;
	CanBlink->Transitions.Add(Dash);

	UChaosMoverSimulation::FInitParams InitParams;
	InitParams.NullMovementMode = NullMode;
	InitParams.ImmediateModeTransition = NewObject<UImmediateMovementModeTransition>(Simulation);
	InitParams.MovementMixer = NewObject<UMovementMixer>(Simulation);
	InitParams.StartingMovementMode = BlockedMode;
	InitParams.ModesToRegister.Add(BlockedMode, NoBlink);
	InitParams.ModesToRegister.Add(EnabledMode, CanBlink);
	Simulation->Init(InitParams);
	Simulation->SetAbilityAuth(Auth);

	FMoverSimContext SimContext;
	SimContext.Simulation = Simulation;
	SimContext.Blackboard = Simulation->GetRollbackBlackboardSimWrapper();
	const auto Tick = [&](const int32 Frame, const FSimulationInputData& Input, const FName NextMode = NAME_None)
	{
		Chaos::FPhysicsThreadContextScope PhysicsScope(true);
		if (!NextMode.IsNone())
		{
			Simulation->QueueNextMovementMode(NextMode);
		}
		FMoverTimeStep Step;
		Step.ServerFrame = Frame;
		Step.BaseSimTimeMs = Frame * 16.0;
		Step.StepMs = 16.f;
		FSimulationOutputData Output;
		Simulation->SimulationTick(SimContext, Step, Input, Output);
		return Output;
	};
	const auto GetWatermark = [BlinkTag](const FSimulationOutputData& Output)
	{
		const auto* PulseState = Output.SyncState.SyncStateCollection.FindDataByType<FMoverPulseState>();
		return PulseState ? PulseState->GetLastRequestId(BlinkTag) : 0;
	};

	const FSimulationInputData EmptyInput;
	TestEqual(TEXT("初始模式没有 Blink Transition"), Tick(1, EmptyInput).SyncState.MovementMode, BlockedMode);
	Auth->GrantPulse(BlinkTag, 37);
	FSimulationInputData SceneInput;
	SceneInput.InputCmd.InputCollection.FindOrAddMutableDataByType<FContextualScenePrediction>().RequestId = 1;
	auto& BlinkInput = SceneInput.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	BlinkInput.bWantsToBlink = true;
	BlinkInput.BlinkRequestId = RequestId;
	BlinkInput.BlinkActivationId = 37;
	BlinkInput.BlinkTargetPoint = FVector(300.0, 0.0, 0.0);

	const auto SceneFrame = Tick(2, SceneInput);
	TestEqual(TEXT("场景过滤帧没有消费请求"), GetWatermark(SceneFrame), 0);
	TestNull(TEXT("场景过滤帧不向 Transition 暴露技能输入"), SceneFrame.LastUsedInputCmd.InputCollection.FindDataByType<FYanCharacterInputs>());
	TestEqual(TEXT("过滤场景锁不修改原始输入包"), BlinkInput.BlinkRequestId, RequestId);

	FSimulationInputData DashInput;
	auto& DashIntent = DashInput.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	DashIntent.bWantsToAirDash = true;
	DashIntent.AirDashRequestId = Auth->AllocateLocalPulseRequestId(AirDashTag);
	DashIntent.AirDashActivationId = 53;
	Auth->GrantPulse(AirDashTag, 53);
	const auto BlockedFrame = Tick(3, DashInput);
	const auto* Offered = BlockedFrame.LastUsedInputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	TestTrue(TEXT("解锁后不补发 Blink；已授权空冲在原帧交给模式判定"), Offered && !Offered->bWantsToBlink && Offered->bWantsToAirDash);

	const auto EnabledFrame = Tick(4, EmptyInput, EnabledMode);
	TestEqual(TEXT("确实进入可触发模式"), EnabledFrame.SyncState.MovementMode, EnabledMode);
	TestEqual(TEXT("旧 Blink 不能在新模式执行"), GetWatermark(EnabledFrame), 0);
	const auto* NextInput = EnabledFrame.LastUsedInputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	TestTrue(TEXT("旧空冲不能随模式切换再次准入"), NextInput && !NextInput->bWantsToAirDash);

	FSimulationInputData FreshBlinkInput;
	auto& FreshBlink = FreshBlinkInput.InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	FreshBlink.bWantsToBlink = true;
	FreshBlink.BlinkTargetPoint = FVector(300.0, 0.0, 0.0);
	const int32 FreshBlinkRequestId = Auth->AllocateLocalPulseRequestId(BlinkTag);
	TestEqual(TEXT("新输入分配独立的非零 Blink 请求 ID"), FreshBlinkRequestId, RequestId + 1);
	FreshBlink.BlinkRequestId = FreshBlinkRequestId;
	FreshBlink.BlinkActivationId = 38;
	Auth->GrantPulse(BlinkTag, 38);
	const auto CountBlinkResults = [FreshBlinkRequestId](const FSimulationOutputData& Output)
	{
		return Output.Events.FilterByPredicate([FreshBlinkRequestId](const TSharedPtr<FMoverSimulationEventData>& Event)
		{
			const auto* Result = Event ? Event->CastTo<FMovementRequestResult>() : nullptr;
			return Result && Result->TriggerId == 0 && Result->RequestId == FreshBlinkRequestId;
		}).Num();
	};
	const auto ExecutedFrame = Tick(5, FreshBlinkInput);
	TestEqual(TEXT("新按键的真实效果写入同步水位"), GetWatermark(ExecutedFrame), FreshBlinkRequestId);
	const auto* AppliedInput = ExecutedFrame.LastUsedInputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	TestTrue(TEXT("新 Blink 脉冲在可执行模式被准入"), AppliedInput && AppliedInput->bWantsToBlink && AppliedInput->BlinkRequestId == FreshBlinkRequestId);
	TestEqual(TEXT("Blink 开始帧不发布结束结果"), CountBlinkResults(ExecutedFrame), 0);
	const auto MovingFrame = Tick(6, EmptyInput);
	const auto* ActiveBlink = MovingFrame.SyncState.LayeredMoves.FindActiveMove<FYanLayeredMove_BlinkTo>();
	TestTrue(TEXT("实际运行的分层移动携带本次请求 ID"), ActiveBlink && ActiveBlink->BlinkRequestId == FreshBlinkRequestId);
	TestEqual(TEXT("位移过程不发布结束结果"), CountBlinkResults(MovingFrame), 0);
	if (ActiveBlink)
	{
		const double FinishTimeMs = ActiveBlink->StartSimTimeMs + ActiveBlink->DurationMs;
		for (int32 Frame = 7; Frame <= 30; ++Frame)
		{
			const bool bCompletesThisFrame = Frame * 16.0 < FinishTimeMs && (Frame + 1) * 16.0 >= FinishTimeMs;
			TestEqual(TEXT("仅跨越仿真完成时间的帧发布一次结束结果"), CountBlinkResults(Tick(Frame, EmptyInput)), bCompletesThisFrame ? 1 : 0);
		}
	}

	Simulation->Deinit();
	return true;
}

#endif
