# Contextual Animation C++ 实战模板 (Recipes)

所有代码模板均针对 **UE 5.8** `ContextualAnimation` 插件头文件验证，可直接按模块名调整后复用到项目中。

---

## Recipe 1：最小双角色交互（发起者 + 交互物）

最常见模式：玩家（Secondary）与门/箱子/敌人（Primary）触发双人场景，并监听进入与退出回调。

```cpp
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimSceneActorComponent.h"
#include "ContextualAnimTypes.h"

bool TryStartTwoActorInteraction(
    AActor* PrimaryActor,
    AActor* SecondaryActor,
    const UContextualAnimSceneAsset* SceneAsset,
    int32 SectionIdx = 0)
{
    if (!IsValid(PrimaryActor) || !IsValid(SecondaryActor) || !IsValid(SceneAsset) || !SceneAsset->HasValidData())
    {
        return false;
    }

    UContextualAnimSceneActorComponent* InitiatorComp =
        SecondaryActor->FindComponentByClass<UContextualAnimSceneActorComponent>();
    if (!InitiatorComp || InitiatorComp->IsInActiveScene())
    {
        return false;
    }

    // Primary 必须也挂载 UContextualAnimSceneActorComponent，否则 TryCreateBindings 返回 false
    FContextualAnimSceneBindingContext PrimaryCtx(PrimaryActor);
    FContextualAnimSceneBindingContext SecondaryCtx(SecondaryActor);

    FContextualAnimSceneBindings Bindings;
    if (!FContextualAnimSceneBindings::TryCreateBindings(
            *SceneAsset, SectionIdx, PrimaryCtx, SecondaryCtx, Bindings))
    {
        return false;
    }

    // Authority 直接执行并复制；AutonomousProxy 自动发 ServerStartContextualAnimScene
    return InitiatorComp->StartContextualAnimScene(Bindings);
}
```

---

## Recipe 2：多角色场景 + 外部 GameplayTags + ExternalWarpTargets

[DataAsset] 当 `RolesAsset` 包含 3 个及以上角色（含 Optional 角色）、需要通过 GameplayTag 参与条件筛选，或在服务端动态覆盖某个 WarpTarget 位置时使用。

```cpp
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimSceneActorComponent.h"
#include "ContextualAnimTypes.h"
#include "GameplayTagContainer.h"

bool StartMultiRoleSceneOnServer(
    const UContextualAnimSceneAsset* SceneAsset,
    AActor* PrimaryActor,
    AActor* AttackerActor,
    AActor* OptionalHelperActor,
    const FGameplayTagContainer& AttackerContextTags,
    const FTransform& OverrideSyncTransform)
{
    if (!PrimaryActor || !PrimaryActor->HasAuthority() || !SceneAsset || !SceneAsset->HasValidData())
    {
        return false;
    }

    TMap<FName, FContextualAnimSceneBindingContext> RoleMap;
    RoleMap.Add(TEXT("Target"), FContextualAnimSceneBindingContext(PrimaryActor));
    RoleMap.Add(TEXT("Attacker"), FContextualAnimSceneBindingContext(AttackerActor, AttackerContextTags));

    if (IsValid(OptionalHelperActor))
    {
        RoleMap.Add(TEXT("Helper"), FContextualAnimSceneBindingContext(OptionalHelperActor));
    }

    FContextualAnimSceneBindings Bindings;
    const int32 SectionIdx = 0;
    if (!FContextualAnimSceneBindings::TryCreateBindings(*SceneAsset, SectionIdx, RoleMap, Bindings))
    {
        return false;
    }

    // 外部 WarpTarget 必须在服务端传入 StartContextualAnimScene（Server RPC 不携带此参数）
    TArray<FContextualAnimWarpTarget> ExternalWarpTargets;
    ExternalWarpTargets.Emplace(TEXT("Attacker"), TEXT("SyncPoint"), OverrideSyncTransform);

    if (UContextualAnimSceneActorComponent* AttackerComp =
            AttackerActor->FindComponentByClass<UContextualAnimSceneActorComponent>())
    {
        return AttackerComp->StartContextualAnimScene(Bindings, ExternalWarpTargets);
    }

    return false;
}
```

---

## Recipe 3：多阶段交互（Intro → Loop → Outro）

结合 `OnMontageReachedEndDelegate`、`TransitionContextualAnimScene` 与 `EarlyOutContextualAnimScene` 管理多 Section 交互。

```cpp
// 在业务组件或 GameplayAbility 中绑定事件
void UMyInteractionHandler::BindSceneEvents(UContextualAnimSceneActorComponent* SceneComp)
{
    SceneComp->OnJoinedSceneDelegate.AddUniqueDynamic(this, &UMyInteractionHandler::HandleJoinedScene);
    SceneComp->OnLeftSceneDelegate.AddUniqueDynamic(this, &UMyInteractionHandler::HandleLeftScene);
    SceneComp->OnMontageReachedEndDelegate.AddUniqueDynamic(this, &UMyInteractionHandler::HandleMontageReachedEnd);
    SceneComp->OnPlayMontageNotifyBeginDelegate.AddUniqueDynamic(this, &UMyInteractionHandler::HandleNotifyBegin);
}

void UMyInteractionHandler::HandleMontageReachedEnd(
    UContextualAnimSceneActorComponent* SceneComp,
    UAnimMontage* const Montage,
    int32 LoopCounter)
{
    // 仅在 Authority 侧触发全员切换
    if (!SceneComp || !SceneComp->GetOwner()->HasAuthority())
    {
        return;
    }

    if (LoopCounter >= RequiredLoops)
    {
        // 自动根据当前 Bindings 匹配 Outro Section 下最优 AnimSet 并全员切换
        SceneComp->TransitionContextualAnimScene(TEXT("Outro"));
    }
}

void UMyInteractionHandler::CancelInteraction(UContextualAnimSceneActorComponent* SceneComp, bool bStopEveryone)
{
    if (SceneComp && SceneComp->IsInActiveScene())
    {
        // 支持 Authority 直接执行，也支持 AutonomousProxy 本地预测退出 + 发 Server RPC
        SceneComp->EarlyOutContextualAnimScene(bStopEveryone);
    }
}
```

---

## [Code] Recipe 4：自定义 C++ Selection Criterion

[Code] 编写可直接在 `FContextualAnimTrack::SelectionCriteria` 面板里[DataAsset] 内联配置的自定义条件（例如要求 Querier 拥有特定 GameplayTag，且高度差在阈值内）。

```cpp
// MyContextualAnimCriterion_TagAndHeight.h
#pragma once

#include "ContextualAnimSelectionCriterion.h"
#include "GameplayTagContainer.h"
#include "MyContextualAnimCriterion_TagAndHeight.generated.h"

UCLASS(meta = (DisplayName = "Required Tags & Height Diff"))
class UMyContextualAnimCriterion_TagAndHeight : public UContextualAnimSelectionCriterion
{
    GENERATED_BODY()

public:
    UMyContextualAnimCriterion_TagAndHeight(const FObjectInitializer& ObjectInitializer)
        : Super(ObjectInitializer)
    {
        Type = EContextualAnimCriterionType::Other;
    }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Default")
    FGameplayTagContainer RequiredQuerierTags;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Default", meta = (ClampMin = "0"))
    float MaxHeightDifference = 60.f;

    virtual bool DoesQuerierPassCondition(
        const FContextualAnimSceneBindingContext& Primary,
        const FContextualAnimSceneBindingContext& Querier) const override
    {
        if (!RequiredQuerierTags.IsEmpty() && !Querier.HasAllMatchingGameplayTags(RequiredQuerierTags))
        {
            return false;
        }

        const float DeltaZ = FMath::Abs(
            Querier.GetTransform().GetLocation().Z - Primary.GetTransform().GetLocation().Z);
        return DeltaZ <= MaxHeightDifference;
    }
};
```

---

## [Code] Recipe 5：子类化 `UContextualAnimSceneActorComponent`

[Code] 覆写生命周期虚函数以在进入/退出时挂载业务状态（例如禁用输入、切换相机、阻止某阶段提前离开）。

```cpp
// MyContextualAnimSceneActorComponent.h
#pragma once

#include "ContextualAnimSceneActorComponent.h"
#include "MyContextualAnimSceneActorComponent.generated.h"

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UMyContextualAnimSceneActorComponent : public UContextualAnimSceneActorComponent
{
    GENERATED_BODY()

protected:
    virtual void OnJoinScene(const FContextualAnimSceneBinding& Binding) override;
    virtual bool CanLeaveScene(const FContextualAnimSceneBinding& Binding) override;
    virtual void OnPreLeaveScene(const FContextualAnimSceneBinding& Binding) override;
    virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;

public:
    bool bHoldInSceneUntilManualTransition = false;
};

// MyContextualAnimSceneActorComponent.cpp
void UMyContextualAnimSceneActorComponent::OnJoinScene(const FContextualAnimSceneBinding& Binding)
{
    Super::OnJoinScene(Binding);
    // 例如：根据 Bindings.GetSceneAsset()->GetTag() 切换相机模式或锁定角色输入
}

bool UMyContextualAnimSceneActorComponent::CanLeaveScene(const FContextualAnimSceneBinding& Binding)
{
    if (bHoldInSceneUntilManualTransition)
    {
        return false;
    }
    return Super::CanLeaveScene(Binding);
}

void UMyContextualAnimSceneActorComponent::OnPreLeaveScene(const FContextualAnimSceneBinding& Binding)
{
    Super::OnPreLeaveScene(Binding);
    // 此时 Bindings 仍然有效，适合读取 Role / SceneAsset 做清理准备
}

void UMyContextualAnimSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
    Super::OnLeaveScene(Binding);
    // 恢复相机/输入状态；注意：此回调之后 Bindings 会立刻被 Reset
}
```

---

## [Code] Recipe 6：非 `ACharacter` 交互物实现 `IContextualAnimActorInterface`

[Code] 门、宝箱、载具等不继承 `ACharacter` 的交互物，实现 `IContextualAnimActorInterface` 可明确指定被 CAS 驱动的 `USkeletalMeshComponent`，并支持编辑器预览初始化。

```cpp
// MyInteractiveDoor.h
#pragma once

#include "GameFramework/Actor.h"
#include "ContextualAnimActorInterface.h"
#include "MyInteractiveDoor.generated.h"

class UContextualAnimSceneActorComponent;
class USkeletalMeshComponent;

UCLASS()
class AMyInteractiveDoor : public AActor, public IContextualAnimActorInterface
{
    GENERATED_BODY()

public:
    AMyInteractiveDoor();

    // IContextualAnimActorInterface
    virtual USkeletalMeshComponent* GetMesh_Implementation() const override { return DoorMesh; }
    virtual void RefreshEditorPreview_Implementation() override;

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
    TObjectPtr<USkeletalMeshComponent> DoorMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
    TObjectPtr<UContextualAnimSceneActorComponent> ContextualAnimComp;
};
```

---

## [Code] Recipe 7：实现 `IContextualAnimOverrideInterface` 动态替换动画

根据参与角色的武器/体型在运行时替换对应 Role 的蒙太奇，系统会自动为该 Binding 重新生成对齐和 IK 轨道。

```cpp
// MyWeaponCASOverrideProvider.h
#pragma once

#include "UObject/Object.h"
#include "ContextualAnimOverrideInterface.h"
#include "MyWeaponCASOverrideProvider.generated.h"

UCLASS()
class UMyWeaponCASOverrideProvider : public UObject, public IContextualAnimOverrideInterface
{
    GENERATED_BODY()

public:
    UPROPERTY()
    TMap<FName, TObjectPtr<UAnimMontage>> RoleToOverrideMontage;

    virtual bool GetCASAnimationDataOverride(
        const FContextualAnimSceneBinding& InBinding,
        const FContextualAnimSceneBindings& InBindings,
        const FContextualAnimTrack& InAnimTrack,
        FContextualAnimationOverrideData& OutData) override
    {
        const FName Role = InBindings.GetRoleFromBinding(InBinding);
        if (const TObjectPtr<UAnimMontage>* FoundMontage = RoleToOverrideMontage.Find(Role))
        {
            if (IsValid(*FoundMontage))
            {
                OutData = FContextualAnimationOverrideData(InAnimTrack);
                OutData.AnimSequence = *FoundMontage;
                return true; // 返回 true 后，CAS 会自动重建该 Binding 的 AlignmentData 和 IKTargetData
            }
        }
        return false;
    }
};

// 使用方式：
// Bindings.SetOverrideProvider(OverrideProvider);
// Bindings.UpdateBindingOverridesIfNeeded();
// InitiatorComp->StartContextualAnimScene(Bindings);
```

---

## Recipe 8：查询入场对齐点（AI 寻路 / 交互提示位置）

在启动交互之前，查询某个 Role 满足非空间条件（`Other`）的所有可用 AnimSet 入口位置（`FirstFrame` / `SyncFrame` / `LastFrame`），让 AI 先移动到最近入场点再触发 CAS。

```cpp
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"

bool FindBestEntryPointForAI(
    const UContextualAnimSceneAsset* SceneAsset,
    AActor* PrimaryObject,
    AActor* AIAgent,
    FTransform& OutBestEntryTransform)
{
    if (!SceneAsset || !PrimaryObject || !AIAgent)
    {
        return false;
    }

    FContextualAnimSceneBindingContext PrimaryCtx(PrimaryObject);
    FContextualAnimSceneBindingContext QuerierCtx(AIAgent);

    TArray<FContextualAnimPoint> CandidatePoints;
    // 只考虑 Other 条件（忽略空间位置条件），获取所有有效 AnimSet 的首帧入场点
    SceneAsset->GetAlignmentPointsForSecondaryRoleConsideringSelectionCriteria(
        EContextualAnimPointType::FirstFrame,
        /*SectionIdx=*/ 0,
        PrimaryCtx,
        QuerierCtx,
        EContextualAnimCriterionToConsider::Other,
        CandidatePoints);

    if (CandidatePoints.IsEmpty())
    {
        return false;
    }

    const FVector AILoc = AIAgent->GetActorLocation();
    float BestDistSq = TNumericLimits<float>::Max();
    for (const FContextualAnimPoint& Point : CandidatePoints)
    {
        const float DistSq = FVector::DistSquared(AILoc, Point.Transform.GetLocation());
        if (DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            OutBestEntryTransform = Point.Transform;
        }
    }

    return true;
}
```
