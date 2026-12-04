<a id="actor-lifecycle-reference-ue-58"></a>
# Actor 生命周期参考 (UE 5.8)

`AActor` 和 `UActorComponent` 从生成或关卡加载到销毁的事件顺序，以及支持每个声明的标题行。事实来源：`Engine/Source/Runtime/Engine/Classes/GameFramework/Actor.h:243-278`的`AActor`类注释加上下面引用的声明（`Actor.h`、`Components/ActorComponent.h`、`Engine/EngineTypes.h`、`Engine/EngineBaseTypes.h`、`Engine/World.h`）。

<a id="initialization-order"></a>
## 初始化顺序

| ＃|钩子（逐字声明）|声明于 |火灾|
|---|---|---|---|
| [Code] 1 | `AActor()` | `Actor.h:288` |在类默认对象和每个实例上。没有世界，没有其他Actor。 `CreateDefaultSubobject`、`SetRootComponent`、`PrimaryActorTick` 配置，默认值。 |
| 2 | `virtual void PostLoad() override` | `Actor.h:2348` |Actor静态放置在关卡、编辑器和游戏玩法中。不要求新产生的Actor。 |
| 3 | `virtual void OnComponentCreated()`（组件）| `ActorComponent.h:1331` |当角色在编辑器或游戏中生成时的本机组件； Blueprint-在施工过程中创建的组件。不适用于从关卡加载的组件。 |
| 4 | `virtual void PreRegisterAllComponents()` | `Actor.h:3232` |具有原生根组件的水平放置的 Actor 和衍生的 Actor； Blueprint 没有本机根的Actor稍后在构建过程中进行注册。 |
| 5 | `void RegisterComponent()`→`virtual void OnRegister()`（组件）| `ActorComponent.h:1322`、`:830` |每个组件、编辑器和运行时。创建渲染和物理状态。可能分布在多个帧中，总是在`PreRegisterAllComponents`之后。 `UnregisterComponent()` + 重新注册后再次触发。 |
| 6 | `virtual void PostRegisterAllComponents()` | `Actor.h:3238` |所有Actor、剪辑师和游戏玩法。 |
| 7 | `virtual void PostActorCreated()` | `Actor.h:2937` |仅在构造脚本之前和本机组件存在之后生成的Actor（编辑器或游戏玩法）。当存在根组件时，位置和旋转已经设置。 |
| [DataAsset] 8 | `void UserConstructionScript()` | `Actor.h:2318` | Blueprint 构建脚本。 |
| 9 | `virtual void OnConstruction(const FTransform& Transform)` | `Actor.h:3445` | `ExecuteConstruction` 结束，在所有Blueprint 创建的组件被创建并注册之后。游戏玩法：仅生成Actor。编辑器：当Blueprint改变时重新运行。 |
| 10 | 10 `virtual void PreInitializeComponents()` | `Actor.h:3124` |仅限游戏玩法（以及一些编辑器预览），在任何组件上的 `InitializeComponent` 之前。 |
| 11 | 11 `virtual void Activate(bool bReset = false)`（组件）| `ActorComponent.h:580` |具有 `bAutoActivate` (`:317`) 组的组件；也适用于以后的手动激活。 |
| 12 | 12 `virtual void InitializeComponent()`（组件）| `ActorComponent.h:919` |具有 `bWantsInitializeComponent` (`:340`) 组的组件；每个游戏会话一次。 |
| 13 | `virtual void PostInitializeComponents()` | `Actor.h:3127` |游戏玩法和一些编辑器预览。所有组件初始化；世界可用。 |
| 14 | 14 `virtual void BeginPlay()`；组件：`virtual void BeginPlay()` | `Actor.h:2125`； `ActorComponent.h:936` |当关卡开始Tick时，仅限游戏。通常在`PostInitializeComponents`之后，“但对于网络或儿童Actor可能会延迟”（`Actor.h:275`）。 |

[Code] `PostInitProperties()` (`Actor.h:2343`) 是`UObject` 钩子，在构造函数和属性初始化之后运行，也在 CDO 上；保留它用于不需要世界的属性修复。

<a id="play"></a>
## BeginPlay

| 钩|声明于 |笔记|
|---|---|---|
| [Code] `virtual void Tick(float DeltaSeconds)` | `Actor.h:3060` |仅当`PrimaryActorTick.bCanEverTick`（`Actor.h:3056`注释）时。通过`SetActorTickEnabled(bool)` / `IsActorTickEnabled()` (`:2898, :2902`) 启用状态；通过 `SetActorTickInterval(float)` (`:2909`) 进行评分。 |
| [Code] `virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)` | `ActorComponent.h:976` |需要注册和`PrimaryComponentTick.bCanEverTick`（`:970`评论）。 `SetComponentTickEnabled(bool)`（`:1002`）。 |
| `virtual void AsyncPhysicsTickActor(float DeltaTime, float SimTime)` | `Actor.h:2930` | `bAsyncPhysicsTickEnabled` (`Actor.h:699`) 时的固定步长物理回调。由`ue-physics-collision`所有。 |
| `bool HasActorBegunPlay() const`、`bool IsActorInitialized() const` | `Actor.h:2145, :2139` |状态查询。 |

<a id="termination"></a>
## 终止

显式破坏：`bool Destroy(bool bNetForce = false, bool bShouldModifyLevel = true)` (`Actor.h:2327`) 导致`virtual void Destroyed()`（`Actor.h:3569`，“当该 actor 在游戏过程中或在编辑器中被显式破坏时调用，而不是在关卡流式传输或游戏结束期间调用”）。 `AActor::Destroyed()` 运行 `RouteEndPlay(EEndPlayReason::Destroyed)`，然后运行 ​​Blueprint `ReceiveDestroyed()` 事件和 `OnDestroyed` 委托 (`Actor.cpp:3311-3316`)。

[Code] `virtual void EndPlay(const EEndPlayReason::Type EndPlayReason)` (`Actor.h:2132`) 出于以下各种原因运行。基本实现在每个已开始播放的组件上调用 `EndPlay(EndPlayReason)` (`Actor.cpp:3277-3281`)，因此缺少 `Super::EndPlay` 会跳过组件清理； `RouteEndPlay` 恰恰确保了这一点（`Actor.cpp:3229-3230`）。继续拆卸组件`virtual void UninitializeComponent()` (`ActorComponent.h:955`)、`virtual void OnUnregister()` (`:835`) 和`virtual void OnComponentDestroyed(bool bDestroyingHierarchy)` (`:1338`)。

代表：`OnEndPlay`（`FActorEndPlaySignature`、`Actor.h:208, :2339`）和`OnDestroyed`（`FActorDestroyedSignature`、`Actor.h:207, :2335`）。

<a id="eendplayreason-engineenginetypesh3670-3685"></a>
### `EEndPlayReason` (`Engine/EngineTypes.h:3670-3685`)

```cpp
namespace EEndPlayReason
{
    enum Type : int
    {
        Destroyed,          // the Actor or Component is explicitly destroyed
        LevelTransition,    // the world is being unloaded for a level transition
        EndPlayInEditor,    // the world is being unloaded because PIE is ending
        RemovedFromWorld,   // the level it is a member of is streamed out
        Quit,               // the application is being exited
    };
}
```

| 原因 |播放效果？ |保持状态？ |释放资源、清除计时器、解除委托绑定？ |
|---|---|---|---|
| `Destroyed` |可选|如果对象是持久的 |是的 |
| `LevelTransition` |没有 |如果需要|是的 |
| `EndPlayInEditor` |没有 |没有 |是的 |
| `RemovedFromWorld` |没有 |如果需要|是的 |
| `Quit` |没有 |如果需要|是的 |

```cpp
void AMyActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    GetWorldTimerManager().ClearAllTimersForObject(this);   // Actor.h:3769, TimerManager.h
    Super::EndPlay(EndPlayReason);                          // forwards EndPlay to components
}
```

<a id="tick-functions-and-groups"></a>
## Tick 功能和组

`FTickFunction` (`Engine/EngineBaseTypes.h:183`): `TickGroup` (`:196`), `EndTickGroup` (`:204`), `bTickEvenWhenPaused` (`:209`), `bCanEverTick` (`:213`), `bStartWithTickEnabled` (`:217`), `bAllowTickOnDedicatedServer` (`:221`), `bHighPriority` (`:227`), `bRunOnAnyThread` (`:230`), `TickInterval`（`:258`）； `SetTickFunctionEnable(bool bInEnabled)`（`:364`），`AddPrerequisite(UObject* TargetObject, struct FTickFunction& TargetTickFunction)`（`:426`）。子类型`FActorTickFunction` (`:566`) 和`FActorComponentTickFunction` (`:612`)。

`ETickingGroup`（`Engine/EngineBaseTypes.h:83-109`）：

```
Frame start
  ├─ TG_PrePhysics       default; input, movement requests, AI decisions
  ├─ TG_StartPhysics     UMETA(Hidden): engine starts the physics step
  ├─ TG_DuringPhysics    runs while physics simulates; do not read this frame's physics results
  ├─ TG_EndPhysics       UMETA(Hidden): engine finishes the physics step
  ├─ TG_PostPhysics      camera, IK, cloth, anything reading final physics transforms
  ├─ TG_PostUpdateWork   last gameplay group
  ├─ TG_LastDemotable    UMETA(Hidden): engine-internal
  └─ TG_NewlySpawned     UMETA(Hidden): engine-internal (actors spawned mid-frame)
Frame end
```

`ELevelTick`（`EngineBaseTypes.h:69-78`）：`LEVELTICK_TimeOnly`、`LEVELTICK_ViewportsOnly`、`LEVELTICK_All`、`LEVELTICK_PauseTick`；传递给 `TickComponent` 作为 `TickType`。

```cpp
AMyActor::AMyActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostPhysics;
}

UMyComponent::UMyComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;     // or SetTickGroup(TG_PostPhysics) at runtime (ActorComponent.h:1351)
}
```

跨对象排序：`AddTickPrerequisiteActor(AActor* PrerequisiteActor)` / `AddTickPrerequisiteComponent(UActorComponent* PrerequisiteComponent)` (`Actor.h:2093, :2097`; `ActorComponent.h:1355, :1359`) 和匹配的 `RemoveTickPrerequisite*` (`Actor.h:2101`; `ActorComponent.h:1363, :1367`)。

<a id="network-timing"></a>
## 网络 Tick 时序

单人游戏顺序保留在服务器上。对客户：

| 钩|声明于 |标题评论 |
|---|---|---|
| `virtual void PreNetReceive() override` | `Actor.h:2943` | “始终在从远程接收属性之前立即调用。” |
| `virtual void PostNetReceive() override` | `Actor.h:2946` | “从远程接收到属性后总是立即调用。”每个属性批次都会触发，而不仅仅是第一个。 |
| `virtual void PostNetReceiveRole()` | `Actor.h:2949` | “总是在从远程接收到新角色后立即调用。” |
| `virtual void PostNetInit()` | `Actor.h:2958` | “总是在生成并读取复制属性后立即调用。”一次性客户端初始化挂钩。 |
| [Code] `virtual void OnRep_ReplicatedMovement()`、`OnRep_Owner()`、`OnRep_Instigator()`、`OnRep_AttachmentReplication()` | `Actor.h:2962, :600, :1015, :859` |引擎`OnRep_`通知您可以覆盖（调用`Super`）。 |
| `BeginPlay()` | `Actor.h:275` 评论 | “对于网络Actor或儿童Actor来说可能会延迟。” |

[Code] 不要假设客户端`BeginPlay`看到与服务器相同的初始属性值；当逻辑依赖于复制状态时，从`OnRep_`函数或`PostNetInit`初始化。使用 `SetReplicates(bool bInReplicates)` 启用Actor 复制（`Actor.h:759`；`bReplicates` 在 `:587-593` 处受保护），使用 `SetIsReplicated(bool ShouldReplicate)` 进行组件复制（`ActorComponent.h:634`；`bReplicates` 是私有的）构造函数中的`:264-267`）或`SetIsReplicatedByDefault(const bool bNewReplicates)`（`:1471`）。属性规则、`DOREPLIFETIME`、RPC 和Iris 归`ue-networking-replication` 所有。

<a id="deferred-spawn-sequence"></a>
## 延迟生成序列

`UWorld::SpawnActorDeferred<T>(UClass* Class, FTransform const& Transform, AActor* Owner = nullptr, APawn* Instigator = nullptr, ESpawnActorCollisionHandlingMethod CollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::Undefined, ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot)` (`World.h:3851-3870`) 用`bDeferConstruction = true` 填充`FActorSpawnParameters` 并调用`SpawnActor(Class, &Transform, SpawnInfo)`。

```
SpawnActorDeferred<T>()
  → AActor::AActor()                         constructor, CreateDefaultSubobject calls
  → AActor::PostActorCreated()               Actor.h:2937
  [construction deferred: OnConstruction has NOT run, BeginPlay has NOT run]
  [set properties on the actor here]

Actor->FinishSpawning(Transform)             Actor.h:3117
  → UserConstructionScript / OnConstruction(const FTransform&)
  → PreInitializeComponents → InitializeComponent (per component) → PostInitializeComponents
  → BeginPlay                                if the world has begun play
```

`FinishSpawning(const FTransform& Transform, bool bIsDefaultTransform = false, const FComponentInstanceDataCache* InstanceDataCache = nullptr, ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::OverrideRootScale)`（`Actor.h:3117`）。 `bHasFinishedSpawning` (`Actor.h:632-633`)：“如果没有，则Actor 处于格式错误的状态。” Blueprint 可调用孪生是 `UGameplayStatics::FinishSpawningActor(AActor* Actor, const FTransform& SpawnTransform, ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot)` (`Kismet/GameplayStatics.h:71`)。注意三种不同的比例默认值（`MultiplyWithRoot`用于生成模板和 Kismet 助手，`OverrideRootScale`用于`AActor::FinishSpawning`）；当根具有非单位默认比例时显式传递该方法。

`ESpawnActorScaleMethod` (`Actor.h:87-94`)：`OverrideRootScale`、`MultiplyWithRoot`、`SelectDefaultAtRuntime`（隐藏）。

<a id="child-actors"></a>
## 子 Actor

`UChildActorComponent`（`Components/ChildActorComponent.h:84`，派生`USceneComponent`）在组件变换中生成并拥有一个嵌套的actor。

| 会员|线路|
|---|---|
| `void SetChildActorClass(TSubclassOf<AActor> InClass)` / `void SetChildActorClass(TSubclassOf<AActor> InClass, AActor* NewChildActorTemplate)` | `:95, :110` |
| `TSubclassOf<AActor> GetChildActorClass() const` | `:112` |
| `AActor* GetChildActor() const`、`AActor* GetChildActorTemplate() const` | `:216, :217` |
| `virtual void CreateChildActor(TFunction<void(AActor*)> CustomizerFunc = nullptr)`、`void DestroyChildActor()` | `:211, :227` |
| `FOnChildActorCreated& OnChildActorCreated()` | `:214` |
| [Code] 覆盖：`OnRegister`、`OnUnregister`、`BeginPlay`、`OnComponentDestroyed(bool)` | `:196-200` |

从儿童一侧：`bool IsChildActor() const` (`Actor.h:3185`)、`UChildActorComponent* GetParentComponent() const` (`:3222`)、`AActor* GetParentActor() const` (`:3226`)。童星`BeginPlay`“可以延迟”（`Actor.h:275`）；从父级的 `BeginPlay` 或更高版本读取 `GetChildActor()`，而不是从 `PostInitializeComponents`。

<a id="component-lifecycle-inside-an-actor"></a>
## Actor 内的组件生命周期

```
CreateDefaultSubobject<T>(FName) / NewObject<T>(Owner, FName)     Object.h:151, UObjectGlobals.h:1973
  → OnComponentCreated()                 ActorComponent.h:1331   native components on spawn
  → RegisterComponent()                  :1322                   (or automatic for default subobjects)
  → OnRegister()                         :830
  → CreateRenderState_Concurrent(FRegisterComponentContext* Context)   :850   if ShouldCreateRenderState()
  → OnCreatePhysicsState()               :871                    if ShouldCreatePhysicsState()
  → Activate(bool bReset = false)        :580                    if bAutoActivate
  → InitializeComponent()                :919                    if bWantsInitializeComponent
  → BeginPlay()                          :936
  → TickComponent(...)                   :976                    every frame while ticking

  → EndPlay(const EEndPlayReason::Type)  :949
  → UninitializeComponent()              :955
  → OnUnregister()                       :835
  → DestroyRenderState_Concurrent()      :868
  → OnDestroyPhysicsState()              :874
  → DestroyComponent(bool bPromoteChildren = false)   :1328
  → OnComponentDestroyed(bool bDestroyingHierarchy)   :1338
```

状态查询（后面的位域是私有的，`ActorComponent.h:357-371`）：`HasBeenCreated()`（`:505`）、`HasBeenInitialized()`（`:508`）、`HasBegunPlay()`（`:514`）、`IsBeingDestroyed()` （`:520`）、`IsRegistered()`（`:1316`）、`IsActive()`（`:607`）、`IsRenderStateCreated()`（`:1172`）、`IsPhysicsStateCreated()`（`:1184`）。

在不破坏组件的情况下重新创建状态：`ReregisterComponent()` (`:1347`)、`RecreateRenderState_Concurrent()` (`:1166`)、`RecreatePhysicsState()` (`:1169`)、`MarkRenderStateDirty()` (`:1128`)。

组件是如何存在的：`EComponentCreationMethod CreationMethod` (`ActorComponent.h:431`)，其值为`Native`、`SimpleConstructionScript`、`UserConstructionScript`、`Instance` (`Engine/Public/ComponentInstanceDataCache.h:28-34`)；帮手`bool IsCreatedByConstructionScript() const`（`:526`）。使用 `NewObject` + `RegisterComponent` + `AActor::AddInstanceComponent(UActorComponent* Component)` (`Actor.h:4348`) 添加的组件会落在 `InstanceComponents` (`Actor.h:4340`) 中。

<a id="what-is-safe-at-each-stage"></a>
## 各阶段可安全执行的操作

| 舞台| `GetWorld()` |其他Actor |自有组件|典型作品|
|---|---|---|---|---|
| [Code] 构造函数| CDO 上的`nullptr` |没有 |仅创建 (`CreateDefaultSubobject`, `SetupAttachment`) |默认，勾选配置 |
| [Code] `PostLoad` |是的 |没有 |阅读 |水平Actor的数据修复|
| [Code] `PostActorCreated` / `OnConstruction` |是的 |不保证初始化|是的，包括Blueprint在`OnConstruction`中创建的 |必须在编辑器中重新运行的程序组件设置 |
| [Code] `PreInitializeComponents` |是的 |不保证初始化|已创建，尚未初始化 |不能存在于构造函数中的预初始化设置 |
| [Code] `PostInitializeComponents` |是的 |存在关卡负载Actor；不要假设他们的`BeginPlay`跑了|初始化 |绑定到自己的组件 |
| [Code] `BeginPlay` |是的 |是的 |是的 |游戏逻辑、生成、计时器 |
| [Code] `Tick` |是的 |是的 |是的 |仅限每帧 |
| [Code] `EndPlay` |是的 |可能已经结束了 |是的 |清除定时器、解除绑定、保存|
| [Code] `Destroyed` |是的 |避免 |部分拆除 |最小 |
