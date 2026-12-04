---
name: ue-targeting-system
description: >-
  在编写、配置或调试基于虚幻引擎
  TargetingSystem（GameplayTargetingSystem）插件的目标选取、过滤与排序管线时使用：范围检测（AOE）、射线/扫掠检测（Trace）、多阶段筛选与加权排序、同步与异步时间片执行、GAS
  技能目标选取（UAbilityTask_PerformTargeting）、蓝图异步节点（UAsyncAction_PerformTargeting）、自定义
  DataStore 及[Code] 碰撞忽略覆写。当用户提及
  'TargetingSystem'、'GameplayTargetingSystem'、'UTargetingSubsystem'、'UTargetingPreset'、'UTargetingTask'、'FTargetingRequestHandle'、'FTargetingSourceContext'、'FTargetingTaskSet'、'FTargetingDefaultResultsSet'、'UTargetingSelectionTask_AOE'、'UTargetingSelectionTask_Trace'、'UTargetingSelectionTask_SourceActor'、'UTargetingFilterTask_ActorClass'、'UTargetingFilterTask_BasicFilterTemplate'、'UTargetingSortTask_Base'、'UTargetingFilterTask_SortByDistance'、'USimpleTargetingSelectionTask'、'USimpleTargetingFilterTask'、'USimpleTargetingSortTask'、'UAbilityTask_PerformTargeting'、'UAsyncAction_PerformTargeting'、'TTargetingDataStore'
  或 'FCollisionQueryTaskData' 时也可使用。GAS 能力与效果参见
  ue-gameplay-abilities；底层碰撞与场景查询参见 ue-actor-component-architecture；多人复制与 RPC
  机制参见 ue-networking-replication。
targets:
  - '*'
claudecode:
  metadata:
    version: 1.0.0
    engine: '5.8'
---
# UE Targeting System (GameplayTargetingSystem)

目标引擎：**UE 5.8**。

## 设计理念

它的核心思想是：将"寻找目标"这一行为抽象为一条可配置的任务管线（Task Pipeline），由 Selection（选取）→ Filter（过滤）→ Sort（排序） 三类任务组成，通过数据资产（DataAsset）驱动，无需编写硬编码的碰撞查询逻辑。
同时TargetingSystem还支持了异步的查询，对于性能优化也很有利。

## 整体架构概览

TargetingSystem 的设计大致如下：
- 通过 UTargetingPreset 数据资产作为一个独立的目标检测规则，如角色的攻击判定。配置检测流程TargetingTasks
- TargetingTask为具体的目标选择逻辑，比如Overlap，Trace等，它大致可以分为选择，过滤，排序三种任务。可以自己实现对应的逻辑适配项目。比如玩家释放一个冲刺技能，目标是攻击距离最近的敌人。那对应的TargetingTask如下：
   1. SelectionTask选择一定范围内的actors
   2. FilterTask选择敌人的怪物作为目标，过滤掉其余的actors
   3. SortTask对目标候选进行排序，距离越近越优先。

目标检测的行为通过创建TargetingHandle在全局的DataStore中进行维护，不涉及Spawn任何的Actor
创建的TargetingHandle由TargetingSubsystem进行管理，负责调度执行具体的目标选择逻辑。支持同步和异步两种执行模式。
目标选择逻辑执行完后，通过Delegate回调给发起者，执行后续的逻辑。
