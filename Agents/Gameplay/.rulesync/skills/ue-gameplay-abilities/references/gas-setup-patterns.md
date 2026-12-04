<a id="gas-setup-patterns"></a>
# GAS 设置模式

所有权、初始化顺序和`UAbilitySystemComponent`周围的样板。
目标引擎：UE5.8。

---

<a id="pattern-1-asc-on-playerstate-networked-players"></a>
## [Code] 模式 1：ASC on PlayerState（联网玩家）

`APlayerState`比Pawn寿命更长，因此能力授予、主动效果和冷却时间在死亡和
重生。该角色是*头像*； PlayerState 是*所有者*。

<a id="playerstate"></a>
### [Code] PlayerState

```cpp
// MyPlayerState.h
#pragma once

#include "GameFramework/PlayerState.h"
#include "AbilitySystemInterface.h"
#include "MyPlayerState.generated.h"

#define UE_API MYGAME_API

class UAbilitySystemComponent;
class UMyHealthSet;

UCLASS(MinimalAPI)
class AMyPlayerState : public APlayerState, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    UE_API AMyPlayerState();

    UE_API virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

    UMyHealthSet* GetHealthSet() const { return HealthSet; }

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "GAS")
    TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;

    UPROPERTY()
    TObjectPtr<UMyHealthSet> HealthSet;
};

#undef UE_API
```

```cpp
// MyPlayerState.cpp
#include "MyPlayerState.h"
#include "MyHealthSet.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerState)

AMyPlayerState::AMyPlayerState()
{
    AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
    AbilitySystemComponent->SetIsReplicated(true);
    AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);

    // Subobject attribute sets are discovered by the ASC automatically.
    HealthSet = CreateDefaultSubobject<UMyHealthSet>(TEXT("HealthSet"));

    // PlayerState replicates slowly by default; GAS wants it responsive.
    SetNetUpdateFrequency(100.f);
}

UAbilitySystemComponent* AMyPlayerState::GetAbilitySystemComponent() const
{
    return AbilitySystemComponent;
}
```

<a id="character-avatar"></a>
### [Code] Character（头像）

```cpp
// MyPlayerCharacter.h
#pragma once

#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "MyPlayerCharacter.generated.h"

#define UE_API MYGAME_API

class UAbilitySystemComponent;
class UGameplayAbility;

UCLASS(MinimalAPI)
class AMyPlayerCharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    UE_API virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

    UE_API virtual void PossessedBy(AController* NewController) override;
    UE_API virtual void OnRep_PlayerState() override;

protected:
    UPROPERTY(EditDefaultsOnly, Category = "GAS")
    TArray<TSubclassOf<UGameplayAbility>> DefaultAbilities;

private:
    void InitGAS();
    void GiveDefaultAbilities();
};

#undef UE_API
```

```cpp
// MyPlayerCharacter.cpp
#include "MyPlayerCharacter.h"
#include "MyPlayerState.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPlayerCharacter)

UAbilitySystemComponent* AMyPlayerCharacter::GetAbilitySystemComponent() const
{
    const AMyPlayerState* PS = GetPlayerState<AMyPlayerState>();
    return PS ? PS->GetAbilitySystemComponent() : nullptr;
}

void AMyPlayerCharacter::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);
    InitGAS();
    GiveDefaultAbilities();
}

void AMyPlayerCharacter::OnRep_PlayerState()
{
    Super::OnRep_PlayerState();
    InitGAS();
}

void AMyPlayerCharacter::InitGAS()
{
    AMyPlayerState* PS = GetPlayerState<AMyPlayerState>();
    if (!PS)
    {
        return;
    }

    if (UAbilitySystemComponent* ASC = PS->GetAbilitySystemComponent())
    {
        // OwnerActor = logical owner (PlayerState), AvatarActor = physical actor (Character).
        ASC->InitAbilityActorInfo(PS, this);
    }
}

void AMyPlayerCharacter::GiveDefaultAbilities()
{
    if (!HasAuthority())
    {
        return;
    }

    UAbilitySystemComponent* ASC = GetAbilitySystemComponent();
    if (!ASC)
    {
        return;
    }

    for (const TSubclassOf<UGameplayAbility>& AbilityClass : DefaultAbilities)
    {
        ASC->GiveAbility(FGameplayAbilitySpec(AbilityClass, 1));
    }
}
```

<a id="respawn"></a>
### 重生

PlayerState拥有的ASC未受到Pawn破坏的影响。新的Pawn只需重新运行
`InitAbilityActorInfo`，`PossessedBy` 已经这样做了。 **不要**重新授予启动能力
重生，除非你也清除了它们，否则角色最终会出现重复的规格。

---

<a id="pattern-2-asc-on-the-pawn-ai-single-player"></a>
## [Code] 模式2：ASC在Pawn（AI，单人）

```cpp
// MyAICharacter.h
#pragma once

#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "MyAICharacter.generated.h"

#define UE_API MYGAME_API

class UAbilitySystemComponent;
class UGameplayAbility;
class UMyHealthSet;

UCLASS(MinimalAPI)
class AMyAICharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    UE_API AMyAICharacter();

    UE_API virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
    UE_API virtual void BeginPlay() override;

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "GAS")
    TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;

    UPROPERTY()
    TObjectPtr<UMyHealthSet> HealthSet;

    UPROPERTY(EditDefaultsOnly, Category = "GAS")
    TArray<TSubclassOf<UGameplayAbility>> DefaultAbilities;
};

#undef UE_API
```

```cpp
// MyAICharacter.cpp
#include "MyAICharacter.h"
#include "MyHealthSet.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyAICharacter)

AMyAICharacter::AMyAICharacter()
{
    AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
    AbilitySystemComponent->SetIsReplicated(true);
    AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);

    HealthSet = CreateDefaultSubobject<UMyHealthSet>(TEXT("HealthSet"));
}

UAbilitySystemComponent* AMyAICharacter::GetAbilitySystemComponent() const
{
    return AbilitySystemComponent;
}

void AMyAICharacter::BeginPlay()
{
    Super::BeginPlay();

    // Owner and avatar are the same actor when the ASC lives on the pawn.
    AbilitySystemComponent->InitAbilityActorInfo(this, this);

    if (HasAuthority())
    {
        for (const TSubclassOf<UGameplayAbility>& AbilityClass : DefaultAbilities)
        {
            AbilitySystemComponent->GiveAbility(FGameplayAbilitySpec(AbilityClass, 1));
        }
    }
}
```

---

<a id="attributeset-implementation"></a>
## [Code] AttributeSet 实现

[Code] 标题形式位于技能的属性集部分。这是匹配的`.cpp`。

```cpp
// MyHealthSet.cpp
#include "MyHealthSet.h"
#include "GameplayEffectExtension.h" // FGameplayEffectModCallbackData
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyHealthSet)

UMyHealthSet::UMyHealthSet()
{
    InitMaxHealth(100.f);
    InitHealth(100.f);
}

void UMyHealthSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMyHealthSet, Health, COND_None, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMyHealthSet, MaxHealth, COND_None, REPNOTIFY_Always);
}

void UMyHealthSet::OnRep_Health(const FGameplayAttributeData& OldHealth)
{
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMyHealthSet, Health, OldHealth);
}

void UMyHealthSet::OnRep_MaxHealth(const FGameplayAttributeData& OldMaxHealth)
{
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMyHealthSet, MaxHealth, OldMaxHealth);
}

// Clamp the CURRENT value. This runs on every aggregator recompute, so do nothing else here.
void UMyHealthSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
    Super::PreAttributeChange(Attribute, NewValue);

    if (Attribute == GetMaxHealthAttribute())
    {
        NewValue = FMath::Max(NewValue, 1.f);
    }
}

// React AFTER an instant or periodic GE wrote the base value: this is where death belongs.
void UMyHealthSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
    Super::PostGameplayEffectExecute(Data);

    if (Data.EvaluatedData.Attribute == GetHealthAttribute())
    {
        SetHealth(FMath::Clamp(GetHealth(), 0.f, GetMaxHealth()));
    }
}
```

`Data.EvaluatedData` 是`FGameplayModifierEvaluatedData`（属性、`ModifierOp`、`Magnitude`）；
`Data.Target` 是目标ASC，`Data.EffectSpec` 是导致更改的规范。

---

<a id="attribute-initialization-from-a-curvetable"></a>
## [DataAsset] 从 CurveTable 进行属性初始化

`FAttributeSetInitter::InitAttributeSetDefaults` 填充`UCurveTable` 的每个属性，其
行名称遵循`GroupName.AttributeSetName.AttributeName`，每级一列：

```
Default.MyHealthSet.Health
Default.MyHealthSet.MaxHealth
Hero1.MyHealthSet.Health
```

```cpp
#include "AbilitySystemGlobals.h"
#include "AttributeSet.h"

// Server only, after InitAbilityActorInfo:
UAbilitySystemGlobals::Get().GetAttributeSetInitter()->InitAttributeSetDefaults(
    AbilitySystemComponent, FName("Default"), PlayerLevel, true);
```

[DataAsset] 表资源本身已在项目设置中注册（请参阅`UGameplayAbilitiesDeveloperSettings`）。
[DataAsset] `UCurveTable` 的创作由 `ue-data-assets-tables` 涵盖。

---

<a id="tracking-granted-ability-handles"></a>
## 跟踪授予的能力句柄

```cpp
// In the granting class:
UPROPERTY()
TArray<FGameplayAbilitySpecHandle> GrantedAbilityHandles;
```

```cpp
const FGameplayAbilitySpecHandle Handle =
    AbilitySystemComponent->GiveAbility(FGameplayAbilitySpec(UMyFireballAbility::StaticClass(), 1));
GrantedAbilityHandles.Add(Handle);

// Remove one, or all:
AbilitySystemComponent->ClearAbility(Handle);

for (const FGameplayAbilitySpecHandle& H : GrantedAbilityHandles)
{
    AbilitySystemComponent->ClearAbility(H);
}
GrantedAbilityHandles.Empty();
```

`GiveAbility` 和 `ClearAbility` 仅限权限。 `FGameplayAbilitySpec(Class, Level, InputID, SourceObject)`
允许您在授权时将输入 ID 和源对象标记到规范上。

---

<a id="listening-to-tags-and-attributes"></a>
## [Code] 监听标签和属性

标签事件和属性更改委托是 HUD 或控制器通常需要的两个挂钩。

```cpp
// MyCharacter.cpp — bind after InitAbilityActorInfo has run.
#include "MyCharacter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyCharacter)
void AMyCharacter::BindGASDelegates(UAbilitySystemComponent* ASC)
{
    StunnedTagDelegateHandle = ASC->RegisterGameplayTagEvent(
        FGameplayTag::RequestGameplayTag(TEXT("State.Stunned")),
        EGameplayTagEventType::NewOrRemoved)
        .AddUObject(this, &AMyCharacter::HandleStunnedTagChanged);

    HealthChangedDelegateHandle = ASC->GetGameplayAttributeValueChangeDelegate(
        UMyHealthSet::GetHealthAttribute())
        .AddUObject(this, &AMyCharacter::HandleHealthChanged);
}

void AMyCharacter::HandleStunnedTagChanged(const FGameplayTag Tag, int32 NewCount)
{
    // NewCount > 0 means the tag is present.
}

void AMyCharacter::HandleHealthChanged(const FOnAttributeChangeData& Data)
{
    // Data.NewValue, Data.OldValue, Data.Attribute, Data.GEModData
}
```

[Code] 两个代表都是普通的多播代表，因此存储 `FDelegateHandle` 并调用
当监听器消失时，`.Remove(Handle)`在同一个委托上：

```cpp
ASC->GetGameplayAttributeValueChangeDelegate(UMyHealthSet::GetHealthAttribute())
    .Remove(HealthChangedDelegateHandle);
```

[Code] 在所属类中声明句柄和回调：

```cpp
FDelegateHandle StunnedTagDelegateHandle;
FDelegateHandle HealthChangedDelegateHandle;

void BindGASDelegates(UAbilitySystemComponent* ASC);
void HandleStunnedTagChanged(const FGameplayTag Tag, int32 NewCount);
void HandleHealthChanged(const FOnAttributeChangeData& Data);
```

---

<a id="replication-mode-summary"></a>
## 复制模式总结

| 模式| GE 到模拟代理 |典型业主|
|---|---|---|
| `Minimal` |没有任何;仅最少标签和提示数据 | AI，非玩家Actor|
| `Mixed` |完整的拥有连接，最小化的其余连接 |拥有 PlayerState 拥有 ASC 的玩家角色 |
| `Full` |给大家满满的|单人游戏或小型会话，保真度胜过带宽 |

`Mixed` 通过 ASC 的所有者 Actor (`GameplayEffect.cpp:5240`) 找到拥有连接。
拥有的Pawn由其 PlayerController 拥有，因此Pawn拥有的玩家 ASC 也可以与 `Mixed` 一起使用；
仅当模拟代理需要完整的 GE 数据时才使用`Full`。 AI ASCs 使用`Minimal`。
