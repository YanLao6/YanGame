#include "RollbackInteraction/RollbackInteractionComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameplayEffect.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "Net/UnrealNetwork.h"
#include "PairedMovement/PairedSceneActorComponent.h"
#include "UObject/ObjectKey.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RollbackInteractionComponent)

DEFINE_LOG_CATEGORY_STATIC(LogRollbackInteractionComp, Log, All);

namespace
{
	// 仅游戏线程访问：按 UWorld 分配权威稳定 CombatantId 并登记组件，支持同进程多端 PIE。
	TMap<TObjectKey<const UWorld>, uint32> GNextCombatantIdByWorld;
	TMap<TObjectKey<const UWorld>, TMap<uint32, TWeakObjectPtr<URollbackInteractionComponent>>> GCombatantsByWorld;

	void CollectSoftMontagePathsFromScene(const UContextualAnimSceneAsset* SceneAsset, TArray<FSoftObjectPath>& OutPaths)
	{
		if (!IsValid(SceneAsset))
		{
			return;
		}
		SceneAsset->ForEachAnimTrack([&OutPaths](const FContextualAnimTrack& Track)
		{
			if (!Track.GetSoftAnimation().IsNull())
			{
				OutPaths.AddUnique(Track.GetSoftAnimation().ToSoftObjectPath());
			}
			return UE::ContextualAnim::EForEachResult::Continue;
		});
	}

	bool FindPrimaryAndSecondaryTracks(
		const UContextualAnimSceneAsset& SceneAsset,
		FContextualAnimTrack& OutPrimaryTrack,
		FContextualAnimTrack& OutSecondaryTrack)
	{
		const FName PrimaryRole = SceneAsset.GetPrimaryRole();
		bool bFoundPrimary = false;
		bool bFoundSecondary = false;

		SceneAsset.ForEachAnimTrack([&](const FContextualAnimTrack& Track)
		{
			if (Track.Role == PrimaryRole && !bFoundPrimary)
			{
				OutPrimaryTrack = Track;
				bFoundPrimary = true;
			}
			else if (Track.Role != PrimaryRole && !bFoundSecondary)
			{
				OutSecondaryTrack = Track;
				bFoundSecondary = true;
			}
			return (bFoundPrimary && bFoundSecondary)
				? UE::ContextualAnim::EForEachResult::Break
				: UE::ContextualAnim::EForEachResult::Continue;
		});

		return bFoundPrimary && bFoundSecondary;
	}

	UAnimSequenceBase* LoadTrackAnimation(const FContextualAnimTrack& Track)
	{
		UAnimSequenceBase* Anim = Track.Animation;
		if (!IsValid(Anim))
		{
			Anim = Track.GetSoftAnimation().LoadSynchronous();
		}
		return Anim;
	}

	FTransform SampleTrackActorTransformInScene(
		const FContextualAnimTrack& Track,
		const UAnimSequenceBase* Anim,
		const float TrackPosSeconds,
		const FTransform& InvMeshToActor)
	{
		FTransform RootInMesh = FTransform::Identity;
		if (IsValid(Anim))
		{
			const float PlayLen = Anim->GetPlayLength();
			const float SafePos = (PlayLen > 0.002f)
				? FMath::Clamp(TrackPosSeconds, 0.0f, PlayLen - 0.001f)
				: 0.0f;
			RootInMesh = UContextualAnimUtilities::ExtractRootTransformFromAnimation(Anim, SafePos);
		}
		return InvMeshToActor * (RootInMesh * Track.MeshToScene);
	}
}

URollbackInteractionComponent::URollbackInteractionComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
	SetIsReplicatedByDefault(true);
}

void URollbackInteractionComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(URollbackInteractionComponent, CombatantId);
}

void URollbackInteractionComponent::BeginPlay()
{
	Super::BeginPlay();

	if (AActor* Owner = GetOwner(); IsValid(Owner) && Owner->HasAuthority() && CombatantId == 0)
	{
		if (const UWorld* World = GetWorld())
		{
			uint32& Counter = GNextCombatantIdByWorld.FindOrAdd(TObjectKey<const UWorld>(World));
			++Counter;
			if (Counter == 0)
			{
				++Counter;
			}
			CombatantId = Counter;
			Owner->ForceNetUpdate();
			UE_LOGF(LogRollbackInteractionComp, Log,
				"URollbackInteractionComponent::BeginPlay assigned CombatantId=%u Actor=%ls",
				CombatantId,
				*GetNameSafe(Owner));
		}
	}

	RegisterCombatantComponent_GameThread();
	PreloadActionSceneAnimations();
}

void URollbackInteractionComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	PopCameraShot();
	StopPresentation();
	RestoreBaseMeshTransformImmediate();
	ReleasePreloadedAnimations();
	UnregisterCombatantComponent_GameThread();
	Super::EndPlay(EndPlayReason);
}

void URollbackInteractionComponent::TickComponent(const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateVisualMeshTilt(DeltaTime);
}

void URollbackInteractionComponent::RegisterCombatantComponent_GameThread()
{
	check(IsInGameThread());
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || CombatantId == 0)
	{
		return;
	}
	GCombatantsByWorld.FindOrAdd(TObjectKey<const UWorld>(World)).Add(CombatantId, this);
}

void URollbackInteractionComponent::UnregisterCombatantComponent_GameThread()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const TObjectKey<const UWorld> WorldKey(World);
	if (TMap<uint32, TWeakObjectPtr<URollbackInteractionComponent>>* WorldMap = GCombatantsByWorld.Find(WorldKey))
	{
		for (auto It = WorldMap->CreateIterator(); It; ++It)
		{
			if (!It.Value().IsValid() || It.Value().Get() == this)
			{
				It.RemoveCurrent();
			}
		}
		if (WorldMap->IsEmpty())
		{
			GCombatantsByWorld.Remove(WorldKey);
			GNextCombatantIdByWorld.Remove(WorldKey);
		}
	}
}

AActor* URollbackInteractionComponent::FindActorByCombatantId_GameThread(const UWorld* World, const uint32 InCombatantId)
{
	check(IsInGameThread());
	if (!World || InCombatantId == 0)
	{
		return nullptr;
	}
	if (const TMap<uint32, TWeakObjectPtr<URollbackInteractionComponent>>* WorldMap = GCombatantsByWorld.Find(TObjectKey<const UWorld>(World)))
	{
		if (const TWeakObjectPtr<URollbackInteractionComponent>* Found = WorldMap->Find(InCombatantId))
		{
			if (const URollbackInteractionComponent* Comp = Found->Get())
			{
				return Comp->GetOwner();
			}
		}
	}
	return nullptr;
}

void URollbackInteractionComponent::PreloadActionSceneAnimations()
{
	TArray<FSoftObjectPath> Paths;
	for (const FRollbackInteractionActionConfig& Config : ActionConfigs)
	{
		CollectSoftMontagePathsFromScene(Config.BaseSceneAsset, Paths);
		CollectSoftMontagePathsFromScene(Config.LeftWallSceneAsset, Paths);
		CollectSoftMontagePathsFromScene(Config.RightWallSceneAsset, Paths);
		CollectSoftMontagePathsFromScene(Config.LeftWallFinishSceneAsset, Paths);
		CollectSoftMontagePathsFromScene(Config.RightWallFinishSceneAsset, Paths);
	}
	if (!Paths.IsEmpty())
	{
		PreloadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	}
}

void URollbackInteractionComponent::ReleasePreloadedAnimations()
{
	if (PreloadHandle.IsValid())
	{
		PreloadHandle->ReleaseHandle();
		PreloadHandle.Reset();
	}
}

void URollbackInteractionComponent::RequestActionPress(const uint8 ActionSlot)
{
	check(IsInGameThread());
	++PressSequence;
	if (PressSequence == 0)
	{
		++PressSequence;
	}
	LastPressedActionSlot = ActionSlot;
	if (ActionSlot < 8)
	{
		HoldMask |= static_cast<uint8>(1u << ActionSlot);
	}

	UE_LOGF(LogRollbackInteractionComp, Log,
		"URollbackInteractionComponent::RequestActionPress Actor=%ls Role=%d CombatantId=%u Slot=%u Seq=%u HoldMask=0x%02x",
		*GetNameSafe(GetOwner()),
		GetOwner() ? static_cast<int32>(GetOwner()->GetLocalRole()) : -1,
		CombatantId,
		ActionSlot,
		PressSequence,
		HoldMask);
}

void URollbackInteractionComponent::RequestActionRelease(const uint8 ActionSlot)
{
	check(IsInGameThread());
	if (ActionSlot < 8)
	{
		HoldMask &= static_cast<uint8>(~(1u << ActionSlot));
	}

	UE_LOGF(LogRollbackInteractionComp, Log,
		"URollbackInteractionComponent::RequestActionRelease Actor=%ls Role=%d CombatantId=%u Slot=%u HoldMask=0x%02x",
		*GetNameSafe(GetOwner()),
		GetOwner() ? static_cast<int32>(GetOwner()->GetLocalRole()) : -1,
		CombatantId,
		ActionSlot,
		HoldMask);
}

void URollbackInteractionComponent::WriteInteractionInput(FMoverInputCmdContext& InputCmd) const
{
	FRollbackInteractionInputs& Payload = InputCmd.InputCollection.FindOrAddMutableDataByType<FRollbackInteractionInputs>();
	Payload.PressSequence = PressSequence;
	Payload.ActionSlot = LastPressedActionSlot;
	Payload.HoldMask = HoldMask;
}

void URollbackInteractionComponent::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	WriteInteractionInput(InputCmdResult);
}

TSharedPtr<const FRollbackInteractionTrajectory> URollbackInteractionComponent::BakeTrajectoryFromSceneAsset(
	const UContextualAnimSceneAsset& SceneAsset,
	const FTransform& MeshToActor,
	const float SampleRateHz)
{
	FContextualAnimTrack PrimaryTrack;
	FContextualAnimTrack SecondaryTrack;
	if (!FindPrimaryAndSecondaryTracks(SceneAsset, PrimaryTrack, SecondaryTrack))
	{
		return nullptr;
	}

	UAnimSequenceBase* PrimaryAnim = LoadTrackAnimation(PrimaryTrack);
	UAnimSequenceBase* SecondaryAnim = LoadTrackAnimation(SecondaryTrack);
	if (!IsValid(PrimaryAnim) && !IsValid(SecondaryAnim))
	{
		return nullptr;
	}

	const float PrimaryRateScale = IsValid(PrimaryAnim) ? FMath::Max(FMath::Abs(PrimaryAnim->RateScale), KINDA_SMALL_NUMBER) : 1.0f;
	const float SecondaryRateScale = IsValid(SecondaryAnim) ? FMath::Max(FMath::Abs(SecondaryAnim->RateScale), KINDA_SMALL_NUMBER) : 1.0f;
	const float PrimaryDuration = IsValid(PrimaryAnim) ? (PrimaryAnim->GetPlayLength() / PrimaryRateScale) : 0.0f;
	const float SecondaryDuration = IsValid(SecondaryAnim) ? (SecondaryAnim->GetPlayLength() / SecondaryRateScale) : 0.0f;
	const float EffectiveDuration = FMath::Max(PrimaryDuration, SecondaryDuration);
	const float SafeSampleRate = FMath::Clamp(SampleRateHz, 15.0f, 240.0f);
	const float SampleInterval = 1.0f / SafeSampleRate;

	const FTransform InvMeshToActor = MeshToActor.Inverse();
	const FTransform PrimaryInScene0 = SampleTrackActorTransformInScene(PrimaryTrack, PrimaryAnim, 0.0f, InvMeshToActor);
	if (PrimaryInScene0.ContainsNaN())
	{
		return nullptr;
	}

	const int32 NumSamples = FMath::Max(1, FMath::CeilToInt(EffectiveDuration / SampleInterval) + 1);
	TSharedRef<FRollbackInteractionTrajectory> Trajectory = MakeShared<FRollbackInteractionTrajectory>();
	Trajectory->SampleIntervalSeconds = SampleInterval;
	Trajectory->DurationSeconds = EffectiveDuration;
	Trajectory->LeaderSamples.Reserve(NumSamples);
	Trajectory->FollowerSamples.Reserve(NumSamples);

	FVector LeaderMaxOffset = FVector::ZeroVector;
	FVector FollowerMaxOffset = FVector::ZeroVector;
	for (int32 SampleIdx = 0; SampleIdx < NumSamples; ++SampleIdx)
	{
		const float TimeSeconds = FMath::Min(static_cast<float>(SampleIdx) * SampleInterval, EffectiveDuration);
		const FTransform PrimaryInScene = SampleTrackActorTransformInScene(
			PrimaryTrack,
			PrimaryAnim,
			TimeSeconds * PrimaryRateScale,
			InvMeshToActor);
		const FTransform SecondaryInScene = SampleTrackActorTransformInScene(
			SecondaryTrack,
			SecondaryAnim,
			TimeSeconds * SecondaryRateScale,
			InvMeshToActor);

		const FTransform LeaderLocal = PrimaryInScene.GetRelativeTransform(PrimaryInScene0);
		const FTransform FollowerLocal = SecondaryInScene.GetRelativeTransform(PrimaryInScene0);

		FRollbackTrajectorySample& LeaderSample = Trajectory->LeaderSamples.AddDefaulted_GetRef();
		LeaderSample.Location = LeaderLocal.ContainsNaN() ? FVector::ZeroVector : LeaderLocal.GetLocation();
		LeaderSample.YawDegrees = LeaderLocal.ContainsNaN() ? 0.0f : static_cast<float>(FRotator::NormalizeAxis(LeaderLocal.Rotator().Yaw));

		FRollbackTrajectorySample& FollowerSample = Trajectory->FollowerSamples.AddDefaulted_GetRef();
		FollowerSample.Location = FollowerLocal.ContainsNaN() ? FVector::ZeroVector : FollowerLocal.GetLocation();
		FollowerSample.YawDegrees = FollowerLocal.ContainsNaN() ? 0.0f : static_cast<float>(FRotator::NormalizeAxis(FollowerLocal.Rotator().Yaw));

		if (LeaderSample.Location.SizeSquared() > LeaderMaxOffset.SizeSquared())
		{
			LeaderMaxOffset = LeaderSample.Location;
		}
		if (FollowerSample.Location.SizeSquared() > FollowerMaxOffset.SizeSquared())
		{
			FollowerMaxOffset = FollowerSample.Location;
		}
	}

	UE_LOGF(LogRollbackInteractionComp, Log,
		"URollbackInteractionComponent::BakeTrajectoryFromSceneAsset Scene=%ls Duration=%.3fs Samples=%d LeaderEnd=(%.1f,%.1f,%.1f) Yaw=%.1f LeaderPeak=(%.1f,%.1f,%.1f) FollowerStart=(%.1f,%.1f,%.1f) FollowerEnd=(%.1f,%.1f,%.1f) Yaw=%.1f FollowerPeak=(%.1f,%.1f,%.1f)",
		*SceneAsset.GetName(),
		EffectiveDuration,
		NumSamples,
		Trajectory->LeaderSamples.Last().Location.X,
		Trajectory->LeaderSamples.Last().Location.Y,
		Trajectory->LeaderSamples.Last().Location.Z,
		Trajectory->LeaderSamples.Last().YawDegrees,
		LeaderMaxOffset.X,
		LeaderMaxOffset.Y,
		LeaderMaxOffset.Z,
		Trajectory->FollowerSamples[0].Location.X,
		Trajectory->FollowerSamples[0].Location.Y,
		Trajectory->FollowerSamples[0].Location.Z,
		Trajectory->FollowerSamples.Last().Location.X,
		Trajectory->FollowerSamples.Last().Location.Y,
		Trajectory->FollowerSamples.Last().Location.Z,
		Trajectory->FollowerSamples.Last().YawDegrees,
		FollowerMaxOffset.X,
		FollowerMaxOffset.Y,
		FollowerMaxOffset.Z);

	return Trajectory;
}

bool URollbackInteractionComponent::ResolveBaseMeshToActorTransform(FTransform& OutMeshToActor) const
{
	OutMeshToActor = FTransform::Identity;
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		return false;
	}

	const USkeletalMeshComponent* Mesh = OwnerActor->FindComponentByClass<USkeletalMeshComponent>();
	if (!IsValid(Mesh))
	{
		return false;
	}

	if (bHasCapturedBaseMeshTransform && TiltedMeshComponent.Get() == Mesh)
	{
		OutMeshToActor = FTransform(BaseMeshRelativeQuat, BaseMeshRelativeLocation, Mesh->GetRelativeScale3D());
		return true;
	}

	OutMeshToActor = Mesh->GetComponentTransform().GetRelativeTransform(OwnerActor->GetActorTransform());
	return true;
}

TSharedPtr<const FRollbackInteractionTrajectory> URollbackInteractionComponent::GetOrBakeSceneTrajectory(const UContextualAnimSceneAsset* SceneAsset) const
{
	if (!IsValid(SceneAsset))
	{
		return nullptr;
	}

	FTransform MeshToActor = FTransform::Identity;
	const bool bHasMesh = ResolveBaseMeshToActorTransform(MeshToActor);
	if (bHasMesh && !bCachedTrajectoriesWithMesh)
	{
		CachedTrajectories.Reset();
		bCachedTrajectoriesWithMesh = true;
	}

	const TWeakObjectPtr<const UContextualAnimSceneAsset> Key(SceneAsset);
	if (const TSharedPtr<const FRollbackInteractionTrajectory>* Cached = CachedTrajectories.Find(Key))
	{
		return *Cached;
	}

	TSharedPtr<const FRollbackInteractionTrajectory> Baked = BakeTrajectoryFromSceneAsset(*SceneAsset, MeshToActor);
	CachedTrajectories.Add(Key, Baked);
	return Baked;
}

TArray<FRollbackInteractionActionRule, TInlineAllocator<FRollbackInteractionLocalSimInput::MaxActionSlots>> URollbackInteractionComponent::BuildResolvedActionRules() const
{
	TArray<FRollbackInteractionActionRule, TInlineAllocator<FRollbackInteractionLocalSimInput::MaxActionSlots>> Resolved;
	const int32 Count = FMath::Min(ActionConfigs.Num(), FRollbackInteractionLocalSimInput::MaxActionSlots);
	Resolved.Reserve(Count);

	for (int32 Slot = 0; Slot < Count; ++Slot)
	{
		const FRollbackInteractionActionConfig& Config = ActionConfigs[Slot];
		FRollbackInteractionActionRule Rule = Config.Rule;

		if (IsValid(Config.BaseSceneAsset))
		{
			const TSharedPtr<const FRollbackInteractionTrajectory> Trajectory = GetOrBakeSceneTrajectory(Config.BaseSceneAsset);
			if (Trajectory.IsValid() && Trajectory->IsValid())
			{
				if (Config.bDeriveOffsetFromBaseScene)
				{
					const FRollbackTrajectorySample& InitialFollower = Trajectory->FollowerSamples[0];
					if (Rule.Style == ERollbackInteractionStyle::Throw)
					{
						Rule.ThrowRelativeOffset = InitialFollower.Location;
						Rule.ThrowRelativeYawDegrees = InitialFollower.YawDegrees;
					}
					else
					{
						Rule.PairedMotionParams.FollowerRelativeOffset = InitialFollower.Location;
						Rule.PairedMotionParams.FollowerRelativeYawDegrees = InitialFollower.YawDegrees;
					}
				}

				if (Rule.Style == ERollbackInteractionStyle::Throw)
				{
					if (Rule.bUseSceneRootMotionTrajectory)
					{
						Rule.RootMotionTrajectory = Trajectory;
					}

					if (Config.bDeriveExecuteFramesFromBaseScene && Trajectory->DurationSeconds > 0.05f)
					{
						const int32 TotalAnimFrames = FMath::Clamp(FMath::RoundToInt(Trajectory->DurationSeconds * 60.0f), 1, 600);
						Rule.ExecuteFrames = FMath::Max(1, TotalAnimFrames - Rule.TechFrames);
					}
				}
			}
		}

		if (Rule.Style == ERollbackInteractionStyle::PairedCarry)
		{
			const UContextualAnimSceneAsset* FinishAsset = IsValid(Config.LeftWallFinishSceneAsset)
				? Config.LeftWallFinishSceneAsset.Get()
				: Config.RightWallFinishSceneAsset.Get();
			if (IsValid(FinishAsset))
			{
				const float FinishDuration = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(FinishAsset);
				if (FinishDuration > 0.05f)
				{
					Rule.PairedMotionParams.WallParams.WallFinishDurationSeconds = FinishDuration;
				}
			}
		}

		Resolved.Add(Rule);
	}

	return Resolved;
}

UAnimMontage* URollbackInteractionComponent::ExtractMontageFromSceneAsset(const UContextualAnimSceneAsset* SceneAsset, const bool bFollowerRole)
{
	if (!IsValid(SceneAsset))
	{
		return nullptr;
	}

	const FName PrimaryRole = SceneAsset->GetPrimaryRole();
	UAnimMontage* FoundMontage = nullptr;
	SceneAsset->ForEachAnimTrack([&](const FContextualAnimTrack& Track)
	{
		const bool bMatchesRole = bFollowerRole ? (Track.Role != PrimaryRole) : (Track.Role == PrimaryRole);
		if (!bMatchesRole)
		{
			return UE::ContextualAnim::EForEachResult::Continue;
		}

		UAnimSequenceBase* Anim = Track.Animation;
		if (!IsValid(Anim))
		{
			Anim = Track.GetSoftAnimation().LoadSynchronous();
		}
		if (UAnimMontage* Montage = Cast<UAnimMontage>(Anim))
		{
			FoundMontage = Montage;
			return UE::ContextualAnim::EForEachResult::Break;
		}
		return UE::ContextualAnim::EForEachResult::Continue;
	});

	return FoundMontage;
}

void URollbackInteractionComponent::ConsumeRollbackOutput(
	const FMoverTimeStep& TimeStep,
	const FMoverSyncState& SyncState,
	const double SubFrameOffsetMs)
{
	check(IsInGameThread());

	if (CombatantId != 0)
	{
		RegisterCombatantComponent_GameThread();
	}

	const FRollbackInteractionSyncState* NewInteraction = SyncState.SyncStateCollection.FindDataByType<FRollbackInteractionSyncState>();
	const FPairedMovementSyncState* NewPaired = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();

	const ERollbackInteractionPhase PrevPhase = InteractionState.Phase;
	InteractionState = NewInteraction ? *NewInteraction : FRollbackInteractionSyncState();
	PairedState = NewPaired ? *NewPaired : FPairedMovementSyncState();
	LastSimulationFrame = TimeStep.ServerFrame;

	if (PrevPhase != InteractionState.Phase)
	{
		UE_LOGF(LogRollbackInteractionComp, Log,
			"URollbackInteractionComponent::ConsumeRollbackOutput PhaseChange Actor=%ls Role=%d Frame=%d SubMs=%.2f Mode=%ls Phase=%u->%u Style=%u Follower=%d Partner=%u GrabFrame=%d",
			*GetNameSafe(GetOwner()),
			GetOwner() ? static_cast<int32>(GetOwner()->GetLocalRole()) : -1,
			TimeStep.ServerFrame,
			SubFrameOffsetMs,
			*SyncState.MovementMode.ToString(),
			static_cast<uint32>(PrevPhase),
			static_cast<uint32>(InteractionState.Phase),
			static_cast<uint32>(InteractionState.Style),
			InteractionState.bIsFollower ? 1 : 0,
			InteractionState.PartnerCombatantId,
			InteractionState.GrabFrame);
	}

	UpdatePresentation(TimeStep, SubFrameOffsetMs);
	UpdateCameraShot(TimeStep);

	if (bAutoCommitConfirmedOnAuthority && GetOwner() && GetOwner()->HasAuthority() && TimeStep.ServerFrame >= 0)
	{
		const int32 ConfirmedFrame = FMath::Max(0, TimeStep.ServerFrame - AuthorityConfirmDelayFrames);
		CommitConfirmedCompletions(ConfirmedFrame);
	}
}

UAnimMontage* URollbackInteractionComponent::ResolvePresentationMontage(bool& bOutLoop, bool& bOutHoldEndPose) const
{
	bOutLoop = false;
	bOutHoldEndPose = false;

	if (!InteractionState.IsBusy() || !ActionConfigs.IsValidIndex(InteractionState.ActionSlot))
	{
		return nullptr;
	}

	const FRollbackInteractionActionConfig& Config = ActionConfigs[InteractionState.ActionSlot];
	const TMap<ERollbackInteractionPhase, TObjectPtr<UAnimMontage>>& PhaseMap = InteractionState.bIsFollower
		? Config.FollowerPhaseMontages
		: Config.LeaderPhaseMontages;

	if (UAnimMontage* Explicit = PhaseMap.FindRef(InteractionState.Phase))
	{
		bOutLoop = (InteractionState.Phase == ERollbackInteractionPhase::PairedActive);
		bOutHoldEndPose = (InteractionState.Phase == ERollbackInteractionPhase::PairedFinish);
		return Explicit;
	}

	if (InteractionState.Style == ERollbackInteractionStyle::Throw)
	{
		if (InteractionState.Phase == ERollbackInteractionPhase::Holding
			|| InteractionState.Phase == ERollbackInteractionPhase::Throwing)
		{
			bOutLoop = false;
			bOutHoldEndPose = true;
			return ExtractMontageFromSceneAsset(Config.BaseSceneAsset, InteractionState.bIsFollower);
		}
		return nullptr;
	}

	// PairedCarry 样式：复用 CAS 资产作为只读数据表按 (WallState, Phase) 解析蒙太奇。
	if (InteractionState.Phase == ERollbackInteractionPhase::PairedActive
		|| InteractionState.Phase == ERollbackInteractionPhase::PairedFinish)
	{
		const EPairedMovementPhase PairedPhase = (InteractionState.Phase == ERollbackInteractionPhase::PairedFinish)
			? EPairedMovementPhase::WallFinish
			: EPairedMovementPhase::Active;
		const UContextualAnimSceneAsset* DesiredScene = UPairedSceneActorComponent::ResolvePairedSceneAssetForState(
			PairedState.WallState,
			PairedPhase,
			Config.BaseSceneAsset,
			Config.LeftWallSceneAsset,
			Config.RightWallSceneAsset,
			Config.LeftWallFinishSceneAsset,
			Config.RightWallFinishSceneAsset);
		bOutLoop = (InteractionState.Phase == ERollbackInteractionPhase::PairedActive);
		bOutHoldEndPose = (InteractionState.Phase == ERollbackInteractionPhase::PairedFinish);
		return ExtractMontageFromSceneAsset(DesiredScene, InteractionState.bIsFollower);
	}

	return nullptr;
}

void URollbackInteractionComponent::BindTickPoseIfNeeded(USkeletalMeshComponent* MeshComp)
{
	if (!IsValid(MeshComp))
	{
		return;
	}
	if (TickPoseBoundMesh.Get() == MeshComp)
	{
		return;
	}
	UnbindTickPose();
	MeshComp->OnTickPose.AddUObject(this, &ThisClass::OnOwnerMeshTickPose);
	TickPoseBoundMesh = MeshComp;
}

void URollbackInteractionComponent::UnbindTickPose()
{
	if (USkeletalMeshComponent* BoundMesh = TickPoseBoundMesh.Get(); IsValid(BoundMesh))
	{
		BoundMesh->OnTickPose.RemoveAll(this);
	}
	TickPoseBoundMesh.Reset();
}

void URollbackInteractionComponent::OnOwnerMeshTickPose(USkinnedMeshComponent* SkinnedMeshComponent, const float DeltaTime, const bool bNeedsValidRootMotion)
{
	if (!PlayingMontage)
	{
		return;
	}
	if (USkeletalMeshComponent* SkelMesh = Cast<USkeletalMeshComponent>(SkinnedMeshComponent))
	{
		ApplyLegIKSuppression(SkelMesh, PlayingAnimInstance.Get());
	}
}

void URollbackInteractionComponent::ApplyLegIKSuppression(USkeletalMeshComponent* MeshComp, UAnimInstance* MainAnim) const
{
	if (!DisableLegIKCurveName.IsNone())
	{
		UPairedSceneActorComponent::OverrideAnimCurveOnMesh(MeshComp, MainAnim, DisableLegIKCurveName, 1.0f);
	}
}

void URollbackInteractionComponent::UpdatePresentation(const FMoverTimeStep& TimeStep, const double SubFrameOffsetMs)
{
	bool bLoop = false;
	bool bHoldEndPose = false;
	UAnimMontage* DesiredMontage = ResolvePresentationMontage(bLoop, bHoldEndPose);

	USkeletalMeshComponent* Mesh = GetOwner() ? GetOwner()->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;

	if (!DesiredMontage || !Anim)
	{
		StopPresentation();
		return;
	}

	if (InteractionState.IsInPairedCarryActiveOrFinish())
	{
		CaptureBaseMeshTransformIfNeeded(Mesh);
	}

	// 注意：Montage_Pause 会将 Montage_IsPlaying 置为 false，必须用 Montage_IsActive 判断暂停态蒙太奇是否仍存活。
	if (PlayingMontage != DesiredMontage || PlayingAnimInstance.Get() != Anim || !Anim->Montage_IsActive(DesiredMontage))
	{
		StopPresentation();
		if (Anim->Montage_Play(DesiredMontage, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, /*bStopAllMontages=*/true) <= 0.0f)
		{
			return;
		}
		PlayingMontage = DesiredMontage;
		PlayingAnimInstance = Anim;
		LastPresentedMontagePos = -1.0f;

		if (FAnimMontageInstance* Instance = Anim->GetActiveInstanceForMontage(DesiredMontage))
		{
			// 禁用动画自身 RootMotion 消费与 MontageSync，置满权重消除 0.25s BlendIn 拖尾，完全按仿真帧定位。
			Instance->MontageSync_StopFollowing();
			Instance->MontageSync_StopLeading();
			Instance->PushDisableRootMotion();
			Instance->bEnableAutoBlendOut = false;
			Instance->SetWeight(1.0f);
		}
		Anim->Montage_Pause(DesiredMontage);
		BindTickPoseIfNeeded(Mesh);
		UE_LOGF(LogRollbackInteractionComp, Log,
			"URollbackInteractionComponent::UpdatePresentation started Montage=%ls Actor=%ls Role=%d Frame=%d Phase=%u Follower=%d Len=%.2fs Loop=%d",
			*GetNameSafe(DesiredMontage),
			*GetNameSafe(GetOwner()),
			GetOwner() ? static_cast<int32>(GetOwner()->GetLocalRole()) : -1,
			TimeStep.ServerFrame,
			static_cast<uint32>(InteractionState.Phase),
			InteractionState.bIsFollower ? 1 : 0,
			DesiredMontage->GetPlayLength(),
			bLoop ? 1 : 0);
	}

	BindTickPoseIfNeeded(Mesh);
	ApplyLegIKSuppression(Mesh, Anim);

	const int32 RefStartFrame = (InteractionState.Style == ERollbackInteractionStyle::Throw && InteractionState.GrabFrame >= 0)
		? InteractionState.GrabFrame
		: InteractionState.PhaseStartFrame;
	const float RateScale = FMath::Max(FMath::Abs(DesiredMontage->RateScale), KINDA_SMALL_NUMBER);
	const double ElapsedMs = static_cast<double>(FMath::Max(0, TimeStep.ServerFrame - RefStartFrame)) * static_cast<double>(TimeStep.StepMs)
		+ FMath::Max(0.0, SubFrameOffsetMs);
	const float RawSeconds = static_cast<float>(ElapsedMs * 0.001) * RateScale;
	const float PlayLength = FMath::Max(0.01f, DesiredMontage->GetPlayLength());
	float TargetPos = RawSeconds;
	if (bLoop)
	{
		TargetPos = FMath::Fmod(RawSeconds, PlayLength);
	}
	else if (bHoldEndPose)
	{
		TargetPos = FMath::Clamp(RawSeconds, 0.0f, FMath::Max(0.0f, PlayLength - 0.01f));
	}
	else
	{
		TargetPos = FMath::Clamp(RawSeconds, 0.0f, PlayLength);
	}

	if (!bLoop && LastPresentedMontagePos >= 0.0f && (TargetPos + 0.002f < LastPresentedMontagePos || (TargetPos - LastPresentedMontagePos) > 0.08f))
	{
		UE_LOGF(LogRollbackInteractionComp, Verbose,
			"URollbackInteractionComponent::UpdatePresentation non-linear jump Actor=%ls Role=%d Frame=%d SubMs=%.2f Pos=%.3f->%.3f",
			*GetNameSafe(GetOwner()),
			GetOwner() ? static_cast<int32>(GetOwner()->GetLocalRole()) : -1,
			TimeStep.ServerFrame,
			SubFrameOffsetMs,
			LastPresentedMontagePos,
			TargetPos);
	}
	LastPresentedMontagePos = TargetPos;

	Anim->Montage_SetPosition(DesiredMontage, TargetPos);
}

void URollbackInteractionComponent::StopPresentation()
{
	UnbindTickPose();
	if (UAnimInstance* Anim = PlayingAnimInstance.Get())
	{
		if (PlayingMontage)
		{
			Anim->Montage_Stop(0.05f, PlayingMontage);
		}
	}
	PlayingMontage = nullptr;
	PlayingAnimInstance.Reset();
	LastPresentedMontagePos = -1.0f;
}

void URollbackInteractionComponent::UpdateCameraShot(const FMoverTimeStep& TimeStep)
{
	if (!InteractionState.IsInPairedPhase() || !ActionConfigs.IsValidIndex(InteractionState.ActionSlot))
	{
		PopCameraShot();
		return;
	}

	const FRollbackInteractionActionConfig& Config = ActionConfigs[InteractionState.ActionSlot];
	const int32 ElapsedInPhase = TimeStep.ServerFrame - InteractionState.PhaseStartFrame;
	if (ElapsedInPhase < Config.CameraShotConfirmDelayFrames)
	{
		PopCameraShot();
		return;
	}

	FPairedCameraShotConfig DesiredShot;
	if (InteractionState.Phase == ERollbackInteractionPhase::PairedFinish)
	{
		DesiredShot = Config.WallFinishCameraShot;
	}
	else if (InteractionState.Phase == ERollbackInteractionPhase::Throwing
		|| InteractionState.Phase == ERollbackInteractionPhase::PairedActive)
	{
		DesiredShot = Config.ActiveCameraShot;
	}

	if (!DesiredShot.IsValid() || (InteractionState.bIsFollower && !DesiredShot.bApplyToFollower))
	{
		PopCameraShot();
		return;
	}

	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		PopCameraShot();
		return;
	}

	UCameraStateComponent* CameraStateComp = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
	if (!IsValid(CameraStateComp))
	{
		PopCameraShot();
		return;
	}

	const float DesiredScalar = (DesiredShot.bUseWallSideAsScalar && PairedState.WallState != EPairedWallState::None)
		? PairedMovementMath::GetCameraWallSideSign(PairedState.WallState)
		: DesiredShot.ScalarParam;

	if (ActiveCameraShotHandle.IsValid()
		&& ActiveCameraStateComp.Get() == CameraStateComp
		&& ActiveCameraShotTag == DesiredShot.ShotTag
		&& FMath::IsNearlyEqual(ActiveCameraShotScalar, DesiredScalar, 1e-3f))
	{
		return;
	}

	PopCameraShot();

	AActor* PartnerActor = FindActorByCombatantId_GameThread(GetWorld(), InteractionState.PartnerCombatantId);
	AActor* LeaderActor = InteractionState.bIsFollower ? PartnerActor : OwnerActor;
	AActor* FollowerActor = InteractionState.bIsFollower ? OwnerActor : PartnerActor;

	FCameraShotRequest ShotReq;
	ShotReq.ShotTag = DesiredShot.ShotTag;
	ShotReq.AnchorActor = IsValid(LeaderActor) ? LeaderActor : OwnerActor;
	ShotReq.FocusTarget = IsValid(FollowerActor) ? FollowerActor : OwnerActor;
	ShotReq.LayerOverride = ECameraShotLayer::Main;
	ShotReq.bOverrideLayer = true;
	ShotReq.PriorityOverride = DesiredShot.PriorityOverride;
	ShotReq.ScalarParam = DesiredScalar;
	ShotReq.bLocalOnly = true;
	ShotReq.SourceObject = this;

	ActiveCameraShotHandle = CameraStateComp->PushCameraShot(ShotReq);
	if (ActiveCameraShotHandle.IsValid())
	{
		ActiveCameraStateComp = CameraStateComp;
		ActiveCameraShotTag = DesiredShot.ShotTag;
		ActiveCameraShotScalar = DesiredScalar;
	}
}

void URollbackInteractionComponent::PopCameraShot()
{
	if (ActiveCameraShotHandle.IsValid())
	{
		if (UCameraStateComponent* CameraStateComp = ActiveCameraStateComp.Get(); IsValid(CameraStateComp))
		{
			CameraStateComp->PopCameraShot(ActiveCameraShotHandle);
		}
		ActiveCameraShotHandle.Reset();
	}
	ActiveCameraStateComp.Reset();
	ActiveCameraShotTag = FGameplayTag();
	ActiveCameraShotScalar = 0.0f;
}

void URollbackInteractionComponent::CaptureBaseMeshTransformIfNeeded(USkeletalMeshComponent* MeshComp)
{
	if (!IsValid(MeshComp))
	{
		return;
	}
	if (bHasCapturedBaseMeshTransform && TiltedMeshComponent.Get() != MeshComp)
	{
		RestoreBaseMeshTransformImmediate();
	}
	if (!bHasCapturedBaseMeshTransform)
	{
		TiltedMeshComponent = MeshComp;
		BaseMeshRelativeLocation = MeshComp->GetRelativeLocation();
		BaseMeshRelativeQuat = MeshComp->GetRelativeRotation().Quaternion();
		CurrentVisualTiltQuat = FQuat::Identity;
		bHasCapturedBaseMeshTransform = true;
	}
	if (!IsComponentTickEnabled())
	{
		SetComponentTickEnabled(true);
	}
}

FQuat URollbackInteractionComponent::ComputeTargetVisualTiltQuat() const
{
	if (!InteractionState.IsInPairedCarryActiveOrFinish() || PairedState.bLeaderStationary)
	{
		return FQuat::Identity;
	}

	const UMoverComponent* SelfMover = GetOwner() ? GetOwner()->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!IsValid(SelfMover))
	{
		return FQuat::Identity;
	}

	FVector MoveDir = FVector::ZeroVector;
	float MaxPitchDeg = 0.0f;
	if (PairedState.IsOnWall())
	{
		MoveDir = PairedState.TravelDirection;
		MaxPitchDeg = PairedState.Params.WallParams.MaxWallPitchDegrees;
	}
	else if (SelfMover->HasGameplayTag(Mover_IsOnGround, true))
	{
		if (const FMoverDefaultSyncState* DefaultSync = SelfMover->GetSyncState().SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			const FVector Vel = DefaultSync->GetVelocity_WorldSpace();
			if (Vel.SizeSquared2D() > 10000.0)
			{
				MoveDir = Vel;
				MaxPitchDeg = MaxGroundSlopeVisualPitchDegrees;
			}
		}
	}

	float ParticipantRelYawDeg = 0.0f;
	if (InteractionState.bIsFollower)
	{
		FVector UnusedOffset = FVector::ZeroVector;
		PairedMovementMath::ResolveFollowerRelativePose(PairedState.WallState, PairedState.Params, UnusedOffset, ParticipantRelYawDeg);
	}

	return PairedMovementMath::ComputeVisualMeshTiltQuat(
		MoveDir,
		PairedState.WallState,
		PairedState.WallNormal,
		ParticipantRelYawDeg,
		MaxPitchDeg);
}

void URollbackInteractionComponent::UpdateVisualMeshTilt(const float DeltaTime)
{
	USkeletalMeshComponent* MeshComp = TiltedMeshComponent.Get();
	if (!bHasCapturedBaseMeshTransform || !IsValid(MeshComp))
	{
		bHasCapturedBaseMeshTransform = false;
		TiltedMeshComponent.Reset();
		CurrentVisualTiltQuat = FQuat::Identity;
		SetComponentTickEnabled(false);
		return;
	}

	const bool bSessionActive = InteractionState.IsInPairedCarryActiveOrFinish();
	const FQuat TargetTilt = ComputeTargetVisualTiltQuat();
	const float InterpSpeed = bSessionActive ? VisualTiltInterpSpeed : VisualTiltRecoveryInterpSpeed;

	if (DeltaTime > UE_SMALL_NUMBER && InterpSpeed > UE_SMALL_NUMBER)
	{
		CurrentVisualTiltQuat = FMath::QInterpTo(CurrentVisualTiltQuat, TargetTilt, DeltaTime, InterpSpeed).GetNormalized();
	}
	else
	{
		CurrentVisualTiltQuat = TargetTilt;
	}

	constexpr float SettleAngleRadians = 0.00174533f;
	if (!bSessionActive && CurrentVisualTiltQuat.AngularDistance(FQuat::Identity) <= SettleAngleRadians)
	{
		RestoreBaseMeshTransformImmediate();
		return;
	}

	MeshComp->SetRelativeLocationAndRotation(
		CurrentVisualTiltQuat.RotateVector(BaseMeshRelativeLocation),
		(CurrentVisualTiltQuat * BaseMeshRelativeQuat).Rotator());
}

void URollbackInteractionComponent::RestoreBaseMeshTransformImmediate()
{
	if (bHasCapturedBaseMeshTransform)
	{
		if (USkeletalMeshComponent* MeshComp = TiltedMeshComponent.Get(); IsValid(MeshComp))
		{
			MeshComp->SetRelativeLocationAndRotation(BaseMeshRelativeLocation, BaseMeshRelativeQuat.Rotator());
		}
	}

	bHasCapturedBaseMeshTransform = false;
	TiltedMeshComponent.Reset();
	CurrentVisualTiltQuat = FQuat::Identity;
	SetComponentTickEnabled(false);
}

const FRollbackInteractionCompletion* URollbackInteractionComponent::FindPendingCompletion(
	const uint32 Sequence,
	const uint32 TargetCombatantId,
	const int32 ConfirmedThroughFrame) const
{
	if (Sequence == 0 || TargetCombatantId == 0 || CommittedSequences.Contains(Sequence) || ConfirmedThroughFrame > LastSimulationFrame)
	{
		return nullptr;
	}

	return InteractionState.Completions.FindByPredicate([Sequence, TargetCombatantId, ConfirmedThroughFrame](const FRollbackInteractionCompletion& Event)
	{
		return Event.Sequence == Sequence
			&& Event.TargetCombatantId == TargetCombatantId
			&& Event.Frame >= 0
			&& Event.Frame <= ConfirmedThroughFrame;
	});
}

int32 URollbackInteractionComponent::CommitConfirmedCompletions(const int32 ConfirmedThroughFrame)
{
	check(IsInGameThread());
	AActor* Owner = GetOwner();
	if (!IsValid(Owner) || !Owner->HasAuthority() || ConfirmedThroughFrame > LastSimulationFrame)
	{
		return 0;
	}

	int32 CommittedCount = 0;
	const TArray<FRollbackInteractionCompletion> SnapshotCompletions = InteractionState.Completions;
	for (const FRollbackInteractionCompletion& Event : SnapshotCompletions)
	{
		if (Event.Sequence == 0 || Event.Frame < 0 || Event.Frame > ConfirmedThroughFrame || CommittedSequences.Contains(Event.Sequence))
		{
			continue;
		}
		if (AActor* TargetActor = FindActorByCombatantId_GameThread(GetWorld(), Event.TargetCombatantId))
		{
			if (CommitConfirmedCompletion(TargetActor, Event.Sequence, Event.ActionSlot, ConfirmedThroughFrame))
			{
				++CommittedCount;
			}
		}
	}
	return CommittedCount;
}

bool URollbackInteractionComponent::CommitConfirmedCompletion(
	AActor* TargetActor,
	const uint32 Sequence,
	const uint8 ActionSlot,
	const int32 ConfirmedThroughFrame)
{
	check(IsInGameThread());
	AActor* Owner = GetOwner();
	if (!IsValid(Owner) || !Owner->HasAuthority() || !HasBegunPlay() || IsBeingDestroyed()
		|| !IsValid(TargetActor) || TargetActor == Owner || TargetActor->GetWorld() != GetWorld()
		|| !ActionConfigs.IsValidIndex(ActionSlot))
	{
		return false;
	}

	const URollbackInteractionComponent* TargetComp = TargetActor->FindComponentByClass<URollbackInteractionComponent>();
	const uint32 TargetId = IsValid(TargetComp) ? TargetComp->CombatantId : 0;
	if (!FindPendingCompletion(Sequence, TargetId, ConfirmedThroughFrame))
	{
		return false;
	}

	const FRollbackInteractionActionConfig& Config = ActionConfigs[ActionSlot];
	// 先登记去重再触发可能重入的 GE / Cue 回调。
	CommittedSequences.Add(Sequence);

	if (Config.ConfirmedTargetEffect)
	{
		UAbilitySystemComponent* SourceASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Owner);
		UAbilitySystemComponent* TargetASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(TargetActor);
		if (IsValid(SourceASC) && IsValid(TargetASC))
		{
			FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
			Context.AddSourceObject(this);
			Context.AddInstigator(Owner, Owner);
			const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(Config.ConfirmedTargetEffect, 1.0f, Context);
			if (Spec.IsValid())
			{
				SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), TargetASC);
			}
		}
	}

	if (Config.ConfirmedGameplayCueTag.IsValid())
	{
		UAbilitySystemComponent* CueASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(TargetActor);
		if (!IsValid(CueASC))
		{
			CueASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Owner);
		}
		if (IsValid(CueASC))
		{
			FGameplayEffectContextHandle CueCtx = CueASC->MakeEffectContext();
			CueCtx.AddInstigator(Owner, Owner);
			CueCtx.AddOrigin(TargetActor->GetActorLocation());
			CueASC->ExecuteGameplayCue(Config.ConfirmedGameplayCueTag, CueCtx);
		}
	}

	UE_LOGF(LogRollbackInteractionComp, Log,
		"URollbackInteractionComponent::CommitConfirmedCompletion committed. Actor=%ls Target=%ls Seq=%u Slot=%u ConfirmedFrame=%d",
		*GetNameSafe(Owner),
		*GetNameSafe(TargetActor),
		Sequence,
		ActionSlot,
		ConfirmedThroughFrame);
	return true;
}
