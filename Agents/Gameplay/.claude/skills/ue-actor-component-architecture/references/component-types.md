<a id="component-types-reference-ue-58"></a>
# 组件类型参考 (UE 5.8)

具有继承、头文件路径、逐字成员签名和创建片段的内置组件类。路径是相对于 `Engine/Source/Runtime/Engine/Classes/` 的，除非模块或插件被命名。下面的每个类都存在于 5.8 头文件中。

<a id="inheritance-hierarchy"></a>
## 继承层次结构

```
UObject
  └── UActorComponent                          Components/ActorComponent.h
        ├── UMovementComponent                 GameFramework/MovementComponent.h        → ue-character-movement
        │     ├── UProjectileMovementComponent GameFramework/ProjectileMovementComponent.h
        │     ├── URotatingMovementComponent   GameFramework/RotatingMovementComponent.h
        │     ├── UInterpToMovementComponent   Components/InterpToMovementComponent.h
        │     └── UNavMovementComponent → UPawnMovementComponent → UFloatingPawnMovement, UCharacterMovementComponent
        ├── UTimelineComponent                 Components/TimelineComponent.h
        └── USceneComponent                    Components/SceneComponent.h
              ├── UChildActorComponent         Components/ChildActorComponent.h
              ├── UAudioComponent              Components/AudioComponent.h               → ue-audio-system
              ├── UDecalComponent              Components/DecalComponent.h
              ├── UPostProcessComponent        Components/PostProcessComponent.h
              ├── USceneCaptureComponent → USceneCaptureComponent2D   Components/SceneCaptureComponent2D.h
              ├── UPhysicsConstraintComponent  PhysicsEngine/PhysicsConstraintComponent.h → ue-physics-collision
              ├── USpringArmComponent          GameFramework/SpringArmComponent.h        → ue-gameplay-cameras
              ├── UCameraComponent             Camera/CameraComponent.h                  → ue-gameplay-cameras
              ├── ULightComponentBase          Components/LightComponentBase.h
              │     ├── USkyLightComponent     Components/SkyLightComponent.h
              │     └── ULightComponent → UDirectionalLightComponent
              │           └── ULocalLightComponent → URectLightComponent; UPointLightComponent → USpotLightComponent
              └── UPrimitiveComponent          Components/PrimitiveComponent.h
                    ├── UShapeComponent → UCapsuleComponent, UBoxComponent, USphereComponent
                    ├── UArrowComponent, UBillboardComponent, UTextRenderComponent, USplineComponent
                    ├── UFXSystemComponent → UNiagaraComponent   (Niagara plugin)         → ue-niagara-effects
                    └── UMeshComponent         Components/MeshComponent.h
                          ├── UStaticMeshComponent → UInstancedStaticMeshComponent → UHierarchicalInstancedStaticMeshComponent; USplineMeshComponent
                          ├── USkinnedMeshComponent → USkeletalMeshComponent, UPoseableMeshComponent
                          └── UWidgetComponent   (UMG module)                            → ue-ui-umg-slate
```

`UProceduralMeshComponent` 存在于 `ProceduralMeshComponent` 插件 (`Plugins/Runtime/ProceduralMeshComponent`) 中； `UDynamicMeshComponent` 在`GeometryFramework` 模块中。两者均属于`ue-procedural-generation`所有。

<a id="layer-1-uactorcomponent"></a>
## 第 1 层：UActorComponent

**标题**：`Components/ActorComponent.h`。每个组件的基础；没有变换。

公共配置（除非另有说明，所有`uint8 x:1`位字段）：

| 会员|线路|目的|
|---|---|---|
| [Code] `struct FActorComponentTickFunction PrimaryComponentTick` | `:177` |在构造函数中设置`bCanEverTick`、`bStartWithTickEnabled`、`TickGroup`、`TickInterval` |
| `TArray<FName> ComponentTags` | `:181` |分组；使用 `ComponentHasTag(FName Tag) const` (`:552`) 查询 |
| `bAutoActivate` | `:317` |组件在初始化期间激活自身 |
| `bWantsInitializeComponent` | `:340` |启用 `InitializeComponent()` / `UninitializeComponent()` |
| `bTickInEditor` | `:294` | Tick 编辑时 |
| `bIsEditorOnly` | `:344` |从非编辑器版本中删除 |
| `EComponentCreationMethod CreationMethod` | `:431` | `Native`、`SimpleConstructionScript`、`UserConstructionScript`、`Instance` |

`bReplicates` (`:267`) 和`bIsActive` (`:322`) 是私有的：使用`SetIsReplicated(bool ShouldReplicate)` (`:634`), `SetIsReplicatedByDefault(const bool bNewReplicates)` (`:1471`)， `GetIsReplicated() const`（`:637`），`IsActive() const`（`:607`）。

[Code] 要覆盖的虚拟值（逐字）：

```cpp
virtual void OnComponentCreated();                                            // :1331
virtual void OnRegister();                                                    // :830
virtual void OnUnregister();                                                  // :835
virtual void InitializeComponent();                                           // :919  requires bWantsInitializeComponent
virtual void UninitializeComponent();                                         // :955
virtual void BeginPlay();                                                     // :936
virtual void EndPlay(const EEndPlayReason::Type EndPlayReason);               // :949
virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction); // :976
virtual void Activate(bool bReset = false);                                   // :580
virtual void Deactivate();                                                    // :586
virtual bool ShouldActivate() const;                                          // :807  return false to block activation
virtual void OnComponentDestroyed(bool bDestroyingHierarchy);                 // :1338
virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override; // :1246
```

用于：生命值、耐力、库存、冷却时间、状态效果、每个Actor保存数据、AI黑板桥。创作：

```cpp
// Constructor
HealthComp = CreateDefaultSubobject<UMyHealthComponent>(TEXT("Health"));

// Runtime (inside an AActor member function)
UMyHealthComponent* Runtime = NewObject<UMyHealthComponent>(this, TEXT("RuntimeHealth"));
Runtime->RegisterComponent();
AddInstanceComponent(Runtime);
```

<a id="layer-2-uscenecomponent"></a>
## 第 2 层：USceneComponent

**标题**：`Components/SceneComponent.h`。添加相对变换和附件树。

具有公共访问器的私有数据（不要直接写入成员）：

| 私人会员（专线）|阅读 |写 |
|---|---|---|
| `FVector RelativeLocation` (`:139`) | `FVector GetRelativeLocation() const` (`:1435`) | `void SetRelativeLocation(FVector NewLocation, bool bSweep=false, FHitResult* OutSweepHitResult=nullptr, ETeleportType Teleport = ETeleportType::None)` (`:434`) |
| `FRotator RelativeRotation` (`:143`) | `FRotator GetRelativeRotation() const` (`:1478`) | `void SetRelativeRotation(FRotator NewRotation, bool bSweep=false, FHitResult* OutSweepHitResult=nullptr, ETeleportType Teleport = ETeleportType::None)` (`:447`) |
| `FVector RelativeScale3D` (`:150`) | `FVector GetRelativeScale3D() const` (`:1521`) | `void SetRelativeScale3D(FVector NewScale3D)` (`:473`) |
| `TObjectPtr<USceneComponent> AttachParent` (`:109`) | `USceneComponent* GetAttachParent() const` (`:701`) |下面的附件API |
| `FName AttachSocketName` (`:113`) | `FName GetAttachSocketName() const` (`:705`) |下面的附件API |
| `TArray<TObjectPtr<USceneComponent>> AttachChildren` (`:119`) | `const TArray<TObjectPtr<USceneComponent>>& GetAttachChildren() const` (`:697`) |下面的附件API |
| `bAbsoluteLocation/Rotation/Scale` (`:171-179`) | `IsUsingAbsoluteLocation() const` (`:1574`) | `SetUsingAbsoluteLocation(const bool)` (`:1580`)、`SetUsingAbsoluteRotation` (`:1605`)、`SetUsingAbsoluteScale` (`:1629`) |
| `bVisible` (`:183`) | `virtual bool IsVisible() const` (`:853`), `GetVisibleFlag() const` (`:1649`) | `void SetVisibility(bool bNewVisibility, bool bPropagateToChildren=false)` (`:917`) |

公共：`TEnumAsByte<EComponentMobility::Type> Mobility`（`:303`）与`virtual void SetMobility(EComponentMobility::Type NewMobility)`（`:1296`）和`GetMobility() const`（`:1666`）； `bHiddenInGame` (`:226`) 与 `void SetHiddenInGame(bool NewHidden, bool bPropagateToChildren=false)` (`:933`)。

世界空间变换：`GetComponentLocation()` (`:1066`)、`GetComponentRotation()` (`:1072`)、`GetComponentQuat()` (`:1078`)、`GetComponentScale()` (`:1084`)、 `GetRelativeTransform()`（`:465`），`GetForwardVector()`/`GetUpVector()`/`GetRightVector()`（`:678-686`）； `SetWorldLocation(FVector NewLocation, bool bSweep=false, FHitResult* OutSweepHitResult=nullptr, ETeleportType Teleport = ETeleportType::None)` (`:561`), `SetWorldRotation(FRotator ...)` (`:575`), `SetWorldTransform(const FTransform& NewTransform, ...)` (`:598`), `SetRelativeTransform(const FTransform& NewTransform, ...)` (`:461`), `AddWorldOffset(FVector DeltaLocation, ...)` （`:613`）、`AddLocalOffset`（`:517`）、`AddLocalRotation`（`:530`）。碰撞感知移动：`bool MoveComponent(const FVector& Delta, const FRotator& NewRotation, bool bSweep, FHitResult* Hit=NULL, EMoveComponentFlags MoveFlags = MOVECOMP_NoFlags, ETeleportType Teleport = ETeleportType::None)` (`:1042`)。插座：`virtual FTransform GetSocketTransform(FName InSocketName, ERelativeTransformSpace TransformSpace = RTS_World) const` (`:801`)、`GetSocketLocation` (`:809`)、`GetSocketRotation` (`:817`)、`DoesSocketExist` (`:832`)。

附件（`Engine/EngineTypes.h`规则）：

```cpp
// Constructor / unregistered component                                       SceneComponent.h:734
Child->SetupAttachment(Parent);
Child->SetupAttachment(Parent, TEXT("SocketName"));

// Registered component at runtime                                              SceneComponent.h:752
Child->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform);
Child->AttachToComponent(Parent, FAttachmentTransformRules::KeepWorldTransform);
Child->AttachToComponent(Parent, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("SocketName"));
Child->AttachToComponent(Parent, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, EAttachmentRule::KeepRelative, /*bInWeldSimulatedBodies=*/true));

// Detach                                                                       SceneComponent.h:786
Child->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
Child->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
```

| `FAttachmentTransformRules` 预设 (`EngineTypes.h:78-81`) |地点 |旋转|规模|典型用途|
|---|---|---|---|---|
| `KeepRelativeTransform` |相对 |相对 |相对 |保持当前本地偏移|
| `KeepWorldTransform` |世界 |世界 |世界 |对象已在世界中定位 |
| `SnapToTargetIncludingScale` |目标|目标|目标|硬卡扣至插座，采用母秤 |
| `SnapToTargetNotIncludingScale` |目标|目标|拥有 |硬卡入插座，保持自己的规模|

`EAttachmentRule`（`EngineTypes.h:62-71`）：`KeepRelative`、`KeepWorld`、`SnapToTarget`。 `EDetachmentRule`（`:112-118`）：`KeepRelative`、`KeepWorld`。树查询：`GetChildrenComponents(bool bIncludeAllDescendants, TArray<USceneComponent*>& Children) const` (`:725`)、`GetParentComponents(TArray<USceneComponent*>& Parents) const` (`:709`)、`IsAttachedTo(const USceneComponent* TestComp) const` (`:1311`)、`GetAttachmentRootActor() const` (`:1302`)。虚拟挂钩：`virtual void OnAttachmentChanged()` (`:1063`)、`virtual void OnChildAttached(USceneComponent* ChildComponent)` (`:1343`)、`virtual void OnChildDetached(USceneComponent* ChildComponent)` (`:1349`)。

使用裸的`USceneComponent`作为枢轴或组节点：

```cpp
GroupPivot = CreateDefaultSubobject<USceneComponent>(TEXT("GroupPivot"));
GroupPivot->SetupAttachment(GetRootComponent());
MeshA->SetupAttachment(GroupPivot);
MeshB->SetupAttachment(GroupPivot);   // rotate GroupPivot to rotate both meshes
```

<a id="layer-3-uprimitivecomponent"></a>
## 第三层：UPrimitiveComponent

**标题**：`Components/PrimitiveComponent.h`。添加渲染代理、碰撞几何体、物理体（`FBodyInstance BodyInstance`、`:1445`）和重叠/命中事件。通道、轮廓、轨迹和物理力归`ue-physics-collision`所有；入口点是：

```cpp
virtual void SetCollisionEnabled(ECollisionEnabled::Type NewType);                                   // :2026  NoCollision, QueryOnly, PhysicsOnly, QueryAndPhysics, ProbeOnly, QueryAndProbe
virtual void SetCollisionProfileName(FName InCollisionProfileName, bool bUpdateOverlaps=true);       // :2036
virtual void SetCollisionObjectType(ECollisionChannel Channel);                                      // :2047
virtual void SetCollisionResponseToChannel(ECollisionChannel Channel, ECollisionResponse NewResponse); // :2944
virtual void SetCollisionResponseToAllChannels(ECollisionResponse NewResponse);                      // :2952
void SetGenerateOverlapEvents(bool bInGenerateOverlapEvents);                                        // :418
virtual void SetSimulatePhysics(bool bSimulate);                                                     // :1661
virtual void AddImpulse(FVector Impulse, FName BoneName = NAME_None, bool bVelChange = false);       // :1692
virtual void AddForce(FVector Force, FName BoneName = NAME_None, bool bAccelChange = false);         // :1759
```

事件（动态多播，`:1457-1475`）：`OnComponentHit`（`FComponentHitSignature`：`UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, FVector NormalImpulse, const FHitResult& Hit`）、`OnComponentBeginOverlap`（`FComponentBeginOverlapSignature`：`UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult`）、`OnComponentEndOverlap` （`FComponentEndOverlapSignature`：`UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex`）。将`AddDynamic`绑定到参数完全匹配的`UFUNCTION()`。

渲染切换：`SetCastShadow(bool NewCastShadow)` (`:1965`)、`SetOwnerNoSee(bool)` (`:1953`)、`SetOnlyOwnerSee(bool)` (`:1957`)、`SetRenderCustomDepth(bool)` (`:2092`)、 `SetCustomDepthStencilValue(int32)`（`:2096`）。光照贴图类型为`GetLightmapType()`/`SetLightmapType()`（`:359`，公共字段已弃用）。

<a id="mesh-components"></a>
## 网格组件

<a id="ustaticmeshcomponent-componentsstaticmeshcomponenth"></a>
### UStaticMeshComponent (`Components/StaticMeshComponent.h`)

刚性网格。 `virtual bool SetStaticMesh(UStaticMesh* NewMesh)`（`:450`）；材料通过`UMeshComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)` (`MeshComponent.h:121`)。

```cpp
// Constructor
MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
SetRootComponent(MeshComp);
MeshComp->SetMobility(EComponentMobility::Movable);

static ConstructorHelpers::FObjectFinder<UStaticMesh> MeshAsset(TEXT("/Game/Meshes/MyCrate")); // UObject/ConstructorHelpers.h:77
if (MeshAsset.Succeeded())
{
    MeshComp->SetStaticMesh(MeshAsset.Object);
}

// Runtime
MeshComp->SetStaticMesh(NewMesh);
MeshComp->SetMaterial(0, MaterialInstance);
```

<a id="uskeletalmeshcomponent-componentsskeletalmeshcomponenth"></a>
### USkeletalMeshComponent (`Components/SkeletalMeshComponent.h`)

带骨架的蒙皮网格；动画设置归`ue-animation-system`所有。

| 会员|线路|
|---|---|
| `void SetSkeletalMeshAsset(USkeletalMesh* NewMesh)` | `:369` |
| `virtual void SetAnimInstanceClass(class UClass* NewClass)` | `:1096` |
| `class UAnimInstance* GetAnimInstance() const` | `:1111` |
| `virtual FTransform GetSocketTransform(FName InSocketName, ERelativeTransformSpace TransformSpace = RTS_World) const override` | `SkinnedMeshComponent.h:1360` |
| `float UAnimInstance::Montage_Play(UAnimMontage* MontageToPlay, float InPlayRate = 1.f, ...)` | `Animation/AnimInstance.h:626` |

直接骨骼姿势位于`UPoseableMeshComponent`（`Components/PoseableMeshComponent.h`）：`void SetBoneLocationByName(FName BoneName, FVector InLocation, EBoneSpaces::Type BoneSpace)`（`:37`）。

```cpp
CharMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("CharMesh"));
CharMesh->SetupAttachment(GetRootComponent());

// Runtime
if (UAnimInstance* Anim = CharMesh->GetAnimInstance())
{
    Anim->Montage_Play(AttackMontage);
}
const FTransform MuzzleTransform = CharMesh->GetSocketTransform(TEXT("Muzzle"));
```

<a id="uinstancedstaticmeshcomponent-componentsinstancedstaticmeshcomponenth"></a>
### UInstancedStaticMeshComponent (`Components/InstancedStaticMeshComponent.h`)

一次绘制调用中一个网格的多个实例。 `UHierarchicalInstancedStaticMeshComponent` 为每个集群添加 LOD/剔除。

| 会员|线路|
|---|---|
| `virtual int32 AddInstance(const FTransform& InstanceTransform, bool bWorldSpace = false)` | `:271` |
| `virtual TArray<int32> AddInstances(const TArray<FTransform>& InstanceTransforms, bool bShouldReturnIndices, bool bWorldSpace = false, bool bUpdateNavigation = true)` | `:275` |
| `virtual bool UpdateInstanceTransform(int32 InstanceIndex, const FTransform& NewInstanceTransform, bool bWorldSpace=false, bool bMarkRenderStateDirty=false, bool bTeleport=false)` | `:375` |
| `virtual bool BatchUpdateInstancesTransforms(int32 StartInstanceIndex, const TArray<FTransform>& NewInstancesTransforms, bool bWorldSpace=false, bool bMarkRenderStateDirty=false, bool bTeleport=false)` | `:388` |
| `virtual bool RemoveInstance(int32 InstanceIndex)` | `:417` |
| `virtual void ClearInstances()` | `:431` |

```cpp
void AMyForest::BuildInstances(const TArray<FTransform>& Transforms)
{
    TreeISM->ClearInstances();
    TreeISM->AddInstances(Transforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
}
```

<a id="shape-components-componentsshapecomponenth-base"></a>
## 形状组件（`Components/ShapeComponent.h`底座）

触发器和角色碰撞的不可见碰撞体积。

| 类 |标题|尺寸API |
|---|---|---|
| `UCapsuleComponent` | `Components/CapsuleComponent.h` | `InitCapsuleSize(float InRadius, float InHalfHeight)`（`:182`，构造函数），`SetCapsuleSize(float InRadius, float InHalfHeight, bool bUpdateOverlaps=true)`（`:48`）|
| `UBoxComponent` | `Components/BoxComponent.h` | `InitBoxExtent(const FVector& InBoxExtent)` (`:64`), `SetBoxExtent(FVector InBoxExtent, bool bUpdateOverlaps=true)` (`:39`) |
| `USphereComponent` | `Components/SphereComponent.h` | `InitSphereRadius(float InSphereRadius)` (`:65`), `SetSphereRadius(float InSphereRadius, bool bUpdateOverlaps=true)` (`:33`) |

[Code] 绑定处理程序在类主体中声明为 `UFUNCTION()`，并带有 `FComponentBeginOverlapSignature` 参数：`void OnOverlapBegin(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);`

```cpp
// Trigger volume, set up in the AMyTriggerVolume constructor
TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerZone"));
TriggerBox->SetupAttachment(GetRootComponent());
TriggerBox->InitBoxExtent(FVector(200.f, 200.f, 100.f));       // half extents
TriggerBox->SetCollisionProfileName(TEXT("Trigger"));
TriggerBox->OnComponentBeginOverlap.AddDynamic(this, &AMyTriggerVolume::OnOverlapBegin);
```

`ACharacter` 已拥有`UCapsuleComponent` 根 (`GetCapsuleComponent()`)；参见`ue-gameplay-framework`。

<a id="special-components"></a>
## 特殊组件

<a id="uchildactorcomponent-componentschildactorcomponenth"></a>
### UChildActorComponent (`Components/ChildActorComponent.h`)

在组件变换中嵌入另一个Actor。 `void SetChildActorClass(TSubclassOf<AActor> InClass)`（`:95`）、`AActor* GetChildActor() const`（`:216`）、`virtual void CreateChildActor(TFunction<void(AActor*)> CustomizerFunc = nullptr)`（`:211`）、`void DestroyChildActor()`（`:227`）。 [actor-lifecycle.md](actor-lifecycle.md#child-actors) 中的生命周期计时。

```cpp
// Constructor
ChildActorComp = CreateDefaultSubobject<UChildActorComponent>(TEXT("ChildActor"));
ChildActorComp->SetupAttachment(GetRootComponent());
ChildActorComp->SetChildActorClass(AMyTurret::StaticClass());

// BeginPlay or later
AMyTurret* Turret = Cast<AMyTurret>(ChildActorComp->GetChildActor());
```

<a id="uarrowcomponent-componentsarrowcomponenth"></a>
### UArrowComponent (`Components/ArrowComponent.h`)

生成点和面向的方向小工具。 `FColor ArrowColor`（`:25`），`float ArrowSize`（`:29`），`float ArrowLength`（`:33`）；与`SetHiddenInGame(true)`一起隐藏在游戏中。

<a id="uwidgetcomponent-runtimeumgpubliccomponentswidgetcomponenth-module-umg"></a>
### UWidgetComponent（`Runtime/UMG/Public/Components/WidgetComponent.h`，模块`UMG`）

在世界或屏幕空间中渲染`UUserWidget`。 `void SetWidgetClass(TSubclassOf<UUserWidget> InWidgetClass)` (`:338`), `virtual UUserWidget* GetWidget() const` (`:207`), `void SetDrawSize(FVector2D Size)` (`:255`), `void SetDrawAtDesiredSize(bool bInDrawAtDesiredSize)` (`:321`), `void SetWidgetSpace(EWidgetSpace NewSpace)` （`:344`；`EWidgetSpace::World`，`EWidgetSpace::Screen`）。小部件创作归`ue-ui-umg-slate`所有。

```cpp
// Build.cs: PublicDependencyModuleNames.Add("UMG");
HealthBarWidget = CreateDefaultSubobject<UWidgetComponent>(TEXT("HealthBar"));
HealthBarWidget->SetupAttachment(GetRootComponent());
HealthBarWidget->SetWidgetClass(UMyHealthBarWidget::StaticClass());
HealthBarWidget->SetDrawSize(FVector2D(200.f, 50.f));
HealthBarWidget->SetWidgetSpace(EWidgetSpace::Screen);
```

<a id="utimelinecomponent-componentstimelinecomponenth"></a>
### UTimelineComponent (`Components/TimelineComponent.h`)

曲线驱动的值回放，无需勾选自己的插值；直接源自`UActorComponent`。

<a id="audio-and-effects"></a>
## 音频和效果

<a id="uaudiocomponent-componentsaudiocomponenth-owned-by-ue-audio-system"></a>
### UAudioComponent (`Components/AudioComponent.h`) — 由 `ue-audio-system` 拥有

`void SetSound(USoundBase* NewSound)` (`:489`), `virtual void Play(float StartTime = 0.0f)` (`:517`), `virtual void Stop()` (`:583`), `virtual void FadeIn(float FadeInDuration, float FadeVolumeLevel = 1.0f, float StartTime = 0.0f, const EAudioFaderCurve FadeCurve = EAudioFaderCurve::Linear)` (`:500`), `virtual void FadeOut(float FadeOutDuration, float FadeVolumeLevel, const EAudioFaderCurve FadeCurve = EAudioFaderCurve::Linear)` （`:511`）、`void SetVolumeMultiplier(float NewVolumeMultiplier)`（`:626`）、`void SetPitchMultiplier(float NewPitchMultiplier)`（`:630`）。在构造函数中设置`bAutoActivate = false`，以获取不应在生成时播放的声音。

<a id="uniagaracomponent-pluginsfxniagarasourceniagarapublicniagaracomponenth-module-niagara-owned-by-ue-niagara-effects"></a>
### UNiagaraComponent（`Plugins/FX/Niagara/Source/Niagara/Public/NiagaraComponent.h`，模块`Niagara`）— 由`ue-niagara-effects`拥有

`void SetAsset(UNiagaraSystem* InAsset, bool bResetExistingOverrideParameters = true)`（`:295`），`void SetVariableFloat(FName InVariableName, float InValue)`（`:533`），`void SetVariableLinearColor(FName InVariableName, const FLinearColor& InValue)`（`:470`）；通过`UActorComponent`API（`Activate`、`Deactivate`）激活。

<a id="physics"></a>
## 物理

<a id="uphysicsconstraintcomponent-physicsenginephysicsconstraintcomponenth-owned-by-ue-physics-collision"></a>
### UPhysicsConstraintComponent (`PhysicsEngine/PhysicsConstraintComponent.h`) — 由 `ue-physics-collision` 拥有

两个身体或身体与世界之间的连接。 `void SetConstrainedComponents(UPrimitiveComponent* Component1, FName BoneName1, UPrimitiveComponent* Component2, FName BoneName2)`（`:134`）、`void SetAngularSwing1Limit(EAngularConstraintMotion MotionType, float Swing1LimitAngle)`（`:291`）、`SetAngularSwing2Limit`（`:298`）、`SetAngularTwistLimit(EAngularConstraintMotion ConstraintType, float TwistLimitAngle)`（`:305`）；运动值`ACM_Free`、`ACM_Limited`、`ACM_Locked`。

<a id="cameras-owned-by-ue-gameplay-cameras"></a>
## 相机 — 参见 `ue-gameplay-cameras` 所有

| 类 |标题|角色 |
|---|---|---|
| `USpringArmComponent` | `GameFramework/SpringArmComponent.h` |碰撞感知繁荣；儿童附加到`USpringArmComponent::SocketName` (`:158`) |
| `UCameraComponent` | `Camera/CameraComponent.h` |当所有者是视图目标时提供视图 |

设置、`bUsePawnControlRotation`、滞后、FOV 和游戏相机插件记录在`ue-gameplay-cameras` 中。

<a id="component-decision-guide"></a>
## 组件决策指南

| 需要|组件|楼主技能详解|
|---|---|---|
| 仅逻辑，无立场 | `UActorComponent` |这个技能|
| 位置锚点、枢轴、分组 | `USceneComponent` |这个技能|
| 刚性网| `UStaticMeshComponent` |这个技能|
| 动画角色或生物| `USkeletalMeshComponent` | `ue-animation-system` |
| 一张网数千份| `UInstancedStaticMeshComponent` / `UHierarchicalInstancedStaticMeshComponent` |这个技能，`ue-procedural-generation`|
| 运行时生成的网格 | `UProceduralMeshComponent`、`UDynamicMeshComponent` | `ue-procedural-generation` |
| Character 碰撞根源 | `UCapsuleComponent` | `ue-gameplay-framework` |
| 触发区| `UBoxComponent`、`USphereComponent` | `ue-physics-collision` |
| 第三人称摄影机| `USpringArmComponent` + `UCameraComponent` | `ue-gameplay-cameras` |
| Actor身上的世界空间或屏幕空间UI | `UWidgetComponent` | `ue-ui-umg-slate` |
| 持久粒子效果 | `UNiagaraComponent` | `ue-niagara-effects` |
| 空间音频| `UAudioComponent` | `ue-audio-system` |
| 嵌套Actor| `UChildActorComponent` |这个技能|
| 方向标记| `UArrowComponent` |这个技能|
| 物理联合| `UPhysicsConstraintComponent` | `ue-physics-collision` |
| 抛射、旋转、样条跟随运动 | `UProjectileMovementComponent`、`URotatingMovementComponent`、`UInterpToMovementComponent` | `ue-character-movement` |
| 人物行走动作| `UCharacterMovementComponent`； Mover插件`UMoverComponent`（5.8中实验）| `ue-character-movement` |
| 能力和属性| `UAbilitySystemComponent` | `ue-gameplay-abilities` |
| 感知与导航| `UAIPerceptionComponent`、`UNavModifierComponent` | `ue-ai-navigation` |
| Actor 上的状态机逻辑 | `UStateTreeComponent` | `ue-state-trees` |
| pawn 上的输入绑定 | `UEnhancedInputComponent` | `ue-input-system` |
| 由插件或游戏功能注入的组件 | `UPawnComponent`、`UControllerComponent`、`UPlayerStateComponent`、`UGameStateComponent`（ModularGameplay，5.8 中的测试版）| `ue-game-features` |

<a id="finding-components-at-runtime-gameframeworkactorh"></a>
## 在运行时查找组件 (`GameFramework/Actor.h`)

```cpp
// First match by class (templated cast)                                       Actor.h:3826
UMyHealthComponent* Health = Actor->FindComponentByClass<UMyHealthComponent>();

// All components of a class                                                    Actor.h:4024
TArray<UStaticMeshComponent*> Meshes;
Actor->GetComponents<UStaticMeshComponent>(Meshes);

// Stack-allocated for small counts                                             Actor.h:228
TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);

// By tag (ComponentTags)                                                       Actor.h:3835, :3815
UActorComponent* Tagged = Actor->FindComponentByTag<UActorComponent>(TEXT("Weapon"));
TArray<UActorComponent*> AllTagged = Actor->GetComponentsByTag(UActorComponent::StaticClass(), TEXT("Weapon"));

// By interface: template argument is the I-class                               Actor.h:3852, :3818
IMyInteractable* Interactable = Actor->FindComponentByInterface<IMyInteractable>();
UActorComponent* Raw = Actor->FindComponentByInterface(UMyInteractable::StaticClass());

// Default subobject by name (constructor-created components)                   UObject/Object.h:208
UObject* Named = Actor->GetDefaultSubobjectByName(TEXT("Mesh"));
```

`K2_GetComponentsByClass` (`Actor.h:3807`) 是Blueprint 节点；标题说在 C++ 中使用`GetComponents()`。

<a id="mobility"></a>
## 移动性

[Code] `EComponentMobility::Type` (`Engine/EngineTypes.h`)：`Static`（烘焙光照，永不移动），`Stationary`（烘焙阴影，灯光可能会改变颜色/强度），`Movable`（完全动态）。在构造函数中设置`SetMobility(EComponentMobility::Type NewMobility)` (`SceneComponent.h:1296`); `Static` 组件无法在运行时移动。 `Movable` 组件会投射动态阴影，因此请保留任何永不移动的`Static`。

<a id="actor-pooling"></a>
## [Code] Actor 池化

[Code] `SpawnActor`/`Destroy` 弹丸或外壳的搅拌会消耗 GC 时间。相反，停放Actor：隐藏、禁用碰撞和勾选；通过反转重复使用。 `AActor`没有`IsActive()`；使用 `IsHidden()` (`Actor.h:4523`) 作为停放标志。池数组必须是`UPROPERTY`，否则 GC 会收集停放的 Actor。

```cpp
// MyProjectilePool.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyProjectilePool.generated.h"

#define UE_API MYGAME_API

class AMyProjectile;

UCLASS(MinimalAPI)
class AMyProjectilePool : public AActor
{
    GENERATED_BODY()
public:
    UE_API AMyProjectile* Acquire(const FTransform& SpawnTransform);
    UE_API void Release(AMyProjectile* Projectile);
protected:
    UPROPERTY(EditDefaultsOnly, Category="Pool")
    TSubclassOf<AMyProjectile> ProjectileClass;

    UPROPERTY(Transient)                          // UPROPERTY keeps pooled actors reachable for the GC
    TArray<TObjectPtr<AMyProjectile>> Pool;
};

#undef UE_API
```

```cpp
// MyProjectilePool.cpp
#include "MyProjectilePool.h"
#include "MyProjectile.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyProjectilePool)

AMyProjectile* AMyProjectilePool::Acquire(const FTransform& SpawnTransform)
{
    for (AMyProjectile* Projectile : Pool)
    {
        if (Projectile && Projectile->IsHidden())    // parked
        {
            Projectile->SetActorTransform(SpawnTransform);
            Projectile->SetActorHiddenInGame(false);
            Projectile->SetActorEnableCollision(true);
            Projectile->SetActorTickEnabled(true);
            return Projectile;
        }
    }

    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMyProjectile* NewProjectile = GetWorld()->SpawnActor<AMyProjectile>(ProjectileClass, SpawnTransform, Params);
    if (NewProjectile) { Pool.Add(NewProjectile); }
    return NewProjectile;
}

void AMyProjectilePool::Release(AMyProjectile* Projectile)   // park: reverse of Acquire
{
    Projectile->SetActorTickEnabled(false);
    Projectile->SetActorEnableCollision(false);
    Projectile->SetActorHiddenInGame(true);
}
```
