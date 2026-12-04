<a id="ability-task-reference"></a>
# Ability Task参考

内置 `UAbilityTask` 子类及其 5.8 工厂签名，以及自定义任务模板。
目标引擎：UE 5.8。头文件：`Abilities/Tasks/*.h`。

---

<a id="the-task-pattern"></a>

## 任务模式

1. 调用静态工厂（永远不要`NewObject`，也永远不要`new`）。
2. 绑定您关心的每个代表。
3. 调用 `ReadyForActivation()` — 继承自 `UGameplayTask`，未在 `UAbilityTask` 上声明。
4. 能力保持活跃；任务在其事件触发时回调。
5. 在回调中，运行后续逻辑，能力完成后调用`EndAbility`。

```cpp
// Declarations inside the ability class:
UFUNCTION()
void HandleMontageCompleted();

UFUNCTION()
void HandleMontageInterrupted();
```

```cpp
void UMyAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo* ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const FGameplayEventData* TriggerEventData)
{
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
    {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    UAbilityTask_PlayMontageAndWait* Task =
        UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
            this, NAME_None, AttackMontage, 1.f);

    Task->OnCompleted.AddDynamic(this, &UMyAbility::HandleMontageCompleted);
    Task->OnInterrupted.AddDynamic(this, &UMyAbility::HandleMontageInterrupted);
    Task->ReadyForActivation();
}

void UMyAbility::HandleMontageCompleted()
{
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}

void UMyAbility::HandleMontageInterrupted()
{
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
}
```

[Code] 委托绑定使用`AddDynamic`，因为Ability Task委托是`DECLARE_DYNAMIC_MULTICAST_DELEGATE`
类型，因此每个绑定函数都需要`UFUNCTION()`。下面的代码片段使用的处理程序是
在能力的标题中声明如下：

```cpp
UFUNCTION()
void HandleAttackHitEvent(FGameplayEventData Payload);

UFUNCTION()
void HandleDelayFinished();

UFUNCTION()
void HandleValidTargetData(const FGameplayAbilityTargetDataHandle& Data);

UFUNCTION()
void HandleTargetingCancelled(const FGameplayAbilityTargetDataHandle& Data);

UFUNCTION()
void HandleHealthChanged();

UFUNCTION()
void HandleHealthBelowThreshold(bool bMatchesComparison, float CurrentValue);

UFUNCTION()
void HandleEffectApplied(AActor* Source, FGameplayEffectSpecHandle SpecHandle,
    FActiveGameplayEffectHandle ActiveHandle);
```

---

<a id="uabilitytask_playmontageandwait"></a>
## UAbilityTask_PlayMontageAndWait

```cpp
#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"

UAbilityTask_PlayMontageAndWait* Task =
    UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
        this,          // OwningAbility
        NAME_None,     // TaskInstanceName
        AttackMontage, // UAnimMontage*
        1.f,           // Rate
        NAME_None,     // StartSection
        true,          // bStopWhenAbilityEnds
        1.f,           // AnimRootMotionTranslationScale
        0.f,           // StartTimeSeconds
        false);        // bAllowInterruptAfterBlendOut
Task->ReadyForActivation();
```

代表：`OnCompleted`、`OnBlendedIn`、`OnBlendOut`、`OnInterrupted`、`OnCancelled`、全部
`FMontageWaitSimpleDelegate`（无参数）。

`UAbilityTask_PlayAnimAndWait` 相当于在老虎机中播放的原始 `UAnimSequence`：
`CreatePlayAnimAndWaitProxy(OwningAbility, TaskInstanceName, AnimSequence, SlotName, BlendInTime, BlendOutTime, InPlayRate, StartTimeSeconds, bStopWhenAbilityEnds, AnimRootMotionTranslationScale, InPlayCount)`,
使用相同的代表集加上`OnBlendIn`。蒙太奇创作本身是`ue-animation-system`。

---

<a id="uabilitytask_waitgameplayevent"></a>
## UAbilityTask_WaitGameplayEvent

```cpp
#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"

UAbilityTask_WaitGameplayEvent* Task =
    UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(
        this,      // OwningAbility
        EventTag,  // FGameplayTag
        nullptr,   // OptionalExternalTarget
        true,      // OnlyTriggerOnce
        true);     // OnlyMatchExact
Task->EventReceived.AddDynamic(this, &UMyAbility::HandleAttackHitEvent);
Task->ReadyForActivation();
```

代表：`EventReceived(FGameplayEventData Payload)`。从动画通知或从发送事件
游戏代码：

```cpp
#include "AbilitySystemBlueprintLibrary.h"

FGameplayEventData EventData;
EventData.Instigator = GetOwner();
UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(GetOwner(), EventTag, EventData);
```

---

<a id="uabilitytask_waitdelay"></a>
## UAbilityTask_WaitDelay

```cpp
#include "Abilities/Tasks/AbilityTask_WaitDelay.h"

UAbilityTask_WaitDelay* Task = UAbilityTask_WaitDelay::WaitDelay(this, 2.f);
Task->OnFinish.AddDynamic(this, &UMyAbility::HandleDelayFinished);
Task->ReadyForActivation();
```

代表：`OnFinish()`。

---

<a id="uabilitytask_waittargetdata"></a>
## UAbilityTask_WaitTargetData

生成一个 `AGameplayAbilityTargetActor` 并返回一个 `FGameplayAbilityTargetDataHandle`。

```cpp
#include "Abilities/Tasks/AbilityTask_WaitTargetData.h"
#include "Abilities/GameplayAbilityTargetActor_SingleLineTrace.h"

UAbilityTask_WaitTargetData* Task =
    UAbilityTask_WaitTargetData::WaitTargetData(
        this,
        NAME_None,
        EGameplayTargetingConfirmation::Instant,
        AGameplayAbilityTargetActor_SingleLineTrace::StaticClass());
Task->ValidData.AddDynamic(this, &UMyAbility::HandleValidTargetData);
Task->Cancelled.AddDynamic(this, &UMyAbility::HandleTargetingCancelled);
Task->ReadyForActivation();
```

| `EGameplayTargetingConfirmation` |行为 |
|---|---|
| `Instant` |目标Actor产生数据后立即确认 |
| `UserConfirmed` |等待玩家的确认输入 |
| `Custom` |能力决定数据何时准备好 |
| `CustomMulti` |与`Custom`一样，但目标actor在产生数据后并没有被销毁 |

```cpp
void UMyAbility::HandleValidTargetData(const FGameplayAbilityTargetDataHandle& Data)
{
    const FGameplayEffectSpecHandle SpecHandle =
        MakeOutgoingGameplayEffectSpec(DamageEffect, GetAbilityLevel());
    ApplyGameplayEffectSpecToTarget(CurrentSpecHandle, CurrentActorInfo,
        CurrentActivationInfo, SpecHandle, Data);
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}
```

其他目标Actor：`AGameplayAbilityTargetActor_GroundTrace`、`..._Radius`、
`..._ActorPlacement`，`..._Trace`。

---

<a id="attribute-tasks"></a>
## Attribute Task

```cpp
#include "Abilities/Tasks/AbilityTask_WaitAttributeChange.h"

// Engine parameter names are WithSrcTag / WithoutSrcTag.
UAbilityTask_WaitAttributeChange* Task =
    UAbilityTask_WaitAttributeChange::WaitForAttributeChange(
        this,
        UMyHealthSet::GetHealthAttribute(),
        FGameplayTag(),
        FGameplayTag(),
        true);
Task->OnChange.AddDynamic(this, &UMyAbility::HandleHealthChanged);
Task->ReadyForActivation();
```

`WaitForAttributeChangeWithComparison(OwningAbility, InAttribute, InWithTag, InWithoutTag, InComparisonType, InComparisonValue, TriggerOnce, OptionalExternalOwner)`
添加对同一任务的比较。

```cpp
#include "Abilities/Tasks/AbilityTask_WaitAttributeChangeThreshold.h"

UAbilityTask_WaitAttributeChangeThreshold* Task =
    UAbilityTask_WaitAttributeChangeThreshold::WaitForAttributeChangeThreshold(
        this,
        UMyHealthSet::GetHealthAttribute(),
        EWaitAttributeChangeComparison::LessThan,
        30.f,
        false,
        nullptr);
Task->OnChange.AddDynamic(this, &UMyAbility::HandleHealthBelowThreshold);
Task->ReadyForActivation();
```

`EWaitAttributeChangeComparison`：`None`、`GreaterThan`、`LessThan`、`GreaterThanOrEqualTo`、
`LessThanOrEqualTo`、`NotEqualTo`、`ExactlyEqualTo`。阈值委托是
`OnChange(bool bMatchesComparison, float CurrentValue)`。
`UAbilityTask_WaitAttributeChangeRatioThreshold` 对于两个属性的比例也是如此。

---

<a id="effect-and-tag-tasks"></a>
## Effect and Tag Task

```cpp
#include "Abilities/Tasks/AbilityTask_WaitGameplayEffectApplied_Self.h"

FGameplayTargetDataFilterHandle SourceFilter;
FGameplayTagRequirements SourceTagRequirements;
FGameplayTagRequirements TargetTagRequirements;
FGameplayTagRequirements AssetTagRequirements;
FGameplayTagRequirements GrantedTagRequirements;

UAbilityTask_WaitGameplayEffectApplied_Self* Task =
    UAbilityTask_WaitGameplayEffectApplied_Self::WaitGameplayEffectAppliedToSelf(
        this,
        SourceFilter,
        SourceTagRequirements,
        TargetTagRequirements,
        AssetTagRequirements,
        GrantedTagRequirements,
        false,    // TriggerOnce
        nullptr,  // OptionalExternalOwner
        false);   // ListenForPeriodicEffect
Task->OnApplied.AddDynamic(this, &UMyAbility::HandleEffectApplied);
Task->ReadyForActivation();
```

`WaitGameplayEffectAppliedToSelf_Query` 采用四个 `FGameplayTagQuery` 值，而不是
`FGameplayTagRequirements` — 更具表现力，稍慢。 `UAbilityTask_WaitGameplayEffectApplied_Target`
镜像两个工厂的效果，此ASC适用于其他工厂。

```cpp
#include "Abilities/Tasks/AbilityTask_WaitGameplayTagQuery.h"

UAbilityTask_WaitGameplayTagQuery* Task =
    UAbilityTask_WaitGameplayTagQuery::WaitGameplayTagQuery(
        this,
        TagQuery,     // const FGameplayTagQuery
        nullptr,      // InOptionalExternalTarget
        EWaitGameplayTagQueryTriggerCondition::WhenTrue,
        false);       // bOnlyTriggerOnce
Task->ReadyForActivation();
```

`EWaitGameplayTagQueryTriggerCondition` 是`WhenTrue` 或`WhenFalse`。如果查询已经匹配
当任务激活时，它会立即广播。它的 `Triggered` 委托是 **受保护的**
会员，`TagCountChanged` 于 `UAbilityTask_WaitGameplayTagCountChanged`
(`WaitGameplayTagCountChange(OwningAbility, Tag, InOptionalExternalTarget)`)：[DataAsset] 将它们绑定
Blueprint，或[Code] 来自任务的子类。仅需要回调的纯 C++ 通常更好
由 `ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)` 提供服务。

`UAbilityTask_WaitGameplayTagAdded` 和 `UAbilityTask_WaitGameplayTagRemoved`，位于
`AbilityTask_WaitGameplayTag.h`，涵盖简单的添加/删除案例。

其他有用的任务：`UAbilityTask_WaitGameplayEffectRemoved`、`UAbilityTask_WaitGameplayEffectStackChange`、
`UAbilityTask_WaitGameplayEffectBlockedImmunity`、`UAbilityTask_WaitInputPress`、
`UAbilityTask_WaitInputRelease`、`UAbilityTask_WaitConfirmCancel`、`UAbilityTask_WaitMovementModeChange`、
`UAbilityTask_WaitOverlap`、`UAbilityTask_NetworkSyncPoint`、`UAbilityTask_Repeat`、
`UAbilityTask_SpawnActor`，以及根运动家族（`UAbilityTask_ApplyRootMotionConstantForce`，
`UAbilityTask_ApplyRootMotionJumpForce`、`UAbilityTask_ApplyRootMotionMoveToForce`、
`UAbilityTask_ApplyRootMotionMoveToActorForce`、`UAbilityTask_ApplyRootMotionRadialForce`）。

---

<a id="custom-ability-task"></a>
## [Code] 自定义Ability Task

```cpp
// MyAbilityTask_WaitInputRelease.h
#pragma once

#include "Abilities/Tasks/AbilityTask.h"
#include "MyAbilityTask_WaitInputRelease.generated.h"

#define UE_API MYGAME_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMyInputReleasedDelegate);

UCLASS(MinimalAPI)
class UMyAbilityTask_WaitInputRelease : public UAbilityTask
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category = "Ability|Tasks",
        meta = (HidePin = "OwningAbility", DefaultToSelf = "OwningAbility",
                BlueprintInternalUseOnly = "TRUE"))
    UE_API static UMyAbilityTask_WaitInputRelease* WaitInputRelease(UGameplayAbility* OwningAbility);

    UPROPERTY(BlueprintAssignable)
    FMyInputReleasedDelegate OnReleased;

    UE_API virtual void Activate() override;
    UE_API virtual void TickTask(float DeltaTime) override;
    UE_API virtual void OnDestroy(bool bInOwnerFinished) override;
};

#undef UE_API
```

```cpp
// MyAbilityTask_WaitInputRelease.cpp
#include "MyAbilityTask_WaitInputRelease.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyAbilityTask_WaitInputRelease)

UMyAbilityTask_WaitInputRelease* UMyAbilityTask_WaitInputRelease::WaitInputRelease(
    UGameplayAbility* OwningAbility)
{
    return NewAbilityTask<UMyAbilityTask_WaitInputRelease>(OwningAbility);
}

void UMyAbilityTask_WaitInputRelease::Activate()
{
    Super::Activate();
    bTickingTask = true;
}

void UMyAbilityTask_WaitInputRelease::TickTask(float DeltaTime)
{
    Super::TickTask(DeltaTime);

    if (!AbilitySystemComponent.IsValid())
    {
        return;
    }

    const FGameplayAbilitySpec* Spec =
        AbilitySystemComponent->FindAbilitySpecFromHandle(GetAbilitySpecHandle());
    if (Spec && !Spec->InputPressed)
    {
        if (ShouldBroadcastAbilityTaskDelegates())
        {
            OnReleased.Broadcast();
        }
        EndTask();
    }
}

void UMyAbilityTask_WaitInputRelease::OnDestroy(bool bInOwnerFinished)
{
    Super::OnDestroy(bInOwnerFinished);
}
```

[Code] `UAbilityTask` 上的 `AbilitySystemComponent` 是 `TWeakObjectPtr<UAbilitySystemComponent>`，所以总是
在取消引用之前检查`IsValid()`。 `UAbilityTask::NewTask` 被`static_assert` 屏蔽；
`NewAbilityTask<T>(OwningAbility, InstanceName)` 是唯一正确的工厂。

---

<a id="task-lifecycle"></a>
## 任务生命周期

```
ActivateAbility()
  └─ static factory              → task object created, not running
  └─ bind delegates
  └─ ReadyForActivation()        → UGameplayTask starts the task
        └─ Activate()            → task registers its listeners
              └─ event fires     → delegate broadcast
                    └─ EndAbility() or EndTask()
                          └─ OnDestroy() cleanup
```

---

<a id="common-task-mistakes"></a>
## 常见任务错误

**否 `ReadyForActivation()`:** 任务存在但从未运行，并且该能力会挂起直到出现问题
否则就结束了。

**在`ReadyForActivation()`之后绑定：**一些任务在`Activate()`内部广播（零长度
`WaitDelay`，标签查询已经为真）。先绑定。

[Code] **能力结束后的广播：** 用以下方式守护每一次广播
`ShouldBroadcastAbilityTaskDelegates()`。

[Code] **没有 `bTickingTask` 的勾选：** 除非 `Activate()` 设置，否则永远不会调用 `TickTask`
`bTickingTask = true`。

[Code] **在动态多播委托上绑定非`UFUNCTION`处理程序：** `AddDynamic`失败
如果回调未标记为`UFUNCTION()`，则运行时。

**删除任务：**永远不要`delete`任务。打电话给`EndTask()`，或者让`EndAbility`拆掉它。

**在 CDO 上运行的能力上勾选任务：** 使用 `InstancedPerActor` 或
`InstancedPerExecution` 因此任务有每个实例的状态可供使用。
