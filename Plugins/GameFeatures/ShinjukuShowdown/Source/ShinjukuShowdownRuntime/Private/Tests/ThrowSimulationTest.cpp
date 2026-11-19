#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Throw/ThrowSimulationTypes.h"
#include "Throw/ChaosThrowMode.h"
#include "Throw/ThrowComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	// 仅驱动纯规则；真实物理接触与 NetworkPhysics 历史恢复需要独立联机验证。
	struct FThrowTestPair
	{
		FThrowRules Rules;
		FThrowParticipantSnapshot Fighters[2];
		int32 Frame = 0;

		FThrowTestPair()
		{
			Fighters[0].FighterSlot = 0;
			Fighters[1].FighterSlot = 1;
			Fighters[0].bGrounded = true;
			Fighters[1].bGrounded = true;
			Fighters[1].Location = FVector(120.0, 0.0, 0.0);
			Fighters[1].Forward = -FVector::ForwardVector;
		}

		void Tick()
		{
			ThrowSimulation::StepPair(Rules, Frame++, Fighters[0], Fighters[1], Fighters[0].State, Fighters[1].State);
		}

		void Through(int32 LastFrame)
		{
			while (Frame <= LastFrame)
			{
				Tick();
			}
		}

		void Grab()
		{
			Fighters[0].Input.PressSequence = 1;
			Through(Rules.StartupFrames);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowPhasesTest, "YanGame.ShinjukuShowdown.Throw.Phases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowPhasesTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Pair;
	Pair.Fighters[0].Input.PressSequence = 1;
	Pair.Tick();
	TestTrue(TEXT("地面按键进入起手"), Pair.Fighters[0].State.Phase == EThrowPhase::Startup);
	Pair.Through(Pair.Rules.StartupFrames - 1);
	TestTrue(TEXT("起手最后一帧尚未命中"), Pair.Fighters[0].State.Phase == EThrowPhase::Startup);
	Pair.Tick();
	TestTrue(TEXT("有效帧抓住对手"), Pair.Fighters[0].State.Phase == EThrowPhase::Holding);
	TestTrue(TEXT("双方以同一抓取帧进入配对"), Pair.Fighters[0].State.GrabFrame == Pair.Fighters[1].State.GrabFrame);
	TestFalse(TEXT("攻击方身份"), Pair.Fighters[0].State.bVictim);
	TestTrue(TEXT("受害方身份"), Pair.Fighters[1].State.bVictim);
	const int32 GrabFrame = Pair.Fighters[0].State.GrabFrame;
	const int32 ThrowFrame = GrabFrame + Pair.Rules.TechFrames;
	const int32 CompletionFrame = ThrowFrame + Pair.Rules.ThrowFrames;
	Pair.Through(ThrowFrame - 1);
	TestTrue(TEXT("拆投窗口内仍是持有阶段"), Pair.Fighters[0].State.Phase == EThrowPhase::Holding);
	Pair.Tick();
	TestTrue(TEXT("窗口结束进入投出"), Pair.Fighters[0].State.Phase == EThrowPhase::Throwing);
	TestEqual(TEXT("投出起点为贴近位置"), Pair.Fighters[1].State.TargetLocation, FVector(Pair.Rules.HoldSeparation, 0.0, 0.0));
	Pair.Through(ThrowFrame + Pair.Rules.ThrowFrames / 2);
	TestEqual(TEXT("投出弧线中点高度"), Pair.Fighters[1].State.TargetLocation.Z, static_cast<double>(Pair.Rules.ThrowHeight));
	Pair.Through(CompletionFrame - 1);
	TestEqual(TEXT("投出完成前无结算序号"), Pair.Fighters[0].State.CompletedSequence, 0u);
	Pair.Tick();
	TestTrue(TEXT("投出结束进入恢复"), Pair.Fighters[0].State.Phase == EThrowPhase::Recovery);
	TestEqual(TEXT("投出终点"), Pair.Fighters[1].State.TargetLocation, FVector(Pair.Rules.ThrowDistance, 0.0, 0.0));
	TestEqual(TEXT("只有攻击方记录完成"), Pair.Fighters[0].State.CompletedSequence, 1u);
	TestEqual(TEXT("被投方不生成结算"), Pair.Fighters[1].State.CompletedSequence, 0u);
	TestEqual(TEXT("记录物理完成帧"), Pair.Fighters[0].State.CompletionFrame, CompletionFrame);
	Pair.Through(CompletionFrame + Pair.Rules.RecoveryFrames);
	TestTrue(TEXT("恢复结束解锁"), Pair.Fighters[0].State.Phase == EThrowPhase::Idle);
	Pair.Tick();
	TestTrue(TEXT("持续上传相同按键不重复起手"), Pair.Fighters[0].State.Phase == EThrowPhase::Idle);
	TestEqual(TEXT("解锁保留结算历史"), Pair.Fighters[0].State.CompletedSequence, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowReachTest, "YanGame.ShinjukuShowdown.Throw.Reach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowReachTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Far;
	Far.Fighters[1].Location.X = Far.Rules.Range + 1.0;
	Far.Grab();
	TestTrue(TEXT("超出距离保持有效阶段"), Far.Fighters[0].State.Phase == EThrowPhase::Active);
	Far.Through(Far.Rules.StartupFrames + Far.Rules.ActiveFrames);
	TestTrue(TEXT("有效帧耗尽抓空"), Far.Fighters[0].State.Phase == EThrowPhase::WhiffRecovery);
	Far.Through(Far.Rules.StartupFrames + Far.Rules.ActiveFrames + Far.Rules.WhiffRecoveryFrames);
	TestFalse(TEXT("抓空恢复后解除运动锁"), Far.Fighters[0].State.IsMovementLocked());

	FThrowTestPair Edge;
	Edge.Fighters[1].Location.X = Edge.Rules.Range;
	Edge.Grab();
	TestTrue(TEXT("距离等于上限可抓"), Edge.Fighters[0].State.Phase == EThrowPhase::Holding);
	FThrowTestPair Behind;
	Behind.Fighters[0].Forward = -FVector::ForwardVector;
	Behind.Grab();
	TestTrue(TEXT("背向目标不能抓"), Behind.Fighters[0].State.Phase == EThrowPhase::Active);
	FThrowTestPair High;
	High.Fighters[1].Location.Z = High.Rules.MaxHeightDifference + 1.0;
	High.Grab();
	TestTrue(TEXT("高度超限不能抓"), High.Fighters[0].State.Phase == EThrowPhase::Active);
	FThrowTestPair HeightEdge;
	HeightEdge.Fighters[1].Location.Z = HeightEdge.Rules.MaxHeightDifference;
	HeightEdge.Grab();
	TestTrue(TEXT("高度等于上限可抓"), HeightEdge.Fighters[0].State.Phase == EThrowPhase::Holding);
	FThrowTestPair AirVictim;
	AirVictim.Fighters[1].bGrounded = false;
	AirVictim.Grab();
	TestTrue(TEXT("普通投不能抓空中待机目标"), AirVictim.Fighters[0].State.Phase == EThrowPhase::Active);
	FThrowTestPair AirAttacker;
	AirAttacker.Fighters[0].bGrounded = false;
	AirAttacker.Grab();
	TestTrue(TEXT("空中不能发起普通投"), AirAttacker.Fighters[0].State.Phase == EThrowPhase::Idle);
	TestEqual(TEXT("无效按键仍被消费"), AirAttacker.Fighters[0].State.LastInputSequence, 1u);
	AirAttacker.Fighters[0].bGrounded = true;
	AirAttacker.Tick();
	TestTrue(TEXT("落地不会复用已消费按键"), AirAttacker.Fighters[0].State.Phase == EThrowPhase::Idle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowTechTest, "YanGame.ShinjukuShowdown.Throw.TechWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowTechTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Simultaneous;
	Simultaneous.Fighters[1].Input.PressSequence = 1;
	Simultaneous.Grab();
	TestTrue(TEXT("同时有效投进入拆投恢复"), Simultaneous.Fighters[0].State.Phase == EThrowPhase::TechRecovery);
	TestTrue(TEXT("拆投双方同时恢复"), Simultaneous.Fighters[1].State.Phase == EThrowPhase::TechRecovery);
	Simultaneous.Through(Simultaneous.Rules.StartupFrames + Simultaneous.Rules.TechRecoveryFrames);
	TestFalse(TEXT("拆投恢复按配置结束"), Simultaneous.Fighters[1].State.IsMovementLocked());

	FThrowTestPair OnHit;
	OnHit.Fighters[0].Input.PressSequence = 1;
	OnHit.Through(OnHit.Rules.StartupFrames - 1);
	OnHit.Fighters[1].Input.PressSequence = 1;
	OnHit.Tick();
	TestTrue(TEXT("命中帧按投可拆"), OnHit.Fighters[0].State.Phase == EThrowPhase::TechRecovery);
	TestEqual(TEXT("命中帧拆投保持原有朝向"), OnHit.Fighters[1].State.TargetYaw,
		static_cast<float>(OnHit.Fighters[1].Forward.Rotation().Yaw));

	FThrowTestPair Protected;
	Protected.Fighters[1].State.Phase = EThrowPhase::TechRecovery;
	Protected.Fighters[1].State.PhaseStartFrame = 0;
	Protected.Grab();
	TestTrue(TEXT("拆投恢复期间不能被再次抓取"), Protected.Fighters[0].State.Phase == EThrowPhase::Active);

	FThrowTestPair LastValid;
	LastValid.Grab();
	const int32 End = LastValid.Fighters[0].State.GrabFrame + LastValid.Rules.TechFrames;
	LastValid.Through(End - 2);
	LastValid.Fighters[1].Input.PressSequence = 1;
	LastValid.Tick();
	TestTrue(TEXT("拆投窗口最后有效帧可拆"), LastValid.Fighters[1].State.Phase == EThrowPhase::TechRecovery);
	LastValid.Through(End + LastValid.Rules.ThrowFrames);
	TestEqual(TEXT("拆投不会生成完成事件"), LastValid.Fighters[0].State.CompletedSequence, 0u);

	FThrowTestPair Expired;
	Expired.Grab();
	Expired.Through(End - 1);
	Expired.Fighters[1].Input.PressSequence = 1;
	Expired.Tick();
	TestTrue(TEXT("窗口上界不包含在拆投范围"), Expired.Fighters[1].State.Phase == EThrowPhase::Throwing);
	TestEqual(TEXT("过期拆投按键已消费"), Expired.Fighters[1].State.LastInputSequence, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowReplayTest, "YanGame.ShinjukuShowdown.Throw.LateTechReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowReplayTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Predicted;
	Predicted.Grab();
	const FThrowTestPair Checkpoint = Predicted;
	const int32 TechFrame = Checkpoint.Frame + 2;
	const int32 LastFrame = Checkpoint.Fighters[0].State.GrabFrame + Checkpoint.Rules.TechFrames + Checkpoint.Rules.ThrowFrames;
	Predicted.Through(LastFrame);
	TestEqual(TEXT("错误预测确实已产生完成序号"), Predicted.Fighters[0].State.CompletedSequence, 1u);

	FThrowTestPair Truth;
	Truth.Fighters[0].Input.PressSequence = 1;
	Truth.Through(TechFrame - 1);
	Truth.Fighters[1].Input.PressSequence = 1;
	Truth.Through(LastFrame);

	Predicted = Checkpoint;
	Predicted.Through(TechFrame - 1);
	Predicted.Fighters[1].Input.PressSequence = 1;
	Predicted.Through(LastFrame);
	TestEqual(TEXT("恢复历史后撤销预测完成序号"), Predicted.Fighters[0].State.CompletedSequence, 0u);
	TestFalse(TEXT("攻击方迟到输入重演等价于真实输入"), Predicted.Fighters[0].State.ShouldReconcile(Truth.Fighters[0].State));
	TestFalse(TEXT("被投方迟到输入重演等价于真实输入"), Predicted.Fighters[1].State.ShouldReconcile(Truth.Fighters[1].State));

	FThrowTestPair Active;
	Active.Fighters[0].Input.PressSequence = 1;
	Active.Through(Active.Rules.StartupFrames - 1);
	FThrowSyncState Hit[2];
	FThrowSyncState SwappedHit[2];
	ThrowSimulation::StepPair(Active.Rules, Active.Frame, Active.Fighters[0], Active.Fighters[1], Hit[0], Hit[1]);
	ThrowSimulation::StepPair(Active.Rules, Active.Frame, Active.Fighters[1], Active.Fighters[0], SwappedHit[1], SwappedHit[0]);
	TestTrue(TEXT("交换顺序测试实际经过抓取裁决"), Hit[0].Phase == EThrowPhase::Holding);
	TestFalse(TEXT("抓取裁决不依赖攻击方遍历顺序"), Hit[0].ShouldReconcile(SwappedHit[0]));
	TestFalse(TEXT("抓取裁决不依赖被投方遍历顺序"), Hit[1].ShouldReconcile(SwappedHit[1]));

	FThrowSyncState Forward[2];
	FThrowSyncState Reversed[2];
	ThrowSimulation::StepPair(Checkpoint.Rules, Checkpoint.Frame, Checkpoint.Fighters[0], Checkpoint.Fighters[1], Forward[0], Forward[1]);
	ThrowSimulation::StepPair(Checkpoint.Rules, Checkpoint.Frame, Checkpoint.Fighters[1], Checkpoint.Fighters[0], Reversed[1], Reversed[0]);
	TestFalse(TEXT("交换调用参数不改变攻击方结果"), Forward[0].ShouldReconcile(Reversed[0]));
	TestFalse(TEXT("交换调用参数不改变被投方结果"), Forward[1].ShouldReconcile(Reversed[1]));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowHistoryTest, "YanGame.ShinjukuShowdown.Throw.HistorySerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowHistoryTest::RunTest(const FString& Parameters)
{
	FThrowSyncState Original;
	Original.Phase = EThrowPhase::Throwing;
	Original.PhaseStartFrame = 17;
	Original.GrabFrame = 8;
	Original.bVictim = true;
	Original.LastInputSequence = 91;
	Original.AttackSequence = 45;
	Original.CompletedSequence = 37;
	Original.CompletionFrame = 2;
	Original.Anchor = FVector(11.0, 22.0, 33.0);
	Original.Forward = FVector(0.0, 1.0, 0.0);
	Original.StartLocation = FVector(44.0, 55.0, 66.0);
	Original.TargetLocation = FVector(77.0, 88.0, 99.0);
	Original.TargetYaw = -90.0f;
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	bool bSuccess = false;
	TestTrue(TEXT("状态序列化成功"), Original.NetSerialize(Writer, nullptr, bSuccess) && bSuccess);
	FThrowSyncState Restored;
	FMemoryReader Reader(Bytes);
	TestTrue(TEXT("状态反序列化成功"), Restored.NetSerialize(Reader, nullptr, bSuccess) && bSuccess);
	TestFalse(TEXT("所有状态字段往返一致"), Original.ShouldReconcile(Restored));
	TUniquePtr<FMoverDataStructBase> Clone(Original.Clone());
	TestFalse(TEXT("Clone 保留完整历史"), Original.ShouldReconcile(*Clone));
	TestEqual(TEXT("Clone 类型信息"), Clone->GetScriptStruct(), FThrowSyncState::StaticStruct());
	Restored.TargetYaw += 1.0f;
	TestTrue(TEXT("朝向偏差触发校正"), Original.ShouldReconcile(Restored));
	Restored = Original;
	Restored.CompletedSequence++;
	TestTrue(TEXT("完成事件偏差触发校正"), Original.ShouldReconcile(Restored));
	FThrowSyncState Interpolated;
	const FThrowSyncState Before;
	Interpolated.Interpolate(Before, Original, 0.99f);
	TestFalse(TEXT("离散插值不会提前进入未来投出"), Interpolated.ShouldReconcile(Before));
	Interpolated.Interpolate(Before, Original, 1.0f);
	TestFalse(TEXT("离散插值在端点消费目标状态"), Interpolated.ShouldReconcile(Original));
	Original.ResetInteraction();
	TestFalse(TEXT("重置解除运动锁"), Original.IsMovementLocked());
	TestEqual(TEXT("重置保留输入消费历史"), Original.LastInputSequence, 91u);
	TestEqual(TEXT("重置保留完成历史"), Original.CompletedSequence, 37u);
	TestEqual(TEXT("重置保留完成帧"), Original.CompletionFrame, 2);

	FThrowInputs Input;
	Input.PressSequence = 0xffffffffu;
	Bytes.Reset();
	FMemoryWriter InputWriter(Bytes);
	Input.NetSerialize(InputWriter, nullptr, bSuccess);
	FThrowInputs InputCopy;
	FMemoryReader InputReader(Bytes);
	InputCopy.NetSerialize(InputReader, nullptr, bSuccess);
	TestTrue(TEXT("输入序列化无损"), bSuccess && !Input.ShouldReconcile(InputCopy));
	TestTrue(TEXT("非零序号可跨 uint32 回绕"), ThrowSimulation::IsNewerSequence(1, 0xffffffffu));
	TestFalse(TEXT("零序号不是新输入"), ThrowSimulation::IsNewerSequence(0, 0xffffffffu));
	TestFalse(TEXT("旧序号不能覆盖回绕后的输入"), ThrowSimulation::IsNewerSequence(0xffffffffu, 1));
	FThrowInputs Wrapped;
	Wrapped.PressSequence = 1;
	Input.Merge(Wrapped);
	TestEqual(TEXT("合并保留回绕后的最新操作"), Input.PressSequence, 1u);
	Input.Merge(InputCopy);
	TestEqual(TEXT("合并旧输入不倒退"), Input.PressSequence, 1u);
	FThrowInputs Empty;
	Input.Interpolate(Empty, Wrapped, 0.5f);
	TestEqual(TEXT("输入插值不提前按键"), Input.PressSequence, 0u);
	Input.Interpolate(Empty, Wrapped, 1.0f);
	TestEqual(TEXT("输入端点读取新按键"), Input.PressSequence, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowInvalidPairTest, "YanGame.ShinjukuShowdown.Throw.InvalidPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowInvalidPairTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Missing;
	Missing.Grab();
	Missing.Fighters[1].bAvailable = false;
	Missing.Fighters[0].Input.PressSequence = 2;
	Missing.Tick();
	TestFalse(TEXT("对手离开解除攻击方"), Missing.Fighters[0].State.IsMovementLocked());
	TestFalse(TEXT("对手离开解除被投方"), Missing.Fighters[1].State.IsMovementLocked());
	TestEqual(TEXT("缺少对手仍消费按键"), Missing.Fighters[0].State.LastInputSequence, 2u);

	FThrowTestPair Mismatched;
	Mismatched.Grab();
	Mismatched.Fighters[1].State.GrabFrame++;
	Mismatched.Tick();
	TestFalse(TEXT("抓取帧不一致不永久锁住攻击方"), Mismatched.Fighters[0].State.IsMovementLocked());
	TestFalse(TEXT("抓取帧不一致不永久锁住被投方"), Mismatched.Fighters[1].State.IsMovementLocked());

	FThrowTestPair InvalidRules;
	InvalidRules.Rules.TechFrames = 0;
	TestFalse(TEXT("禁止零长拆投窗口"), InvalidRules.Rules.IsValid());
	InvalidRules.Grab();
	TestFalse(TEXT("无效配置不开始投技"), InvalidRules.Fighters[0].State.IsMovementLocked());
	FThrowTestPair InvalidPhase;
	InvalidPhase.Fighters[0].State.Phase = static_cast<EThrowPhase>(255);
	InvalidPhase.Tick();
	TestTrue(TEXT("非法阶段安全恢复待机"), InvalidPhase.Fighters[0].State.Phase == EThrowPhase::Idle);

	FThrowTestPair FuturePhase;
	FuturePhase.Fighters[0].State.Phase = EThrowPhase::Startup;
	FuturePhase.Fighters[0].State.PhaseStartFrame = 10;
	FuturePhase.Tick();
	TestFalse(TEXT("未来阶段不能参与当前帧裁决"), FuturePhase.Fighters[0].State.IsMovementLocked());

	FThrowSyncState InvalidSerialized;
	InvalidSerialized.Phase = static_cast<EThrowPhase>(255);
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	bool bSuccess = true;
	InvalidSerialized.NetSerialize(Writer, nullptr, bSuccess);
	TestFalse(TEXT("非法阶段序列化报告错误"), bSuccess);
	FMemoryReader Reader(Bytes);
	FThrowSyncState Restored;
	TestFalse(TEXT("非法阶段反序列化失败"), Restored.NetSerialize(Reader, nullptr, bSuccess));
	TestFalse(TEXT("非法阶段不会报告网络解码成功"), bSuccess);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowMotionTest, "YanGame.ShinjukuShowdown.Throw.MotionGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowMotionTest::RunTest(const FString& Parameters)
{
	UChaosThrowMode* Mode = NewObject<UChaosThrowMode>();
	FMoverTickStartData Start;
	FMoverDefaultSyncState& DefaultState = Start.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	DefaultState.SetTransforms_WorldSpace(FVector::ZeroVector, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
	FThrowSyncState& Throw = Start.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FThrowSyncState>();
	Throw.Phase = EThrowPhase::Throwing;
	Throw.TargetLocation = FVector(10.0, 0.0, 0.0);
	Throw.TargetYaw = 90.0f;
	FMoverTimeStep Time;
	Time.StepMs = 100.0f;
	const FMoverSimContext Context;
	FProposedMove Move;
	Mode->GenerateMove_Implementation(Context, Start, Time, Move);
	TestTrue(TEXT("目标位移转换为本步速度"), Move.LinearVelocity.Equals(FVector(100.0, 0.0, 0.0), 0.001));
	TestTrue(TEXT("朝向转换为本步角速度"), Move.AngularVelocityDegrees.Equals(FVector(0.0, 0.0, 900.0), 0.001));
	const FProposedMove OriginalMove = Move;
	FProposedMove ReplayedMove;
	Mode->GenerateMove_Implementation(Context, Start, Time, ReplayedMove);
	TestEqual(TEXT("恢复相同状态重演得到相同线速度"), ReplayedMove.LinearVelocity, OriginalMove.LinearVelocity);
	TestEqual(TEXT("恢复相同状态重演得到相同角速度"), ReplayedMove.AngularVelocityDegrees, OriginalMove.AngularVelocityDegrees);

	Throw.TargetLocation = FVector(10000.0, 0.0, 0.0);
	Mode->GenerateMove_Implementation(Context, Start, Time, Move);
	TestTrue(TEXT("网络纠正速度受限"), FMath::IsNearlyEqual(Move.LinearVelocity.Size(), static_cast<double>(Mode->MaxCorrectionSpeed), 0.001));
	Time.StepMs = 0.0f;
	Mode->GenerateMove_Implementation(Context, Start, Time, Move);
	TestTrue(TEXT("零时长不产生速度"), Move.LinearVelocity.IsZero() && Move.AngularVelocityDegrees.IsZero());
	Time.StepMs = 100.0f;
	Throw.ResetInteraction();
	Mode->GenerateMove_Implementation(Context, Start, Time, Move);
	TestTrue(TEXT("解除投技后不产生控制速度"), Move.LinearVelocity.IsZero() && Move.AngularVelocityDegrees.IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowComponentInputTest, "YanGame.ShinjukuShowdown.Throw.ComponentInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowComponentInputTest::RunTest(const FString& Parameters)
{
	UThrowComponent* Throw = NewObject<UThrowComponent>();
	FMoverInputCmdContext Input;
	Throw->WriteThrowInput(Input);
	const FThrowInputs* Payload = Input.InputCollection.FindDataByType<FThrowInputs>();
	if (!TestNotNull(TEXT("独立组件可在没有 Mover 时写入输入"), Payload))
	{
		return false;
	}
	TestEqual(TEXT("未按键时序号为 0"), Payload->PressSequence, 0u);
	Throw->RequestThrowPress();
	Throw->WriteThrowInput(Input);
	TestEqual(TEXT("按键推进序号"), Input.InputCollection.FindDataByType<FThrowInputs>()->PressSequence, 1u);
	FMoverInputCmdContext NextInput;
	Throw->WriteThrowInput(NextInput);
	TestEqual(TEXT("下一帧继续提交最近序号"), NextInput.InputCollection.FindOrAddMutableDataByType<FThrowInputs>().PressSequence, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThrowSettlementTest, "YanGame.ShinjukuShowdown.Throw.DeferredSettlement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThrowSettlementTest::RunTest(const FString& Parameters)
{
	FThrowTestPair Pair;
	Pair.Grab();
	const int32 FirstCompletionFrame = Pair.Fighters[0].State.GrabFrame + Pair.Rules.TechFrames + Pair.Rules.ThrowFrames;
	Pair.Through(FirstCompletionFrame + Pair.Rules.RecoveryFrames);
	Pair.Fighters[0].Input.PressSequence = 2;
	const int32 SecondStartFrame = Pair.Frame;
	Pair.Through(SecondStartFrame + Pair.Rules.StartupFrames);
	const FThrowTestPair BeforeSecondTech = Pair;
	const int32 SecondCompletionFrame = Pair.Fighters[0].State.GrabFrame + Pair.Rules.TechFrames + Pair.Rules.ThrowFrames;
	Pair.Through(SecondCompletionFrame);
	const FThrowSyncState CompletedState = Pair.Fighters[0].State;
	if (!TestEqual(TEXT("连续完成两次投技保留两个事件"), CompletedState.Completions.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("A 的序号不被 B 覆盖"), CompletedState.Completions[0].Sequence, 1u);
	TestEqual(TEXT("A 的完成帧不被 B 覆盖"), CompletedState.Completions[0].Frame, FirstCompletionFrame);
	TestEqual(TEXT("事件保存固定配对目标"), CompletedState.Completions[0].TargetSlot, 1);
	TestEqual(TEXT("B 独立记录序号"), CompletedState.Completions[1].Sequence, 2u);
	TestEqual(TEXT("B 独立记录完成帧"), CompletedState.Completions[1].Frame, SecondCompletionFrame);

	// 直接检查 CommitConfirmedThrow 使用的事件选择条件；不执行 GE 或启动物理世界。
	UThrowComponent* Mover = NewObject<UThrowComponent>();
	FMoverTimeStep Time;
	Time.ServerFrame = SecondCompletionFrame;
	FMoverSyncState Output;
	Output.SyncStateCollection.FindOrAddMutableDataByType<FThrowSyncState>() = CompletedState;
	Mover->ConsumeThrowOutput(Time, Output, nullptr);
	TestNotNull(TEXT("B 完成后仍可确认较早的 A"), Mover->FindPendingCompletion(1, 1, FirstCompletionFrame));
	TestNull(TEXT("确认水位未达到 B 时不提交 B"), Mover->FindPendingCompletion(2, 1, FirstCompletionFrame));
	TestNull(TEXT("确认帧必须包含事件所在帧"), Mover->FindPendingCompletion(1, 1, FirstCompletionFrame - 1));
	TestNull(TEXT("错误目标不能提交事件"), Mover->FindPendingCompletion(1, 0, SecondCompletionFrame));
	TestNull(TEXT("未来确认水位不能提交事件"), Mover->FindPendingCompletion(1, 1, SecondCompletionFrame + 1));
	TestNull(TEXT("不存在的序号不能提交"), Mover->FindPendingCompletion(3, 1, SecondCompletionFrame));
	TestNotNull(TEXT("允许先确认 B"), Mover->FindPendingCompletion(2, 1, SecondCompletionFrame));
	Mover->CommittedSequences.Add(2);
	TestNull(TEXT("B 不会重复提交"), Mover->FindPendingCompletion(2, 1, SecondCompletionFrame));
	TestNotNull(TEXT("先确认 B 不会拒绝 A"), Mover->FindPendingCompletion(1, 1, SecondCompletionFrame));
	Mover->CommittedSequences.Add(1);
	Mover->ConsumeThrowOutput(Time, Output, nullptr);
	TestNull(TEXT("重复消费同步输出不会再次提交 A"), Mover->FindPendingCompletion(1, 1, SecondCompletionFrame));

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	FThrowSyncState Serialized = CompletedState;
	bool bSuccess = false;
	Serialized.NetSerialize(Writer, nullptr, bSuccess);
	TestTrue(TEXT("完成事件列表写入成功"), bSuccess);
	FMemoryReader Reader(Bytes);
	FThrowSyncState Restored;
	Restored.NetSerialize(Reader, nullptr, bSuccess);
	TestTrue(TEXT("完成事件列表往返一致"), bSuccess && !Restored.ShouldReconcile(CompletedState));
	TUniquePtr<FMoverDataStructBase> Clone(CompletedState.Clone());
	TestFalse(TEXT("Clone 保留多次完成事件"), CompletedState.ShouldReconcile(*Clone));
	Restored = CompletedState;
	Restored.Completions[0].Frame++;
	TestTrue(TEXT("旧事件变化同样触发校正"), Restored.ShouldReconcile(CompletedState));
	Restored = CompletedState;
	Restored.Completions[0].TargetSlot = 0;
	TestTrue(TEXT("目标变化触发校正"), Restored.ShouldReconcile(CompletedState));
	Restored = CompletedState;
	Restored.ResetInteraction();
	TestTrue(TEXT("动作结束保留所有完成事件"), Restored.Completions == CompletedState.Completions);

	// 从 B 的拆投窗口恢复；A 已发生，迟到拆投只撤销 B。
	FThrowTestPair Corrected = BeforeSecondTech;
	Corrected.Fighters[1].Input.PressSequence = 1;
	Corrected.Through(SecondCompletionFrame);
	TestEqual(TEXT("迟到拆投撤销 B，保留 A"), Corrected.Fighters[0].State.Completions.Num(), 1);
	UThrowComponent* CorrectedMover = NewObject<UThrowComponent>();
	CorrectedMover->ConsumeThrowOutput(Time, Output, nullptr);
	TestNotNull(TEXT("纠正前存在预测 B"), CorrectedMover->FindPendingCompletion(2, 1, SecondCompletionFrame));
	Output.SyncStateCollection.FindOrAddMutableDataByType<FThrowSyncState>() = Corrected.Fighters[0].State;
	CorrectedMover->ConsumeThrowOutput(Time, Output, nullptr);
	TestNull(TEXT("纠正后不能提交被撤销的 B"), CorrectedMover->FindPendingCompletion(2, 1, SecondCompletionFrame));
	TestNotNull(TEXT("纠正后仍能提交 A"), CorrectedMover->FindPendingCompletion(1, 1, SecondCompletionFrame));
	FThrowTestPair Replayed = BeforeSecondTech;
	Replayed.Through(SecondCompletionFrame);
	TestFalse(TEXT("相同历史重演重建事件且不重复追加"), Replayed.Fighters[0].State.ShouldReconcile(CompletedState));
	return true;
}

#endif
