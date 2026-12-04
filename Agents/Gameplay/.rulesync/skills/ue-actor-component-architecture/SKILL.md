---
name: ue-actor-component-architecture
description: >-
  [Code] 编写或调试时使用AActor和UActorComponent
  C++：构造函数与BeginPlay、PostInitializeComponents、EndPlay清理、SpawnActor/SpawnActorDeferred/FinishSpawning、
  CreateDefaultSubobject、NewObject +
  RegisterComponent、SetupAttachment/AttachToComponent、勾选组、UChildActorComponent、UINTERFACE、Actor池。当用户提及
  'BeginPlay'、'Tick'、'SpawnActor'、'CreateDefaultSubobject'、'attach a
  component'、'root component'、'lifecycle'、'PrimaryActorTick' 时也可使用，
  'FAttachmentTransformRules'。碰撞和重叠参见ue-physics-collision；对于GameMode/Pawn/控制器，请参见ue-gameplay-framework；对于复制的Actor，请参阅ue-networking-replication。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-actor-component-architecture"></a>
# UE Actor 与组件架构

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

[Code] 用组件构建Actor：以正确的顺序进行生命周期挂钩、生成（立即、延迟、池化）、组件创建和附件、Tick和 C++ 接口。这里的所有内容都在`CoreUObject`之上的`Engine`模块（`GameFramework/Actor.h`、`Components/ActorComponent.h`、`Components/SceneComponent.h`、`Engine/World.h`）中；游戏模块的Build.cs需要`"Core", "CoreUObject", "Engine"`。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| [Code] 代码所属位置：构造函数、PostInitializeComponents、BeginPlay、EndPlay | [Actor 生命周期](#actor-lifecycle) |
| 创建、附加、激活组件| [组件系统](#component-system) |
| [Code] 覆盖组件挂钩（OnRegister、InitializeComponent、TickComponent）| [组件生命周期挂钩](#component-lifecycle-hooks) |
| SpawnActor，延迟生成，池化 | [生成](#spawning) |
| Tick 组、刻度间隔、先决条件、刻度与计时器 | [Tick](#ticking) |
| 无需Actor的跨角色能力 | [接口](#interfaces) |
| 将胖Actor拆分为组件，数据驱动的负载 | [组合模式](#composition-patterns) |
| 完整的事件顺序，EEndPlayReason，网络和童星计时| [references/actor-lifecycle.md](references/actor-lifecycle.md) |
| 使用哪个内置组件、头文件路径、成员APIs | [references/component-types.md](references/component-types.md) |

<a id="mental-model"></a>
## 心智模型

```
UObject
  └── AActor                            placeable/spawnable; owns components      GameFramework/Actor.h
        └── UActorComponent             logic only, no transform                  Components/ActorComponent.h
              └── USceneComponent       transform + attachment tree               Components/SceneComponent.h
                    └── UPrimitiveComponent  rendering + collision + physics      Components/PrimitiveComponent.h
```

永远不要 `new`/`delete` Actor或组件。Actor：`UWorld::SpawnActor`和`AActor::Destroy(bool bNetForce = false, bool bShouldModifyLevel = true)`（`Actor.h:2327`）。组件：`CreateDefaultSubobject`/`NewObject` 和 `UActorComponent::DestroyComponent(bool bPromoteChildren = false)` (`ActorComponent.h:1328`)。

<a id="actor-lifecycle"></a>
## Actor 生命周期

来自`AActor`类评论（`Actor.h:243-278`）的订单；完整表格及[references/actor-lifecycle.md](references/actor-lifecycle.md)中的引文。

```
AActor::AActor()                       CDO + every instance. No world. CreateDefaultSubobject, tick config, defaults
UObject::PostLoad()                    level-placed actors only (not spawned)
UActorComponent::OnComponentCreated()  native components on spawn (not when loaded from a level)
AActor::PreRegisterAllComponents()  →  RegisterComponent() per component  →  AActor::PostRegisterAllComponents()
AActor::PostActorCreated()             spawned actors only, before construction scripts
UserConstructionScript()  →  AActor::OnConstruction(const FTransform&)
AActor::PreInitializeComponents()      gameplay only
UActorComponent::Activate()            if bAutoActivate
UActorComponent::InitializeComponent() if bWantsInitializeComponent, once per session
AActor::PostInitializeComponents()     components initialized; bind to own components here
AActor::BeginPlay()                    level is ticking; may be delayed for networked or child actors
AActor::Tick(float DeltaSeconds)       if PrimaryActorTick.bCanEverTick
AActor::EndPlay(const EEndPlayReason::Type)  base implementation forwards EndPlay to components
AActor::Destroyed()                    explicit Destroy() only; not on level streaming or game end
```

<a id="constructor-vs-beginplay"></a>
### [Code] 构造函数 vs BeginPlay

[Code] 构造函数在类默认对象上运行，其中 `GetWorld()` 是 `nullptr`。任何需要世界或其他Actor的东西都在`PostInitializeComponents`（自己的组件）或`BeginPlay`（游戏玩法）中。

```cpp
// MyActor.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyActor.generated.h"

#define UE_API MYGAME_API

class UStaticMeshComponent;
class UMyHealthComponent;

UCLASS(MinimalAPI)
class AMyActor : public AActor
{
    GENERATED_BODY()
public:
    UE_API AMyActor();
protected:
    UE_API virtual void PostInitializeComponents() override;
    UE_API virtual void BeginPlay() override;
    UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UFUNCTION()
    UE_API void HandleDeath();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components")
    TObjectPtr<UStaticMeshComponent> MeshComp;

    UPROPERTY(VisibleAnywhere, Category="Components")
    TObjectPtr<UMyHealthComponent> HealthComp;
};

#undef UE_API
```

```cpp
// MyActor.cpp
#include "MyActor.h"
#include "Components/StaticMeshComponent.h"
#include "TimerManager.h"
#include "MyHealthComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyActor)

AMyActor::AMyActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;

    MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
    SetRootComponent(MeshComp);                      // SetupAttachment(MeshComp) parents a scene component here; no world needed

    HealthComp = CreateDefaultSubobject<UMyHealthComponent>(TEXT("Health")); // logic-only: no attachment
}

void AMyActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    HealthComp->OnDeath.AddDynamic(this, &AMyActor::HandleDeath); // own components are initialized
}

void AMyActor::BeginPlay()
{
    Super::BeginPlay();
    SetActorTickEnabled(true);                        // gameplay starts here
}

void AMyActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    GetWorldTimerManager().ClearAllTimersForObject(this);
    Super::EndPlay(EndPlayReason);                    // base forwards EndPlay to components
}

void AMyActor::HandleDeath() { Destroy(); }
```

[Code] `EEndPlayReason::Type`（`Engine/EngineTypes.h:3670-3685`）：`Destroyed`、`LevelTransition`、`EndPlayInEditor`、`RemovedFromWorld`、`Quit`。出于各种原因清除计时器并解除委托绑定，然后调用`Super::EndPlay(EndPlayReason)`。

<a id="network-note"></a>
### 网络笔记

在客户端上，`BeginPlay`“网络或儿童Actor可能会延迟”（`Actor.h:275`）。属性到达钩子是`PreNetReceive()`/`PostNetReceive()`（`Actor.h:2943-2946`）和`PostNetInit()`，“总是在生成并读取复制属性后立即调用”（`Actor.h:2958`）。复制规则、`OnRep_` 函数和 RPC 归`ue-networking-replication` 所有。

<a id="component-system"></a>
## 组件系统

| 类 |转变|渲染/碰撞 |用于|
|---|---|---|---|
| `UActorComponent` |没有 |没有 |纯逻辑和数据：生命值、库存、冷却时间 |
| `USceneComponent` |是的 |没有 |锚点、枢轴、分组、连接点 |
| `UPrimitiveComponent` |是的 |是的 |网格、形状、任何可见或可碰撞的东西 |

内置子类、头文件路径和成员APIs：[references/component-types.md](references/component-types.md)。

<a id="writing-a-component"></a>
### [Code] 编写组件

```cpp
// MyHealthComponent.h
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MyHealthComponent.generated.h"

#define UE_API MYGAME_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMyOnDeathSignature);

UCLASS(MinimalAPI, ClassGroup=(MyGame), meta=(BlueprintSpawnableComponent))
class UMyHealthComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UE_API UMyHealthComponent();

    UPROPERTY(BlueprintAssignable, Category="Health")
    FMyOnDeathSignature OnDeath;

    UFUNCTION(BlueprintCallable, Category="Health")
    UE_API void ApplyDamage(float Amount);
protected:
    UE_API virtual void InitializeComponent() override;

    UPROPERTY(EditAnywhere, Category="Health")
    float MaxHealth = 100.f;

    UPROPERTY(VisibleInstanceOnly, Transient, Category="Health")
    float CurrentHealth = 0.f;
};

#undef UE_API
```

```cpp
// MyHealthComponent.cpp
#include "MyHealthComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyHealthComponent)

UMyHealthComponent::UMyHealthComponent()
{
    PrimaryComponentTick.bCanEverTick = false;   // event-driven: no per-frame work
    bWantsInitializeComponent = true;            // opt in to InitializeComponent()
}

void UMyHealthComponent::InitializeComponent()
{
    Super::InitializeComponent();
    CurrentHealth = MaxHealth;                   // once per gameplay session, before BeginPlay
}

void UMyHealthComponent::ApplyDamage(float Amount)
{
    CurrentHealth = FMath::Max(0.f, CurrentHealth - Amount);
    if (CurrentHealth <= 0.f) { OnDeath.Broadcast(); }
}
```

[Code] 组件复制：`bReplicates`在`UActorComponent`（`ActorComponent.h:267`）上是私有的；在构造函数中调用 `SetIsReplicatedByDefault(true)` 或稍后调用 `SetIsReplicated(true)`，并且拥有的 Actor 必须进行复制。详情见`ue-networking-replication`。

<a id="creating-components-at-runtime"></a>
### 在运行时创建组件

```cpp
// In AMyActor (declared: void AddRuntimeLight();)
#include "Components/PointLightComponent.h"

void AMyActor::AddRuntimeLight()
{
    // NewObject creates the UObject only; RegisterComponent creates render/physics state and enables tick.
    UPointLightComponent* Light = NewObject<UPointLightComponent>(this, TEXT("RuntimeLight"));
    Light->SetupAttachment(GetRootComponent());  // allowed before RegisterComponent
    Light->RegisterComponent();
    AddInstanceComponent(Light);                 // adds to InstanceComponents: visible in Details, serialized per instance
    Light->SetIntensity(5000.f);
}
```

`UnregisterComponent()` 移除世界存在但保留对象（可逆）； `DestroyComponent()` 取消注册并将其标记为 GC。一个其 Outer 是 actor 的组件被添加到该 actor 的 `OwnedComponents`（`PostInitProperties` 中的 `ActorComponent.cpp:600`，寄存器上的 `:951`），`AActor::AddReferencedObjects` 向 GC (`Actor.cpp:574`) 报告，因此它一直保持活动状态，直到`DestroyComponent()` 或Actor死亡，无论是否有`UPROPERTY`。仍然将您自己的指针保留在 `UPROPERTY` (`TObjectPtr`) 中，以便安全地跟踪和归零；原始指针悬挂在`DestroyComponent()`之后。

<a id="attachment"></a>
### 附件

| 致电 |哪里 |标题|
|---|---|---|
| `SetupAttachment(USceneComponent* InParent, FName InSocketName = NAME_None)` |构造函数或任何未注册的组件 | `SceneComponent.h:734` |
| `AttachToComponent(USceneComponent* InParent, const FAttachmentTransformRules& AttachmentRules, FName InSocketName = NAME_None)` |运行时；是否已注册有效，但注册前请先查看`SetupAttachment`。返回`bool`（假=拒绝，父级不变）| `SceneComponent.h:752` |
| `DetachFromComponent(const FDetachmentTransformRules& DetachmentRules)` |运行时| `SceneComponent.h:786` |
| `AActor::AttachToComponent(...)`、`AttachToActor(AActor* ParentActor, const FAttachmentTransformRules&, FName SocketName = NAME_None)`、`DetachFromActor(const FDetachmentTransformRules&)` |通过它的根连接整个 actor；两个附加调用都返回 `bool` | `Actor.h:2015, 2029, 2062` |
| `K2_AttachToComponent(...)`、`K2_AttachToActor(...)` |仅限Blueprint节点； C++ 调用非`K2_` 形式 | `Actor.h:2006, 2042` |

`FAttachmentTransformRules`预设（`Engine/EngineTypes.h:78-81`）：`KeepRelativeTransform`、`KeepWorldTransform`、`SnapToTargetNotIncludingScale`、`SnapToTargetIncludingScale`；每轴构造函数`FAttachmentTransformRules(EAttachmentRule InLocationRule, EAttachmentRule InRotationRule, EAttachmentRule InScaleRule, bool bInWeldSimulatedBodies)`。 `FDetachmentTransformRules` 预设 (`:125-126`)：`KeepRelativeTransform`、`KeepWorldTransform`。

```cpp
void AMyCharacter::EquipWeapon(UStaticMeshComponent* WeaponMesh)
{
    WeaponMesh->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("WeaponSocket"));
}
```

<a id="activation-actorcomponenth"></a>
### 激活（`ActorComponent.h`）

[Code] `uint8 bAutoActivate:1` 是公共的（`:317`）：在构造函数中设置它。运行时：`virtual void Activate(bool bReset = false)`（`:580`）、`virtual void Deactivate()`（`:586`）、`virtual void SetActive(bool bNewActive, bool bReset = false)`（`:594`）、`virtual void ToggleActive()`（`:600`）、 `bool IsActive() const`（`:607`；`bIsActive` 是私有的）。通过覆盖 `virtual bool ShouldActivate() const` (`:807`) 激活门。代表`OnComponentActivated` / `OnComponentDeactivated` (`:559, :563`)。

<a id="component-lifecycle-hooks"></a>
## [Code] 组件生命周期挂钩

[Code] 在 `UActorComponent` 子类上覆盖这些；签名逐字来自`Components/ActorComponent.h`。

| 钩|线路|火灾|
|---|---|---|
| [Code] `virtual void OnComponentCreated()` | `:1331` |生成 Actor 时的本机组件；不适用于从关卡加载的组件 |
| [Code] `virtual void OnRegister()` / `virtual void OnUnregister()` | `:830, :835` |世界各地注册；渲染/物理状态是在 `OnRegister` | 之后创建的
| [Code] `virtual void InitializeComponent()` / `virtual void UninitializeComponent()` | `:919, :955` |仅当`bWantsInitializeComponent`(`:340`)为真时；每次会话一次 |
| [Code] `virtual void BeginPlay()` / `virtual void EndPlay(const EEndPlayReason::Type EndPlayReason)` | `:936, :949` |播放开始/停止 |
| [Code] `virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)` | `:976` |需要 `PrimaryComponentTick.bCanEverTick` 并注册 |
| [Code] `virtual void OnComponentDestroyed(bool bDestroyingHierarchy)` | `:1338` |来自 `DestroyComponent` |
| `HasBeenCreated()`、`HasBeenInitialized()`、`HasBegunPlay()`、`IsRegistered()`、`IsBeingDestroyed()` | `:505-520, :1316` |状态查询；位字段是私有的 |

`GetOwner()` (`:538`) 和 `GetOwner<T>()` (`:542`) 返回所属Actor； `GetWorld()` 注册后有效。

<a id="spawning"></a>
## Actor 生成

`FActorSpawnParameters` (`Engine/World.h:420-519`): `Name`, `Template`, `Owner`, `Instigator`, `OverrideLevel`, `SpawnCollisionHandlingOverride`, `TransformScaleMethod`, `bNoFail`、`bDeferConstruction`、`bAllowDuringConstructionScript`、`NameMode`、`ObjectFlags`、`CustomPreSpawnInitialization`。碰撞处理值 (`Engine/EngineTypes.h:4411-4423`)：`Undefined`、`AlwaysSpawn`、`AdjustIfPossibleButAlwaysSpawn`、`AdjustIfPossibleButDontSpawnIfColliding`、`DontSpawnIfColliding`。

```cpp
// AMyEnemySpawner member: UPROPERTY(EditDefaultsOnly) TSubclassOf<AMyEnemy> EnemyClass;
AMyEnemy* AMyEnemySpawner::SpawnEnemy(const FVector& Location, const FRotator& Rotation)
{
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.Instigator = GetInstigator();
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
    return GetWorld()->SpawnActor<AMyEnemy>(EnemyClass, Location, Rotation, Params);
}
```

<a id="deferred-spawn-configure-before-construction-and-beginplay"></a>
### 延迟生成：构建前配置和BeginPlay

`SpawnActorDeferred<T>(UClass* Class, FTransform const& Transform, AActor* Owner = nullptr, APawn* Instigator = nullptr, ESpawnActorCollisionHandlingMethod CollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::Undefined, ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot)` (`World.h:3851-3870`) 设置`bDeferConstruction = true`。以 `FinishSpawning(const FTransform& Transform, bool bIsDefaultTransform = false, const FComponentInstanceDataCache* InstanceDataCache = nullptr, ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::OverrideRootScale)` (`Actor.h:3117`) 结束。在此之前，Actor“处于畸形状态”（`Actor.h:632`）。

```cpp
// AMyEnemy declares: void SetEnemyData(UMyEnemyData* Data);
AMyEnemy* AMyEnemySpawner::SpawnEnemyFromData(const FTransform& SpawnTransform, UMyEnemyData* Data)
{
    AMyEnemy* Enemy = GetWorld()->SpawnActorDeferred<AMyEnemy>(EnemyClass, SpawnTransform, this, GetInstigator(),
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Enemy) { return nullptr; }
    Enemy->SetEnemyData(Data);                     // runs before OnConstruction and BeginPlay
    Enemy->FinishSpawning(SpawnTransform, false, nullptr, ESpawnActorScaleMethod::MultiplyWithRoot);
    return Enemy;
}
```

这两个默认值不同：`SpawnActorDeferred` 使用`MultiplyWithRoot`，`FinishSpawning` 使用`OverrideRootScale`。当根组件具有非单位默认比例时，显式传递比例方法。

<a id="object-pooling"></a>
### [Code] 对象池

[Code] `SpawnActor`/`Destroy` 弹丸或外壳的搅拌会消耗 GC 时间。相反，停放Actor：隐藏、禁用碰撞和勾选；通过反转重复使用。 `AActor`没有`IsActive()`；使用 `IsHidden()` (`Actor.h:4523`) 作为停放标志。

完整池角色类（`Acquire`/`Release`，具有 GC 安全存储）：[references/component-types.md](references/component-types.md#actor-pooling)。

<a id="ticking"></a>
## [Code] Tick

`FTickFunction` 字段 (`Engine/EngineBaseTypes.h`)：`bCanEverTick` (`:213`)、`bStartWithTickEnabled` (`:217`)、`bTickEvenWhenPaused` (`:209`)、`bAllowTickOnDedicatedServer` （`:221`）、`TickGroup`（`:196`）、`EndTickGroup`（`:204`）、`TickInterval`（`:258`）。Actor使用`PrimaryActorTick`（`Actor.h:318`），组件`PrimaryComponentTick`（`ActorComponent.h:177`）。

```cpp
AMyEnemy::AMyEnemy()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;   // later: SetActorTickEnabled(true)
    PrimaryActorTick.TickInterval = 0.1f;             // later: SetActorTickInterval(0.1f)
    PrimaryActorTick.TickGroup = TG_PostPhysics;
}
```

| `ETickingGroup` (`EngineBaseTypes.h:83-109`) |使用 |
|---|---|
| `TG_PrePhysics` |默认。输入、移动请求、AI 决策 |
| `TG_DuringPhysics` |不读取此帧物理结果的工作 |
| `TG_PostPhysics` |相机，IK，任何阅读最终物理变换的东西 |
| `TG_PostUpdateWork` |最后的游戏组 |
| `TG_StartPhysics`、`TG_EndPhysics`、`TG_LastDemotable`、`TG_NewlySpawned` |发动机内部；从不分配 |

特定对象之间的排序：`AddTickPrerequisiteActor(AActor* PrerequisiteActor)`和`AddTickPrerequisiteComponent(UActorComponent* PrerequisiteComponent)`同时存在于`AActor`（`Actor.h:2093, 2097`）和`UActorComponent`（`ActorComponent.h:1355, 1359`）。 `SetTickableWhenPaused(bool bTickableWhenPaused)`（`Actor.h:2113`、`ActorComponent.h:618`）。在运行时使用`SetTickGroup(ETickingGroup NewTickGroup)`（`Actor.h:3566`，`ActorComponent.h:1351`）更改组。固定步长物理回调：`bAsyncPhysicsTickEnabled` (`Actor.h:699`) 加`virtual void AsyncPhysicsTickActor(float DeltaTime, float SimTime)` (`Actor.h:2930`)；参见`ue-physics-collision`。

<a id="when-not-to-tick"></a>
### 什么时候不可以打勾

| 需要|使用 | 代替
|---|---|
| 延迟或重复工作| `GetWorldTimerManager().SetTimer(FTimerHandle& InOutHandle, UserClass* InObj, TMethodPtr InTimerMethod, float InRate, bool InbLoop = false, float InFirstDelay = -1.f)` (`TimerManager.h:167`) |
| [Code] 对状态变化做出反应 |组件上的动态多播委托，绑定在 `PostInitializeComponents` |
| 碰撞 | `OnComponentBeginOverlap`、`OnComponentHit`（`PrimitiveComponent.h:1457-1475`）、`OnActorBeginOverlap`（`Actor.h:1368`）；参见`ue-physics-collision`|
| 廉价的每帧更新|保持勾选状态，但在空闲时使用 `TickInterval` 节流并使用 `SetActorTickEnabled(false)` 禁用 |

<a id="interfaces"></a>
## [Code] 接口

[Code] 使用 `UINTERFACE` 表示不相关的Actor共享的能力（“可以与之交互”）；当行为拥有状态或需要勾选时使用组件。面向Blueprint的暴露规则（`BlueprintImplementableEvent`、`meta=`说明符、Latent 操作）归`ue-blueprint-cpp-interop`所有。

```cpp
// MyInteractable.h
#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "MyInteractable.generated.h"

#define UE_API MYGAME_API

UINTERFACE(MinimalAPI, Blueprintable)
class UMyInteractable : public UInterface
{
    GENERATED_BODY()
};

class UE_API IMyInteractable
{
    GENERATED_BODY()
public:
    // C++ default + Blueprint override; UHT also generates Execute_OnInteract(UObject*, AActor*) for safe calls
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Interaction")
    void OnInteract(AActor* InstigatorActor);
};

#undef UE_API
```

[Code] 实现者继承两个类`UCLASS(MinimalAPI)`、`class AMyChest : public AActor, public IMyInteractable`，并覆盖`UE_API virtual void OnInteract_Implementation(AActor* InstigatorActor) override;`。调用者永远不会直接调用`OnInteract`：

```cpp
// Caller (AMyCharacter, declared: void TryInteract(AActor* Target);)
void AMyCharacter::TryInteract(AActor* Target)
{
    if (Target && Target->Implements<UMyInteractable>())        // U-class for the reflection check
    {
        IMyInteractable::Execute_OnInteract(Target, this);       // works for C++ and Blueprint implementers
    }
    // Components implementing the interface: FindComponentByInterface<IMyInteractable>() takes the I-class (Actor.h:3852)
}
```

<a id="composition-patterns"></a>
## 组合模式

比起深层层次结构（`AMyCharacter` + `UMyHealthComponent` + `UMyInventoryComponent`），更喜欢扁平角色加组件，[DataAsset] 使用一个类和许多数据资产，而不是每个变体一个子类。组件通过所有者 (`GetOwner()->FindComponentByClass<UMyHealthComponent>()`) 或通过委托进行通信，而不是通过缓存的指向同级的原始指针。[Code] 数据驱动的加载在运行时从数据资产上的`TArray<TSubclassOf<UActorComponent>>`添加组件：

```cpp
void AMyEnemy::ApplyLoadout(const UMyEnemyData* Data)
{
    for (const TSubclassOf<UActorComponent>& CompClass : Data->ExtraComponents)
    {
        UActorComponent* Comp = NewObject<UActorComponent>(this, CompClass);
        if (!Comp) { continue; }
        Comp->RegisterComponent();          // starts ticking and registers with the world
        AddInstanceComponent(Comp);         // shows up in the details panel and is saved with the actor
    }
}
```

对于通过插件或游戏功能注入到 Actor 中的组件，请使用 ModularGameplay 中的`UGameFrameworkComponentManager::AddReceiver(AActor* Receiver, bool bAddOnlyInGameWorlds = true)`（5.8 中的测试版）；参见`ue-game-features`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `FindComponentByInterface<UMyInterface>()` | `FindComponentByInterface<IMyInterface>()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h:3844` |
| `PreDuplicate(FObjectDuplicationParameters&)` | `PreDuplicateFromRoot(FObjectDuplicationParameters& DupParams)` | `UE_DEPRECATED(5.6)` 于 `GameFramework/Actor.h:2413` |
| `Actor->LastRenderTime` | `GetLastRenderTime()` / `SetLastRenderTime(float)` | `UE_DEPRECATED(5.6)` 于 `GameFramework/Actor.h:138` |
| `NetUpdateFrequency = 30.f`、`MinNetUpdateFrequency = ...`、`NetCullDistanceSquared = ...` | `SetNetUpdateFrequency()`、`SetMinNetUpdateFrequency()`、`SetNetCullDistanceSquared()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h:898-909` |
| [Code] `BeginReplication()` / `EndReplication()` 覆盖 | `OnReplicationStartedForIris` / `OnStopReplicationForIris` / `FillReplicationParams`；参见`ue-networking-replication`| `UE_DEPRECATED(5.7)` 于 `GameFramework/Actor.h:3493-3506` |
| `APawn::GetMovementBase()` | `GetMovementBaseObject()` / `GetMovementBaseInterfaceData()`；参见`ue-character-movement` | `UE_DEPRECATED(5.8)` 于 `GameFramework/Pawn.h:59` |
| `AttachTo(...)`、`K2_AttachTo(...)`、`AttachRootComponentTo(...)` | `AttachToComponent(Parent, FAttachmentTransformRules, SocketName)` | `UE_DEPRECATED(4.17)` 于 `GameFramework/Actor.h:1991`、`Components/SceneComponent.h:740` |
| `AttachRootComponentToActor(...)` | `AttachToActor(ParentActor, FAttachmentTransformRules, SocketName)` | `UE_DEPRECATED(4.17)` 于 `GameFramework/Actor.h:2018` |
| `DetachFromParent(bool)`、`DetachRootComponentFromParent(bool)` | `DetachFromComponent(FDetachmentTransformRules)`、`DetachFromActor(FDetachmentTransformRules)` | `UE_DEPRECATED(4.12)` 于 `Components/SceneComponent.h:768`； `UE_DEPRECATED(4.17)` 于 `GameFramework/Actor.h:2045` |
| [Code] `Comp->bReplicates = true` | `SetIsReplicatedByDefault(true)`（构造函数）或`SetIsReplicated(true)` |私人会员，`Components/ActorComponent.h:264-267` |
| `Comp->bCreatedByConstructionScript` | `Comp->CreationMethod == EComponentCreationMethod::UserConstructionScript` 或 `IsCreatedByConstructionScript()` | `@deprecated Replaced by CreationMethod`、`Components/ActorComponent.h:306-310` |
| `SceneComp->RelativeLocation = ...`、`SceneComp->bVisible = ...`、`SceneComp->AttachParent` | `SetRelativeLocation()`、`SetVisibility()`、`GetAttachParent()` |私人会员，`Components/SceneComponent.h:109-183` |
| `Actor->bHidden` | `IsHidden()` / `SetActorHiddenInGame(bool)` |私人会员，`GameFramework/Actor.h:365` |
| C++ 中的`GetComponentsByClass(...)`（C++ 名称为`K2_GetComponentsByClass`）| `GetComponents<T>(OutArray)` 或 `TInlineComponentArray<T*>` | “仅供蓝图使用”，`GameFramework/Actor.h:3801-3807` |
| `LightmapType` 关于基元 | `GetLightmapType()` / `SetLightmapType()` | `UE_DEPRECATED(5.5)` 于 `Components/PrimitiveComponent.h:359` |

<a id="common-mistakes"></a>
## 常见错误

[Code] **构造函数中的世界访问：** `GetWorld()` 在 CDO 上是 `nullptr`； `SpawnActor`，定时器和查找属于`BeginPlay`，组件绑定在`PostInitializeComponents`。

[Code] **跳过`Super::`：**每个生命周期覆盖都会调用其`Super::`（首先是`BeginPlay`；最后是`EndPlay(EndPlayReason)`）。 `AActor::EndPlay` 是将 `EndPlay` 转发给组件； `RouteEndPlay` 确保不会丢失 `Super::EndPlay` (`Actor.cpp:3230`)。

[Code] **`UPROPERTY` 之外的池化或缓存 Actor：** 普通的 `TArray<AMyProjectile*>` 成员对于 GC 是不可见的；声明`UPROPERTY() TArray<TObjectPtr<AMyProjectile>>`。对于非UObject代码中的非拥有引用，请使用`TWeakObjectPtr<AActor>`并检查`IsValid()`。

**构造函数中的`AttachToComponent`：**头文件允许在未注册的组件上使用它，但`SetupAttachment`是那里的预期调用（`SceneComponent.h:745-746`）；从`BeginPlay`开始使用`AttachToComponent`并检查其`bool`结果。

**`NewObject` 没有 `RegisterComponent`：** 组件永远不会获得渲染或物理状态，也永远不会Tick。如果它应该出现在“详细信息”面板中并且在序列化后仍然存在，也可以调用 `AddInstanceComponent`。

**没有 `FinishSpawning` 的延迟生成：** Actor 处于畸形状态 (`Actor.h:632`)；始终将 `SpawnActorDeferred` 与 `FinishSpawning` 配对。

**直接调用接口方法：** `Target->OnInteract(...)`绕过Blueprint实现者。使用`Implements<UMyInteractable>()`测试，通过`IMyInteractable::Execute_OnInteract(Target, ...)`调用。

[Code] **在`Tick`中轮询：**`if (HealthComp->IsDead())`每一帧都被绑定`OnDeath`替换一次；当不需要每帧工作时，禁用 `SetActorTickEnabled(false)` 勾选。

**假设`PostInitializeComponents`中存在儿童Actor：** `UChildActorComponent`孩子们可能会很晚才开始玩耍（`Actor.h:275`）；在`BeginPlay`中或之后阅读`GetChildActor()`。

**写入私有组件标志：** `bReplicates`、`bIsActive`、`bHasBegunPlay`、`RelativeLocation` 和 `bVisible` 是私有的；使用上表中列出的设置器和查询。

<a id="related-skills"></a>
## 相关技能

- `ue-cpp-foundations` — UCLASS/UPROPERTY/UFUNCTION 说明符、TObjectPtr 与 TWeakObjectPtr、子系统、GC 规则
- `ue-gameplay-framework` — GameMode、GameState、PlayerController、Pawn、Character，不使用 GAS 的伤害处理
- `ue-physics-collision` — 碰撞通道和轮廓、重叠和碰撞事件、扫描、异步物理刻度
- `ue-networking-replication` — SetReplicates，属性复制，OnRep，RPC，子对象复制，Iris
- `ue-gameplay-cameras` — USpringArmComponent、UCameraComponent、PlayerCameraManager，游戏相机插件
- `ue-blueprint-cpp-interop` — Blueprint-可实现的接口，BlueprintNativeEvent规则，Latent 操作，元说明符
- `ue-character-movement` — CharacterMovementComponent，机芯底座 API、CMC 与 Mover
- `ue-animation-system` — USkeletalMeshComponent 动画、AnimInstance、蒙太奇
- `ue-audio-system` — UAudioComponent 播放、衰减、MetaSounds
- `ue-niagara-effects` — UNiagaraComponent，系统生成，用户参数
- `ue-game-features` — ModularGameplay 组件，UGameFrameworkComponentManager，游戏功能操作
- `ue-gameplay-abilities` — UAbilitySystemComponent 放置在Actor身上
- `ue-state-trees` — UStateTreeComponent 在Actor和 AI 控制器上
- `ue-ai-navigation` — 感知和导航组件
- `ue-procedural-generation` — UProceduralMeshComponent、UDynamicMeshComponent，大规模实例化
- `ue-editor-tools` — 详细定制、编辑器实用程序小部件、UToolMenus 和编辑器子系统
- `ue-input-system` — 增强的输入操作、映射上下文、触发器、修改器和用户设置
- `ue-mass-entity` — Mass 处理器、片段、查询和实体特征
- `ue-materials-rendering` — 材质实例、参数集合、渲染目标和后期处理
- `ue-sequencer-cinematics` — 关卡序列、回放、电影摄影机和电影渲染图
- `ue-world-level-streaming` — 世界分区、关卡流、数据层和旅行
