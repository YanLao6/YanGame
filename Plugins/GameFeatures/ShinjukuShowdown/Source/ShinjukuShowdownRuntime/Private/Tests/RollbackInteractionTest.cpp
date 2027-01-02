#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Threading.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "RollbackInteraction/RollbackInteractionComponent.h"
#include "RollbackInteraction/RollbackInteractionSimulation.h"
#include "RollbackInteraction/RollbackInteractionTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	FRollbackInteractionActionRule MakeDefaultThrowRule()
	{
		FRollbackInteractionActionRule Rule;
		Rule.Style = ERollbackInteractionStyle::Throw;
		Rule.StartupFrames = 5;
		Rule.ActiveFrames = 3;
		Rule.TechFrames = 9;
		Rule.ExecuteFrames = 24;
		Rule.RecoveryFrames = 18;
		Rule.WhiffRecoveryFrames = 24;
		Rule.TechRecoveryFrames = 18;
		Rule.bRequireGroundedAttacker = true;
		Rule.bRequireGroundedVictim = true;
		Rule.bCanBeTeched = true;
		Rule.bEndOnInputRelease = false;
		Rule.bAllowMovementDuringStartup = false;
		Rule.Range = 180.0f;
		Rule.MaxHeightDifference = 50.0f;
		Rule.HalfAngleDegrees = 60.0f;
		Rule.ThrowRelativeOffset = FVector(100.0, 0.0, 0.0);
		Rule.ThrowRelativeYawDegrees = 180.0f;
		Rule.bUseThrowArc = true;
		Rule.ThrowDistance = 260.0f;
		Rule.ThrowHeight = 100.0f;
		Rule.TechPushbackDistance = 70.0f;
		return Rule;
	}

	FRollbackInteractionActionRule MakeDefaultPairedCarryRule()
	{
		FRollbackInteractionActionRule Rule;
		Rule.Style = ERollbackInteractionStyle::PairedCarry;
		Rule.StartupFrames = 3;
		Rule.ActiveFrames = 4;
		Rule.TechFrames = 0;
		Rule.ExecuteFrames = 150;
		Rule.RecoveryFrames = 0;
		Rule.WhiffRecoveryFrames = 8;
		Rule.TechRecoveryFrames = 12;
		Rule.bRequireGroundedAttacker = false;
		Rule.bRequireGroundedVictim = false;
		Rule.bCanBeTeched = false;
		Rule.bEndOnInputRelease = true;
		Rule.bAllowMovementDuringStartup = true;
		Rule.Range = 240.0f;
		Rule.MaxHeightDifference = 120.0f;
		Rule.HalfAngleDegrees = 70.0f;
		Rule.PairedMotionParams.MaxDurationSeconds = 2.5f;
		Rule.PairedMotionParams.WallParams.bEnableWallDrag = true;
		Rule.PairedMotionParams.WallParams.bEnableWallFinish = true;
		Rule.PairedMotionParams.WallParams.WallFinishDurationSeconds = 0.5f;
		return Rule;
	}

	struct FRollbackWorldHarness
	{
		TArray<FRollbackCombatantSnapshot> Combatants;
		TMap<uint32, FRollbackCombatantStepResult> LastResults;
		int32 Frame = 1;
		float StepMs = 16.6667f;

		FRollbackCombatantSnapshot& AddCombatant(const uint32 Id, const FVector& Location, const FVector& Forward)
		{
			FRollbackCombatantSnapshot& Snap = Combatants.AddDefaulted_GetRef();
			Snap.CombatantId = Id;
			Snap.Location = Location;
			Snap.Forward = Forward.GetSafeNormal2D();
			Snap.ControlForward = Snap.Forward;
			Snap.bGrounded = true;
			Snap.bAvailable = true;
			Snap.ActionRules.Add(MakeDefaultThrowRule());
			Snap.ActionRules.Add(MakeDefaultPairedCarryRule());
			return Snap;
		}

		FRollbackCombatantSnapshot* FindCombatant(const uint32 Id)
		{
			return Combatants.FindByPredicate([Id](const FRollbackCombatantSnapshot& Entry)
			{
				return Entry.CombatantId == Id;
			});
		}

		void PressAction(const uint32 Id, const uint8 Slot, const bool bHold = false)
		{
			if (FRollbackCombatantSnapshot* Snap = FindCombatant(Id))
			{
				++Snap->Input.PressSequence;
				if (Snap->Input.PressSequence == 0)
				{
					++Snap->Input.PressSequence;
				}
				Snap->Input.ActionSlot = Slot;
				if (bHold && Slot < 8)
				{
					Snap->Input.HoldMask |= static_cast<uint8>(1u << Slot);
				}
			}
		}

		void ReleaseAction(const uint32 Id, const uint8 Slot)
		{
			if (FRollbackCombatantSnapshot* Snap = FindCombatant(Id))
			{
				if (Slot < 8)
				{
					Snap->Input.HoldMask &= static_cast<uint8>(~(1u << Slot));
				}
			}
		}

		void Tick()
		{
			const int32 CurrentFrame = Frame++;
			for (FRollbackCombatantSnapshot& Snap : Combatants)
			{
				Snap.CapturedServerFrame = CurrentFrame - 1;
			}

			LastResults.Reset();
			RollbackInteraction::StepWorld(CurrentFrame, StepMs, Combatants, LastResults);

			for (FRollbackCombatantSnapshot& Snap : Combatants)
			{
				if (const FRollbackCombatantStepResult* Res = LastResults.Find(Snap.CombatantId))
				{
					Snap.State = Res->NextState;
					if (Res->bStartPairedMovement)
					{
						Snap.PairedState.SessionId = Res->NextState.ActiveSessionId;
						Snap.PairedState.Role = Res->NextState.bIsFollower ? EPairedMovementRole::Follower : EPairedMovementRole::Leader;
						Snap.PairedState.StartServerFrame = CurrentFrame;
						const int32 DurationFrames = FMath::Max(1, FMath::RoundToInt(Res->ActiveRule.PairedMotionParams.MaxDurationSeconds * 1000.0f / StepMs));
						Snap.PairedState.ExpirationServerFrame = CurrentFrame + DurationFrames;
						Snap.PairedState.TravelDirection = Res->InitialDirection;
						Snap.PairedState.Params = Res->ActiveRule.PairedMotionParams;
					}
					else if (Res->bPromotePairedWallFinish)
					{
						Snap.PairedState.TryPromoteToWallFinish(
							CurrentFrame,
							CurrentFrame * static_cast<double>(StepMs),
							StepMs,
							Snap.PairedState.Params.WallParams.WallFinishDurationSeconds);
					}
					else if (Res->bEndPairedMovement || Res->bForceClearPairedMovement)
					{
						const uint64 EndedId = Snap.PairedState.SessionId;
						Snap.PairedState.Clear();
						Snap.PairedState.LastEndedSessionId = EndedId;
					}
				}
			}
		}

		void TickCount(const int32 Count)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Tick();
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionDynamicMultiTargetTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.DynamicMultiTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionDynamicMultiTargetTest::RunTest(const FString& Parameters)
{
	// 3 人房间：A 面前有两个合法目标 B（110cm）与 C（160cm），且顺序打乱传入，结果必须稳定选中更近的 B。
	FRollbackWorldHarness WorldA;
	WorldA.AddCombatant(10, FVector::ZeroVector, FVector::ForwardVector);
	WorldA.AddCombatant(20, FVector(160.0, 0.0, 0.0), -FVector::ForwardVector);
	WorldA.AddCombatant(30, FVector(110.0, 0.0, 0.0), -FVector::ForwardVector);
	WorldA.PressAction(10, 0);
	WorldA.TickCount(6); // 5F Startup + 1F Active

	TestTrue(TEXT("发起方进入持有阶段"), WorldA.FindCombatant(10)->State.Phase == ERollbackInteractionPhase::Holding);
	TestEqual(TEXT("动态选择最近目标而非更小 ID 的远目标"), WorldA.FindCombatant(10)->State.PartnerCombatantId, 30u);
	TestTrue(TEXT("较近目标进入受投持有态"), WorldA.FindCombatant(30)->State.Phase == ERollbackInteractionPhase::Holding);
	TestTrue(TEXT("较近目标标记为 Follower"), WorldA.FindCombatant(30)->State.bIsFollower);
	TestTrue(TEXT("较远目标保持 Idle 不受影响"), WorldA.FindCombatant(20)->State.Phase == ERollbackInteractionPhase::Idle);

	// 反转快照数组顺序执行相同裁决，验证线程调度顺序完全无关。
	FRollbackWorldHarness WorldReversed;
	WorldReversed.AddCombatant(30, FVector(110.0, 0.0, 0.0), -FVector::ForwardVector);
	WorldReversed.AddCombatant(20, FVector(160.0, 0.0, 0.0), -FVector::ForwardVector);
	WorldReversed.AddCombatant(10, FVector::ZeroVector, FVector::ForwardVector);
	WorldReversed.PressAction(10, 0);
	WorldReversed.TickCount(6);

	TestFalse(TEXT("打乱快照顺序后发起方状态完全一致"),
		WorldA.FindCombatant(10)->State.ShouldReconcile(WorldReversed.FindCombatant(10)->State));
	TestFalse(TEXT("打乱快照顺序后受投方状态完全一致"),
		WorldA.FindCombatant(30)->State.ShouldReconcile(WorldReversed.FindCombatant(30)->State));

	// 同距离竞争：A(10) 与 C(20) 同帧同时争抢中间的 B(30)，确定性由更小 CombatantId(10) 胜出，C 保持 Active。
	FRollbackWorldHarness Contested;
	Contested.AddCombatant(20, FVector(220.0, 0.0, 0.0), -FVector::ForwardVector);
	Contested.AddCombatant(30, FVector(110.0, 0.0, 0.0), -FVector::ForwardVector);
	Contested.AddCombatant(10, FVector::ZeroVector, FVector::ForwardVector);
	Contested.PressAction(10, 0);
	Contested.PressAction(20, 0);
	Contested.TickCount(6);

	TestTrue(TEXT("同距离竞争由较小 CombatantId 确定性胜出"), Contested.FindCombatant(10)->State.Phase == ERollbackInteractionPhase::Holding);
	TestEqual(TEXT("胜出者搭档为中间目标"), Contested.FindCombatant(10)->State.PartnerCombatantId, 30u);
	TestTrue(TEXT("中间目标归属胜出者"), Contested.FindCombatant(30)->State.PartnerCombatantId == 10u);
	TestTrue(TEXT("竞争失利者不与同一目标重复配对"), Contested.FindCombatant(20)->State.Phase == ERollbackInteractionPhase::Active);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionThrowAndLateTechTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.ThrowAndLateTechRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionThrowAndLateTechTest::RunTest(const FString& Parameters)
{
	// 1. 正常投技流程 + 预测完成 -> 迟到拆投回滚撤销完成事件。
	FRollbackWorldHarness Predicted;
	Predicted.AddCombatant(1, FVector::ZeroVector, FVector::ForwardVector);
	Predicted.AddCombatant(2, FVector(120.0, 0.0, 0.0), -FVector::ForwardVector);
	Predicted.PressAction(1, 0);
	Predicted.TickCount(6); // 进入 Holding

	TestTrue(TEXT("进入 Holding 拆投窗口"), Predicted.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Holding);
	const FRollbackWorldHarness Checkpoint = Predicted;
	const int32 TotalRemaining = 9 + 24 + 1; // TechFrames + ExecuteFrames + 1
	Predicted.TickCount(TotalRemaining);

	TestTrue(TEXT("预测投出完成进入 Recovery"), Predicted.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Recovery);
	TestEqual(TEXT("预测产生 1 条完成结算事件"), Predicted.FindCombatant(1)->State.Completions.Num(), 1);
	TestEqual(TEXT("完成事件目标 ID 正确"), Predicted.FindCombatant(1)->State.Completions[0].TargetCombatantId, 2u);

	// 回滚到 Holding 窗口内第 3 帧注入受害者迟到的拆投按键。
	FRollbackWorldHarness Replayed = Checkpoint;
	Replayed.TickCount(2);
	Replayed.PressAction(2, 0);
	Replayed.Tick();

	TestTrue(TEXT("迟到拆投触发攻击方进入 TechRecovery"), Replayed.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::TechRecovery);
	TestTrue(TEXT("迟到拆投触发受投方进入 TechRecovery"), Replayed.FindCombatant(2)->State.Phase == ERollbackInteractionPhase::TechRecovery);
	TestTrue(TEXT("拆投攻击方获得背向弹开目标点"), Replayed.FindCombatant(1)->State.TargetLocation.X < 0.0);
	TestTrue(TEXT("拆投受投方获得正向弹开目标点"), Replayed.FindCombatant(2)->State.TargetLocation.X > 120.0);

	Replayed.TickCount(TotalRemaining);
	TestEqual(TEXT("回滚重演彻底撤销错误预测的完成事件"), Replayed.FindCombatant(1)->State.Completions.Num(), 0);
	TestTrue(TEXT("拆投恢复完毕自动解锁回 Idle"), Replayed.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Idle);
	TestTrue(TEXT("拆投恢复完毕受投方自动解锁回 Idle"), Replayed.FindCombatant(2)->State.Phase == ERollbackInteractionPhase::Idle);

	// 2. 早按拆投：受投方在攻击方起手途中（命中前 2 帧）按下投技并处于 Startup 阶段时，命中瞬间同样进入拆投弹开。
	FRollbackWorldHarness EarlyTech;
	EarlyTech.AddCombatant(1, FVector::ZeroVector, FVector::ForwardVector);
	EarlyTech.AddCombatant(2, FVector(120.0, 0.0, 0.0), -FVector::ForwardVector);
	EarlyTech.PressAction(1, 0);
	EarlyTech.TickCount(3);
	EarlyTech.PressAction(2, 0);
	EarlyTech.TickCount(3);
	TestTrue(TEXT("早按起手期被抓同样触发攻击方拆投"), EarlyTech.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::TechRecovery);
	TestTrue(TEXT("早按起手期被抓同样触发受投方拆投"), EarlyTech.FindCombatant(2)->State.Phase == ERollbackInteractionPhase::TechRecovery);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionPairedCarryTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.PairedCarryBridgeAndWallFinish",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionPairedCarryTest::RunTest(const FString& Parameters)
{
	// 槽位 1 为 PairedCarry：按住发起 -> 3F 前摇后同帧抓住 -> 桥接 PairedMovementSyncState -> 贴墙态松键进 PairedFinish -> 播完退出产生完成事件。
	FRollbackWorldHarness World;
	World.AddCombatant(100, FVector::ZeroVector, FVector::ForwardVector);
	World.AddCombatant(200, FVector(150.0, 0.0, 0.0), -FVector::ForwardVector);
	World.FindCombatant(100)->bGrounded = false; // 空中也允许发动 PairedCarry
	World.FindCombatant(200)->bGrounded = false;

	World.PressAction(100, 1, /*bHold=*/true);
	World.TickCount(4); // 3F Startup + 1F Active

	const FRollbackCombatantSnapshot* Leader = World.FindCombatant(100);
	const FRollbackCombatantSnapshot* Follower = World.FindCombatant(200);
	TestTrue(TEXT("PairedCarry 空中预测抓取成立进入 PairedActive"), Leader->State.Phase == ERollbackInteractionPhase::PairedActive);
	TestTrue(TEXT("跟随方同帧进入 PairedActive"), Follower->State.Phase == ERollbackInteractionPhase::PairedActive);
	TestTrue(TEXT("双端获得一致的确定性 SessionId"), Leader->State.ActiveSessionId != 0 && Leader->State.ActiveSessionId == Follower->State.ActiveSessionId);
	TestTrue(TEXT("主导方已同帧桥接激活 FPairedMovementSyncState"), Leader->PairedState.SessionId == Leader->State.ActiveSessionId && Leader->PairedState.Role == EPairedMovementRole::Leader);
	TestTrue(TEXT("跟随方已同帧桥接激活 FPairedMovementSyncState"), Follower->PairedState.SessionId == Follower->State.ActiveSessionId && Follower->PairedState.Role == EPairedMovementRole::Follower);

	// 模拟推进过程中已吸附至左墙，然后玩家松开按键（仅靠 HoldMask 归零，无任何 RPC）。
	World.FindCombatant(100)->PairedState.WallState = EPairedWallState::LeftWall;
	World.FindCombatant(100)->PairedState.WallNormal = FVector(0.0, 1.0, 0.0);
	World.FindCombatant(200)->PairedState.WallState = EPairedWallState::LeftWall;
	World.FindCombatant(200)->PairedState.WallNormal = FVector(0.0, 1.0, 0.0);

	World.ReleaseAction(100, 1);
	World.Tick();

	TestTrue(TEXT("贴墙态松键同帧晋升 PairedFinish"), World.FindCombatant(100)->State.Phase == ERollbackInteractionPhase::PairedFinish);
	TestTrue(TEXT("跟随方同帧晋升 PairedFinish"), World.FindCombatant(200)->State.Phase == ERollbackInteractionPhase::PairedFinish);
	TestTrue(TEXT("PairedMovementSyncState 同步晋升 WallFinish"), World.FindCombatant(100)->PairedState.IsInWallFinish());

	// 0.5s 贴墙终结约 30 帧后自动结束并记录完成事件。
	World.TickCount(32);
	TestTrue(TEXT("贴墙终结播完自动回归 Idle"), World.FindCombatant(100)->State.Phase == ERollbackInteractionPhase::Idle);
	TestTrue(TEXT("跟随方同步回归 Idle"), World.FindCombatant(200)->State.Phase == ERollbackInteractionPhase::Idle);
	TestEqual(TEXT("PairedMovementSyncState 会话已清空"), World.FindCombatant(100)->PairedState.SessionId, static_cast<uint64>(0));
	TestEqual(TEXT("PairedCarry 结束记录完成事件"), World.FindCombatant(100)->State.Completions.Num(), 1);
	TestEqual(TEXT("完成事件动作槽位为 1"), World.FindCombatant(100)->State.Completions[0].ActionSlot, static_cast<uint8>(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionSerializationTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.SerializationAndReconcile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionSerializationTest::RunTest(const FString& Parameters)
{
	// 1. FRollbackInteractionInputs 序列化与 Merge / 回绕测试。
	FRollbackInteractionInputs Input;
	Input.PressSequence = 0xffffffffu;
	Input.ActionSlot = 2;
	Input.HoldMask = 0b00000101;
	TArray<uint8> Bytes;
	FMemoryWriter InputWriter(Bytes);
	bool bSuccess = false;
	TestTrue(TEXT("输入 NetSerialize 写入成功"), Input.NetSerialize(InputWriter, nullptr, bSuccess) && bSuccess);

	FRollbackInteractionInputs RestoredInput;
	FMemoryReader InputReader(Bytes);
	TestTrue(TEXT("输入 NetSerialize 读取成功"), RestoredInput.NetSerialize(InputReader, nullptr, bSuccess) && bSuccess);
	TestFalse(TEXT("输入往返一致无需校正"), Input.ShouldReconcile(RestoredInput));
	TestTrue(TEXT("HoldMask 位查询正确"), RestoredInput.IsActionHeld(0) && !RestoredInput.IsActionHeld(1) && RestoredInput.IsActionHeld(2));

	FRollbackInteractionInputs NewerInput;
	NewerInput.PressSequence = 1;
	NewerInput.ActionSlot = 1;
	NewerInput.HoldMask = 0b00000010;
	RestoredInput.Merge(NewerInput);
	TestEqual(TEXT("Merge 跨 uint32 回绕取新序号"), RestoredInput.PressSequence, 1u);
	TestEqual(TEXT("Merge 同步新槽位"), RestoredInput.ActionSlot, static_cast<uint8>(1));
	TestEqual(TEXT("Merge 同步新按住掩码"), RestoredInput.HoldMask, static_cast<uint8>(0b00000010));

	// 2. FRollbackInteractionSyncState 序列化、上限裁剪与 ShouldReconcile 测试。
	FRollbackInteractionSyncState State;
	State.Phase = ERollbackInteractionPhase::PairedActive;
	State.Style = ERollbackInteractionStyle::PairedCarry;
	State.ActionSlot = 1;
	State.PhaseStartFrame = 120;
	State.GrabFrame = 120;
	State.bIsFollower = true;
	State.PartnerCombatantId = 77;
	State.ActiveSessionId = FRollbackInteractionSyncState::ComposeDeterministicSessionId(120, 77, 9);
	State.LastInputSequence = 12;
	State.AttackSequence = 9;
	State.Anchor = FVector(100.0, 200.0, 300.0);
	State.Forward = FVector(0.0, 1.0, 0.0);
	State.StartLocation = FVector(10.0, 20.0, 30.0);
	State.TargetLocation = FVector(40.0, 50.0, 60.0);
	State.TargetYaw = -45.0f;
	for (uint32 Seq = 1; Seq <= 40; ++Seq)
	{
		State.RecordCompletion(Seq, static_cast<int32>(Seq * 10), 77, 1);
	}
	TestEqual(TEXT("完成事件数组维持固定上限防网络包膨胀"), State.Completions.Num(), FRollbackInteractionSyncState::MaxStoredCompletions);
	TestEqual(TEXT("保留最新完成事件序号"), State.Completions.Last().Sequence, 40u);

	Bytes.Reset();
	FMemoryWriter StateWriter(Bytes);
	TestTrue(TEXT("状态 NetSerialize 写入成功"), State.NetSerialize(StateWriter, nullptr, bSuccess) && bSuccess);
	FRollbackInteractionSyncState RestoredState;
	FMemoryReader StateReader(Bytes);
	TestTrue(TEXT("状态 NetSerialize 读取成功"), RestoredState.NetSerialize(StateReader, nullptr, bSuccess) && bSuccess);
	TestFalse(TEXT("状态往返完全一致"), State.ShouldReconcile(RestoredState));

	RestoredState.PartnerCombatantId = 88;
	TestTrue(TEXT("搭档编号分叉触发校正"), State.ShouldReconcile(RestoredState));

	// Idle 态仅坐标噪声不应误触发回滚。
	FRollbackInteractionSyncState IdleA;
	FRollbackInteractionSyncState IdleB;
	IdleA.TargetLocation = FVector(10.0, 0.0, 0.0);
	IdleB.TargetLocation = FVector(999.0, 0.0, 0.0);
	TestFalse(TEXT("Idle 态忽略无关坐标字段不误触发回滚"), IdleA.ShouldReconcile(IdleB));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionSettlementTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.ComponentInputAndWatermarkSettlement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionSettlementTest::RunTest(const FString& Parameters)
{
	URollbackInteractionComponent* Comp = NewObject<URollbackInteractionComponent>();
	Comp->bAutoCommitConfirmedOnAuthority = false;

	// 输入序列与按住掩码验证。
	FMoverInputCmdContext InputCmd;
	Comp->WriteInteractionInput(InputCmd);
	const FRollbackInteractionInputs* InitialInput = InputCmd.InputCollection.FindDataByType<FRollbackInteractionInputs>();
	if (!TestNotNull(TEXT("写入默认输入结构成功"), InitialInput))
	{
		return false;
	}
	TestEqual(TEXT("初始序号为 0"), InitialInput->PressSequence, 0u);
	TestEqual(TEXT("初始按住掩码为 0"), InitialInput->HoldMask, static_cast<uint8>(0));

	Comp->RequestActionPress(1);
	Comp->WriteInteractionInput(InputCmd);
	const FRollbackInteractionInputs* PressedInput = InputCmd.InputCollection.FindDataByType<FRollbackInteractionInputs>();
	TestEqual(TEXT("按下推进序号"), PressedInput->PressSequence, 1u);
	TestEqual(TEXT("按下记录槽位"), PressedInput->ActionSlot, static_cast<uint8>(1));
	TestTrue(TEXT("按下置位 HoldMask"), PressedInput->IsActionHeld(1));

	Comp->RequestActionRelease(1);
	Comp->WriteInteractionInput(InputCmd);
	const FRollbackInteractionInputs* ReleasedInput = InputCmd.InputCollection.FindDataByType<FRollbackInteractionInputs>();
	TestEqual(TEXT("松开保持序号不倒退"), ReleasedInput->PressSequence, 1u);
	TestFalse(TEXT("松开清除 HoldMask"), ReleasedInput->IsActionHeld(1));

	// 水位确认与幂等去重测试。
	FMoverSyncState OutputSync;
	FRollbackInteractionSyncState& Sync = OutputSync.SyncStateCollection.FindOrAddMutableDataByType<FRollbackInteractionSyncState>();
	Sync.RecordCompletion(1, 50, 200, 0);
	Sync.RecordCompletion(2, 90, 300, 1);

	FMoverTimeStep TimeStep;
	TimeStep.ServerFrame = 100;
	TimeStep.StepMs = 16.6667f;
	Comp->ConsumeRollbackOutput(TimeStep, OutputSync);

	TestNull(TEXT("确认水位未达到事件帧不可提交"), Comp->FindPendingCompletion(1, 200, 49));
	TestNotNull(TEXT("确认水位达到事件帧可提交"), Comp->FindPendingCompletion(1, 200, 50));
	TestNull(TEXT("错误目标 ID 不可提交"), Comp->FindPendingCompletion(1, 300, 100));
	TestNull(TEXT("超过最新仿真帧的水位不可提交"), Comp->FindPendingCompletion(2, 300, 101));

	// 异步物理线程上下文安全：读写环形历史缓冲不得触发 GT Ensure。
	URollbackInteractionSimulation* Sim = NewObject<URollbackInteractionSimulation>();
	FRollbackCombatantSnapshot Snapshot;
	Snapshot.CombatantId = 42;
	Snapshot.CapturedServerFrame = 123;
	Snapshot.Location = FVector(10.0, 20.0, 30.0);
	{
		Chaos::FFrozenGameThreadContextScope FrozenGT;
		Chaos::FPhysicsThreadContextScope PTScope(true);
		Sim->RecordCombatantSnapshot(Snapshot);
		FRollbackCombatantSnapshot ReadBack;
		TestTrue(TEXT("物理线程安全读取环形历史快照"), Sim->TryReadCombatantSnapshot(123, ReadBack));
		TestEqual(TEXT("读取回的 CombatantId 一致"), ReadBack.CombatantId, 42u);
		TestEqual(TEXT("读取回的 Location 一致"), ReadBack.Location, Snapshot.Location);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionThrowTrajectoryTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.ThrowRootMotionTrajectory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionThrowTrajectoryTest::RunTest(const FString& Parameters)
{
	// 1. 验证轨迹采样（线性位置 + 跨 ±180° 最短弧 Yaw + 边界钳位）。
	TSharedRef<FRollbackInteractionTrajectory> Trajectory = MakeShared<FRollbackInteractionTrajectory>();
	Trajectory->SampleIntervalSeconds = 0.5f;
	Trajectory->DurationSeconds = 1.0f;
	Trajectory->LeaderSamples = {
		{ FVector(0.0, 0.0, 0.0), 0.0f },
		{ FVector(80.0, 20.0, 0.0), 90.0f },
		{ FVector(160.0, 0.0, 0.0), 170.0f }
	};
	Trajectory->FollowerSamples = {
		{ FVector(100.0, 0.0, 0.0), 180.0f },
		{ FVector(120.0, 0.0, 140.0), -170.0f },
		{ FVector(320.0, 0.0, 0.0), -160.0f }
	};

	FVector LeaderLoc = FVector::ZeroVector;
	float LeaderYaw = 0.0f;
	FVector FollowerLoc = FVector::ZeroVector;
	float FollowerYaw = 0.0f;
	TestTrue(TEXT("中点轨迹采样成功"), Trajectory->SampleAtTime(0.25f, LeaderLoc, LeaderYaw, FollowerLoc, FollowerYaw));
	TestTrue(TEXT("发起方位置线性插值正确"), LeaderLoc.Equals(FVector(40.0, 10.0, 0.0), 0.1));
	TestTrue(TEXT("发起方偏航插值正确"), FMath::IsNearlyEqual(LeaderYaw, 45.0f, 0.1f));
	TestTrue(TEXT("受投方空中抬升插值正确"), FollowerLoc.Equals(FVector(110.0, 0.0, 70.0), 0.1));
	TestTrue(TEXT("受投方跨 180 度最短弧偏航正确"), FMath::IsNearlyEqual(FMath::Abs(FMath::FindDeltaAngleDegrees(FollowerYaw, -175.0f)), 0.0f, 0.2f));

	// 2. 验证 StepWorld 在非零世界朝向（+Y，Yaw=90°）下沿轨迹驱动双方位移，并在 Recovery 停在终点而非弹回原点。
	FRollbackWorldHarness World;
	FRollbackCombatantSnapshot& Attacker = World.AddCombatant(1, FVector(10.0, 20.0, 0.0), FVector(0.0, 1.0, 0.0));
	FRollbackCombatantSnapshot& Victim = World.AddCombatant(2, FVector(10.0, 140.0, 0.0), FVector(0.0, -1.0, 0.0));
	Attacker.ActionRules[0].TechFrames = 6;
	Attacker.ActionRules[0].ExecuteFrames = 54; // 6 + 54 = 60F = 1.0s
	Attacker.ActionRules[0].RecoveryFrames = 12;
	Attacker.ActionRules[0].bUseSceneRootMotionTrajectory = true;
	Attacker.ActionRules[0].RootMotionTrajectory = Trajectory;
	Victim.ActionRules[0] = Attacker.ActionRules[0];

	World.PressAction(1, 0);
	World.TickCount(6); // 5F Startup + 1F Active -> GrabFrame
	TestTrue(TEXT("进入 Holding"), World.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Holding);

	// 步进至约 t = 0.5s（第 30 帧）检查空中抬升与发起方位移（锚点朝向 +Y，局部 +X 映射到世界 +Y，局部 +Y 映射到世界 -X）。
	World.TickCount(30);
	TestTrue(TEXT("进入 Throwing"), World.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Throwing);
	const FVector MidLeaderTarget = World.FindCombatant(1)->State.TargetLocation;
	const FVector MidFollowerTarget = World.FindCombatant(2)->State.TargetLocation;
	TestTrue(TEXT("发起方沿世界 +Y 前进约 80cm"), MidLeaderTarget.Y > 90.0 && MidLeaderTarget.Y < 110.0);
	TestTrue(TEXT("受投方在 t=0.5s 被抬升至约 Z=140cm"), MidFollowerTarget.Z > 120.0);

	// 步进至动画结束进入 Recovery，确认双方停留在轨迹终点而不是弹回 Anchor。
	World.TickCount(31);
	TestTrue(TEXT("投技结束进入 Recovery"), World.FindCombatant(1)->State.Phase == ERollbackInteractionPhase::Recovery);
	TestTrue(TEXT("发起方停在轨迹终点（+160cm 沿 +Y）"),
		World.FindCombatant(1)->State.TargetLocation.Equals(FVector(10.0, 180.0, 0.0), 5.0));
	TestTrue(TEXT("受投方停在轨迹终点（+320cm 沿 +Y）"),
		World.FindCombatant(2)->State.TargetLocation.Equals(FVector(10.0, 340.0, 0.0), 5.0));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRollbackInteractionUnilateralRollbackTest,
	"YanGame.ShinjukuShowdown.RollbackInteraction.UnilateralRollbackPairSync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRollbackInteractionUnilateralRollbackTest::RunTest(const FString& Parameters)
{
	// 场景 1：仅攻击方单边收到 Frame=8398 的权威配对回滚包，搭档仍停在 Frame=8397 的 Idle，镜像同步后 StepWorld 必须继续维持配对不误杀。
	FRollbackCombatantSnapshot LeaderSnap;
	LeaderSnap.CombatantId = 1;
	LeaderSnap.CapturedServerFrame = 8397;
	LeaderSnap.Location = FVector::ZeroVector;
	LeaderSnap.Forward = FVector::ForwardVector;
	LeaderSnap.bGrounded = true;
	LeaderSnap.bAvailable = true;
	LeaderSnap.ActionRules.Add(MakeDefaultThrowRule());
	LeaderSnap.State.Phase = ERollbackInteractionPhase::Holding;
	LeaderSnap.State.Style = ERollbackInteractionStyle::Throw;
	LeaderSnap.State.PhaseStartFrame = 8398;
	LeaderSnap.State.GrabFrame = 8398;
	LeaderSnap.State.bIsFollower = false;
	LeaderSnap.State.PartnerCombatantId = 2;
	LeaderSnap.State.ActiveSessionId = FRollbackInteractionSyncState::ComposeDeterministicSessionId(8398, 1, 64);
	LeaderSnap.State.AttackSequence = 64;
	LeaderSnap.State.LastInputSequence = 64;
	LeaderSnap.State.Anchor = FVector::ZeroVector;
	LeaderSnap.State.Forward = FVector::ForwardVector;
	LeaderSnap.State.StartLocation = FVector::ZeroVector;
	LeaderSnap.State.TargetLocation = FVector::ZeroVector;

	FRollbackCombatantSnapshot FollowerSnap;
	FollowerSnap.CombatantId = 2;
	FollowerSnap.CapturedServerFrame = 8397;
	FollowerSnap.Location = FVector(120.0, 0.0, 0.0);
	FollowerSnap.Forward = -FVector::ForwardVector;
	FollowerSnap.bGrounded = true;
	FollowerSnap.bAvailable = true;
	FollowerSnap.ActionRules.Add(MakeDefaultThrowRule());
	FollowerSnap.State.Phase = ERollbackInteractionPhase::Idle;
	FollowerSnap.State.LastInputSequence = 7;

	URollbackInteractionSimulation::MirrorPartnerSnapshotOnRollback(8397, nullptr, LeaderSnap, FollowerSnap);
	TestTrue(TEXT("单边回滚自动镜像搭档至 Holding"), FollowerSnap.State.Phase == ERollbackInteractionPhase::Holding);
	TestTrue(TEXT("搭档标记为 Follower 且保留自身输入序号"), FollowerSnap.State.bIsFollower && FollowerSnap.State.LastInputSequence == 7u);

	TArray<FRollbackCombatantSnapshot> PairSnaps = { LeaderSnap, FollowerSnap };
	TMap<uint32, FRollbackCombatantStepResult> StepOut;
	RollbackInteraction::StepWorld(8398, 16.6667f, PairSnaps, StepOut);
	TestTrue(TEXT("StepWorld 保持发起方 Holding 不误杀"), StepOut.FindChecked(1).NextState.Phase == ERollbackInteractionPhase::Holding);
	TestTrue(TEXT("StepWorld 保持受投方 Holding 不误杀"), StepOut.FindChecked(2).NextState.Phase == ERollbackInteractionPhase::Holding);

	// 场景 2：服务端否决客户端误预测（PrevSelf 为 Holding，RewoundSelf 为 Idle），搭档残留同会话应同步清回 Idle。
	const FRollbackInteractionSyncState PrevPredictedLeader = LeaderSnap.State;
	LeaderSnap.State.ResetInteraction();
	URollbackInteractionSimulation::MirrorPartnerSnapshotOnRollback(8397, &PrevPredictedLeader, LeaderSnap, FollowerSnap);
	TestTrue(TEXT("服务端否决误预测配对时同步清理搭档回 Idle"), FollowerSnap.State.Phase == ERollbackInteractionPhase::Idle);
	return true;
}

#endif
