---
name: ue-input-system
description: >-
  [Code] 在具有增强输入功能的虚幻 C++ 中连接玩家输入时使用 - 输入操作、映射上下文、触发器、修改器、绑定处理程序和运行时键重新绑定。当用户提及
  'Enhanced
  Input'、'UInputAction'、'UInputMappingContext'、'AddMappingContext'、'BindAction'、'SetupPlayerInputComponent'、'ETriggerEvent'、'input
  trigger' 时也可使用， 'input modifier'、'SwizzleAxis'、'dead
  zone'、'WASD'、'gamepad'、'key rebinding'、'UEnhancedInputUserSettings' 或 'input
  mapping priority'。 UI 输入模式和CommonUI
  路由请参见ue-ui-umg-slate；对于PlayerController/Pawn拥有，请参阅ue-gameplay-framework。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-input-system"></a>
# UE 输入系统

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

增强输入是引擎唯一支持的输入路径。它位于`EnhancedInput`插件中（`Engine/Plugins/EnhancedInput`，在5.8中默认启用）；将 `"EnhancedInput"` 添加到 `Build.cs` 中的 `PublicDependencyModuleNames`，如果您直接触摸 `FKey`/`EKeys`，则添加 `"InputCore"`；如果您使用输入模式过滤或用户设置失败原因容器，则添加 `"GameplayTags"`。运行时片段为`UEnhancedPlayerInput`、`UEnhancedInputComponent`、`UEnhancedInputLocalPlayerSubsystem`，数据资产`UInputAction` / `UInputMappingContext`，以及用于玩家重新绑定的`UEnhancedInputUserSettings`。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 插件、模块、ini 设置 | [设置](#setup) |
| [DataAsset] 创建操作和映射上下文 | [输入资产](#input-assets) |
| [Code] 在 C++ 中绑定处理程序 | [C++ 中的绑定操作](#binding-actions-in-c) |
| 绑定哪个事件（`Started` vs `Triggered` vs `Completed`）| [触发事件](#trigger-events) |
| 按住、敲击、双击、脉冲、和弦 | [内置触发器](#built-in-triggers) |
| 死区、灵敏度、WASD→2D、反转 Y | [内置修饰符](#built-in-modifiers) |
| 添加/删除上下文、优先级、分屏 | [映射上下文和优先级](#mapping-contexts-and-priority) |
| 按游戏状态启用/禁用上下文 | [输入模式过滤](#input-mode-filtering) |
| 播放器按键重新绑定、设置屏幕、保存 | [运行时按键重绑定](#runtime-key-rebinding) |
| 没有 PlayerController 的Actor的输入 | [没有 PlayerController 时的输入](#input-without-a-playercontroller) |
| [DataAsset] 每个平台的映射上下文交换 | [每个平台的输入数据](#per-platform-input-data) |
| [Code] 编写新的触发器或修改器 | [自定义触发器](#custom-triggers)、[自定义修饰符](#custom-modifiers) |
| 菜单、光标、CommonUI | [UI 输入模式](#ui-input-mode) |
| 调试覆盖 | [调试](#debugging) |

完整的每类参数表位于[references/input-action-reference.md](references/input-action-reference.md)。

<a id="setup"></a>
## 设置

```csharp
// Build.cs
PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput" });
```

`DefaultInput.ini` — 将引擎的默认类指向增强输入：
```ini
[/Script/Engine.InputSettings]
DefaultPlayerInputClass=/Script/EnhancedInput.EnhancedPlayerInput
DefaultInputComponentClass=/Script/EnhancedInput.EnhancedInputComponent
```

增强输入项目设置位于`UEnhancedInputDeveloperSettings`（项目设置→引擎→增强输入），写入`[/Script/EnhancedInput.EnhancedInputDeveloperSettings]`下的`DefaultInput.ini`。更改 C++ 行为的键：`bEnableUserSettings`、`UserSettingsClass`、`DefaultPlayerMappableKeyProfileClass`、`InputSettingsSaveSlotName`、`bEnableWorldSubsystem`、`DefaultWorldInputClass`、`bEnableInputModeFiltering`、`DefaultMappingContextInputModeQuery`、 `DefaultInputMode`、`bEnableDefaultMappingContexts`、`bSendTriggeredEventsWhenInputIsFlushed`。

<a id="input-assets"></a>
## [DataAsset] 输入资源

[DataAsset] `UInputAction : UDataAsset` — 每个逻辑玩家动作一个。改变 C++ 行为的属性：

| 物业 |默认 |意义|
|---|---|---|
| [DataAsset] `ValueType` | `EInputActionValueType::Boolean` | `Boolean`、`Axis1D`（浮点数）、`Axis2D`（`FVector2D`）、`Axis3D`（`FVector`）|
| [DataAsset] `AccumulationBehavior` | `TakeHighestAbsoluteValue` |或者 `Cumulative` — 所有映射求和，所以 W + S 取消 |
| [DataAsset] `bConsumeInput` | `true` |阻止相同键上的低优先级增强输入映射 |
| [DataAsset] `bConsumesActionAndAxisMappings` | `false` |还阻止这些键上的旧版操作/轴映射 |
| [DataAsset] `bReserveAllMappings` | `false` |映射不会被更高优先级的上下文覆盖 |
| [DataAsset] `bTriggerWhenPaused` | `false` |游戏暂停时动作触发 |
| [DataAsset] `Triggers` / `Modifiers` |空 |操作级别，在每个映射的**之后**应用 |
| [DataAsset] `PlayerMappableKeySettings` | `nullptr` | `UPlayerMappableKeySettings` — 使动作可重新绑定 |

[DataAsset] `UInputMappingContext : UDataAsset` — 键到操作的绑定，作为一组添加和删除。

| 会员|笔记|
|---|---|
| `DefaultKeyMappings` | `FInputMappingContextMappingData`；使用 `GetMappings()` | 读取数组
| [DataAsset] `MappingProfileOverrides` | `TMap<FString, FInputMappingContextMappingData>` — 每个关键配置文件覆盖 |
| [DataAsset] `RegistrationTrackingMode` | `Untracked`（默认）或`CountRegistrations` |
| [DataAsset] `InputModeFilterOptions` | `UseProjectDefaultQuery`（默认）、`UseCustomQuery`、`DoNotFilter` |
| `MapKey(Action, Key)` / `UnmapKey(Action, Key)` |编辑器/配置屏幕帮助程序，**不是**运行时重新绑定 API |
| `HasMappingForInputAction(Action)` |搜索默认和配置文件覆盖映射 |

[DataAsset] 每个`FEnhancedActionKeyMapping`携带`Action`，`Key`，每个映射`Triggers`，`Modifiers`，一个`SettingBehavior`（`EPlayerMappableKeySettingBehaviors`：`InheritSettingsFromAction`， `OverrideSettings`、`IgnoreSettings`）和可选的`PlayerMappableKeySettings`覆盖。通过`GetPlayerMappableKeySettings()`和`GetMappingName()`联系他们。

<a id="binding-actions-in-c"></a>
## [Code] C++ 中的绑定操作

```cpp
// MyCharacter.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "MyCharacter.generated.h"

#define UE_API MYGAME_API

class UInputAction;
class UInputMappingContext;
struct FInputActionValue;

UCLASS(MinimalAPI)
class AMyCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	UE_API virtual void BeginPlay() override;
	UE_API virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputMappingContext> DefaultMappingContext;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> MoveAction;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> JumpAction;

	UE_API void Move(const FInputActionValue& Value);
	UE_API void StartJump();
	UE_API void StopJump();
};

#undef UE_API
```

```cpp
// MyCharacter.cpp
#include "MyCharacter.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyCharacter)

void AMyCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	UEnhancedInputComponent* EIC = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!EIC)
	{
		return;
	}

	EIC->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AMyCharacter::Move);
	EIC->BindAction(JumpAction, ETriggerEvent::Started,   this, &AMyCharacter::StartJump);
	EIC->BindAction(JumpAction, ETriggerEvent::Completed, this, &AMyCharacter::StopJump);
}

void AMyCharacter::BeginPlay()
{
	Super::BeginPlay();

	APlayerController* PC = Cast<APlayerController>(GetController());
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem =
			ULocalPlayer::GetSubsystemFromController<UEnhancedInputLocalPlayerSubsystem>(PC))
	{
		Subsystem->AddMappingContext(DefaultMappingContext, 0);
	}
}

void AMyCharacter::Move(const FInputActionValue& Value)
{
	const FVector2D Axis = Value.Get<FVector2D>();
	AddMovementInput(GetActorForwardVector(), Axis.Y);
	AddMovementInput(GetActorRightVector(), Axis.X);
}

void AMyCharacter::StartJump() { Jump(); }
void AMyCharacter::StopJump() { StopJumping(); }
```

<a id="handler-signatures"></a>
### 处理程序签名

`UEnhancedInputComponent::BindAction` 返回 `FEnhancedInputActionEventBinding&` 并接受与三个本机委托签名之一匹配的成员函数，或按名称命名的 `UFUNCTION`：

| 签名|处理程序 |
|---|---|
| `FEnhancedInputActionHandlerSignature` | `void Handler()` |
| `FEnhancedInputActionHandlerValueSignature` | `void Handler(const FInputActionValue& Value)` |
| `FEnhancedInputActionHandlerInstanceSignature` | `void Handler(const FInputActionInstance& Instance)` |
| `FEnhancedInputActionHandlerDynamicSignature` | `BindAction(Action, Event, Object, FName("OnFirePressed"))` |

`FInputActionInstance` 公开 `GetValue()`、`GetTriggerEvent()`、`GetElapsedTime()`（已开始 + 持续 + 已触发）、`GetTriggeredTime()`（仅已触发）、`GetLastTriggeredWorldTime()`、`GetTriggers()`、 `GetModifiers()` 和 `GetSourceAction()`。

Lambda 和可轮询值：
```cpp
EIC->BindActionValueLambda(InteractAction, ETriggerEvent::Triggered,
	[this](const FInputActionValue& Value) { TryInteract(Value.Get<bool>()); });

EIC->BindActionInstanceLambda(ChargeAction, ETriggerEvent::Ongoing,
	[this](const FInputActionInstance& Instance) { SetChargeProgress(Instance.GetElapsedTime()); });

// No delegate — just reflects the current value, poll it from Tick
FEnhancedInputActionValueBinding& LookBinding = EIC->BindActionValue(LookAction);
const FVector2D LookAxis = LookBinding.GetValue().Get<FVector2D>();
```

删除绑定：
```cpp
FEnhancedInputActionEventBinding& Binding =
	EIC->BindAction(JumpAction, ETriggerEvent::Started, this, &AMyCharacter::StartJump);
const uint32 BindingHandle = Binding.GetHandle(); // uint32, EnhancedInputComponent.h:165

EIC->RemoveBindingByHandle(BindingHandle);   // one binding, later
EIC->ClearBindingsForObject(this);           // every binding owned by this object; ClearActionBindings() drops all
```

<a id="trigger-events"></a>
## 触发事件

`ETriggerEvent` 是一个位掩码 (`ENUM_CLASS_FLAGS`)，描述此刻度中看到的触发状态转换。

| 活动 |位|状态转换 |将其绑定为 |
|---|---|---|---|
| `Triggered` | `1 << 0` |无→已触发、正在进行→已触发、已触发→已触发 |每个活动帧；连续运动|
| `Started` | `1 << 1` |无→持续，无→触发 |第一框架评估；按一次操作 |
| `Ongoing` | `1 << 2` |进行中→进行中 |已保持但尚未触发（电荷累积）|
| `Canceled` | `1 << 3` |进行中→无 |触发条件满足前释放 |
| `Completed` | `1 << 4` |触发→无|触发后释放；停止连续动作|

当`Started`发生在同一个tick上时，`Started`总是在`Triggered`之前触发。 `Completed` **不会**在操作报告中的任何触发器触发时触发 `Ongoing` — 如果您需要可靠地同时按下和释放，则[DataAsset] 将按下和释放分为两个操作。

<a id="built-in-triggers"></a>
## 内置触发器

每个类的属性和默认值：[references/input-action-reference.md](references/input-action-reference.md)。

| 类 |显示名称 |行为 |
|---|---|---|
| `UInputTriggerDown` |向下|触发值被激活的每一帧（当操作没有触发器时隐式默认）|
| `UInputTriggerPressed` |按下|首次启动后；持有不重复|
| `UInputTriggerReleased` |发布 |一旦启动后数值低于`ActuationThreshold` |
| `UInputTriggerHold` |保持| `HoldTimeThreshold`秒后； `bIsOneShot = false` 持续射击 |
| `UInputTriggerHoldAndRelease` |按住并释放|释放时，如果至少持有 `HoldTimeThreshold` |
| `UInputTriggerTap` |点击 | `TapReleaseTimeThreshold`内发布 |
| `UInputTriggerRepeatedTap` |重复点击| `NumberOfTapsWhichTriggerRepeat` 丝锥，`RepeatDelay` 下的每个间隙 |
| `UInputTriggerPulse` |脉搏|按住时每`Interval`秒； `TriggerLimit` 计数上限 |
| `UInputTriggerChordAction` |和弦动作|仅当`ChordAction`被触发时；将 `UInputTriggerChordBlocker` 注入到同一键的较低优先级映射 |

`ETriggerType` 决定触发器如何组合在一个操作上：`Explicit`（至少一个必须触发），`Implicit`（所有都必须触发），`Blocker`（当 `IsBlocking` 返回 true 时阻止所有内容）。 `ETriggerEventsSupported` (`None`、`Instant`、`Uninterruptible`、`Ongoing`、`All`) 声明触发器可以生成哪个`ETriggerEvent`。

<a id="built-in-modifiers"></a>
## 内置修饰符

每个映射修饰符首先运行，然后是操作级别 `Modifiers` 数组；每个组按数组顺序运行。

| 类 |显示名称 |效果|
|---|---|---|
| `UInputModifierDeadZone` |死区 | `LowerThreshold`以下为零，在`UpperThreshold`重新映射为1； `Type` = `Axial`、`Radial`、`UnscaledRadial` |
| `UInputModifierScalar` |标量 |每个轴乘以 `FVector Scalar` |
| `UInputModifierScaleByDeltaTime` |按 Delta 时间缩放 |乘以帧DeltaTime |
| `UInputModifierNegate` |否定|反转`bX` / `bY` / `bZ` 选择的轴 |
| `UInputModifierSwizzleAxis` | Swizzle 输入轴值 |重新排列轴； `Order` 默认为 `EInputAxisSwizzle::YXZ` |
| `UInputModifierSmooth` |光滑|最近样本的滚动平均值|
| `UInputModifierSmoothDelta` |平滑三角洲|平滑归一化 delta； `SmoothingMethod`、`Speed`、`EasingExponent` |
| `UInputModifierResponseCurveExponential` |响应曲线 - 指数 | `sign(x) * pow(abs(x), CurveExponent)` 每轴 |
| `UInputModifierResponseCurveUser` |响应曲线-用户定义|每轴一个 `UCurveFloat` |
| `UInputModifierFOVScaling` | FOV 缩放 |通过相机FOV进行缩放，以在变焦过程中保持恒定的角速度|
| `UInputModifierToWorldSpace` |前往世界太空 | 2D 轴 → 世界空间 |

[DataAsset] **WASD → Axis2D**（操作上的`AccumulationBehavior = Cumulative`）：
- [DataAsset] `W`: `Swizzle Input Axis Values (YXZ)` → Y = +1
- [DataAsset] `S`: `Swizzle Input Axis Values (YXZ)` + `Negate (bY)` → Y = −1
- [DataAsset] `D`：无 → X = +1
- [DataAsset] `A`: `Negate (bX)` → X = −1

[DataAsset] **游戏手柄摇杆**：每个摇杆映射上都有`Dead Zone (Radial, LowerThreshold = 0.2)`。
[DataAsset] **鼠标查看**：在映射上`Scalar(0.4, 0.4, 1.0)`，然后`Smooth`，然后`FOV Scaling`。

<a id="mapping-contexts-and-priority"></a>
## 映射上下文和优先级

```cpp
Subsystem->AddMappingContext(GameplayContext, 0);   // higher integer = higher priority
Subsystem->AddMappingContext(VehicleContext, 1);

FModifyContextOptions Options;
Options.bForceImmediately = true;     // rebuild now instead of at end of frame
Options.bNotifyUserSettings = true;   // register these mappings with UEnhancedInputUserSettings
Subsystem->AddMappingContext(MenuContext, 2, Options);

Subsystem->RemoveMappingContext(VehicleContext);
Subsystem->ClearAllMappings();

int32 FoundPriority = 0;
const bool bActive = Subsystem->HasMappingContext(GameplayContext, FoundPriority);
const FInputActionValue Current = Subsystem->GetPlayerInput()->GetActionValue(MoveAction);
```

`FModifyContextOptions` 默认：`bIgnoreAllPressedKeysUntilRelease = true`、`bForceImmediately = false`、`bNotifyUserSettings = false`。第一个已经抑制了跨上下文切换的按键的幽灵输入——不要明确地设置它，认为它是选择加入的；仅当您故意希望将保留的密钥带入新上下文时，才将其设置为`false`。

`UInputAction`（默认）上的`bConsumeInput = true`表示映射相同物理键的较高优先级上下文会阻止该键的每个较低优先级绑定。[DataAsset] 使用优先级加上 `bConsumeInput` 来保持模式分开 - 消耗车辆上下文的空格键会在驾驶时停止角色的跳跃动作射击。

[DataAsset] IMC 上的 `RegistrationTrackingMode`：`Untracked`（无论添加计数如何，第一个 `RemoveMappingContext` 获胜）或 `CountRegistrations`（保持应用状态，直到删除次数与添加次数相同 — 当多个系统共享一个 IMC 时使用它）。

每个本地玩家都拥有一个单独的`UEnhancedInputLocalPlayerSubsystem`，因此分屏上下文永远不会在玩家之间泄漏。使用 `ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer)` 或 `ULocalPlayer::GetSubsystemFromController<UEnhancedInputLocalPlayerSubsystem>(PlayerController)` 获取特定玩家的子系统。使用 `InjectInputForAction(Action, RawValue, Modifiers, Triggers)` 或 `InjectInputVectorForAction(Action, Value, Modifiers, Triggers)` 模拟无设备的输入。

<a id="input-mode-filtering"></a>
## 输入模式过滤

在游戏标签状态上控制整个映射上下文，而不是添加和删除它们。需要 `UEnhancedInputDeveloperSettings` 上的 `bEnableInputModeFiltering`。

- 子系统保存当前模式：`GetInputMode()`、`SetInputMode(Tags, Options)`、`AppendTagsToInputMode`、`AddTagToInputMode`、`RemoveTagsFromInputMode`、`RemoveTagFromInputMode` — 全部采用可选的`FModifyContextOptions`。
- [DataAsset] 每个`UInputMappingContext`通过`InputModeFilterOptions`选择如何匹配：`UseProjectDefaultQuery`（项目的`DefaultMappingContextInputModeQuery`），`UseCustomQuery`（IMC自己的`InputModeQueryOverride`），或`DoNotFilter`。
- `UEnhancedInputDeveloperSettings::DefaultInputMode` 在每个新`UEnhancedPlayerInput` 上播种该模式。
- 查询失败的上下文保持注册状态，但停止生成输入，因此优先级和注册计数保持不变。

```cpp
Subsystem->SetInputMode(FGameplayTagContainer(MyGameplayTags::TAG_InputMode_Menu));
```

<a id="runtime-key-rebinding"></a>
## 运行时按键重绑定

`UEnhancedInputUserSettings` (`UserSettings/EnhancedInputUserSettings.h`) 是认可的重新绑定路径。它是一个 `USaveGame`，当 `bEnableUserSettings` 打开时为每个子系统创建，并保存到由 `InputSettingsSaveSlotName` 命名的插槽中。

```cpp
#include "EnhancedInputSubsystems.h"
#include "UserSettings/EnhancedInputUserSettings.h"

void UMyRebindWidget::RebindKey(FName MappingName, const FKey& NewKey)
{
	UEnhancedInputLocalPlayerSubsystem* Subsystem =
		ULocalPlayer::GetSubsystemFromController<UEnhancedInputLocalPlayerSubsystem>(GetOwningPlayer());
	UEnhancedInputUserSettings* Settings = Subsystem ? Subsystem->GetUserSettings() : nullptr;
	if (!Settings)
	{
		return;
	}

	FMapPlayerKeyArgs Args;
	Args.MappingName = MappingName;
	Args.Slot = EPlayerMappableKeySlot::First;
	Args.NewKey = NewKey;

	FGameplayTagContainer FailureReason;
	Settings->MapPlayerKey(Args, FailureReason);
	if (FailureReason.IsEmpty())
	{
		Settings->SaveSettings();
	}
}
```

使用 `RegisterInputMappingContext(IMC)` 注册任何 IMC 设置 UI 必须列出的设置（即使是从未添加到子系统中的设置）；使用 `bNotifyUserSettings = true` 添加上下文即可为您完成。使用`FindMappingsInRow(MappingName)`和`FindCurrentMappingForSlot(MappingName, Slot)`读回映射，使用`ResetAllPlayerKeysInRow`或`ResetKeyProfileIdToDefault`重置，并使用`SaveSettings()`/`AsyncSaveSettings()`保留。配置文件标识符是 `FString`，而不是 `FGameplayTag` — `ProfileIdString`、`GetProfileIdString()`、`GetActiveKeyProfileId()`、`GetKeyProfileWithId()`、`SetActiveKeyProfile()`。

[DataAsset] 仅当操作或映射携带 `UPlayerMappableKeySettings`（`Name`、`DisplayName`、`DisplayCategory`、`Metadata`、`SupportedKeyProfileIds`）时，才可重新绑定 — 无论是在`UInputAction` 上还是在`FEnhancedActionKeyMapping` 与 `SettingBehavior = OverrideSettings`。完整的API和结构表：[references/input-action-reference.md](references/input-action-reference.md)。

<a id="input-without-a-playercontroller"></a>
## [Code] 没有 PlayerController 时的输入

`UEnhancedInputWorldSubsystem`（5.8 中的实验）让永远不会被附身的 Actor 接收输入委托。使用`UEnhancedInputDeveloperSettings`中的`bEnableWorldSubsystem`启用它。

```cpp
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/World.h"

void AMyDoor::BeginPlay()
{
	Super::BeginPlay();

	// AddActorInputComponent reads AActor::InputComponent, created only for possessed actors.
	if (!InputComponent)
	{
		InputComponent = NewObject<UEnhancedInputComponent>(this, TEXT("DoorInputComponent"));
		InputComponent->RegisterComponent();
	}

	UEnhancedInputComponent* EIC = CastChecked<UEnhancedInputComponent>(InputComponent);
	EIC->BindAction(OpenAction, ETriggerEvent::Started, this, &AMyDoor::Open);

	if (UEnhancedInputWorldSubsystem* WorldInput =
			GetWorld()->GetSubsystem<UEnhancedInputWorldSubsystem>())
	{
		WorldInput->AddActorInputComponent(this);
		WorldInput->AddMappingContext(DoorContext, 0);
	}
}
```

[Code] 将每个 `AddActorInputComponent` 与 `EndPlay` 上的 `RemoveActorInputComponent` 配对。该子系统实现与本地播放器相同的 `IEnhancedInputSubsystemInterface`，因此 `AddMappingContext`、`InjectInputForAction` 和朋友的行为相同 - 但它没有用户设置，也没有本地播放器。

<a id="per-platform-input-data"></a>
## [DataAsset] 每个平台的输入数据

`UEnhancedInputPlatformSettings`（`UPlatformSettings`，`UEnhancedInputPlatformSettings::Get()`）保存由`UEnhancedInputPlatformData`子类组成的`InputData`数组。[DataAsset] 每个都定义了`MappingContextRedirects`，一个`TMap`在该平台上将一个`UInputMappingContext`交换为另一个； `GetContextRedirect(Context)` 返回替换品或原件。使用它来替换触摸或控制台上下文，而无需在游戏代码中进行分支。调用`Get()`需要Build.cs中的`DeveloperSettings`（它内联`UPlatformSettingsManager`调用）。

<a id="custom-triggers"></a>
## [Code] 自定义触发器

[Code] 子类`UInputTrigger`并覆盖`UpdateState_Implementation`，返回`ETriggerState::None`、`Ongoing`或`Triggered`。

```cpp
// MyDoubleClickTrigger.h
#pragma once

#include "EnhancedPlayerInput.h"
#include "Engine/World.h"
#include "InputTriggers.h"
#include "MyDoubleClickTrigger.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI, EditInlineNew, meta = (DisplayName = "Double Click"))
class UMyDoubleClickTrigger : public UInputTrigger
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Trigger Settings")
	float DoubleClickThreshold = 0.3f;

protected:
	virtual ETriggerType GetTriggerType_Implementation() const override { return ETriggerType::Explicit; }

	virtual ETriggerState UpdateState_Implementation(
		const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime) override
	{
		const bool bActuated = IsActuated(ModifiedValue);
		const float Now = PlayerInput->GetWorld()->GetTimeSeconds();

		ETriggerState Result = ETriggerState::None;
		if (bActuated && !bWasActuated)
		{
			if ((Now - LastPressTime) <= DoubleClickThreshold)
			{
				LastPressTime = 0.f;
				Result = ETriggerState::Triggered;
			}
			else
			{
				LastPressTime = Now;
			}
		}

		bWasActuated = bActuated;
		return Result;
	}

private:
	float LastPressTime = 0.f;
	bool bWasActuated = false;
};

#undef UE_API
```

`IsActuated(Value)` 是 `Value.GetMagnitudeSq() >= ActuationThreshold * ActuationThreshold`。[Code] 对于基于时间的触发器，源自`UInputTriggerTimedBase`，在启动时转换为`Ongoing`，并为您提供`HeldDuration`加上`CalculateHeldDuration(PlayerInput, DeltaTime)`和`bAffectedByTimeDilation`。[Code] 对于拦截器覆盖`IsBlocking(const ETriggerState State) const`，对于调试HUD覆盖`GetDebugState() const`。[Code] 如果您的触发器在映射重建过程中保持状态，请覆盖`ReceiveTriggerReinstanced_Implementation(const UInputTrigger* OldTrigger)`并调用`Super`。

<a id="custom-modifiers"></a>
## [Code] 自定义修饰符

[Code] 子类`UInputModifier`并覆盖：
```cpp
virtual FInputActionValue ModifyRaw_Implementation(
	const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;
```

返回的值在进一步处理之前被转换回操作的 `ValueType`，因此您可以在内部返回任何形状 - `FInputActionValue(CurrentValue.GetValueType(), Vector)` 保留它。[Code] 覆盖 `GetVisualizationColor_Implementation(FInputActionValue SampleValue, FInputActionValue FinalValue) const` 来控制调试覆盖颜色。工作示例：[references/input-action-reference.md](references/input-action-reference.md)。

<a id="ui-input-mode"></a>
## UI 输入模式

如果没有CommonUI，请使用`SetInputMode(FInputModeUIOnly())`、`SetInputMode(FInputModeGameAndUI())` 或`SetInputMode(FInputModeGameOnly())` 在PlayerController 上切换模式。

CommonUI 通过 `UCommonActivatableWidget` 堆栈路由输入并删除大多数手动 `SetInputMode` 调用。增强输入和通用输入是统一的：打开`UCommonInputSettings::bEnableEnhancedInputSupport`（项目设置 → 游戏 → 通用输入；需要重新启动），[DataAsset] CommonUI 的单击和后退操作将变为 `UInputAction` 资产 — `UCommonUIInputData::EnhancedInputClickAction` 和 `EnhancedInputBackAction` — 而不是数据表行。小部件堆栈、可激活小部件和输入配置属于`ue-ui-umg-slate`。

<a id="debugging"></a>
## 调试

`ShowDebug EnhancedInput` 打印应用的映射上下文、每个操作的值和触发器状态以及每个触发器的`GetDebugState()`。 `ShowDebug WorldSubsystemInput` 对`UEnhancedInputWorldSubsystem` 执行相同操作； `ShowDebug InputSettings` 转储开发者设置； `LogWorldSubsystemInput` `VeryVerbose` 记录世界子系统处理的每个键。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `UInputTriggerCombo` |无需替代 — 从 `UInputTriggerChordAction`、计时器或状态机构建序列 | `UE_DEPRECATED(5.8)` 于 `InputTriggers.h:571` |
| `FInputComboStepData`、`FInputCancelAction` |没有替代品 | `UE_DEPRECATED(5.8)` 于 `InputTriggers.h:530,551` |
| `FEnhancedInputKeys::ComboKey` |没有替代品 | `UE_DEPRECATED(5.8)` 于 `EnhancedInputModule.h:20` |
| `UInputMappingContext::Mappings` | `DefaultKeyMappings` / `GetMappings()` | `UE_DEPRECATED(5.7)` 于 `InputMappingContext.h:93` |
| `UEnhancedInputPlatformSettings::LoadInputDataClasses()`、`InputDataClasses` | `GetInputData()` / `ForEachInputData()` | `UE_DEPRECATED(5.7)` 于 `EnhancedInputPlatformSettings.h:77,88` |
| `UEnhancedPlayerInput::GetAppliedInputContexts()` | `GetAppliedInputContextData()` | `UE_DEPRECATED(5.6)` 于 `EnhancedPlayerInput.h:175` |
| `FMapPlayerKeyArgs::ProfileId` (`FGameplayTag`)、`SetKeyProfile(FGameplayTag)`、`GetCurrentKeyProfile()`、`GetCurrentKeyProfileIdentifier()`、`GetAllSavedKeyProfiles()`、`GetKeyProfileWithIdentifier()`、`ResetKeyProfileToDefault(FGameplayTag)`、`GetProfileIdentifer()` | `ProfileIdString` (`FString`)、`SetActiveKeyProfile(FString)`、`GetActiveKeyProfile()`、`GetActiveKeyProfileId()`、`GetAllAvailableKeyProfiles()`、`GetKeyProfileWithId()`、`ResetKeyProfileIdToDefault(FString)`、`GetProfileIdString()` | `UE_DEPRECATED(5.6)` 在 `UserSettings/EnhancedInputUserSettings.h:86,706,730,722,754,776,673,327` |
| `UPlayerMappableKeySettings::SupportedKeyProfiles` | `SupportedKeyProfileIds` (`TArray<FString>`) | `UE_DEPRECATED(5.6)` 于 `PlayerMappableKeySettings.h:62` |
| `UEnhancedInputDeveloperSettings::bShouldLogAllWorldSubsystemInputs` | `LogWorldSubsystemInput` 在 `VeryVerbose` | `UE_DEPRECATED(5.6)` 于 `EnhancedInputDeveloperSettings.h:150` |
| `UPlayerMappableInputConfig` | `UEnhancedInputUserSettings` | `UE_DEPRECATED(5.3)` 于 `PlayerMappableInputConfig.h:23` |
| `UInputComponent::BindAxis`、`BindAction(FName, EInputEvent, Object, Func)`、`BindAxisKey`、`BindVectorAxis`、`BindKey`、`BindTouch`、`BindGesture` | `UEnhancedInputComponent::BindAction(UInputAction*, ETriggerEvent, Object, Func)` | `= delete` 于 `UEnhancedInputComponent`、`EnhancedInputComponent.h:613-634` |

<a id="common-mistakes"></a>
## 常见错误

[Code] **在`SetupPlayerInputComponent`中添加映射上下文：**该调用可以在控制器和本地播放器解析之前运行。在 `BeginPlay`、`OnPossess`/`PossessedBy` 或 `PlayerControllerChanged` 处理程序中添加上下文。

**设置`bIgnoreAllPressedKeysUntilRelease = true`“安全”：**它已经是`FModifyContextOptions`上的默认值。只需触摸即可设置`false`。

**按下按钮时绑定 `Triggered`：** `Triggered` 触发每个活动帧。使用`Started`按下一次，使用`Completed`释放。

[DataAsset] **期望 `Completed` 与 `Ongoing` 并列：** `Completed` 在触发器报告 `Ongoing` 的任何刻度上被抑制。分为两个具有各自触发器的操作。

[DataAsset] **摇杆上没有死区：**模拟摇杆处于非零状态。将 `Dead Zone (Radial)` 添加到每个棒映射中。

[DataAsset] **缺少 WASD 的 swizzle：** 键盘按键在 X 上产生 1D 值。如果 W 和 S 上没有 `Swizzle Input Axis Values (YXZ)`，前进/后退永远不会到达 `Axis2D` 操作的 Y 分量。

**调用 `MapKey`/`UnmapKey` 进行玩家重新绑定：** 这些会改变 IMC 资源，并且是编辑器/配置助手。请改用 `UEnhancedInputUserSettings::MapPlayerKey`，并在添加要在重新绑定 UI 中列出的上下文时传递 `bNotifyUserSettings = true`。

**复制触发事件：**输入是客户端本地的。复制结果——动作输入、能力激活——而不是`ETriggerEvent`。

**`UEnhancedInputComponent` 上的旧版绑定：** `BindAxis` 和 `FName` `BindAction` 重载是 `= delete` 并且无法编译。迁移它们而不是定义`ENHANCED_INPUT_ALLOW_LEGACY_BINDING=1`。

<a id="related-skills"></a>
## 相关技能

- `ue-gameplay-framework` — `APlayerController`，占有，`SetupPlayerInputComponent` 生命周期
- `ue-ui-umg-slate` — CommonUI 可激活小部件堆栈、输入配置、光标和焦点
- `ue-character-movement` — 消耗 `FInputActionValue` 至 `AddMovementInput`
- `ue-gameplay-abilities` — 通过输入激活能力，`UAbilitySystemComponent`输入IDs
- `ue-actor-component-architecture` — `UActorComponent`/`UInputComponent` 所有权，`EnableInput`，组件拥有的输入
- 还相关：`ue-cpp-foundations`、`ue-game-features`、`ue-gameplay-cameras`、`ue-mover`
