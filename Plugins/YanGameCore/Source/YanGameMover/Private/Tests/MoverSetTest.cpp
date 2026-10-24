#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorComponent/ModularPawnComponent.h"
#include "ChaosMover/Character/Modes/ChaosFallingMode.h"
#include "ChaosMover/Character/Modes/ChaosWalkingMode.h"
#include "ChaosMover/Character/Settings/SharedChaosCharacterMovementSettings.h"
#include "ChaosMover/Character/Transitions/ChaosCharacterJumpCheck.h"
#include "DataAsset/Fragments/PawnDataFragment_MoverSets.h"
#include "DataAsset/ModularPawnData.h"
#include "DataAsset/MoverSet.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverModifier/YanMaxSpeedScaleModifier.h"
#include "YanMoverComponent.h"

namespace MoverSetTest
{
	UMoverSet* MakeSet()
	{
		UMoverSet* Set = NewObject<UMoverSet>();
		Set->MovementModes.Add(TEXT("Walking"), NewObject<UChaosWalkingMode>(Set));
		Set->MovementModes.Add(TEXT("Falling"), NewObject<UChaosFallingMode>(Set));
		Set->GlobalTransitions.Add(NewObject<UChaosCharacterJumpCheck>(Set));
		FMoverSetSharedSettings& Settings = Set->SharedSettings.AddDefaulted_GetRef();
		Settings.SettingsClass = USharedChaosCharacterMovementSettings::StaticClass();
		Settings.Settings = NewObject<USharedChaosCharacterMovementSettings>(Set);
		CastChecked<USharedChaosCharacterMovementSettings>(Settings.Settings)->MaxSpeed = 321.f;
		FYanMaxSpeedScaleModifier Modifier;
		Modifier.SpeedScale = 0.5f;
		Set->InitialModifiers.Add(FInstancedStruct::Make(Modifier));
		return Set;
	}

	UPawnDataFragment_MoverSets* MakeConfiguration()
	{
		UPawnDataFragment_MoverSets* Configuration = NewObject<UPawnDataFragment_MoverSets>();
		Configuration->MoverSets.Add(MakeSet());
		return Configuration;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetIsolationTest, "YanGame.Mover.Sets.Isolation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetIsolationTest::RunTest(const FString& Parameters)
{
	UPawnDataFragment_MoverSets* Configuration = MoverSetTest::MakeConfiguration();
	UYanMoverComponent* First = NewObject<UYanMoverComponent>();
	UYanMoverComponent* Second = NewObject<UYanMoverComponent>();
	if (!TestTrue(TEXT("首个角色安装配置"), First->InstallMoverSets(*Configuration))
		|| !TestTrue(TEXT("第二个角色安装相同资产"), Second->InstallMoverSets(*Configuration)))
	{
		return false;
	}
	UBaseMovementMode* FirstMode = First->MovementModes.FindChecked(TEXT("Falling"));
	UBaseMovementMode* SecondMode = Second->MovementModes.FindChecked(TEXT("Falling"));
	const UBaseMovementMode* TemplateMode = Configuration->MoverSets[0]->MovementModes.FindChecked(TEXT("Falling"));
	TestTrue(TEXT("角色之间及资产之间不共享 Mode"), FirstMode != SecondMode && FirstMode != TemplateMode);
	TestTrue(TEXT("内联 Transition 独立复制"), FirstMode->Transitions[0] != SecondMode->Transitions[0] && FirstMode->Transitions[0] != TemplateMode->Transitions[0]);
	TestTrue(TEXT("内联 Transition 属于角色自己的 Mode"), FirstMode->Transitions[0]->IsIn(FirstMode));
	TestTrue(TEXT("全局 Transition 独立复制"), First->Transitions[0] != Second->Transitions[0]);
	TestEqual(TEXT("集合覆盖同名模式并保留其他默认模式"), First->MovementModes.Num(), 3);
	TestTrue(TEXT("未覆盖的 Flying 继续保留"), First->MovementModes.Contains(TEXT("Flying")));
	auto* FirstSettings = First->FindSharedSettings_Mutable<USharedChaosCharacterMovementSettings>();
	auto* SecondSettings = Second->FindSharedSettings_Mutable<USharedChaosCharacterMovementSettings>();
	if (!TestNotNull(TEXT("安装共享设置"), FirstSettings) || !TestNotNull(TEXT("第二个角色共享设置"), SecondSettings))
	{
		return false;
	}
	TestEqual(TEXT("模板参数写入共享设置"), FirstSettings->MaxSpeed, 321.f);
	FirstSettings->MaxSpeed = 999.f;
	TestEqual(TEXT("修改角色设置不污染其他角色"), SecondSettings->MaxSpeed, 321.f);
	TestEqual(TEXT("修改角色设置不污染资产"), CastChecked<USharedChaosCharacterMovementSettings>(Configuration->MoverSets[0]->SharedSettings[0].Settings)->MaxSpeed, 321.f);
	TestTrue(TEXT("重复安装同一配置幂等"), First->InstallMoverSets(*Configuration));
	TestTrue(TEXT("重复安装保留 Mode 实例"), First->MovementModes.FindChecked(TEXT("Falling")) == FirstMode);
	TestTrue(TEXT("安装后可放行后端初始化"), First->PrepareMovementConfiguration());
	TestFalse(TEXT("拒绝运行中替换为其他配置"), First->InstallMoverSets(*MoverSetTest::MakeConfiguration()));

	FMoverInputCmdContext Input;
	FMoverSyncState FirstState;
	FMoverSyncState SecondState;
	FMoverAuxStateContext Aux;
	First->GetDefaultInputAndState(Input, FirstState, Aux);
	Second->GetDefaultInputAndState(Input, SecondState, Aux);
	auto FirstModifier = FirstState.MovementModifiers.GetQueuedModifiersIterator();
	auto SecondModifier = SecondState.MovementModifiers.GetQueuedModifiersIterator();
	if (!TestTrue(TEXT("出生状态包含 Modifier"), !!FirstModifier && !!SecondModifier))
	{
		return false;
	}
	TestTrue(TEXT("Modifier 随角色独立克隆"), FirstModifier->Get() != SecondModifier->Get());
	TestEqual(TEXT("Modifier 参数保留"), static_cast<const FYanMaxSpeedScaleModifier*>(FirstModifier->Get())->SpeedScale, 0.5f);
	(*FirstModifier)->DurationMs = 17.f;
	TestEqual(TEXT("Modifier 状态不共享"), (*SecondModifier)->DurationMs, -1.f);
	TestEqual(TEXT("Modifier 模板保持不变"), Configuration->MoverSets[0]->InitialModifiers[0].Get<FYanMaxSpeedScaleModifier>().DurationMs, -1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetValidationTest, "YanGame.Mover.Sets.Validation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetValidationTest::RunTest(const FString& Parameters)
{
	UPawnDataFragment_MoverSets* Configuration = MoverSetTest::MakeConfiguration();
	TArray<FText> Errors;
	TestTrue(TEXT("基础组合合法"), Configuration->ValidateConfiguration(Errors));
	UMoverSet* RepeatedSet = Configuration->MoverSets[0];
	Configuration->MoverSets.Add(RepeatedSet);
	TestFalse(TEXT("拒绝重复模式、设置与匹配 Modifier"), Configuration->ValidateConfiguration(Errors));
	TestTrue(TEXT("报告全部组合冲突"), Errors.Num() >= 4);
	Configuration->MoverSets.SetNum(1);
	Configuration->MoverSets.Add(nullptr);
	UYanMoverComponent* Mover = NewObject<UYanMoverComponent>();
	UBaseMovementMode* OriginalMode = Mover->MovementModes.FindChecked(TEXT("Falling"));
	AddExpectedError(TEXT("Mover sets must not contain null assets"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("空集合引用阻止安装"), Mover->InstallMoverSets(*Configuration));
	TestTrue(TEXT("非法配置不留下部分修改"), Mover->MovementModes.FindChecked(TEXT("Falling")) == OriginalMode);
	TestEqual(TEXT("非法配置保留全部默认模式"), Mover->MovementModes.Num(), 3);
	TestFalse(TEXT("错误配置不会退回默认后放行"), Mover->PrepareMovementConfiguration());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetPawnDataTest, "YanGame.Mover.Sets.PawnDataReadiness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetPawnDataTest::RunTest(const FString& Parameters)
{
	const UWorld::InitializationValues WorldInitialization = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &WorldInitialization);
	APawn* Pawn = World->SpawnActor<APawn>();
	UModularPawnComponent* PawnComponent = NewObject<UModularPawnComponent>(Pawn);
	Pawn->AddOwnedComponent(PawnComponent);
	UYanMoverComponent* Mover = NewObject<UYanMoverComponent>(Pawn);
	TestFalse(TEXT("PawnData 尚未到达时等待"), Mover->PrepareMovementConfiguration());
	UModularPawnData* PawnData = NewObject<UModularPawnData>();
	UPawnDataFragment_MoverSets* Configuration = MoverSetTest::MakeConfiguration();
	PawnData->Fragments.Add(Configuration);
	PawnComponent->SetPawnData(PawnData);
	TestNull(TEXT("未 Possess 的 Pawn"), Pawn->GetController());
	TestTrue(TEXT("PawnData 到达后无需等待 Controller"), Mover->PrepareMovementConfiguration());
	TestEqual(TEXT("通过现有 Fragment 安装并保留默认模式"), Mover->MovementModes.Num(), 3);
	World->DestroyWorld(false);
	TestTrue(TEXT("无 ModularPawn 的组件兼容默认配置"), NewObject<UYanMoverComponent>()->PrepareMovementConfiguration());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetInheritedDefaultsTest, "YanGame.Mover.Sets.InheritedDefaults", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetInheritedDefaultsTest::RunTest(const FString& Parameters)
{
	UPawnDataFragment_MoverSets* Configuration = MoverSetTest::MakeConfiguration();
	Configuration->MoverSets[0]->MovementModes.Reset();
	TArray<FText> Errors;
	TestTrue(TEXT("集合无需重复声明父类初始模式"), Configuration->ValidateConfiguration(Errors));
	UYanMoverComponent* Mover = NewObject<UYanMoverComponent>();
	UBaseMovementMode* DefaultFalling = Mover->MovementModes.FindChecked(TEXT("Falling"));
	UChaosCharacterJumpCheck* ExistingTransition = NewObject<UChaosCharacterJumpCheck>(Mover);
	Mover->Transitions.Add(ExistingTransition);
	if (!TestTrue(TEXT("仅设置和 Modifier 的集合可以安装"), Mover->InstallMoverSets(*Configuration)))
	{
		return false;
	}
	TestTrue(TEXT("父类 Falling 实例不被移除"), Mover->MovementModes.FindChecked(TEXT("Falling")) == DefaultFalling);
	TestEqual(TEXT("父类三个默认模式均保留"), Mover->MovementModes.Num(), 3);
	TestEqual(TEXT("默认沿用父类 Falling 初始模式"), Mover->StartingMovementMode, FName(TEXT("Falling")));
	TestEqual(TEXT("全局转换追加到已有配置"), Mover->Transitions.Num(), 2);
	TestTrue(TEXT("已有转换及其顺序保留"), Mover->Transitions[0] == ExistingTransition);
	const auto* Settings = Mover->FindSharedSettings<USharedChaosCharacterMovementSettings>();
	if (TestNotNull(TEXT("父类模式创建共享设置"), Settings))
	{
		TestEqual(TEXT("集合可调整父类模式的共享参数"), Settings->MaxSpeed, 321.f);
	}
	UYanMoverComponent* CustomStartingMover = NewObject<UYanMoverComponent>();
	CustomStartingMover->StartingMovementMode = TEXT("Flying");
	TestTrue(TEXT("组件自定义初始模式可以安装相同集合"), CustomStartingMover->InstallMoverSets(*Configuration));
	TestEqual(TEXT("集合未覆盖时保留组件初始模式"), CustomStartingMover->StartingMovementMode, FName(TEXT("Flying")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetModeTransitionsTest, "YanGame.Mover.Sets.ModeTransitions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetModeTransitionsTest::RunTest(const FString& Parameters)
{
	UPawnDataFragment_MoverSets* Configuration = NewObject<UPawnDataFragment_MoverSets>();
	UMoverSet* FirstSet = NewObject<UMoverSet>();
	FMoverSetModeTransitions& Entry = FirstSet->ModeTransitions.AddDefaulted_GetRef();
	Entry.ModeName = TEXT("Falling");
	Entry.Transitions.Add(NewObject<UChaosCharacterJumpCheck>(FirstSet, TEXT("FirstModeTransition")));
	FMoverSetModeTransitions& CustomEntry = FirstSet->ModeTransitions.AddDefaulted_GetRef();
	CustomEntry.ModeName = TEXT("CustomFalling");
	CustomEntry.Transitions.Add(NewObject<UChaosCharacterJumpCheck>(FirstSet));
	UMoverSet* SecondSet = NewObject<UMoverSet>();
	SecondSet->MovementModes.Add(TEXT("CustomFalling"), NewObject<UChaosFallingMode>(SecondSet));
	SecondSet->ModeTransitions = FirstSet->ModeTransitions;
	SecondSet->ModeTransitions[0].Transitions[0] = NewObject<UChaosCharacterJumpCheck>(SecondSet, TEXT("SecondModeTransition"));
	Configuration->MoverSets.Add(FirstSet);
	Configuration->MoverSets.Add(SecondSet);
	UYanMoverComponent* First = NewObject<UYanMoverComponent>();
	UYanMoverComponent* Second = NewObject<UYanMoverComponent>();
	UBaseMovementMode* Falling = First->MovementModes.FindChecked(TEXT("Falling"));
	const int32 ExistingCount = Falling->Transitions.Num();
	UBaseMovementModeTransition* ExistingTransition = Falling->Transitions[0];
	const int32 WalkingCount = First->MovementModes.FindChecked(TEXT("Walking"))->Transitions.Num();
	if (!TestTrue(TEXT("支持继承模式和后续集合的模式"), First->InstallMoverSets(*Configuration))
		|| !TestTrue(TEXT("另一角色安装同一配置"), Second->InstallMoverSets(*Configuration)))
	{
		return false;
	}
	TestEqual(TEXT("两个集合的转换均追加"), Falling->Transitions.Num(), ExistingCount + 2);
	TestTrue(TEXT("保留原有转换"), Falling->Transitions[0] == ExistingTransition);
	TestEqual(TEXT("不影响其他模式"), First->MovementModes.FindChecked(TEXT("Walking"))->Transitions.Num(), WalkingCount);
	TestTrue(TEXT("不加入全局列表"), First->Transitions.IsEmpty());
	UBaseMovementModeTransition* AddedTransition = Falling->Transitions[ExistingCount];
	TestTrue(TEXT("转换归目标模式所有"), AddedTransition->GetOuter() == Falling);
	TestTrue(TEXT("不共享资产模板"), AddedTransition != FirstSet->ModeTransitions[0].Transitions[0]);
	TestTrue(TEXT("不共享其他角色实例"), AddedTransition != Second->MovementModes.FindChecked(TEXT("Falling"))->Transitions[ExistingCount]);
	TestTrue(TEXT("跨集合追加顺序与配置一致"), AddedTransition->GetFName() == FirstSet->ModeTransitions[0].Transitions[0]->GetFName());
	TestEqual(TEXT("后一个集合的转换排在后面"), Falling->Transitions[ExistingCount + 1]->GetFName(), FName(TEXT("SecondModeTransition")));
	TestEqual(TEXT("后续集合提供的模式同样可追加"), First->MovementModes.FindChecked(TEXT("CustomFalling"))->Transitions.Num(), SecondSet->MovementModes.FindChecked(TEXT("CustomFalling"))->Transitions.Num() + 2);
	TestTrue(TEXT("重复安装相同配置"), First->InstallMoverSets(*Configuration));
	TestEqual(TEXT("重复安装不重复追加"), Falling->Transitions.Num(), ExistingCount + 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverSetModeTransitionsValidationTest, "YanGame.Mover.Sets.ModeTransitionsValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMoverSetModeTransitionsValidationTest::RunTest(const FString& Parameters)
{
	UPawnDataFragment_MoverSets* Configuration = MoverSetTest::MakeConfiguration();
	UMoverSet* Set = Configuration->MoverSets[0];
	FMoverSetModeTransitions& Entry = Set->ModeTransitions.AddDefaulted_GetRef();
	TArray<FText> Errors;
	TestTrue(TEXT("空目标名称允许作为未匹配配置跳过"), Configuration->ValidateConfiguration(Errors));
	Entry.ModeName = TEXT("MissingMode");
	Entry.Transitions.Add(nullptr);
	Errors.Reset();
	TestFalse(TEXT("转换模板不能为空"), Configuration->ValidateConfiguration(Errors));
	Entry.Transitions[0] = NewObject<UChaosCharacterJumpCheck>(Set);
	Errors.Reset();
	TestTrue(TEXT("资产允许引用外部模式"), Configuration->ValidateConfiguration(Errors));
	UYanMoverComponent* Mover = NewObject<UYanMoverComponent>();
	const int32 TemplateCount = Set->MovementModes.FindChecked(TEXT("Falling"))->Transitions.Num();
	FMoverSetModeTransitions& MatchingEntry = Set->ModeTransitions.AddDefaulted_GetRef();
	MatchingEntry.ModeName = TEXT("fAlLiNg");
	MatchingEntry.Transitions.Add(NewObject<UChaosCharacterJumpCheck>(Set));
	FMoverSetModeTransitions& EmptyEntry = Set->ModeTransitions.AddDefaulted_GetRef();
	EmptyEntry.Transitions.Add(NewObject<UChaosCharacterJumpCheck>(Set));
	if (!TestTrue(TEXT("未匹配目标不阻止其他配置安装"), Mover->InstallMoverSets(*Configuration)))
	{
		return false;
	}
	TestFalse(TEXT("不会自动创建未匹配的模式"), Mover->MovementModes.Contains(TEXT("MissingMode")));
	TestEqual(TEXT("仅匹配条目追加且 FName 不区分大小写"), Mover->MovementModes.FindChecked(TEXT("Falling"))->Transitions.Num(), TemplateCount + 1);
	TestEqual(TEXT("未匹配条目不会回退到全局列表"), Mover->Transitions.Num(), Set->GlobalTransitions.Num());
	return true;
}

#endif
