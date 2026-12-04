<a id="replication-patterns"></a>
# 复制模式

[Code] UE 5.8 的工作示例。每个模式都给出头文件、实现和客户端回调。类型被命名为 `AMy*` / `UMy*` / `FMy*`，模块 API 宏为 `MYGAME_API`。

---

<a id="pattern-1-health-with-an-onrep-callback"></a>
## [Code] 模式 1：通过 OnRep 回调复制生命值

```cpp
// MyCharacter.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "MyCharacter.generated.h"

#define UE_API MYGAME_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMyHealthChanged, float, OldHealth, float, NewHealth);

UCLASS(MinimalAPI)
class AMyCharacter : public ACharacter
{
    GENERATED_BODY()

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    /** Server-side entry point for damage. */
    UE_API void ApplyDamageOnServer(float Damage);

    UPROPERTY(BlueprintAssignable)
    FMyHealthChanged OnHealthChanged;

protected:
    UPROPERTY(ReplicatedUsing = OnRep_Health)
    float Health = 100.f;

    UPROPERTY(Replicated)
    float MaxHealth = 100.f;

    UFUNCTION()
    UE_API void OnRep_Health(float PreviousHealth);

    UE_API void PlayHurtReaction();
    UE_API void HandleDeathOnServer();
};

#undef UE_API
```

```cpp
// MyCharacter.cpp
#include "MyCharacter.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyCharacter)

void AMyCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyCharacter, Health);
    DOREPLIFETIME(AMyCharacter, MaxHealth);
}

void AMyCharacter::ApplyDamageOnServer(float Damage)
{
    if (!HasAuthority())
    {
        return;
    }

    Health = FMath::Clamp(Health - Damage, 0.f, MaxHealth);
    if (Health <= 0.f)
    {
        HandleDeathOnServer();
    }
}

void AMyCharacter::OnRep_Health(float PreviousHealth)
{
    // Clients only. Idempotent: relevancy changes re-fire this.
    OnHealthChanged.Broadcast(PreviousHealth, Health);
    if (Health < PreviousHealth)
    {
        PlayHurtReaction();
    }
}
```

[Code] 服务器从不运行`OnRep_Health`。如果侦听服务器的主机也需要响应，请从 `ApplyDamageOnServer` 调用相同的帮助程序。

---

<a id="pattern-2-public-state-plus-owner-only-private-state"></a>
## [Code] 模式 2：公开状态与仅所有者可见的私有状态

`APlayerState` 复制到每个客户端，因此私有数据需要`COND_OwnerOnly`。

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

    int32 GetTeamId() const { return TeamId; }

protected:
    UPROPERTY(ReplicatedUsing = OnRep_TeamId)
    int32 TeamId = 0;

    UPROPERTY(Replicated)
    int32 Kills = 0;

    /** Only the owning client receives this. */
    UPROPERTY(ReplicatedUsing = OnRep_Currency)
    int32 Currency = 0;

    UFUNCTION()
    UE_API void OnRep_TeamId();

    UFUNCTION()
    UE_API void OnRep_Currency();

    UE_API void RefreshTeamVisuals();
    UE_API void RefreshShopUI();
};

#undef UE_API
```

```cpp
// MyPlayerState.cpp
#include "MyPlayerState.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerState)

void AMyPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION(AMyPlayerState, TeamId, COND_InitialOrOwner);
    DOREPLIFETIME(AMyPlayerState, Kills);
    DOREPLIFETIME_CONDITION(AMyPlayerState, Currency, COND_OwnerOnly);
}

void AMyPlayerState::OnRep_TeamId()
{
    RefreshTeamVisuals();
}

void AMyPlayerState::OnRep_Currency()
{
    RefreshShopUI();
}
```

---

<a id="pattern-3-inventory-with-ffastarrayserializer"></a>
## [Code] 模式 3：使用 FFastArraySerializer 复制物品栏

只有更改的条目而不是整个数组通过线路。

```cpp
// MyInventoryTypes.h
#pragma once

#include "CoreMinimal.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "MyInventoryTypes.generated.h"

#define UE_API MYGAME_API

USTRUCT(BlueprintType)
struct UE_API FMyInventoryItem : public FFastArraySerializerItem
{
    GENERATED_BODY()

    UPROPERTY()
    int32 ItemId = 0;

    UPROPERTY()
    int32 Quantity = 0;

    void PreReplicatedRemove(const struct FMyInventoryList& InArraySerializer);
    void PostReplicatedAdd(const struct FMyInventoryList& InArraySerializer);
    void PostReplicatedChange(const struct FMyInventoryList& InArraySerializer);
};

USTRUCT(BlueprintType)
struct UE_API FMyInventoryList : public FFastArraySerializer
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMyInventoryItem> Items;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
    {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMyInventoryItem, FMyInventoryList>(Items, DeltaParms, *this);
    }

    /** Optional array-level hook, called once after each received update. */
    void PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters& Parameters);
};

template<>
struct TStructOpsTypeTraits<FMyInventoryList> : public TStructOpsTypeTraitsBase2<FMyInventoryList>
{
    enum { WithNetDeltaSerializer = true };
};

#undef UE_API
```

```cpp
// MyInventoryComponent.h
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MyInventoryTypes.h"
#include "MyInventoryComponent.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UMyInventoryComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UE_API UMyInventoryComponent();

    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UE_API void AddItemOnServer(int32 ItemId, int32 Quantity);
    UE_API void RemoveItemOnServer(int32 ItemId);

protected:
    UPROPERTY(Replicated)
    FMyInventoryList Inventory;
};

#undef UE_API
```

```cpp
// MyInventoryComponent.cpp
#include "MyInventoryComponent.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyInventoryComponent)

UMyInventoryComponent::UMyInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UMyInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMyInventoryComponent, Inventory, COND_OwnerOnly);
}

void UMyInventoryComponent::AddItemOnServer(int32 ItemId, int32 Quantity)
{
    if (!GetOwner()->HasAuthority())
    {
        return;
    }

    for (FMyInventoryItem& Item : Inventory.Items)
    {
        if (Item.ItemId == ItemId)
        {
            Item.Quantity += Quantity;
            Inventory.MarkItemDirty(Item);
            return;
        }
    }

    FMyInventoryItem& NewItem = Inventory.Items.AddDefaulted_GetRef();
    NewItem.ItemId = ItemId;
    NewItem.Quantity = Quantity;
    Inventory.MarkItemDirty(NewItem);
}

void UMyInventoryComponent::RemoveItemOnServer(int32 ItemId)
{
    if (!GetOwner()->HasAuthority())
    {
        return;
    }

    const int32 Removed = Inventory.Items.RemoveAll(
        [ItemId](const FMyInventoryItem& Item) { return Item.ItemId == ItemId; });

    if (Removed > 0)
    {
        // Mandatory after a removal. MarkItemDirty alone does not cover it.
        Inventory.MarkArrayDirty();
    }
}
```

```cpp
// MyInventoryTypes.cpp
#include "MyInventoryTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyInventoryTypes)

void FMyInventoryItem::PostReplicatedAdd(const FMyInventoryList& InArraySerializer)
{
    // New item arrived on the client.
}

void FMyInventoryItem::PostReplicatedChange(const FMyInventoryList& InArraySerializer)
{
    // Quantity changed on the client.
}

void FMyInventoryItem::PreReplicatedRemove(const FMyInventoryList& InArraySerializer)
{
    // Item is about to disappear on the client.
}

void FMyInventoryList::PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters& Parameters)
{
    // Runs once per received update; Parameters.OldArraySize is the size before it.
}
```

---

<a id="pattern-4-push-model-on-a-hot-property"></a>
## [Code] 模式 4：对频繁变化的属性使用 Push Model

当属性在每个复制周期进行比较但很少更改时使用。

```cpp
// MyTurret.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyTurret.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyTurret : public AActor
{
    GENERATED_BODY()

public:
    UE_API AMyTurret();

    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UE_API void SetTargetIdOnServer(int32 NewTargetId);

protected:
    UPROPERTY(Replicated)
    int32 TargetId = INDEX_NONE;
};

#undef UE_API
```

```cpp
// MyTurret.cpp
#include "MyTurret.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyTurret)

AMyTurret::AMyTurret()
{
    bReplicates = true;
    SetNetUpdateFrequency(5.f);
    SetMinNetUpdateFrequency(1.f);
}

void AMyTurret::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMyTurret, TargetId, Params);
}

void AMyTurret::SetTargetIdOnServer(int32 NewTargetId)
{
    if (!HasAuthority() || TargetId == NewTargetId)
    {
        return;
    }

    TargetId = NewTargetId;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMyTurret, TargetId, this);
}
```

[Code] 基于推送的属性的每个写入路径都必须达到`MARK_PROPERTY_DIRTY_FROM_NAME`。路由通过一个 setter 进行写入，因此只有一个位置可以使其正确。

---

<a id="pattern-5-replicated-uobject-subobject"></a>
## [Code] 模式 5：复制 UObject 子对象

[Code] 在 5.8 中，`bReplicateUsingRegisteredSubObjectList` 默认为 **false**。如果没有选择加入构造函数，此模式将不会复制任何内容。

```cpp
// MyQuestData.h
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MyQuestData.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyQuestData : public UObject
{
    GENERATED_BODY()

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual bool IsSupportedForNetworking() const override { return true; }

    UPROPERTY(Replicated)
    int32 QuestId = 0;

    UPROPERTY(Replicated)
    int32 Progress = 0;
};

#undef UE_API
```

```cpp
// MyQuestData.cpp
#include "MyQuestData.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyQuestData)

void UMyQuestData::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMyQuestData, QuestId);
    DOREPLIFETIME(UMyQuestData, Progress);
}
```

```cpp
// MyPlayerController.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "MyPlayerController.generated.h"

#define UE_API MYGAME_API

class UMyQuestData;

UCLASS(MinimalAPI)
class AMyPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    UE_API AMyPlayerController();

    UE_API virtual void BeginPlay() override;
    UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

protected:
    UPROPERTY(Replicated)
    TObjectPtr<UMyQuestData> ActiveQuest;

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

#undef UE_API
```

```cpp
// MyPlayerController.cpp
#include "MyPlayerController.h"
#include "MyQuestData.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerController)

AMyPlayerController::AMyPlayerController()
{
    bReplicateUsingRegisteredSubObjectList = true; // required: the engine default is false
}

void AMyPlayerController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AMyPlayerController, ActiveQuest, COND_OwnerOnly);
}

void AMyPlayerController::BeginPlay()
{
    Super::BeginPlay();

    if (HasAuthority())
    {
        ActiveQuest = NewObject<UMyQuestData>(this);
        ActiveQuest->QuestId = 42;
        AddReplicatedSubObject(ActiveQuest, COND_OwnerOnly);
    }
}

void AMyPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (HasAuthority() && ActiveQuest)
    {
        DestroyReplicatedSubObjectOnRemotePeers(ActiveQuest);
    }
    Super::EndPlay(EndPlayReason);
}
```

`RemoveReplicatedSubObject` 停止更新，但使客户端副本保持活动状态。 `DestroyReplicatedSubObjectOnRemotePeers`远程删除； `TearOffReplicatedSubObjectOnRemotePeers` 留下一个孤立的本地副本，从此客户端就拥有该副本。

<a id="legacy-path"></a>
### [Code] 遗留路径

当 `bReplicateUsingRegisteredSubObjectList` 为 false 时，引擎会调用虚拟函数 — 它在 5.8 中并未弃用：

```cpp
bool AMyLegacyActor::ReplicateSubobjects(UActorChannel* Channel, FOutBunch* Bunch, FReplicationFlags* RepFlags)
{
    bool bWroteSomething = Super::ReplicateSubobjects(Channel, Bunch, RepFlags);
    if (ActiveQuest)
    {
        bWroteSomething |= Channel->ReplicateSubobject(ActiveQuest, *Bunch, *RepFlags);
    }
    return bWroteSomething;
}
```

[Code] 在头文件中声明为：

```cpp
virtual bool ReplicateSubobjects(class UActorChannel* Channel, class FOutBunch* Bunch, FReplicationFlags* RepFlags) override;
```

---

<a id="pattern-6-replicated-movement-without-cmc"></a>
## [Code] 模式 6：不使用 CMC 时复制移动

```cpp
// MyVehicle.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "MyVehicle.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyVehicle : public APawn
{
    GENERATED_BODY()

public:
    UE_API AMyVehicle();

    UE_API virtual void OnRep_ReplicatedMovement() override;

protected:
    UE_API void SyncWheelPositions();
};

#undef UE_API
```

```cpp
// MyVehicle.cpp
#include "MyVehicle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyVehicle)

AMyVehicle::AMyVehicle()
{
    bReplicates = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(50.f);
    NetPriority = 2.5f;
    SetPhysicsReplicationMode(EPhysicsReplicationMode::PredictiveInterpolation);
}

void AMyVehicle::OnRep_ReplicatedMovement()
{
    Super::OnRep_ReplicatedMovement(); // applies FRepMovement to the root component
    SyncWheelPositions();
}
```

`FRepMovement` 住在 `Engine/Classes/Engine/ReplicatedState.h`。当根组件模拟物理时，引擎会在其上设置`bRepPhysics`，并包括线速度和角速度。使用`UCharacterMovementComponent`的角色必须保持移动复制打开（`APawn`默认值，`Pawn.cpp:89`）：模拟代理从`ReplicatedMovement`通过`ACharacter::PostNetReceiveLocationAndRotation`（`Character.cpp:2004`）和CMC平滑定位，而自治代理使用CMC自己的移动 RPC。

---

<a id="pattern-7-custom-relevancy"></a>
## [Code] 模式 7：自定义相关性

```cpp
// MyTeamActor.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyTeamActor.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyTeamActor : public AActor
{
    GENERATED_BODY()

public:
    UE_API virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;

protected:
    UPROPERTY(Replicated)
    int32 TeamId = 0;
};

#undef UE_API
```

```cpp
// MyTeamActor.cpp
#include "MyTeamActor.h"
#include "MyPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyTeamActor)

// A UPROPERTY(Replicated) member makes UHT declare this override; it must be defined or linking fails.
void AMyTeamActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyTeamActor, TeamId);
}

bool AMyTeamActor::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
    if (RealViewer == GetOwner())
    {
        return true;
    }

    if (const APlayerController* PC = Cast<APlayerController>(RealViewer))
    {
        if (const AMyPlayerState* PS = PC->GetPlayerState<AMyPlayerState>())
        {
            if (PS->GetTeamId() == TeamId)
            {
                return Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
            }
        }
    }

    return false;
}
```

[Code] `IsNetRelevantFor` 在每个复制周期的每个连接上运行。保持便宜；对于大量玩家，请将策略移至复制图节点（请参阅主技能文件的复制图部分）。

---

<a id="pattern-8-dormancy-for-rarely-updated-actors"></a>
## [Code] 模式 8：很少更新的 Actor 的休眠状态

```cpp
// MyPickup.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyPickup.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyPickup : public AActor
{
    GENERATED_BODY()

public:
    UE_API AMyPickup();

    UE_API void CollectOnServer();

protected:
    UPROPERTY(ReplicatedUsing = OnRep_PickedUp)
    bool bPickedUp = false;

    UPROPERTY(EditDefaultsOnly, Category = "Pickup")
    float RespawnTime = 30.f;

    FTimerHandle RespawnTimer;

    UFUNCTION()
    UE_API void OnRep_PickedUp();

    UE_API void RespawnOnServer();

public:
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

#undef UE_API
```

```cpp
// MyPickup.cpp
#include "MyPickup.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPickup)

AMyPickup::AMyPickup()
{
    bReplicates = true;
    NetDormancy = DORM_Initial;   // map-placed pickups start dormant
    SetNetUpdateFrequency(1.f);
}

void AMyPickup::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyPickup, bPickedUp);
}

void AMyPickup::CollectOnServer()
{
    if (!HasAuthority() || bPickedUp)
    {
        return;
    }

    bPickedUp = true;
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    FlushNetDormancy();   // one update, then dormant again

    GetWorldTimerManager().SetTimer(RespawnTimer, this, &AMyPickup::RespawnOnServer, RespawnTime, false);
}

void AMyPickup::RespawnOnServer()
{
    bPickedUp = false;
    SetActorHiddenInGame(false);
    SetActorEnableCollision(true);
    FlushNetDormancy();
}

void AMyPickup::OnRep_PickedUp()
{
    SetActorHiddenInGame(bPickedUp);
    SetActorEnableCollision(!bPickedUp);
}
```

`FlushNetDormancy()` 发送一个更新并将 actor 返回到休眠状态。刷新与休眠时保持的状态不同，但是离开并重新进入相​​关性的拾取器会被完整地重新发送，因此`OnRep_PickedUp`必须容忍再次被调用。

---

<a id="bandwidth-reference"></a>
## 带宽参考

`FVector_NetQuantize` 变体在 `Engine/Classes/Engine/NetSerialization.h` 中声明：

| 类型 |精密|每个组件的位数|
|---|---|---|
| `FVector_NetQuantize` |小数点后 0 位 (1 厘米) |最多 20 |
| `FVector_NetQuantize10` |小数点后 1 位 |最多 24 个 |
| `FVector_NetQuantize100` | 2 位小数 |最多 30 |
| `FVector_NetQuantizeNormal` |单位向量，范围 -1..+1 | 16 | 16

最便宜的胜利，按顺序：根本不复制它（在客户端派生）→复制量化或打包形式→复制原始类型。在复制八个单独的 `bool` 属性之前，将布尔值打包到位掩码中，并且优先使用 `uint8`/`int16` id 而不是 `FString` 名称。
