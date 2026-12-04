<a id="gameplay-tag-api-reference"></a>
# 游戏标签API参考

`GameplayTags` 运行时模块的完整表面。目标引擎：UE 5.8。
头文件位于 `Engine/Source/Runtime/GameplayTags/Classes` 和 `.../Public` 中。

Build.cs: `PublicDependencyModuleNames.Add("GameplayTags");` — 模块本身取决于
`Core`、`CoreUObject`、`Engine` 和 `DeveloperSettings`。

| 标题|持有 |
|---|---|
| `GameplayTagContainer.h` | `FGameplayTag`、`FGameplayTagContainer`、`FGameplayTagQuery`、`FGameplayTagQueryExpression` |
| `GameplayTagsManager.h` | `UGameplayTagsManager`、`FGameplayTagTableRow`、`FGameplayTagSource`、`FGameplayTagNode` |
| `NativeGameplayTags.h` | `UE_*_GAMEPLAY_TAG*` 宏和 `FNativeGameplayTag` |
| `GameplayTagsSettings.h` | `UGameplayTagsSettings`、`UGameplayTagsList`、`UGameplayTagsDeveloperSettings` |
| `GameplayTagAssetInterface.h` | `IGameplayTagAssetInterface` |
| `BlueprintGameplayTagLibrary.h` | `UBlueprintGameplayTagLibrary` |
| `GameplayTagRedirectors.h` | `FGameplayTagRedirect`、`FGameplayTagRedirectors` |
| `GameplayTagsModule.h` | `IGameplayTagsModule`（仅限两名变更代表）|

---

<a id="fgameplaytag"></a>
## FGameplayTag

一个`USTRUCT(BlueprintType)`包裹着一个`FName`。按值复制。

```cpp
static FGameplayTag RequestGameplayTag(const FName& TagName, bool ErrorIfNotFound = true);
static bool IsValidGameplayTagString(const FString& TagString, FText* OutError = nullptr, FString* OutFixedString = nullptr);

bool MatchesTag(const FGameplayTag& TagToCheck) const;
bool MatchesTagExact(const FGameplayTag& TagToCheck) const;
int32 MatchesTagDepth(const FGameplayTag& TagToCheck) const;
bool MatchesAny(const FGameplayTagContainer& ContainerToCheck) const;
bool MatchesAnyExact(const FGameplayTagContainer& ContainerToCheck) const;

bool IsValid() const;
FGameplayTagContainer GetSingleTagContainer() const;
FGameplayTag RequestDirectParent() const;
FGameplayTagContainer GetGameplayTagParents() const;
void ParseParentTags(TArray<FGameplayTag>& UniqueParentTags) const;
FName GetTagLeafName() const;
FString ToString() const;
FName GetTagName() const;

bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);
void PostSerialize(const FArchive& Ar);
void FromExportString(const FString& ExportString, int32 PortFlags = 0);

static const FGameplayTag EmptyTag;
```

`RequestGameplayTag` 确保当 `ErrorIfNotFound` 为真且标签未注册时；通过`false`
用于可选查找（读取用户数据、容忍禁用的插件）并检查`IsValid()`。

`MatchesTagDepth` 返回两个标签共享的层次结构级别数 — 对于评分非常有用
候选处理程序之间的“最佳匹配”。

`ParseParentTags` 无需咨询管理器即可解析名称，因此它也适用于以下标签：
源尚未加载。 `GetGameplayTagParents` 通过管理器并返回一个容器。

`FGameplayTag` 来自 `FName` 的构造函数受到保护：仅 `UGameplayTagsManager`，
`FGameplayTagRedirectors`、`FNativeGameplayTag` 和容器/节点类型可以从原始构建一个
文本。其他一切都通过 `RequestGameplayTag` 或本机标签变量。

<a id="fgameplaytagcontainer"></a>
## FGameplayTagContainer

保存显式 `GameplayTags` 数组和瞬态 `ParentTags` 数组，因此父级感知检查是
数组搜索。 `Num()` 仅计算显式数组。

```cpp
explicit FGameplayTagContainer(const FGameplayTag& Tag);
template<class AllocatorType>
static FGameplayTagContainer CreateFromArray(const TArray<FGameplayTag, AllocatorType>& SourceTags);

bool HasTag(const FGameplayTag& TagToCheck) const;
bool HasTagExact(const FGameplayTag& TagToCheck) const;
bool HasAny(const FGameplayTagContainer& ContainerToCheck) const;
bool HasAnyExact(const FGameplayTagContainer& ContainerToCheck) const;
bool HasAll(const FGameplayTagContainer& ContainerToCheck) const;
bool HasAllExact(const FGameplayTagContainer& ContainerToCheck) const;
bool MatchesQuery(const struct FGameplayTagQuery& Query) const;

FGameplayTagContainer Filter(const FGameplayTagContainer& OtherContainer) const;
FGameplayTagContainer FilterExact(const FGameplayTagContainer& OtherContainer) const;
FGameplayTagContainer GetGameplayTagParents() const;

void AddTag(const FGameplayTag& TagToAdd);
void AddTagFast(const FGameplayTag& TagToAdd);
bool AddLeafTag(const FGameplayTag& TagToAdd);
bool RemoveTag(const FGameplayTag& TagToRemove, bool bDeferParentTags = false);
void RemoveTags(const FGameplayTagContainer& TagsToRemove);
void AppendTags(FGameplayTagContainer const& Other);
void AppendMatchingTags(FGameplayTagContainer const& OtherA, FGameplayTagContainer const& OtherB);
void Reset(int32 Slack = 0);
void FillParentTags();

int32 Num() const;
bool IsValid() const;
bool IsEmpty() const;
bool IsValidIndex(int32 Index) const;
FGameplayTag GetByIndex(int32 Index) const;
FGameplayTag First() const;
FGameplayTag Last() const;
const TArray<FGameplayTag>& GetGameplayTagArray() const;
TArray<FGameplayTag>::TConstIterator CreateConstIterator() const;

FString ToString() const;
FString ToStringSimple(bool bQuoted = false) const;
TArray<FString> ToStringsMaxLen(int32 MaxLen) const;
FText ToMatchingText(EGameplayContainerMatchType MatchType, bool bInvertCondition) const;
bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

static const FGameplayTagContainer EmptyContainer;
```

咬人的注意事项：

- **单个标签的构造函数是`explicit`**，故意：`SomeFunctionTakingContainer(MyTag)`
  不会编译。使用`MyTag.GetSingleTagContainer()`或`FGameplayTagContainer(MyTag)`。
- `Filter` 保留 **此** 容器的标签，其父链与显式标签匹配
  `OtherContainer`，因此 `{A.1, C}.Filter({A})` 返回 `{A.1}` — 子名称，而不是 `A`。 `FilterExact`
  比较名称，是真正的交集。
- `AppendMatchingTags(OtherA, OtherB)` 添加 `OtherA` 的标签，其父链与显式匹配
  `OtherB`中包含标签，因此结果带有`OtherA`的名称。对于严格的交叉点，请使用`FilterExact`；
  对于析取并集，`AppendTags` 构建并集，`FilterExact` 构建交集，
  然后 `RemoveTags` 并集的交集。
- `RemoveTag(Tag, bDeferParentTags = true)` 跳过 `FillParentTags` 重建 — 调用 `FillParentTags()`
  一批删除后的自己。
- 该容器支持基于范围的`for`，它仅迭代显式标签。
- `ToStringSimple(true)` 引用每个标签，这就是您在构建日志行时想要的
  再次解析。

`EGameplayContainerMatchType` 是 `Any` 或 `All`，仅由 `ToMatchingText` 用于构建
人类可读的描述。

<a id="fgameplaytagquery"></a>
## FGameplayTagQuery

```cpp
bool Matches(FGameplayTagContainer const& Tags) const;
bool IsEmpty() const;
void Clear();
void Build(struct FGameplayTagQueryExpression& RootQueryExpr, FString InUserDescription = FString());
static FGameplayTagQuery BuildQuery(struct FGameplayTagQueryExpression& RootQueryExpr, FString InDescription = FString());
void GetQueryExpr(struct FGameplayTagQueryExpression& OutExpr) const;
void ReplaceTagsFast(FGameplayTagContainer const& Tags);
void ReplaceTagFast(FGameplayTag const& Tag);
void SetUserDescription(const FString& InUserDescription);
const FString& GetDescription() const;
const TArray<FGameplayTag>& GetGameplayTagArray() const;

static FGameplayTagQuery MakeQuery_MatchAnyTags(FGameplayTagContainer const& InTags);
static FGameplayTagQuery MakeQuery_MatchAllTags(FGameplayTagContainer const& InTags);
static FGameplayTagQuery MakeQuery_MatchNoTags(FGameplayTagContainer const& InTags);
static FGameplayTagQuery MakeQuery_ExactMatchAnyTags(FGameplayTagContainer const& InTags);
static FGameplayTagQuery MakeQuery_ExactMatchAllTags(FGameplayTagContainer const& InTags);
static FGameplayTagQuery MakeQuery_MatchTag(FGameplayTag const& InTag);

static const FGameplayTagQuery EmptyQuery;
```

该查询存储 `TagDictionary` 以及已编译的 `QueryTokenStream`。 `Build`/`BuildQuery` 发出该信号
流； `Matches` 走它。 `EGameplayTagQueryExprType` 枚举节点种类：`AnyTagsMatch`，
`AllTagsMatch`、`NoTagsMatch`、`AnyExprMatch`、`AllExprMatch`、`NoExprMatch`、`AnyTagsExactMatch`、
`AllTagsExactMatch`。

`FGameplayTagQueryExpression` 是一个普通结构体（不是 `USTRUCT`），具有流畅的设置器返回
`FGameplayTagQueryExpression&`，这就是临时链的原因：

```cpp
FGameplayTagQuery Q = FGameplayTagQuery::BuildQuery(
    FGameplayTagQueryExpression()
        .AnyExprMatch()
        .AddExpr(FGameplayTagQueryExpression().AllTagsMatch().AddTag(TAG_MyGame_Damage_Fire))
        .AddExpr(FGameplayTagQueryExpression().AllTagsExactMatch().AddTag(TAG_MyGame_State_Stunned)),
    TEXT("Fire or exactly Stunned"));
```

`AddTag` 有 3 个重载 — `FGameplayTag`、`FName`、`const TCHAR*` — 并且 `AddTags` 需要一个
容器。 `AddExpr` 需要表达式集类型（`AnyExprMatch`、`AllExprMatch`、`NoExprMatch`）；
在一个节点上混合标签和表达式集会触发`UsesTagSet()` / `UsesExprSet()` 中的`ensure`。

`ConvertToJsonObject` / `MakeFromJsonObject` 通过 JSON 往返表达式，这就是
工具将查询存储在`UPROPERTY`之外。

在编辑器中，通过 `UEditableGameplayTagQuery` 编辑 `FGameplayTagQuery` 属性，
`UEditableGameplayTagQueryExpression` 子类，每种表达式类型一个（`AnyTagsMatch`，
`AllTagsMatch`、`NoTagsMatch`、`AnyTagsExactMatch`、`AllTagsExactMatch`、`AnyExprMatch`、
`AllExprMatch`、`NoExprMatch`）。这些是
`Transient`，仅限编辑器并在保存时转换回令牌流 - 切勿从以下位置引用它们
运行时代码。

<a id="ugameplaytagsmanager"></a>
## UGameplayTagsManager

`UCLASS(config=Engine)` 单例。 `UGameplayTagsManager::Get()` 在第一次使用时构造它；
对于关闭路径，`GetIfAllocated()` 返回 null 而不是构造。

```cpp
static UGameplayTagsManager& Get();
static UGameplayTagsManager* GetIfAllocated();

FGameplayTag RequestGameplayTag(FName TagName, bool ErrorIfNotFound = true) const;
void RequestGameplayTagContainer(const TArray<FString>& TagStrings, FGameplayTagContainer& OutTagsContainer, bool bErrorIfNotFound = true) const;
FGameplayTag FindGameplayTagFromPartialString_Slow(FString PartialString) const;
bool IsValidGameplayTagString(const FString& TagString, FText* OutError = nullptr, FString* OutFixedString = nullptr);

FGameplayTag AddNativeGameplayTag(FName TagName, const FString& TagDevComment = TEXT("(Native)"));
void DoneAddingNativeTags();
static FDelegateHandle CallOrRegister_OnAddNativeTagsDelegate(const FSimpleMulticastDelegate::FDelegate& Delegate);
static FDelegateHandle CallOrRegister_OnDoneAddingNativeTagsDelegate(const FSimpleMulticastDelegate::FDelegate& Delegate);
static void UnregisterNativeTagDelegate(FDelegateHandle DelegateHandle);

FGameplayTagContainer RequestGameplayTagParents(const FGameplayTag& GameplayTag) const;
bool ExtractParentTags(const FGameplayTag& GameplayTag, TArray<FGameplayTag>& UniqueParentTags) const;
FGameplayTagContainer RequestGameplayTagChildren(const FGameplayTag& GameplayTag) const;
FGameplayTag RequestGameplayTagDirectParent(const FGameplayTag& GameplayTag) const;
void RequestAllGameplayTags(FGameplayTagContainer& TagContainer, bool OnlyIncludeDictionaryTags) const;

TSharedPtr<FGameplayTagNode> FindTagNode(const FGameplayTag& GameplayTag) const;
TSharedPtr<FGameplayTagNode> FindTagNode(FName TagName) const;
void SplitGameplayTagFName(const FGameplayTag& Tag, TArray<FName>& OutNames) const;
int32 GameplayTagsMatchDepth(const FGameplayTag& GameplayTagOne, const FGameplayTag& GameplayTagTwo) const;
int32 GetNumberOfTagNodes(const FGameplayTag& GameplayTag) const;

void LoadGameplayTagTables(bool bAllowAsyncLoad = false);
void AddTagIniSearchPath(const FString& RootDir, const TSet<FString>* PluginConfigsCache = nullptr);
bool RemoveTagIniSearchPath(const FString& RootDir);
void GetTagSourceSearchPaths(TArray<FString>& OutPaths);
int32 GetNumTagSourceSearchPaths();
const FGameplayTagSource* FindTagSource(FName TagSourceName) const;
void FindTagSourcesWithType(EGameplayTagSourceType TagSourceType, TArray<const FGameplayTagSource*>& OutArray) const;
void FindTagsWithSource(FStringView PackageNameOrPath, TArray<FGameplayTag>& OutTags) const;
void GetAllTagsFromSource(FName TagSource, TArray<TSharedPtr<FGameplayTagNode>>& OutTagArray) const;

bool ShouldImportTagsFromINI() const;
bool ShouldWarnOnInvalidTags() const;
bool ShouldUseFastReplication() const;
bool ShouldUseDynamicReplication() const;
bool ShouldUnloadTags() const;
void SetShouldUnloadTagsOverride(bool bShouldUnloadTags);
void ClearShouldUnloadTagsOverride();

FName GetTagNameFromNetIndex(FGameplayTagNetIndex Index) const;
FGameplayTagNetIndex GetNetIndexFromTag(const FGameplayTag& InTag) const;
int32 GetNetIndexTrueBitNum() const;
int32 GetNetIndexFirstBitSegment() const;
FGameplayTagNetIndex GetInvalidTagNetIndex() const;
uint32 GetNetworkGameplayTagNodeIndexHash() const;
```

`FGameplayTagNetIndex`为`uint16`； `INVALID_TAGNETINDEX` 是 `MAX_uint16`。

`RequestAllGameplayTags(Container, /*OnlyIncludeDictionaryTags*/ true)` 跳过仅存在的标签
因为孩子暗示了它们——这是构建编辑列表的通常选择。

`FindTagNode` 返回`TSharedPtr<FGameplayTagNode>` 并获取管理者的锁；在编辑器中
也遵循重定向器。 `FGameplayTagNode` 暴露`GetSingleTagContainer()`、`GetCompleteTag()`、
`GetCompleteTagName()`、`GetCompleteTagString()`、`GetSimpleTagName()`、`GetChildTagNodes()`、
`GetParentTagNode()`、`GetNetIndex()`、`IsExplicitTag()`、`IsRestrictedGameplayTag()`、
`GetAllowNonRestrictedChildren()`，和（仅限编辑器）`GetDevComment()`，`GetFirstSourceName()`，
`GetAllSourceNames()`。

`FGameplayTagNativeAdder` 是宏的较旧替代方案：[Code] 子类化它，覆盖
`virtual void AddTags()` 并在里面调用`AddNativeGameplayTag`。宏是首选——它们
模块卸载时自动取消注册。

`UGameplayTagsManager::OnGameplayTagLoadedDelegate`（`DECLARE_TS_MULTICAST_DELEGATE_OneParam`）起火
对于序列化过程中解析的每个标签； `OnFilterGameplayTag` 和 `OnFilterGameplayTagChildren`
让编辑器工具对选择器隐藏标签。

<a id="ini-and-data-table-sources-in-detail"></a>
## ini 与数据表来源详解

`UGameplayTagsList` (`config = GameplayTagsList`) 是每个 ini 标记文件的基础并拥有
`ConfigFileName`、`GameplayTagRedirects` 和 `GameplayTagList`。 `UGameplayTagsSettings`
(`config=GameplayTags, defaultconfig`) 派生自它并添加了项目范围的设置，因此
所有内容都落在 `Config/DefaultGameplayTags.ini` 的 `[/Script/GameplayTags.GameplayTagsSettings]` 下。

```ini
[/Script/GameplayTags.GameplayTagsSettings]
ImportTagsFromConfig=True
WarnOnInvalidTags=True
AllowEditorTagUnloading=True
AllowGameTagUnloading=False
FastReplication=False
bDynamicReplication=True
NumBitsForContainerSize=6
NetIndexFirstBitSegment=16
InvalidTagCharacters="\"',"
+CommonlyReplicatedTags=MyGame.State.Stunned
+GameplayTagList=(Tag="MyGame.State.Stunned",DevComment="Character cannot act")
+CategoryRemapping=(BaseCategory="Mover",RemapCategories=("MyGame.Movement"))
+RestrictedConfigFiles=(RestrictedConfigName="DesignTags.ini",Owners=("design-lead"))
```

额外来源：

- `Config/Tags/*.ini` 自动添加 (`FPaths::ProjectConfigDir() / TEXT("Tags")`)。
- `AddTagIniSearchPath(RootDir)` 注册任何其他目录；游戏功能插件使用这个，所以他们的
  标签仅在活动时出现。 `RemoveTagIniSearchPath` 注销，并且需要
  `AllowEditorTagUnloading` / `AllowGameTagUnloading` 实际删除标签。
- `GameplayTagTableList` 保存 `FSoftObjectPath` 到 [DataAsset] `UDataTable` 资产，其行结构为
  `FGameplayTagTableRow`（`Tag`、`DevComment`）。 `LoadGameplayTagTables(bAllowAsyncLoad)` 加载它们。
- 限制标签使用存储在a中的`FRestrictedGameplayTagTableRow`（添加`bAllowNonRestrictedChildren`）
  `URestrictedGameplayTagsList` 文件名为`FRestrictedConfigInfo::RestrictedConfigName`，位于
  `Config/Tags/`。只有列出的`Owners`才可以编辑；将其用于 a 的前两层
  大的层次结构。

`FGameplayTagSource` 描述标签的来源：`SourceName`、`SourceType`，以及
`UGameplayTagsList` / `URestrictedGameplayTagsList` 支持它的对象。 `GetConfigFileName()` 返回
ini 路径。

<a id="redirects"></a>
### 重定向

```ini
+GameplayTagRedirects=(OldTagName="MyGame.State.Stun",NewTagName="MyGame.State.Stunned")
```

`FGameplayTagRedirect` 是 `{ FName OldTagName; FName NewTagName; }`。 `FGameplayTagRedirectors::Get()`
暴露 `RedirectTag(const FName& InTagName, FGameplayTag& OutTag)`、`RefreshTagRedirects()` 和
`AddRedirectsFromSource(const FGameplayTagSource*)`，但该类没有`GAMEPLAYTAGS_API`
(`GameplayTagRedirectors.h:45`)，所以从另一个模块调用它是一个链接错误。序列化调用
`UGameplayTagsManager::RedirectSingleGameplayTag` / `RedirectTagsForContainer` /
`ImportSingleGameplayTag`，因此重定向适用于加载、文本导入和资产注册表。

构建地图时，一个列表内的多跳重定向将被展平（十次迭代）
递归防护），因此`A → B → C`直接将`A`解析为`C`。 `NewTagName` 不是的重定向
注册标签仍然会产生无效标签，因此每个链都必须实名。

<a id="igameplaytagassetinterface"></a>
## IGameplayTagAssetInterface

```cpp
virtual void GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const = 0;
virtual bool HasMatchingGameplayTag(FGameplayTag TagToCheck) const;
virtual bool HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const;
virtual bool HasAnyMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const;
```

[Code] 只有`GetOwnedGameplayTags`是纯虚拟的；三个`Has*`函数都有引擎实现
调用它，因此覆盖它们只是为了添加更快的路径。 `UINTERFACE` 是
`meta=(CannotImplementInterfaceInBlueprint)` — 仅限 C++。

<a id="ublueprintgameplaytaglibrary"></a>
## UBlueprintGameplayTagLibrary

除非另有说明，否则每个静态都是`BlueprintPure`，大多数都是`BlueprintThreadSafe`。 Blueprint面
采用 `bExactMatch` bool，其中 C++ 有两个不同名称的函数。

| 功能| C++ 等效 |
|---|---|
| `MatchesTag(TagOne, TagTwo, bExactMatch)` | `MatchesTag` / `MatchesTagExact` |
| `MatchesAnyTags(TagOne, OtherContainer, bExactMatch)` | `MatchesAny` / `MatchesAnyExact` |
| `HasTag(TagContainer, Tag, bExactMatch)` | `HasTag` / `HasTagExact` |
| `HasAnyTags(TagContainer, OtherContainer, bExactMatch)` | `HasAny` / `HasAnyExact` |
| `HasAllTags(TagContainer, OtherContainer, bExactMatch)` | `HasAll` / `HasAllExact` |
| `Filter(TagContainer, OtherContainer, bExactMatch)` | `Filter` / `FilterExact` |
| `DoesContainerMatchTagQuery(TagContainer, TagQuery)` | `FGameplayTagContainer::MatchesQuery` |
| `MakeGameplayTagQuery_MatchAnyTags` / `_MatchAllTags` / `_MatchNoTags` | `MakeQuery_*` 静态 |
| `AddGameplayTag` / `RemoveGameplayTag` / `AppendGameplayTagContainers` (`BlueprintCallable`) | `AddTag` / `RemoveTag` / `AppendTags` |
| `GetOwnedGameplayTags(TagContainerInterface)` | `IGameplayTagAssetInterface::GetOwnedGameplayTags` |
| `GetAllActorsOfClassMatchingTagQuery` (`BlueprintCallable`) |没有直接的 C++ 等效项 |
| `GetDebugStringFromGameplayTag` / `GetDebugStringFromGameplayTagContainer` | `ToString` / `ToStringSimple` |

`IsGameplayTagValid`、`GetTagName`、`MakeLiteralGameplayTag`、`GetNumGameplayTagsInContainer`、
`MakeGameplayTagContainerFromArray`、`MakeGameplayTagContainerFromTag`、`BreakGameplayTagContainer`
和`IsTagQueryEmpty`完善了图书馆。

<a id="editor-filtering-metadata"></a>
## 编辑器过滤元数据

元数据键在 `namespace GameplayTagsManager` 中声明
`CoreUObject/Public/UObject/ObjectMacros.h`：

| 关键|适用于 |效果|
|---|---|---|
| `Categories` | `FGameplayTag` / `FGameplayTagContainer` 属性及功能参数 |将选取器限制为该子树 |
| `GameplayTagFilter` |通过`UPARAM(meta = (…))`成为Blueprint引脚的功能参数 |对引脚选择器的相同限制 |

```cpp
UPROPERTY(EditDefaultsOnly, Category = "Damage", meta = (Categories = "MyGame.Damage"))
FGameplayTag DamageType;

UPROPERTY(EditDefaultsOnly, Category = "Gating", meta = (Categories = "MyGame.State"))
FGameplayTagContainer BlockedByTags;
```

逗号分隔多个根：`meta = (Categories = "MyGame.Damage,MyGame.Element")`。
`UGameplayTagsManager::GetCategoriesMetaFromField` 首先读取 `Categories` 然后回退到
`GameplayTagFilter`； `GetCategoriesMetaFromFunction(const UFunction* Func, FName ParamName)` 解决
Blueprint 引脚的过滤器，以及 `GetCategoriesMetaFromPropertyHandle` 详细信息行的过滤器。
`GetFilteredGameplayRootTags(InFilterString, OutTagArray)` 将这样的字符串应用于标签树。

`UGameplayTagsSettings` 中的`FGameplayTagCategoryRemap` 将引擎声明的 `BaseCategory` 映射到一个
或更多项目`RemapCategories`，因此过滤器显示`Mover`的引擎属性可以显示您的
`MyGame.Movement` 标签代替。 `UGameplayTagsDeveloperSettings`
（`config=EditorPerProjectUserSettings`，显示名称“游戏标签编辑”）保存每个用户
`DeveloperConfigName`和`FavoriteTagSource`决定新创建的标签落在哪个ini中。

`IGameplayTagsModule::OnGameplayTagTreeChanged` 和 `IGameplayTagsModule::OnTagSettingsChanged` 是
`FSimpleMulticastDelegate`用于刷新编辑器UI。 `UGameplayTagsManager::OnEditorRefreshGameplayTagTree`
是编辑器端重建挂钩。 `PushDeferOnGameplayTagTreeChangedBroadcast()` /
`PopDeferOnGameplayTagTreeChangedBroadcast()` 将大量注册批量合并到一个通知中，并且
`SetShouldDeferGameplayTagTreeRebuilds(true)` / `ClearShouldDeferGameplayTagTreeRebuilds(bRebuildTree)`
抑制重建本身。

`FGameplayTagCreationWidgetHelper` 是一个空的 `USTRUCT`，您嵌入到另一个结构中以获得内联
详细信息面板中的“创建新标签”小部件。

<a id="replication-settings-reference"></a>
## 复制设置参考

| 设置|默认行为 |何时改变 |
|---|---|---|
| `FastReplication` |离开。标签按名称复制 |仅当客户端和服务器字典可证明相同时才打开 - 无每端插件，无运行时 `AddNativeGameplayTag` |
| `bDynamicReplication` |仅当`FastReplication`关闭时有效 |具有不同客户端/服务器字典的大型标签集|
| `CommonlyReplicatedTags` |空 |列出您最热门的标签，以便它们采用较低的净索引并适合第一个位段 |
| `NetIndexFirstBitSegment` |项目默认|调整大小，使 `CommonlyReplicatedTags` 合适；超出它的标签支付额外的“更多”位加上第二段|
| `NumBitsForContainerSize` |项目默认|从您实际复制的最大容器中设置 |

`ShouldUseFastReplication()`和`ShouldUseDynamicReplication()`报告有效模式；
`GetNetIndexTrueBitNum()` 是 `ceil(log2(InvalidTagNetIndex))`，其中 `InvalidTagNetIndex` 是复制标签计数 + 1 (`GameplayTagsManager.cpp:811`)； 16只是标签树构建之前的值（`:347`），不是上限。
