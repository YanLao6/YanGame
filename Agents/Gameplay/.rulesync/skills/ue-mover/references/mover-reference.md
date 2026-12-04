<a id="mover-reference-ue-58"></a>
# Mover 参考 (UE 5.8)

已提供的Mover类型、数据模型、后端、实用程序库和调试界面的目录。 Mover 在 5.8 中是实验性的； APIs 和数据格式可能会发生变化。

<a id="plugin-and-module-layout"></a>
## 插件和模块布局

| 插件 | 5.8 成熟度 |运行时模块 |添加了什么 |
|---|---|---|---|
| `Mover` |实验| `Mover`、`MoverCVDData`（非运送）| `UMoverComponent`，默认运动集，均为非物理后端 |
| `MoverExamples` |实验| `MoverExamples` |示例地图和Pawn，包括 `AMoverExamplesCharacter` |
| `ChaosMover` |实验| `ChaosMover` |物理线程后端和混沌角色模式 |
| `MoverAnimNext` |实验| `MoverAnimNext` |通往UAF动画图的桥梁|
| `MoverIntegrations` |实验| `MoverIntegrations`、`MoverMassIntegration` | Mass 特工特征和 Mass 输入生成者 |
| `NetworkPrediction` |测试版 | `NetworkPrediction` | `UMoverNetworkPredictionLiaisonComponent`下回滚网络 |

`Mover.uplugin` 启用 `NetworkPrediction`、`MotionWarping`、`PoseSearch`、`Water` 和 `ChaosVD` 作为依赖项。 `Mover`模块自己的公共依赖包括`Core`、`NetCore`、`InputCore`、`NetworkPrediction`、`AnimGraphRuntime`、`MotionWarping`、`Water`、 `GameplayTags` 和 `NavigationSystem`，因此您通常只需要 `Build.cs` 中的 `"Mover"`。

仅编辑器模块（`MoverEditor`、`MoverCVDEditor`）是`UncookedOnly`，不应出现在运行时模块的依赖项列表中。

<a id="default-movement-set"></a>
## 默认移动设置

全部在`DefaultMovementSet/Modes/`。每一个都源自`UBaseMovementMode`。

| 模式|标题|笔记|
|---|---|---|
| `UWalkingMode` | `Modes/WalkingMode.h` |地面移动，包括地面检查和提升；覆盖 `Activate`、`GenerateMove_Implementation`、`SimulationTick_Implementation` |
| `UFallingMode` | `Modes/FallingMode.h` |重力、空中控制、着陆；暴露`ProcessLanded`|
| `UFlyingMode` | `Modes/FlyingMode.h` |自由3D运动； `bRespectDistanceOverWalkableSurfaces` 保持离地间隙 |
| `USwimmingMode` | `Modes/SwimmingMode.h` |水量；暴露`AttemptJump`|
| `UNavWalkingMode` | `Modes/NavWalkingMode.h` |导航网格投影； `FindNavFloor`、`ProjectLocationFromNavMesh`、`SetCollisionForNavWalking` |
| `UAsyncWalkingMode` | `Modes/AsyncWalkingMode.h` | `Experimental` 类说明符；工作线程行走 |
| `UAsyncFallingMode` | `Modes/AsyncFallingMode.h` |工作线程掉落 |
| `UAsyncFlyingMode` | `Modes/AsyncFlyingMode.h` |工人线程飞扬|
| `UAsyncNavWalkingMode` | `Modes/AsyncNavWalkingMode.h` |工作线程导航网格行走； CVar `Mover.AsyncNav.OverrideRaycastInterval`、`Mover.AsyncNav.UseNavMeshNormal` |
| `USimpleWalkingMode`、`USimpleFlyingMode`、`USimpleSpringWalkingMode`、`USmoothWalkingMode` | `Modes/Simple*.h`、`Modes/SmoothWalkingMode.h` | 简化版移动模式 |

共享设置使用的模式名称：`DefaultModeNames::Walking`、`DefaultModeNames::Falling`、`DefaultModeNames::Flying`、`DefaultModeNames::Swimming`（在`MoverSimulationTypes.h`中声明）。 `UNullMovementMode` (`UNullMovementMode::NullModeName`) 是在没有活动模式时使用的不执行任何操作的占位符。

异步模式仅在后端异步运行时才有用。检查`UMoverComponent::IsBackendAsync()`，[Code] 仅当`GenerateMove`和`SimulationTick`不接触任何场景组件时，标记您自己的模式`bSupportsAsync = true`。

<a id="shared-settings"></a>
## 共享设置

设置对象实现 `IMovementSettingsInterface`（`UINTERFACE(MinimalAPI, BlueprintType)` 和 `virtual FString GetDisplayName() const = 0;`）。每种模式在`SharedSettingsClasses`中列出了它需要的类，并且`UMoverComponent`为每个类构建一个共享实例到其私有的`SharedSettings`数组中。使用 `FindSharedSettings<T>()` / `FindSharedSettings_Mutable<T>()`（或 Blueprint 中的 `FindSharedSettings_BP` / `FindSharedSettings_Mutable_BP`）查找它们。

`UCommonLegacyMovementSettings` (`DefaultMovementSet/Settings/CommonLegacyMovementSettings.h`) 是默认集使用的内容：

| 领域|默认 |意义|
|---|---|---|
| `bShouldRemainVertical` | `true` |保持Actor相对于重力直立 |
| `GroundMovementModeName` / `AirMovementModeName` / `SwimmingMovementModeName` | `Walking` / `Falling` / `Swimming` |每种媒体切换到的模式 |
| `MaxWalkSlopeCosine` | `0.71` |适合步行的斜坡，如`cos(angle)` |
| `FloorSweepDistance` | `40.0` 厘米 |地面扫描距离|
| `bUseFlatBaseForFloorChecks` | `true` |平底地板测试|
| `PerchRadiusThreshold` | `0.0` 厘米 |壁架鲈鱼拒绝距离|
| `MaxStepHeight` | `40.0` 厘米 |升压极限|
| `MaxSpeed` | `800` 厘米/秒 |平面速度上限|
| `bUseAccelerationForVelocityMove` | `true` |向速度输入加速而不是设置它 |
| `GroundFriction` | `8.0` |方向变化响应能力 |
| `bUseSeparateBrakingFriction`、`BrakingFriction`、`BrakingFrictionFactor` | `8.0`、`2.0` |刹车型号|
| `Acceleration` / `Deceleration` | `4000` 厘米/秒² |受控/非受控率|
| `TurningRate` / `TurningBoost` | `500` 度/秒，`8.0` |旋转速度；负`TurningRate` 快照 |
| `bIgnoreBaseRotation` | `false` |当底座旋转时保持世界旋转 |

`UStanceSettings` (`Settings/StanceSettings.h`) 支持蹲伏修改器。

<a id="data-model"></a>
## 数据模型

`FMoverDataStructBase` (`MoverTypes.h`) 是输入命令、同步状态或辅助状态中携带的所有内容的基础。派生类型覆盖：

```cpp
virtual FMoverDataStructBase* Clone() const;
virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
virtual UScriptStruct* GetScriptStruct() const;
virtual void ToString(FAnsiStringBuilderBase& Out) const;
virtual void AddReferencedObjects(FReferenceCollector& Collector);
virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const;
virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct);
virtual void Merge(const FMoverDataStructBase& From);
virtual void Decay(float DecayAmount);
```

`Merge` 和 `Decay` 仅对于基于物理的运动使用的输入数据有效。 `ShouldReconcile` 和 `Interpolate` 对于同步或辅助状态下的任何内容都很重要。

`FMoverDataCollection` 为每个结构类型保留一个实例，并提供 `FindDataByType<T>()`、`FindMutableDataByType<T>()`、`FindOrAddDataByType<T>()`、`FindOrAddMutableDataByType<T>()`、`AddOrOverwriteData`、`AddDataByCopy`、`RemoveDataByType` 和`GetDataArray()`。 Blueprint 访问通过`UMoverDataCollectionLibrary`（`K2_AddDataToCollection`、`K2_GetDataFromCollection`、`ClearDataFromCollection`）。

发送的数据结构：

| 结构|住在 |内容 |
|---|---|---|
| `FCharacterDefaultInputs` |输入命令| `SetMoveInput(EMoveInputType, FVector)`、`GetMoveInput()`、`GetMoveInputType()`、`GetMoveInput_WorldSpace()`、`OrientationIntent`、`GetOrientationIntentDir_WorldSpace()`、`ControlRotation`、`SuggestedMovementMode`、`bUsingMovementBase`、 `MovementBase`、`MovementBaseBoneName`、`bIsJumpPressed`、`bIsJumpJustPressed` |
| `FMoverAIInputs` |输入命令| `RVOVelocityDelta` |
| `FMoverDefaultSyncState` |同步状态|位置/方向/速度/`AngularVelocityDegrees`（设置基准时相对于基准），`MoveDirectionIntent`，运动基准捕获 |

`EMoveInputType` 值：`Invalid`、`DirectionalIntent`（每轴幅度，单位为 [-1,1]）、`Velocity`（每秒单位数）、`None`。

`FMoverDefaultSyncState` 访问器：`GetLocation_WorldSpace()` / `_BaseSpace()`、`GetIntent_*`、`GetVelocity_*`、`GetOrientation_*`、`GetTransform_*`、`GetAngularVelocityDegrees_*`、 `GetMovementBase()`、`GetMovementBaseBoneName()`、`GetCapturedMovementBasePos()`、`GetCapturedMovementBaseQuat()`、`IsNearlyEqual()`。作者：`SetTransforms_WorldSpace(...)`、`SetMovementBase(UPrimitiveComponent*, FName)`、`UpdateCurrentMovementBase()`。 `UMoverDataModelBlueprintLibrary` 暴露`SetDirectionalInput`、`SetVelocityInput`、`GetMoveDirectionIntentFromInputs`、`GetLocationFromSyncState`、`GetVelocityFromSyncState`、`GetAngularVelocityDegreesFromSyncState`、`GetOrientationFromSyncState`、 `GetMoveDirectionIntentFromSyncState`。

`FProposedMove`混合由`EMoveMixMode`驱动：`AdditiveVelocity`（默认）、`OverrideVelocity`、`OverrideAll`、`OverrideAllExceptVerticalVelocity`。 `UMovementMixer::MixProposedMoves(const FProposedMove& MoveToMix, FVector UpDirection, FProposedMove& OutCumulativeMove)` 执行组合；[DataAsset] 为`UMoverComponent::MovementMixer`分配一个子类来更改规则。

`FMovementModeTickEndState`携带模式的退出决策：`RemainingMs`（时间退还，产生另一个子步骤），`NextModeName`，`bEndedWithNoChanges`（让后端跳过终结工作）。

`FMoverTime`将`FrameCount`（仅在固定报价下有效；`INDEX_NONE`否则）与`TimeMs`配对，并提供`ElapsedSecondsTo(Other, FixedFrameDtSeconds)`。 `FMoverTimeStep::ToStartTime()` 和 `ToNextTime()` 生产它们。

<a id="layered-moves-modifiers-and-effects-shipped-with-the-plugin"></a>
## 插件附带的分层移动、修改器和效果

下面的头文件路径是相对于`DefaultMovementSet/`的；将它们包含为`#include "DefaultMovementSet/LayeredMoves/BasicLayeredMoves.h"`（这同样适用于上面的`Modes/...`和`Settings/...`路径）。

| 类型 |标题|目的|
|---|---|---|
| `FLayeredMove_LinearVelocity` | `LayeredMoves/BasicLayeredMoves.h` |直线速度，可选`MagnitudeOverTime`曲线；支持异步 |
| `FLayeredMove_JumpImpulseOverDuration` |相同| `UpwardsSpeed` 应用到`DurationMs` |
| `FLayeredMove_JumpTo` |相同|到达目的地的弹道弧 |
| `FLayeredMove_MoveTo` / `FLayeredMove_MoveToDynamic` |相同|插值到静态/移动目标 |
| `FLayeredMove_RadialImpulse` |相同|爆炸力|
| `FLayeredMove_MultiJump` | `LayeredMoves/MultiJumpLayeredMove.h` |空中跳跃|
| `FLayeredMove_Launch` | `LayeredMoves/LaunchMove.h` |发射速度；还有实例化形式 `ULaunchMoveLogic` + `FLaunchMoveData` + `FLaunchMoveActivationParams` |
| `FLayeredMove_AnimRootMotion` | `LayeredMoves/AnimRootMotionLayeredMove.h` |蒙太奇根部运动，源自`FLayeredMove_MontageStateProvider` |
| `FLayeredMove_AnimRootMotion_SimDriven` |相同|通过模拟推进根部运动 |
| `FStanceModifier` | `MovementModifiers/StanceModifier.h` |蹲伏/站立； `EStanceMode`，由 `UStanceSettings` 提供支持 |
| `FTeleportEffect` / `FAsyncTeleportEffect` | `InstantMovementEffects/BasicInstantMovementEffects.h` | `TargetLocation`、`bUseActorRotation`、`TargetRotation` |
| `FJumpImpulseEffect` |相同|覆盖垂直速度并切换到 `AirMovementModeName` |
| `FApplyVelocityEffect` |相同|一次性速度改变 |

实例化分层移动路径添加`ULayeredMoveLogic`（无状态`UObject`、`InstancedDataStructType`）、`FLayeredMoveInstancedData`（复制数据）和`FLayeredMoveActivationParams`。 `ULinearVelocityMoveLogic` + `FLinearVelocityMoveData` 是参考实现。使用`UMoverComponent::RegisterMove<T>()` / `K2_RegisterMove` / `K2_RegisterMoves` 注册，使用`UnregisterMove<T>()` / `K2_UnregisterMove` 取消注册，使用`QueueLayeredMoveActivation` 或`QueueLayeredMoveActivationWithContext` 激活。注册每帧刷新一次（`FlushPendingMoveRegistrations`），因此对于异步后端来说是线程安全的。

<a id="backend-liaisons"></a>
## 后端适配组件

`IMoverBackendLiaisonInterface`（`Backends/MoverBackendLiaison.h`）：

```cpp
virtual double GetCurrentSimTimeMs() = 0;
virtual int32 GetCurrentSimFrame() = 0;
virtual bool IsAsync() const;
virtual bool IsFixedDt() const;
virtual bool ShouldResim() const;
virtual float GetEventSchedulingMinDelaySeconds() const;
virtual FMoverTime GetScheduledNetworkTime(const FMoverTime& Time) const;
virtual bool ReadPendingSyncState(OUT FMoverSyncState& OutSyncState);
virtual bool WritePendingSyncState(const FMoverSyncState& SyncStateToWrite);
virtual bool ReadPresentationSyncState(OUT FMoverSyncState& OutSyncState);
virtual bool WritePresentationSyncState(const FMoverSyncState& SyncStateToWrite);
virtual bool ReadPrevPresentationSyncState(OUT FMoverSyncState& OutSyncState);
virtual bool WritePrevPresentationSyncState(const FMoverSyncState& SyncStateToWrite);
virtual void OnSimulationRollback(const FMoverSyncState& NewSyncState, const FMoverTimeStep& NewBaseTimeStep, const FMoverTimeStep& PreRollbackTimeStep);
```

`UMoverComponent::BackendClass` 是 `TSubclassOf<UActorComponent>` 与 `meta = (MustImplement = "/Script/Mover.MoverBackendLiaisonInterface")`。

**`UMoverNetworkPredictionLiaisonComponent`** (`Backends/MoverNetworkPredictionLiaison.h`) 源自`UNetworkPredictionComponent`。其网络预测驱动程序表面为 `ProduceInput`、`ShouldReconcile`（同步和辅助过载）、`RestoreFrame`、`FinalizeFrame`、`FinalizeSmoothingFrame`、`InitializeSimulationState` 和 `SimulationTick(const FNetSimTimeStep&, const TNetSimInput<KinematicMoverStateTypes>&, const TNetSimOutput<KinematicMoverStateTypes>&)`，其中`KinematicMoverStateTypes = TNetworkPredictionStateTypes<FMoverInputCmdContext, FMoverSyncState, FMoverAuxStateContext>`。

**`UMoverStandaloneLiaisonComponent`** (`Backends/MoverStandaloneLiaison.h`) 是一个简单的 `UActorComponent` 驱动三个刻度函数 — `FMoverStandaloneProduceInputTickFunction`、`FMoverStandaloneSimulateMovementTickFunction` 和一个应用状态刻度 — 映射到 `EMoverTickPhase::ProduceInput`、`SimulateMovement` 和`ApplyState`。 `AddTickDependency(UActorComponent* OtherComponent, EMoverTickDependencyOrder TickOrder, EMoverTickPhase TickPhase)` 围绕一个阶段订购其他组件。 `SetUseAsyncProduceInput` / `SetUseAsyncMovementSimulationTick` 选择各个Actor进入工作线程执行，由 `mover.standalone.RunProduceInputOnAnyThread` 和匹配的模拟 CVar 进行全局门控。

**`UChaosMoverBackendComponent`** (`ChaosMover/Backends/ChaosMoverBackend.h`, `UCLASS(MinimalAPI, Within = MoverComponent)`) 在物理线程上运行：`IsAsync()` 和 `IsFixedDt()` 为 true，并且它通过 `ProduceInputData` 交换 `UE::ChaosMover::FSimulationInputData` / `FSimulationOutputData` 和`ConsumeOutputData`，通过`UChaosMoverSimulation`驱动混沌角色地面约束。其模式层次结构是独立的：`UChaosMovementMode`（源自`UBaseMovementMode`）、`UChaosCharacterMovementMode`、`UChaosWalkingMode`、`UChaosFallingMode`、`UChaosFlyingMode`、`UChaosSwimmingMode`，以及`UChaosCharacterMoverComponent` （源自`UCharacterMoverComponent`）。已知的差距：传送效果不起作用，与非物理移动物体的交互不可靠，并且输入和可见运动之间存在额外的延迟。

预定变体（`ScheduleLayeredMove`、`ScheduleInstantMovementEffect`、`QueueScheduledLayeredMove`、`QueueScheduledInstantMovementEffect`）将执行延迟`GetEventSchedulingMinDelaySeconds()`，因此每个端点在同一帧上运行它们。它们仅与ChaosMover网络物理路径相关；简单的 `Queue*` 调用在其他地方都是正确的。

<a id="movement-utility-libraries"></a>
## 移动工具库

所有都是 `MoveLibrary/` 下的 `UBlueprintFunctionLibrary` 子类，可从模式、分层移动和蓝图调用。

| 图书馆 |代表职能 |
|---|---|
| `UMovementUtils` | `TrySafeMoveUpdatedComponent`、`TrySafeMoveUpdatedComponentNoMovementRecord`、`TryMoveToSlideAlongSurface`、`ComputeVelocityFromPositions`、`ComputeAngularVelocityDegrees`、`ComputeDirectionIntent`、`ApplyAngularVelocityToRotator`、`ApplyAngularVelocityToQuat`、`FindTeleportSpot` |
| `UGroundMovementUtils` | `ComputeControlledGroundMove`、`TryMoveToStepUp`、`TestMoveToStepOver`、`TryMoveToAdjustHeightAboveFloor`、`TryMoveToKeepMinHeightAboveFloor` |
| `UAirMovementUtils` | `ComputeControlledFreeMove`、`IsValidLandingSpot`、`TryMoveToFallAlongSurface`、`TestFallingMoveAlongHitSurface` |
| `UFloorQueryUtils` | `FindFloor`、`ComputeFloorDist`、`FloorSweepTest`、`IsHitSurfaceWalkable`、`IsWithinEdgeTolerance` |
| `UWaterMovementUtils` | `USwimmingMode`水量查询 |
| `UBasedMovementUtils` | `GetMovementBaseVelocityAtPoint`、`AddTickDependency`、`RemoveTickDependency` |
| `UPlanarConstraintUtils` | `ConstrainDirectionToPlane` 和朋友们，由`FPlanarConstraint` 驱动 |
| `UAsyncMovementUtils` | 异步模式下的线程安全移动测试 |

地板、空中和地面库在 5.8 中进行了设置结构重构：传递 `FFloorCheckSettings` (`FloorSweepDistance`, `MaxWalkSlopeCosine`, `bUseFlatBaseForFloorChecks`, `PerchRadiusThreshold`) 而不是松散的浮动。结果返回为 `FFloorCheckResult`（`bBlockingHit`、`bWalkableFloor`、`bLineTrace`、`LineDist`、`FloorDist`、`HitResult`、`IsWalkableFloor()`）。

`FMovementRecord` 跟踪移动的子步，因此生成的速度会忽略无贡献的运动（例如，上步的垂直部分）。在tick开始时调用`SetDeltaSeconds(DeltaSeconds)`，让实用程序函数`Append`分步，然后在写入结束同步状态时读取`GetRelevantVelocity()`。

<a id="blackboards"></a>
## 黑板

`UMoverBlackboard` (`MoveLibrary/MoverBlackboard.h`) 是一个名称键控、拷入/拷出存储，用于存储不得进入联网状态的值：`TryGet<T>(FName, T& OutFoundValue)`、`Set<T>(FName, T)`、`Contains(FName)`、`Invalidate(FName)`、`Invalidate(EInvalidationReason)` 和`InvalidateAll()`。 `EInvalidationReason` 是`FullReset` 或`Rollback`。

`namespace CommonBlackboard` 中的知名键：`LastFloorResult`、`LastWaterResult`、`LastFoundDynamicMovementBase`、`AccumulatedBasedTransformDelta`、`LastBasedMovementAppliedEventTime`、`TimeSinceSupported`、`LastModeChangeRecord`。

它正在被回滚感知黑板（`URollbackBlackboard`，通过`UMoverComponent::GetRollbackBlackboardExternal()`和`FMoverSimContext::Blackboard`到达）取代。编写允许缺失条目的代码。条目生存期为`EBlackboardPersistencePolicy`（`Forever`、`ThroughNextFrame`、`CurrentFrameOnly`、`LimitedTime`），回滚行为为`EBlackboardRollbackPolicy`。 `TryGet<T>`/`Set<T>` 是类型严格的：存储为 `double` 的值必须读取为 `double`，否则会得到垃圾。

<a id="gameplay-tags-and-simulation-events"></a>
## 游戏标签和模拟事件

来自`MoverTypes.h`的原生标签：`Mover_IsOnGround`、`Mover_IsInAir`、`Mover_IsFalling`、`Mover_IsFlying`、`Mover_IsSwimming`、`Mover_IsCrouching`、`Mover_IsNavWalking`、 `Mover_AnimRootMotion`、`Mover_SkipAnimRootMotion`、`Mover_SkipVerticalAnimRootMotion`、`Mover_DisableLanding`。模式在活动时贡献其`GameplayTags`容器；分层移动和修饰符通过 `HasGameplayTag` / `GetGameplayTags` 覆盖起作用。外部代码添加带有 `AddGameplayTag`、`AddGameplayTags`、`RemoveGameplayTag`、`RemoveGameplayTags` 的松散标签，以及带有 `HasGameplayTag`、`HasGameplayTagInState`、`GetGameplayTags` 的查询。

模拟事件源自`FMoverSimulationEventData`：`FMovementModeChangedEventData`、`FTeleportSucceededEventData`、`FTeleportFailedEventData`（与`ETeleportFailureReason`）、`FMoverGameplayTagChangeEventData`。它们被分派给匹配的动态委托和仅限 C++ 的`OnPostSimEventReceived`。 `FMoverEventContext` 告诉您 `EventTimeMs`、`ServerFrame`、`bIsDuringResimulation` 和 `bIsCausedByRollback` — 对这些内容进行门控化妆品反应。

<a id="gravity-constraints-and-smoothing"></a>
## 重力、约束和平滑

```cpp
MoverComponent->SetGravityOverride(true, FVector(0.0, 0.0, -980.0));
const FVector Gravity = MoverComponent->GetGravityAcceleration();
const FVector Up      = MoverComponent->GetUpDirection();
const FQuat WorldToGravity = MoverComponent->GetWorldToGravityTransform();
MoverComponent->SetUpDirectionOverride(true, FVector::UpVector);
MoverComponent->SetPlanarConstraint(FPlanarConstraint());
```

`EMoverSmoothingMode` 是 `None` 或 `VisualComponentOffset`（默认值）。视觉平滑相对于运动根移动主要视觉组件，因此将其与 `SetPrimaryVisualComponent` / `GetPrimaryVisualComponent` 和 `SetBaseVisualComponentTransform` 配对。 `bSupportsKinematicBasedMovement` 驱动基于运动的Tick声，让Actor骑在移动平台上； `SetUseDeferredGroupMovement` / `IsUsingDeferredGroupMovement` 用转换延迟换取人群吞吐量，并需要 `s.GroupedComponentMovement.Enable`。

`bWarnOnExternalMovement` 记录模拟之外的物体移动Actor的时间； `bAcceptExternalMovement` 使下一个状态更新吸收这样的动作而不是对抗它。

<a id="debugging"></a>
## 调试

- **日志类别** `LogMover` (`MoverLog.h`)。
- **游戏调试器**：激活该工具并从数字键盘切换Mover类别； `gdt.*` 控制台命令更改选定的Actor。
- **控制台命令**带有前缀 `Mover.` 和 `mover.`。有用的：`Mover.LocalPlayer.ShowTrail`、`Mover.LocalPlayer.ShowTrajectory`、`Mover.LocalPlayer.ShowCorrections`、`mover.debug.ShowTeleportDiffs`、`mover.perf.SkipGenerateMoveIfOverridden`、`Mover.Input.CharacterDefaultInputsDecayAmountMultiplier`。
- **`UMoverDebugComponent`** (`Debug/MoverDebugComponent.h`) 记录运动历史：`SetHistoryTracking(float SecondsToTrack, float SamplesPerSecond)` 和 `GetPastTrajectory()`。
- **混沌可视化调试器**：`MoverCVDData` 模块在编译 CVD 支持时跟踪同步状态、活动分层移动和修改器。
- **`UMoverDeveloperSettings`**（`config = Engine`，显示为“Mover设置”）包含运行时旋钮，例如`MaxTimesToRefundSubstep`，可防止两种模式永远来回处理时间。

<a id="known-limitations-in-58"></a>
## 5.8 中的已知限制

从插件自述文件和标题中：

- 网络预测模拟在世界Tick组之前以固定顺序Tick，因此与其他系统的紧密Tick依赖性很难表达。
- 具有可变渲染速率的固定速率模拟需要`bEnableFixedTickSmoothing`加上`EMoverSmoothingMode::VisualComponentOffset`，否则运动看起来很粗糙。
- 前瞻性预测其他玩家的Pawn会错误预测方向变化和跳跃； `ENetworkLOD::Interpolated` 是模拟代理更安全的默认值。
- Blueprint覆盖不完整；有些工作仍然需要 C++。
- [DataAsset] 在水平放置的实例上替换`MovementModes`的条目可能会使Actor无法移动——更喜欢运行时注册或不受影响的默认值。
- 默认运动集假定胶囊状、水平对称的根部形状，尽管 `UMoverComponent` 本身并非如此。
- 每种类型仅支持一个移动修饰符，除非您覆盖 `Matches`。
- Mover不解决游戏能力系统同步问题； GAS 独立复制。
