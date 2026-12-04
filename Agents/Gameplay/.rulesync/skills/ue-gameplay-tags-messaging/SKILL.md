---
name: ue-gameplay-tags-messaging
description: >-
  在定义、查询或复制游戏标签，或在 C++ 游戏系统之间连接解耦事件消息传递时使用。当用户提及
  'FGameplayTag'、'FGameplayTagContainer'、'FGameplayTagQuery'、'UE_DEFINE_GAMEPLAY_TAG'、'native
  gameplay tag'、'DefaultGameplayTags.ini'、'GameplayTagList'、'tag redirect'
  时也可使用，
  'MatchesTag'、'HasTagExact'、'RequestGameplayTag'、'UGameplayTagsManager'、'Categories
  meta'、'tag picker'、'gameplay message'、'message bus'、'event bus'
  或'AsyncMessageSystem'。对于消耗标签的能力、效果和提示，请参阅ue-gameplay-abilities；有关电线成本和
  RPC，请参阅ue-networking-replication。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-gameplay-tags-and-messaging"></a>
# UE 游戏标签和消息

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

游戏标签是内置的运行时模块，而不是插件：将`"GameplayTags"`添加到`Build.cs`中的`PublicDependencyModuleNames`，并包含`GameplayTagContainer.h` / `NativeGameplayTags.h` / `GameplayTagsManager.h`。该技能拥有标签定义（原生和ini）、`FGameplayTag`、`FGameplayTagContainer`、`FGameplayTagQuery`、`UGameplayTagsManager`、编辑器过滤和解耦的游戏消息传递——包括`AsyncMessageSystem`插件（5.8中的实验）。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 在 C++ 中声明标签、本机标签宏、模块设置 | [原生标签定义](#native-tag-definitions) |
| 在`.ini`、[DataAsset] 数据表中声明标签、重命名标签 | [Ini 和数据表标签源](#ini-and-data-table-tag-sources) |
| 测试标签、容器成员身份、父代与精确 | [匹配语义](#matching-semantics) |
| 多标签条件，AND/OR/NOT，设计师编写的规则 | [标签查询](#tag-queries) |
| [Code] 暴露标签、门和由标签构建的状态的Actor | [标签驱动设计](#tag-driven-design) |
| 通过网络发送标签、标签成本、热路径 | [复制和性能](#replication-and-performance) |
| 在没有硬引用的情况下在系统之间广播事件 | [解耦消息传递](#decoupled-messaging) |
| 标签选择器、`Categories` 过滤、每团队标签文件 | [编辑器UX和过滤](#editor-ux-and-filtering) |

<a id="tag-sources"></a>
## 标签来源

标签必须先注册才能请求。 `UGameplayTagsManager` 持有的一本全球词典有四个来源：

| 来源 |哪里 |用于|
|---|---|---|
| 本地 |模块中的`UE_DEFINE_GAMEPLAY_TAG*` `.cpp` |标签 C++ 按名称比较 |
| 默认 ini | `Config/DefaultGameplayTags.ini`、`+GameplayTagList=` |设计师创作的标签 |
| 额外信息 | `Config/Tags/*.ini` 和插件配置目录 |每个团队或每个插件的标签列表 |
| [DataAsset] 数据表| `GameplayTagTableList` 中列出的 `FGameplayTagTableRow` 的`UDataTable` |从电子表格批量导入 |

`EGameplayTagSourceType`（`Native`、`DefaultTagList`、`TagList`、`RestrictedTagList`、`DataTable`、`Invalid`）在编辑器中命名这些。标签是分层的：注册`MyGame.State.Stunned`隐式注册`MyGame.State`和`MyGame`。

<a id="native-tag-definitions"></a>
## 原生标签定义

在公共头文件中声明，在同一模块的恰好一个`.cpp`中定义。它们是从 `.cpp` 使用的宏 `static_assert`。

```cpp
// MyGameplayTags.h
#pragma once

#include "NativeGameplayTags.h"

#define UE_API MYGAME_API

UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_MyGame_State_Stunned);
UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_MyGame_Damage_Fire);
UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_MyGame_Message_ScoreChanged);

#undef UE_API
```

```cpp
// MyGameplayTags.cpp
#include "MyGameplayTags.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_MyGame_State_Stunned, "MyGame.State.Stunned", "Character cannot act");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_MyGame_Damage_Fire, "MyGame.Damage.Fire", "Fire damage channel");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_MyGame_Message_ScoreChanged, "MyGame.Message.ScoreChanged", "Score changed broadcast");
```

| 宏|参数|效果|
|---|---|---|
| `UE_DECLARE_GAMEPLAY_TAG_EXTERN` | `(TagName)` | `extern FNativeGameplayTag TagName;` — 进入标题，以您的 `_API` 宏为前缀 |
| `UE_DEFINE_GAMEPLAY_TAG` | `(TagName, Tag)` |使用空的开发注释定义变量 |
| `UE_DEFINE_GAMEPLAY_TAG_COMMENT` | `(TagName, Tag, Comment)` |同样加上编辑器中显示的开发人员评论 |
| `UE_DEFINE_GAMEPLAY_TAG_STATIC` | `(TagName, Tag)` | `static` — 仅在该 `.cpp` 内部可见，头文件中没有匹配的声明 |

`Tag` 和 `Comment` 是裸字符串文字：宏将 `Comment` 包装在 `TEXT()` 本身中。在那里写入 `TEXT("…")` 无法编译。

`FNativeGameplayTag` 在静态构造上注册，并在模块卸载时注销，因此插件中的标签会随着插件一起干净地消失。它隐式转换为 `FGameplayTag` 并公开 `GetTag()`：

```cpp
const FGameplayTag Stunned = TAG_MyGame_State_Stunned.GetTag();
if (OwnedTags.HasTag(TAG_MyGame_State_Stunned))
{
    return;
}
```

**一个定义规则：** 每个二进制文件的每个标记变量恰好有一个 `UE_DEFINE_GAMEPLAY_TAG`（或 `_COMMENT` / `_STATIC`）。两个模块定义相同的标记字符串是可以的（管理器引用计数注册），但是相同*变量*的两个定义是链接错误，并且头文件中的定义会破坏包含它的每个翻译单元。

要注册一个名称仅在运行时才知道的标签，请直接调用管理器：

```cpp
const FGameplayTag Runtime = UGameplayTagsManager::Get().AddNativeGameplayTag(
    FName(TEXT("MyGame.Generated.Slot01")), TEXT("Generated at startup"));
```

启动后`AddNativeGameplayTag`会使快速复制失效（参见[复制和性能](#replication-and-performance)）。从`CallOrRegister_OnAddNativeTagsDelegate`注册，并运行*消耗*来自`CallOrRegister_OnDoneAddingNativeTagsDelegate`标签的代码：

```cpp
// MyGameModule.cpp — FDelegateHandle NativeTagsHandle; is a member of FMyGameModule.
#include "MyGameModule.h"
#include "GameplayTagsManager.h"

void FMyGameModule::StartupModule()
{
    NativeTagsHandle = UGameplayTagsManager::CallOrRegister_OnDoneAddingNativeTagsDelegate(
        FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FMyGameModule::OnTagsReady));
}

void FMyGameModule::ShutdownModule()
{
    UGameplayTagsManager::UnregisterNativeTagDelegate(NativeTagsHandle);
}
```

如果注册已经完成，`CallOrRegister_OnDoneAddingNativeTagsDelegate`立即运行委托，`CallOrRegister_OnAddNativeTagsDelegate`在当前模块加载结束时运行它（`GameplayTagsManager.h:419-427`），因此稍后调用它们不存在顺序风险。

<a id="ini-and-data-table-tag-sources"></a>
## Ini 和数据表标签源

`UGameplayTagsSettings`是`UCLASS(config=GameplayTags, defaultconfig)`派生自`UGameplayTagsList`，因此项目设置→游戏标签写入`Config/DefaultGameplayTags.ini`：

```ini
[/Script/GameplayTags.GameplayTagsSettings]
ImportTagsFromConfig=True
FastReplication=False
NumBitsForContainerSize=6
NetIndexFirstBitSegment=16
+GameplayTagList=(Tag="MyGame.State.Stunned",DevComment="Character cannot act")
+GameplayTagList=(Tag="MyGame.Damage.Fire",DevComment="Fire damage channel")
+GameplayTagTableList=/Game/Data/DT_MyGameTags.DT_MyGameTags
+GameplayTagRedirects=(OldTagName="MyGame.State.Stun",NewTagName="MyGame.State.Stunned")
```

| 关键|类型 |意义|
|---|---|---|
| `ImportTagsFromConfig` | `bool` | ini定义的标签的主开关；回读`UGameplayTagsManager::ShouldImportTagsFromINI()` |
| `GameplayTagList` | `TArray<FGameplayTagTableRow>` | `Tag` (`FName`) 加`DevComment` (`FString`) |
| `GameplayTagTableList` | `TArray<FSoftObjectPath>` | `FGameplayTagTableRow`的数据表，由`LoadGameplayTagTables`加载 |
| `GameplayTagRedirects` | `TArray<FGameplayTagRedirect>` | `OldTagName` → `NewTagName`；继承自`UGameplayTagsList`|
| `CategoryRemapping` | `TArray<FGameplayTagCategoryRemap>` |将引擎`Categories`过滤器重新映射到项目类别|
| `RestrictedConfigFiles` | `TArray<FRestrictedConfigInfo>` |只有指定所有者才能编辑的顶级标签 |
| `InvalidTagCharacters` | `FString` |标签名称中拒绝的字符，超出换行符和朋友 |

额外的 ini 源位于`Config/Tags/`（自动添加）以及传递到`UGameplayTagsManager::Get().AddTagIniSearchPath(RootDir)`的任何目录中； `RemoveTagIniSearchPath`再次把他们带走。游戏功能插件的配置目录以这种方式注册，这就是为什么它的标签仅在插件处于活动状态时出现。

**重命名标签需要重定向。** `FGameplayTagRedirect` 是 `{ OldTagName, NewTagName }`； `FGameplayTagRedirectors::Get().RedirectTag(OldName, OutTag)` 是序列化使用的（引擎内部：该类未导出）。如果没有重定向，每个引用旧名称的资产都会默默地加载无效标签。

完整的 ini 和数据表详细信息位于[gameplay-tag-reference.md](references/gameplay-tag-reference.md)。

<a id="matching-semantics"></a>
## 匹配语义

`FGameplayTag` 是一个 `FName`。容器保留显式添加的标签以及临时扩展的父列表，因此父感知检查是数组查找，而不是字符串解析。

| 致电 |接收器|语义 | `{"A.1"}` 与 `A` |
|---|---|---|---|
| `MatchesTag(TagToCheck)` | `FGameplayTag` |此标签或任何父标签等于 `TagToCheck` | `A.1.MatchesTag(A)` → 正确； `A.MatchesTag(A.1)` → 假 |
| `MatchesTagExact(TagToCheck)` | `FGameplayTag` |名字相等 | `A.1.MatchesTagExact(A)` → 假 |
| `MatchesAny(ContainerToCheck)` | `FGameplayTag` |父级扩展匹配容器中的任何标签 | `A.1.MatchesAny({A,B})` → 正确 |
| `MatchesAnyExact(ContainerToCheck)` | `FGameplayTag` |容器明确保存此标签 | `A.1.MatchesAnyExact({A,B})` → 假 |
| `HasTag(TagToCheck)` | `FGameplayTagContainer` |显式或父列表包含它 | `{A.1}.HasTag(A)` → 正确 |
| `HasTagExact(TagToCheck)` | `FGameplayTagContainer` |仅显式列表 | `{A.1}.HasTagExact(A)` → 假 |
| `HasAny` / `HasAnyExact` | `FGameplayTagContainer` |至少一个； **对于空参数为 false** | `{A.1}.HasAny({A,B})` → 正确 |
| `HasAll` / `HasAllExact` | `FGameplayTagContainer` |全部; **对于空参数为真** | `{A.1,B.1}.HasAll({A,B})` → 正确 |
| `Filter(OtherContainer)` | `FGameplayTagContainer` |与 `OtherContainer` 中任何标签匹配的新标签容器，父级已展开 | `{A.1,C}.Filter({A})` → `{A.1}` |
| `FilterExact(OtherContainer)` | `FGameplayTagContainer` |真实的交集，准确的名字 | `{A.1,C}.FilterExact({A})` → `{}` |

空论不对称是故意的：“什么都没有”是假的，“什么都没有”是真的。写为`RequiredTags.IsEmpty() || Owned.HasAll(RequiredTags)`的门是多余的。

```cpp
FGameplayTagContainer MakeStateTags(const FGameplayTagContainer& ExtraTags)
{
    FGameplayTagContainer Owned;
    Owned.AddTag(TAG_MyGame_State_Stunned);    // checks uniqueness and refills parents
    Owned.AddTagFast(TAG_MyGame_Damage_Fire);  // no uniqueness check — only when the tag is known to be new
    Owned.AppendTags(ExtraTags);
    Owned.RemoveTag(TAG_MyGame_State_Stunned);

    if (!Owned.IsEmpty())
    {
        UE_LOG(LogMyGame, Log, TEXT("%d tags, first %s, last %s: %s"),
            Owned.Num(), *Owned.First().ToString(), *Owned.Last().ToString(), *Owned.ToStringSimple());
    }

    return Owned;
}
```

父级导航：`FGameplayTag::RequestDirectParent()` 对于 `x.y` 返回 `x`，`FGameplayTag::GetGameplayTagParents()` 返回包含标签和每个父级的容器，`FGameplayTagContainer::GetGameplayTagParents()` 对整个容器执行相同的操作。 `ParseParentTags(TArray<FGameplayTag>&)` 无需接触经理即可完成此操作。

`AddTagFast` 跳过 `Contains` 检查，但仍填写父母；当根据您已知的唯一数据构建容器时使用它，永远不要代替用户输入的`AddTag`。

<a id="tag-queries"></a>
## 标签查询

`FGameplayTagQuery` 是一个编译的令牌流——评估成本低，构建成本高。构建一次，存储它，多次评估它。

```cpp
// MyBurnRule.cpp
#include "GameplayTagContainer.h"
#include "MyGameplayTags.h"

bool ShouldBurn(const FGameplayTagContainer& OwnedTags)
{
    FGameplayTagContainer Elements;
    Elements.AddTag(TAG_MyGame_Damage_Fire);

    // (any element tag) AND NOT Stunned
    FGameplayTagQuery ComplexQuery = FGameplayTagQuery::BuildQuery(
        FGameplayTagQueryExpression()
            .AllExprMatch()
            .AddExpr(FGameplayTagQueryExpression().AnyTagsMatch().AddTags(Elements))
            .AddExpr(FGameplayTagQueryExpression().NoTagsMatch().AddTag(TAG_MyGame_State_Stunned)));

    return ComplexQuery.Matches(OwnedTags);
}
```

快捷形式涵盖了没有表达式树的常见情况：

```cpp
FGameplayTagContainer Blocking;
Blocking.AddTag(TAG_MyGame_State_Stunned);
const FGameplayTagQuery BlockedQuery = FGameplayTagQuery::MakeQuery_MatchAnyTags(Blocking);
```

`FGameplayTagQuery` 上的快捷方式：`MakeQuery_MatchAnyTags`、`MakeQuery_MatchAllTags`、`MakeQuery_MatchNoTags`、`MakeQuery_ExactMatchAnyTags`、`MakeQuery_ExactMatchAllTags`、`MakeQuery_MatchTag`。 `FGameplayTagQueryExpression` 上的表达动词：`AnyTagsMatch`、`AllTagsMatch`、`NoTagsMatch`、`AnyTagsExactMatch`、`AllTagsExactMatch`、`AnyExprMatch`、`AllExprMatch`、 `NoExprMatch`，由 `AddTag`、`AddTags` 和 `AddExpr` 喂养。

从任一侧评估 — `Query.Matches(Container)` 或 `Container.MatchesQuery(Query)`。两者都调用同一个评估器。

[Code] 将查询公开为 `UPROPERTY`，设计人员无需额外工作即可获得查询编辑器：

```cpp
UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Gating")
FGameplayTagQuery ActivationQuery;
```

`ReplaceTagsFast(Tags)`和`ReplaceTagFast(Tag)`交换缓存查询的标签字典，而不重建令牌流；新容器的尺寸必须相同。

<a id="tag-driven-design"></a>
## [Code] 标签驱动设计

[Code] 任何拥有标签的东西都应该通过`IGameplayTagAssetInterface`公开它们，这样不相关的系统就可以询问而不需要转换：

```cpp
// MyTaggedActor.h
#pragma once

#include "GameFramework/Actor.h"
#include "GameplayTagAssetInterface.h"
#include "GameplayTagContainer.h"
#include "MyTaggedActor.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyTaggedActor : public AActor, public IGameplayTagAssetInterface
{
    GENERATED_BODY()

public:
    UE_API virtual void GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const override;

protected:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags", meta = (Categories = "MyGame.State"))
    FGameplayTagContainer OwnedTags;
};

#undef UE_API
```

```cpp
// MyTaggedActor.cpp
#include "MyTaggedActor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyTaggedActor)

void AMyTaggedActor::GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const
{
    TagContainer.AppendTags(OwnedTags);
}
```

`HasMatchingGameplayTag`、`HasAllMatchingGameplayTags` 和 `HasAnyMatchingGameplayTags` 免费来自界面 — 它们称为您的 `GetOwnedGameplayTags`。从 Blueprint 开始，等效项为 `UBlueprintGameplayTagLibrary::DoesTagAssetInterfaceHaveTag`、`HasAnyMatchingGameplayTags` 和 `GetOwnedGameplayTags`。

**计数标签：** `FGameplayTagContainer` 是一个集合，因此两个授予 `Stunned` 的来源和一个删除它的来源不会留下任何内容。当多个来源可以授予相同标签时，请使用`FGameplayTagCountContainer`（`GameplayEffectTypes.h:1102`，在`GameplayAbilities`插件中；这是ASC用于拥有的标签）。 `UpdateTagCount(Tag, +1/-1, EGameplayTagReplicationState::None)` 调整计数（单标签重载没有第三个参数的默认值；`UpdateTagCount(Container, Delta)` 需要两个），`GetTagCount(Tag)` 包括子标签（A.B 和 A.C 添加了 make `GetTagCount(A) == 2`），`GetExplicitTagCount` 没有，`GetExplicitGameplayTags()` 返回当前设置`GetOwnedGameplayTags`，`RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved | AnyCountChange)` 返回要绑定的 `FOnGameplayEffectTagCountChanged` (`void(const FGameplayTag, int32 NewCount)`)。项目中存在GAS时，请使用ASC的松散标签，而不是拥有一个。

坚持的设计规则：

- **标签命名状态和类别，而不是对象。** `MyGame.State.Stunned` 和 `MyGame.Damage.Fire` 很好； `MyGame.Actor.Goblin03`是带有标签的类参考。
- **深度就是查询。** 保持层次结构足够浅，以便 `HasTag(MyGame.Damage)` 是一个有意义的问题。
- [Code] **创作门，而不是分支。** 公开`FGameplayTagContainer`或`FGameplayTagQuery`属性并让数据决定，而不是`if (Tag == SpecificTag)`链。
- [Code] **切勿在游戏类型上将标签存储为 `FName` 或 `FString`。** 存储 `FGameplayTag`；它验证、重定向和复制。

<a id="replication-and-performance"></a>
## 复制和性能

一个`FGameplayTag`是一个单独的`FName`——自由复制，按值传递。注册和序列化会消耗生命。

| 关注|规则|
|---|---|
| 查找 | `RequestGameplayTag` 每次通话都会走一张地图。一次解析为原生标签或成员，而不是每次勾选或每次点击 |
| 集装箱搭建 | `AddTag` 每次调用都会重新填充父数组； `AddTagFast` 跳过唯一性检查； `FGameplayTagContainer::CreateFromArray` 为整个数组构建一次父级 |
| 电线格式 | `FGameplayTag::NetSerialize` 和 `FGameplayTagContainer::NetSerialize` 通过 `TStructOpsTypeTraits` 注册 — 复制的标记属性已使用它们 |
| `FastReplication=True` |通过网络索引而不是名称复制标签。客户端和服务器字典必须相同，因此如果插件仅在一侧添加标签，则会中断 |
| `bDynamicReplication=True` |每个连接的索引分配；比 `FastReplication` 稍贵，但可以容忍不同的词典。 `FastReplication` 打开时被忽略 |
| `NetIndexFirstBitSegment` |第一个索引段中的位； `CommonlyReplicatedTags` 中列出的标签获得低索引并适合一个段 |
| `NumBitsForContainerSize` |用于复制容器元素计数的位 - 根据实际容器调整其大小 |

`UGameplayTagsManager::Get().DoneAddingNativeTags()` 刷新本机注册；之后，添加更多标签对于快速复制来说是不安全的，因为网络索引表已经构建并散列（`GetNetworkGameplayTagNodeIndexHash`）。

有关承载这些容器的属性以及推送模型复制的线路成本，请参阅 `ue-networking-replication`。

<a id="decoupled-messaging"></a>
## 解耦消息传递

选择适合的最轻的机构：

| 需要|使用 |
|---|---|
| [Code] 一款游戏中的一些已知听众 | `UGameInstanceSubsystem` 或 `UWorldSubsystem` 上的动态多播委托 |
| 标签寻址、分层、跨线程、类型化有效负载 | `AsyncMessageSystem`插件（5.8中实验）|
| 能力激活和GAS周边活动 | `SendGameplayEventToActor` / `RegisterGameplayTagEvent`，由 `ue-gameplay-abilities` 所有 |

[Code] 子系统上的动态多播委托通常就足够了，而且不需要额外的费用：

```cpp
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMyScoreChanged, AActor*, Scorer, int32, NewScore);

UPROPERTY(BlueprintAssignable, Category = "Score")
FMyScoreChanged OnScoreChanged;
```

当侦听器必须通过标签层次结构寻址或必须运行游戏线程时，请使用`AsyncMessageSystem`。启用`.uproject`中的插件，并将`"AsyncMessageSystem"`添加到`PublicDependencyModuleNames`；它已经取决于`GameplayTags`。配方、逐字签名、绑定选项和端点位于[gameplay-messaging.md](references/gameplay-messaging.md)中。

```cpp
// MyScorePayload.h
#pragma once

#include "StructUtils/InstancedStruct.h"
#include "MyScorePayload.generated.h"

#define UE_API MYGAME_API

USTRUCT()
struct UE_API FMyScorePayload
{
    GENERATED_BODY()

    UPROPERTY()
    int32 NewScore = 0;
};

#undef UE_API
```

```cpp
// MyScoreComponent.cpp — queue side
#include "MyScoreComponent.h"
#include "AsyncMessageWorldSubsystem.h"
#include "AsyncMessageSystemBase.h"
#include "MyGameplayTags.h"
#include "MyScorePayload.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyScoreComponent)

void UMyScoreComponent::BroadcastScore(int32 NewScore)
{
    TSharedPtr<FAsyncMessageSystemBase> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(GetWorld());
    if (!Sys.IsValid())
    {
        return;
    }

    FMyScorePayload Payload;
    Payload.NewScore = NewScore;
    Sys->QueueMessageForBroadcast(FAsyncMessageId(TAG_MyGame_Message_ScoreChanged.GetTag()),
        FInstancedStruct::Make<FMyScorePayload>(Payload));
}
```

**不在引擎中：** `UGameplayMessageSubsystem` 及其 `GameplayMessageRouter` 是 Lyra 示例代码，复制到 Lyra 项目中，未在 `Engine/` 中发布。不要`#include "GameFramework/GameplayMessageSubsystem.h"`——它无法解决。将 Lyra 文件移植到您自己的模块中，或使用`AsyncMessageSystem`。

<a id="editor-ux-and-filtering"></a>
## 编辑器体验与过滤

`meta = (Categories = "…")` 将标签选择器限制为一个子树。元数据键为`Categories`和`GameplayTagFilter`，在`ObjectMacros.h`的`namespace GameplayTagsManager`中声明：

```cpp
UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Damage", meta = (Categories = "MyGame.Damage"))
FGameplayTag DamageType;

UFUNCTION(BlueprintCallable, Category = "Damage")
void ApplyElement(UPARAM(meta = (GameplayTagFilter = "MyGame.Damage")) FGameplayTag Element);
```

`UGameplayTagsManager::GetCategoriesMetaFromField` 首先读取`Categories`，然后回退到`GameplayTagFilter`； `GetCategoriesMetaFromFunction(Func, ParamName)` 解析Blueprint 引脚的滤波器。两者都接受以逗号分隔的根列表。

`UGameplayTagsSettings` 中的`FGameplayTagCategoryRemap` (`BaseCategory` → `RemapCategories`) 将引擎端过滤器（例如 Mover 或 GAS `Categories` 值）重定向到您自己的子树上，以便引擎属性显示您的标签。 `UGameplayTagsDeveloperSettings` (`config=EditorPerProjectUserSettings`) 保存从选择器添加新标签时使用的每个用户 `FavoriteTagSource` 和 `DeveloperConfigName`。 `IGameplayTagsModule::OnGameplayTagTreeChanged` 和 `OnTagSettingsChanged` 让编辑器工具在字典更改时刷新。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `UGameplayTagsManager::OnLastChanceToAddNativeTags()` | `CallOrRegister_OnAddNativeTagsDelegate`，或直接`AddNativeGameplayTag` | `UE_DEPRECATED(5.8)` 于 `GameplayTagsManager.h:415` |
| `CallOrRegister_OnDoneAddingNativeTags` | `CallOrRegister_OnDoneAddingNativeTagsDelegate` |名字从来不存在； `GameplayTagsManager.h:429` |
| `UGameplayTagsManager::GetSingleTagContainer(Tag)` | `FindTagNode(Tag)` 或 `FGameplayTag::GetSingleTagContainer()` | `UE_DEPRECATED(5.4)` 于 `GameplayTagsManager.h:472` |
| `FGameplayTagContainer::AddParentsForTag` | `ParseParentTags` 或 `UGameplayTagsManager::ExtractParentTags` | `UE_DEPRECATED(5.4)` 于 `GameplayTagContainer.h:615` |
| `UGameplayTagsManager::ShouldClearInvalidTags()` |什么都没有——无效标签永远不会被清除| `UE_DEPRECATED(5.5)` 于 `GameplayTagsManager.h:594` |
| `ClearInvalidTags` ini 密钥 |删除它 | `UE_DEPRECATED(5.5)` 于 `GameplayTagsSettings.h:115` |
| `+GameplayTagRedirects` 下`[/Script/Engine.Engine]` | `[/Script/GameplayTags.GameplayTagsSettings]`下的相同密钥 | “已弃用的位置”错误，`GameplayTagRedirectors.cpp:26-56` |
| `EGameplayTagMatchType::Explicit` / `IncludeParentTags` |每次调用的 `Exact` 后缀 (`HasTagExact`、`MatchesTagExact`) | 5.8 中不存在枚举 |
| `Container.HasTag(Tag, MatchTypeA, MatchTypeB)` | `HasTag(Tag)` 或 `HasTagExact(Tag)` |仅单参数形式，`GameplayTagContainer.h:299,316` |
| `Container.MatchesAll(Other)` | `HasAll(Other)` / `HasAllExact(Other)` |没有这样的成员； `GameplayTagContainer.h:379,402` |
| `Container.Matches(Query)` | `Container.MatchesQuery(Query)` 或 `Query.Matches(Container)` | `GameplayTagContainer.h:464,803` |
| `MakeQuery_MatchAnyTagsExact` | `MakeQuery_ExactMatchAnyTags` | `GameplayTagContainer.h:857` |
| `DEFINE_GAMEPLAY_TAG` / `DECLARE_GAMEPLAY_TAG_EXTERN`（无`UE_`）| `UE_DEFINE_GAMEPLAY_TAG` / `UE_DECLARE_GAMEPLAY_TAG_EXTERN` | `NativeGameplayTags.h:31,41` |
| `IGameplayTagsModule::Get().GetGameplayTagsManager()` | `UGameplayTagsManager::Get()` |模块仅公开两个变更委托，`GameplayTagsModule.h:47-50` |
| `UGameplayMessageSubsystem`（Lyra 样本，不是引擎）|[Code] 子系统委托，或 `AsyncMessageSystem` |不存在于`Engine/Source`或`Engine/Plugins`下的任何地方 |

<a id="common-mistakes"></a>
## 常见错误

**在管理器拥有标签之前请求标签：** 静态初始化或早期模块启动期间的`RequestGameplayTag(FName("MyGame.X"))`可确保并返回空标签。使用本机标签变量，或推迟查找`CallOrRegister_OnDoneAddingNativeTagsDelegate`。

**同一本机标记的两个定义：** 头文件中的 `UE_DEFINE_GAMEPLAY_TAG` 或两个 `.cpp` 文件中定义的相同变量是重复符号链接错误。在头文件中用`UE_DECLARE_GAMEPLAY_TAG_EXTERN`声明一次，在`.cpp`中定义一次。当标签是文件本地时使用`UE_DEFINE_GAMEPLAY_TAG_STATIC`。

**`MatchesTag`，其中精确性的含义是：** `Owned.HasTag(TAG_MyGame_Damage_Fire)` 对于装有 `MyGame.Damage.Fire.Napalm` 的容器为真，而 `DamageType.MatchesTag(FireTag)` 对于任何火灾子类型都为真。当您需要叶子且仅需要叶子时，请使用`HasTagExact` / `MatchesTagExact`。

**游戏代码中的硬编码标签字符串：** `RequestGameplayTag(FName("MyGame.State.Stunned"))` 散布在类中，重命名后仍然存在，没有编译错误，也没有重定向。一个原生标签，随处引用。

**模块依赖项：** `Engine.Build.cs` 将 `"GameplayTags"` 列为*公共*依赖项，因此任何依赖于 `Engine` 的模块都已经在没有它的情况下编译和链接标签代码。无论如何，显式添加`"GameplayTags"`（如果标签类型出现在公共头文件中，则为公共，否则为私有），因此如果`Engine`被删除并且IWYU工具看到它，依赖关系仍然存在。不依赖于`Engine`（罕见）的模块确实需要它。

**在没有重定向的情况下重命名 ini 标签：**引用旧名称的每个资产都会加载无效标签，并且 `WarnOnInvalidTags` 最多会记录它。在与重命名相同的提交中添加 `+GameplayTagRedirects=(OldTagName="Old",NewTagName="New")`。

**晚于`FastReplication=True`调用`AddNativeGameplayTag`：**网络索引表已经建立，因此客户端和服务器不同意。在模块启动时注册，或使用`bDynamicReplication`代替。

**每帧构建一个 `FGameplayTagQuery`：** `BuildQuery` 发出令牌流。在构造函数或`BeginPlay`中构建它，存储它，并在热路径中调用`Matches`。

**期望 Lyra 消息路由器：** `#include "GameFramework/GameplayMessageSubsystem.h"` 在干净的项目中无法解析 - 该子系统随 Lyra 示例一起提供，而不是引擎。[Code] 使用子系统委托或`AsyncMessageSystem`插件。

<a id="related-skills"></a>
## 相关技能

- `ue-gameplay-abilities` — GAS侧标签用法：能力激活门、授予标签、`RegisterGameplayTagEvent`和游戏事件
- `ue-state-trees` — 评估标签容器和查询的状态树条件和任务
- `ue-game-features` — 插件范围的标签 ini 源以及注册它们的激活生命周期
- `ue-ai-navigation` — 智能对象和行为标签过滤
- `ue-cpp-foundations` — `UPROPERTY`/`UFUNCTION` 指定符、委托、承载消息传递的子系统
- `ue-networking-replication` — 复制标签属性、推送模型、RPC 成本
- `ue-data-assets-tables` — `UDataTable` 用作标签源和标签键控数据的资产
