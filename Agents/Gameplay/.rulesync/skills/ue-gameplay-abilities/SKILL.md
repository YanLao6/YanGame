---
name: ue-gameplay-abilities
description: >-
  在用 C++ 实现或调试游戏能力系统时使用 - 能力、效果、属性、提示和AbilitySystemComponent。当用户提及
  'GAS'、'UGameplayAbility'、'ActivateAbility'、'CommitAbility'、'UGameplayEffect'、'UAttributeSet'、'FGameplayAttributeData'、'AbilitySystemComponent'
  时也可使用， 'InitAbilityActorInfo'、'GiveAbility'、'TryActivateAbility'、'ability
  task'、'GameplayCue'、'cooldown'、'cost'、'buff'、'debuff'、 'damage execution' 或
  'ASC on
  PlayerState'。剪辑播放参见ue-animation-system；有关复制模式和预测，请参阅ue-networking-replication。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-gameplay-ability-system"></a>
# UE Gameplay Ability System

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

GAS 作为 `GameplayAbilities` 插件 (`Engine/Plugins/Runtime/GameplayAbilities`) 提供，它是生产就绪型的，不是实验性的。在`.uproject`中启用它，然后将`"GameplayAbilities"`、`"GameplayTags"`和`"GameplayTasks"`添加到模块的`Build.cs`中的`PublicDependencyModuleNames`。该技能涵盖`UAbilitySystemComponent`、`UGameplayAbility`、`UGameplayEffect`、`UAttributeSet`、`UAbilityTask`和游戏提示。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| ASC所在的地方、初始化顺序、重生、复制模式 | [ASC 所有权和初始化](#asc-ownership-and-initialization) |
| 编写能力、激活、成本、冷却时间、策略 | [游戏能力](#gameplay-abilities) |
| 等待蒙太奇、事件、定位、计时器、Tag查询 | [能力任务](#ability-tasks) |
| 伤害、增益、叠加、处决、免疫、GE 组件 | [游戏效果](#gameplay-effects) |
| 生命值/法力浮动、限制、属性复制 | [属性集](#attribute-sets) |
| 阻止、授予或取消能力的Tag；LooseTag | [GAS中的Tag](#tags-in-gas) |
| 粒子、声音、撞击影响、提示通知类 | [游戏提示](#gameplay-cues) |
| 提示扫描路径、全局曲线表、项目配置 | [项目设置](#project-settings) |

<a id="gas-architecture"></a>
## GAS 架构

| 支柱|类 |标题|目的|
|---|---|---|---|
| 组件| `UAbilitySystemComponent` | `AbilitySystemComponent.h` |拥有能力、效果、属性、Tag|
| 能力| `UGameplayAbility` | `Abilities/GameplayAbility.h` |激活后会发生什么 |
| 效果| `UGameplayEffect` | `GameplayEffect.h` |数据驱动的属性突变 |
| 属性| `UAttributeSet` | `AttributeSet.h` |复制`FGameplayAttributeData`统计数据|
| 任务 | `UAbilityTask` | `Abilities/Tasks/AbilityTask.h` |能力中的潜在步骤 |

游戏Tag贯穿所有内容，如要求、资助和阻碍。

<a id="asc-ownership-and-initialization"></a>
## ASC 所有权和初始化

| 业主|当 |笔记|
|---|---|---|
| `APlayerState` |网络玩家角色| ASC 在Pawn死亡后幸存；使用`Mixed`复制 |
| `APawn` / `ACharacter` | AI，单人 |最简单；如果Pawn拥有的 ASC 需要所有客户的完整数据，请使用 `Minimal` 代替 AI、`Full` |

每个拥有或公开 ASC 的Actor都实现`IAbilitySystemInterface`：

```cpp
// MyCharacter.h
#pragma once

#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "MyCharacter.generated.h"

#define UE_API MYGAME_API

class UAbilitySystemComponent;

UCLASS(MinimalAPI)
class AMyCharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    UE_API AMyCharacter();

    UE_API virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "GAS")
    TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;
};

#undef UE_API
```

```cpp
// MyCharacter.cpp
#include "MyCharacter.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyCharacter)

AMyCharacter::AMyCharacter()
{
    AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
    AbilitySystemComponent->SetIsReplicated(true);
    AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);
}

UAbilitySystemComponent* AMyCharacter::GetAbilitySystemComponent() const
{
    return AbilitySystemComponent;
}
```

`InitAbilityActorInfo(OwnerActor, AvatarActor)` 必须在**服务器和客户端上运行。对于Pawn拥有的ASC，即`BeginPlay`和`(this, this)`。对于PlayerState拥有的ASC，它在服务器上是`PossessedBy`，在客户端上是`OnRep_PlayerState`，以及`(PlayerState, Character)`。完整的双路径代码、重生处理和AI变体位于[gas-setup-patterns.md](references/gas-setup-patterns.md)中。

| `EGameplayEffectReplicationMode` |对模拟代理的影响 |
|---|---|
| `Minimal` |无GE复制；仅最小Tag/提示数据。 AI 和非玩家Actor |
| `Mixed` |拥有连接的完整 GE，对其他人来说最少。玩家角色|
| `Full` |每个 GE 都会复制到每个客户 |

`Mixed` 将完整的 GE 数据发送到拥有 ASC 的所有者 actor (`GameplayEffect.cpp:5240`) 的连接，因此它适用于 PlayerState 拥有的 ASC 以及 pawn 拥有的 ASC 一次 PlayerController拥有Pawn。选择 `Full` 而不是 `Mixed` 是一项带宽决策，而不是正确性决策。 `Minimal` 不适用于玩家拥有的 ASCs (`AbilitySystemComponent.h:83`)。请参阅`ue-networking-replication`了解每种模式的线路成本。

<a id="gameplay-abilities"></a>
## Gameplay Ability

```cpp
// MyFireballAbility.h
#pragma once

#include "Abilities/GameplayAbility.h"
#include "MyFireballAbility.generated.h"

#define UE_API MYGAME_API

class UGameplayEffect;

UCLASS(MinimalAPI)
class UMyFireballAbility : public UGameplayAbility
{
    GENERATED_BODY()

public:
    UE_API UMyFireballAbility();

    UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo* ActorInfo,
        const FGameplayTagContainer* SourceTags = nullptr,
        const FGameplayTagContainer* TargetTags = nullptr,
        OUT FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;

    UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo* ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        const FGameplayEventData* TriggerEventData) override;

    UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo* ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        bool bReplicateEndAbility, bool bWasCancelled) override;

    UE_API virtual void CancelAbility(const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo* ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        bool bReplicateCancelAbility) override;

protected:
    UPROPERTY(EditDefaultsOnly, Category = "GAS")
    TSubclassOf<UGameplayEffect> DamageEffect;
};

#undef UE_API
```

构造函数设置策略和能力自己的Tag：

```cpp
// MyFireballAbility.cpp
#include "MyFireballAbility.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyFireballAbility)

UMyFireballAbility::UMyFireballAbility()
{
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ClientOrServer;

    FGameplayTagContainer Tags;
    Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Skill.Fireball")));
    SetAssetTags(Tags);

    ActivationOwnedTags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Active.Casting")));
    ActivationBlockedTags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("State.Stunned")));
    CancelAbilitiesWithTag.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Active.Melee")));
}
```

`SetAssetTags` 仅限构造函数；使用 `GetAssetTags()` 读回它们。

| 枚举 |价值观 |使用 |
|---|---|---|
| `EGameplayAbilityInstancingPolicy` | `InstancedPerActor`、`InstancedPerExecution` | `InstancedPerActor` 为默认选择；当多个副本可能同时运行时的每次执行 |
| `EGameplayAbilityNetExecutionPolicy` | `LocalPredicted`、`LocalOnly`、`ServerInitiated`、`ServerOnly` | `LocalPredicted` 反应灵敏的玩家能力 |
| `EGameplayAbilityNetSecurityPolicy` | `ClientOrServer`、`ServerOnlyExecution`、`ServerOnlyTermination`、`ServerOnly` |拒绝服务器应拥有的客户端请求 |

```cpp
void UMyFireballAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo* ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const FGameplayEventData* TriggerEventData)
{
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    // CommitAbility applies cost and cooldown; it fails if either cannot be paid.
    if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
    {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    const FGameplayEffectSpecHandle Spec =
        MakeOutgoingGameplayEffectSpec(DamageEffect, GetAbilityLevel());
    const FGameplayAbilityTargetDataHandle TargetData =
        UAbilitySystemBlueprintLibrary::AbilityTargetDataFromActor(ActorInfo->AvatarActor.Get());

    ApplyGameplayEffectSpecToTarget(Handle, ActorInfo, ActivationInfo, Spec, TargetData);
    EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}
```

当两半必须在不同时间发生时，分割提交：`CommitAbilityCost(Handle, ActorInfo, ActivationInfo)`和`CommitAbilityCooldown(Handle, ActorInfo, ActivationInfo, ForceCooldown)`——注意冷却过载需要额外的`const bool ForceCooldown`。

在实例化能力中，`GetAbilitySystemComponentFromActorInfo_Ensured()`返回ASC并记录一个确保，而不是在未设置Actor信息时崩溃。

从服务器授予并激活：

```cpp
const FGameplayAbilitySpecHandle Handle =
    ASC->GiveAbility(FGameplayAbilitySpec(UMyFireballAbility::StaticClass(), 1));

ASC->TryActivateAbility(Handle);
ASC->TryActivateAbilityByClass(UMyFireballAbility::StaticClass());
ASC->TryActivateAbilitiesByTag(
    FGameplayTagContainer(FGameplayTag::RequestGameplayTag(TEXT("Ability.Skill.Fireball"))));
ASC->ClearAbility(Handle);
```

<a id="ability-tasks"></a>
## Ability Task

能力任务使能力跨越框架。模式始终是：静态工厂→绑定委托→`ReadyForActivation()`（继承自`UGameplayTask`）。任务委托是动态的，因此每个处理程序都需要`UFUNCTION()`：

```cpp
// In the ability's header:
UFUNCTION()
void HandleMontageCompleted();

UFUNCTION()
void HandleMontageInterrupted();
```

```cpp
#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"

UAbilityTask_PlayMontageAndWait* Task =
    UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
        this, NAME_None, AttackMontage, 1.f);
Task->OnCompleted.AddDynamic(this, &UMyFireballAbility::HandleMontageCompleted);
Task->OnInterrupted.AddDynamic(this, &UMyFireballAbility::HandleMontageInterrupted);
Task->ReadyForActivation();
```

| 任务|等待|
|---|---|
| `UAbilityTask_PlayMontageAndWait` | `UAnimMontage` 用于完成、混合、中断或取消 |
| `UAbilityTask_PlayAnimAndWait` |将原始 `UAnimSequence` 播放到插槽中，用于链接的动画层 |
| `UAbilityTask_WaitGameplayEvent` |发送到ASC的游戏事件Tag（动画通知、命中判定）|
| `UAbilityTask_WaitDelay` |固定秒数 |
| `UAbilityTask_WaitTargetData` |确认目标的`AGameplayAbilityTargetActor` |
| `UAbilityTask_WaitAttributeChange` / `...ChangeThreshold` |更改或交叉比较的属性 |
| `UAbilityTask_WaitGameplayTagQuery` |目标Tag上的 `FGameplayTagQuery` 变为 true 或 false |
| `UAbilityTask_WaitGameplayTagCountChanged` | ASC 上要更改的一个Tag的计数 |
| `UAbilityTask_WaitGameplayEffectApplied_Self` / `_Target` |符合Tag要求的 GE（或通过 `_Query` 工厂提供的 `FGameplayTagQuery`）|

完整的工厂签名、委托名称、自定义任务模板和任务陷阱位于[ability-task-reference.md](references/ability-task-reference.md)。

<a id="gameplay-effects"></a>
## Gameplay Effect

Data Drive Blueprint，一般在编辑器中配置，而不是继承c++

| `EGameplayEffectDurationType` |行为 |
|---|---|
| `Instant` |针对 **base** 值执行一次；火灾`PostGameplayEffectExecute` |
| `HasDuration` |聚合到 **当前** 值 `DurationMagnitude` 秒 |
| `Infinite` |聚合直到明确删除 |

```cpp
const FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
const FGameplayEffectSpecHandle Spec =
    ASC->MakeOutgoingSpec(UMyDamageEffect::StaticClass(), Level, Ctx);

Spec.Data->SetSetByCallerMagnitude(
    FGameplayTag::RequestGameplayTag(TEXT("SetByCaller.Damage")), 75.f);

ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
ASC->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), TargetASC);

ASC->RemoveActiveGameplayEffect(ActiveHandle);
ASC->RemoveActiveGameplayEffectBySourceEffect(UMyDamageEffect::StaticClass(), nullptr);
```

修饰符操作位于`EGameplayModOp`（命名空间枚举，因此值为`TEnumAsByte<EGameplayModOp::Type>`）。聚合方程为
`((BaseValue + AddBase) * MultiplyAdditive / DivideAdditive * MultiplyCompound) + AddFinal`。

| 价值|意义|
|---|---|
| `AddBase` |在其他任何事情之前添加到基础 |
| `MultiplyAdditive` |乘数相加，然后乘以运行结果 |
| `DivideAdditive` |除数相加，然后除以运行结果 |
| `MultiplyCompound` |乘以运行结果，与其他化合物复合 |
| `AddFinal` |所有乘法后相加 |
| `Override` |替换计算值 |

曾经是 `UGameplayEffect` 上的整体属性的行为现在位于 `GameplayEffectComponents/` 下的 `UGameplayEffectComponent` 子类中。堆叠、幅度计算、`UGameplayEffectExecutionCalculation`、周期性效应、抗扰度、查询、生命周期委托和完整组件列表都在[gameplay-effect-reference.md](references/gameplay-effect-reference.md)中。

<a id="attribute-sets"></a>
## AttributeSet

```cpp
// MyHealthSet.h
#pragma once

#include "AttributeSet.h"
#include "AbilitySystemComponent.h"
#include "MyHealthSet.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyHealthSet : public UAttributeSet
{
    GENERATED_BODY()

public:
    UE_API UMyHealthSet();

    UE_API virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) override;
    UE_API virtual void PostGameplayEffectExecute(const struct FGameplayEffectModCallbackData& Data) override;
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Health, Category = "Health")
    FGameplayAttributeData Health;
    ATTRIBUTE_ACCESSORS_BASIC(UMyHealthSet, Health)

    UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxHealth, Category = "Health")
    FGameplayAttributeData MaxHealth;
    ATTRIBUTE_ACCESSORS_BASIC(UMyHealthSet, MaxHealth)

protected:
    UFUNCTION()
    UE_API void OnRep_Health(const FGameplayAttributeData& OldHealth);

    UFUNCTION()
    UE_API void OnRep_MaxHealth(const FGameplayAttributeData& OldMaxHealth);
};

#undef UE_API
```

`ATTRIBUTE_ACCESSORS_BASIC` 生成 `GetHealthAttribute()`、`GetHealth()`、`SetHealth()` 和 `InitHealth()`。需要额外访问器的项目定义自己的宏链接 `GAMEPLAYATTRIBUTE_PROPERTY_GETTER`、`GAMEPLAYATTRIBUTE_VALUE_GETTER`、`GAMEPLAYATTRIBUTE_VALUE_SETTER` 和 `GAMEPLAYATTRIBUTE_VALUE_INITTER`。

每个`OnRep_`主体都是一个`GAMEPLAYATTRIBUTE_REPNOTIFY(UMyHealthSet, Health, OldHealth)`调用，每个属性都需要一个`DOREPLIFETIME_CONDITION_NOTIFY(UMyHealthSet, Health, COND_None, REPNOTIFY_Always)`行。带夹紧功能的完整`.cpp`位于[gas-setup-patterns.md](references/gas-setup-patterns.md#attributeset-implementation)。

| 钩|火灾|用于|
|---|---|---|
| `PreAttributeChange` |每次重新计算当前值 |仅钳位当前值 |
| `PreAttributeBaseChange` |在写入基值之前 (`const`) |钳位基准值|
| `PostGameplayEffectExecute` |在瞬时 GE 或周期性 GE 的一个周期之后，写入基值 |死亡、命中反应、游戏事件 |
| `PostAttributeChange` |当前值更改后 |对派生状态做出反应 |

Register and Read：

```cpp
// Constructor of the ASC owner — the ASC finds subobject attribute sets automatically:
HealthSet = CreateDefaultSubobject<UMyHealthSet>(TEXT("HealthSet"));

// Runtime, authority only:
UMyHealthSet* NewSet = NewObject<UMyHealthSet>(this);
ASC->AddSpawnedAttribute(NewSet);

const float CurrentHealth = ASC->GetNumericAttribute(UMyHealthSet::GetHealthAttribute());
```

一个ASC可以托管多个`UAttributeSet`子类，但每个类只能有一个实例。

<a id="tags-in-gas"></a>
## GAS Tag

Tag定义（原生Tag宏、`.ini`Tag源）、容器匹配和`FGameplayTagQuery`语义属于`ue-gameplay-tags-messaging`。 GAS 特有的内容：

```cpp
// On the ability CDO (constructor): tags granted while the ability runs, and the gates.
ActivationOwnedTags.AddTag(CastingTag);
ActivationRequiredTags.AddTag(WeaponEquippedTag);
ActivationBlockedTags.AddTag(StunnedTag);
BlockAbilitiesWithTag.AddTag(MeleeTag);
CancelAbilitiesWithTag.AddTag(ChannelTag);

// On the ASC: query and react.
ASC->HasMatchingGameplayTag(StunnedTag);
const FGameplayTagContainer& Owned = ASC->GetOwnedGameplayTags();
ASC->RegisterGameplayTagEvent(StunnedTag, EGameplayTagEventType::NewOrRemoved)
    .AddUObject(this, &AMyCharacter::HandleStunnedTagChanged);
```

回调被声明为`void HandleStunnedTagChanged(const FGameplayTag Tag, int32 NewCount);`并且不需要`UFUNCTION()`——Tag事件是普通的多播委托。

LooseTag是直接设置的，而不是通过 GE。第三个参数选择Tag的复制方式：

```cpp
ASC->AddLooseGameplayTag(StunnedTag);                                              // local only
ASC->AddLooseGameplayTag(BuffedTag, 1, EGameplayTagReplicationState::TagOnly);     // tag to all
ASC->AddLooseGameplayTag(BuffedTag, 1, EGameplayTagReplicationState::CountToOwner);// + count to owner
ASC->RemoveLooseGameplayTag(BuffedTag, 1, EGameplayTagReplicationState::TagOnly);
ASC->SetLooseGameplayTagCount(BuffedTag, 3, EGameplayTagReplicationState::TagAndCountToAll);
```

`EGameplayTagReplicationState` 值：`None`、`SimulatedTagOnly`、`TagOnly`、`CountToOwner`、`TagAndCountToAll`。必须在服务器上添加除 `None` 之外的任何内容。

<a id="gameplay-cues"></a>
## Gameplay Cue

提示只是装饰性的。Tag前缀`GameplayCue.`； GE 通过其 `GameplayCues` 数组触发它们，或者代码直接触发它们：

```cpp
ASC->ExecuteGameplayCue(HitCueTag, ASC->MakeEffectContext());   // one-shot
ASC->AddGameplayCue(BuffCueTag);                                // persistent
ASC->RemoveGameplayCue(BuffCueTag);
const bool bActive = ASC->IsGameplayCueActive(BuffCueTag);
```

| 类 |基地|覆盖 |使用 |
|---|---|---|---|
| `UGameplayCueNotify_Static` | `UObject` | `OnExecute_Implementation` |没有生成Actor的突发提示 |
| `UGameplayCueNotify_Burst` | `UGameplayCueNotify_Static` |数据驱动的突发效果|一次性粒子/声音，无需代码 |
| `UGameplayCueNotify_HitImpact` | `UGameplayCueNotify_Static` |数据驱动的影响力|表面型冲击 |
| `AGameplayCueNotify_Actor` | `AActor` | `OnActive_`/`WhileActive_`/`OnRemove_Implementation` |持续提示需要Actor|
| `AGameplayCueNotify_BurstLatent` | `AGameplayCueNotify_Actor` |数据驱动的突发效果|爆发必须催生Actor|
| `AGameplayCueNotify_Looping` | `AGameplayCueNotify_Actor` |数据驱动的循环效果|循环光环和通道|

```cpp
// MyHitCue.h
#pragma once

#include "GameplayCueNotify_Static.h"
#include "MyHitCue.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyHitCue : public UGameplayCueNotify_Static
{
    GENERATED_BODY()

public:
    UE_API virtual bool OnExecute_Implementation(AActor* MyTarget,
        const FGameplayCueParameters& Parameters) const override;
};

#undef UE_API
```

`UGameplayCueManager` 在项目设置中配置的扫描路径下发现提示资源。

<a id="project-settings"></a>
## Project Seetting

GAS配置是`UDeveloperSettings`类：`UGameplayAbilitiesDeveloperSettings`（项目设置→游戏能力）。使用`GetDefault<UGameplayAbilitiesDeveloperSettings>()`阅读。值得注意的字段：`GameplayCueNotifyPaths`、`ReplicateActivationOwnedTags`、`bAllowGameplayModEvaluationChannels`，以及全局曲线/属性表。运行时助手停留在 `UAbilitySystemGlobals`（`GetGameplayCueNotifyPaths()`、`AddGameplayCueNotifyPath()`、`GetAttributeSetInitter()`）。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `AGameplayCueNotify_Static` | `UGameplayCueNotify_Static`（`UObject`）|阶级从来不存在； `GameplayCueNotify_Static.h:19` |
| `EGameplayModOp::Multiplicative` | `EGameplayModOp::MultiplyAdditive`（旧别名拼写为`Multiplicitive`）| `GameplayEffectTypes.h:112-148` |
| `EGameplayModOp::Additive` / `Division` | `AddBase` / `DivideAdditive` |隐藏的向后兼容别名，`GameplayEffectTypes.h:141-143` |
| `EGameplayAbilityInstancingPolicy::NonInstanced` | `InstancedPerActor` | `UE_DEPRECATED_FORGAME(5.5)` 于 `Abilities/GameplayAbilityTypes.h:46` |
| `UGameplayAbility::AbilityTags` | `GetAssetTags()` / `SetAssetTags()` | `UE_DEPRECATED_FORGAME(5.5)` 于 `Abilities/GameplayAbility.h:474` |
| `GetAbilitySystemComponentFromActorInfo_Checked()` | `GetAbilitySystemComponentFromActorInfo_Ensured()` | `UE_DEPRECATED(5.5)` 于 `Abilities/GameplayAbility.h:168` |
| `NetUpdateFrequency` Actor的分配 | `SetNetUpdateFrequency(100.f)` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h:903` |
| `UGameplayEffect::StackingType`（公众阅读）| `GetStackingType()` | `UE_DEPRECATED(5.7)` 于 `GameplayEffect.h:2407` |
| `UGameplayEffect::GrantedApplicationImmunityTags` | `UImmunityGameplayEffectComponent` | `UE_DEPRECATED(5.3)` 于 `GameplayEffect.h:2379` |
| `AddReplicatedLooseGameplayTag` | `AddLooseGameplayTag(Tag, Count, EGameplayTagReplicationState::CountToOwner)`（弃用消息的替换；`TagOnly`，如果没有客户端需要计数）|删除函数（5.8 中无声明）；支持`ReplicatedLooseTags`成员是`UE_DEPRECATED(5.7)`在`AbilitySystemComponent.h:1941`|
| `FGameplayAbilitySpec::DynamicAbilityTags` | `GetDynamicSpecSourceTags()` | `UE_DEPRECATED(5.5)` 于 `GameplayAbilitySpec.h:242` |
| `UAbilitySystemBlueprintLibrary::MakeSpecHandle` | `MakeSpecHandleByClass` | `UE_DEPRECATED(5.5)` 于 `AbilitySystemBlueprintLibrary.h:249` |
| `UAbilitySystemGlobals` 配置成员 | `GetDefault<UGameplayAbilitiesDeveloperSettings>()` | `UE_DEPRECATED(5.5)` 贯穿`AbilitySystemGlobals.h` |
| `FGameplayEffectSpec::GetModifierMagnitude(ModifierIdx, bFactorInStackCount)` | `GetModifierMagnitude(int32 ModifierIdx)` | `UE_DEPRECATED(5.6)` 于 `GameplayEffect.h:1153` |
| `FActiveGameplayEffectHandle(int32)`、`ResetGlobalHandleMap()`、`RemoveFromGlobalMap()` | `FActiveGameplayEffectHandle::GenerateNewHandle()`或`GetInstantExecutedHandle()`；全球地图不见了| `UE_DEPRECATED(5.8)` 于 `ActiveGameplayEffectHandle.h:30,66,69` |

<a id="common-mistakes"></a>
## 常见错误

**仅在 pawn 上实现 `IAbilitySystemInterface`：**当 ASC 存在于 PlayerState 上时，PlayerState 也必须实现该接口，否则 `UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent` 在所有者上失败。

**仅在服务器上调用`InitAbilityActorInfo`：**客户端也需要它。服务器路径为`PossessedBy`，客户端路径为`OnRep_PlayerState`。如果没有客户端调用，属性更改委托永远不会在所属客户端上触发。

**在初始化之前应用 GE：** 在 `InitAbilityActorInfo` 运行之前授予能力或应用效果会使 ASC 没有Actor信息，且属性集未注册。

**钳位在错误的钩子中：** `PreAttributeChange` 在每个聚合器重新计算时触发，因此它可能只钳位 `NewValue`。死亡、命中反应和游戏事件属于`PostGameplayEffectExecute`，它仅​​在执行时运行（即时 GE 和周期性Tick）。

**忘记`CommitAbility`：**该能力会运行，但不支付任何费用，也不会开始冷却。

**假设LooseTag复制：** `AddLooseGameplayTag(Tag)` 默认为 `EGameplayTagReplicationState::None`。从服务器传递`TagOnly`或`CountToOwner`，或通过GE授予Tag。

**堆栈默默地被限制：**超出`GetStackLimitCount()`的应用程序将被拒绝，不会出现错误。在假设堆栈落地之前检查`GetCurrentStackCount(Handle)`。

**无权限检查`BeginPlay`的启动效果：**迟加入者重新申请。门控每个`GiveAbility`，并在`HasAuthority()`后面启动GE。

**AI没有PlayerState：**将ASC放在AI字符上，调用`InitAbilityActorInfo(this, this)`并设置`Minimal`复制。

**LocalPredicted 能力的“时长窗口”由双端各自计时并结束：**客户端先 `K2_EndAbility` 会向服务器发 `ServerEndAbility`，服务器窗口尚未到点便把它判为取消（表现：台词喊完、技能却失败）。规则：①只让 Authority 计时并调用 `K2_EndAbility`，客户端仅表现；②用世界时间差（`World->GetTimeSeconds() - StartTime >= Duration`）判定，不要在 `WaitDelay` 轮询里 `Elapsed += Interval`（81 次轮询曾漂移约 +0.65s）；③把“被中止”日志提升为 Warning 并打印判定状态。参考 `UGameplayAbility_PreDomainExpansion::HasPreparationWindowElapsed`。

<a id="related-skills"></a>
## 相关技能

- `ue-gameplay-tags-messaging` — Tag定义（原生Tag宏、ini Tag源）、容器、`FGameplayTagQuery` 和游戏消息传递
- `ue-networking-replication` — `DOREPLIFETIME` 变体、RPC、预测密钥、推送模型
- `ue-animation-system` — 蒙太奇资源、蒙太奇能力任务驱动的通知和插槽
- `ue-character-movement` — 根运动能力任务操纵的移动模式
- `ue-cpp-foundations` — `UPROPERTY`/`UFUNCTION` 说明符、委托、`TSubclassOf`、子系统
- `ue-data-assets-tables` — `UCurveTable` 和 `UDataTable` 属性初始化背后的资产和 `FScalableFloat`
- `ue-state-trees` — 运行状态树任务的能力
- `ue-actor-component-architecture` — 组件创建、子对象注册、子对象复制
- `ue-gameplay-framework` — PlayerState 和 Pawn 生命周期，以及无 GAS 的损坏（`TakeDamage`、`UDamageType`）
- `ue-input-system` — 绑定到能力输入 ID 的增强输入操作
- `ue-game-features` — 从游戏功能插件中授予能力和属性集
- `ue-niagara-effects` — Niagara 系统、用户参数、数据接口和数据通道
- `ue-ui-umg-slate` — UMG 小部件、Slate、通用 UI 和 MVVM
