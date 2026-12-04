<a id="rpc-decision-guide"></a>
# RPC 决策指南

在UE 5.8 中选择RPC 类型（`Server`、`Client`、`NetMulticast`）和可靠性（`Reliable`、`Unreliable`）。引擎示例逐字引用自`Engine/Source/Runtime/Engine/Classes/GameFramework/PlayerController.h`，并附有行号。

---

<a id="quick-reference"></a>
## 快速参考

| 说明符 |呼吁 |执行于 |典型用途|
|---|---|---|---|
| `Server` |拥有客户|服务器（权限）|玩家意图：开火、购买、激活 |
| `Client` |服务器|仅拥有客户|私人反馈，UI，连接范围设置 |
| `NetMulticast` |服务器|服务器 + 与Actor相关的每个客户端 |共享一次性化妆品|

`Reliable` 和 `Unreliable` 仅与上述三者之一 (`UObject/ObjectMacros.h`) 一起有效。 `WithValidation` 需要`_Validate` 主体； UHT 在任何 RPC 上接受它（引擎甚至在 `Client` RPC、`Controller.h:198` 上使用它），但它只在 `Server` RPC 上获得保留。

---

<a id="decision-flow"></a>
## 决策流程

```
Is this a request from a player to change authoritative state?
  yes -> Server RPC
  no  -> continue

Does exactly one player's machine need to react?
  yes -> Client RPC
  no  -> continue

Must every machine react at the same moment, with no recovery for late joiners?
  yes -> NetMulticast RPC
  no  -> use a replicated property instead
```

---

<a id="server-rpc"></a>
## [Code] 服务器RPC

```cpp
// MyWeapon.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/NetSerialization.h"
#include "MyWeapon.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyWeapon : public AActor
{
    GENERATED_BODY()

public:
    UFUNCTION(Server, Reliable, WithValidation)
    UE_API void ServerFireWeapon(FVector_NetQuantize MuzzleLocation, FVector_NetQuantizeNormal Direction);
    UE_API virtual void ServerFireWeapon_Implementation(FVector_NetQuantize MuzzleLocation, FVector_NetQuantizeNormal Direction);
    UE_API virtual bool ServerFireWeapon_Validate(FVector_NetQuantize MuzzleLocation, FVector_NetQuantizeNormal Direction);

    UFUNCTION(NetMulticast, Unreliable)
    UE_API void MulticastSpawnTracer(FVector_NetQuantize Start, FVector_NetQuantize End);
    UE_API virtual void MulticastSpawnTracer_Implementation(FVector_NetQuantize Start, FVector_NetQuantize End);

protected:
    UPROPERTY(EditDefaultsOnly, Category = "Weapon")
    float WeaponDamage = 20.f;

    UPROPERTY(EditDefaultsOnly, Category = "Weapon")
    float MaxRange = 10000.f;
};

#undef UE_API
```

```cpp
// MyWeapon.cpp
#include "MyWeapon.h"
#include "MyCharacter.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyWeapon)

void AMyWeapon::ServerFireWeapon_Implementation(FVector_NetQuantize MuzzleLocation, FVector_NetQuantizeNormal Direction)
{
    FHitResult Hit;
    FCollisionQueryParams Params;
    Params.AddIgnoredActor(this);
    Params.AddIgnoredActor(GetOwner());

    const FVector End = MuzzleLocation + Direction * MaxRange;
    if (GetWorld()->LineTraceSingleByChannel(Hit, MuzzleLocation, End, ECC_Pawn, Params))
    {
        if (AMyCharacter* Victim = Cast<AMyCharacter>(Hit.GetActor()))
        {
            Victim->ApplyDamageOnServer(WeaponDamage);
        }
    }

    MulticastSpawnTracer(MuzzleLocation, Hit.bBlockingHit ? FVector_NetQuantize(Hit.ImpactPoint) : FVector_NetQuantize(End));
}

bool AMyWeapon::ServerFireWeapon_Validate(FVector_NetQuantize MuzzleLocation, FVector_NetQuantizeNormal Direction)
{
    if (Direction.IsNearlyZero())
    {
        return false;
    }
    return FVector::Dist(MuzzleLocation, GetActorLocation()) <= 500.f;
}

void AMyWeapon::MulticastSpawnTracer_Implementation(FVector_NetQuantize Start, FVector_NetQuantize End)
{
    // Cosmetic tracer; every declared RPC needs its _Implementation or the module fails to link.
}
```

[Code] `AMyCharacter` 声明服务器端入口点 `void ApplyDamageOnServer(float Damage);` — 请参阅[复制模式，模式 1](replication-patterns.md)。

[Code] 从 `_Validate` 返回 `false` 会关闭调用客户端的连接，因此仅验证合法客户端永远不会违反的内容。拒绝不可能的价值观；不要将`_Validate`用于冷却时间等游戏规则——将它们放在`_Implementation`中。

<a id="verbatim-engine-examples"></a>
### 逐字引擎示例

```cpp
// PlayerController.h:1472-1473 — possession handshake must not be lost
UFUNCTION(reliable, server, WithValidation)
ENGINE_API void ServerAcknowledgePossession(class APawn* P);

// PlayerController.h:1495-1496 — respawn request
UFUNCTION(reliable, server, WithValidation)
ENGINE_API void ServerRestartPlayer();

// PlayerController.h:1499-1500 — spectator position, sent constantly, safe to drop
UFUNCTION(unreliable, server, WithValidation)
ENGINE_API void ServerSetSpectatorLocation(FVector NewLoc, FRotator NewRot);

// PlayerController.h:1522-1523 — camera update, superseded every tick
UFUNCTION(unreliable, server, WithValidation)
ENGINE_API void ServerUpdateCamera(FVector_NetQuantize CamLoc, int32 CamPitchAndYaw);
```

注意这个模式：握手和一次性状态转换是`reliable`；下一个报价重新发送的任何内容都是`unreliable`。

| 场景 |可靠性|
|---|---|
| 购买、能力激活、重生 |可靠|
| 占有确认、水平负载通知 |可靠|
| 设置或名称更改|可靠|
| 摄像机/观众位置|不可靠 |
| 每刻输入继电器 |不可靠 |

---

<a id="client-rpc"></a>
## [Code] 客户端RPC

`Client` RPC 很少需要`WithValidation`——服务器已经是权威的（一些引擎使用它，例如`ClientSetLocation`、`Controller.h:198-199`）。

```cpp
// MyPlayerController.h
UFUNCTION(Client, Reliable)
void ClientShowMatchResult(bool bWon, int32 FinalScore);
```

```cpp
// MyPlayerController.cpp
#include "MyPlayerController.h"
#include "MyHUD.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerController)

void AMyPlayerController::ClientShowMatchResult_Implementation(bool bWon, int32 FinalScore)
{
    // Owning client only — local UI is safe to touch here.
    // Not "MyHUD": that name shadows APlayerController::MyHUD (C4458, an error in UE builds).
    if (AMyHUD* MatchHUD = Cast<AMyHUD>(GetHUD()))
    {
        MatchHUD->DisplayMatchResult(bWon, FinalScore);
    }
}
```

[Code] `AMyHUD` 在其头文件中声明 `void DisplayMatchResult(bool bWon, int32 FinalScore);`； `AHUD` 仅存在于客户端上，因此该路径永远不会在专用服务器上运行。

<a id="verbatim-engine-examples"></a>
### 逐字引擎示例

```cpp
// PlayerController.h:944-945 — mute notification
UFUNCTION(Reliable, Client)
ENGINE_API virtual void ClientMutePlayer(FUniqueNetIdRepl PlayerId);

// PlayerController.h:1468-1469 — localized message to one player
UFUNCTION(Reliable, Client)
ENGINE_API void ClientReceiveLocalizedMessage(TSubclassOf<ULocalMessage> Message, int32 Switch = 0, class APlayerState* RelatedPlayerState_1 = nullptr, class APlayerState* RelatedPlayerState_2 = nullptr, class UObject* OptionalObject = nullptr);

// PlayerController.h:453-454 — spectator state change
UFUNCTION(client, reliable, Category=PlayerController)
ENGINE_API void ClientSetSpectatorWaiting(bool bWaiting);

// PlayerController.h:2334-2335 — network physics timestamp setup
UFUNCTION(Client, Reliable)
ENGINE_API void ClientSetupNetworkPhysicsTimestamp(FAsyncPhysicsTimestamp Timestamp);

// PlayerController.h:2338-2339 — continuously corrected, safe to drop
UFUNCTION(Client, Unreliable)
ENGINE_API void ClientAckTimeDilation(float TimeDilation, int32 ServerStep);
```

| 场景 |可靠性|
|---|---|
| 比赛结果、杀戮、踢球通知 |可靠|
| 查看目标变化、观众状态 |可靠|
| 连接或物理设置握手|可靠|
| 时间膨胀/时钟校正|不可靠 |
| 每帧位置反馈 |不可靠 |

---

<a id="netmulticast-rpc"></a>
## [Code] NetMulticast RPC

```cpp
// MyExplosive.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/NetSerialization.h"
#include "MyExplosive.generated.h"

#define UE_API MYGAME_API

class UNiagaraSystem;
class USoundBase;

UCLASS(MinimalAPI)
class AMyExplosive : public AActor
{
    GENERATED_BODY()

public:
    UFUNCTION(NetMulticast, Unreliable)
    UE_API void MulticastPlayExplosion(FVector_NetQuantize Location);
    UE_API virtual void MulticastPlayExplosion_Implementation(FVector_NetQuantize Location);

protected:
    UPROPERTY(EditDefaultsOnly, Category = "FX")
    TObjectPtr<UNiagaraSystem> ExplosionSystem;

    UPROPERTY(EditDefaultsOnly, Category = "FX")
    TObjectPtr<USoundBase> ExplosionSound;
};

#undef UE_API
```

```cpp
// MyExplosive.cpp
#include "MyExplosive.h"
#include "NiagaraFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyExplosive)

void AMyExplosive::MulticastPlayExplosion_Implementation(FVector_NetQuantize Location)
{
    // Runs on the server too; skip cosmetics there.
    if (GetNetMode() != NM_DedicatedServer)
    {
        UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), ExplosionSystem, Location);
        UGameplayStatics::PlaySoundAtLocation(GetWorld(), ExplosionSound, Location);
    }
}
```

[Code] 使用`GetNetMode() != NM_DedicatedServer`而不是`!HasAuthority()`进行防护：监听服务器主机是权限，仍需查看效果。

多播仅到达与该Actor当前相关的客户端——地图远端的爆炸会被默默地跳过。 Build.cs 需要 `"Niagara"` 来替代 `UNiagaraFunctionLibrary`。

| 数据|机制|
|---|---|
| 玩一次，损失可以接受 | `NetMulticast, Unreliable` |
| 玩一次，不容错过 | `NetMulticast, Reliable` |
| 对于迟到的加入者必须正确 | `UPROPERTY(Replicated)` |
| 每个客户都有不同| `Client`RPC|

---

<a id="reliable-vs-unreliable"></a>
## 可靠与不可靠

当调用具有永久状态后果时，当接收者必须确认它才能继续时，当稍后的更新没有携带相同的信息时，或者当删除它导致可见的不同步时，请使用**可靠**。

当下一次更新取代本次更新时、当有效负载纯粹是装饰性的或当每秒发生多次调用时，请使用 **不可靠**。

可靠的串会被订购并保存直至得到确认。淹没它们——一个可靠的RPC，称为每一帧——会延迟丢失数据包后面排队的所有内容，一旦通道有超过`RELIABLE_BUFFER`（512，`NetConnection.h:82`）个未确认的可靠数据包，连接就会因“传出可靠缓冲区溢出”（`DataChannel.cpp:1440-1445`）而关闭。保持每刻流量不可靠。

---

<a id="ownership-routing"></a>
## 所有权路由

当所有权链未达到`UNetConnection`时，RPC将被丢弃；唯一的标志是`LogNet`警告。

<a id="server-rpc"></a>
### 服务器RPC

```
Client calls MyWeapon->ServerFireWeapon(...)
  MyWeapon->GetOwner()            -> AMyCharacter
  AMyCharacter->GetOwner()        -> AMyPlayerController
  AMyPlayerController->NetConnection == the calling client's connection
  -> routed
```

如果 `GetOwner()` 是 `nullptr`，或者解析为不同玩家的控制器，则呼叫将在仅具有 `LogNet: Warning: UNetDriver::ProcessRemoteFunction: No owning connection for actor …` (`NetDriver.cpp:8274`) 的客户端上挂断。通过在生成后在服务器上调用 `SetOwner(OwningPlayerController)` 并在 pawn 易手时保持 `AActor::SetOwner` 同步来修复此问题。

<a id="client-rpc"></a>
### 客户端RPC

[Code] Actor必须解析为一个玩家的连接，这就是为什么大多数 `Client` RPC 都在 `APlayerController` 上声明：

```cpp
// Server-side
if (AMyPlayerController* PC = Cast<AMyPlayerController>(TargetController))
{
    PC->ClientShowMatchResult(true, FinalScore);
}
```

`AActor::GetNetConnection()`走业主链； `APlayerController` 覆盖它以返回其自己的`NetConnection`（`PlayerController.h:478`、`PlayerController.h:1891`）。

---

<a id="common-rpc-mistakes"></a>
## 常见RPC错误

<a id="calling-a-server-rpc-on-the-server"></a>
### 在服务器上调用服务器RPC

它在本地执行，无需路由。无害但具有误导性；而是调用普通助手并保留 RPC 作为客户端路径。

<a id="calling-a-client-or-netmulticast-rpc-on-a-client"></a>
### 调用客户端或客户端上的NetMulticast RPC

它永远不会被发送 - 它只是在该客户端本地运行（`Actor.cpp:5569-5573`，`5587-5592`），因此其他机器永远不会看到它。使用`Server`RPC联系权限，并让权限发出`Client`/`NetMulticast`调用。

<a id="using-netmulticast-for-state"></a>
### [Code] 使用 NetMulticast 表示状态

```cpp
// Wrong: a player joining after this never learns the door is open
MulticastSetDoorOpen(true);

// Right: replicated state is correct for late joiners
bDoorOpen = true;                                    // server only
MARK_PROPERTY_DIRTY_FROM_NAME(AMyDoor, bDoorOpen, this); // only if bIsPushBased was set
```

[Code] 仅当属性通过 `FDoRepLifetimeParams::bIsPushBased` 声明为基于推送时，才需要 `MARK_PROPERTY_DIRTY_FROM_NAME` 行。它与 Iris 无关，可与经典网络驱动程序配合使用。

<a id="server-rpc-without-validation-that-mutates-state"></a>
### [Code] 服务器RPC未经验证会改变状态

```cpp
// Insecure: the client dictates the quantity
UFUNCTION(Server, Reliable)
void ServerAddItem(int32 ItemId, int32 Quantity);

// Secure: the server looks price and quantity up from its own data
UFUNCTION(Server, Reliable, WithValidation)
void ServerRequestPurchase(int32 ItemId);
```

<a id="non-net-addressable-parameters"></a>
### 不可网络寻址的参数

`UObject*` 参数仅在对象复制且接收者已知或已稳定命名（资产、类、地图放置的角色）时才在行程中幸存。本地生成的效果或新创建的数据对象以 `nullptr` 的形式到达。传递一个整数 id、一个 `FName`、一个 `TSubclassOf<>` 或一个 `FGameplayTag` 并在远程端解析它。

大型有效负载不属于 RPC 参数：大约 1 KB 的 `TArray` 应该是复制属性（或快速数组）。

---

<a id="rpc-vs-property-replication"></a>
## RPC 与属性复制

| 情况|机制|
|---|---|
| 服务器更改值，客户端只能读取它 | `UPROPERTY(Replicated)` |
| 价值落地时客户需要回调 | `UPROPERTY(ReplicatedUsing = OnRep_Func)` |
| 一击事件，大家一起反应| `NetMulticast`RPC|
| 一击事件，一名玩家做出反应 | `Client`RPC|
| 客户端要求服务器做某事 | `Server`RPC|
| 迟加入者必须查看当前状态 | `UPROPERTY(Replicated)` — 总是 |
| 值很少变化，但每次更新都会进行比较 | `UPROPERTY(Replicated)` + 推模型 |
| 具有较小每帧增量的大型集合 | `FFastArraySerializer` |

---

<a id="generated-names"></a>
## [Code] 生成的名称

| 声明|您实施|
|---|---|
| [Code] `ServerFireWeapon` (`WithValidation`) | `ServerFireWeapon_Implementation`、`ServerFireWeapon_Validate` |
| [Code] `ClientShowMatchResult` | `ClientShowMatchResult_Implementation` |
| [Code] `MulticastPlayExplosion` | `MulticastPlayExplosion_Implementation` |

[Code] 调用站点始终使用声明的名称；生成的 thunk 决定是路由还是本地运行。切勿为普通名称声明主体 - UHT 生成它。
