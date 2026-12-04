<a id="blueprint-facing-specifiers-and-meta-keys"></a>
# Blueprint-面向说明符和 `meta=` 键

下面的每个键都在UE 5.8 中的`Engine/Source/Runtime/CoreUObject/Public/UObject/ObjectMacros.h`、`UC` (UCLASS)、`UI` (UINTERFACE)、`UF` 中声明(UFUNCTION/UDELEGATE)、`UP` (UPROPERTY)、`US` (USTRUCT) 或`UM`（元数据）枚举；每个名称后面的行号是其声明。解析不区分大小写，因此引擎头文件同时写入`Config=Game`和`config=Game`。不在这些枚举之一中的键不是说明符 - UHT 会默默地忽略它或出错。

`meta=` 值是字符串：`meta=(ClampMin="0.0")`、`meta=(BlueprintInternalUseOnly="true")`。布尔类型的键可以直接写（`meta=(Latent)`、`meta=(EditConditionHides)`）。

---

<a id="ufunction-specifiers"></a>
## UFUNCTION 说明符

| 说明符 |线路|效果|
|---|---|---|
| `BlueprintCallable` | 1029 | 1029可从Blueprint调用；节点有执行引脚 |
| `BlueprintPure` | 1026 | 1026默认无执行引脚；意味着 `BlueprintCallable` |
| [DataAsset] `BlueprintImplementableEvent` | 992 | 992 Blueprint提供本体； C++ 不得定义函数 |
| [Code] [DataAsset] `BlueprintNativeEvent` | 997 | 997 Blueprint 可能会被覆盖； C++ 提供 `[FunctionName]_Implementation` |
| `BlueprintGetter` | 1032 | 1032 Blueprint 暴露属性的访问器；意味着 `BlueprintPure` + `BlueprintCallable` |
| `BlueprintSetter` | 1035 | 1035 Blueprint 暴露属性的变异器；意味着 `BlueprintCallable` |
| `BlueprintAuthorityOnly` | 1038 | 1038没有网络权限不从Blueprint执行 |
| `BlueprintCosmetic` | 1041 | 1041不在专用服务器上运行 |
| `BlueprintInternalUseOnly` | 1044 | 1044隐藏在调色板中；只有生成的节点才调用它 |
| `CallInEditor` | 1047 | 1047所选实例的“详细信息”面板中的按钮 |
| `SealedEvent` | 1001 | 1001事件不能在子类中被重写 |
| `Exec` | 1004 | 1004控制台命令|
| `CustomThunk` | 1050 | 1050 UHT 不会发出 `execFoo` 重击声；你写吧|
| `Category` | 1054 | 1054调色板类别； `Category="Major,Sub"` 或 `Category="A\|B"` |
| `Variadic` | 1070 | 1070声明参数后的额外通配符术语 |
| `ReturnDisplayName` | 1073 | 1073返回值引脚的显示名称 |
| `FieldNotify` | 1057 | 1057发出 NotifyFieldValueChanged 条目 (MVVM) |

RPC 说明符 (`Server`、`Client`、`NetMulticast`、`Reliable`、`Unreliable`、`WithValidation`) 位于同一枚举中，但属于 `ue-networking-replication`。

<a id="ufunction-meta-keys"></a>
## UFUNCTION `meta=` 按键

| 关键|线路|效果|
|---|---|---|
| `DisplayName` | 1282 | 1282节点标题而不是自动生成的 |
| `ToolTip` | 1248 | 1248覆盖文档注释工具提示 |
| `Keywords` | 1761 | 1761额外调色板搜索词|
| `CompactNodeTitle` | 1691 | 1691使用此标题以紧凑模式绘制节点 |
| `AdvancedDisplay` | 1661 | 1661以逗号分隔的引脚名称隐藏在扩展器后面，或保持可见的前导引脚数量 (`AdvancedDisplay="2"`) |
| `HidePin` | 1755 | 1755完全隐藏命名参数引脚 |
| `WorldContext` | 1782 | 1782命名用于解析 `UWorld` | 的参数
| `CallableWithoutWorldContext` | 1685 | 1685当调用类没有`GetWorld()`时允许调用 |
| `DefaultToSelf` | 1697 | 1697命名对象参数默认为节点的自身上下文 |
| `AutoCreateRefTerm` | 1671 | 1671为未连接的参考输入创建一个值；仅输入 |
| `ExpandEnumAsExecs` | 1707 | 1707每个枚举器一个执行引脚； `ReturnValue` 扩展返回值 |
| `ExpandBoolAsExecs` | 1710 | 1710 `ExpandEnumAsExecs` 布尔值的同义词 |
| `DeterminesOutputType` | 1791 | 1791命名类型为返回引脚的类/对象参数 |
| `DynamicOutputParam` | 1794 | 1794命名由 `DeterminesOutputType` | 输入的输出参数
| `ArrayParm` | 1664 | 1664逗号分隔的数组参数被视为通配符（调用数组函数节点）|
| `ArrayTypeDependentParams` | 1667 | 1667类型遵循 `ArrayParm` 元素类型的参数 |
| `BlueprintInternalUseOnly` | 1679 | 1679实施细节；从未在图表中显示|
| `BlueprintProtected` | 1682 | 1682只能从类及其子类调用 |
| `Latent` | 1764 | 1764标记函数为潜在 |
| `LatentInfo` | 1767 | 1767命名`FLatentActionInfo`参数|
| `DevelopmentOnly` | 1566 | 1566编译出出货|
| `UnsafeDuringActorConstruction` | 1779 | 禁止在 Construction Script 中使用 |
| `NotBlueprintThreadSafe` | 1788 | 1788库类级别的例外 `BlueprintThreadSafe` |
| `DeprecatedFunction` | 1700 | 1700 Blueprint 引用引发编译警告 |
| `DeprecationMessage` | 1279 | 1279文本显示为 `DeprecatedFunction` |
| `HidePinAssetPicker` | 1676 | 1676隐藏指定引脚上的资源选择器 |
| `HideSpawnParms` | 1758 | 1758当异步节点公开引脚时要跳过的参数 |
| `BlueprintAutocast` | 1785 | 1785用作隐式转换的静态`BlueprintPure`库函数 |
| `NativeMakeFunc` / `NativeBreakFunc` | 1776 / 1773 |显示为隐式 Make/Break Struct 节点 |
| `CustomStructureParam` | 1694 | 1694与`CustomThunk`，标记多态参数 |
| `MapKeyParam` / `MapValueParam` / `SetParam` | 1806 / 1809 / 1800 |通配符容器参数在 Blueprint 编译时解析 |

[Code] `BlueprintThreadSafe` (1313) 是`UBlueprintFunctionLibrary`的**类**元数据：它标记了库中可从动画Blueprint中的游戏线程调用的每个函数。对个别异常使用`NotBlueprintThreadSafe`。

<a id="uproperty-specifiers-that-matter-to-blueprint"></a>
## UPROPERTY 与 Blueprint 相关的说明符

| 说明符 |线路|效果|
|---|---|---|
| `BlueprintReadWrite` | 1182 | 1182获取和设置节点 |
| `BlueprintReadOnly` | 1176 | 1176仅获取节点 |
| `BlueprintGetter=Fn` | 1179 | 1179通过命名的`UFUNCTION`读取路线；意味着只读，除非给出了 setter |
| `BlueprintSetter=Fn` | 1185 | 1185通过命名的`UFUNCTION`写入路由；意味着`BlueprintReadWrite` |
| `BlueprintAssignable` | 1146 | 1146仅限多播动态委托：Blueprint 可以绑定事件 |
| `BlueprintCallable` | 1197 | 1197仅多播动态代表：Blueprint 可以广播 |
| `BlueprintAuthorityOnly` | 1200 | 1200代表仅接受 `BlueprintAuthorityOnly` 事件 |
| `Instanced` | 1143 | 1143内联编辑的子对象参考；意味着 EditInline 和导出 |
| `Category` | 1149 | 1149详细信息面板和变量类别|
| `AdvancedDisplay` | 1155 | 1155该类别的高级扩展器背后 |
| `EditAnywhere` / `EditDefaultsOnly` / `EditInstanceOnly` | 1158 / 1164 / 1161 |可编辑性|
| `VisibleAnywhere` / `VisibleDefaultsOnly` / `VisibleInstanceOnly` | 1167 / 1173 / 1170 |只读可见性 |
| `SaveGame` | 1194 | 1194序列化为保存档案|
| `HideSelfPin` | 1209 | 1209抑制访问器节点上的 self pin |
| `FieldNotify` | 1212 | 1212发出 NotifyFieldValueChanged 条目 (MVVM) |

UHT 错误，而不是警告：

| 留言 |原因 |
|---|---|
| `BlueprintReadWrite should not be used on private members` | `private:` 没有 `meta=(AllowPrivateAccess="true")` 的会员 |
| `BlueprintReadOnly should not be used on private members` |同样，对于只读说明符 |
| `Cannot specify a property as being both BlueprintReadOnly and BlueprintReadWrite.` |一个属性上的两个说明符 |
| `Blueprint exposed struct members cannot be editor only` | `WITH_EDITORONLY_DATA` `BlueprintType` 结构的成员 |

<a id="uproperty-meta-keys"></a>
## UPROPERTY `meta=` 按键

| 关键|线路|效果|
|---|---|---|
| `AllowPrivateAccess` | 1351 | 1351让私人会员携带`BlueprintReadOnly`/`BlueprintReadWrite` |
| `ExposeOnSpawn` | 1434 | 为 Spawn Actor from Class / Create Widget 添加引脚 |
| `ClampMin` / `ClampMax` | 1366 / 1369 |对输入值的硬限制 |
| `UIMin` / `UIMax` | 1549 / 1552 |仅滑块范围 |
| `EditCondition` | 1419 | 1419控制可编辑性的布尔表达式 |
| `EditConditionHides` | 1422 | 1422隐藏该行而不是将其灰显 |
| `InlineEditConditionToggle` | 1467 | 1467 bool 呈现为其他属性的内联复选框 |
| `TitleProperty` | 1546 | 1546用作折叠数组条目标题的结构成员 |
| `ShowOnlyInnerProperties` | 1537 | 1537将结构体的成员提升一个级别 |
| `MultiLine` | 1504 | 1504 `FString`/`FText` 的多行文本框 |
| `MaxLength` | 1501 | 1501 `FString`/`FText` 的最大可编辑长度 |
| `GetOptions` | 1579 | 1579 `UFUNCTION` 返回填充下拉列表的 `TArray<FName>`/`TArray<FString>` |
| `AllowedClasses` | 1345 | 1345用于资产、组件和类选择器的逗号分隔类过滤器 |
| `MustImplement` | 1492 | 1492类选择器仅显示实现此接口的类 |
| `BlueprintBaseOnly` | 1360 | 1360类选择器仅显示 Blueprint 可用的碱基 |
| `Bitmask` | 1812 |整数属性编辑为标志 |
| `BitmaskEnum` | 1815 | 1815将位掩码与标志枚举相关联 |
| `Units` / `ForceUnits` | 1557 / 1560 | 1557 / 1560单位显示及换算|
| `AssetBundles` | 1357 | 1357主数据资产内软引用的捆绑名称 |
| `DisplayName` / `ToolTip` | 1282 / 1248 |行标签和工具提示|
| `HidePinAssetPicker` | 1676 | 1676在生成的 pin 上隐藏资产选择器 |

用于游戏标签过滤的`Categories`在`namespace GameplayTagsManager`（第2470行）内的同一头文件中声明，而不是在`UM`中。

<a id="uparam"></a>
## UPARAM

`UPARAM(...)` (ObjectMacros.h:783) 注释一个参数：

| 表格 |效果|
|---|---|
| `UPARAM(ref) FVector& InOut` |添加`OutParm | ReferenceParm`：引脚保持输入状态并被写回 |
| `UPARAM(Const) FVector& In` |添加 `ConstParm` |
| `UPARAM(DisplayName="Event") FMyDelegate D` |重命名引脚 |
| `UPARAM(NotReplicated)` |跳过复制函数中的参数 |

如果没有`UPARAM(ref)`，则仅给出`OutParm`裸露的`T&`参数，并成为**输出**引脚。 `const T&` 参数保持输入状态。

<a id="uclass-specifiers-that-matter-to-blueprint"></a>
## [Code] UCLASS 与 Blueprint 相关的说明符

| 说明符 |线路|效果|
|---|---|---|
| `BlueprintType` | 844 | 844可用作 Blueprint 变量类型 |
| `NotBlueprintType` | 847 | 847明确不是变量类型 |
| `Blueprintable` | 850 | 850 Blueprint 允许子类 |
| `NotBlueprintable` | 853 | 853 Blueprint 子类被阻止 |
| `Abstract` | 886|不可直接实例化 |
| `config` / `defaultconfig` | 902 / 909 | 902 / 909 `UPROPERTY(Config)` 成员从默认值 INI 加载/保存到默认值 INI |
| `MinimalAPI` | 857 | 857仅导出 `Cast<>` 需要的内容 |
| `Within=Outer` | 841 | 841实例必须在该外部类中创建 |

[Code] 有用的类`meta=`键：`DisplayName`（1282），`BlueprintSpawnableComponent`（1261，将组件放入“添加组件”菜单中），`ExposedAsyncProxy`（1310，异步节点返回代理对象），`IsBlueprintBase`（1288）， `DontUseGenericSpawnObject`（1307）、`BlueprintThreadSafe`（1313）、`RestrictedToClasses`（1300，限制函数库出现在哪些图形中）。

<a id="uinterface-specifiers"></a>
## [Code] UINTERFACE 说明符

`UI::` 枚举记录了这四个 (ObjectMacros.h:965-984)。 UHT 还接受 UCLASS 说明符，例如 `UINTERFACE` 上的 `BlueprintType`；引擎使用`UINTERFACE(BlueprintType, MinimalAPI)`（`ActorSoundParameterInterface.h:28`）：

| 说明符 |线路|效果|
|---|---|---|
| `MinimalAPI` | 972 | 972仅导出自动生成的 `Cast<>` 支持 |
| `Blueprintable` | 975 | 975 Blueprint类可以实现它（当它有Blueprint事件时隐含）|
| `NotBlueprintable` | 978 | 978相当于`meta=(CannotImplementInterfaceInBlueprint)`|
| `ConversionRoot` | 981 | 981设置`IsConversionRoot`元数据标志|

[Code] 接口`meta=`键：`CannotImplementInterfaceInBlueprint`（1834）和`CannotGenerateMessageNodes`（1847，抑制与类型无关的消息节点）。引擎接口还带有 `BlueprintType`，因此该接口可用作变量类型 — `UActorSoundParameterInterface` 被声明为 `UINTERFACE(BlueprintType, MinimalAPI)`。

<a id="ustruct-and-uenum"></a>
## USTRUCT 和 UENUM

| 说明符 |线路|效果|
|---|---|---|
| `USTRUCT(BlueprintType)` | 1231 | 1231可用作 Blueprint 变量的结构；获取接通/断开节点 |
| `USTRUCT(BlueprintInternalUseOnly)` | 1234 | 1234 Blueprint 对用户隐藏的类型（`FTableRowBase` 使用此）|
| `USTRUCT(BlueprintInternalUseOnlyHierarchical)` | 1237 | 1237同样，也适用于派生结构 |
| `USTRUCT(Atomic)` | 1225 | 1225始终作为一个单元进行序列化 |

`UENUM(BlueprintType)`需要`enum class E… : uint8`；任何其他基础类型都是 UHT 错误（“无效 BlueprintType 枚举基数 - 目前仅支持 uint8”）。每个枚举器 `UMETA(...)` (ObjectMacros.h:782) 采用 `DisplayName="…"` 和 `Hidden` — `GameFramework/Actor.h:93` 中的 `ESpawnActorScaleMethod::SelectDefaultAtRuntime` 是 `UMETA(Hidden)` 的引擎示例。

容器：`TArray`、`TSet` 和 `TMap` 仅当它们的元素类型（对于 `TMap` 来说，它们的键类型）本身受 Blueprint 支持时，才是 Blueprint 可公开的，并且它们不能嵌套，因为每个容器都清除自己的`CanBeContainerValue`/`CanBeContainerKey` UnrealHeaderTool 的功能。

---

<a id="a-worked-property-example"></a>
## [Code] 完整属性示例

```cpp
// MyStatsComponent.h
#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"
#include "MyStatsComponent.generated.h"

#define UE_API MYGAME_API

class AActor;
class UStaticMesh;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMyHealthChangedSignature, double, NewHealth);

UCLASS(MinimalAPI, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class UMyStatsComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Stats", meta=(ClampMin="0.0", UIMax="500.0"))
    double MaxHealth = 100.0;                       // Real pin, slider capped at 500

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Stats", meta=(ExposeOnSpawn="true"))
    FName StatsRowName;                             // extra pin on Spawn Actor from Class

    UPROPERTY(EditAnywhere, Category="Stats", meta=(InlineEditConditionToggle))
    bool bOverrideRegen = false;                    // renders as the checkbox on the row below

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Stats", meta=(EditCondition="bOverrideRegen", EditConditionHides))
    double RegenPerSecond = 1.0;                    // row disappears unless bOverrideRegen is set

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Stats")
    TObjectPtr<UStaticMesh> Mesh;                   // object pin

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Stats", meta=(MustImplement="/Script/MyGame.MyInteractable"))
    TSubclassOf<AActor> SpawnClass;                 // class pin, picker filtered by the interface

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Stats")
    TSoftObjectPtr<UStaticMesh> LazyMesh;           // soft object pin

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Stats")
    FInstancedStruct Effect;                        // struct pin, concrete type chosen in the editor

    UPROPERTY(BlueprintAssignable, BlueprintCallable, Category="Stats")
    FMyHealthChangedSignature OnHealthChanged;      // Bind Event and Broadcast nodes

    UPROPERTY(BlueprintGetter=GetShield, BlueprintSetter=SetShield, Category="Stats")
    double Shield = 0.0;

    UFUNCTION(BlueprintGetter)
    double GetShield() const { return Shield; }

    UFUNCTION(BlueprintSetter)
    UE_API void SetShield(double NewShield);

    UFUNCTION(BlueprintCallable, Category="Stats")
    UE_API void ApplyDamage(double Amount);

private:
    UPROPERTY(EditAnywhere, Category="Stats", meta=(AllowPrivateAccess="true"))
    double CurrentHealth = 100.0;
};

#undef UE_API
```

```cpp
// MyStatsComponent.cpp
#include "MyStatsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyStatsComponent)

void UMyStatsComponent::SetShield(double NewShield)
{
    Shield = FMath::Clamp(NewShield, 0.0, MaxHealth);
}

void UMyStatsComponent::ApplyDamage(double Amount)
{
    CurrentHealth = FMath::Max(0.0, CurrentHealth - Amount);
    OnHealthChanged.Broadcast(CurrentHealth);
}
```

`BlueprintSetter` 是对 Blueprint 写入运行验证的唯一方法；普通的 `BlueprintReadWrite` 属性由 VM 直接写入，没有钩子。
