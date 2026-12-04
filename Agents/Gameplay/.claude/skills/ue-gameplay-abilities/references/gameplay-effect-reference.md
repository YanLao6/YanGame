<a id="gameplayeffect-reference"></a>
# GameplayEffect 参考

持续时间、修饰符、幅度计算、执行、堆叠、免疫、查询和
`UGameplayEffectComponent` 列表。目标引擎：UE 5.8。标题：`GameplayEffect.h`。

---

<a id="duration-policies-egameplayeffectdurationtype"></a>
## 持续时间策略 (`EGameplayEffectDurationType`)

| 价值|行为 |
|---|---|
| `Instant` |针对基值执行一次；永远不会进入活动容器 |
| `Infinite` |聚合到当前值，直到删除 |
| `HasDuration` |聚合 `DurationMagnitude` 秒，然后被删除 |

仅执行达到`UAttributeSet::PostGameplayEffectExecute`：`Instant`效果和每个周期
周期性效应（参见[周期性影响](#periodic-effects)）。非周期持续时间和无限
效果通过聚合器对当前值起作用，因此它们会在 `PreAttributeChange` 中出现。

---

<a id="modifier-operations-egameplaymodop"></a>
## 修改器操作（`EGameplayModOp`）

`EGameplayModOp` 是一个命名空间枚举：类型是`EGameplayModOp::Type`，存储的值是
`TEnumAsByte<EGameplayModOp::Type>`。聚合值应用为

```
((BaseValue + AddBase) * MultiplyAdditive / DivideAdditive * MultiplyCompound) + AddFinal
```

| 价值|效果|
|---|---|
| `EGameplayModOp::AddBase` |首先添加到基值 |
| `EGameplayModOp::MultiplyAdditive` |乘数相加，然后与运行结果相乘 |
| `EGameplayModOp::DivideAdditive` |将除数相加，然后除以运行结果 |
| `EGameplayModOp::MultiplyCompound` |乘以运行结果，复利|
| `EGameplayModOp::AddFinal` |所有乘法后相加 |
| `EGameplayModOp::Override` |替换计算值 |

`Additive`、`Multiplicitive`（引擎拼写）和 `Division` 仍然作为隐藏的向后兼容存在
`AddBase`、`MultiplyAdditive` 和 `DivideAdditive` 的别名。写出现代的名字。

---

<a id="magnitude-calculations-egameplayeffectmagnitudecalculation"></a>
## 幅度计算 (`EGameplayEffectMagnitudeCalculation`)

`ScalableFloat`、`AttributeBased`、`CustomCalculationClass`、`SetByCaller`。

<a id="scalablefloat"></a>
### ScalableFloat

`FScalableFloat`：常量，或在效果级别评估的 `UCurveTable` 行。

<a id="attributebased"></a>
### AttributeBased

从捕获的属性导出大小：
`(Coefficient * (PreMultiplyAdditiveValue + AttributeValue)) + PostMultiplyAdditiveValue`。

`EAttributeBasedFloatCalculationType` 选择读取哪个值：

| 价值|阅读 |
|---|---|
| `AttributeMagnitude` |最终评估值，包括活性调节剂|
| `AttributeBaseValue` |仅基础值 |
| `AttributeBonusMagnitude` |最后的负基数|
| `AttributeMagnitudeEvaluatedUpToChannel` |评估停止在选定的通道 |

<a id="customcalculationclass"></a>
### [Code] CustomCalculationClass

[Code] 下面的示例从战斗属性集中捕获两个属性，其声明方式与
`UMyHealthSet`: `ATTRIBUTE_ACCESSORS_BASIC(UMyCombatSet, AttackPower)` 生成
`static FGameplayAttribute GetAttackPowerAttribute();` 和 `ATTRIBUTE_ACCESSORS_BASIC(UMyCombatSet, Armor)`
生成`static FGameplayAttribute GetArmorAttribute();`。

```cpp
// MyDamageMagnitudeCalc.h
#pragma once

#include "GameplayModMagnitudeCalculation.h"
#include "MyDamageMagnitudeCalc.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyDamageMagnitudeCalc : public UGameplayModMagnitudeCalculation
{
    GENERATED_BODY()

public:
    UE_API UMyDamageMagnitudeCalc();

    UE_API virtual float CalculateBaseMagnitude_Implementation(const FGameplayEffectSpec& Spec) const override;

private:
    FGameplayEffectAttributeCaptureDefinition AttackPowerDef;
};

#undef UE_API
```

```cpp
// MyDamageMagnitudeCalc.cpp
#include "MyDamageMagnitudeCalc.h"
#include "MyCombatSet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyDamageMagnitudeCalc)

UMyDamageMagnitudeCalc::UMyDamageMagnitudeCalc()
{
    // Capture AttackPower from the source, evaluated at execution time rather than snapshotted.
    AttackPowerDef = FGameplayEffectAttributeCaptureDefinition(
        UMyCombatSet::GetAttackPowerAttribute(),
        EGameplayEffectAttributeCaptureSource::Source,
        false);

    RelevantAttributesToCapture.Add(AttackPowerDef);
}

float UMyDamageMagnitudeCalc::CalculateBaseMagnitude_Implementation(const FGameplayEffectSpec& Spec) const
{
    FAggregatorEvaluateParameters EvalParams;
    EvalParams.SourceTags = Spec.CapturedSourceTags.GetAggregatedTags();
    EvalParams.TargetTags = Spec.CapturedTargetTags.GetAggregatedTags();

    float AttackPower = 0.f;
    GetCapturedAttributeMagnitude(AttackPowerDef, Spec, EvalParams, AttackPower);

    return AttackPower * 1.5f;
}
```

[Code] `RelevantAttributesToCapture` 来自`UGameplayEffectCalculation`，必须填写
构造函数：捕获在创建规范时解析，而不是在计算运行时解析。

<a id="setbycaller"></a>
### SetByCaller

[DataAsset] GE 资产申报`DataTag`；[Code] 呼叫者提供号码：

```cpp
const FGameplayEffectSpecHandle SpecHandle =
    MakeOutgoingGameplayEffectSpec(DamageEffectClass, GetAbilityLevel());
SpecHandle.Data->SetSetByCallerMagnitude(
    FGameplayTag::RequestGameplayTag(TEXT("SetByCaller.Damage")), 75.f);
```

还有一个`FName`过载，`SetSetByCallerMagnitude(FName DataName, float Magnitude)`。

---

<a id="execution-calculations-ugameplayeffectexecutioncalculation"></a>
## [Code] 执行计算（`UGameplayEffectExecutionCalculation`）

每当效果执行时就会运行执行（即时效果和周期性效果的每个周期），并且可以从一个公式写入多个属性。

```cpp
// MyDamageExecution.h
#pragma once

#include "GameplayEffectExecutionCalculation.h"
#include "MyDamageExecution.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyDamageExecution : public UGameplayEffectExecutionCalculation
{
    GENERATED_BODY()

public:
    UE_API UMyDamageExecution();

    UE_API virtual void Execute_Implementation(
        const FGameplayEffectCustomExecutionParameters& ExecutionParams,
        FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const override;

private:
    FGameplayEffectAttributeCaptureDefinition AttackPowerDef;
    FGameplayEffectAttributeCaptureDefinition ArmorDef;
};

#undef UE_API
```

```cpp
// MyDamageExecution.cpp
#include "MyDamageExecution.h"
#include "MyCombatSet.h"
#include "MyHealthSet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyDamageExecution)

UMyDamageExecution::UMyDamageExecution()
{
    AttackPowerDef = FGameplayEffectAttributeCaptureDefinition(
        UMyCombatSet::GetAttackPowerAttribute(),
        EGameplayEffectAttributeCaptureSource::Source,
        true);

    ArmorDef = FGameplayEffectAttributeCaptureDefinition(
        UMyCombatSet::GetArmorAttribute(),
        EGameplayEffectAttributeCaptureSource::Target,
        false);

    RelevantAttributesToCapture.Add(AttackPowerDef);
    RelevantAttributesToCapture.Add(ArmorDef);
}

void UMyDamageExecution::Execute_Implementation(
    const FGameplayEffectCustomExecutionParameters& ExecutionParams,
    FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const
{
    const FGameplayEffectSpec& Spec = ExecutionParams.GetOwningSpec();

    FAggregatorEvaluateParameters EvalParams;
    EvalParams.SourceTags = Spec.CapturedSourceTags.GetAggregatedTags();
    EvalParams.TargetTags = Spec.CapturedTargetTags.GetAggregatedTags();

    float AttackPower = 0.f;
    ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(AttackPowerDef, EvalParams, AttackPower);

    float Armor = 0.f;
    ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(ArmorDef, EvalParams, Armor);

    const float Damage = FMath::Max(1.f, (AttackPower * 2.f) - Armor);

    OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(
        UMyHealthSet::GetHealthAttribute(),
        EGameplayModOp::AddBase,
        -Damage));
}
```

`FGameplayModifierEvaluatedData(Attribute, ModOp, Magnitude)` 可选第四个
`FActiveGameplayEffectHandle`。[DataAsset] 将执行类添加到GE资产的`Executions`数组中；它
替换需要多个输入的任何内容的每个修饰符设置。

---

<a id="stacking"></a>
## 堆叠

| `EGameplayEffectStackingType` |行为 |
|---|---|
| `None` |每个应用都是一个独立的主动效果 |
| `AggregateBySource` |每次申请一组堆栈 ASC |
| `AggregateByTarget` |目标上的一个堆栈组，由所有源共享 |

用`UGameplayEffect::GetStackingType()`阅读；公众`StackingType`会员即将前往
私人的。堆栈上限为`GetStackLimitCount()`（0 表示无限制）。

| `EGameplayEffectStackingDurationPolicy` |新堆栈上的行为 |
|---|---|
| `RefreshOnSuccessfulApplication` |持续时间重新开始 |
| `NeverRefresh` |持续时间保持首次应用时的状态 |
| `ExtendDuration` |新规格的持续时间将添加到剩余时间中 |

| `EGameplayEffectStackingExpirationPolicy` |持续时间结束时的行为 |
|---|---|
| `ClearEntireStack` |删除所有堆栈 |
| `RemoveSingleStackAndRefreshDuration` |移除一层，持续时间重新开始 |
| `RefreshDuration` |持续时间重新开始；删除必须明确 |

| `EGameplayEffectStackingPeriodPolicy` | 新增堆叠时周期计时器的行为 |
|---|---|
| `ResetOnSuccessfulApplication` |计时器在整个周期后重新启动 |
| `NeverReset` |计时器持续运行 |

```cpp
const int32 StackCount = ASC->GetCurrentStackCount(ActiveHandle);

const FGameplayEffectQuery Query = FGameplayEffectQuery::MakeQuery_MatchAllOwningTags(
    FGameplayTagContainer(PoisonTag));
const int32 TotalStacks = ASC->GetAggregatedStackCount(Query);

ASC->UpdateActiveGameplayEffectSetByCallerMagnitude(
    ActiveHandle,
    FGameplayTag::RequestGameplayTag(TEXT("SetByCaller.StackDamage")),
    NewDamageValue);
```

---

<a id="periodic-effects"></a>
## 周期性影响

[DataAsset] 在 GE 资产上设置：`DurationPolicy = HasDuration`、`DurationMagnitude` 为总时间，
`Period` 为间隔，`bExecutePeriodicEffectOnApplication` 为是否第一个刻度
立即起火。每个周期都会运行效果，就好像它是即时的一样，因此它会达到基值并且
调用`PostGameplayEffectExecute`。

```cpp
// Declaration in the listening class:
void HandlePeriodicEffectExecuted(UAbilitySystemComponent* Source,
    const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle);

// Binding (server side):
ASC->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddUObject(
    this, &AMyCharacter::HandlePeriodicEffectExecuted);
```

---

<a id="gameplayeffect-components"></a>
## [DataAsset] GameplayEffect 组件

[DataAsset] `UGameplayEffect` 行为存在于 `UGameplayEffectComponent` 子类中
`GameplayEffectComponents/`，添加到资产的`GEComponents`数组中：

| 组件|拥有 |
|---|---|
| [DataAsset] `UAbilitiesGameplayEffectComponent` |效果生效时授予的能力 |
| [DataAsset] `UAdditionalEffectsGameplayEffectComponent` |连锁效果：`OnApplicationGameplayEffects`（条件）和`OnComplete*`数组|
| [DataAsset] `UAssetTagsGameplayEffectComponent` |标识效果资产本身的标签 |
| [DataAsset] `UBlockAbilityTagsGameplayEffectComponent` |效果激活时技能标签被阻止 |
| [DataAsset] `UCancelAbilityTagsGameplayEffectComponent` |应用效果时取消技能 |
| [DataAsset] `UChanceToApplyGameplayEffectComponent` |概率门的应用 |
| [DataAsset] `UCustomCanApplyGameplayEffectComponent` |自定义`UGameplayEffectCustomApplicationRequirement`类|
| [DataAsset] `UImmunityGameplayEffectComponent` |阻止传入效果的查询 |
| [DataAsset] `URemoveOtherGameplayEffectComponent` |应用程序中删除的其他影响 |
| [DataAsset] `UTargetTagRequirementsGameplayEffectComponent` |目标上需要应用、保留或删除的标签 |
| [DataAsset] `UTargetTagsGameplayEffectComponent` |活动期间授予目标的标签 |

读取较旧的资产时，遗留的整体属性会映射到以下内容：授予标签
`UTargetTagsGameplayEffectComponent`，应用标签要求
`UTargetTagRequirementsGameplayEffectComponent`，免疫标签
`UImmunityGameplayEffectComponent`。

---

<a id="conditional-effects-fconditionalgameplayeffect"></a>
## 条件效果 (`FConditionalGameplayEffect`)

`FConditionalGameplayEffect`有`EffectClass`和`RequiredSourceTags`；它适用于相同的
当源标签匹配时，目标作为父效果。[DataAsset] 配置它通过
GE 资产上的`UAdditionalEffectsGameplayEffectComponent`。

---

<a id="immunity"></a>
## 免疫

[DataAsset] 将`UImmunityGameplayEffectComponent`添加到GE并配置其标签查询。虽然这种效果是
在ASC上处于活动状态，与查询匹配的传入效果将被拒绝并且ASC广播：

```cpp
// Declaration:
void HandleImmunityBlock(const FGameplayEffectSpec& BlockedSpec,
    const FActiveGameplayEffect* ImmunityEffect);

// Binding:
ASC->OnImmunityBlockGameplayEffectDelegate.AddUObject(this, &AMyCharacter::HandleImmunityBlock);
```

---

<a id="querying-and-removing-active-effects"></a>
## 查询和移除活跃效果

```cpp
FGameplayEffectQuery Query;
Query.EffectTagQuery = FGameplayTagQuery::MakeQuery_MatchAnyTags(
    FGameplayTagContainer(FGameplayTag::RequestGameplayTag(TEXT("Effect.Type.Buff"))));

const TArray<FActiveGameplayEffectHandle> Handles = ASC->GetActiveEffects(Query);
const TArray<float> Remaining = ASC->GetActiveEffectsTimeRemaining(Query);

ASC->RemoveActiveEffects(Query);
ASC->RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(SpeedBuffTag));
ASC->RemoveActiveEffectsWithSourceTags(FGameplayTagContainer(PoisonTag));
```

`FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags` 和 `MakeQuery_MatchAllOwningTags` 是
仅标记查询的便捷构造函数。

---

<a id="effect-lifecycle-delegates"></a>
## 效果生命周期委托

| ASC 上的代表 |火灾|
|---|---|
| `OnGameplayEffectAppliedDelegateToSelf` |任何应用于此ASC | 的效果
| `OnGameplayEffectAppliedDelegateToTarget` | ASC 对其他人有什么影响 |
| `OnActiveGameplayEffectAddedDelegateToSelf` |持续时间或无限效果进入活动容器 |
| `OnPeriodicGameplayEffectExecuteDelegateOnSelf` | ASC 上勾选了周期性效应 |
| `OnImmunityBlockGameplayEffectDelegate` |传入的效果被免疫阻止了 |

前四个是`FOnGameplayEffectAppliedDelegate`，一个三参数多播委托：
`(UAbilitySystemComponent* Source, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle)`。

删除是针对每个句柄的，而不是全局的：

```cpp
// Declaration:
void HandleEffectRemoved(const FGameplayEffectRemovalInfo& RemovalInfo);

// Binding, after the effect was applied:
if (FOnActiveGameplayEffectRemoved_Info* RemovalDelegate =
        ASC->OnGameplayEffectRemoved_InfoDelegate(ActiveHandle))
{
    RemovalDelegate->AddUObject(this, &AMyCharacter::HandleEffectRemoved);
}
```

`FGameplayEffectRemovalInfo`携带`bPrematureRemoval`、`bPredictionRejected`、`StackCount`、
`EffectContext`、`OwningASC` 和`const FActiveGameplayEffect* ActiveEffect`。
