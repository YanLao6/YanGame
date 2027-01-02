---
name: ue-mover
description: >-
  在编写或调试基于Mover插件构建的运动时使用：自定义移动模式、分层运动、移动修饰器、即时效果、模式转换、
  输入生成或Mover pawn 的回滚网络。当用户提及 'Mover
  plugin'、'MoverComponent'、'CharacterMoverComponent'、'UBaseMovementMode'、'FLayeredMoveBase'、'FMoverSyncState'、'FMoverInputCmdContext'、'FProposedMove'
  时也可使用，
  'ProduceInput'、'QueueNextMode'、'QueueLayeredMove'、'MovementModifier'、'InstantMovementEffect'、'ChaosMover'、'NetworkPrediction
  backend'或'MoverExamples'。
  UCharacterMovementComponent，参见ue-character-movement；有关复制机制，请参阅ue-networking-replication。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-mover"></a>
# UE Mover

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

Mover 是 Epic 的模块化运动系统，作为 `Mover` 插件提供（5.8 中的实验 — APIs，数据格式可能会发生变化）。运动由数据驱动对象组成 - `UBaseMovementMode`、`FLayeredMoveBase`、`FMovementModifierBase`、`FInstantMovementEffect`、`UBaseMovementModeTransition` - 由`UMoverComponent`托管，并由外部*后端适配组件*而不是`TickComponent`驱动。 Build.cs模块名称：`"Mover"`（加上`"ChaosMover"`用于物理驱动的运动，`"NetworkPrediction"`用于回滚后端，`"MoverMassIntegration"`用于Mass）。公共头文件位于 `Plugins/Experimental/Mover/Source/Mover/Public` 下。日志类别为`LogMover`；控制台命令带有前缀 `Mover.` 和 `mover.`。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 在CMC和Mover之间选择 | [CMC 与 Mover](#cmc-vs-mover) |
| 启用插件，Build.cs，项目设置 | [设置](#setup) |
| 组件、模式图、共享设置，什么拥有什么 | [架构](#architecture) |
| 模拟 Tick、子步骤、混合 | [Tick 流程](#tick-flow) |
| 步行/攀爬/滑行/滑索——一种新的运动类型 | [移动模式](#movement-modes) |
| 冲刺、发射、击退、归航、根运动 | [分层移动](#layered-moves) |
| 蹲伏、站姿、设置交换 | [运动修饰符](#movement-modifiers) |
| 传送、一击脉冲、强制模式变更 | [即时运动效果](#instant-movement-effects) |
| 自动模式切换规则| [过渡](#transitions) |
| 将增强输入转换为Mover输入cmd | [输入生成](#input-production) |
| 自定义每帧数据、位置、速度、持久性 | [输入和同步状态](#input-and-sync-state) |
| 后端、回滚、重新模拟，什么必须复制 | [后端和网络](#backends-and-networking) |
| 读取速度/模式、绑定委托、游戏标签 | [读取状态与事件](#reading-state-and-events) |
| 运动匹配、轨迹、AI 路径跟踪、Mass | [集成点](#integration-points) |

完整模板位于[mover-recipes.md](references/mover-recipes.md)；默认运动集目录、数据模型详细信息、实用程序库和调试位于[mover-reference.md](references/mover-reference.md)。

<a id="cmc-vs-mover"></a>
## CMC 与 Mover

Mover 不是 `UCharacterMovementComponent` 的直接替代品，并且 `UMoverComponent` 不需要 `ACharacter` — `USceneComponent` 根是唯一的硬性要求。该表与`ue-character-movement` 中的表相符。

| 情况|使用 |
|---|---|
| 已发布游戏，任何引擎支持的平台 | CMC |
| 现有 `ACharacter` 层次结构、动画和 AI 已连接到 CMC | CMC |
| 今天必须稳定的联网玩法 | CMC |
| 仍然需要回滚网络的非胶囊、非人形移动者（车辆、无人机）| Mover |
| 由数据驱动模式/修饰符而不是`Phys*`子类组成的运动 | Mover |
| 使用 Chaos 在物理线程上模拟移动 | Mover (`ChaosMover`) |
| 可以吸收实验性API流失的原型 | Mover |

概念图：CMC移动模式→`UBaseMovementMode`物体；根运动源 → `FLayeredMoveBase`; `LaunchCharacter`/`TeleportTo` → `FInstantMovementEffect`；蹲下 → `FMovementModifierBase`;模式改变条件分散在`Phys*`→`UBaseMovementModeTransition`。

**不要将两个组件放在一个 pawn 上。** 与 CMC 不同，Mover 状态不可从外部写入：没有可分配的 `Velocity` 属性。仅通过模式、分层移动、修改器和即时效果来改变运动。

<a id="setup"></a>
## 设置

启用`Mover`（5.8 中的实验）。它引入了`NetworkPrediction`（5.8 中的测试版）、`MotionWarping`、`PoseSearch`、`Water` 和 `ChaosVD`。可选同伴：`MoverExamples`（实验性 - 示例地图和 pawn）、`ChaosMover`（实验性 - 物理后端）、`MoverAnimNext`（实验性 - UAF 桥）、`MoverIntegrations`（实验性 - Mass）。

```cs
// MyGame.Build.cs
PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Mover", "GameplayTags" });
// Add "EnhancedInput" when the pawn binds input actions (the pawn recipe includes EnhancedInputComponent.h).
// Add "ChaosMover" only for physics-driven Mover actors.
// Add "MoverMassIntegration" only when driving Mover pawns from Mass.
```

项目设置 → 插件 → 网络预测（`UNetworkPredictionSettingsObject`、`config=NetworkPrediction`），建议从插件 README 开始：

| 设置|价值|为什么 |
|---|---|---|
| `PreferredTickingPolicy` | `ENetworkPredictionTickingPolicy::Fixed` |共享时间线、分组回滚|
| `SimulatedProxyNetworkLOD` | `ENetworkLOD::Interpolated` |其他玩家的Pawn前瞻预测很差 |
| `bEnableFixedTickSmoothing` | `true` |固定模拟速率与可变渲染速率 |

打开平滑后，将组件的 `SmoothingMode` 设置为 `EMoverSmoothingMode::VisualComponentOffset`（默认值）。单人游戏：使用`ENetworkPredictionTickingPolicy::Independent`，或通过将`BackendClass`设置为`UMoverStandaloneLiaisonComponent`来完全放弃网络预测。

<a id="architecture"></a>
## 架构

```
AActor (any APawn or AActor with a USceneComponent root)
 └─ UMoverComponent (UActorComponent, IMovementInterface)
     ├─ BackendClass            -> a UActorComponent implementing IMoverBackendLiaisonInterface
     ├─ MovementModes           : TMap<FName, TObjectPtr<UBaseMovementMode>>   (Instanced)
     ├─ StartingMovementMode    : FName
     ├─ Transitions             : TArray<TObjectPtr<UBaseMovementModeTransition>>  (global)
     ├─ PersistentSyncStateDataTypes : TArray<FMoverDataPersistence>
     ├─ InputProducer / InputProducers : objects implementing IMoverInputProducerInterface
     ├─ MovementMixer           : UMovementMixer
     └─ SharedSettings          : auto-built from each mode's SharedSettingsClasses
```

`UCharacterMoverComponent` 子类 `UMoverComponent` 并添加字符动词：`Jump()`、`CanActorJump()`、`Crouch()`、`UnCrouch()`、`CanCrouch()`、`GetCrouchIntent()`、 `IsCrouching()`、`IsFlying()`、`IsFalling()`、`IsAirborne()`、`IsOnGround()`、`IsSwimming()`、`IsSlopeSliding()` 和`OnStanceChanged` 代表。将其用于人形Pawn。

模式从不拥有游戏状态。模式是共享的，`Instanced``UObject`，其调整位于`UPROPERTY`字段和共享设置对象中（`IMovementSettingsInterface`，例如`UCommonLegacyMovementSettings`）；每帧发生变化的所有内容都属于`FMoverSyncState`。

```cpp
// Inside UMyClimbingMode::OnRegistered, after calling Super. Full class in mover-recipes.md.
const UCommonLegacyMovementSettings* Settings = GetMoverComponent()->FindSharedSettings<UCommonLegacyMovementSettings>();
```

<a id="tick-flow"></a>
## Tick 流程

后端联络器驱动三个相位（`EMoverTickPhase::ProduceInput`、`SimulateMovement`、`ApplyState`）：

1. **ProduceInput** — `UMoverComponent::ProduceInput(const int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)` 在 `InputProducers` 的每个条目上调用 `IMoverInputProducerInterface::ProduceInput`，`BeginPlay` 填充`InputProducer`（实现接口时默认为所有者）加上实现该接口的每个所有者组件 — 5.8 `.cpp`从不读`bGatherInputFromAllInputProducerComponents`。仅在控制实例上运行；它在重新模拟期间*不*重新运行。
2. **SimulateMovement** — `OnPreSimulate(TimeStep, StartingData)` 触发 `OnPreSimulationTick`，然后模拟运行子步循环：
   - 排队即时效果适用；
   - 每个活跃的`FLayeredMoveBase::GenerateMove`都会产生一个`FProposedMove`；
   - 除非分层移动完全覆盖移动 (`mover.perf.SkipGenerateMoveIfOverridden`)，否则活动模式的 `GenerateMove` 运行；
   - `UMovementMixer::MixProposedMoves`通过`EMoveMixMode`组合它们；
   - `ProcessGeneratedMovement`（通过`BindProcessGeneratedMovement`绑定）获取最后一个字；
   - 模式拥有的`Transitions`，然后评估全局`Transitions`；第一次命中调用`Trigger`并设置`FMovementModeTickEndState::NextModeName`，否则`UBaseMovementMode::SimulationTick`执行移动；
   - `FMovementModeTickEndState::RemainingMs` 退还时间，在同一帧中产生另一个子步骤。
   然后`OnPostSimulate(TimeStep, StartingData, EndingData)`触发`OnPostMovement`和`OnPostSimulationTick`。
3. **ApplyState** — 联络员呼叫`FinalizeFrame(SyncState, AuxState)`（或`FinalizeUnchangedFrame()`），这会移动Actor并发射`OnPostFinalize`。

<a id="movement-modes"></a>
## 移动模式

`UBaseMovementMode` 是 `UCLASS(MinimalAPI, Abstract, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)`。逐字覆盖这些：

```cpp
virtual void OnRegistered(const FName ModeName, const FMoverSimContext& SimContext) override;
virtual void OnUnregistered(const FMoverSimContext& SimContext) override;
virtual void Activate(const FMoverEventContext& Context, FName PrevModeName, const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, FMoverSyncState* OutSyncState, FMoverAuxStateContext* OutAuxState) override;
virtual void Deactivate(const FMoverEventContext& Context, FName NextModeName, const FMoverSimContext& SimContext) override;
virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
```

`GenerateMove` 是 `const` 并决定需要*什么*运动； `SimulationTick` 执行它（扫地、地板检查）并写入结尾`FMoverDefaultSyncState`。在 `OnRegistered`、`OnUnregistered`、`Activate` 和 `Deactivate` 上调用 `Super::` — 基本实现管理拥有的转换并触发 Blueprint 事件。仅当 `GenerateMove`/`SimulationTick` 未触及任何场景组件或其他游戏线程状态时才设置 `bSupportsAsync = true`。

默认设置：`UWalkingMode`、`UFallingMode`、`UFlyingMode`、`USwimmingMode`、`UNavWalkingMode`，以及异步变体`UAsyncWalkingMode`、`UAsyncFallingMode`、`UAsyncFlyingMode`、 `UAsyncNavWalkingMode` 和简化版 `USimpleWalkingMode`、`USimpleFlyingMode`、`USimpleSpringWalkingMode`、`USmoothWalkingMode`。默认模式名称为`DefaultModeNames::Walking`、`::Falling`、`::Flying`、`::Swimming`。完整目录位于[mover-reference.md](references/mover-reference.md)。

运行时注册和切换：

```cpp
static void MyEnableClimbing(UMoverComponent& MoverComp)
{
    MoverComp.AddMovementModeFromClass(TEXT("Climbing"), UMyClimbingMode::StaticClass());
    MoverComp.QueueNextMode(TEXT("Climbing"), /*bShouldReenter=*/false);   // takes effect next sim frame
}

static void MyDisableClimbing(UMoverComponent& MoverComp)
{
    MoverComp.RemoveMovementMode(TEXT("Climbing"));
}
```

<a id="layered-moves"></a>
## 分层移动

`FLayeredMoveBase` 是临时附加或覆盖运动：它仅建议，主动模式执行。共享字段：`MixMode` (`EMoveMixMode`)、`Priority`、`DurationMs`（>0 定时、0 单次Tick、<0 手动）、`StartSimTimeMs`、`FinishVelocitySettings` (`FLayeredMoveFinishVelocitySettings`)。逐字覆盖：

```cpp
virtual bool GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove) override;
virtual bool IsFinished(double CurrentSimTimeMs) const override;
virtual FLayeredMoveBase* Clone() const override;
virtual void NetSerialize(FArchive& Ar) override;
virtual UScriptStruct* GetScriptStruct() const override;
virtual FString ToSimpleString() const override;
virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;
```

`NetSerialize` 必须首先调用 `Super::NetSerialize(Ar)`，然后序列化您自己的字段 - 任何遗漏的内容都将无法在更正后保留下来。排队按原样存储您的`TSharedPtr`，直到稍后的模拟帧刷新它（仅当复制同步状态时才克隆它），因此首先将其完全填充：

```cpp
static void MyQueueDash(UMoverComponent& MoverComp, const FVector& DashDirection)
{
    TSharedPtr<FLayeredMove_LinearVelocity> Dash = MakeShared<FLayeredMove_LinearVelocity>();
    Dash->Velocity = DashDirection.GetSafeNormal() * 2000.f;
    Dash->DurationMs = 200.f;
    Dash->MixMode = EMoveMixMode::OverrideVelocity;
    MoverComp.QueueLayeredMove(Dash);
}
```

已发送的动作：`FLayeredMove_LinearVelocity`、`FLayeredMove_JumpImpulseOverDuration`、`FLayeredMove_JumpTo`、`FLayeredMove_MoveTo`、`FLayeredMove_MoveToDynamic`、`FLayeredMove_RadialImpulse`、`FLayeredMove_MultiJump`、`FLayeredMove_Launch`、 `FLayeredMove_AnimRootMotion`，`FLayeredMove_AnimRootMotion_SimDriven`。

第二种实例化形式正在进行中：`ULayeredMoveLogic`中的无状态逻辑加上`FLayeredMoveInstancedData`中的复制数据，通过`FLayeredMoveActivationParams`激活。使用 `RegisterMove<T>()` / `K2_RegisterMove` 注册逻辑类，然后使用 `QueueLayeredMoveActivation(UMyMoveLogic::StaticClass())` 或 `QueueLayeredMoveActivationWithContext(Params)`。在实例化路径落地之前，优先选择 `FLayeredMoveBase` 进行新的 C++ 工作；两人并肩生活在`FMoverSyncState`。

<a id="movement-modifiers"></a>
## 运动修饰符

`FMovementModifierBase` 在不提出运动的情况下改变模拟的行为方式——姿势、设置交换、模式重新映射。覆盖：

```cpp
virtual void OnStart(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) override;
virtual void OnEnd(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) override;
virtual void OnPreMovement(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep) override;
virtual void OnPostMovement(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) override;
virtual FMovementModifierBase* Clone() const override;
virtual void NetSerialize(FArchive& Ar) override;
virtual UScriptStruct* GetScriptStruct() const override;
virtual bool Matches(const FMovementModifierBase* Other) const override;
```

```cpp
static FMovementModifierHandle MyQueueStance(UMoverComponent& MoverComp)
{
    return MoverComp.QueueMovementModifier(MakeShared<FStanceModifier>());
}

static void MyCancelStance(UMoverComponent& MoverComp, const FMovementModifierHandle& Handle)
{
    if (MoverComp.IsModifierActiveOrQueued(Handle))
    {
        MoverComp.CancelModifier(Handle);
    }
}
```

Mover 假设**一次给定类型的一个修饰符**；默认 `Matches` 仅比较类型。要允许多个，请使用 `NetSerialize` 也写入的字段覆盖 `Matches`。 `FStanceModifier`（带有`EStanceMode`和`UStanceSettings`）是已发布的蹲伏实现，由`UCharacterMoverComponent::Crouch()`驱动。

<a id="instant-movement-effects"></a>
## 即时运动效果

`FInstantMovementEffect` 在子步骤的开始或结束时应用一次，不消耗时间。当您更改任何内容时，覆盖 `virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;` 并返回 true。已发货：`FTeleportEffect`、`FAsyncTeleportEffect`、`FJumpImpulseEffect`、`FApplyVelocityEffect`。

```cpp
static void MyQueueTeleport(UMoverComponent& MoverComp, const FVector& Destination)
{
    TSharedPtr<FTeleportEffect> Teleport = MakeShared<FTeleportEffect>();
    Teleport->TargetLocation = Destination;
    MoverComp.QueueInstantMovementEffect(Teleport);
}
```

`ScheduleInstantMovementEffect` / `ScheduleLayeredMove` 延迟执行，以便每个端点在同一帧上运行它们；它们只对ChaosMover的网络物理路径重要。默认为 `Queue*` 形式。

<a id="transitions"></a>
## 过渡

`UBaseMovementModeTransition` 从状态决定模式改变。覆盖`virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;`（返回`FTransitionEvalResult(NextModeName)`或`FTransitionEvalResult::NoTransition`）和`virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;`以获得副作用。将其放入模式的 `Transitions` 数组中以进行模式范围的检查，或将其放入组件的数组中以进行全局检查； `bAllowModeReentry` 和 `bFirstSubStepOnly` 控制重入和子步范围。转换是可选的 - `QueueNextMode`、`FProposedMove::PreferredMode` 和 `FMovementModeTickEndState::NextModeName` 也可以更改模式。

<a id="input-production"></a>
## 输入生成

Mover 不读取增强输入。在游戏线程上缓存输入，然后在`ProduceInput`内翻译它：

```cpp
// AMyMoverPawn : public APawn, public IMoverInputProducerInterface.
// CachedMoveInputIntent, bJumpHeld and bJumpPressedThisFrame are members filled by Enhanced Input handlers.
void AMyMoverPawn::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
    FCharacterDefaultInputs& CharacterInputs = InputCmdResult.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
    CharacterInputs.ControlRotation = GetControlRotation();
    CharacterInputs.SetMoveInput(EMoveInputType::DirectionalIntent, CharacterInputs.ControlRotation.RotateVector(CachedMoveInputIntent));
    CharacterInputs.OrientationIntent = CharacterInputs.GetMoveInput().GetSafeNormal();
    CharacterInputs.bIsJumpPressed = bJumpHeld;
    CharacterInputs.bIsJumpJustPressed = bJumpPressedThisFrame;
    bJumpPressedThisFrame = false;
}
```

通过固定Tick，多个渲染帧可以提供一个输入命令（或者一帧可以提供多个Tick），因此是累积而不是采样。 `FCharacterDefaultInputs` 还带有 `SuggestedMovementMode`、`MovementBase`/`MovementBaseBoneName`/`bUsingMovementBase`。 `FMoverAIInputs` 携带`RVOVelocityDelta` 代表AI。 [mover-recipes.md](references/mover-recipes.md) 中的完整Pawn。

<a id="input-and-sync-state"></a>
## 输入和同步状态

输入命令和同步状态都是`FMoverDataStructBase`派生结构的动态集合（`FMoverDataCollection`），因此自定义数据不需要组件子类。

| 类型 |持有 |
|---|---|
| `FMoverInputCmdContext` | `InputCollection` — 由所有者每帧创作 |
| `FMoverSyncState` | `MovementMode`、`LayeredMoves`、`LayeredMoveInstances`、`MovementModifiers`、`SyncStateCollection` |
| `FMoverAuxStateContext` | `AuxStateCollection` — 很少改变模拟输入 |
| `FMoverDefaultSyncState` |位置、方向、速度、`AngularVelocityDegrees`、`MoveDirectionIntent`、运动基础 |
| `FMoverTickStartData` | `InputCmd`、`SyncState`、`AuxState` 用于勾选 |
| `FMoverTickEndData` | `SyncState`、`AuxState`、`MovementEndState`、`MoveRecord` |
| `FProposedMove` | `PreferredMode`、`DirectionIntent`、`LinearVelocity`、`AngularVelocityDegrees`、`bHasDirIntent`、`MixMode` |
| `FMoverTimeStep` | `ServerFrame`、`BaseSimTimeMs`、`StepMs`、`bIsResimulating`、`bIsFirstResimFrame` |

每个Mover Actor都需要`FMoverDefaultSyncState`。通读世界/基础空间访问器 — `GetLocation_WorldSpace()`、`GetVelocity_WorldSpace()`、`GetOrientation_WorldSpace()`、`GetAngularVelocityDegrees_WorldSpace()`、`GetTransform_WorldSpace()` — 并使用 `SetTransforms_WorldSpace(Location, Orient, Velocity, AngularVelocityDegrees, Base, BaseBone)` 进行写入。

```cpp
void UMyClimbingMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
    const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
    check(StartingSyncState);

    FMyClimbState& OutClimb = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMyClimbState>();
    OutClimb.SurfaceNormal = StartingSyncState->GetOrientation_WorldSpace().Vector();
}
```

自定义状态结构必须覆盖 `Clone`、`NetSerialize`、`GetScriptStruct`、`ToString`、`ShouldReconcile` 和 `Interpolate`。任何必须在帧中存活且不被重写的内容都会作为 `FMoverDataPersistence` 进入`PersistentSyncStateDataTypes`。

`UMoverBlackboard` (`GetSimBlackboard()` / `GetSimBlackboard_Mutable()`) 缓存网络状态*外部*的派生值 — `CommonBlackboard::LastFloorResult`、`LastWaterResult`、`LastFoundDynamicMovementBase`、`TimeSinceSupported`。它正在被回滚感知黑板 (`GetRollbackBlackboardExternal()`) 取代，因此始终将查找视为可能丢失并提供后备。 `TryGet<T>` 和 `Set<T>` 是类型严格的：存储和读取相同的类型（写入为 `double` 的值必须读取为 `double`）。

<a id="backends-and-networking"></a>
## 后端和网络

`IMoverBackendLiaisonInterface` (`Backends/MoverBackendLiaison.h`) 是合约：`GetCurrentSimTimeMs()`、`GetCurrentSimFrame()`、`IsAsync()`、`IsFixedDt()`、`ShouldResim()`、挂起/呈现同步状态访问器，以及`OnSimulationRollback(NewSyncState, NewBaseTimeStep, PreRollbackTimeStep)`。在`UMoverComponent::BackendClass`上设置实现组件类。

| 后端 |用于|笔记|
|---|---|---|
| `UMoverNetworkPredictionLiaisonComponent` |联网或单机游戏|网络预测（5.8 中的测试版）；固定或独立Tick，回滚+ resim |
| `UMoverStandaloneLiaisonComponent` |独立的、无物理驱动的运动|没有网络预测开销|
| `UChaosMoverBackendComponent` |物理驱动的Pawn | ChaosMover（5.8中实验）；异步、固定 dt、混沌网络物理 |

网络模型：每个端点模拟共享时间线，客户端稍微提前运行。客户端仅发送给定 sim 框架的输入命令；服务器缓冲它们、模拟并广播状态。客户端比较并决定是否回滚并重新模拟——`FMoverSyncState::ShouldReconcile`比较`MovementMode`、`SyncStateCollection`和`MovementModifiers`。

对您的代码的影响：

- 模拟读取下一帧的所有内容都必须处于同步状态（或辅助状态）并且必须`NetSerialize`。缓存在模式对象上的状态、跳过`NetSerialize`中字段的分层移动或黑板数据在回滚时不会恢复。
- `GenerateMove` / `SimulationTick` / `ApplyMovementEffect` 在重新模拟期间重新运行。保持它们的确定性：没有种子状态的 RNG、没有生成、没有一次性音频或视觉特效。使用`FMoverTimeStep::bIsResimulating`和`FMoverEventContext::bIsCausedByRollback`来控制装饰工作。
- `ProduceInput` **不会**在 resim 上重新运行，并且仅在控制实例上运行 - 瞄准辅助和锁定属于那里，运动逻辑不属于那里。
- 模拟代理：首选`ENetworkLOD::Interpolated`；其他玩家的前向预测会错误预测方向变化和跳跃。
- Mover没有解决GAS/运动同步； GAS仍然独立复制。

RPC规则、网络角色、`DOREPLIFETIME`和推送模型请参见`ue-networking-replication`。

<a id="reading-state-and-events"></a>
## 读取状态与事件

```cpp
static void MyReadMoverState(const UMoverComponent& MoverComp)
{
    const FMoverSyncState& SyncState = MoverComp.GetSyncState();
    const FName ModeName             = MoverComp.GetMovementModeName();
    const FVector Velocity           = MoverComp.GetVelocity();
    const FVector Intent             = MoverComp.GetMovementIntent();
    const FRotator TargetOrientation = MoverComp.GetTargetOrientation();
    const bool bGrounded             = MoverComp.HasGameplayTag(Mover_IsOnGround, /*bExactMatch=*/false);

    FHitResult FloorHit;
    const bool bHasFloor = MoverComp.TryGetFloorCheckHitResult(FloorHit);

    UE_LOG(LogMyGame, Verbose, TEXT("%s: mode %s, speed %.1f, grounded %d, floor %d, intent %s, facing %s"),
        *SyncState.MovementMode.ToString(), *ModeName.ToString(), Velocity.Size(),
        bGrounded ? 1 : 0, bHasFloor ? 1 : 0, *Intent.ToString(), *TargetOrientation.ToString());
}
```

`UMoverComponent` 上的多播代表：`OnPreSimulationTick` (`FMover_OnPreSimTick`)、`OnPostSimulationTick` (`FMover_OnPostSimTick`)、`OnPostMovement` (`FMover_OnPostMovement`)、`OnPostSimulationRollback` (`FMover_OnPostSimRollback`), `OnMovementModeChanged` (`FMover_OnMovementModeChanged`), `OnTeleportSucceeded`, `OnTeleportFailed`, `OnBasedMovementApplied`, `OnGameplayTagAdded`, `OnGameplayTagRemoved`, `OnMovementTransitionTriggered`, `OnPostFinalize`，加上仅限 C++ 的`OnPostSimEventReceived`。 `UCharacterMoverComponent` 添加`OnStanceChanged`。

`MoverTypes.h`中声明的原生标签：`Mover_IsOnGround`、`Mover_IsInAir`、`Mover_IsFalling`、`Mover_IsFlying`、`Mover_IsSwimming`、`Mover_IsCrouching`、`Mover_IsNavWalking`、 `Mover_AnimRootMotion`、`Mover_SkipAnimRootMotion`、`Mover_SkipVerticalAnimRootMotion`、`Mover_DisableLanding`。使用 `AddGameplayTag` / `RemoveGameplayTag` 添加您自己的；使用`HasGameplayTag`或`GetGameplayTags()`查询。

<a id="integration-points"></a>
## 集成点

- **动画** — `GetPredictedTrajectory(FMoverPredictTrajectoryParams)` 返回 `TArray<FTrajectorySampleInfo>` 以进行运动匹配。 `FLayeredMove_AnimRootMotion`和`FLayeredMove_AnimRootMotion_SimDriven`驱动根部运动； `ConvertLocalRootMotionToWorld` 加上 `ProcessLocalRootMotionDelegate` / `ProcessWorldRootMotionDelegate` 让运动扭曲挂钩。`MoverAnimNext`（5.8 中的实验）桥接到 UAF。蒙太奇和动画图属于`ue-animation-system`。
- **AI** — 在 Mover 组件旁边添加 `UNavMoverComponent`；它实现了`INavMovementInterface`和`IRVOAvoidanceInterface`，以及`ConsumeNavMovementData(OutIntent, OutVelocity)`提要`ProduceInput`。 `UNavWalkingMode` / `UAsyncNavWalkingMode` 投影到导航网格上。导航网格生成和查询属于`ue-ai-navigation`。
- **Mass** — `MoverIntegrations`（5.8 中的实验）提供 `UMoverMassAgentTrait`、`UMoverMassAgentOrientationSyncTrait` 和 `UMassMoverInputComponent`（`IMoverInputProducerInterface` 组件）。实体/处理器设计属于`ue-mass-entity`。
- **物理** — 使用 `UMovementUtils::TrySafeMoveUpdatedComponent` 和 `TryMoveToSlideAlongSurface` 进行移动模式扫描；影响通过`HandleImpact(FMoverOnImpactParams&)`的路线。 ChaosMover 相反，在物理线程上驱动混沌角色地面约束。通道、扫描和响应属于`ue-physics-collision`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `UBaseMovementMode::OnActivate()` | `Activate()` | `UE_DEPRECATED(5.6)` 于 `MovementMode.h` |
| `UBaseMovementMode::OnDeactivate()` | `Deactivate()` | `UE_DEPRECATED(5.6)` 于 `MovementMode.h` |
| `UBaseMovementMode::OnGenerateMove()` | `GenerateMove_Implementation()` | `UE_DEPRECATED(5.6)` 于 `MovementMode.h` |
| `UBaseMovementMode::OnSimulationTick()` | `SimulationTick_Implementation()` | `UE_DEPRECATED(5.6)` 于 `MovementMode.h` |
| `UBaseMovementModeTransition::OnEvaluate()` | `Evaluate_Implementation()` | `UE_DEPRECATED(5.6)` 于 `MovementModeTransition.h` |
| `UBaseMovementModeTransition::OnTrigger()` | `Trigger_Implementation()` | `UE_DEPRECATED(5.6)` 于 `MovementModeTransition.h` |
| `UMoverComponent::GetFutureTrajectory()` | `GetPredictedTrajectory()` | `UE_DEPRECATED(5.5)` 于 `MoverComponent.h` |
| `UMoverComponent::HasValidCachedState()` |没什么——状态现在总是有效的 | `UE_DEPRECATED(5.6)` 于 `MoverComponent.h` |
| `UMoverComponent::HasValidCachedInputCmd()` |没什么——输入cmd现在总是有效的| `UE_DEPRECATED(5.6)` 于 `MoverComponent.h` |
| `SetTransforms_WorldSpace(Loc, Orient, Velocity, Base, BaseBone)` |超载采取`FVector WorldAngularVelocityDegrees`| `UE_DEPRECATED(5.7)` 于 `MoverDataModelTypes.h` |
| `UMovementUtils::ComputeAngularVelocity(FRotator, ...)` | `ComputeAngularVelocityDegrees()` | `UE_DEPRECATED(5.7)` 于 `MoveLibrary/MovementUtils.h` |
| `UMovementUtils::ApplyAngularVelocity(FRotator, FRotator, float)` | `ApplyAngularVelocityToRotator()` / `ApplyAngularVelocityToQuat()` | `UE_DEPRECATED(5.7)` 于 `MoveLibrary/MovementUtils.h` |
| `UMovementUtils::IsAngularVelocityZero(FRotator)` |角速度是`FVector` — 直接测试它 | `UE_DEPRECATED(5.7)` 于 `MoveLibrary/MovementUtils.h` |
| `UFloorQueryUtils::FindFloor` / `ComputeFloorDist` 具有松散的浮动参数 |重载采取`FFloorCheckSettings`| `UE_DEPRECATED(5.8)` 于 `MoveLibrary/FloorQueryUtils.h` |
| `UAirMovementUtils::IsValidLandingSpot` / `TryMoveToFallAlongSurface` / `TestFallingMoveAlongHitSurface` 具有松散的浮动参数 | `FFloorCheckSettings` 过载 | `UE_DEPRECATED(5.8)` 于 `MoveLibrary/AirMovementUtils.h` |
| `UGroundMovementUtils::TryMoveToStepUp` / `TestMoveToStepOver` 具有松散的浮动参数 | `FFloorCheckSettings` 过载 | `UE_DEPRECATED(5.8)` 于 `MoveLibrary/GroundMovementUtils.h` |
| `EBlackboardPersistencePolicy::NextFrameOnly` | `EBlackboardPersistencePolicy::ThroughNextFrame` | `UE_DEPRECATED(5.8)` 于 `MoveLibrary/RollbackBlackboard.h` |

<a id="common-mistakes"></a>
## 常见错误

**在模式对象上存储每帧状态：** 模式是共享实例`UObject`，而不是每帧存储。用 `SimulationTick` 编写的成员永远不会回滚，因此它会在延迟下默默地取消同步。将其放入`FMoverSyncState`内的`FMoverDataStructBase`并将类型添加到`PersistentSyncStateDataTypes`。

**忘记后端：** `UMoverComponent` 没有 `TickComponent` 驱动的更新。由于没有将 `BackendClass` 设置为实现 `IMoverBackendLiaisonInterface` 的组件，并且对于网络预测联络，启用了 `NetworkPrediction` 插件 - Actor根本不会移动。

**在一个 pawn 上混合 CMC 和 Mover：** 争夺同一根的两个组件会产生抖动和校正。选择一个； `UMoverComponent` 不需要 `ACharacter`。

**假设CMCAPIs存在：**
```cpp
// WRONG — no such members on UMoverComponent
MoverComp.Velocity = FVector(0.0, 0.0, 600.0);
MoverComp.SetMovementMode(MOVE_Flying);

// RIGHT
static void MyStartFlyingJump(UMoverComponent& MoverComp)
{
    TSharedPtr<FLayeredMove_JumpImpulseOverDuration> Jump = MakeShared<FLayeredMove_JumpImpulseOverDuration>();
    Jump->UpwardsSpeed = 600.f;
    MoverComp.QueueLayeredMove(Jump);
    MoverComp.QueueNextMode(DefaultModeNames::Flying);
}
```

**从 `NetSerialize` 中省略一个字段：** 一个分层的移动或状态结构，仅序列化其部分字段，并在更正后以不同的值重放，从而产生仅在延迟下出现的橡皮筋。序列化移动读取的所有内容，并首先调用`Super::NetSerialize(Ar)`。

**对一个移动进行排队，然后进行变异：** `QueueLayeredMove`、`QueueMovementModifier` 和 `QueueInstantMovementEffect` 将您的 `TSharedPtr` 保留在模拟（可能在另一个线程上）稍后刷新的队列中，然后同步状态会克隆它。之后所做的更改与模拟竞争，可能会或可能不会被看到——一旦排队就永远不要碰该结构。

**期望立即模式更改：** `QueueNextMode` 在下一个模拟帧上生效，而不是在调用帧上生效。使用 `GetNextMovementModeName()` 回读，而不是 `GetMovementModeName()`。

**在模拟中生成或播放效果：**模式和分层移动代码在重新模拟期间重新运行。在`!TimeStep.bIsResimulating`上进行美化工作，或者从`OnPostFinalize`/`OnMovementModeChanged`开始进行。

**相同类型的两个修饰符：** Mover 每种类型仅保留一个，因为默认 `Matches` 比较结构类型。如果您需要多个字段，请使用 `NetSerialize` 也写入的字段覆盖 `Matches`。

**信任黑板：** `UMoverBlackboard` 条目在回滚和模式更改时无效。始终处理 `TryGet` 返回 false，并且永远不要将值读取为与存储时不同的类型。

**在 ChaosMover 物理线程修改 `LocalSimInput`：** 异步物理（`bTickPhysicsAsync=True`）下，`UChaosMoverSimulation::OnPreSimulationTick` / `OnSimulationTick` / `OnPostSimulationTick` / `OnModifyContacts` 均运行在 Chaos 物理工作线程（Physics Thread Context）。`GetLocalSimInput_Mutable()` 入口强制执行 `Chaos::EnsureIsInGameThreadContext()`，在物理线程调用会直接触发 Ensure；也**禁止**直接访问受保护成员 `LocalSimInput` 绕过检查进行原地修改（会与游戏线程 `UChaosMoverBackend::ProduceInputData()` 产生数据竞争并破坏回滚）。凡涉及修改 `LocalSimInput`（如注入 `CollisionQueryParams` 忽略对象、按场景锁过滤本地队列等），必须在游戏线程侧的 `UChaosMoverBackend::ProduceInputData()` 中完成；物理线程侧应统一使用只读访问器 `GetLocalSimInput()`。

**在 `Chaos::PhysicsParallelFor` 并行仿真阶段跨 Simulation 读取 `CurrentState`：** `FAsyncCallback::OnPreSimulate_Internal()` 使用 `Chaos::PhysicsParallelFor` 并行调用所有角色的 `SimulationTick()`（含 `OnPreSimulationTick`）。此时遍历同 Solver 下的其他 `UChaosMoverSimulation` 读取 `OtherSim->CurrentState.SyncState` 会与其他工作线程写入 `CurrentState.SyncState` 发生数据竞争。跨角色同步状态聚合应放在单线程阶段：GT 侧在 `ProduceInputData()`（`OnInjectInputs_External` 单线程循环）汇总各自 `ConsumeOutputData()` 缓存的状态；PT 侧仅可在单线程循环的 `OnModifyContacts()`（`OnContactModification_Internal`）读取其他 Simulation 状态。

**在单测中验证异步物理线程约束：** 仅构造 `Chaos::FPhysicsThreadContextScope(true)` 不会关闭 `IsInGameThreadContext()`（因为自动化测试运行在游戏线程）。要复现真实异步物理工作线程上下文并捕获 PT 误调 GT API 的 Ensure，必须同时叠加 `Chaos::FFrozenGameThreadContextScope` 与 `Chaos::FPhysicsThreadContextScope(true)`。

**不要在自定义 `BackendClass`（`IMoverBackendLiaisonInterface` 组件子类）上写 `Within = MoverComponent`：** `UMoverComponent::InitializeComponent()` 创建后端联络组件时调用的是 `NewObject<UActorComponent>(GetOwner(), BackendClass, TEXT("BackendLiaisonComponent"), RF_Transient)`，其 `Outer` 是宿主 `AActor` 而非 `UMoverComponent`。在自定义 `UChaosMoverBackendComponent` 等后端组件子类的 `UCLASS(...)` 中加 `Within = MoverComponent`，会在运行期生成 Actor（如 PIE）时立即触发 `StaticAllocateObjectErrorTests` Ensure 失败。保持默认 `UCLASS(MinimalAPI)` 即可（与引擎 `UChaosMoverBackendComponent` / `UYanChaosMoverBackendComponent` 一致）。

**不要在 `FInstantMovementEffect` 中对持久同步状态调用 `RemoveDataByType`：** `UE::ChaosMover::FMoverStateMachine::UpdateWorkingStateFromSyncState()` 仅遍历并拷贝 `OutputState.SyncStateCollection` 中**仍存在**的数据项到 `WorkingSubstepStartData`，不会删除已被 `RemoveDataByType` 移除的条目。若退出效果删除了持久 `FMoverDataStructBase`，同帧的 `GenerateMove` 与 `ExitCheck` 仍会从 `WorkingSubstepStartData` 读到旧活跃态，导致退出延迟 1 帧甚至 `SimulationTick` 提前返回。应保留槽位并原地清空字段（如 `Existing->Clear()`），同时按需清零 `FMoverDefaultSyncState` 残留水平速度与 `MoveDirectionIntent`。

**高 RTT 下 `NetworkPhysicsComponent` 权威 Action 必须按动态 RTT 抬升调度帧，且 CAS 停止须与 Mover 退出帧对齐：** `FAsyncNetworkPhysicsComponent::RegisterAction_Internal()` 在客户端收到目标 `ServerFrame` 已过期的权威 `ConfirmedAction` 时**不会立即触发回滚**，客户端会漏执行该 Action 直至服务端物理状态发散后再大幅回滚。固定使用 `EventSchedulingMinDelaySeconds`（如 0.30s）在 RTT ≥ 200ms 时极易被客户端前瞻帧超过；服务端调度双人启停 Action 需取 `FMath::Max(EventSchedulingMinDelaySeconds, MaxParticipantRtt + 0.14s)`，并且不要在下发未来帧 `EndEffect` 时立即停止 CAS，应等 Mover 在目标帧实际退出后再收尾（客户端通过 `UMoverComponent::OnPostFinalize` 同帧自动离场）。

**ChaosMover 中 `FMoverTimeStep::BaseSimTimeMs` 是本地 Solver 时间而非全局同步时钟：** 在 `ChaosMoverAsyncCallback.cpp` 中，`TimeStep.BaseSimTimeMs = GetSimTime_Internal() * 1000.0` 不含 `NetworkPhysicsTickOffset`，Server 与各 Client 之间相差数秒；只有 `TimeStep.ServerFrame = PhysicsSolver->GetCurrentFrame() + NetworkPhysicsTickOffset` 是全局同步时间轴。严禁把 `BaseSimTimeMs` 派生的起止时间戳（如 `StartSimTimeMs` / `ExpirationSimTimeMs`）写入可复制 `FMoverDataStructBase` 并参与 `ShouldReconcile` 或到期判定，否则客户端与服务端必然产生时间差导致回滚及超时漂移。多端同步状态一律用 `StartServerFrame` / `ExpirationServerFrame` 驱动与比对。

**`Chaos::PhysicsParallelFor` 中双角色耦合查询只能读上一完成帧（`CurrentServerFrame - 1`），禁止偷看 `CurrentServerFrame`：** 即使环形历史缓冲加了互斥锁，在并行仿真阶段让 Follower 优先读取 Leader 的 `CurrentServerFrame` 仍会引入多核调度顺序竞态（一端 Leader 先跑完命中当前帧、另一端 Follower 先跑落入上一帧/兜底），在首帧或高速移动时直接产生 1 帧步长分叉（~20cm > 10cm 阈值）触发回滚。Follower 必须严格只读 `CurrentServerFrame - 1`（或首帧使用各端一致的确定性帧末兜底锚点），保证多端零分叉确定性。

**UE 5.8 `UChaosMoverSimulation::ApplyAction_Internal` 在回滚首帧落点恰好等于 Action 目标帧时会误删 `ConfirmedAction`：** `FAsyncNetworkPhysicsComponent::OnPreProcessInputs_Internal()` 在 `UChaosMoverSimulation::ProcessInputs()`（触发 `StateMachine.OnSimulationRollback()`）**之前**调用 `ApplyActionsForFrame()`，此时 `InternalServerFrame` 仍是回滚前的较新帧号。引擎默认实现以 `bShouldRollBack = true` 和陈旧的 `InternalServerFrame` 入队 `QueuedInstantEffects`，一旦回滚首帧恰好落在 `StartFrame` / `EndFrame`，1 微秒后的 `RollBackQueuedInstantMovementEffects(NewFrame)` 就会因 `IssuanceFrame >= NewFrame` 直接把刚派发的权威 `ConfirmedAction` 删掉！子类应覆写 `ApplyAction_Internal`：对权威控制类 `FInstantMovementEffect` 显式用 `FMoverSchedulingInfo(FMoverTime(0, 0.0), FMoverTime(0, 0.0), true)` 与 `bShouldRollBack = false` 入队（`ApplyActionsForFrame` 已保证仅在目标帧派发，且同帧 `ApplyInstantEffects` 执行后立刻移除）。

**UE 5.8 `bAllowRewindToClosestState` 在多角色回滚落到 `StartFrame + 1` 时可能将缺帧 Actor 错退回启动前 `Walking` 态，并导致客户端 CAS 误退场：** 默认开启的 `bAllowRewindToClosestState` 允许 `bIsFirstResimFrame` 缺少精确服务端快照的 Actor 退回到更早一帧（如启动前的 `StartFrame` 帧初 `Walking` 态），而因为当前帧已是 `StartFrame + 1`，`ApplyActionsForFrame` 不会重放 `StartFrame` 的 `START` Action，造成该 Actor 凭空掉出自定义模式 1 帧（若另一侧客户端 `OnMoverPostFinalize` 不加辨别直接 `LeaveScene()`，就会永久杀死 CAS 动画而物理位移随后被服务端恢复，表现为“播放行走/Falling 动画但位移正常”）。同时，继承 `UChaosFlyingMode` 的自定义模式会带入 `Mover_IsInAir` 导致 ABP 底层状态机误进 `Falling`。对策：① 在 `UChaosMoverSimulation::OnSimulationRollback` 维护权威会话确认窗（`(StartServerFrame, ExpirationServerFrame)` + `EndedServerFrame`）修补 closest-state 错帧；② 在持久同步态增加不参与 `ShouldReconcile` 的 `LastEndedSessionId` 标记，客户端 `OnMoverPostFinalize` 仅在收到 `LastEndedSessionId` 或到达 `ExpirationServerFrame` 时同帧退出 CAS；③ `TryPlayReplicatedPairedScene` 与 `ConfigureActiveMontageForPairedMovement` 从主导方同步门控元数据给 Follower，避免跨 Actor 通道乱序；④ 非坠落态的跟随模式移除 `Mover_IsInAir` / `Mover_IsFlying`。

**给已有 `UBaseMovementMode` 子类在 C++ 构造函数新增 `Transitions` 子对象不会自动同步到已序列化的 `MoverSet_*.uasset`：** `UMoverMovementModeSet`（以及 `UMoverComponent`）中的 `MovementModes` 是 `Instanced` 子对象，资产保存时会把每个模式实例的 `Transitions` 数组（如 `ChaosPairedMoveGroundMode_0.Transitions`）一并序列化进 `.uasset`。后续在 C++ 构造函数里再通过 `CreateDefaultSubobject<UBaseMovementModeTransition>` 往 `Transitions` 里 `Add` 新转换时，CDO 虽然包含新项，但已存在的 `MoverSet_*.uasset` 反序列化后会沿用旧数组覆盖掉新增转换（且编辑器不会报错）。每当给已有模式新增默认 Transition，务必在编辑器中读取并显式更新对应模式子对象的 `Transitions` 数组、核对顺序并保存资产。

**在 `UYanChaosMoverSimulation` 子类中扩展自定义 `FMoverDataStructBase` 网络输入不能读 `CurrentState.InputCmd`：** `UYanChaosMoverSimulation::BuildServerInputCollection()` 在服务端远端控制角色上会按固定白名单（仅保留 `FCharacterDefaultInputs`、`FYanCharacterInputs`、`FWorldTriggerInputs`）重建 `CurrentState.InputCmd`，导致服务端把自定义输入结构体直接剥离，而客户端却正常预测、进而陷入每 2 帧被服务端 `Idle` 快照反复拉回抽搐的死循环。子类物理线程读取自定义网络输入时，必须优先调用 `UChaosMoverSimulation::BuildNetInputData(RawNetInputs)` 读取未过滤的原始 `NetInputCmd`。

**`UNetworkPhysicsComponent` 中 `bTriggerResimOnInputReceive = true` 会引发 60Hz 无条件全员回滚：** UE6 `FAsyncNetworkPhysicsComponent::ConsumeAsyncInput_Internal` 在开启 `bTriggerResimOnInputReceive` 时不会比较输入是否分叉，而是每次收到任何 SimProxy 的新输入帧都无条件调用 `TriggerResimulation()`，导致静止状态下也持续 60Hz 整求解器回滚抖动并触发空输入警告。预测回滚应关闭 `bTriggerResimOnInputReceive`，改用 `bCompareStateToTriggerRewind = true` + `bCompareStateToTriggerRewindIncludeSimProxies = true`（仅在 `ShouldReconcile` 实际分叉时触发回滚）。

**按仿真帧暂停定位蒙太奇时禁止用 `Montage_IsPlaying` 判活：** `UAnimInstance::Montage_Pause()` 会将 `FAnimMontageInstance::bPlaying` 置为 `false`，导致 `Anim->Montage_IsPlaying(Montage)` 恒返 `false`；若据此判断是否需要重新 `Montage_Play`，每帧都会反复 `Montage_Stop` + `Montage_Play(0)` 造成骨骼高频抽搐。暂停态按 `Montage_SetPosition` 驱动的蒙太奇必须改用 `Anim->Montage_IsActive(Montage)` 判活。

**不要在 `UChaosMoverBackend::ConsumeOutputData` 中直接驱动动画/镜头表现，必须改在 `FinalizeFrame(ResultsTimeInMs)` 驱动：** `UChaosMoverSubsystem::TickFinalize` 在回滚重演期间会通过 `ConsumeOutputData` 按序弹出全部历史中间帧（如 `Idle -> Startup -> Holding`），直接在此处驱动 `UpdatePresentation` 会让哪怕最终预测完全正确的无害 Resim 也先 `StopPresentation` 混出站姿再重新 `Montage_Play` 造成明显闪抖；且 `ConsumeOutputData` 仅在 60Hz 物理步到达时调用，与 90/120FPS 渲染帧率和 Chaos 胶囊体渲染插值脱节。正确做法是在 `FinalizeFrame(double ResultsTimeInMs)`（每渲染帧只执行一次且永远拿到插值确认后的最终状态）中读取 `Mover->GetLastTimeStep()` 与亚帧偏移 `AtBaseTimeMs - TimeStep.BaseSimTimeMs` 连续推进蒙太奇，并把 `OverrideCurveValue`（如 `DisableLegIK`）绑定到 `USkeletalMeshComponent::OnTickPose`，防止 `FAnimInstanceProxy::PreUpdate()` 在空物理帧清空曲线导致 LegIK 间歇弹开抽动。

**跨角色 ChaosMover 回滚仿真应在 `OnPreSimulationTick` 叠加本帧 `BuildNetInputData()` 而非只读 `ServerFrame - 1` 输入：** `FAsyncCallback::OnProcessInputs_Internal()` 在 `OnPreSimulate_Internal()` 之前存在完整的 `PhysicsParallelFor` 同步屏障，执行完毕后全员的 `NetInputCmd`（已含网络覆盖与回滚帧输入）在当帧 `OnPreSimulate_Internal()` 期间完全只读不可变。若 `StepWorld` 仅读取上一帧环形缓冲里保存的旧输入并在 `OnSimulationRollback` 抹除历史输入，既会引入 1 帧输入滞后，又会在回滚落到起手后 1 帧时把尚未消费的输入擦除导致客户端丢招；应在读取 `ServerFrame - 1` 不可变位姿/状态快照后直接叠加各 Sim 当帧只读 `BuildNetInputData()`。

**双 Actor 独立网络通道下单边 `OnSimulationRollback` 会撕裂跨角色配对态，须在锁内双向镜像对齐搭档历史快照：** UE6 `NetworkPhysicsComponent` 按 Actor 独立复制状态历史，且开启 `bAllowRewindToClosestState` 时，回滚首帧（如 `GrabFrame`）经常只对其中 1 个 Actor 触发 `OnSimulationRollback` 并写入服务端帧末配对态（`Holding`/`Throwing`），而搭档的 `CombatantHistory[PreRewindFrame]` 仍停留在前一帧末的 `Idle`。若 `StepWorld` 仅因单边不一致就将整对 `ResetInteraction()` 清零，会引发长达数十帧的“单边恢复→误杀清零→角色自由移动→再被拉回”乒乓死循环。正确做法是在 `OnSimulationRollback` 锁内：本方恢复有效配对态时自动镜像对齐搭档同帧配对字段（保留搭档自身位置/输入序号）；本方被权威从旧配对态否决回 `Idle` 时同步清理搭档同 `ActiveSessionId` 残留态。

<a id="related-skills"></a>
## 相关技能

- `ue-character-movement` — `UCharacterMovementComponent`、`ACharacter`、`FSavedMove_Character`；系统Mover旨在成功
- `ue-networking-replication` — 网络角色、RPC、`DOREPLIFETIME`、推送模型、相关性； Mover 后端下的复制层
- `ue-animation-system` — 由 Mover 轨迹提供的蒙太奇、动画图、根运动和运动匹配
- `ue-ai-navigation` — `UNavMoverComponent` 和 `UNavWalkingMode` 背后的导航网格生成、路径跟踪和回避
- `ue-physics-collision` — Mover 扫描和 ChaosMover 后端使用的碰撞通道、扫描和混沌体
- `ue-gameplay-framework` — Mover actor 周围的 pawn、控制器和占有线路
- `ue-input-system` — 增强的输入操作和映射，为 `ProduceInput` 提供支持
- `ue-mass-entity` — Mass `MoverIntegrations` 特征背后的实体和处理器
