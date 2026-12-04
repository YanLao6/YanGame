<a id="enhanced-input-trigger-and-modifier-reference"></a>
# 增强输入：触发器和修改器参考

`ue-input-system` 技能的配套参考。涵盖内置`UInputTrigger`和`UInputModifier`
具有确切属性和默认值的类、映射上下文和子系统APIs、输入模式过滤、
以及`UEnhancedInputUserSettings`重新绑定路径。一切都位于 `EnhancedInput` 插件模块中。

源头文件：`InputAction.h`、`InputActionValue.h`、`InputTriggers.h`、`InputModifiers.h`、
`InputMappingContext.h`、`EnhancedActionKeyMapping.h`、`EnhancedInputSubsystemInterface.h`、
`EnhancedInputSubsystems.h`、`EnhancedInputDeveloperSettings.h`、`EnhancedInputPlatformSettings.h`、
`PlayerMappableKeySettings.h`、`EnhancedInputLibrary.h`、`UserSettings/EnhancedInputUserSettings.h`。

---

<a id="uinputaction-properties"></a>
## [DataAsset] UInputAction 属性

```cpp
class UInputAction : public UDataAsset
```

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| [DataAsset] `ValueType` | `EInputActionValueType` | `Boolean` |值的形状：`Boolean`、`Axis1D`（浮点）、`Axis2D` (FVector2D)、`Axis3D` (FVector) |
| [DataAsset] `AccumulationBehavior` | `EInputActionAccumulationBehavior` | `TakeHighestAbsoluteValue` |如何组合到同一操作的多个映射 |
| [DataAsset] `bConsumeInput` | `bool` | `true` |如果为 true，则将阻止映射到相同键的较低优先级增强输入 |
| [DataAsset] `bConsumesActionAndAxisMappings` | `bool` | `false` |如果为 true，则旧版操作/轴映射到同一键也会被阻止 |
| [DataAsset] `bReserveAllMappings` | `bool` | `false` |映射不会自动被更高优先级的上下文覆盖 |
| [DataAsset] `bTriggerWhenPaused` | `bool` | `false` |即使游戏暂停时也会触发动作 |
| [DataAsset] `Triggers` | `TArray<UInputTrigger*>` |空 |行动级触发器；在每个映射触发器之后应用 |
| [DataAsset] `Modifiers` | `TArray<UInputModifier*>` |空 |动作级别修饰符；在每个映射修饰符之后应用 |

<a id="einputactionaccumulationbehavior"></a>
### EInputActionAccumulationBehavior

| 价值|行为 |
|---|---|
| `TakeHighestAbsoluteValue` |绝对值最高的映射获胜。按 W (-0.3) 和 D (0.5) 给出 0.5。 |
| [DataAsset] `Cumulative` |添加所有映射值。按 W (1.0) 和 S (-1.0) 可取消为 0.0。对于 WASD 对很有用。 |

---

<a id="finputactioninstance-runtime"></a>
## FInputActionInstance（运行时）

在`FInputActionInstance`回调中可用：

| 方法|返回|描述 |
|---|---|---|
| `GetValue()` | `FInputActionValue` |每个阶段的当前值（`EnhancedInput.bAlwaysGetRealValueFromActionInstanceData` 默认为 1，`InputAction.cpp:18`；将其设置为 0 以实现传统零，除非 - `Triggered` 行为标题注释仍然描述）|
| `GetTriggerEvent()` | `ETriggerEvent` |当前事件状态|
| `GetElapsedTime()` | `float` |自操作开始评估以来的秒数（已开始 + 正在进行 + 已触发）|
| `GetTriggeredTime()` | `float` |仅操作处于 `Triggered` 状态的秒数 |
| `GetLastTriggeredWorldTime()` | `float` |最后触发的世界时间 |
| `GetSourceAction()` | `const UInputAction*` |原始动作资产 |

---

<a id="etriggerevent"></a>
## ETriggerEvent

位掩码枚举。表示在单个Tick中观察到的状态转换。

| 价值|位|状态转换 |何时触发 |
|---|---|---|---|
| `None` | 0x00 | 0x00 — |无重大转变，无有效输入 |
| `Triggered` | 0x01 | 0x01无->已触发、正在进行->已触发、已触发->已触发 |行动是主动射击；也在第一个触发的帧上触发 |
| `Started` | 0x02 | 0x02无->持续，无->触发 |任何输入的第一帧开始评估 |
| `Ongoing` | 0x04 | 0x04进行中->进行中 |输入已保持并正在处理，但尚未满足触发条件 |
| `Canceled` | 0x08 | 0x08正在进行->无 |评估已开始，但在触发前被放弃（例如，提前释放按键）|
| `Completed` | 0x10 | 0x10触发->无 |触发已激活，现已结束 |

如果同一操作上的任何触发器报告 `Ongoing` 该帧，`Completed` 将不会触发。

---

<a id="trigger-classes"></a>
## 触发类

<a id="etriggerstate-internal"></a>
### ETriggerState（内部）

触发器返回三种状态之一：

| 状态|意义|
|---|---|
| `None` |没有满足条件 |
| `Ongoing` |部分满足条件；继续评估 |
| `Triggered` |满足所有条件；发起行动|

<a id="etriggertype-multi-trigger-evaluation"></a>
### ETriggerType（多触发评估）

| 类型 |规则|
|---|---|
| `Explicit` |至少一个显式触发器必须处于已触发状态 |
| `Implicit` |所有隐式触发器必须处于已触发状态 |
| `Blocker` |如果阻塞，则阻止所有其他触发器触发 |

---

<a id="uinputtriggerdown"></a>
### UInputTriggerDown

```
DisplayName: "Down"
Class: UInputTriggerDown : public UInputTrigger
TriggerType: Explicit
SupportedEvents: Instant
```

**行为：** 每帧输入幅度超过 `ActuationThreshold` 时触发 `Triggered`。
当操作未分配触发器时，这是隐式默认值。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `ActuationThreshold` | `float` | `0.5` |考虑输入驱动的最小幅度|

**用于：** 只要按住某个键（在添加适当的触发器之前）就希望触发的连续操作。

---

<a id="uinputtriggerpressed"></a>
### UInputTriggerPressed

```
DisplayName: "Pressed"
Class: UInputTriggerPressed : public UInputTrigger
TriggerType: Explicit
SupportedEvents: Instant
```

**行为：** 在第一帧输入超过 `ActuationThreshold` 时恰好触发一次 `Triggered`。
按住输入不会再次触发。另一个触发器需要重新按下。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `ActuationThreshold` | `float` | `0.5` |最小震级|

**用途：** 离散按一次操作：跳跃启动、半自动武器开火、菜单确认。

---

<a id="uinputtriggerreleased"></a>
### UInputTriggerReleased

```
DisplayName: "Released"
Class: UInputTriggerReleased : public UInputTrigger
TriggerType: Explicit
SupportedEvents: Instant
```

**行为：** 当输入超过 `ActuationThreshold` 时返回 `Ongoing`。火灾`Triggered`
当输入在启动后回落到阈值以下时一次。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `ActuationThreshold` | `float` | `0.5` |门槛|

**用途：** 放手释放：在专用动作结束后投掷“举起释放”手榴弹。

---

<a id="uinputtriggerhold"></a>
### UInputTriggerHold

```
DisplayName: "Hold"
Class: UInputTriggerHold : public UInputTriggerTimedBase
TriggerType: Explicit
SupportedEvents: Ongoing (Started, Ongoing, Triggered, Canceled)
```

**行为：** 保持输入时返回 `Ongoing`。 `HoldTimeThreshold`秒后，
火灾`Triggered`。如果`bIsOneShot=false`，则继续每帧发射`Triggered`。
如果在阈值之前释放输入，则会触发 `Canceled`。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `HoldTimeThreshold` | `float` | `1.0` |需要连续按住几秒|
| `bIsOneShot` | `bool` | `false` |如果为 true，则仅触发 `Triggered` 一次，然后停止；如果为 false，则在阈值之后触发每一帧 |
| `bAffectedByTimeDilation` | `bool` | `false` |累积保持持续时间时使用Actor时间膨胀 |
| `ActuationThreshold` | `float` | `0.5` |最小震级|

**用途：** 按住交互提示，需要 `Ongoing` 回调的地方发起攻击
显示进度条。与 `Ongoing` 处理程序中的 `GetElapsedTime()` 结合。

**示例 — 充电栏：**
```cpp
void AMyCharacter::UpdateChargeBar(const FInputActionInstance& Instance)
{
    // Instance.GetElapsedTime() grows while key is held
    const float Progress = FMath::Clamp(
        Instance.GetElapsedTime() / HoldTrigger->HoldTimeThreshold, 0.f, 1.f);
    ChargeBarWidget->SetPercent(Progress);
}
```

---

<a id="uinputtriggerholdandrelease"></a>
### UInputTriggerHoldAndRelease

```
DisplayName: "Hold And Release"
Class: UInputTriggerHoldAndRelease : public UInputTriggerTimedBase
TriggerType: Explicit
SupportedEvents: Ongoing
```

**行为：** 保持输入时返回 `Ongoing`。仅在输入时触发 `Triggered`
按住至少`HoldTimeThreshold`秒后释放。
如果在阈值之前释放，则不会触发。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `HoldTimeThreshold` | `float` | `0.5` |释放触发前的最短保持时间|
| `bAffectedByTimeDilation` | `bool` | `false` |使用Actor时间膨胀 |
| `ActuationThreshold` | `float` | `0.5` |最小震级|

**用途：** “拉回并释放”弓，在释放时射击的带电投掷。
与`UInputTriggerHold`不同的是，有效载荷在释放时点火，而不是在保持期间点火。

---

<a id="uinputtriggertap"></a>
### UInputTriggerTap

```
DisplayName: "Tap"
Class: UInputTriggerTap : public UInputTriggerTimedBase
TriggerType: Explicit
SupportedEvents: Instant
```

**行为：** 如果输入被激活然后释放，则触发 `Triggered`
`TapReleaseTimeThreshold` 秒。当保持在窗口内时返回`Ongoing`。
如果保持超过阈值而不释放，则触发器不会触发。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `TapReleaseTimeThreshold` | `float` | `0.2` |按下和释放之间可算作一次点击的最大秒数 |
| `bAffectedByTimeDilation` | `bool` | `false` |使用Actor时间膨胀 |
| `ActuationThreshold` | `float` | `0.5` |最小震级|

[DataAsset] **用途：** 点击即可快速冲刺（而不是按住持续冲刺）。与单独的组合
[DataAsset] `UInputTriggerHold` 在同一键的第二次绑定上区分点击与按住。

---

<a id="uinputtriggerrepeatedtap"></a>
### UInputTriggerRepeatedTap

```
DisplayName: "Repeated Tap"
Class: UInputTriggerRepeatedTap : public UInputTriggerTimedBase
TriggerType: Explicit
SupportedEvents: Ongoing (inherited from UInputTriggerTimedBase)
```

**行为：** 当点击输入 `NumberOfTapsWhichTriggerRepeat` 时触发 `Triggered`
连续多次，每次点击都在 `TapReleaseTimeThreshold` 内完成
以及`RepeatDelay`秒内的每次点击间隔。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `NumberOfTapsWhichTriggerRepeat` | `int32` | `2` |触发所需的快速点击次数|
| `RepeatDelay` | `double` | `0.5` |连续点击之间允许的最大秒数 |
| `TapReleaseTimeThreshold` | `float` | `0.2` |每次点击的最长持续时间 |
| `bAffectedByTimeDilation` | `bool` | `false` |使用Actor时间膨胀 |

[DataAsset] **用途：** 双击闪避翻滚 (`NumberOfTapsWhichTriggerRepeat=2`)，三次点击终结者。

---

<a id="uinputtriggerpulse"></a>
### UInputTriggerPulse

```
DisplayName: "Pulse"
Class: UInputTriggerPulse : public UInputTriggerTimedBase
TriggerType: Explicit
SupportedEvents: Ongoing
```

**行为：** 保持输入时，以固定的 `Interval` 秒间隔触发 `Triggered`。
如果`bTriggerOnStart=true`，也会在第一个驱动框架上立即触发。
如果 `TriggerLimit > 0` 则在 `TriggerLimit` 触发后停止。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `bTriggerOnStart` | `bool` | `true` |在第一个间隔过去之前触发第一帧驱动 |
| `Interval` | `float` | `1.0` |连续触发之间的秒数 |
| `TriggerLimit` | `int32` | `0` |最大火灾次数； 0 = 无限制 |
| `bAffectedByTimeDilation` | `bool` | `false` |使用Actor时间膨胀 |
| `ActuationThreshold` | `float` | `0.5` |最小震级|

**用途：** 自动武器射速，按住按键时重复能力脉冲，
基于Tick的资源消耗。

---

<a id="uinputtriggerchordaction"></a>
### UInputTriggerChordAction

```
DisplayName: "Chorded Action"
Class: UInputTriggerChordAction : public UInputTrigger
TriggerType: Implicit
SupportedEvents: Instant
NotInputConfigurable: true (not exposed in per-mapping settings)
```

**行为：** 仅当`ChordAction`同时位于`Triggered`时才会触发此操作
状态。当映射重建时，子系统将`UInputTriggerChordBlocker`注入到每个映射中。
共享和弦映射键的较低优先级映射，因此该键的单独操作是
当和弦处于活动状态时被阻止 (`EnhancedInputSubsystemInterface.cpp:587-609`)。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `ChordAction` | `const UInputAction*` | `nullptr` |必须同时激活的动作 |
| `ActuationThreshold` | `float` | `0.5` |最小震级|

[DataAsset] **设置模式 - Shift+E 用于特殊交互：**

1. [DataAsset] 创建 `IA_Sprint` (Bool) 绑定到 IMC 中的 Shift
2. [DataAsset] 创建绑定到 E 的 `IA_SpecialInteract` (Bool)，并且在稍后（较低优先级）映射中也将 `IA_Interact` (Bool) 绑定到 E
3. [DataAsset] 在 `IA_SpecialInteract` 上，添加 `UInputTriggerChordAction` 和 `ChordAction = IA_Sprint`
4. 结果：E 开火`IA_Interact`； Shift+E 触发 `IA_SpecialInteract`；按住 Shift 时 E 不会触发 `IA_Interact`

---

<a id="modifier-classes"></a>
## 修饰符类

<a id="uinputmodifierdeadzone"></a>
### UInputModifierDeadZone

```
DisplayName: "Dead Zone"
Class: UInputModifierDeadZone : public UInputModifier
```

**行为：** 幅度低于 `LowerThreshold` 的输入值将被清零。
值从 `[LowerThreshold, UpperThreshold]` 重新映射到 `[0, 1]`。
`UpperThreshold` 以上的值被限制为 1。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `LowerThreshold` | `float` | `0.2` |低于此，输入为零 |
| `UpperThreshold` | `float` | `1.0` |在此之上，输入被钳位为 1 |
| `Type` | `EDeadZoneType` | `Radial` | `Axial`：每轴（倒角）； `Radial`：圆形光滑； `UnscaledRadial`：圆形，无平滑 |

**EDeadZoneType:**

| 价值|描述 |
|---|---|
| `Axial` |每个轴独立应用死区。在 2D 棒上产生倒角；在 1D 轴上，它的行为与 `Radial` 完全相同。 |
| [DataAsset] `Radial` |显示名称“平滑径向”。死区应用于组合幅度，并进行平滑。推荐用于大多数棍子。 |
| `UnscaledRadial` |没有值平滑的径向死区。在阈值边界处会感到“跳跃”。 |

[DataAsset] **用于：** 所有游戏手柄模拟摇杆映射。在 IMC 中添加每棒映射，而不是在动作资产上。

---

<a id="uinputmodifierscalar"></a>
### UInputModifierScalar

```
DisplayName: "Scalar"
Class: UInputModifierScalar : public UInputModifier
```

**行为：** 将输入的每个轴分量乘以相应的分量
`Scalar`。对布尔值类型没有影响。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `Scalar` | `FVector` | `(1, 1, 1)` |每轴乘法器 |

[DataAsset] **用于：** 鼠标灵敏度缩放 (`Scalar=(0.4, 0.4, 1.0)`)，轴反转，无需
[DataAsset] 使用`Negate`（将组件设置为-1.0），调整控制器摇杆灵敏度。

---

<a id="uinputmodifierscalebydeltatime"></a>
### UInputModifierScaleByDeltaTime

```
DisplayName: "Scale By Delta Time"
Class: UInputModifierScaleByDeltaTime : public UInputModifier
```

**行为：** 将输入值乘以当前帧的 DeltaTime。
没有可配置的属性。

**用途：** 将原始值输入物理时使输入帧速率独立
或期望每秒速率的数学。通常不需要移动（AddMovementInput
内部已占DeltaTime）。

---

<a id="uinputmodifiernegate"></a>
### UInputModifierNegate

```
DisplayName: "Negate"
Class: UInputModifierNegate : public UInputModifier
```

**行为：** 通过乘以 -1 反转选定的轴。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `bX` | `bool` | `true` |反转 X 轴 |
| `bY` | `bool` | `true` |反转 Y 轴 |
| `bZ` | `bool` | `true` |反转Z轴|

**用于：** Y 轴反转用于“反转外观”选项，否定 S 和 A 键
WASD 到 2D 合成。

[DataAsset] **通用设置 - 仅反转 Y：**
[DataAsset] 设置`bX=false`、`bY=true`、`bZ=false`。

---

<a id="uinputmodifierswizzleaxis"></a>
### UInputModifierSwizzleAxis

```
DisplayName: "Swizzle Input Axis Values"
Class: UInputModifierSwizzleAxis : public UInputModifier
```

**行为：** 根据 `Order` 对输入值的 X、Y、Z 分量重新排序。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `Order` | `EInputAxisSwizzle` | `YXZ` |如何重新排序轴 |

**EInputAxisSwizzle:**

| 价值|结果 |描述 |
|---|---|---|
| [DataAsset] `YXZ` |输出=(Y,X,Z) |交换 X 和 Y。将 1D W/S 键映射到 Axis2D 动作的 Y 组件。 |
| `ZYX` |输出=（Z，Y，X）|交换 X 和 Z |
| `XZY` |输出=(X,Z,Y) |交换 Y 和 Z |
| `YZX` |输出=（Y，Z，X）| Y 轴优先 | 旋转所有轴
| `ZXY` |输出=(Z,X,Y) | Z 轴优先 | 旋转所有轴

[DataAsset] **用途：** 规范的 WASD 到 Axis2D 映射。 W 在 X 上产生 1.0 的一维值。
[DataAsset] 添加 `SwizzleAxis(YXZ)` 将其转换为 Y=1.0，在 Axis2D 移动操作中向前移动。

---

<a id="uinputmodifiersmooth"></a>
### UInputModifierSmooth

```
DisplayName: "Smooth"
Class: UInputModifierSmooth : public UInputModifier
```

**行为：** 对最近样本的输入值进行平均，以减少每帧抖动。
使用滚动平均值，以`TotalSampleTime`作为累积窗口
（`SMOOTH_TOTAL_SAMPLE_TIME_DEFAULT` = `0.0083f`）。当输入返回零时重置。

没有可配置的属性：`TotalSampleTime`是受保护的成员，没有`UPROPERTY`，
因此它在资产上不可编辑，并且无法从 Blueprint 访问。

[DataAsset] **用途：** 平滑外观控制的原始鼠标增量输入。添加到`Scalar`旁边
[DataAsset] 在鼠标外观映射上。

---

<a id="uinputmodifiersmoothdelta"></a>
### UInputModifierSmoothDelta

```
DisplayName: "Smooth Delta"
Class: UInputModifierSmoothDelta : public UInputModifier
```

**行为：** 在当前帧和前一帧之间产生平滑的归一化增量
输入值，使用多种可配置插值方法之一。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `SmoothingMethod` | `ENormalizeInputSmoothingType` | `Lerp` |插值算法|
| `Speed` | `float` | `0.5` |插值的速度或 alpha。如果为 0，则立即跳转到目标。 |
| `EasingExponent` | `float` | `2.0` |缓和曲线的程度；仅适用于`Interp_Ease_*`方法|

**ENormalizeInputSmoothingType选项：**
`Lerp`、`Interp_To`、`Interp_Constant_To`、`Interp_Circular_In/Out/In_Out`、
`Interp_Ease_In/Out/In_Out`、`Interp_Expo_In/Out/In_Out`、`Interp_Sin_In/Out/In_Out`
（`None`也存在，`UMETA(Hidden)`，`InputModifiers.h:83`）

**用途：** 在您想要的位置通过摇杆或鼠标输入平滑加速/减速
精确地绘制手感曲线。

---

<a id="uinputmodifierresponsecurveexponential"></a>
### UInputModifierResponseCurveExponential

```
DisplayName: "Response Curve - Exponential"
Class: UInputModifierResponseCurveExponential : public UInputModifier
```

**行为：** 对每个轴应用 `sign(x) * |x|^CurveExponent`，创建非线性
回应。低于 1 的值会产生“更柔和”的近中心感觉；大于 1 的值创建一个
“更硬”的攻击性感觉。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `CurveExponent` | `FVector` | `(1, 1, 1)` |每个轴的指数。 1.0 = 线性。 2.0 = 平方。 |

[DataAsset] **用于：** 模拟摇杆外观灵敏度曲线 - 平方或立方响应给出
[DataAsset] 中心附近的精细控制和边缘的快速移动。

---

<a id="uinputmodifierresponsecurveuser"></a>
### UInputModifierResponseCurveUser

```
DisplayName: "Response Curve - User Defined"
Class: UInputModifierResponseCurveUser : public UInputModifier
```

**行为：** 对每个轴应用单独的 `UCurveFloat` 资产，使用以下方法评估每条曲线
当前轴值作为输入。使艺术家能够完全控制响应形状。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `ResponseX` | `UCurveFloat*` | `nullptr` | X 轴曲线 |
| `ResponseY` | `UCurveFloat*` | `nullptr` | Y 轴曲线 |
| `ResponseZ` | `UCurveFloat*` | `nullptr` | Z 轴曲线 |

[DataAsset] **用途：** 使用可见曲线资源进行精确的感觉调整。优先于
[DataAsset] `ResponseCurveExponential` 当确切的形状很重要并且需要迭代时
[DataAsset] 曲线编辑器。

---

<a id="uinputmodifierfovscaling"></a>
### UInputModifierFOVScaling

```
DisplayName: "FOV Scaling"
Class: UInputModifierFOVScaling : public UInputModifier
```

**行为：** 通过当前相机FOV缩放鼠标外观输入值，保持
无论缩放级别如何，每个鼠标单位的角位移都是一致的。

**特性：**

| 物业 |类型 |默认 |描述 |
|---|---|---|---|
| `FOVScale` | `float` | `1.0` |在 FOV 计算之上应用附加标量 |
| `FOVScalingType` | `EFOVScalingType` | `Standard` | `Standard` 新作品； `UE4_BackCompat` 重现旧的不正确的 `UPlayerInput::MassageAxisInput` 计算，仅用于向后兼容 |

**用途：** 鼠标通过缩放/瞄准机制观察任何角色。
如果没有这个，就屏幕像素而言，放大瞄准感觉比未缩放瞄准更快。

---

<a id="uinputmodifiertoworldspace"></a>
### UInputModifierToWorldSpace

```
DisplayName: "To World Space"
Class: UInputModifierToWorldSpace : public UInputModifier
```

**行为：** 将 2D 轴输入转换为世界空间。上/下轴映射到世界
向前 (X)，左/右映射到世界右侧 (Y)。允许传递值
直接到`AddMovementInput`或类似的世界空间函数，无需手动转换。

没有可配置的属性。

**用途：** 当您想要接收世界空间时简化移动处理程序代码
方向直接来自回调，而不是通过Actor的面进行旋转。

---

<a id="modifier-execution-order"></a>
## 修改器执行顺序

修饰符按以下顺序应用：

1. [DataAsset] 每个映射修饰符（在IMC中的每个`FEnhancedActionKeyMapping`上定义）
2. [DataAsset] 操作级修饰符（在`UInputAction`资产`Modifiers`数组上定义）

在每个组中，修饰符按数组顺序执行。修改器 N 的输出是
输入到修改器 N+1。

[DataAsset] **用于查看操作的典型键盘+鼠标堆栈**（每个映射，按顺序）：
```
Scalar (0.4, 0.4, 1.0)  ->  Smooth  ->  FOV Scaling
```

[DataAsset] **典型的游戏手柄摇杆移动动作**（每个映射，按顺序）：
```
Y stick axis mapping: Dead Zone (Radial, 0.2, 1.0)  ->  Swizzle Input Axis Values (YXZ)
X stick axis mapping: Dead Zone (Radial, 0.2, 1.0)
```
[DataAsset] 在这两种情况下都不需要操作级别修饰符。

---

<a id="custom-trigger-interface"></a>
## [Code] 自定义触发接口

[Code] 在 `UInputTrigger` 子类中重写：

| 虚拟方法|签名|描述 |
|---|---|---|
| [Code] `UpdateState_Implementation` | `ETriggerState(const UEnhancedPlayerInput*, FInputActionValue, float DeltaTime)` |核心每笔交易评估；返回无/持续/触发 |
| [Code] `GetTriggerType_Implementation` | `ETriggerType()` |返回显式、隐式或阻止程序 |
| [Code] `GetSupportedTriggerEvents` | `ETriggerEventsSupported() const` |声明此触发器可以生成哪些`ETriggerEvent`类型 |
| [Code] `IsBlocking` | `bool(const ETriggerState State) const` |返回 true 以阻止所有其他触发器（由 `UInputTriggerChordBlocker` 使用）|
| [Code] `GetDebugState` | `FString() const` | `ShowDebug EnhancedInput` HUD 中显示的文本 |
| [Code] `ReceiveTriggerReinstanced_Implementation` | `void(const UInputTrigger* OldTrigger)` |当映射重建替换此触发器实例时传输运行时状态；致电`Super` |

`UInputTrigger::IsActuated(const FInputActionValue&)` 助手：
如果`Value.GetMagnitudeSq() >= ActuationThreshold * ActuationThreshold`，则返回`true`。

`UInputTriggerTimedBase`基类提供：
- `HeldDuration` — 启动时的累计时间
- `CalculateHeldDuration(PlayerInput, DeltaTime)` — 随可选时间膨胀而增加
- 首次启动时自动转换至`Ongoing`

---

<a id="custom-modifier-interface"></a>
## [Code] 自定义修改器界面

[Code] 在 `UInputModifier` 子类中重写：

| 虚拟方法|签名|描述 |
|---|---|---|
| [Code] `ModifyRaw_Implementation` | `FInputActionValue(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime)` |转换并返回修改后的值 |
| [Code] `GetVisualizationColor_Implementation` | `FLinearColor(FInputActionValue SampleValue, FInputActionValue FinalValue) const` |调试可视化叠加中使用的颜色 |

返回的`FInputActionValue`将被投射回之前动作的`ValueType`
进一步处理，以便您可以在内部返回任何类型。

[Code] **工作示例：**

```cpp
// MyClampMagnitudeModifier.h
#pragma once

#include "InputModifiers.h"
#include "MyClampMagnitudeModifier.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI, EditInlineNew, meta = (DisplayName = "Clamp Magnitude"))
class UMyClampMagnitudeModifier : public UInputModifier
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	float MaxMagnitude = 1.0f;

protected:
	virtual FInputActionValue ModifyRaw_Implementation(
		const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override
	{
		FVector Direction = CurrentValue.Get<FVector>();
		if (Direction.SizeSquared() > MaxMagnitude * MaxMagnitude)
		{
			Direction = Direction.GetSafeNormal() * MaxMagnitude;
		}
		return FInputActionValue(CurrentValue.GetValueType(), Direction);
	}
};

#undef UE_API
```

---

<a id="uinputmappingcontext-properties"></a>
## [DataAsset] UInputMappingContext 属性

```cpp
class UInputMappingContext : public UDataAsset
```

| 属性/方法|类型 |描述 |
|---|---|---|
| [DataAsset] `DefaultKeyMappings` | `FInputMappingContextMappingData` |默认的按键到操作绑定；使用 `GetMappings()` | 读取数组
| [DataAsset] `MappingProfileOverrides` | `TMap<FString, FInputMappingContextMappingData>` |每个关键配置文件覆盖，由配置文件 ID 字符串输入 |
| [DataAsset] `RegistrationTrackingMode` | `EMappingContextRegistrationTrackingMode` | `Untracked` 或 `CountRegistrations` |
| [DataAsset] `InputModeFilterOptions` | `EMappingContextInputModeFilterOptions` | `UseProjectDefaultQuery`、`UseCustomQuery`、`DoNotFilter` |
| [DataAsset] `InputModeQueryOverride` | `FGameplayTagQuery` |当 `InputModeFilterOptions` 为 `UseCustomQuery` 时使用 |
| [DataAsset] `ContextDescription` | `FText` |编辑器中显示的本地化描述 |
| `GetMappings()` | `const TArray<FEnhancedActionKeyMapping>&` |默认映射的访问器 |
| `GetMappingsForProfile(ProfileId)` | `const TArray<FEnhancedActionKeyMapping>&` |覆盖配置文件的映射，回退到默认值 |
| `ForEachKeyMapping(Func)` | `void` |访问每个默认和覆盖映射 |
| `HasMappingsForProfile(ProfileId)` / `GetProfilesWithOverridenMappings()` | `bool` / `TArray<FString>` |配置文件覆盖查询 |
| `ShouldFilterMappingByInputMode()` / `GetInputModeQuery()` | `bool` / `FGameplayTagQuery` |解决了此 IMC | 的输入模式过滤问题
| `GetRegistrationTrackingMode()` / `GetInputModeFilterOptions()` |枚举 |上面两个枚举的访问器 |
| `MapKey(Action, Key)` | `FEnhancedActionKeyMapping&` |仅限编辑器/配置屏幕：向资源添加键绑定 |
| `UnmapKey(Action, Key)` / `UnmapAllKeysFromAction(Action)` | `void` |仅限编辑器/配置屏幕：从资源中删除绑定 |
| `HasMappingForInputAction(Action)` | `bool` |如果操作出现在默认或覆盖映射中，则为 true |

变异IMC后，调用`UEnhancedInputLibrary::RequestRebuildControlMappingsUsingContext(Context, bForceImmediately)`。

<a id="fenhancedactionkeymapping"></a>
### FEnhancedActionKeyMapping

| 会员|类型 |描述 |
|---|---|---|
| [DataAsset] `Action` | `TObjectPtr<const UInputAction>` |此键提供的操作 |
| [DataAsset] `Key` | `FKey` |物理按键|
| [DataAsset] `Triggers` / `Modifiers` | `TArray<TObjectPtr<UInputTrigger>>` / `TArray<TObjectPtr<UInputModifier>>` |每个映射，在操作级数组之前评估 |
| [DataAsset] `SettingBehavior` | `EPlayerMappableKeySettingBehaviors` | `InheritSettingsFromAction`、`OverrideSettings`、`IgnoreSettings` |
| [DataAsset] `PlayerMappableKeySettings` | `TObjectPtr<UPlayerMappableKeySettings>` |当 `SettingBehavior` 为 `OverrideSettings` 时使用 |
| `GetPlayerMappableKeySettings()` | `UPlayerMappableKeySettings*` |解决每个`SettingBehavior`的设置；模板表单强制转换为子类 |
| `GetMappingName()` | `FName` |用户设置使用的玩家映射行名称 |

<a id="uplayermappablekeysettings"></a>
### [DataAsset] UPlayerMappableKeySettings

| 物业 |类型 |描述 |
|---|---|---|
| [DataAsset] `Name` | `FName` |用作用户设置行键的映射名称 |
| [DataAsset] `DisplayName` | `FText` |重新绑定标签UI |
| [DataAsset] `DisplayCategory` | `FText` |分组重新绑定UI |
| [DataAsset] `Metadata` | `TObjectPtr<UObject>` |自由形式的有效负载（图标、能力资产等）|
| [DataAsset] `SupportedKeyProfileIds` | `TArray<FString>` |将映射限制为特定的关键配置文件 |

`UPlayerMappableKeySettings::GetKnownMappingNames()` 返回每个已注册的映射名称，并且是
`GetOptions` `UPROPERTY(meta=(GetOptions="EnhancedInput.PlayerMappableKeySettings.GetKnownMappingNames"))` 的来源。

<a id="emappingcontextregistrationtrackingmode"></a>
### EMappingContextRegistrationTrackingMode

| 价值|行为 |
|---|---|
| `Untracked` |第一次 `RemoveMappingContext` 调用会删除 IMC，无论添加了多少次 |
| [DataAsset] `CountRegistrations` | IMC 保持活动状态，直到 `RemoveMappingContext` 被调用次数与 `AddMappingContext` 相同。当多个子系统共享 IMC 时很有用。 |

---

<a id="uenhancedinputlocalplayersubsystem-api"></a>
## UEnhancedInputLocalPlayerSubsystemAPI

```cpp
// Add a context (BeginPlay or on mode change)
Subsystem->AddMappingContext(IMC, Priority, Options);

// Remove a context (on mode change, unpossess)
Subsystem->RemoveMappingContext(IMC, Options);

// Remove all contexts
Subsystem->ClearAllMappings();

// Check if a context is currently active
Subsystem->HasMappingContext(IMC);

// Query current value of an action without a binding
Subsystem->GetPlayerInput()->GetActionValue(InputAction);
```

**FModifyContextOptions** — 每个字段都已保留以下默认值，因此仅传递结构体以更改一个：

| 领域|类型 |默认 |描述 |
|---|---|---|---|
| `bIgnoreAllPressedKeysUntilRelease` | `bool` | `true` |映射重建时已经按下的键将被忽略，直到释放为止，这就是阻止跨上下文切换的“卡住键”幽灵输入的原因。设置`false`让保持的键进入新的上下文。 |
| `bForceImmediately` | `bool` | `false` |立即重建映射缓存而不是推迟到帧结束 |
| `bNotifyUserSettings` | `bool` | `false` |使用`UEnhancedInputUserSettings`注册上下文的映射（重新绑定UI需要）|

`IEnhancedInputSubsystemInterface`的其他成员，由本地玩家和世界子系统共享：

| 会员|签名|目的|
|---|---|---|
| `GetPlayerInput()` | `UEnhancedPlayerInput*` |玩家输入对象； `GetActionValue(Action)` 读取当前值 |
| `GetUserSettings()` | `UEnhancedInputUserSettings*` |播放器按键重新绑定设置 |
| `HasMappingContext(IMC)` / `HasMappingContext(IMC, int32& OutFoundPriority)` | `bool` |是否应用上下文以及优先级 |
| `QueryKeysMappedToAction(Action)` | `TArray<FKey>` |当前执行操作的按键 |
| `GetAllPlayerMappableActionKeyMappings()` | `TArray<FEnhancedActionKeyMapping>` |每个可玩家映射的应用映射 |
| `InjectInputForAction(Action, RawValue, Modifiers, Triggers)` | `void` |模拟输入，就好像它来自设备一样 |
| `InjectInputVectorForAction(Action, Value, Modifiers, Triggers)` | `void` |同样，有一个明确的 `FVector` |
| `ShowDebugInfo(Canvas)` | `void(UCanvas*)` |支持`ShowDebug EnhancedInput` |

---

<a id="input-mode-filtering"></a>
## 输入模式过滤

首先在 `UEnhancedInputDeveloperSettings` 上启用 `bEnableInputModeFiltering`。子系统保持一个
当前模式的`FGameplayTagContainer`；查询失败的上下文保持注册但停止生成输入，
因此优先级和注册数量不会受到影响。

| 会员|签名|目的|
|---|---|---|
| `GetInputMode()` | `FGameplayTagContainer() const` |当前模式|
| `SetInputMode(NewMode, Options)` | `void(const FGameplayTagContainer&, const FModifyContextOptions&)` |更换模式 |
| `AppendTagsToInputMode(TagsToAdd, Options)` | `void(const FGameplayTagContainer&, const FModifyContextOptions&)` |添加多个标签 |
| `AddTagToInputMode(TagToAdd, Options)` | `void(const FGameplayTag&, const FModifyContextOptions&)` |添加一个标签 |
| `RemoveTagsFromInputMode(TagsToRemove, Options)` | `void(const FGameplayTagContainer&, const FModifyContextOptions&)` |删除多个标签 |
| `RemoveTagFromInputMode(TagToRemove, Options)` | `void(const FGameplayTag&, const FModifyContextOptions&)` |删除一个标签 |

<a id="emappingcontextinputmodefilteroptions"></a>
### EMappingContextInputModeFilterOptions

| 价值|行为 |
|---|---|
| `UseProjectDefaultQuery` |与 `UEnhancedInputDeveloperSettings::DefaultMappingContextInputModeQuery` 匹配（默认）|
| `UseCustomQuery` |与这个IMC自己的`InputModeQueryOverride`匹配|
| `DoNotFilter` |无论当前模式如何，始终处于活动状态 |

`UEnhancedInputDeveloperSettings::DefaultInputMode` 是每个新`UEnhancedPlayerInput` 开头的标签容器。

---

<a id="uenhancedinputusersettings"></a>
## UEnhancedInputUserSettings

标题：`UserSettings/EnhancedInputUserSettings.h`。每个子系统创建一个`USaveGame`，当
`bEnableUserSettings`已设置；该类来自 `UserSettingsClass` ，保存槽来自
`InputSettingsSaveSlotName`。这是受支持的运行时按键重绑定路径。

| 会员|签名|目的|
|---|---|---|
| `LoadOrCreateSettings(LP)` | `static UEnhancedInputUserSettings*(ULocalPlayer*)` |为本地玩家加载或创建 |
| `RegisterInputMappingContext(IMC)` | `bool(const UInputMappingContext*)` |使 IMC 的映射对设置可见 |
| `RegisterInputMappingContexts(MappingContexts)` | `bool(const TSet<UInputMappingContext*>&)` |批量形式|
| `UnregisterInputMappingContext(IMC)` / `UnregisterInputMappingContexts(MappingContexts)` | `bool` |上述的逆 |
| `MapPlayerKey(InArgs, FailureReason)` | `void(const FMapPlayerKeyArgs&, FGameplayTagContainer&)` |设置一名玩家映射|
| `UnMapPlayerKey(InArgs, FailureReason)` | `void(const FMapPlayerKeyArgs&, FGameplayTagContainer&)` |清晰的单人游戏地图 |
| `ResetAllPlayerKeysInRow(InArgs, FailureReason)` | `void(const FMapPlayerKeyArgs&, FGameplayTagContainer&)` |重置一个映射名称的每个插槽 |
| `ResetKeyProfileIdToDefault(ProfileId, FailureReason)` | `void(const FString&, FGameplayTagContainer&)` |重置整个个人资料 |
| `FindKeyMapping(InArgs)` | `FPlayerKeyMapping*(const FMapPlayerKeyArgs&) const` |查找单个映射 |
| `FindMappingsInRow(MappingName)` | `const TSet<FPlayerKeyMapping>&(const FName) const` |一个名称的每个映射 |
| `FindCurrentMappingForSlot(MappingName, InSlot)` | `const FPlayerKeyMapping*(const FName, const EPlayerMappableKeySlot) const` |一个槽位的映射|
| `FindInputActionForMapping(MappingName)` | `const UInputAction*(const FName) const` |映射名称背后的操作 |
| `SaveSettings()` / `AsyncSaveSettings()` / `ApplySettings()` | `void` |坚持并应用 |
| `GetActiveKeyProfile()` / `GetActiveKeyProfileAs<T>()` | `UEnhancedPlayerMappableKeyProfile*` |当前简介 |
| `GetActiveKeyProfileId()` | `const FString&` |当前个人资料 ID |
| `SetActiveKeyProfile(InProfileId)` / `SetKeyProfileToDefault()` | `bool` |切换配置文件 |
| `GetAllAvailableKeyProfiles()` | `const TMap<FString, TObjectPtr<UEnhancedPlayerMappableKeyProfile>>&` |每个已保存的个人资料 |
| `IsKeyProfileAvailable(ProfileId)` / `GetKeyProfileWithId(ProfileId)` / `GetKeyProfileWithIdAs<T>(ProfileId)` | — |个人资料查找 |
| `GetDefaultKeyProfile()` | `UEnhancedPlayerMappableKeyProfile*` |引擎创建的默认配置文件 |
| `CreateNewKeyProfile(InArgs)` | `UEnhancedPlayerMappableKeyProfile*(const FPlayerMappableKeyProfileCreationArgs&)` |添加个人资料 |
| `OnSettingsApplied` / `OnKeyProfileChanged` |动态多播代表|刷新设置UI |

配置文件标识符是`FString`。 `MapPlayerKey`及其兄弟姐妹通过
`FGameplayTagContainer& FailureReason` 输出参数而不是返回值：空容器意味着成功。

<a id="fmapplayerkeyargs"></a>
### FMapPlayerKeyArgs

| 领域|类型 |描述 |
|---|---|---|
| `MappingName` | `FName` |玩家映射行，来自 `UPlayerMappableKeySettings::Name` 或每个映射覆盖 |
| `Slot` | `EPlayerMappableKeySlot` | `First` 至 `Seventh`，加上 `Unspecified` |
| `NewKey` | `FKey` |绑定钥匙|
| `HardwareDeviceId` | `FName` |可选的硬件设备限定符|
| `ProfileIdString` | `FString` |要写入的配置文件；空表示活动配置文件 |
| `bCreateMatchingSlotIfNeeded` | `uint8 : 1` |当没有映射匹配slot plus设备时创建slot |
| `bDeferOnSettingsChangedBroadcast` | `uint8 : 1` |将更改后的委托推迟到下一帧 |

<a id="uenhancedplayermappablekeyprofile"></a>
### UEnhancedPlayerMappableKeyProfile

| 会员|签名|目的|
|---|---|---|
| `GetProfileIdString()` | `const FString&` |个人资料标识符|
| `GetProfileDisplayName()` / `SetDisplayName(NewDisplayName)` | `const FText&` / `void(const FText&)` |显示名称 |
| `GetPlayerMappingRows()` | `const TMap<FName, FKeyMappingRow>&` |配置文件中的每个映射行 |
| `FindKeyMappingRow(InMappingName)` / `FindKeyMappingRowMutable(InMappingName)` | `const FKeyMappingRow*` / `FKeyMappingRow*` |一排 |
| `ResetMappingToDefault(InMappingName)` | `void(const FName)` |重置一行 |
| `DumpProfileToLog()` | `void` |调试转储 |

`FKeyMappingRow` 持有`TSet<FPlayerKeyMapping> Mappings` 并回答`HasAnyMappings()`。

<a id="fplayerkeymapping"></a>
### FPlayerKeyMapping

| 会员|签名|目的|
|---|---|---|
| `IsCustomized()` | `bool() const` |当玩家更改默认值时为真 |
| `IsValid()` | `bool() const` |当映射可用时为 True |
| `IsDirty()` | `const bool() const` |当与上次保存的内容不同时为真 |
| `SetCurrentKey(NewKey)` | `void(const FKey&)` |分配一个键 |
| `SetHardwareDeviceId(InDeviceId)` | `void(const FHardwareDeviceIdentifier&)` |分配设备 |
| `ResetToDefault()` | `void` |恢复映射的默认键 |
| `ToString()` | `FString() const` |调试文本|

---

<a id="uenhancedinputworldsubsystem"></a>
## UEnhancedInputWorldSubsystem

`UWorldSubsystem` 实施 `IEnhancedInputSubsystemInterface`、DisplayName“增强型输入世界子系统
（实验）”。使用它来绑定永远不会拥有 `APlayerController` 的Actor的输入。启用它
`bEnableWorldSubsystem` 于 `UEnhancedInputDeveloperSettings`； `DefaultWorldInputClass` 选择其
`UEnhancedPlayerInput` 类。

| 会员|签名|目的|
|---|---|---|
| `AddActorInputComponent(Actor)` | `void(AActor*)` |将 actor 的 `InputComponent` 推入子系统的堆栈 |
| `RemoveActorInputComponent(Actor)` | `bool(AActor*)` |再次将其弹出 |
| `GetPlayerInput()` | `UEnhancedPlayerInput*` |子系统自己的玩家输入 |
| `ShowDebugInfo(Canvas)` | `void(UCanvas*)` |支持`ShowDebug WorldSubsystemInput` |

Actor需要一个`InputComponent`。 `AActor::EnableInput` 仅在给定 `PlayerController` (`Actor.cpp:4895-4900`) 时创建一个，因此在没有控制器的情况下自行创建：`NewObject<UEnhancedInputComponent>(this)`、`RegisterComponent()`，将其分配给 `InputComponent`，然后添加它（如 SKILL.md 示例中所示）。
`AddMappingContext` 以及界面的其余部分的行为与本地播放器子系统完全相同，但没有
`UEnhancedInputUserSettings` 这里。

---

<a id="enhancedinputplatformsettings"></a>
## EnhancedInputPlatformSettings

标题：`EnhancedInputPlatformSettings.h`。 Build.cs：当你调用`Get()`时添加`DeveloperSettings`——它是内联的并且
调用 `UPlatformSettingsManager` (`DeveloperSettings/Public/Engine/PlatformSettingsManager.h`)，因此如果没有它，链接就会失败。

```cpp
UEnhancedInputPlatformSettings* PlatformSettings = UEnhancedInputPlatformSettings::Get();
```

| 会员|签名|目的|
|---|---|---|
| `Get()` | `static UEnhancedInputPlatformSettings*` |通过`UPlatformSettingsManager::Get().GetSettingsForPlatform`解决 |
| `GetInputData()` | `const TArray<TSoftClassPtr<UEnhancedInputPlatformData>>&` |配置平台数据类 |
| `ForEachInputData(Predicate)` | `void(TFunctionRef<void(const UEnhancedInputPlatformData&)>)` |访问各加载平台数据|
| `GetAllMappingContextRedirects(OutRedirects)` | `void(TMap<TObjectPtr<const UInputMappingContext>, TObjectPtr<const UInputMappingContext>>&)` |收集每个重定向 |

`UEnhancedInputPlatformData` 是一个抽象的、可蓝图打印的`UObject`。[DataAsset] 每个平台对其进行子类化并填充
`MappingContextRedirects` 将一个 `UInputMappingContext` 交换为另一个； `GetContextRedirect(InContext)` 返回
替代品，或者当没有时`InContext`本身。

---

<a id="uenhancedinputlibrary"></a>
## UEnhancedInputLibrary

`EnhancedInputLibrary.h` 中的`UBlueprintFunctionLibrary`。

| 功能|签名|目的|
|---|---|---|
| `RequestRebuildControlMappingsUsingContext` | `static void(const UInputMappingContext* Context, bool bForceImmediately = false)` |编辑IMC后重建映射 |
| `ForEachSubsystem` | `static void(TFunctionRef<void(IEnhancedInputSubsystemInterface*)>)` |访问每个增强输入子系统 |
| `GetPlayerMappableKeySettings` | `static UPlayerMappableKeySettings*(const FEnhancedActionKeyMapping&)` |已解决的映射设置 |
| `GetMappingName` | `static FName(const FEnhancedActionKeyMapping&)` |玩家映射行名称|
| `IsActionKeyMappingPlayerMappable` | `static bool(const FEnhancedActionKeyMapping&)` |设置UI是否应列出它 |
| `MakeInputActionValueOfType` / `BreakInputActionValue` | `static` |构造或分解 `FInputActionValue` |
| `GetBoundActionValue` | `static FInputActionValue(AActor*, const UInputAction*)` |绑定在 actor 上的动作的当前值 |

---

<a id="finputactionvalue"></a>
## FInputActionValue

| 会员|签名|笔记|
|---|---|---|
| `Get<T>()` | `T() const` | `T` 是 `bool`、`FInputActionValue::Axis1D` (`float`)、`Axis2D` (`FVector2D`) 或 `Axis3D` (`FVector`) |
| `GetValueType()` | `EInputActionValueType() const` | `Boolean`、`Axis1D`、`Axis2D`、`Axis3D` |
| `GetMagnitude()` / `GetMagnitudeSq()` | `float() const` |形状感知大小； `Boolean` 和 `Axis1D` 仅使用 X |
| `IsNonZero(Tolerance = KINDA_SMALL_NUMBER)` | `bool(float) const` |平方长度测试|
| `ConvertToType(Type)` / `ConvertToType(Other)` | `FInputActionValue&` |就地重塑 |
| `GetValueTypeFromKey(Key)` | `static EInputActionValueType(FKey)` |从 `FKey` | 得出形状
| `FInputActionValue(EInputActionValueType InValueType, Axis3D InValue)` |构造函数 |从 `FVector` 构建任意形状 - 表单自定义修饰符返回 |
