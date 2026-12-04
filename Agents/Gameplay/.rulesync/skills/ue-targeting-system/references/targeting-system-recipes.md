# TargetingSystem C++ 实用代码模板（Recipes）

以下模板均基于 UE 5.8 `TargetingSystem` 插件源码验证，可直接复制到游戏模块中使用。

---

## 目录

1. [即时同步执行 TargetingPreset（C++）](#recipe-1-sync)
2. [异步执行与持续重排队（C++）](#recipe-2-async)
3. [Code] [自定义 C++ Filter Task（按 GameplayTag / 存活状态过滤）](#recipe-3-filter)
4. [Code] [自定义 C++ Sort Task（按视锥夹角打分，确保非负）](#recipe-4-sort)
5. [Code] [自定义 C++ 异步 Selection Task（含 CancelAsync）](#recipe-5-async-selection)
6. [自定义 DataStore（安全传递跨 Task 上下文）](#recipe-6-datastore)
7. [Code] [在 GAS GameplayAbility 中使用 TargetingSystem](#recipe-7-gas)
8. [预注入初始目标列表仅执行过滤与排序](#recipe-8-preseed)

---

<a id="recipe-1-sync"></a>
## 1. 即时同步执行 TargetingPreset（C++）

适合在服务端技能命中判定或即时查询中同步获取目标列表。通过设置 `FTargetingImmediateTaskData::bReleaseOnCompletion = true` 自动回收 Handle。

```cpp
#include "TargetingSystem/TargetingSubsystem.h"
#include "TargetingSystem/TargetingPreset.h"
#include "Tasks/CollisionQueryTaskData.h"
#include "Types/TargetingSystemTypes.h"

void PerformImmediateTargeting(
    AActor* SourceActor,
    const UTargetingPreset* Preset,
    const TArray<AActor*>& ExtraIgnoredActors,
    TArray<FHitResult>& OutHitResults)
{
    OutHitResults.Reset(); // 重要：GetTargetingResults 是追加模式，先清空

    if (!SourceActor || !Preset)
    {
        return;
    }

    UTargetingSubsystem* TargetingSubsystem = UTargetingSubsystem::Get(SourceActor->GetWorld());
    if (!TargetingSubsystem)
    {
        return;
    }

    FTargetingSourceContext SourceContext;
    SourceContext.SourceActor = SourceActor;
    SourceContext.InstigatorActor = SourceActor->GetInstigator();
    SourceContext.SourceLocation = SourceActor->GetActorLocation();

    FTargetingRequestHandle Handle = UTargetingSubsystem::MakeTargetRequestHandle(Preset, SourceContext);

    // 可选：为 AOE 任务注入额外忽略列表（注意：Trace 任务不读取此 DataStore）
    if (ExtraIgnoredActors.Num() > 0)
    {
        FCollisionQueryTaskData CollisionOverride;
        CollisionOverride.IgnoredActors.Reserve(ExtraIgnoredActors.Num());
        for (AActor* Ignored : ExtraIgnoredActors)
        {
            CollisionOverride.IgnoredActors.Add(Ignored);
        }
        UTargetingSubsystem::OverrideCollisionQueryTaskData(Handle, CollisionOverride);
    }

    // 标记完成后自动释放 Handle，避免 DataStore 泄漏
    FTargetingImmediateTaskData& ImmediateData = FTargetingImmediateTaskData::FindOrAdd(Handle);
    ImmediateData.bReleaseOnCompletion = true;

    FTargetingRequestDelegate OnComplete = FTargetingRequestDelegate::CreateLambda(
        [TargetingSubsystem, &OutHitResults](FTargetingRequestHandle CompletedHandle)
        {
            TargetingSubsystem->GetTargetingResults(CompletedHandle, OutHitResults);
        });

    TargetingSubsystem->ExecuteTargetingRequestWithHandle(Handle, OnComplete);
}
```

---

<a id="recipe-2-async"></a>
## [Code] 2. 异步执行与持续重排队（C++）

适合辅助瞄准、锁定指示器、雷达扫描等需要分帧异步运行或每帧持续刷新的场景。

```cpp
// MyLockOnComponent.h
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class UMyLockOnComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    void StartContinuousScan(const UTargetingPreset* Preset);
    void StopContinuousScan();

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void HandleTargetingComplete(FTargetingRequestHandle TargetingHandle);

    FTargetingRequestHandle ActiveTargetingHandle;
};

// MyLockOnComponent.cpp
void UMyLockOnComponent::StartContinuousScan(const UTargetingPreset* Preset)
{
    StopContinuousScan();

    AActor* Owner = GetOwner();
    UTargetingSubsystem* TargetingSubsystem = Owner ? UTargetingSubsystem::Get(Owner->GetWorld()) : nullptr;
    if (!TargetingSubsystem || !Preset)
    {
        return;
    }

    FTargetingSourceContext SourceContext;
    SourceContext.SourceActor = Owner;
    SourceContext.SourceObject = this;

    ActiveTargetingHandle = UTargetingSubsystem::MakeTargetRequestHandle(Preset, SourceContext);

    // 开启持续重排队：每次完成后清空结果并重新加入队列
    FTargetingAsyncTaskData& AsyncData = FTargetingAsyncTaskData::FindOrAdd(ActiveTargetingHandle);
    AsyncData.bRequeueOnCompletion = true;
    // 若只需执行一次，则改为：
    // AsyncData.bReleaseOnCompletion = true;

    FTargetingRequestDelegate Delegate = FTargetingRequestDelegate::CreateUObject(
        this, &UMyLockOnComponent::HandleTargetingComplete);

    TargetingSubsystem->StartAsyncTargetingRequestWithHandle(ActiveTargetingHandle, Delegate);
}

void UMyLockOnComponent::HandleTargetingComplete(FTargetingRequestHandle TargetingHandle)
{
    UTargetingSubsystem* TargetingSubsystem = UTargetingSubsystem::Get(GetWorld());
    if (!TargetingSubsystem)
    {
        return;
    }

    TArray<AActor*> Candidates;
    TargetingSubsystem->GetTargetingResultsActors(TargetingHandle, Candidates);
    // 更新 UI 或当前最佳锁定目标（Candidates[0]）
}

void UMyLockOnComponent::StopContinuousScan()
{
    if (ActiveTargetingHandle.IsValid())
    {
        if (UTargetingSubsystem* TargetingSubsystem = UTargetingSubsystem::Get(GetWorld()))
        {
            // 自动调用当前执行中 Task 的 CancelAsync() 并释放 Handle
            TargetingSubsystem->RemoveAsyncTargetingRequestWithHandle(ActiveTargetingHandle);
        }
        else
        {
            UTargetingSubsystem::ReleaseTargetRequestHandle(ActiveTargetingHandle);
        }
    }
}

void UMyLockOnComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    StopContinuousScan();
    Super::EndPlay(EndPlayReason);
}
```

---

<a id="recipe-3-filter"></a>
## [Code] 3. 自定义 C++ Filter Task（按 GameplayTag 过滤）

[Code] 继承 `UTargetingFilterTask_BasicFilterTemplate`，只需覆写 `ShouldFilterTarget`（返回 `true` 表示剔除）。

```cpp
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"
#include "TargetingFilterTask_GameplayTags.generated.h"

UCLASS(Blueprintable)
class UTargetingFilterTask_GameplayTags : public UTargetingFilterTask_BasicFilterTemplate
{
    GENERATED_BODY()

protected:
    virtual bool ShouldFilterTarget(
        const FTargetingRequestHandle& TargetingHandle,
        const FTargetingDefaultResultData& TargetData) const override;

    /** 目标必须拥有这些标签（为空则不限制） */
    UPROPERTY(EditAnywhere, Category = "Targeting Filter | Tags")
    FGameplayTagContainer RequiredTags;

    /** 目标若拥有任意一个此标签则被剔除 */
    UPROPERTY(EditAnywhere, Category = "Targeting Filter | Tags")
    FGameplayTagContainer BlockedTags;
};

// TargetingFilterTask_GameplayTags.cpp
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"

bool UTargetingFilterTask_GameplayTags::ShouldFilterTarget(
    const FTargetingRequestHandle& TargetingHandle,
    const FTargetingDefaultResultData& TargetData) const
{
    AActor* TargetActor = TargetData.HitResult.GetActor();
    if (!TargetActor)
    {
        return true;
    }

    const UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(TargetActor);
    if (!ASC)
    {
        return !RequiredTags.IsEmpty();
    }

    if (!BlockedTags.IsEmpty() && ASC->HasAnyMatchingGameplayTags(BlockedTags))
    {
        return true;
    }

    if (!RequiredTags.IsEmpty() && !ASC->HasAllMatchingGameplayTags(RequiredTags))
    {
        return true;
    }

    return false;
}
```

---

<a id="recipe-4-sort"></a>
## [Code] 4. 自定义 C++ Sort Task（按视锥夹角打分，确保非负）

[Code] 继承 `UTargetingSortTask_Base`。**核心约束：`GetScoreForTarget` 必须返回非负数（≥ 0）**，避免 `HighestScore == 0` 导致归一化失效。

```cpp
#pragma once

#include "CoreMinimal.h"
#include "Tasks/TargetingSortTask_Base.h"
#include "TargetingSortTask_ViewAngle.generated.h"

/** 按与视角的夹角排序（bAscending = true 时夹角越小越靠前） */
UCLASS(Blueprintable)
class UTargetingSortTask_ViewAngle : public UTargetingSortTask_Base
{
    GENERATED_BODY()

protected:
    virtual float GetScoreForTarget(
        const FTargetingRequestHandle& TargetingHandle,
        const FTargetingDefaultResultData& TargetData) const override
    {
        const FTargetingSourceContext* SourceContext = FTargetingSourceContext::Find(TargetingHandle);
        const AActor* TargetActor = TargetData.HitResult.GetActor();
        if (!SourceContext || !SourceContext->SourceActor || !TargetActor)
        {
            return 180.0f;
        }

        const AActor* SourceActor = SourceContext->SourceActor;
        FVector ViewDir = SourceActor->GetActorForwardVector();
        if (const APawn* Pawn = Cast<APawn>(SourceActor))
        {
            ViewDir = Pawn->GetControlRotation().Vector();
        }

        const FVector ToTarget = (TargetActor->GetActorLocation() - SourceActor->GetActorLocation()).GetSafeNormal();
        const float Dot = FMath::Clamp(FVector::DotProduct(ViewDir, ToTarget), -1.0f, 1.0f);

        // 返回 [0, 180] 的非负角度值，保证 HighestScore > 0
        return FMath::RadiansToDegrees(FMath::Acos(Dot));
    }
};
```

---

<a id="recipe-5-async-selection"></a>
## [Code] 5. 自定义 C++ 异步 Selection Task（含 CancelAsync）

[Code] 若 Task 需要发起异步物理查询或跨帧处理，必须严格遵循 `Executing` → 异步回调 → `Completed` 状态机，并把挂起句柄存在 DataStore 中而非 Task 成员变量里。

```cpp
// MyAsyncTraceTaskData.h
#pragma once
#include "WorldCollision.h"
#include "Types/TargetingSystemDataStores.h"

struct FMyAsyncTaskState
{
    FTraceHandle TraceHandle;
    bool bCancelled = false;
};
DECLARE_TARGETING_DATA_STORE(FMyAsyncTaskState)

// MyAsyncTraceTaskData.cpp
DEFINE_TARGETING_DATA_STORE(FMyAsyncTaskState)

// TargetingSelectionTask_CustomAsync.cpp
void UTargetingSelectionTask_CustomAsync::Execute(const FTargetingRequestHandle& TargetingHandle) const
{
    Super::Execute(TargetingHandle);
    SetTaskAsyncState(TargetingHandle, ETargetingTaskAsyncState::Executing);

    UWorld* World = GetSourceContextWorld(TargetingHandle);
    const FTargetingSourceContext* SourceContext = FTargetingSourceContext::Find(TargetingHandle);
    if (!World || !SourceContext || !SourceContext->SourceActor)
    {
        SetTaskAsyncState(TargetingHandle, ETargetingTaskAsyncState::Completed);
        return;
    }

    const FVector Start = SourceContext->SourceActor->GetActorLocation();
    const FVector End = Start + SourceContext->SourceActor->GetActorForwardVector() * 1000.f;

    if (IsAsyncTargetingRequest(TargetingHandle))
    {
        FMyAsyncTaskState& State = UE::TargetingSystem::TTargetingDataStore<FMyAsyncTaskState>::FindOrAdd(TargetingHandle);
        State.bCancelled = false;

        FTraceDelegate Delegate = FTraceDelegate::CreateUObject(
            this, &UTargetingSelectionTask_CustomAsync::HandleAsyncComplete, TargetingHandle);

        FCollisionQueryParams Params(SCENE_QUERY_STAT(CustomAsyncTargeting), false, SourceContext->SourceActor);
        State.TraceHandle = World->AsyncLineTraceByChannel(
            EAsyncTraceType::Multi, Start, End, ECC_Pawn, Params, FCollisionResponseParams::DefaultResponseParam, &Delegate);
    }
    else
    {
        TArray<FHitResult> Hits;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(CustomSyncTargeting), false, SourceContext->SourceActor);
        World->LineTraceMultiByChannel(Hits, Start, End, ECC_Pawn, Params);
        StoreHits(TargetingHandle, Hits);
        SetTaskAsyncState(TargetingHandle, ETargetingTaskAsyncState::Completed);
    }
}

void UTargetingSelectionTask_CustomAsync::HandleAsyncComplete(
    const FTraceHandle& InTraceHandle,
    FTraceDatum& InTraceDatum,
    FTargetingRequestHandle TargetingHandle) const
{
    if (const FMyAsyncTaskState* State = UE::TargetingSystem::TTargetingDataStore<FMyAsyncTaskState>::Find(TargetingHandle))
    {
        if (State->bCancelled)
        {
            return;
        }
    }

    if (TargetingHandle.IsValid())
    {
        StoreHits(TargetingHandle, InTraceDatum.OutHits);
    }
    SetTaskAsyncState(TargetingHandle, ETargetingTaskAsyncState::Completed);
}

void UTargetingSelectionTask_CustomAsync::CancelAsync() const
{
    // 注意：CancelAsync() 无 TargetingHandle 参数，
    // 若需精确区分取消的 Handle，可结合 RemoveAsyncTargetingRequestWithHandle 释放 DataStore，
    // 回调中 Find(TargetingHandle) 返回 nullptr 即可判定已取消。
}
```

---

<a id="recipe-6-datastore"></a>
## 6. 自定义 DataStore（安全传递跨 Task 上下文）

在发起请求前注入自定义参数（如技能等级、扇形角度、阵营 ID），供后续多个 Task 读取。

```cpp
// MyTargetingParams.h
#pragma once
#include "CoreMinimal.h"
#include "Types/TargetingSystemDataStores.h"

struct FMyAbilityTargetingParams
{
    float SkillRangeMultiplier = 1.0f;
    float ConeHalfAngleDeg = 45.0f;
    // 异步请求下请使用 TWeakObjectPtr，避免 DataStore 不被 AddReferencedObjects 追踪导致悬空
    TWeakObjectPtr<AActor> PriorityTarget;
};

DECLARE_TARGETING_DATA_STORE(FMyAbilityTargetingParams)

// MyTargetingParams.cpp
DEFINE_TARGETING_DATA_STORE(FMyAbilityTargetingParams)

// 调用方写入：
FTargetingRequestHandle Handle = UTargetingSubsystem::MakeTargetRequestHandle(Preset, SourceContext);
FMyAbilityTargetingParams& Params = UE::TargetingSystem::TTargetingDataStore<FMyAbilityTargetingParams>::FindOrAdd(Handle);
Params.SkillRangeMultiplier = 1.5f;
Params.ConeHalfAngleDeg = 60.0f;

// Task 内部读取：
if (const FMyAbilityTargetingParams* Params = UE::TargetingSystem::TTargetingDataStore<FMyAbilityTargetingParams>::Find(TargetingHandle))
{
    const float EffectiveRange = BaseRange * Params->SkillRangeMultiplier;
}
```

---

<a id="recipe-7-gas"></a>
## [Code] 7. 在 GAS GameplayAbility 中使用 TargetingSystem

```cpp
#include "AbilityTasks/AbilityTask_PerformTargeting.h"
#include "TargetingSystem/TargetingSubsystem.h"

void UGA_MeleeSweep::ActivateAbility(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo* ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const FGameplayEventData* TriggerEventData)
{
    if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
    {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    UAbilityTask_PerformTargeting* TargetingTask =
        UAbilityTask_PerformTargeting::PerformTargetingRequest(this, MeleeTargetingPreset, /*bAllowAsync=*/ false);

    if (!TargetingTask)
    {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    TargetingTask->OnTargetReady.AddDynamic(this, &UGA_MeleeSweep::OnTargetingReady);
    TargetingTask->ReadyForActivation();
}

void UGA_MeleeSweep::OnTargetingReady(FTargetingRequestHandle TargetingRequestHandle)
{
    UTargetingSubsystem* TargetingSubsystem = UTargetingSubsystem::Get(GetWorld());
    if (TargetingSubsystem)
    {
        TArray<FHitResult> HitResults;
        TargetingSubsystem->GetTargetingResults(TargetingRequestHandle, HitResults);

        // 打包为 GAS TargetData 并应用 GameplayEffect
        FGameplayAbilityTargetDataHandle TargetDataHandle;
        for (const FHitResult& Hit : HitResults)
        {
            TargetDataHandle.Add(new FGameplayAbilityTargetData_SingleTargetHit(Hit));
        }

        if (TargetDataHandle.Num() > 0 && DamageEffectClass)
        {
            FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(DamageEffectClass, GetAbilityLevel());
            ApplyGameplayEffectSpecToTarget(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, SpecHandle, TargetDataHandle);
        }
    }

    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}
```

---

<a id="recipe-8-preseed"></a>
## 8. 预注入初始目标列表仅执行过滤与排序

已有候选 Actor（如来自感知系统、房间 Actor 列表或技能缓存），跳过 Selection 直接走 Filter/Sort Preset：

```cpp
void FilterExistingCandidates(
    AActor* SourceActor,
    const UTargetingPreset* FilterOnlyPreset,
    const TArray<AActor*>& CandidateActors,
    TArray<AActor*>& OutSortedTargets)
{
    OutSortedTargets.Reset();
    UTargetingSubsystem* TargetingSubsystem = SourceActor ? UTargetingSubsystem::Get(SourceActor->GetWorld()) : nullptr;
    if (!TargetingSubsystem || !FilterOnlyPreset)
    {
        return;
    }

    FTargetingSourceContext SourceContext;
    SourceContext.SourceActor = SourceActor;

    FTargetingRequestHandle Handle = UTargetingSubsystem::MakeTargetRequestHandle(FilterOnlyPreset, SourceContext);

    // 预注入候选目标
    FTargetingDefaultResultsSet& ResultsSet = FTargetingDefaultResultsSet::FindOrAdd(Handle);
    ResultsSet.TargetResults.Reserve(CandidateActors.Num());
    for (AActor* Candidate : CandidateActors)
    {
        if (!Candidate)
        {
            continue;
        }
        FTargetingDefaultResultData& Entry = ResultsSet.TargetResults.AddDefaulted_GetRef();
        Entry.HitResult.HitObjectHandle = FActorInstanceHandle(Candidate);
        Entry.HitResult.Location = Candidate->GetActorLocation();
    }

    FTargetingImmediateTaskData::FindOrAdd(Handle).bReleaseOnCompletion = true;

    TargetingSubsystem->ExecuteTargetingRequestWithHandle(
        Handle,
        FTargetingRequestDelegate::CreateLambda([TargetingSubsystem, &OutSortedTargets](FTargetingRequestHandle CompletedHandle)
        {
            TargetingSubsystem->GetTargetingResultsActors(CompletedHandle, OutSortedTargets);
        }));
}
```
