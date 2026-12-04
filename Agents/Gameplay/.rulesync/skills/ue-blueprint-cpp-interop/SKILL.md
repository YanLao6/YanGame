---
name: ue-blueprint-cpp-interop
description: >-
  [Code] 将 C++ 暴露给 Blueprint 或从 C++ 调用 Blueprint
  时使用：UFUNCTION(BlueprintCallable)、BlueprintPure、BlueprintImplementableEvent、BlueprintNativeEvent、_Implementation、
  UBlueprintFunctionLibrary、WorldContext、DefaultToSelf、ExpandEnumAsExecs、DeterminesOutputType、Latent
  节点、FPendingLatentAction、FLatentActionInfo、UBlueprintAsyncActionBase、
  BlueprintAssignable、UINTERFACE、执行_、TScriptInterface、UENUM(BlueprintType)、CallInEditor、FindFunction、ProcessEvent。当用户提及
  'expose to Blueprint'、'custom Blueprint node'、'async Blueprint node' 或 'meta
  specifier' 时也可使用。有关反射和容器基础知识，请参阅ue-cpp-foundations；详细定制请参见ue-editor-tools。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-blueprint-c-interop"></a>
# UE Blueprint / C++ 互操作

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

[Code] 这项技能涵盖了本机代码和 Blueprint VM 之间的边界：哪些 `UFUNCTION`/`UPROPERTY` 说明符和 `meta=` 键生成哪些节点形状、函数库、Latent 节点和异步节点、Blueprint 可实现的接口，以及 C++ 如何回调到Blueprint 图。这里的所有东西都存在于`Core`、`CoreUObject`和`Engine`（`PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });`）；项目设置页面还需要`DeveloperSettings`。每个说明符的权威是 `Runtime/CoreUObject/Public/UObject/ObjectMacros.h` — 任何未在其 `UC`、`UI`、`UF`、`UP`、`US` 或 `UM` 枚举中声明的内容都不是说明符。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 使 C++ 函数在 Blueprint 中可调用或可重写 | [UFUNCTION 暴露](#ufunction-exposure) |
| 使数据在Blueprint、getter/setter 中可见或可编辑 | [UPROPERTY 暴露](#uproperty-exposure) |
| [Code] 静态助手，`WorldContext`，`DefaultToSelf` | [函数库](#function-libraries) |
| [Code] 具有稍后完成的执行引脚的节点（延迟式） | [Latent 节点](#latent-nodes) |
| [Code] 具有多个在事件发生时触发的输出执行引脚的节点 | [异步操作节点](#async-action-nodes) |
| [DataAsset] 接口Blueprint可以实现，`Execute_`，`TScriptInterface`| [Blueprint 接口](#blueprint-interfaces) |
| `UENUM`、`USTRUCT`，容器为 Blueprint 类型 | [Blueprint 中的枚举和结构](#enums-and-structs-in-blueprint) |
| `BlueprintAssignable` 事件，将 Blueprint 绑定到 C++ 委托 | [委托与事件](#delegates-and-events) |
| 从本机代码运行 Blueprint 逻辑，Blueprint 类 | [从原生代码调用Blueprint](#calling-blueprint-from-native-code) |
| 子系统、`UDeveloperSettings`、`Exec` 命令 | [Blueprint 中的子系统和设置](#subsystems-and-settings-in-blueprint) |
| 详细信息面板中的按钮，仅限编辑器操作 | [编辑器可调用函数](#editor-callable-functions) |

<a id="ufunction-exposure"></a>
## [Code] UFUNCTION 暴露

| 说明符 |节点形状| C++ 主体 |
|---|---|---|
| `BlueprintCallable` | Exec 引脚输入和输出 |你的|
| `BlueprintPure` |无执行引脚；意味着 `BlueprintCallable` |您的，无副作用 |
| [DataAsset] `BlueprintImplementableEvent` | Blueprint 实施的事件 | **无** — UHT 生成 thunk |
| [Code] [DataAsset] `BlueprintNativeEvent` | Blueprint 可能会覆盖的事件 |仅`Name_Implementation` |
| `BlueprintGetter` / `BlueprintSetter` |隐;通过属性到达|你的|
| `BlueprintAuthorityOnly` | Blueprint 在没有网络权限的情况下跳过调用（直接 C++ 调用仍然运行）|你的|
| `BlueprintCosmetic` | Blueprint 在专用服务器上跳过调用（直接 C++ 调用仍然运行）|你的|
| `BlueprintInternalUseOnly` |调色板中不提供；只有生成的节点才调用它 |你的|
| `CallInEditor` |详细信息面板上的按钮 |你的|
| `Exec` |控制台命令|你的|

`Category="A\|B"` 构建嵌套调色板类别。节点整形 `meta=` 键 — `DisplayName`、`ToolTip`、`Keywords`、`CompactNodeTitle`、`AdvancedDisplay`、`ReturnDisplayName`、`HidePin`、 `DeterminesOutputType`、`DynamicOutputParam`、`ArrayParm`、`ExpandEnumAsExecs`、`WorldContext`、`UnsafeDuringActorConstruction`、`DevelopmentOnly`、`BlueprintThreadSafe` 以及其余的 — 与标题引用一起列出[references/blueprint-meta-specifiers.md](references/blueprint-meta-specifiers.md#ufunction-meta-keys)。

```cpp
// MyActor.h
#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyActor.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI, Blueprintable)
class AMyActor : public AActor
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="MyGame|Combat", meta=(Keywords="damage hurt"))
    UE_API void ApplyDamage(float Amount);

    UFUNCTION(BlueprintPure, Category="MyGame|Combat", meta=(CompactNodeTitle="HP", ReturnDisplayName="Health"))
    UE_API float GetHealth() const;

    /** Blueprint supplies the whole body; C++ never defines this. */
    UFUNCTION(BlueprintImplementableEvent, Category="MyGame|Combat")
    UE_API void OnDamaged(float Amount);

    /** C++ supplies the default in OnDied_Implementation; Blueprint may override it. */
    UFUNCTION(BlueprintNativeEvent, Category="MyGame|Combat")
    UE_API void OnDied();
    UE_API virtual void OnDied_Implementation();

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="MyGame|Combat")
    void ResetOnServer() { Health = MaxHealth; }     // Blueprint calls skipped on clients

    UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="MyGame|FX")
    void PlayHitFlash() {}                           // Blueprint calls skipped on a dedicated server

    UFUNCTION(CallInEditor, Category="MyGame|Tools")
    void SnapToGround() {}                           // button in the Details panel

private:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="MyGame|Combat", meta=(AllowPrivateAccess="true", ClampMin="0.0"))
    float Health = 100.f;

    float MaxHealth = 100.f;
};

#undef UE_API
```

```cpp
// MyActor.cpp
#include "MyActor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyActor)

void AMyActor::ApplyDamage(float Amount)
{
    Health = FMath::Max(0.f, Health - Amount);
    OnDamaged(Amount);                  // runs the Blueprint graph
    if (Health <= 0.f) { OnDied(); }    // runs the BP override if any, else OnDied_Implementation
}

float AMyActor::GetHealth() const { return Health; }
void AMyActor::OnDied_Implementation() {}            // the C++ default, overridable in Blueprint
```

[Code] 通过其普通名称 (`OnDied()`) 引发事件，而不是 `OnDied_Implementation()` — 普通名称是分派到 Blueprint 的生成的 thunk。子类覆盖 `virtual void OnDied_Implementation() override;` 并与 `Super::OnDied_Implementation();` 链接，从不使用 `Super::OnDied();`。

<a id="parameters-and-pins"></a>
### 参数及引脚

| C++ 参数 | Blueprint 引脚 |
|---|---|
| `float Amount` |输入 |
| `const FVector& Base` |输入，通过引用传递 |
| `FVector& Out` | **输出**引脚，不是输入 |
| `UPARAM(ref) FVector& InOut` |按引用输入也是输出 |
| `UPARAM(DisplayName="Event") FMyReadySignature Callback` |输入在节点上重命名 |

裸露的`T&`从UHT获取`OutParm`标志； `UPARAM(ref)` 添加 `ReferenceParm`，因此该引脚保持输入状态。当没有连接任何东西时，`meta=(AutoCreateRefTerm="Offset")` 为引用输入提供内联文字。

<a id="uproperty-exposure"></a>
## [Code] UPROPERTY 暴露

| 说明符 | Blueprint 的效果 |
|---|---|
| `BlueprintReadWrite` |获取和设置节点 |
| `BlueprintReadOnly` |仅获取节点 |
| `BlueprintGetter=Fn` |通过`UFUNCTION(BlueprintGetter)`获取路线 |
| `BlueprintSetter=Fn` |通过`UFUNCTION(BlueprintSetter)`设置路线；意味着`BlueprintReadWrite` |
| `BlueprintAssignable` |绑定事件节点（仅限多播动态委托）|
| `BlueprintCallable` |广播节点（仅限多播动态代表）|
| `BlueprintAuthorityOnly` |代表仅接受 `BlueprintAuthorityOnly` 事件 |

`private` 成员上的 `BlueprintReadWrite`/`BlueprintReadOnly` 是 UHT **错误**（“BlueprintReadWrite 不应在私有成员上使用”），除非该属性带有 `meta=(AllowPrivateAccess="true")`。仅编辑器属性不能是 Blueprint 公开的结构成员。编辑器`meta=`键（`ClampMin`/`ClampMax`、`UIMin`/`UIMax`、`EditCondition`、`EditConditionHides`、`InlineEditConditionToggle`、`TitleProperty`、 `ShowOnlyInnerProperties`、`MultiLine`、`GetOptions`、`AllowedClasses`、`MustImplement`、`Categories`、`Bitmask`/`BitmaskEnum`、`ExposeOnSpawn`）： [references/blueprint-meta-specifiers.md](references/blueprint-meta-specifiers.md#uproperty-meta-keys)。

| C++ 成员类型 | Blueprint 引脚 |
|---|---|
| `double` / `float` |真实|
| `TObjectPtr<UStaticMesh>` |对象参考|
| `TSubclassOf<AActor>` |类别（按`meta=(MustImplement=…)`、`AllowedClasses`、`BlueprintBaseOnly`过滤）|
| `TSoftObjectPtr<T>` / `TSoftClassPtr<T>` |软参考； Blueprint 按需解析或加载 |
| `FInstancedStruct` |在编辑器中选择具体类型的结构销 |
| `TScriptInterface<IMyInteractable>` |接口参考|
| `FMyHealthChangedSignature`（多播动态）|通过`BlueprintAssignable`绑定事件/广播节点 |
| `FTimerHandle` | `USTRUCT(BlueprintType)` 手柄直通 |

[Code] 已完成的组件显示 `ExposeOnSpawn`、`EditCondition`/`EditConditionHides`、`InlineEditConditionToggle`、`MustImplement` 和`BlueprintGetter`/`BlueprintSetter` 对：[references/blueprint-meta-specifiers.md](references/blueprint-meta-specifiers.md#a-worked-property-example)。

**浮点数和双精度数。** `float` 和 `double` 属性均显示为 Blueprint *Real* 引脚（`UEdGraphSchema_K2` 将 `FFloatProperty` 和 `FDoubleProperty` 映射到 `PC_Real`，并带有子类别） `PC_Float`/`PC_Double`）和Blueprint创作的变量是双精度。为流经 Blueprint 数学的标量声明 `double`，以便不插入缩小转换；仅在发动机类型已经浮动的情况下保留`float`。

<a id="function-libraries"></a>
## [Code] 函数库

[Code] `UBlueprintFunctionLibrary`（`Kismet/BlueprintFunctionLibrary.h`）是`UCLASS(Abstract)`，每个成员都是`static`。 `GetWorld()` 在其 CDO 上返回 null，因此采用 `const UObject* WorldContextObject`，将其标记为 `meta=(WorldContext="WorldContextObject")` 并使用 `GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)` 进行解析； `meta=(DefaultToSelf="Param")` 将引脚预先连接到调用对象。

```cpp
// MyBlueprintLibrary.h
#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"
#include "MyBlueprintLibrary.generated.h"

#define UE_API MYGAME_API

class AActor;

UENUM(BlueprintType)
enum class EMyConsumeResult : uint8
{
    Consumed,
    NotEnough
};

UCLASS(MinimalAPI)
class UMyBlueprintLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** WorldContextObject is hidden on the node and filled in by the graph. */
    UFUNCTION(BlueprintCallable, Category="MyGame|Utility", meta=(WorldContext="WorldContextObject"))
    UE_API static int32 CountPawns(const UObject* WorldContextObject);

    /** The return pin takes the type plugged into ActorClass, so Blueprint needs no cast. */
    UFUNCTION(BlueprintPure, Category="MyGame|Utility", meta=(DefaultToSelf="Target", DeterminesOutputType="ActorClass"))
    UE_API static AActor* FindAttachedActorOfClass(AActor* Target, TSubclassOf<AActor> ActorClass);

    /** One input enum becomes one output exec pin per enumerator. */
    UFUNCTION(BlueprintCallable, Category="MyGame|Utility", meta=(ExpandEnumAsExecs="Result"))
    UE_API static void TryConsume(int32 Available, int32 Amount, EMyConsumeResult& Result);
};

#undef UE_API
```

匹配`.cpp`：[references/blueprint-node-patterns.md](references/blueprint-node-patterns.md#function-library-implementation)。 `ExpandEnumAsExecs` 只接受一个输入参数（UHT 一秒钟错误）；命名`ReturnValue`来扩展返回值，并使用`ExpandBoolAsExecs`作为布尔值。通配符数组节点使用`meta=(ArrayParm="Items", ArrayTypeDependentParams="Item")`。

<a id="latent-nodes"></a>
## [Code] Latent 节点

[Code] Latent 节点持有一个跨帧待处理的执行引脚。它需要 `meta=(Latent, LatentInfo="LatentInfo", WorldContext="WorldContextObject")` 和一个尾随的 `FLatentActionInfo` 参数，以及向世界的 `FLatentActionManager` 注册的 `FPendingLatentAction` 子类。 `UKismetSystemLibrary::Delay` 和 `FDelayAction` (`Engine/Public/DelayAction.h`) 是引擎参考。

```cpp
// MyLatentLibrary.h — declaration
UFUNCTION(BlueprintCallable, Category="MyGame|Flow", meta=(Latent, LatentInfo="LatentInfo", WorldContext="WorldContextObject", Duration="1.0"))
static void WaitSeconds(const UObject* WorldContextObject, float Duration, FLatentActionInfo LatentInfo);
```

```cpp
// MyLatentLibrary.cpp — the UUID guard is mandatory
#include "MyLatentLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyLatentLibrary)
void UMyLatentLibrary::WaitSeconds(const UObject* WorldContextObject, float Duration, FLatentActionInfo LatentInfo)
{
    if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
    {
        FLatentActionManager& Manager = World->GetLatentActionManager();
        if (Manager.FindExistingAction<FMyWaitAction>(LatentInfo.CallbackTarget, LatentInfo.UUID) == nullptr)
        {
            Manager.AddNewAction(LatentInfo.CallbackTarget, LatentInfo.UUID, new FMyWaitAction(Duration, LatentInfo));
        }
    }
}
```

[Code] 如果没有 `FindExistingAction` 保护，重新进入节点会在同一个 UUID 上堆叠第二个操作，并且 exec 引脚会多次触发。动作子类覆盖`UpdateOperation(FLatentResponse& Response)`并以`Response.FinishAndTriggerIf(bDone, ExecutionFunction, OutputLink, CallbackTarget)`结束，在其构造函数中从`FLatentActionInfo`复制`ExecutionFunction`、`Linkage`和`CallbackTarget`；它还会覆盖`NotifyObjectDestroyed()`、`NotifyActionAborted()`以及`WITH_EDITOR`、`GetDescription() const`。 `FLatentResponse` 还提供 `DoneIf(bool)` 和 `TriggerLink(ExecutionFunction, LinkID, CallbackTarget)` 用于多个退出链接。完成子类和 `FLatentActionManager` API 的其余部分：[references/blueprint-node-patterns.md](references/blueprint-node-patterns.md#latent-actions)。

<a id="async-action-nodes"></a>
## [Code] 异步操作节点

[Code] `UBlueprintAsyncActionBase` (`Kismet/BlueprintAsyncActionBase.h`) 为每个`BlueprintAssignable` 委托生成一个具有一个执行输入和一个输出执行引脚的节点。静态工厂必须携带`meta=(BlueprintInternalUseOnly="true")`，这样只有生成的节点才能调用它。

```cpp
// MyWaitForHealthAction.h
#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "MyWaitForHealthAction.generated.h"

#define UE_API MYGAME_API

class UMyStatsComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMyHealthThresholdSignature, double, Health);

UCLASS(MinimalAPI)
class UMyWaitForHealthAction : public UBlueprintAsyncActionBase
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="MyGame|Async", meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject", DisplayName="Wait For Health Below"))
    UE_API static UMyWaitForHealthAction* WaitForHealthBelow(UObject* WorldContextObject, UMyStatsComponent* Stats, double Threshold);

    UE_API virtual void Activate() override;

    UPROPERTY(BlueprintAssignable)
    FMyHealthThresholdSignature OnReached;      // one output exec pin

    UPROPERTY(BlueprintAssignable)
    FMyHealthThresholdSignature OnFailed;       // a second output exec pin

private:
    UFUNCTION()
    void HandleHealthChanged(double NewHealth);   // AddDynamic targets must be UFUNCTIONs

    UPROPERTY()
    TObjectPtr<UMyStatsComponent> TrackedStats;

    double ThresholdValue = 0.0;
};

#undef UE_API
```

[Code] 工厂执行`NewObject<UMyWaitForHealthAction>()`，存储其输入，调用`RegisterWithGameInstance(WorldContextObject)`并返回操作；然后，节点绑定委托并调用`Activate()`，工作从这里开始。每个完成路径广播一次并调用`SetReadyToDestroy()`。未注册的动作仅在创建它的帧（`RF_StrongRefOnFrame`）内有效，因此稍后触发的委托会发现它已被收集。引擎确保同时存在超过 `bp.MaxAsyncActionCount`（默认 10000）个操作。

[Code] `UCancellableAsyncAction`（`Engine/CancellableAsyncAction.h`，`UCLASS(Abstract, BlueprintType, meta=(ExposedAsyncProxy=AsyncAction))`）添加`Cancel()`，`IsActive() const`和`ShouldBroadcastDelegates() const`，以便节点将对象交还给以后取消；用`ShouldBroadcastDelegates()`守护每一个广播。完整的`Activate`/`Cancel`实现：[references/blueprint-node-patterns.md](references/blueprint-node-patterns.md#async-actions)。

<a id="blueprint-interfaces"></a>
## [Code] Blueprint 接口

`UINTERFACE`自己的说明符（`UI::`）是`MinimalAPI`、`Blueprintable`、`NotBlueprintable`和`ConversionRoot`加上`meta=`； UHT 的共享 `BlueprintType` 也被接受，并且引擎接口使用它，因此该接口可用作 Blueprint 变量类型。 [DataAsset] Blueprint可以实现`BlueprintImplementableEvent`和`BlueprintNativeEvent`成员；普通的 `virtual` C++ 方法对于 Blueprint 是不可见的。

```cpp
// MyInteractable.h
#pragma once
#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "MyInteractable.generated.h"

#define UE_API MYGAME_API

class AActor;

UINTERFACE(Blueprintable, BlueprintType, MinimalAPI)
class UMyInteractable : public UInterface
{
    GENERATED_BODY()
};

class UE_API IMyInteractable
{
    GENERATED_BODY()
public:
    /** Blueprint-only implementations are allowed; C++ implementers write Interact_Implementation. */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="MyGame|Interaction")
    bool Interact(AActor* Interactor);
    virtual bool Interact_Implementation(AActor* Interactor);

    virtual float GetInteractRange() const { return 200.f; }   // native-only: invisible to Blueprint
};

#undef UE_API
```

```cpp
// Calling an interface that may be implemented in C++ or in Blueprint
bool MyTryInteract(UObject* Target, AActor* Interactor)
{
    return Target && Target->Implements<UMyInteractable>()
        && IMyInteractable::Execute_Interact(Target, Interactor);
}
```

| 表格 | C++ 实现者 | Blueprint 实施者 |
|---|---|---|
| `IMyInteractable::Execute_Interact(Obj, …)` |是的 |是的 - 始终使用这个 |
| `Obj->Implements<UMyInteractable>()` |是的 |是的 |
| `Obj->GetClass()->ImplementsInterface(UMyInteractable::StaticClass())` |是的 |是的 |
| `Cast<IMyInteractable>(Obj)` 然后直接打电话 |是的 | **否** — 转换返回 null |
| `TScriptInterface<IMyInteractable>` 会员 |是的 |接口指针为空；还是通过`Execute_`来电 |

[Code] `TScriptInterface<T>` (`UObject/ScriptInterface.h`) 将对象和接口指针存储在一起，并被记录为仅对本机接口有用。声明`UPROPERTY(EditAnywhere, BlueprintReadWrite) TScriptInterface<IMyInteractable> Target;`，以便设计人员获得经过筛选的选择器，并且仍然使用`Execute_`进行调度。

<a id="enums-and-structs-in-blueprint"></a>
## Blueprint 中的枚举和结构

```cpp
// MyTypes.h
#pragma once
#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "MyTypes.generated.h"

#define UE_API MYGAME_API

UENUM(BlueprintType)
enum class EMyWeaponState : uint8      // BlueprintType enums must be uint8-based
{
    Idle,
    Firing      UMETA(DisplayName="Firing Weapon"),
    Reloading,
    MAX         UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct UE_API FMyWeaponStats
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weapon")
    double BaseDamage = 10.0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weapon")
    TArray<FName> Tags;                // container of a Blueprint-supported type

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weapon")
    TMap<FName, double> Modifiers;     // key and value must both be Blueprint-supported
};

USTRUCT(BlueprintType)
struct UE_API FMyWeaponRow : public FTableRowBase   // data table row type
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weapon")
    FMyWeaponStats Stats;
};

#undef UE_API
```

- `UENUM(BlueprintType)`需要`enum class : uint8`； UHT 拒绝任何其他基数（“无效 BlueprintType 枚举基数 - 目前仅支持 uint8”）。 `UMETA(DisplayName="…")` 重命名枚举器，`UMETA(Hidden)` 对选择器隐藏它。
- `USTRUCT(BlueprintType)` 给出“Make”和“Break”节点。结构不能容纳 `UFUNCTION`s — 将结构助手放入函数库中。
- **没有嵌套容器。** `TArray`、`TSet`和`TMap`在UHT中清除了自己的“可以是容器键/值”功能，因此`TArray<TArray<int32>>`和`TMap<FName, TArray<int32>>`无法编译。将内容器包裹在`USTRUCT`中。
- 仅当容器的元素类型（以及 `TMap` 的键类型）本身支持 Blueprint 时，容器才是 Blueprint 可公开的。
- `FTableRowBase`（`Engine/DataTable.h`）为`USTRUCT(BlueprintInternalUseOnly)`；从它派生行结构并标记派生结构`BlueprintType`。表加载和行查找：`ue-data-assets-tables`。
- `FInstancedStruct` (`StructUtils/InstancedStruct.h`) 是 `USTRUCT(BlueprintType)` 并给出 Blueprint 一个引脚，其具体结构类型在编辑器中选择； `TInstancedStruct<FMyBase>` 是类型化的 C++ 包装器。

<a id="delegates-and-events"></a>
## 委托与事件

只有**动态**代表跨越Blueprint边界。声明宏和本机绑定规则：`ue-cpp-foundations`。

- 多播动态委托上的`UPROPERTY(BlueprintAssignable)`为Blueprint提供了一个绑定事件节点；添加`BlueprintCallable`还为其提供了一个广播节点。两者仅在多播动态委托上才合法。
- 委托参数需要名称——它们成为事件节点上的引脚名称。
- 任何与 `AddDynamic` 绑定的 C++ 处理程序都必须是 `UFUNCTION()`；否则，名称查找在运行时会失败，并且处理程序永远不会运行。
- 单个动态委托（`DECLARE_DYNAMIC_DELEGATE`、`DECLARE_DYNAMIC_DELEGATE_OneParam`、...）用作`UFUNCTION`参数，这就是异步节点如何进行一次性回调：`UPARAM(DisplayName="Event") FMyReadySignature Callback`。
- 本机（非动态）委托根本无法公开；将它们包装在动态委托或异步操作中。

<a id="calling-blueprint-from-native-code"></a>
## 从原生代码调用Blueprint

| 需要|使用 |
|---|---|
| [Code] [DataAsset] 设计师填写的一个钩子 | `UFUNCTION(BlueprintImplementableEvent)`，以其简单的名字命名 |
| [Code] 具有 C++ 默认值的钩子 | `UFUNCTION(BlueprintNativeEvent)`，以其简单的名字命名 |
| [Code] 触发许多图监听的事件 | `UPROPERTY(BlueprintAssignable)` 多播，`Broadcast(...)` |
| 调用仅存在于 Blueprint 资源中的函数 | `FindFunction` + `ProcessEvent` |
| 读取 Blueprint 类的默认值 | `TSubclassOf<T>::GetDefaultObject()`、`UClass::GetDefaultObject<T>()` |

```cpp
// The params struct must match the function's parameter list exactly, in declaration order.
struct FMyOnScoredParams
{
    int32 Points;
    FString Reason;
};

void MyNotifyScored(UObject* Target, int32 Points)
{
    if (!Target) { return; }

    if (UFunction* Func = Target->FindFunction(FName(TEXT("OnScored"))))
    {
        checkf(Func->ParmsSize == sizeof(FMyOnScoredParams), TEXT("OnScored signature changed"));
        FMyOnScoredParams Params;
        Params.Points = Points;
        Params.Reason = TEXT("Kill");
        Target->ProcessEvent(Func, &Params);
    }
}
```

当 Blueprint 被重命名或重新编译时，`FindFunction` 返回 null，因此始终在其上分支（`FindFunctionChecked` 断言）。每当 C++ 拥有合约时，首选 `BlueprintImplementableEvent` 声明 — 它在编译时进行类型检查。

```cpp
// SpawnClassPath is a UPROPERTY(EditDefaultsOnly) TSoftClassPtr<AMyActor> set to BP_MyThing
void MyInspectSpawnClass(const TSoftClassPtr<AMyActor>& SpawnClassPath)
{
    if (UClass* LoadedClass = SpawnClassPath.LoadSynchronous())
    {
        const AMyActor* Defaults = LoadedClass->GetDefaultObject<AMyActor>();
        const bool bIsBlueprintClass = Cast<UBlueprintGeneratedClass>(LoadedClass) != nullptr;   // UClass hides IsA (Class.h:4853)
        UE_LOG(LogMyGame, Log, TEXT("Default health %.1f, Blueprint class %d"), Defaults->GetHealth(), bIsBlueprintClass ? 1 : 0);
    }
}
```

`LoadSynchronous` 阻塞游戏线程；对于流式加载，请使用资源管理器 (`ue-data-assets-tables`)。 `UBlueprintGeneratedClass` (`Engine/BlueprintGeneratedClass.h`) 是编译后的 Blueprint 生成的运行时 `UClass` — 当本机类和 Blueprint 类必须以不同方式处理时对其进行测试。

<a id="subsystems-and-settings-in-blueprint"></a>
## Blueprint 中的子系统和设置

- [Code] 每个`UGameInstanceSubsystem`、`UWorldSubsystem`、`ULocalPlayerSubsystem`和`UEngineSubsystem`子类都会自动获得一个`Get <Subsystem>`节点（`UK2Node_GetSubsystem`）；然后它的 `BlueprintCallable` 成员出现在该对象上。不需要额外的说明符。子系统生命周期和本机访问器：`ue-cpp-foundations`。
- [Code] `UDeveloperSettings`（`Engine/DeveloperSettings.h`，模块`DeveloperSettings`）自动注册一个项目设置页面。声明它`UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="My Game"))`，标记字段`UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category=…)`，并添加一个返回`GetDefault<UMyGameSettings>()`的静态访问器`UFUNCTION(BlueprintPure)` — Blueprint没有`GetDefault`的节点。 `GetContainerName()`、`GetCategoryName()` 和 `GetSectionName()` 可覆盖以移动页面。
- `UFUNCTION(Exec)`声明一个控制台命令；控制台路由至 PlayerInput、PlayerController、Pawn、HUD、GameMode、CheatManager、GameState、PlayerCameraManager 和 GameInstance。 `meta=(DevelopmentOnly)` 从 Shipping 中编译出 `BlueprintCallable`，就像 `UKismetSystemLibrary::PrintString` 一样。

<a id="editor-callable-functions"></a>
## [Code] 编辑器可调用函数

[Code] `CallInEditor` — 请参阅上面的 `AMyActor::SnapToGround` — 是一个 `UFUNCTION` 说明符，而不是 `meta=` 键，并且该函数不带任何参数。它与编辑器世界背道而驰，所以要警惕任何假设 PIE 的东西。详细定制、编辑器实用程序小部件和资产操作：`ue-editor-tools`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `meta=(HideAssetPicker)` | `meta=(HidePinAssetPicker)` | `UE_DEPRECATED(5.6)` 于 `UObject/ObjectMacros.h:1673` |
| `Delegate.ProcessMulticastDelegate<UObject>(Params)` | `Delegate.ProcessDelegate<UObject>(Params)` | `UE_DEPRECATED(5.8)` 于 `UObject/ScriptDelegates.h:1462` |
| `SomeClass->ClassDefaultObject` | `GetDefault<T>()`、`UClass::GetDefaultObject<T>()` | `UE_DEPRECATED(5.6)` 于 `UObject/Class.h:4045` |
| `GENERATED_UCLASS_BODY()`、`GENERATED_IINTERFACE_BODY()` | `GENERATED_BODY()` | `UObject/ObjectMacros.h:802-805` 中的旧别名 |
| `Cast<IMyInterface>(Obj)->Foo()` Blueprint 实施者 | `IMyInterface::Execute_Foo(Obj, …)` | Blueprint 实现者没有 `IMyInterface` 指针 (`UObject/ScriptInterface.h:135`) |
| `Obj->Foo_Implementation()` 筹集 `BlueprintNativeEvent` | `Obj->Foo()` |普通名称是生成的调度 thunk (`UObject/ObjectMacros.h:997`) |
| [Code] `BlueprintImplementableEvent` 的 C++ 主体 |宣布并停止| UHT 生成主体 (`UObject/ObjectMacros.h:992`) |
| `UPROPERTY(BlueprintReadWrite)` 私人会员 |添加`meta=(AllowPrivateAccess="true")`，或使其受保护 | UHT 错误“BlueprintReadWrite 不应在私有成员上使用”|
| `UENUM(BlueprintType) enum class EMyState : uint32` | `enum class EMyState : uint8` | UHT 错误“BlueprintType 枚举基数无效 - 当前仅支持 uint8”|
| `TArray<TArray<T>>` 或 `TMap<K, TArray<V>>` 位于 `UPROPERTY` |将内容器包裹在 `USTRUCT` | 中`TArray`/`TMap`清除`CanBeContainerValue`/`CanBeContainerKey`于UHT|
| `AddNewAction` 无 `FindExistingAction` 防护 |首先检查`LatentInfo.UUID` | `Engine/LatentActionManager.h:121,143` |
| `NewObject<UMyAsyncAction>()` 未注册就返回 | `RegisterWithGameInstance(WorldContextObject)` | `Kismet/BlueprintAsyncActionBase.h:37` |

<a id="common-mistakes"></a>
## 常见错误

[Code] **没有 `_Implementation` 的`BlueprintNativeEvent`，或 `BlueprintImplementableEvent` 的 C++ 主体：** 第一个是未解析的外部，第二个是重复符号（UHT 已发出）。原生事件需要定义`virtual void Foo_Implementation(...)`；可实现的事件根本不需要定义。

**`BlueprintPure` 具有副作用：** 编译器会修剪未使用的纯节点，并在每个消费者处重新评估其余节点，因此副作用运行的次数不可预测。使用`BlueprintCallable`。

**作为输入的非常量参考参数：**
```cpp
static void Scale(FVector& Value, double Factor);                 // WRONG: Value becomes an output pin
static void Scale(UPARAM(ref) FVector& Value, double Factor);     // RIGHT: by-reference input
static void Scale(const FVector& Value, double Factor);           // RIGHT: plain input
```

[Code] **需要 world 但未声明 `WorldContext` 的库函数：** `GetWorld()` 在 `UBlueprintFunctionLibrary` CDO 上返回 null。获取`const UObject* WorldContextObject`，将其标记为`meta=(WorldContext="WorldContextObject")`并使用`GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)`进行解析。

**`BlueprintReadWrite` 在私有成员上：** UHT 错误，而不是警告。添加`meta=(AllowPrivateAccess="true")`。

**`UPROPERTY` 中的嵌套容器：** UHT 拒绝 `TArray<TArray<T>>` 和 `TMap<K, TArray<V>>`。将内容器包裹在`USTRUCT(BlueprintType)`中。

[Code] **在没有 UUID 保护的情况下添加的Latent 操作：** 重新进入节点会堆叠重复的操作，并且每个副本的完成引脚会触发一次。首先检查`FindExistingAction<FMyWaitAction>(LatentInfo.CallbackTarget, LatentInfo.UUID)`。

[Code] **在飞行中收集的异步操作：**从不调用 `RegisterWithGameInstance` 的操作仅在创建它的帧中存在，因此稍后触发的委托永远不会到达它。在工厂注册并在完成后调用`SetReadyToDestroy()`一次。

**`Cast<IMyInterface>(Obj)` 在 Blueprint 实现者上：** 返回 null 并且调用被静默跳过。使用`Obj->Implements<UMyInterface>()`进行测试并使用`IMyInterface::Execute_Foo(Obj, …)`进行调度。

[Code] **没有 `meta=(BlueprintInternalUseOnly="true")` 的静态异步工厂：** Blueprint 提供代理节点和对工厂的裸调用，并且裸调用返回一个从未激活的对象。

<a id="related-skills"></a>
## 相关技能

- `ue-cpp-foundations` — `UCLASS`/`UPROPERTY`/`UFUNCTION` 基础知识、容器、委托、子系统生命周期、GC
- `ue-actor-component-architecture` — Actor 和组件生命周期、生成、`BlueprintSpawnableComponent`
- `ue-gameplay-framework` — GameMode、PlayerController、损坏、类别 Blueprint 最常扩展
- `ue-editor-tools` — 详细信息定制、编辑器实用程序小部件、资产操作、编辑器子系统
- `ue-async-threading` — `AsyncTask`、`UE::Tasks`、异步节点背后的计时器和线程安全
- `ue-data-assets-tables` — `UDataAsset`、DataTable 行、软引用和 Asset Manager 加载
- `ue-ui-umg-slate` — `UUserWidget` C++ 基础，`BindWidget`，将小部件数据暴露给 Blueprint
