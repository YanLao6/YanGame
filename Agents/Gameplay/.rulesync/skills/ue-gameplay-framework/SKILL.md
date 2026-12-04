---
name: ue-gameplay-framework
description: >-
  [Code] 在编写或修复虚幻引擎游戏框架类时使用 -
  GameMode、GameState、PlayerController、PlayerState、Pawn、Character、HUD、GameInstance
  - 以及它们拥有的流程：玩家加入、Pawn生成、匹配状态、旅行和非GAS伤害。当用户提及
  'AGameModeBase'、'PostLogin'、'OnPostLogin'、'RestartPlayer'、'SpawnDefaultPawnFor'、'ChoosePlayerStart'、'match
  state'、'PossessedBy' 时也可使用， 'seamless
  travel'、'ServerTravel'、'DrawHUD'、'TakeDamage'、'ApplyRadialDamage' 或 'create
  session'。复制请参见ue-networking-replication；
  CharacterMovementComponent，参见ue-character-movement；对于相机，请参阅ue-gameplay-cameras；有关输入，请参阅ue-input-system。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-gameplay-framework"></a>
# UE 游戏框架

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

游戏框架是引擎为您生成的一组类 - `AGameModeBase`、`AGameStateBase`、`APlayerController`、`APlayerState`、`APawn`、`ACharacter`、`AHUD`、 `UGameInstance` — 加上将它们连接在一起的连接、生成、匹配状态、行进和伤害流程。所有这些都在`Engine`模块中提供（`Classes/GameFramework`、`Classes/Engine`、`Classes/Kismet`），因此Build.cs需要`"Core"`、`"CoreUObject"`、`"Engine"`。绑定输入时添加`"EnhancedInput"`，仅在触摸会话时添加`"OnlineSubsystem"` + `"OnlineSubsystemUtils"`（或`"OnlineServicesInterface"`）。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 哪个类保存哪个数据；服务器与客户端存在| [类职责图](#class-responsibility-map) |
| 加入流程、玩家启动、pawn 生成、比赛状态 | [GameMode](#gamemode-server-only) |
| 复制分数、计时器、连接玩家列表 | [GameState](#gamestate-everywhere) |
| 每个玩家输入，RPC桥接，控球，输入模式 | [PlayerController](#playercontroller) |
| 每个玩家复制的统计数据、球队、姓名| [PlayerState](#playerstate) |
| 可附身，`PossessedBy`，角色设定 | [Pawn 和 Character](#pawn-and-character) |
| 画布覆盖，点击框，`showdebug` | [平视显示器](#hud) |
| 没有游戏能力的健康和伤害| [不使用 GAS 的伤害处理](#damage-without-gas) |
| 经受住关卡负载、子系统、访问器的数据 | [GameInstance](#gameinstance) |
| 主持、查找和加入在线会议 | [会议](#sessions) |
| `ServerTravel`、`ClientTravel`，无缝出行 | [旅行](#travel) |

存在/权限矩阵、这些片段来自的完整类声明、生命周期顺序和继承属性表：[references/framework-class-map.md](references/framework-class-map.md)。

<a id="class-responsibility-map"></a>
## 类职责图

| 类 |继续生活 |拥有 |永远不要放在这里|
|---|---|---|---|
| `AGameModeBase` / `AGameMode` |仅限服务器和独立版； `nullptr` 客户 |规则、加入批准、生成选择、匹配状态 |客户必须阅读的任何内容 |
| `AGameStateBase` / `AGameState` |无处不在，复制|全局复制状态，`PlayerArray`，服务器时钟 |仅服务器决策 |
| `APlayerController` |服务器保存所有；每个客户只拥有自己的 |输入、RPC桥、拥有、输入模式、查看目标 |其他客户需要的数据 |
| `APlayerState` |无处不在 (`bAlwaysRelevant = true`) |每个玩家复制的统计数据、球队、姓名、ping |输入处理，UI 状态 |
| `APawn` / `ACharacter` |服务器加上所有客户端|身体：碰撞、网格、运动 |规则、计分 |
| `AHUD` |仅限本地玩家；永远不会在专用服务器上|画布覆盖、命中框、调试显示 |复制数据|
| `UGameInstance` |每个进程一个，可以承受每个级别的负载 |会话句柄、跨级状态、子系统 |每场比赛状态 |

`APlayerState` 在其构造函数中设置 `bReplicates = true` 和 `bAlwaysRelevant = true`，这就是记分板在任何距离都可以工作的原因。

<a id="gamemode-server-only"></a>
## [Code] GameMode（仅限服务器）

[Code] `AGameModeBase` 是最小基数。 `AGameMode` 添加了匹配状态机 — 当您需要 `MatchState::EnteringMap → WaitingToStart → InProgress → WaitingPostMatch → LeavingMap` 时使用它（失败时加上 `Aborted`）。

<a id="join-sequence-server-only"></a>
### [Code] 连接顺序（仅限服务器）

| 订单|要覆盖的签名 |笔记|
|---|---|---|
| [Code] 1 | `virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)` |在任何玩家加入之前；还有`virtual void InitGameState()`|
| [Code] 2 | `virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)` |将 `ErrorMessage` 设置为非空以拒绝。对于非阻塞凭证检查覆盖 `PreLoginAsync(..., const FOnPreLoginCompleteDelegate& OnComplete)` (`GameModeBase.h:303`)；它必须始终调用`OnComplete`（空字符串=接受），否则连接会挂起，并且它仍然必须运行`PreLogin`检查|
| [Code] 3 | `virtual APlayerController* Login(UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)` |生成 `APlayerController` 及其 `APlayerState` |
| [Code] 4 | `virtual void PostLogin(APlayerController* NewPlayer)` |服务器→客户端 RPC 安全的第一点 |
| [Code] 5 | `virtual void OnPostLogin(AController* NewPlayer)` |受保护；在 `PostLogin` 末尾运行，即 pawn 生成之前的最后一个钩子 |
| [Code] 6 | `virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)` | `BlueprintNativeEvent`；除非玩家必须旁观，否则会跟注`RestartPlayer` |
| [Code] 7 | `virtual void RestartPlayer(AController* NewPlayer)` | `FindPlayerStart` → `SpawnDefaultPawnFor` → `Possess` |
| [Code] — | `virtual void Logout(AController* Exiting)` |当带有 PlayerState 的控制器离开时触发 |

```cpp
// MyGameMode.cpp - include the header of every class named below
#include "MyGameMode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameMode)

AMyGameMode::AMyGameMode()
{
    DefaultPawnClass      = AMyCharacter::StaticClass();
    PlayerControllerClass = AMyPlayerController::StaticClass();
    GameStateClass        = AMyGameState::StaticClass();
    PlayerStateClass      = AMyPlayerState::StaticClass();
    HUDClass              = AMyHUD::StaticClass();
    bUseSeamlessTravel    = true;
}

bool AMyGameMode::ReadyToStartMatch_Implementation()
{
    return GetNumPlayers() >= MinPlayersToStart;
}
```

[Code] `ChoosePlayerStart`、`FindPlayerStart`、`SpawnDefaultPawnFor`、`PlayerCanRestart`、`MustSpectate`、`ReadyToStartMatch` 和 `ReadyToEndMatch` 是 `BlueprintNativeEvent` — 覆盖生成的`_Implementation`，绝不是裸名。逐字形式：`virtual AActor* ChoosePlayerStart_Implementation(AController* Player)`、`virtual AActor* FindPlayerStart_Implementation(AController* Player, const FString& IncomingName)`、`virtual APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)`。同一管道中的普通虚拟：`virtual void RestartPlayerAtPlayerStart(AController* NewPlayer, AActor* StartSpot)`、`virtual void RestartPlayerAtTransform(AController* NewPlayer, const FTransform& SpawnTransform)`、`virtual bool ShouldSpawnAtStartSpot(AController* Player)`。生成点是`APlayerStart`Actor，由他们的`FName PlayerStartTag`选择。

<a id="match-state-agamemode-only"></a>
### 匹配状态（仅限AGameMode）

公共：`FName GetMatchState() const`、`virtual bool IsMatchInProgress() const`、`virtual void StartMatch()`、`virtual void EndMatch()`、`virtual void AbortMatch()`、`virtual void RestartGame()`。
受保护的挂钩：`virtual void SetMatchState(FName NewState)`、`virtual void OnMatchStateSet()`、`virtual void HandleMatchIsWaitingToStart()`、`virtual void HandleMatchHasStarted()`、`virtual void HandleMatchHasEnded()`、`virtual void HandleLeavingMap()`、`virtual void HandleMatchAborted()`。

`SetMatchState` 是唯一获得批准的状态转移方式；它将新状态推送到`AGameState::MatchState`，并复制到客户端。不要直接写`MatchState`。

<a id="gamestate-everywhere"></a>
## [Code] GameState（到处）

客户看不到GameMode，所以他们需要的一切都在这里。

```cpp
// MyGameState.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "MyGameState.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyGameState : public AGameStateBase
{
    GENERATED_BODY()

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
    int32 TeamAScore = 0;

    UPROPERTY(ReplicatedUsing = OnRep_MatchTimeRemaining, BlueprintReadOnly, Category = "Match")
    float MatchTimeRemaining = 0.f;

protected:
    UFUNCTION()
    UE_API void OnRep_MatchTimeRemaining();
};

#undef UE_API
// MyGameState.cpp - also include Net/UnrealNetwork.h
#include "MyGameState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameState)

void AMyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyGameState, TeamAScore);
    DOREPLIFETIME(AMyGameState, MatchTimeRemaining);
}

void AMyGameState::OnRep_MatchTimeRemaining()
{
    // Client-side reaction: refresh the timer widget.
}
```

[Code] 每个`ReplicatedUsing = X`都需要一个匹配的`UFUNCTION() void X();`声明，每个`Replicated`/`ReplicatedUsing`属性需要在`GetLifetimeReplicatedProps`内有一个`DOREPLIFETIME`行。条件、`COND_*`、推送模型和RPC规则属于`ue-networking-replication`。

继承：`TArray<TObjectPtr<APlayerState>> PlayerArray`（本身不复制；每个`APlayerState`通过`AddPlayerState`将自身添加到每台机器上，这是有效的，因为PlayerStates始终相关）。继承和复制：`TSubclassOf<AGameModeBase> GameModeClass`（`ReplicatedUsing = OnRep_GameModeClass`）、`TSubclassOf<ASpectatorPawn> SpectatorClass`、`bReplicatedHasBegunPlay`、`ReplicatedWorldTimeSecondsDouble`。附件：`virtual double GetServerWorldTimeSeconds() const`、`virtual bool HasBegunPlay() const`、`virtual bool HasMatchStarted() const`、`virtual bool HasMatchEnded() const`、`virtual void AddPlayerState(APlayerState* PlayerState)`、`virtual void RemovePlayerState(APlayerState* PlayerState)`。 `AGameState` 添加`FName MatchState` (`ReplicatedUsing = OnRep_MatchState`) 和 `int32 ElapsedTime` (`replicatedUsing = OnRep_ElapsedTime`)。

<a id="playercontroller"></a>
## [Code] PlayerController

```cpp
// MyPlayerController.cpp
#include "MyPlayerController.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputMappingContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerController)

void AMyPlayerController::BeginPlay()
{
    Super::BeginPlay();

    if (IsLocalController())
    {
        if (UEnhancedInputLocalPlayerSubsystem* Subsystem =
                ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
        {
            Subsystem->AddMappingContext(DefaultMappingContext, 0);
        }
        SetInputMode(FInputModeGameOnly());
    }
}

void AMyPlayerController::ServerRequestRespawn_Implementation()
{
    // Runs on the server.
}

bool AMyPlayerController::ServerRequestRespawn_Validate()
{
    return true;
}
```

[Code] 上述声明（参考文献中的完整类体）：`virtual void BeginPlay() override;`、`virtual void SetupInputComponent() override;`、`virtual void OnPossess(APawn* aPawn) override;`、`virtual void OnUnPossess() override;`和`UFUNCTION(Server, Reliable, WithValidation) void ServerRequestRespawn();`。

[Code] `AController::Possess`和`AController::UnPossess`是`virtual final`；而是覆盖 `OnPossess` / `OnUnPossess`。 `APlayerController::SetupInputComponent()` 是在 `APlayerController` 本身上声明的受保护虚拟 - 将其用于比拥有更长久的输入（菜单、旁观者键、全局快捷键）。 Pawn-特定绑定位于`APawn::SetupPlayerInputComponent`；映射上下文、操作、修改器和触发器属于`ue-input-system`。

著名成员：`TObjectPtr<APawn> AcknowledgedPawn`（服务器确认拥有）、`TObjectPtr<AHUD> MyHUD`、`TObjectPtr<APlayerCameraManager> PlayerCameraManager`、`TObjectPtr<UPlayerInput> PlayerInput`（仅限本地）、`TSubclassOf<UCheatManager> CheatClass`、`uint32 bShowMouseCursor:1`、`uint32 bEnableClickEvents:1`、 `uint32 bEnableStreamingSource:1`（驱动此视口的世界分区加载），`uint16 SeamlessTravelCount`。输入模式`FInputModeGameOnly`、`FInputModeUIOnly` 和`FInputModeGameAndUI` 与`virtual void SetInputMode(const FInputModeDataBase& InData)` 一起应用。

| 摄影工作|业主|
|---|---|
| `PlayerCameraManager`、`SetViewTarget`、`SetViewTargetWithBlend`、相机修改器、相机抖动、游戏相机（5.8 中的实验）| `ue-gameplay-cameras` |

**监听-服务器双重角色：**主机的PlayerController同时拥有`ROLE_Authority`和本地播放器。用`IsLocalController()`以及`HasAuthority()`进行防护；为专用服务器编写的代码通常在侦听服务器主机上运行两次。

<a id="playerstate"></a>
## [Code] PlayerState

```cpp
// MyPlayerState.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "MyPlayerState.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyPlayerState : public APlayerState
{
    GENERATED_BODY()

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    UE_API virtual void CopyProperties(APlayerState* PlayerState) override;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Score")
    int32 Kills = 0;

    UPROPERTY(ReplicatedUsing = OnRep_TeamIndex, BlueprintReadOnly, Category = "Team")
    uint8 TeamIndex = 0;

protected:
    UFUNCTION()
    UE_API void OnRep_TeamIndex();
};

#undef UE_API
// MyPlayerState.cpp - also include Net/UnrealNetwork.h
#include "MyPlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerState)

void AMyPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyPlayerState, Kills);
    DOREPLIFETIME(AMyPlayerState, TeamIndex);
}

void AMyPlayerState::OnRep_TeamIndex()
{
    // Client-side reaction: recolour the team badge.
}

void AMyPlayerState::CopyProperties(APlayerState* PlayerState)
{
    Super::CopyProperties(PlayerState);

    if (AMyPlayerState* Target = Cast<AMyPlayerState>(PlayerState))
    {
        Target->Kills     = Kills;
        Target->TeamIndex = TeamIndex;
    }
}
```

[Code] 如果没有 `UFUNCTION()` OnRep 声明和 `DOREPLIFETIME` 条目，属性将无法编译、运行，并且永远不会静默复制。复制条件和推送模型：`ue-networking-replication`。

[Code] 无缝切换挂钩：`virtual void CopyProperties(APlayerState* PlayerState)`（受保护；以幸存的PlayerState为参数调用旧的PlayerState，并且在断开连接时保存不活动的PlayerState）、`virtual void OverrideWith(APlayerState* PlayerState)`、`virtual void SeamlessTravelTo(class APlayerState* NewPlayerState)`。内置：`FString GetPlayerName() const`、`float GetScore() const` / `void SetScore(const float NewScore)`、`int32 GetPlayerId() const`、`APawn* GetPawn() const`、`class APlayerController* GetPlayerController() const`、`virtual void ClientInitialize(class AController* C)`。

达到 `MyPawn->GetPlayerState()` 或 `MyController->PlayerState` 之一；通过 GameState 上的 `PlayerArray` 联系所有人：

```cpp
if (const AGameStateBase* GS = GetWorld()->GetGameState<AGameStateBase>())
{
    for (APlayerState* PS : GS->PlayerArray) { /* every connected player */ }
}
```

<a id="pawn-and-character"></a>
## [Code] Pawn 和 Character

`APawn`是最小可拥有的actor：没有网格，没有碰撞组件，没有运动组件。 `ACharacter` 添加了胶囊根、骨架网格物体和带有网络预测的 `UCharacterMovementComponent`。 `ADefaultPawn` 是引擎的飞行占位符（`GetCollisionComponent()`、`GetMeshComponent()`、`bAddDefaultMovementBindings`）； `ASpectatorPawn`源自它。

```cpp
// Pawn-side overrides
virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
virtual void PossessedBy(AController* NewController) override;
virtual void UnPossessed() override;
virtual void OnRep_Controller() override;
virtual void NotifyControllerChanged() override;
```

[Code] `PossessedBy` 仅在服务器上运行。 `OnRep_Controller` 是复制的 `Controller` 指针的客户端副本； `NotifyControllerChanged` 在服务器和拥有的客户端上触发（不是模拟代理，`Pawn.h:396`），这使得它成为所有者端逻辑（例如刷新输入映射上下文）的正确位置。

[Code] 在Character构造函数中，使用`GetCapsuleComponent()->SetCapsuleSize(42.f, 96.f)`调整胶囊大小，并使用`GetMesh()->SetRelativeLocation(...)`/`SetRelativeRotation(...)`放置网格；需要`#include "Components/CapsuleComponent.h"`和`#include "Components/SkeletalMeshComponent.h"`。

| 面积 |业主|
|---|---|
| `UCharacterMovementComponent`调整，`EMovementMode`，`PhysCustom`（调用`Super::PhysCustom(DeltaTime, Iterations)`**第一个**），根运动，预测，`FMovementBaseInterfaceData`，Mover（5.8中的实验）| `ue-character-movement` |

CharacterAPI您将直接到达：`virtual void Jump()`、`virtual void StopJumping()`、`bool CanJump() const`、`virtual void LaunchCharacter(FVector LaunchVelocity, bool bXYOverride, bool bZOverride)`、`virtual void Crouch(bool bClientSimulation = false)`、`virtual void UnCrouch(bool bClientSimulation = false)`、 `virtual void OnRep_IsCrouched()`。复制状态：`float JumpMaxHoldTime`、`int32 JumpMaxCount`、`uint8 bIsCrouched:1`。组件吸气剂：`GetCapsuleComponent()`、`GetMesh()`、`GetCharacterMovement()`和`GetArrowComponent()`（仅在`#if WITH_EDITORONLY_DATA`下声明；保护任何调用）。

<a id="hud"></a>
## [Code] 平视显示器

`AHUD` 是一个本地玩家的即时模式画布覆盖层，从 `AGameModeBase::HUDClass` 生成。它永远不会存在于专用服务器上。对于保留的UI（菜单、生命条、布局），请使用UMG — 请参阅`ue-ui-umg-slate`。

```cpp
// MyHUD.cpp — declares: virtual void DrawHUD() override; virtual void NotifyHitBoxClick(FName BoxName) override;
#include "MyHUD.h"
#include "Engine/Canvas.h"   // plus MyHUD.h and GameFramework/PlayerController.h

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyHUD)

static const FName MenuBoxName(TEXT("MenuButton"));

void AMyHUD::DrawHUD()
{
    Super::DrawHUD();

    if (Canvas == nullptr)
    {
        return;
    }

    const float CentreX = Canvas->SizeX * 0.5f;
    const float CentreY = Canvas->SizeY * 0.5f;

    DrawRect(FLinearColor::White, CentreX - 2.f, CentreY - 2.f, 4.f, 4.f);
    DrawText(TEXT("Menu"), FLinearColor::White, 40.f, 40.f);
    AddHitBox(FVector2D(40.f, 40.f), FVector2D(120.f, 24.f), MenuBoxName, true, 0);
}

void AMyHUD::NotifyHitBoxClick(FName BoxName)
{
    Super::NotifyHitBoxClick(BoxName);

    if (BoxName == MenuBoxName)
    {
        if (APlayerController* PC = GetOwningPlayerController())
        {
            PC->SetInputMode(FInputModeUIOnly());
        }
    }
}
```

[Code] `TObjectPtr<UCanvas> Canvas` 仅在 `DrawHUD` 内有效 — 从不缓存它。绘图助手：`DrawText`、`DrawLine`、`DrawRect`、`DrawTexture`、`DrawTextureSimple`。添加了`void AddHitBox(FVector2D Position, FVector2D Size, FName InName, bool bConsumesInput, int32 Priority = 0)`的命中框提高了原生`virtual void NotifyHitBoxClick(FName BoxName)`、`NotifyHitBoxRelease`、`NotifyHitBoxBeginCursorOver`和`NotifyHitBoxEndCursorOver`，以及`ReceiveHitBoxClick` / `ReceiveHitBoxRelease` / `ReceiveHitBoxBeginCursorOver` Blueprint 事件。所有者访问权限：`TObjectPtr<APlayerController> PlayerOwner`、`APlayerController* GetOwningPlayerController() const`、`APawn* GetOwningPawn() const`。

调试显示：`uint8 bShowHUD:1`门控所有绘图并由`ShowHUD`exec切换； `virtual void ShowDebug(FName DebugType = NAME_None)` 支持`showdebug` 控制台命令（引擎支持的值包括`AI`、`physics`、`net`、`camera`、`collision`）；[Code] 覆盖 `virtual void ShowDebugInfo(float& YL, float& YPos)` 添加您自己的行。

<a id="damage-without-gas"></a>
## [Code] 不使用 GAS 的伤害处理

引擎损坏是一个虚拟加四个`UGameplayStatics`入口点。当您没有GAS时使用它；属性、执行计算和提示属于`ue-gameplay-abilities`。

```cpp
// Dealing damage - server authority only. Needs Kismet/GameplayStatics.h.
// Target, Hit, ShotDirection, InstigatorController and IgnoreActors are locals of the caller.
UGameplayStatics::ApplyDamage(Target, 25.f, InstigatorController, this, UMyDamageType::StaticClass());
UGameplayStatics::ApplyPointDamage(Target, 40.f, ShotDirection, Hit,
    InstigatorController, this, UMyDamageType::StaticClass());
UGameplayStatics::ApplyRadialDamage(this, 100.f, Hit.ImpactPoint, 500.f,
    UMyDamageType::StaticClass(), IgnoreActors, this, InstigatorController, false, ECC_Visibility);
UGameplayStatics::ApplyRadialDamageWithFalloff(this, 100.f, 10.f, Hit.ImpactPoint, 200.f, 600.f, 1.f,
    UMyDamageType::StaticClass(), IgnoreActors, this, InstigatorController, ECC_Visibility);
```

```cpp
// Receiving damage. AMyCharacter declares UPROPERTY(Replicated) float Health = 100.f; and FName LastHitBone;
// Declaration:
// virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, class AController* EventInstigator, AActor* DamageCauser) override;
#include "Engine/DamageEvents.h"

float AMyCharacter::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
    const float Applied = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);

    if (!HasAuthority() || Applied <= 0.f)
    {
        return 0.f;
    }

    if (DamageEvent.IsOfType(FPointDamageEvent::ClassID))
    {
        const FPointDamageEvent& Point = static_cast<const FPointDamageEvent&>(DamageEvent);
        LastHitBone = Point.HitInfo.BoneName;
    }

    Health = FMath::Max(0.f, Health - Applied);
    return Applied;
}
```

`FDamageEvent`承载`TSubclassOf<UDamageType> DamageTypeClass`并通过`virtual bool IsOfType(int32 InID) const`调度。 `FPointDamageEvent`添加`float Damage`、`FVector_NetQuantizeNormal ShotDirection`和`FHitResult HitInfo`； `FRadialDamageEvent` 添加`FRadialDamageParams Params`、`FVector Origin` 和 `TArray<FHitResult> ComponentHits`。 `UDamageType` 是用作类的 `UObject`，每次命中都不会实例化 — 将其子类化以携带 `float DamageImpulse`、`float DestructibleImpulse`、`float DamageFalloff`、`uint32 bCausedByWorld:1`、`uint32 bScaleMomentumByMass:1`。

[Code] 覆盖`TakeDamage`的动态多播替代方案，全部在`AActor`上：

| 代表|处理程序签名 |
|---|---|
| `OnTakeAnyDamage` | `(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser)` |
| `OnTakePointDamage` | `(AActor* DamagedActor, float Damage, AController* InstigatedBy, FVector HitLocation, UPrimitiveComponent* FHitComponent, FName BoneName, FVector ShotFromDirection, const UDamageType* DamageType, AActor* DamageCauser)` |
| `OnTakeRadialDamage` | `(AActor* DamagedActor, float Damage, const UDamageType* DamageType, FVector Origin, const FHitResult& HitInfo, AController* InstigatedBy, AActor* DamageCauser)` |

[Code] 与`OnTakeAnyDamage.AddDynamic(this, &AMyCharacter::HandleAnyDamage);`绑定并标记处理程序`UFUNCTION()`。 `void SetCanBeDamaged(bool bInCanBeDamaged)` / `bool CanBeDamaged() const` 造成栅极损坏。低于 `AWorldSettings::KillZ` 用 `AWorldSettings::KillZDamageType` 调用 `virtual void FellOutOfWorld(const class UDamageType& dmgType)`。

<a id="gameinstance"></a>
## [Code] GameInstance

每个进程一个；能够承受各个级别的负载，包括无缝切换。[Code] 覆盖`virtual void Init()`（启动时一次；`Super::Init()`最后初始化游戏实例子系统，因此仅在调用后使用它们）、受保护的`virtual void OnStart()`（实例准备好后）和`virtual void Shutdown()`（退出时）。 `UGameInstance::GetWorld()` 是 `final` — 不要覆盖它。游戏实例子系统（`UGameInstanceSubsystem`）是跨关服务的正确归宿；完整的子系统表位于`ue-cpp-foundations`。

| 需要|致电 |
|---|---|
| Actor的游戏实例 | `AActor::GetGameInstance<UMyGameInstance>()` 或 `UWorld::GetGameInstance<UMyGameInstance>()` |
| 来自任何具有世界的 UObject 的游戏实例 | `UGameplayStatics::GetGameInstance(const UObject* WorldContextObject)` |
| 游戏实例子系统 | `UGameInstance::GetSubsystem<UMyGameInstanceSubsystem>()` |
| 第一个本地玩家控制器 | `UWorld::GetFirstPlayerController()` 或 `UGameInstance::GetFirstLocalPlayerController(const UWorld* World = nullptr)` |
| 特定的玩家控制器 | `UGameplayStatics::GetPlayerController(const UObject* WorldContextObject, int32 PlayerIndex)` |
| 游戏模式（仅限服务器）| `UWorld::GetAuthGameMode<AMyGameMode>()` 或 `UGameplayStatics::GetGameMode(const UObject* WorldContextObject)` |
| 游戏状态 | `UWorld::GetGameState<AMyGameState>()` 或 `UGameplayStatics::GetGameState(const UObject* WorldContextObject)` |

<a id="sessions"></a>
## 会话

5.8 中提供了两个堆栈。旧版`OnlineSubsystem`（模块`"OnlineSubsystem"`、`"OnlineSubsystemUtils"`；后端Null、Steam、EOS）是大多数现有项目使用的。 Online Services v2（`Plugins/Online/OnlineServices`，模块`"OnlineServicesInterface"`）是新代码的现代路径，`OnlineServicesOSSAdapter`桥接了两者。会话代码属于 `UGameInstance` 或游戏实例子系统，因为它必须比关卡寿命更长。

```cpp
// Legacy OnlineSubsystem - host. Needs OnlineSubsystem.h, OnlineSessionSettings.h and
// Interfaces/OnlineSessionInterface.h; CreateSessionHandle is an FDelegateHandle member.
IOnlineSubsystem* OSS = IOnlineSubsystem::Get();
IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
if (Sessions.IsValid())
{
    FOnlineSessionSettings Settings;
    Settings.NumPublicConnections = 4;
    Settings.bShouldAdvertise = true;
    Settings.bIsLANMatch = false;
    Settings.bUsesPresence = true;

    CreateSessionHandle = Sessions->AddOnCreateSessionCompleteDelegate_Handle(
        FOnCreateSessionCompleteDelegate::CreateUObject(this, &UMyGameInstance::HandleCreateSessionComplete));
    Sessions->CreateSession(0, NAME_GameSession, Settings);
}
```

使用`FOnlineSessionSearch`和`Sessions->FindSessions(0, SessionSearch.ToSharedRef())`进行搜索；加入`Sessions->JoinSession(0, NAME_GameSession, SessionSearch->SearchResults[Index])`；然后用`Sessions->GetResolvedConnectString(NAME_GameSession, ConnectInfo)`解析地址并调用`PlayerController->ClientTravel(ConnectInfo, TRAVEL_Absolute)`。处理程序为 `void HandleCreateSessionComplete(FName SessionName, bool bWasSuccessful)`、`void HandleFindSessionsComplete(bool bWasSuccessful)` 和 `void HandleJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)`。释放每个存储的`FDelegateHandle`与匹配的`Clear...Delegate_Handle`。完整搜索/加入代码：[references/framework-class-map.md](references/framework-class-map.md)。

```cpp
// Online Services (v2). Needs Online/OnlineServices.h and Online/Sessions.h.
using namespace UE::Online;
TSharedPtr<IOnlineServices> Services = GetServices(EOnlineServices::Default);
ISessionsPtr SessionsV2 = Services.IsValid() ? Services->GetSessionsInterface() : nullptr;
```

v2 调用 return `TOnlineAsyncOpHandle` / `TOnlineResult` 而不是委托句柄； `ISessions` 旁边的兄弟接口是 `IAuth`、`ILobbies`、`IAchievements`、`IPresence` 和 `ILeaderboards`。

<a id="travel"></a>
## 关卡切换

| 图案|致电 |客户| GameMode / GameState |
|---|---|---|---|
| 服务器旅行，非无缝| `UWorld::ServerTravel(const FString& InURL, bool bAbsolute = false, bool bShouldSkipGameNotify = false)` |断开连接并重新连接 |重新创建 |
| 服务器旅行，无缝 |与 `AGameModeBase::bUseSeamlessTravel = true` 进行相同的调用 |保持联系 |重新创建 |
| 将一个客户端移动到另一台服务器 | `APlayerController::ClientTravel(const FString& URL, ETravelType TravelType, bool bSeamless = false, FGuid MapPackageGuid = FGuid())` |仅限该客户 |不适用 |
| 本地加载地图 | `UGameplayStatics::OpenLevel(const UObject* WorldContextObject, FName LevelName, bool bAbsolute = true, FString Options = FString(TEXT("")))` |不适用 |重新创建 |

从GameMode开始，监听服务器映射更改为`GetWorld()->ServerTravel(TEXT("/Game/Maps/NewMap?listen"))`。

无缝切换分两条腿运行（当前地图 → 过渡地图 → 目的地），并且两条腿都调用 `virtual void GetSeamlessTravelActorList(bool bToTransition, TArray<AActor*>& ActorList)`。 `UGameInstance`、`APlayerController`和`APlayerState`被结转； `AGameModeBase`、`AGameStateBase`、pawn 和关卡 actor 不是。 [Code] `AGameModeBase::ProcessServerTravel(const FString& URL, bool bAbsolute = false)` 是自定义 URL 处理的覆盖点。关卡流、世界分区和数据层属于`ue-world-level-streaming`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| [Code] `DispatchPostLogin(NewPlayer)` |覆盖`OnPostLogin(AController* NewPlayer)`；它在 `PostLogin` 末尾运行 | `UE_DEPRECATED(5.6)` 于 `GameFramework/GameModeBase.h:329` |
| [Code] `virtual void Possess(APawn*) override` / `virtual void UnPossess() override` | `OnPossess(APawn* aPawn)` / `OnUnPossess()` | `virtual final` 于 `GameFramework/Controller.h:284,288` |
| `Pawn->IsControlled()` | `IsPawnControlled()` 或 `IsPlayerControlled()` | `UE_DEPRECATED(4.24)` 于 `GameFramework/Pawn.h:254` |
| `Pawn->GetMovementBase()` | `GetMovementBaseObject()` 或 `GetMovementBaseInterfaceData()` | `UE_DEPRECATED(5.8)` 于 `GameFramework/Pawn.h:59`、`GameFramework/Character.h:797` |
| `Character->SetBase(UPrimitiveComponent*, BoneName, bNotifyActor)` | `SetBase(FMovementBaseInterfaceData*, const FName, bool)` | `UE_DEPRECATED(5.8)` 于 `GameFramework/Character.h:515` |
| `Pawn->RemoteViewPitch` | `GetRemoteViewPitch()` / `RemoteViewPitch16` | `UE_DEPRECATED(5.6)` 于 `GameFramework/Pawn.h:134` |
| `Actor->NetUpdateFrequency = 10.f` | `SetNetUpdateFrequency(10.f)` / `GetNetUpdateFrequency()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h:903` |
| `Actor->MinNetUpdateFrequency` / `Actor->NetCullDistanceSquared` 直接访问 | `Set/GetMinNetUpdateFrequency()`、`Set/GetNetCullDistanceSquared()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h:898,908` |
| `PlayerController::InputKey(...)` 旧过载 |超载`FInputKeyEventArgs` | `UE_DEPRECATED(5.6)` 于 `GameFramework/PlayerController.h:1785` |
| `PlayerController::InputTouch(...)` 旧过载 |超载`FTouchId` | `UE_DEPRECATED(5.8)` 于 `GameFramework/PlayerController.h:1794` |
| `PlayerController::ProcessTouchHitResult(FInputDeviceId, uint32, ...)` |超载`FTouchId` | `UE_DEPRECATED(5.8)` 于 `GameFramework/PlayerController.h:2005` |
| `SetDeprecatedInputYawScale()` 和俯仰/横滚对 |增强输入`UInputModifierScalar` | `UE_DEPRECATED(5.0)` 于 `GameFramework/PlayerController.h:511` |
| `UCheatManager::DebugCameraControllerRef` | `FDebugCameraManager` | `UE_DEPRECATED(5.8)` 于 `GameFramework/CheatManager.h:107` |

<a id="common-mistakes"></a>
## 常见错误

**GameMode 在客户端取消引用：** `GetAuthGameMode()` 在除服务器之外的所有位置返回 `nullptr`，因此 `GetWorld()->GetAuthGameMode<AMyGameMode>()->EndMatch()` 在那里崩溃。改为写`if (AMyGameMode* GM = GetWorld()->GetAuthGameMode<AMyGameMode>()) { GM->EndMatch(); }`。

[Code] **`ReplicatedUsing` 没有 OnRep 声明：** UHT 构建失败。每个 `ReplicatedUsing = OnRep_X` 都需要 `UFUNCTION() void OnRep_X();` 在同一个类体中。

[Code] **没有 `DOREPLIFETIME` 的复制属性：** 它会编译、运行，并且从不静默复制。首先为每个属性添加 `GetLifetimeReplicatedProps` 和 `Super::`，然后添加 `DOREPLIFETIME`。

[Code] **覆盖 `Possess` / `UnPossess`：** 两者都是 `virtual final` 在 `AController` 上。覆盖 `OnPossess(APawn* aPawn)` 和 `OnUnPossess()`。

[Code] **通过其裸名称覆盖 `BlueprintNativeEvent`：** `ChoosePlayerStart`、`FindPlayerStart`、`SpawnDefaultPawnFor`、`HandleStartingNewPlayer`、`ReadyToStartMatch`、`ReadyToEndMatch`、`PlayerCanRestart` 和`MustSpectate` 都需要 `_Implementation` 后缀，并且当您链接时，匹配的 `Super::` 调用也携带该后缀。

**HUD、摄像头或音频在专用服务器上工作：**这些对象在那里不存在。使用 `if (GetNetMode() != NM_DedicatedServer)` 保护演示代码。

[Code] **数据的错误类别：**每个客户都能看到的分数属于`APlayerState`，而不是`APlayerController`；客户端读取的匹配计时器属于复制的`AGameStateBase`属性，而不是`AGameModeBase`；超出级别的数据属于`UGameInstance`，而不是`AGameStateBase`； pawn 输入绑定属于 `APawn::SetupPlayerInputComponent`，而不是 Character 构造函数。

**`GetPawn()`在服务器确认占有之前：**当你需要服务器已确认的Pawn时使用`AcknowledgedPawn`。

**具有多个玩家的 PIE：** 每个玩家都有自己的 PlayerController 但他们共享一个 GameMode 实例。在信任任何多人游戏路径之前，将 PIE“玩家数量”设置为 2 或更多。

<a id="related-skills"></a>
## 相关技能

- `ue-gameplay-abilities` — GAS 属性、游戏效果和技能驱动伤害，替代
- `ue-networking-replication` — `DOREPLIFETIME` 条件、`COND_*`、RPC 规则、推送模型、Iris（5.8 中的测试版）
- `ue-character-movement` — `UCharacterMovementComponent`，移动模式，`PhysCustom`，预测，Mover
- `ue-gameplay-cameras` — `APlayerCameraManager`，查看目标和混合、相机修改器、游戏玩法
- `ue-input-system` — 增强的输入映射上下文、输入操作、修饰符和触发器
- `ue-actor-component-architecture` — actor 生命周期、组件、附件、刻度组
- `ue-cpp-foundations` — `UCLASS`/`UPROPERTY`/`UFUNCTION` 说明符，`TObjectPtr`，子系统表
- `ue-ui-umg-slate` — UMG 小部件并保留 UI，画布 HUD 绘图的常用替代方案
- `ue-serialization-savegames` — `USaveGame`，插槽，坚持什么`UGameInstance`
- `ue-world-level-streaming` — 关卡流、世界分区、数据层、流源
- `ue-ai-navigation` — AI 控制器、行为树、感知、EQS 和导航网格查询
- `ue-audio-system` — UAudioComponent、MetaSounds、子混合、衰减和并发
- 还相关：`ue-blueprint-cpp-interop`、`ue-game-features`、`ue-mover`、`ue-physics-collision`、`ue-state-trees`、`ue-testing-debugging`
