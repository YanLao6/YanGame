<a id="gameplay-framework-class-map"></a>
# 游戏框架类映射

目标引擎：**UE 5.8**。每个类所在的位置、谁拥有它、确切的生命周期顺序、技能主体缩写的完整类声明以及经过验证的成员表。

---

<a id="authority-and-presence-matrix"></a>
## 权威和存在矩阵

| 类 |专用服务器 |侦听服务器（主机）|侦听服务器（远程客户端）|独立|
|---|---|---|---|---|
| `AGameModeBase` / `AGameMode` |是（权威）|是（权威）|否 — `nullptr` |是（权威）|
| `AGameStateBase` / `AGameState` |是 |是 |是（重复）|是 |
| `APlayerController`（本地玩家）|不适用 |是（权威+地方） |是（仅限自己）|是 |
| `APlayerController`（远程玩家）|是（所有玩家）|是（所有玩家）|否 — 不存在 |不适用 |
| `APlayerState`（所有玩家）|是（全部）|是（全部）|是（全部，复制）|是 |
| `APawn` / `ACharacter`（本地拥有）|是（权威）|是（权威+地方） |是（自主代理）|是 |
| `APawn` / `ACharacter`（远程拥有）|是（权威）|是（权威）|是（模拟代理）|不适用 |
| `UGameInstance` |是 |是 |是 |是 |
| `AHUD` |否 |是（仅限主机玩家）|是（仅限自己）|是 |
| `APlayerCameraManager` |否 |是（仅限主机玩家）|是（仅限自己）|是 |

角色来自`Engine/Classes/Engine/EngineTypes.h`中的`ENetRole`。模拟代理根据服务器更新插入其转换；自治代理在本地进行预测并进行纠正。

---

<a id="class-ownership-chain"></a>
## 类所有权链

```
UGameInstance  [persists across every level load]
  |
  +-- UWorld
        |
        +-- AGameModeBase        [server only]
        |     |
        |     +-- AGameStateBase [server + all clients]
        |           |
        |           +-- PlayerArray[]  --> APlayerState per player
        |
        +-- APlayerController    [server: all; client: own only]
              |
              +-- APlayerState           [server + all clients]
              +-- AHUD                   [local client only]
              +-- APlayerCameraManager   [local client only]
              +-- (possesses) --> APawn / ACharacter
                                    |
                                    +-- UCapsuleComponent  (root)
                                    +-- USkeletalMeshComponent
                                    +-- UCharacterMovementComponent
```

---

<a id="responsibility-summary"></a>
## 职责概要

| 类 |主要责任|不要放在这里 |
|---|---|---|
| `AGameModeBase` |规则、加入批准、生成选择、比赛初始化 |客户端必须读取的任何数据 |
| `AGameMode` | `AGameModeBase` 加上比赛状态机 |每个玩家的数据|
| `AGameStateBase` |全局复制状态：服务器时钟，`PlayerArray`，已开始播放 |仅服务器决策 |
| `AGameState` | `AGameStateBase` 加 `MatchState` 和 `ElapsedTime` |仅客户端UI状态|
| `APlayerController` |输入，相机所有权，HUD所有权，占有，RPC桥|其他客户需要的数据 |
| `APlayerState` |复制每个玩家的数据：姓名、得分、球队、ping |输入处理，UI |
| `APawn` |最小可拥有的Actor，定制动作|任何需要胶囊/网状/CMC |
| `ACharacter` |具有胶囊、骨骼网格和 CMC 预测的人形身体 |游戏规则、计分 |
| `UGameInstance` |跨级别持久性：会话句柄、保存游戏参考、分析 |每场比赛状态 |
| `AHUD` |仅本地画布覆盖和调试显示 |任何复制的数据 |

---

<a id="player-join-sequence-server-side"></a>
## BeginPlay家加入顺序（服务器端）

```
1. InitGame(MapName, Options, ErrorMessage)
      Before any player connects. InitGameState() follows.

2. PreLogin(Options, Address, UniqueId, ErrorMessage)
      Set ErrorMessage to a non-empty string to reject the connection.

3. Login(NewPlayer, InRemoteRole, Portal, Options, UniqueId, ErrorMessage)
      Calls SpawnPlayerController(), which creates the APlayerController
      and its APlayerState. Returns nullptr on failure.

4. PostLogin(NewPlayer)
      First point where server-to-client RPCs are safe.
      GameState->PlayerArray now contains this player.

5. OnPostLogin(NewPlayer)                      [protected]
      Called at the end of PostLogin. Broadcasts GameModePostLoginEvent
      and fires the K2_PostLogin Blueprint event.

6. HandleStartingNewPlayer_Implementation(NewPlayer)
      Calls RestartPlayer(NewPlayer) unless bStartPlayersAsSpectators,
      MustSpectate() or !PlayerCanRestart().

7. RestartPlayer(NewPlayer)
      FindPlayerStart() -> ChoosePlayerStart()
      SpawnDefaultPawnFor()
      NewPlayer->Possess(Pawn)
```

[Code] `DispatchPostLogin` 已弃用（`UE_DEPRECATED(5.6)`、`GameFramework/GameModeBase.h:329`）且其主体为空 — 改为覆盖 `OnPostLogin`。

---

<a id="player-logout-sequence"></a>
## BeginPlay家注销顺序

```
1. PlayerController destroyed        -- AController::Destroyed (server, controller has a PlayerState)
2. Logout(Exiting)                    -- GameMode notified
3. CleanupPlayerState()               -- PlayerState->Destroy(); APlayerState::Destroyed
                                         calls GameState->RemovePlayerState(this)
4. UnPossess(), controller removed from the world
```

---

<a id="seamless-travel-actor-survival"></a>
## 无缝切换Actor生存

使用`bUseSeamlessTravel = true`，旅行分两条腿进行：当前地图→过渡地图，然后过渡地图→目的地地图。双腿均称为`GetSeamlessTravelActorList(bool bToTransition, TArray<AActor*>& ActorList)`。

| 对象|经受住无缝切换|笔记|
|---|---|---|
| `UGameInstance` |是 |从未被摧毁|
| `APlayerController` |是（已转移）|类可能会通过`GetPlayerControllerClassToSpawnForSeamlessTravel`改变|
| [Code] `APlayerState` |是（重复）| `CopyProperties` 是您携带自定义字段的钩子 |
| `AGameModeBase` |否 |目的地地图中产生了新的 |
| `AGameStateBase` |否 |目的地地图中产生了新的 |
| `APawn` / `ACharacter` |否（默认）|被摧毁；由 `RestartPlayer` 重生 |
| [Code] 定制Actor|可选|将它们添加到`GetSeamlessTravelActorList` |

`APlayerController::SeamlessTravelCount`和`LastCompletedSeamlessTravelCount`让您检测到旅行刚刚结束。

---

<a id="full-class-declarations"></a>
## [Code] 完整类声明

[Code] 这些是技能正文缩写的标题。示例名称为模块 `MyGame` 中的 `AMy*` / `UMy*` 以及 API 宏 `MYGAME_API`。

<a id="amygamemodeh"></a>
### [Code] AMyGameMode.h

```cpp
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameMode.h"
#include "MyGameMode.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyGameMode : public AGameMode
{
    GENERATED_BODY()

public:
    UE_API AMyGameMode();

    UE_API virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
    UE_API virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
    UE_API virtual void PostLogin(APlayerController* NewPlayer) override;
    UE_API virtual void Logout(AController* Exiting) override;

protected:
    UE_API virtual void OnPostLogin(AController* NewPlayer) override;
    UE_API virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
    UE_API virtual APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot) override;
    UE_API virtual bool ReadyToStartMatch_Implementation() override;
    UE_API virtual bool ReadyToEndMatch_Implementation() override;
    UE_API virtual void HandleMatchHasStarted() override;

    UPROPERTY(EditDefaultsOnly, Category = "Match")
    int32 MinPlayersToStart = 2;

    UPROPERTY(EditDefaultsOnly, Category = "Match")
    int32 ScoreLimit = 10;
};

#undef UE_API
```

<a id="team-aware-player-start-selection"></a>
### [Code] 具有团队意识的球员开始选择

```cpp
// MyGameMode.cpp - also include EngineUtils.h, GameFramework/PlayerStart.h and MyPlayerState.h
#include "MyGameMode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameMode)
AActor* AMyGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
    const AMyPlayerState* PS = Player ? Player->GetPlayerState<AMyPlayerState>() : nullptr;
    const FName WantedTag = (PS && PS->TeamIndex == 0) ? FName("TeamA") : FName("TeamB");

    for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
    {
        if (It->PlayerStartTag == WantedTag)
        {
            return *It;
        }
    }
    return Super::ChoosePlayerStart_Implementation(Player);
}

bool AMyGameMode::ReadyToEndMatch_Implementation()
{
    const AMyGameState* GS = GetGameState<AMyGameState>();
    return GS != nullptr && GS->TeamAScore >= ScoreLimit;
}

void AMyGameMode::HandleMatchHasStarted()
{
    Super::HandleMatchHasStarted();
    // Server-side match start work: unlock doors, start the clock.
}
```

<a id="amyplayercontrollerh"></a>
### [Code] AMyPlayerController.h

```cpp
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "MyPlayerController.generated.h"

#define UE_API MYGAME_API

class UInputMappingContext;

UCLASS(MinimalAPI)
class AMyPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    UFUNCTION(Server, Reliable, WithValidation)
    UE_API void ServerRequestRespawn();
    UE_API virtual void ServerRequestRespawn_Implementation();
    UE_API virtual bool ServerRequestRespawn_Validate();

    UFUNCTION(Client, Reliable)
    UE_API void ClientNotifyMatchStart(float ServerStartTime);
    UE_API virtual void ClientNotifyMatchStart_Implementation(float ServerStartTime);

protected:
    UE_API virtual void BeginPlay() override;
    UE_API virtual void SetupInputComponent() override;
    UE_API virtual void OnPossess(APawn* aPawn) override;
    UE_API virtual void OnUnPossess() override;

    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputMappingContext> DefaultMappingContext;
};

#undef UE_API
```

[Code] `ClientNotifyMatchStart_Implementation(float ServerStartTime)` 完成`Client` RPC； `ServerRequestRespawn_Implementation()`加上`ServerRequestRespawn_Validate()`完成`Server, WithValidation`RPC。 `_Implementation` 和 `_Validate` 都是 `.cpp` 中的普通成员函数 — 切勿使用 `UFUNCTION()` 重新标记它们。

<a id="amyhudh"></a>
### [Code] AMyHUD.h

```cpp
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "MyHUD.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyHUD : public AHUD
{
    GENERATED_BODY()

public:
    UE_API virtual void DrawHUD() override;
    UE_API virtual void NotifyHitBoxClick(FName BoxName) override;
    UE_API virtual void ShowDebugInfo(float& YL, float& YPos) override;
};

#undef UE_API
```

<a id="umygameinstanceh"></a>
### [Code] UMyGameInstance.h

```cpp
#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "MyGameInstance.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyGameInstance : public UGameInstance
{
    GENERATED_BODY()

public:
    UE_API virtual void Init() override;
    UE_API virtual void Shutdown() override;

protected:
    UE_API virtual void OnStart() override;
};

#undef UE_API
```

---

<a id="legacy-session-search-and-join"></a>
## 已有会话搜索和加入

```cpp
// Needs OnlineSubsystem.h, OnlineSessionSettings.h and Interfaces/OnlineSessionInterface.h.
// SessionSearch is a TSharedPtr<FOnlineSessionSearch> member; the handles are FDelegateHandle members.
void UMyGameInstance::FindSessions()
{
    IOnlineSubsystem* OSS = IOnlineSubsystem::Get();
    IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
    if (!Sessions.IsValid())
    {
        return;
    }

    SessionSearch = MakeShared<FOnlineSessionSearch>();
    SessionSearch->MaxSearchResults = 20;

    FindSessionsHandle = Sessions->AddOnFindSessionsCompleteDelegate_Handle(
        FOnFindSessionsCompleteDelegate::CreateUObject(this, &UMyGameInstance::HandleFindSessionsComplete));
    Sessions->FindSessions(0, SessionSearch.ToSharedRef());
}

void UMyGameInstance::HandleFindSessionsComplete(bool bWasSuccessful)
{
    IOnlineSubsystem* OSS = IOnlineSubsystem::Get();
    IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
    if (!Sessions.IsValid())
    {
        return;
    }

    Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsHandle);

    if (bWasSuccessful && SessionSearch.IsValid() && SessionSearch->SearchResults.Num() > 0)
    {
        JoinSessionHandle = Sessions->AddOnJoinSessionCompleteDelegate_Handle(
            FOnJoinSessionCompleteDelegate::CreateUObject(this, &UMyGameInstance::HandleJoinSessionComplete));
        Sessions->JoinSession(0, NAME_GameSession, SessionSearch->SearchResults[0]);
    }
}

void UMyGameInstance::HandleJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)
{
    IOnlineSubsystem* OSS = IOnlineSubsystem::Get();
    IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
    if (!Sessions.IsValid())
    {
        return;
    }

    Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionHandle);

    FString ConnectInfo;
    if (Result == EOnJoinSessionCompleteResult::Success &&
        Sessions->GetResolvedConnectString(SessionName, ConnectInfo))
    {
        if (APlayerController* PC = GetFirstLocalPlayerController())
        {
            PC->ClientTravel(ConnectInfo, TRAVEL_Absolute);
        }
    }
}
```

`EOnJoinSessionCompleteResult::Type` 值：`Success`、`SessionIsFull`、`SessionDoesNotExist`、`CouldNotRetrieveAddress`、`AlreadyInSession`、`UnknownError`。

---

<a id="key-properties-quick-reference"></a>
## 关键属性快速参考

<a id="agamemodebase-class-assignments"></a>
### AGameModeBase 课堂作业

```cpp
TSubclassOf<AGameSession>       GameSessionClass;
TSubclassOf<AGameStateBase>     GameStateClass;
TSubclassOf<APlayerController>  PlayerControllerClass;
TSubclassOf<APlayerState>       PlayerStateClass;
TSubclassOf<AHUD>               HUDClass;
TSubclassOf<APawn>              DefaultPawnClass;
TSubclassOf<ASpectatorPawn>     SpectatorClass;
TSubclassOf<APlayerController>  ReplaySpectatorPlayerControllerClass;
uint32                          bUseSeamlessTravel : 1;
uint32                          bStartPlayersAsSpectators : 1;
uint32                          bPauseable : 1;
```

[DataAsset] `AWorldSettings::DefaultGameMode`（`TSubclassOf<AGameModeBase>`）提供每张地图的覆盖； `AGameModeBase::GetGameSessionClass()` 是选择`AGameSession` 的虚拟。

<a id="agamestatebase-replicated-members"></a>
### AGameStateBase 复制成员

```cpp
TSubclassOf<AGameModeBase>       GameModeClass;                    // ReplicatedUsing = OnRep_GameModeClass
TSubclassOf<ASpectatorPawn>      SpectatorClass;                   // ReplicatedUsing = OnRep_SpectatorClass
TArray<TObjectPtr<APlayerState>> PlayerArray;                      // Transient, BlueprintReadOnly; NOT replicated, filled locally by AddPlayerState
bool                             bReplicatedHasBegunPlay;          // ReplicatedUsing = OnRep_ReplicatedHasBegunPlay
double                           ReplicatedWorldTimeSecondsDouble; // ReplicatedUsing = OnRep_ReplicatedWorldTimeSecondsDouble
```

`AGameState` 添加 `FName MatchState` (`ReplicatedUsing = OnRep_MatchState`)、`FName PreviousMatchState` 和 `int32 ElapsedTime` (`replicatedUsing = OnRep_ElapsedTime`)。

<a id="aplayercontroller-notable-members"></a>
### APlayerController 著名成员

```cpp
TObjectPtr<APawn>                AcknowledgedPawn;   // server-confirmed possession
TObjectPtr<AHUD>                 MyHUD;
TObjectPtr<APlayerCameraManager> PlayerCameraManager;
TObjectPtr<UPlayerInput>         PlayerInput;        // valid on local controllers only
TObjectPtr<UCheatManager>        CheatManager;
TSubclassOf<UCheatManager>       CheatClass;
uint32                           bShowMouseCursor : 1;
uint32                           bEnableClickEvents : 1;
uint32                           bEnableStreamingSource : 1;
uint16                           SeamlessTravelCount;
uint16                           LastCompletedSeamlessTravelCount;
```

`UCheatManager::AddCheatManagerExtension(UCheatManagerExtension* CheatObject)` 和 `RemoveCheatManagerExtension` 附加每个功能的作弊对象； `virtual void InitCheatManager()` 是设置挂钩。

<a id="acontroller-members-shared-by-player-and-ai-controllers"></a>
### BeginPlay家和AI控制器共享的AController成员

```cpp
TObjectPtr<APlayerState> PlayerState;     // replicatedUsing = OnRep_PlayerState
TObjectPtr<APawn>        Pawn;            // replicatedUsing = OnRep_Pawn
FRotator                 ControlRotation;
TWeakObjectPtr<AActor>   StartSpot;
```

虚拟：`virtual void OnPossess(APawn* InPawn)`、`virtual void OnUnPossess()`、`virtual void SetPawn(APawn* InPawn)`、`virtual void OnRep_Pawn()`、`virtual void OnRep_PlayerState()`、`virtual FRotator GetControlRotation() const`、`virtual void SetControlRotation(const FRotator& NewRotation)`、`virtual void InitPlayerState()`、 `virtual void CleanupPlayerState()`。 `Possess` 和`UnPossess` 是`virtual final`。

<a id="aplayerstate-members"></a>
### APlayerState会员

```cpp
uint8 bIsSpectator : 1;
uint8 bOnlySpectator : 1;
```

访问器：`FString GetPlayerName() const`、`virtual FString GetPlayerNameCustom() const`、`float GetScore() const`、`void SetScore(const float NewScore)`、`int32 GetPlayerId() const`、`APawn* GetPawn() const`、`class APlayerController* GetPlayerController() const`、`virtual class APlayerState* Duplicate()`、 `virtual void ClientInitialize(class AController* C)`。旅行挂钩：`virtual void CopyProperties(APlayerState* PlayerState)`、`virtual void OverrideWith(APlayerState* PlayerState)`、`virtual void SeamlessTravelTo(class APlayerState* NewPlayerState)`。

<a id="acharacter-notable-members"></a>
### ACharacter 著名成员

```cpp
uint8 bIsCrouched : 1;             // replicatedUsing = OnRep_IsCrouched
uint8 bProxyIsJumpForceApplied : 1;
uint8 ReplicatedMovementMode;      // GetReplicatedMovementMode() / SetReplicatedMovementMode(const uint8)
float JumpMaxHoldTime;             // Replicated
int32 JumpMaxCount;                // Replicated
int32 JumpCurrentCount;
```

组件吸气剂：`USkeletalMeshComponent* GetMesh() const`、`UCharacterMovementComponent* GetCharacterMovement() const`、`UCapsuleComponent* GetCapsuleComponent() const`、`class UArrowComponent* GetArrowComponent() const`（仅限编辑器的方向指示符，仅在`#if WITH_EDITORONLY_DATA`下声明）。

<a id="ahud-notable-members"></a>
### AHUD 著名成员

```cpp
TObjectPtr<APlayerController> PlayerOwner;
TObjectPtr<UCanvas>           Canvas;        // valid only inside DrawHUD
TObjectPtr<UCanvas>           DebugCanvas;
uint8                         bShowHUD : 1;
uint8                         bShowDebugInfo : 1;
uint8                         bShowDebugForReticleTarget : 1;
TSubclassOf<AActor>           ShowDebugTargetDesiredClass;
TObjectPtr<AActor>            ShowDebugTargetActor;
```

执行命令：`virtual void ShowHUD()`、`virtual void ShowDebug(FName DebugType = NAME_None)`。助手：`void ShowDebugToggleSubCategory(FName Category)`、`void ShowDebugForReticleTargetToggle(TSubclassOf<AActor> DesiredClass)`、`virtual void PostRender()`。

---

<a id="netmode-cheat-sheet"></a>
## NetMode 备忘单

```cpp
GetNetMode() == NM_Standalone       // single player, no network
GetNetMode() == NM_DedicatedServer  // server process, no local player
GetNetMode() == NM_ListenServer     // server plus a local player (host)
GetNetMode() == NM_Client           // remote client

HasAuthority()        // true on standalone, dedicated server and listen server
IsLocalController()   // APlayerController: belongs to this machine's player
IsLocallyControlled() // APawn: its controller is local
```

`NM_Client` 以下的每个模式都是某种服务器，因此 `GetNetMode() < NM_Client` 是“我是服务器”测试。

---

<a id="class-selection-decision-tree"></a>
## 类选择决策树

```
Game-wide rules, or control over who may join?
  --> AGameModeBase (AGameMode if you need the match state machine)

Global data every client must see (scores, match timer)?
  --> AGameStateBase (replicated everywhere)

Per-player data every client must see (kills, team, name)?
  --> APlayerState (always relevant, replicated everywhere)

Input, camera or UI for ONE player?
  --> APlayerController (server plus the owning client only)

A body that walks, jumps and crouches with built-in prediction?
  --> ACharacter (with UCharacterMovementComponent)

A vehicle, drone or other non-humanoid body?
  --> APawn (with a custom UPawnMovementComponent or manual physics)

Data that must survive level transitions?
  --> UGameInstance (one per process, never destroyed)
```

---

<a id="movement-modes"></a>
## 移动模式

`EMovementMode`（`MOVE_None`、`MOVE_Walking`、`MOVE_NavWalking`、`MOVE_Falling`、`MOVE_Swimming`、`MOVE_Flying`、`MOVE_Custom`）以及有关的所有内容`UCharacterMovementComponent` — 自定义模式、`PhysCustom`（首先调用 `Super::PhysCustom(DeltaTime, Iterations)`）、根运动、网络预测和 `FMovementBaseInterfaceData` — 属于 `ue-character-movement`。
