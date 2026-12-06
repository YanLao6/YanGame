#include "Throw/MoverContextualAnimSceneActorComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MotionWarpingComponent.h"
#include "MoverComponent.h"
#include "MoverTypes.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverContextualAnimSceneActorComponent)

namespace
{
	constexpr double                       ReplicatedSceneWaitTimeoutSeconds = 1.0;
	constexpr float                        ReplicatedScenePollIntervalSeconds = 0.001f;
	constexpr FTimerManagerTimerParameters ReplicatedSceneTimerParameters{.bLoop = true, .bMaxOncePerFrame = true};
}

FName UMoverContextualSceneModeDataAsset::GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	FName ModeName = DefaultSceneMovementModeName;
	if (InSceneAsset)
	{
		if (const FContextualSceneRoleModeMap* FoundMap = SceneMovementModes.Find(InSceneAsset))
		{
			if (const FName MappedMode = FoundMap->GetModeNameForRole(Role); !MappedMode.IsNone())
			{
				ModeName = MappedMode;
			}
		}
	}
	return FContextualSceneMovementState::GetEffectiveModeName(ModeName);
}

UMoverContextualAnimSceneActorComponent::UMoverContextualAnimSceneActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bWantsInitializeComponent = true;
}

void UMoverContextualAnimSceneActorComponent::InitializeComponent()
{
	Super::InitializeComponent();

	UMoverComponent* Mover = GetOwner() ? GetOwner()->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!Mover || !GetWorld() || !GetWorld()->IsGameWorld())
	{
		return;
	}

	SceneMover = Mover;
	Mover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnMoverPostFinalize);
}

void UMoverContextualAnimSceneActorComponent::UninitializeComponent()
{
	if (UMoverComponent* Mover = SceneMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnMoverPostFinalize);
	}
	SceneMover.Reset();
	Super::UninitializeComponent();
}

void UMoverContextualAnimSceneActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
	}

	if (PendingAlignmentSceneId != 0)
	{
		const uint32 PendingId = PendingAlignmentSceneId;
		PendingAlignmentSceneId = 0;
		ReleaseSceneMovement(PendingId);
	}

	ReleaseSceneMovement(Bindings.GetID());
	CancelMoverRootMotion();
	Super::EndPlay(EndPlayReason);
}

void UMoverContextualAnimSceneActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UMoverContextualAnimSceneActorComponent, ReplicatedAlignedSceneId);
}

FName UMoverContextualAnimSceneActorComponent::GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	if (SceneModeData)
	{
		return SceneModeData->GetMovementModeNameForScene(InSceneAsset, Role);
	}
	return UContextualSceneMovementMode::ModeName;
}

bool UMoverContextualAnimSceneActorComponent::CanEnterAlignedScene(const UContextualAnimSceneAsset* InSceneAsset, const FName Role) const
{
	const AActor*          OwnerActor     = GetOwner();
	const UMoverComponent* Mover          = SceneMover.Get();
	const FName            TargetModeName = GetMovementModeNameForScene(InSceneAsset, Role);
	return IsValid(OwnerActor) && Mover && Mover->IsBackendAsync()
	       && Mover->GetUpdatedComponent() == OwnerActor->GetRootComponent()
	       && Mover->MovementModes.Contains(TargetModeName)
	       && Mover->GetMovementModeName() != TargetModeName
	       && !FContextualSceneMovementState::IsInSceneMode(Mover->GetSyncState())
	       && !IsBeingDestroyed() && !IsInActiveScene() && PendingAlignmentSceneId == 0;
}

bool UMoverContextualAnimSceneActorComponent::BeginAlignedScenePreparation(
	const uint32      SceneId,
	const FName       ModeName,
	const FTransform& TargetTransform,
	const float       DurationSeconds,
	const float       SchedulingDelaySeconds)
{
	const AActor*    OwnerActor = GetOwner();
	UMoverComponent* Mover      = SceneMover.Get();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !Mover || SceneId == 0 || PendingAlignmentSceneId != 0)
	{
		return false;
	}

	FContextualSceneAlignmentEffect Effect;
	Effect.RequestId      = SceneId;
	Effect.DurationMs     = DurationSeconds * 1000.f;
	Effect.ModeName       = ModeName;
	Effect.TargetLocation = TargetTransform.GetLocation();
	Effect.TargetRotation = TargetTransform.Rotator();
	if (!UE::YanMover::ContextualScene::SubmitAlignmentEffect(*Mover, Effect, SchedulingDelaySeconds))
	{
		UE_LOGF(LogContextualAnim, Warning, "UMoverContextualAnimSceneActorComponent::BeginAlignedScenePreparation failed to submit effect. Actor=%ls SceneId=%u",
			*GetNameSafe(OwnerActor), SceneId);
		return false;
	}

	PendingAlignmentSceneId = SceneId;
	return true;
}

void UMoverContextualAnimSceneActorComponent::CancelAlignedScenePreparation(const uint32 SceneId)
{
	if (SceneId == 0)
	{
		return;
	}

	if (PendingAlignmentSceneId == SceneId)
	{
		PendingAlignmentSceneId = 0;
	}
	ReleaseSceneMovement(SceneId);
}

bool UMoverContextualAnimSceneActorComponent::IsAlignedForScene(const uint32 SceneId) const
{
	return UE::YanMover::ContextualScene::IsAlignedToScene(SceneMover.Get(), SceneId);
}

bool UMoverContextualAnimSceneActorComponent::StartPreparedContextualAnimScene(const FContextualAnimSceneBindings& InBindings)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor) || !OwnerActor->HasAuthority() || !InBindings.IsValid())
	{
		return false;
	}

	const uint32 SceneId = InBindings.GetID();
	for (const FContextualAnimSceneBinding& Binding : InBindings.GetBindings())
	{
		if (auto* Comp = Cast<ThisClass>(Binding.GetSceneActorComponent()); Comp && Comp->PendingAlignmentSceneId == SceneId)
		{
			Comp->PendingAlignmentSceneId = 0;
		}
	}

	ReplicatedAlignedSceneId = static_cast<uint8>(SceneId);
	if (StartContextualAnimScene(InBindings))
	{
		return true;
	}

	ReplicatedAlignedSceneId = 0;
	UE_LOGF(LogContextualAnim, Warning, "UMoverContextualAnimSceneActorComponent::StartPreparedContextualAnimScene failed to start CAS. Actor=%ls SceneId=%u",
		*GetNameSafe(OwnerActor), SceneId);
	return false;
}

void UMoverContextualAnimSceneActorComponent::OnMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext&)
{
	if (FContextualSceneMovementState::IsInSceneMode(SyncState))
	{
		return;
	}

	// 观察到仿真已离开场景模式后，让仍停在零播放速率的蒙太奇继续推进。
	if (bHasQueuedMoverRootMotion && bAsyncSimDrivenMontageActive && OwnerAnimInstance.IsValid())
	{
		const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
		const UAnimMontage*                Montage = Binding && Binding->IsAnimationLoaded() ? Cast<UAnimMontage>(Binding->GetAnimation()) : nullptr;
		if (FAnimMontageInstance* Instance = Montage ? OwnerAnimInstance->GetActiveInstanceForMontage(Montage) : nullptr;
			Instance && FMath::IsNearlyZero(Instance->GetPlayRate()))
		{
			Instance->SetPlayRate(1.f);
		}
	}
}

void UMoverContextualAnimSceneActorComponent::OnRep_Bindings()
{
	if (!RepBindings.IsValid() || !RepBindings.Bindings.IsValid() || RepBindings.Bindings.GetID() != ReplicatedAlignedSceneId)
	{
		Super::OnRep_Bindings();
		return;
	}

	// CAS 绑定可能先于本地物理落位到达，等待参与方仿真一致后再播放。
	if (UWorld* World = GetWorld())
	{
		ReplicatedSceneDeadline = World->GetTimeSeconds() + ReplicatedSceneWaitTimeoutSeconds;
		World->GetTimerManager().SetTimer(ReplicatedSceneWaitTimer, this, &ThisClass::TryPlayReplicatedScene, ReplicatedScenePollIntervalSeconds, ReplicatedSceneTimerParameters);
		TryPlayReplicatedScene();
	}
}

void UMoverContextualAnimSceneActorComponent::TryPlayReplicatedScene()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const uint32 SceneId = RepBindings.Bindings.GetID();
	for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings.GetBindings())
	{
		const auto* Component = Cast<ThisClass>(Binding.GetSceneActorComponent());
		if (!Component || !Component->IsAlignedForScene(SceneId))
		{
			if (World->GetTimeSeconds() >= ReplicatedSceneDeadline)
			{
				World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
				UE_LOGF(LogContextualAnim, Warning, "UMoverContextualAnimSceneActorComponent::TryPlayReplicatedScene timed out waiting for alignment. Actor=%ls SceneId=%u",
					*GetNameSafe(GetOwner()), SceneId);
			}
			return;
		}
	}

	// 先停轮询再交给 CAS 播放，避免回调重入时重复处理同一份绑定。
	World->GetTimerManager().ClearTimer(ReplicatedSceneWaitTimer);
	Super::OnRep_Bindings();
}

void UMoverContextualAnimSceneActorComponent::SetupMoverRootMotionForCurrentBinding()
{
	bAsyncSimDrivenMontageActive = false;

	AActor*          OwnerActor = GetOwner();
	UMoverComponent* MoverComp  = SceneMover.Get();
	if (!MoverComp && OwnerActor)
	{
		MoverComp = OwnerActor->FindComponentByClass<UMoverComponent>();
	}
	if (!MoverComp || !MoverComp->IsBackendAsync())
	{
		return;
	}

	CancelMoverRootMotion();

	const FContextualAnimSceneBinding* Binding             = Bindings.FindBindingByActor(OwnerActor);
	UAnimSequenceBase*                 Animation           = (Binding && Binding->IsAnimationLoaded()) ? Binding->GetAnimation() : nullptr;
	UAnimMontage*                      AnimMontage         = Cast<UAnimMontage>(Animation);
	const bool                         bUseMoverRootMotion = AnimMontage && AnimMontage->HasRootMotion() && !FMath::IsNearlyZero(AnimMontage->RateScale);

	if (!bUseMoverRootMotion || !OwnerAnimInstance.IsValid())
	{
		return;
	}

	FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveInstanceForMontage(AnimMontage);
	if (!MontageInstance)
	{
		return;
	}

	bAsyncSimDrivenMontageActive = true;
	// 异步 Mover 由仿真线程通过 FlushMontageStates 驱动蒙太奇时间轴并锁定 PlayRate=0，
	// 关闭 CAS 的 MontageSync_Follow 以避免与仿真时间轴互相覆盖。
	MontageInstance->MontageSync_StopFollowing();
	MontageInstance->MontageSync_StopLeading();

	// 禁用动画自身对网格体的 Root Motion 消费，改由 Mover 的 LayeredMove 统一驱动胶囊体。
	MontageInstance->PushDisableRootMotion();

	if (OwnerActor && OwnerActor->HasAuthority())
	{
		float DelaySeconds    = 0.f;
		bool  bUsesSimDriven  = false;
		if (UE::YanMover::ContextualScene::QueueSimDrivenAnimRootMotion(*MoverComp, *AnimMontage, MontageInstance->GetPosition(), DelaySeconds, bUsesSimDriven))
		{
			bHasQueuedMoverRootMotion = true;

			static const IConsoleVariable* AsyncMontageSimMaster = IConsoleManager::Get().FindConsoleVariable(TEXT("mover.anim.AsyncMontageSimMaster"));
			if (DelaySeconds > 0.f && bUsesSimDriven && AsyncMontageSimMaster && AsyncMontageSimMaster->GetBool()
			    && IsAlignedForScene(Bindings.GetID()))
			{
				// 保持提交时的动画位姿，直到物理帧开始推进同一时间轴。
				MontageInstance->SetPlayRate(0.f);
			}
		}
	}
}

void UMoverContextualAnimSceneActorComponent::CancelMoverRootMotion()
{
	bAsyncSimDrivenMontageActive = false;
	if (!bHasQueuedMoverRootMotion)
	{
		return;
	}

	bHasQueuedMoverRootMotion = false;
	if (UMoverComponent* MoverComp = SceneMover.Get())
	{
		MoverComp->CancelFeaturesWithTag(Mover_AnimRootMotion_Montage, /* bRequireExactMatch= */ false);
	}
}

void UMoverContextualAnimSceneActorComponent::ReleaseSceneMovement(const uint32 SceneId)
{
	const AActor*    OwnerActor = GetOwner();
	UMoverComponent* Mover      = SceneMover.Get();
	if (SceneId != 0 && Mover && OwnerActor && OwnerActor->HasAuthority())
	{
		FContextualSceneAlignmentEffect Effect;
		Effect.RequestId = SceneId;
		UE::YanMover::ContextualScene::SubmitAlignmentEffect(*Mover, Effect);
	}
}

void UMoverContextualAnimSceneActorComponent::OnTickPose(USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion)
{
	Super::OnTickPose(SkinnedMeshComponent, DeltaTime, bNeedsValidRootMotion);

	if (bAsyncSimDrivenMontageActive && OwnerAnimInstance.IsValid())
	{
		if (FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveMontageInstance())
		{
			if (MontageInstance->GetMontageSyncLeader() != nullptr)
			{
				MontageInstance->MontageSync_StopFollowing();
			}
		}
	}
}

void UMoverContextualAnimSceneActorComponent::AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// 基类在 PlayAnimation_Internal 之后立即调用本虚函数，借此时机将蒙太奇 RootMotion 移交给异步 Mover。
	SetupMoverRootMotionForCurrentBinding();

	// 基类通过 Cast<ACharacter>(GetOwner()) 查找 UMotionWarpingComponent，Mover Pawn 非 ACharacter 故需自行更新。
	AActor*                  OwnerActor     = GetOwner();
	UMotionWarpingComponent* MotionWarpComp = OwnerActor ? OwnerActor->FindComponentByClass<UMotionWarpingComponent>() : nullptr;
	if (!MotionWarpComp)
	{
		return;
	}

	MotionWarpComp->RemoveAllWarpTargets();

	const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(OwnerActor);
	if (!Binding)
	{
		return;
	}

	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	if (const UAnimSequenceBase* Animation = WarpPoints.IsEmpty() ? nullptr : Binding->GetAnimation(); Asset && Animation)
	{
		for (const FContextualAnimWarpPoint& WarpPoint : WarpPoints)
		{
			if (WarpPoint.Name.IsNone())
			{
				continue;
			}

			float StartTime = 0.f;
			float EndTime   = 0.f;
			UContextualAnimUtilities::GetStartAndEndTimeForWarpSection(Animation, WarpPoint.Name, StartTime, EndTime);
			const FTransform RelativeToWarpPoint = Asset->GetAlignmentTransform(*Binding, Bindings, WarpPoint.Name, EndTime);
			MotionWarpComp->AddOrUpdateWarpTargetFromTransform(WarpPoint.Name, RelativeToWarpPoint * WarpPoint.Transform);
			WarpTargetNamesCache.AddUnique(WarpPoint.Name);
		}
	}

	// 外部目标最后写入，允许覆盖当前角色的同名资产目标。
	const FName Role = Bindings.GetRoleFromBinding(*Binding);
	for (const FContextualAnimWarpTarget& WarpTarget : ExternalWarpTargets)
	{
		if (WarpTarget.Role == Role)
		{
			MotionWarpComp->AddOrUpdateWarpTargetFromTransform(
				WarpTarget.TargetName,
				FTransform(WarpTarget.TargetRotation, WarpTarget.TargetLocation));
			WarpTargetNamesCache.AddUnique(WarpTarget.TargetName);
		}
	}
}

void UMoverContextualAnimSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	CancelMoverRootMotion();
	ReleaseSceneMovement(Bindings.GetID());
	Super::OnLeaveScene(Binding);
}
