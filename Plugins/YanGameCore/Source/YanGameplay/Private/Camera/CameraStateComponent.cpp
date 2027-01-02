#include "Camera/CameraStateComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Camera/CameraCatalogDataAsset.h"
#include "Camera/CameraGameplayTags.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/PerspectiveVisualTarget.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraNodeEvaluator.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableTable.h"
#include "Cosmetics/ModularPawnComponent_CharacterParts.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "Equipment/EquipmentInstance.h"
#include "Equipment/EquipmentManagerComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "MoverComponent.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverLibrary/MoverAnimLibrary.h"
#include "Net/UnrealNetwork.h"
#include "Player/YanPlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CameraStateComponent)

namespace
{
	void WriteScalarVariable(UE::Cameras::FCameraVariableTable& Table, const UCameraVariableAsset* VariableAsset, double Value)
	{
		if (!VariableAsset)
		{
			return;
		}

		switch (VariableAsset->GetVariableType())
		{
		case ECameraVariableType::Double:
			if (const UDoubleCameraVariable* DoubleVar = Cast<UDoubleCameraVariable>(VariableAsset))
			{
				Table.SetValue<UDoubleCameraVariable>(DoubleVar, Value, /*bCreateIfMissing=*/true);
			}
			break;
		case ECameraVariableType::Float:
			if (const UFloatCameraVariable* FloatVar = Cast<UFloatCameraVariable>(VariableAsset))
			{
				Table.SetValue<UFloatCameraVariable>(FloatVar, static_cast<float>(Value), /*bCreateIfMissing=*/true);
			}
			break;
		default:
			break;
		}
	}

	float GetNetworkServerTimeSeconds(const UWorld* World)
	{
		if (!World)
		{
			return 0.0f;
		}

		if (const AGameStateBase* GameState = World->GetGameState())
		{
			return GameState->GetServerWorldTimeSeconds();
		}

		return World->GetTimeSeconds();
	}
}

UCameraStateComponent::UCameraStateComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;

	SetIsReplicatedByDefault(true);

	PreferredPerspective = DefaultPerspective;
	EffectivePerspective = DefaultPerspective;
	ReplicatedShots.OwnerComponent = this;
}

UCameraStateComponent* UCameraStateComponent::FindCameraStateComponent(const AActor* Actor)
{
	return IsValid(Actor) ? Actor->FindComponentByClass<UCameraStateComponent>() : nullptr;
}

void UCameraStateComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, EffectivePerspective);
	DOREPLIFETIME(ThisClass, bIsAimingDownSights);
	DOREPLIFETIME(ThisClass, ReplicatedShots);
}

void UCameraStateComponent::BeginPlay()
{
	Super::BeginPlay();

	ReplicatedShots.OwnerComponent = this;
	PreferredPerspective = DefaultPerspective;

	SyncFromPlayerState();
	BindMoverDelegates();

	ReevaluateEffectivePerspective(/*bForceBroadcast=*/true);
	SyncADSGameplayTag();
	RefreshPerspectiveVisuals();
	SyncActiveModifierRigs();
}

void UCameraStateComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindMoverDelegates();
	UnbindPlayerStateDelegate();
	StopAllLocalModifiersAndOverrides(/*bImmediately=*/true);

	if (UAbilitySystemComponent* PrevPerspectiveASC = TaggedPerspectiveASC.Get())
	{
		PrevPerspectiveASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_FirstPerson, 0);
		PrevPerspectiveASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_ThirdPerson, 0);
	}
	TaggedPerspectiveASC.Reset();

	if (UAbilitySystemComponent* PrevADSASC = TaggedADSASC.Get())
	{
		static const FGameplayTag SteadyAimingTag = FGameplayTag::RequestGameplayTag(TEXT("EM.Weapon.SteadyAimingCamera"), false);
		if (SteadyAimingTag.IsValid())
		{
			PrevADSASC->RemoveLooseGameplayTag(SteadyAimingTag);
		}
	}
	TaggedADSASC.Reset();

	Super::EndPlay(EndPlayReason);
}

void UCameraStateComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!BoundPlayerState.IsValid())
	{
		SyncFromPlayerState();
	}

	if (!BoundMover.IsValid())
	{
		BindMoverDelegates();
	}

	if (ShouldLocallyArbitratePerspective())
	{
		// 检测 GAS 锁定标签变化以保持 EffectivePerspective 一致
		const ECameraPerspective Computed = ComputeEffectivePerspective();
		if (Computed != EffectivePerspective)
		{
			ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
		}
	}

	SyncPerspectiveGameplayTags();
	SyncADSGameplayTag();
	UpdateCameraVariables(DeltaTime);

	// 1P 切入过渡阶段按相机到眼位距离阈值平滑切出 1P 手臂与武器
	const ECameraPerspective LocalViewing = GetLocalViewingPerspective();
	const bool bDesiredRenderFP = ShouldRenderFirstPersonMeshes(LocalViewing);
	if (!LastAppliedRenderFirstPerson.IsSet() || LastAppliedRenderFirstPerson.GetValue() != bDesiredRenderFP)
	{
		ApplyVisualState(bDesiredRenderFP, LocalViewing);
	}
}

void UCameraStateComponent::SetPreferredPerspective(ECameraPerspective NewPerspective)
{
	const bool bChanged = (PreferredPerspective != NewPerspective);
	PreferredPerspective = NewPerspective;

	const APawn* OwnerPawn = GetPawn<APawn>();
	const bool bIsAuthority = (OwnerPawn == nullptr || OwnerPawn->HasAuthority());

	if (bIsAuthority)
	{
		if (AYanPlayerState* YanPS = BoundPlayerState.Get())
		{
			YanPS->SetPreferredPerspective(NewPerspective);
		}
		else if (OwnerPawn)
		{
			if (AYanPlayerState* CurrentPS = OwnerPawn->GetPlayerState<AYanPlayerState>())
			{
				CurrentPS->SetPreferredPerspective(NewPerspective);
			}
		}
	}
	else if (OwnerPawn->IsLocallyControlled())
	{
		bHasLocalPerspectiveSelection = true;
		ServerSetPreferredPerspective(NewPerspective);
	}

	if (bChanged)
	{
		UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 设置偏好视角为 [%d]",
			*GetNameSafe(GetOwner()), static_cast<int32>(NewPerspective));
	}

	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
}

void UCameraStateComponent::TogglePreferredPerspective()
{
	const ECameraPerspective NextPerspective = (PreferredPerspective == ECameraPerspective::FirstPerson)
		? ECameraPerspective::ThirdPerson
		: ECameraPerspective::FirstPerson;
	SetPreferredPerspective(NextPerspective);
}

void UCameraStateComponent::ServerSetPreferredPerspective_Implementation(ECameraPerspective NewPerspective)
{
	SetPreferredPerspective(NewPerspective);
}

ECameraPerspective UCameraStateComponent::GetLocalViewingPerspective() const
{
	const APawn* OwnerPawn = GetPawn<APawn>();
	if (const AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn))
	{
		if (ViewingManager->GetSpectatorViewMode() == ESpectatorViewMode::OrbitTarget)
		{
			return ECameraPerspective::ThirdPerson;
		}
	}

	return EffectivePerspective;
}

FCameraShotHandle UCameraStateComponent::PushCameraShot(const FCameraShotRequest& Request)
{
	if (!Request.ShotTag.IsValid())
	{
		UE_LOGF(LogYanCamera, Warning, "CameraStateComponent [%ls] 忽略无效的运镜标签请求", *GetNameSafe(GetOwner()));
		return FCameraShotHandle();
	}

	FCameraShotConfig Config;
	const bool bHasConfig = CameraCatalog != nullptr && CameraCatalog->FindShotConfig(Request.ShotTag, Config);

	FCameraShotEntry NewEntry;
	NewEntry.ShotTag = Request.ShotTag;
	NewEntry.Layer = Request.bOverrideLayer
		? Request.LayerOverride
		: (bHasConfig ? Config.DefaultLayer : Request.LayerOverride);
	NewEntry.Priority = Request.PriorityOverride >= 0
		? Request.PriorityOverride
		: (bHasConfig ? Config.DefaultPriority : 0);
	NewEntry.AnchorActor = Request.AnchorActor;
	NewEntry.FocusTarget = Request.FocusTarget;
	NewEntry.StartServerTime = GetNetworkServerTimeSeconds(GetWorld());
	NewEntry.ScalarParam = Request.ScalarParam;

	FCameraShotHandle Handle;
	const bool bUseReplicatedArray = !Request.bLocalOnly && (GetOwner() == nullptr || GetOwner()->HasAuthority());
	if (bUseReplicatedArray)
	{
		Handle.HandleId = NextShotHandleId++;
		NewEntry.EntryId = Handle.HandleId;
		ReplicatedShots.Items.Add(NewEntry);
		ReplicatedShots.MarkItemDirty(ReplicatedShots.Items.Last());
	}
	else
	{
		Handle.HandleId = NextLocalOnlyEntryId--;
		NewEntry.EntryId = Handle.HandleId;
		LocalOnlyShots.Add(NewEntry);
	}

	UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 压入运镜 Tag=[%ls] Handle=[%d] Layer=[%d] Priority=[%d] LocalOnly=[%d]",
		*GetNameSafe(GetOwner()), *Request.ShotTag.ToString(), Handle.HandleId, static_cast<int32>(NewEntry.Layer), NewEntry.Priority, !bUseReplicatedArray);

	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	SyncActiveModifierRigs();
	BroadcastActiveMainShotIfChanged();

	return Handle;
}

void UCameraStateComponent::PopCameraShot(FCameraShotHandle Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}

	bool bRemoved = false;
	if (Handle.HandleId > 0)
	{
		const int32 RemovedCount = ReplicatedShots.Items.RemoveAll([Handle](const FCameraShotEntry& Item)
		{
			return Item.EntryId == Handle.HandleId;
		});
		if (RemovedCount > 0)
		{
			ReplicatedShots.MarkArrayDirty();
			bRemoved = true;
		}
	}
	else
	{
		const int32 RemovedCount = LocalOnlyShots.RemoveAll([Handle](const FCameraShotEntry& Item)
		{
			return Item.EntryId == Handle.HandleId;
		});
		bRemoved = RemovedCount > 0;
	}

	if (bRemoved)
	{
		UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 回收运镜 Handle=[%d]",
			*GetNameSafe(GetOwner()), Handle.HandleId);

		ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
		SyncActiveModifierRigs();
		BroadcastActiveMainShotIfChanged();
	}
}

FCameraShotHandle UCameraStateComponent::PushPerspectiveOverride(ECameraPerspective Perspective, int32 Priority, const UObject* Source)
{
	FCameraShotHandle Handle;
	Handle.HandleId = NextShotHandleId++;

	FPerspectiveOverrideEntry Entry;
	Entry.HandleId = Handle.HandleId;
	Entry.Perspective = Perspective;
	Entry.Priority = Priority;
	Entry.SourceObject = Source;
	PerspectiveOverrides.Add(Entry);

	UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 压入视角覆写 Handle=[%d] Perspective=[%d] Priority=[%d] Source=[%ls]",
		*GetNameSafe(GetOwner()), Handle.HandleId, static_cast<int32>(Perspective), Priority, *GetNameSafe(Source));

	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	return Handle;
}

void UCameraStateComponent::PopPerspectiveOverride(FCameraShotHandle Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}

	const int32 Removed = PerspectiveOverrides.RemoveAll([Handle](const FPerspectiveOverrideEntry& Entry)
	{
		return Entry.HandleId == Handle.HandleId;
	});

	if (Removed > 0)
	{
		UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 回收视角覆写 Handle=[%d]",
			*GetNameSafe(GetOwner()), Handle.HandleId);
		ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	}
}

FCameraActionInstanceID UCameraStateComponent::PlayCameraActionByTag(FGameplayTag ActionTag, AActor* TargetActor)
{
	if (!ActionTag.IsValid() || !CameraCatalog)
	{
		UE_LOGF(LogYanCamera, Warning, "CameraStateComponent [%ls] 播放镜头动作失败：Tag=[%ls] 或目录资产为空",
			*GetNameSafe(GetOwner()), *ActionTag.ToString());
		return FCameraActionInstanceID();
	}

	const APawn* OwnerPawn = GetPawn<APawn>();
	AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn);
	if (!ViewingManager)
	{
		return FCameraActionInstanceID();
	}

	const UCameraAction* ActionTemplate = CameraCatalog->FindActionTemplate(ActionTag);
	if (!ActionTemplate)
	{
		UE_LOGF(LogYanCamera, Warning, "CameraStateComponent [%ls] 目录中未找到动作模板 Tag=[%ls]",
			*GetNameSafe(GetOwner()), *ActionTag.ToString());
		return FCameraActionInstanceID();
	}

	return ViewingManager->StartManagedCameraAction(ActionTemplate, TargetActor);
}

bool UCameraStateComponent::StopCameraAction(FCameraActionInstanceID ActionID)
{
	if (!ActionID.IsValid())
	{
		return false;
	}

	if (AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(GetPawn<APawn>()))
	{
		return ViewingManager->StopManagedCameraAction(ActionID);
	}

	return false;
}

FCameraShakeInstanceID UCameraStateComponent::PlayCameraShakeByTag(FGameplayTag ShakeTag, float Scale, ECameraShakePlaySpace PlaySpace)
{
	if (!ShakeTag.IsValid() || !CameraCatalog || Scale <= 0.0f)
	{
		return FCameraShakeInstanceID();
	}

	const APawn* OwnerPawn = GetPawn<APawn>();
	AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn);
	if (!ViewingManager)
	{
		// 非本地观察角色（既非玩家自己，也未被本端观战）不播放震屏
		return FCameraShakeInstanceID();
	}

	const UCameraShakeAsset* ShakeAsset = CameraCatalog->FindShakeAsset(ShakeTag);
	if (!ShakeAsset)
	{
		UE_LOGF(LogYanCamera, Warning, "CameraStateComponent [%ls] 目录中未找到震屏资产 Tag=[%ls]",
			*GetNameSafe(GetOwner()), *ShakeTag.ToString());
		return FCameraShakeInstanceID();
	}

	return ViewingManager->StartCameraShakeAsset(ShakeAsset, Scale, PlaySpace);
}

FCameraShotHandle UCameraStateComponent::PushParameterOverridePreset(FGameplayTag PresetTag)
{
	if (!PresetTag.IsValid() || !CameraCatalog)
	{
		return FCameraShotHandle();
	}

	if (const TArray<FCameraParameterOverrideEntry>* Preset = CameraCatalog->FindParameterSetterPreset(PresetTag))
	{
		return PushParameterOverrides(*Preset);
	}

	UE_LOGF(LogYanCamera, Warning, "CameraStateComponent [%ls] 目录中未找到参数覆写预设 Tag=[%ls]",
		*GetNameSafe(GetOwner()), *PresetTag.ToString());
	return FCameraShotHandle();
}

FCameraShotHandle UCameraStateComponent::PushParameterOverrides(const TArray<FCameraParameterOverrideEntry>& Overrides)
{
	if (Overrides.IsEmpty())
	{
		return FCameraShotHandle();
	}

	AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(GetPawn<APawn>());
	if (!ViewingManager)
	{
		return FCameraShotHandle();
	}

	const int32 ManagerHandle = ViewingManager->StartParameterOverrides(Overrides);
	if (ManagerHandle == INDEX_NONE)
	{
		return FCameraShotHandle();
	}

	FCameraShotHandle PublicHandle;
	PublicHandle.HandleId = NextShotHandleId++;

	FActiveParameterHandleRecord Record;
	Record.PublicHandle = PublicHandle.HandleId;
	Record.ManagerHandle = ManagerHandle;
	ActiveParameterHandles.Add(Record);

	return PublicHandle;
}

void UCameraStateComponent::PopParameterOverride(FCameraShotHandle Handle, bool bImmediately)
{
	if (!Handle.IsValid())
	{
		return;
	}

	AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(GetPawn<APawn>());
	for (int32 Index = ActiveParameterHandles.Num() - 1; Index >= 0; --Index)
	{
		if (ActiveParameterHandles[Index].PublicHandle == Handle.HandleId)
		{
			if (ViewingManager)
			{
				ViewingManager->StopParameterOverrides(ActiveParameterHandles[Index].ManagerHandle, bImmediately);
			}
			ActiveParameterHandles.RemoveAt(Index);
			break;
		}
	}
}

void UCameraStateComponent::SetADS(bool bInADS)
{
	if (bIsAimingDownSights == bInADS)
	{
		return;
	}

	bIsAimingDownSights = bInADS;
	if (const APawn* OwnerPawn = GetPawn<APawn>())
	{
		if (!OwnerPawn->HasAuthority() && OwnerPawn->IsLocallyControlled())
		{
			ServerSetADS(bInADS);
		}
	}

	SyncADSGameplayTag();

	if (bIsAimingDownSights)
	{
		if (!ActiveADSModifierHandle.IsValid() && CameraCatalog)
		{
			FCameraShotConfig DummyConfig;
			if (CameraCatalog->FindShotConfig(CameraGameplayTags::Camera_Modifier_ADS, DummyConfig))
			{
				FCameraShotRequest Request;
				Request.ShotTag = CameraGameplayTags::Camera_Modifier_ADS;
				Request.LayerOverride = ECameraShotLayer::Global;
				Request.bOverrideLayer = true;
				Request.bLocalOnly = true;
				Request.SourceObject = this;
				ActiveADSModifierHandle = PushCameraShot(Request);
			}
		}
	}
	else if (ActiveADSModifierHandle.IsValid())
	{
		PopCameraShot(ActiveADSModifierHandle);
		ActiveADSModifierHandle.Reset();
	}
}

void UCameraStateComponent::ServerSetADS_Implementation(bool bInADS)
{
	SetADS(bInADS);
}

void UCameraStateComponent::OnRep_IsAimingDownSights()
{
	SyncADSGameplayTag();

	if (bIsAimingDownSights)
	{
		if (!ActiveADSModifierHandle.IsValid() && CameraCatalog)
		{
			FCameraShotConfig DummyConfig;
			if (CameraCatalog->FindShotConfig(CameraGameplayTags::Camera_Modifier_ADS, DummyConfig))
			{
				FCameraShotRequest Request;
				Request.ShotTag = CameraGameplayTags::Camera_Modifier_ADS;
				Request.LayerOverride = ECameraShotLayer::Global;
				Request.bOverrideLayer = true;
				Request.bLocalOnly = true;
				Request.SourceObject = this;
				ActiveADSModifierHandle = PushCameraShot(Request);
			}
		}
	}
	else if (ActiveADSModifierHandle.IsValid())
	{
		PopCameraShot(ActiveADSModifierHandle);
		ActiveADSModifierHandle.Reset();
	}
}

bool UCameraStateComponent::GetActiveMainShot(FCameraShotEntry& OutEntry) const
{
	TArray<FCameraShotEntry> AllEntries;
	GatherAllActiveShots(AllEntries);

	const FCameraShotEntry* Best = nullptr;
	for (const FCameraShotEntry& Entry : AllEntries)
	{
		if (Entry.Layer != ECameraShotLayer::Main)
		{
			continue;
		}

		if (!Best || Entry.Priority > Best->Priority || (Entry.Priority == Best->Priority && Entry.StartServerTime >= Best->StartServerTime))
		{
			Best = &Entry;
		}
	}

	if (Best)
	{
		OutEntry = *Best;
		return true;
	}

	return false;
}

FGameplayTag UCameraStateComponent::GetActiveMainShotTag() const
{
	FCameraShotEntry Entry;
	return GetActiveMainShot(Entry) ? Entry.ShotTag : FGameplayTag();
}

void UCameraStateComponent::SetCameraCatalog(UCameraCatalogDataAsset* InCatalog)
{
	if (CameraCatalog == InCatalog)
	{
		return;
	}

	CameraCatalog = InCatalog;
	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	SyncActiveModifierRigs();
}

void UCameraStateComponent::SyncFromPlayerState()
{
	const APawn* OwnerPawn = GetPawn<APawn>();
	AYanPlayerState* CurrentPS = OwnerPawn ? OwnerPawn->GetPlayerState<AYanPlayerState>() : nullptr;
	if (CurrentPS == BoundPlayerState.Get())
	{
		return;
	}

	UnbindPlayerStateDelegate();

	if (CurrentPS)
	{
		BoundPlayerState = CurrentPS;
		CurrentPS->OnPreferredPerspectiveChanged.AddUniqueDynamic(this, &ThisClass::HandlePlayerStatePreferredPerspectiveChanged);
		if (!bHasLocalPerspectiveSelection)
		{
			PreferredPerspective = CurrentPS->GetPreferredPerspective();
		}
		ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	}
}

void UCameraStateComponent::UnbindPlayerStateDelegate()
{
	if (AYanPlayerState* PrevPS = BoundPlayerState.Get())
	{
		PrevPS->OnPreferredPerspectiveChanged.RemoveDynamic(this, &ThisClass::HandlePlayerStatePreferredPerspectiveChanged);
	}
	BoundPlayerState.Reset();
}

void UCameraStateComponent::HandlePlayerStatePreferredPerspectiveChanged(ECameraPerspective NewPerspective)
{
	if (const APawn* OwnerPawn = GetPawn<APawn>())
	{
		// 本地主控端已有主动选择时忽略 PlayerState 延迟到达的旧复制回包，避免快速切换视角回弹
		if (!OwnerPawn->HasAuthority() && OwnerPawn->IsLocallyControlled() && bHasLocalPerspectiveSelection)
		{
			return;
		}
	}

	PreferredPerspective = NewPerspective;
	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
}

void UCameraStateComponent::HandleReplicatedShotsChanged()
{
	ReevaluateEffectivePerspective(/*bForceBroadcast=*/false);
	SyncActiveModifierRigs();
	BroadcastActiveMainShotIfChanged();
}

void UCameraStateComponent::OnRep_EffectivePerspective(ECameraPerspective OldEffectivePerspective)
{
	if (ShouldLocallyArbitratePerspective())
	{
		const ECameraPerspective LocalComputed = ComputeEffectivePerspective();
		if (EffectivePerspective != LocalComputed)
		{
			EffectivePerspective = LocalComputed;
		}
	}

	SyncPerspectiveGameplayTags();
	RefreshPerspectiveVisuals();
	SyncActiveModifierRigs();

	const ECameraPerspective LocalViewing = GetLocalViewingPerspective();
	if (!bHasBroadcastInitialPerspective || LastBroadcastEffectivePerspective != EffectivePerspective || LastBroadcastLocalPerspective != LocalViewing)
	{
		bHasBroadcastInitialPerspective = true;
		LastBroadcastEffectivePerspective = EffectivePerspective;
		LastBroadcastLocalPerspective = LocalViewing;
		OnPerspectiveChanged.Broadcast(EffectivePerspective, LocalViewing);
	}
}

bool UCameraStateComponent::ShouldLocallyArbitratePerspective() const
{
	const APawn* OwnerPawn = GetPawn<APawn>();
	if (!OwnerPawn)
	{
		return true;
	}

	return OwnerPawn->HasAuthority() || OwnerPawn->IsLocallyControlled();
}

ECameraPerspective UCameraStateComponent::ComputeEffectivePerspective() const
{
	// 1. GAS 视角锁定标签优先级最高
	if (const AActor* OwnerActor = GetOwner())
	{
		if (const UAbilitySystemComponent* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(const_cast<AActor*>(OwnerActor)))
		{
			if (ASC->HasMatchingGameplayTag(CameraGameplayTags::State_Perspective_Lock_ThirdPerson))
			{
				return ECameraPerspective::ThirdPerson;
			}
			if (ASC->HasMatchingGameplayTag(CameraGameplayTags::State_Perspective_Lock_FirstPerson))
			{
				return ECameraPerspective::FirstPerson;
			}
		}
	}

	// 2. 活跃运镜目录中的强制视角策略与显式视角覆写按优先级仲裁
	bool bHasWinningOverride = false;
	int32 WinningPriority = TNumericLimits<int32>::Lowest();
	ECameraPerspective WinningPerspective = PreferredPerspective;

	for (const FPerspectiveOverrideEntry& Override : PerspectiveOverrides)
	{
		if (!bHasWinningOverride || Override.Priority >= WinningPriority)
		{
			bHasWinningOverride = true;
			WinningPriority = Override.Priority;
			WinningPerspective = Override.Perspective;
		}
	}

	if (CameraCatalog)
	{
		TArray<FCameraShotEntry> AllEntries;
		GatherAllActiveShots(AllEntries);
		for (const FCameraShotEntry& Entry : AllEntries)
		{
			FCameraShotConfig Config;
			if (CameraCatalog->FindShotConfig(Entry.ShotTag, Config) && Config.ForcedPerspective != ECameraForcedPerspectivePolicy::None)
			{
				if (!bHasWinningOverride || Entry.Priority >= WinningPriority)
				{
					bHasWinningOverride = true;
					WinningPriority = Entry.Priority;
					WinningPerspective = (Config.ForcedPerspective == ECameraForcedPerspectivePolicy::ForceFirstPerson)
						? ECameraPerspective::FirstPerson
						: ECameraPerspective::ThirdPerson;
				}
			}
		}
	}

	if (bHasWinningOverride)
	{
		return WinningPerspective;
	}

	// 3. 回退到玩家偏好视角
	return PreferredPerspective;
}

void UCameraStateComponent::ReevaluateEffectivePerspective(bool bForceBroadcast)
{
	bool bEffectiveChanged = false;
	if (ShouldLocallyArbitratePerspective())
	{
		const ECameraPerspective NewEffective = ComputeEffectivePerspective();
		bEffectiveChanged = (EffectivePerspective != NewEffective);
		EffectivePerspective = NewEffective;
	}

	SyncPerspectiveGameplayTags();
	RefreshPerspectiveVisuals();

	const ECameraPerspective LocalViewing = GetLocalViewingPerspective();
	const bool bLocalChanged = (LastBroadcastLocalPerspective != LocalViewing);

	if (bForceBroadcast || !bHasBroadcastInitialPerspective || bEffectiveChanged || bLocalChanged)
	{
		bHasBroadcastInitialPerspective = true;
		LastBroadcastEffectivePerspective = EffectivePerspective;
		LastBroadcastLocalPerspective = LocalViewing;

		UE_LOGF(LogYanCamera, Log, "CameraStateComponent [%ls] 视角仲裁完成 Effective=[%d] LocalViewing=[%d]",
			*GetNameSafe(GetOwner()), static_cast<int32>(EffectivePerspective), static_cast<int32>(LocalViewing));

		OnPerspectiveChanged.Broadcast(EffectivePerspective, LocalViewing);
	}
}

void UCameraStateComponent::SyncPerspectiveGameplayTags()
{
	AActor* OwnerActor = GetOwner();
	UAbilitySystemComponent* CurrentASC = OwnerActor ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(OwnerActor) : nullptr;
	if (UAbilitySystemComponent* PrevASC = TaggedPerspectiveASC.Get(); PrevASC && PrevASC != CurrentASC)
	{
		PrevASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_FirstPerson, 0);
		PrevASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_ThirdPerson, 0);
	}

	TaggedPerspectiveASC = CurrentASC;
	if (!CurrentASC)
	{
		return;
	}

	const bool bFirstPerson = (EffectivePerspective == ECameraPerspective::FirstPerson);
	CurrentASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_FirstPerson, bFirstPerson ? 1 : 0);
	CurrentASC->SetLooseGameplayTagCount(CameraGameplayTags::State_Perspective_ThirdPerson, bFirstPerson ? 0 : 1);
}

void UCameraStateComponent::SyncADSGameplayTag()
{
	AActor* OwnerActor = GetOwner();
	UAbilitySystemComponent* DesiredASC = (bIsAimingDownSights && OwnerActor)
		? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(OwnerActor)
		: nullptr;
	UAbilitySystemComponent* PreviousASC = TaggedADSASC.Get();
	if (DesiredASC == PreviousASC)
	{
		return;
	}

	static const FGameplayTag SteadyAimingTag = FGameplayTag::RequestGameplayTag(TEXT("EM.Weapon.SteadyAimingCamera"), false);
	if (!SteadyAimingTag.IsValid())
	{
		return;
	}

	if (PreviousASC)
	{
		PreviousASC->RemoveLooseGameplayTag(SteadyAimingTag);
	}

	TaggedADSASC = DesiredASC;
	if (DesiredASC)
	{
		DesiredASC->AddLooseGameplayTag(SteadyAimingTag);
	}
}

bool UCameraStateComponent::ShouldRenderFirstPersonMeshes(ECameraPerspective LocalViewingPerspective) const
{
	const APawn* OwnerPawn = GetPawn<APawn>();
	if (!OwnerPawn || LocalViewingPerspective != ECameraPerspective::FirstPerson)
	{
		return false;
	}

	if (!AGameplayCameraManager::IsPawnLocallyViewedByAnyPlayer(OwnerPawn))
	{
		return false;
	}

	// 运行时 3P 向 1P 拉近过程中，若相机尚未进入眼位距离阈值则暂留 3P 模型以防穿模闪现
	if (FirstPersonVisualSwitchDistance > 0.0f)
	{
		if (const AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn))
		{
			if (ViewingManager->HasEvaluatedCameraPose())
			{
				FVector EyeLocation = OwnerPawn->GetPawnViewLocation();
				if (const IPerspectiveVisualTarget* VisualTarget = Cast<IPerspectiveVisualTarget>(OwnerPawn))
				{
					if (const USkeletalMeshComponent* FPMesh = VisualTarget->GetFirstPersonMesh())
					{
						const FName EyeSocket = VisualTarget->GetFirstPersonEyeSocketName();
						static const FName FallbackHeadSocket(TEXT("head"));
						if (!EyeSocket.IsNone() && FPMesh->DoesSocketExist(EyeSocket))
						{
							EyeLocation = FPMesh->GetSocketLocation(EyeSocket);
						}
						else if (FPMesh->DoesSocketExist(FallbackHeadSocket))
						{
							EyeLocation = FPMesh->GetSocketLocation(FallbackHeadSocket);
						}
					}
				}

				const double DistanceToEye = FVector::Dist(ViewingManager->GetLastEvaluatedCameraLocation(), EyeLocation);
				if (DistanceToEye > static_cast<double>(FirstPersonVisualSwitchDistance))
				{
					return false;
				}
			}
		}
	}

	return true;
}

void UCameraStateComponent::RefreshPerspectiveVisuals()
{
	const ECameraPerspective LocalViewing = GetLocalViewingPerspective();
	const bool bRenderFirstPerson = ShouldRenderFirstPersonMeshes(LocalViewing);
	ApplyVisualState(bRenderFirstPerson, LocalViewing);
}

void UCameraStateComponent::ApplyVisualState(bool bRenderFirstPerson, ECameraPerspective LocalViewingPerspective)
{
	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		return;
	}

	LastAppliedRenderFirstPerson = bRenderFirstPerson;

	if (IPerspectiveVisualTarget* VisualTarget = Cast<IPerspectiveVisualTarget>(OwnerActor))
	{
		if (USkeletalMeshComponent* FPMesh = VisualTarget->GetFirstPersonMesh())
		{
			FPMesh->SetOnlyOwnerSee(true);
			FPMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
			FPMesh->SetVisibility(bRenderFirstPerson);
		}

		if (USkeletalMeshComponent* TPMesh = VisualTarget->GetThirdPersonMesh())
		{
			TPMesh->SetOwnerNoSee(bRenderFirstPerson);
			TPMesh->SetCastHiddenShadow(true);
			TPMesh->SetFirstPersonPrimitiveType(bRenderFirstPerson
				? EFirstPersonPrimitiveType::WorldSpaceRepresentation
				: EFirstPersonPrimitiveType::None);
		}

		VisualTarget->OnPerspectiveVisualsApplied(LocalViewingPerspective);
	}

	if (const UModularPawnComponent_CharacterParts* Parts = OwnerActor->FindComponentByClass<UModularPawnComponent_CharacterParts>())
	{
		for (AActor* PartActor : Parts->GetCharacterPartActors())
		{
			if (!IsValid(PartActor))
			{
				continue;
			}

			TInlineComponentArray<UPrimitiveComponent*> Primitives(PartActor);
			for (UPrimitiveComponent* Primitive : Primitives)
			{
				if (IsValid(Primitive))
				{
					Primitive->SetOwnerNoSee(bRenderFirstPerson);
					Primitive->SetCastHiddenShadow(true);
					Primitive->SetFirstPersonPrimitiveType(bRenderFirstPerson
						? EFirstPersonPrimitiveType::WorldSpaceRepresentation
						: EFirstPersonPrimitiveType::None);
				}
			}
		}
	}

	if (const UEquipmentManagerComponent* EquipmentManager = OwnerActor->FindComponentByClass<UEquipmentManagerComponent>())
	{
		if (UEquipmentInstance* ActiveEquipment = EquipmentManager->GetActiveInstance())
		{
			ActiveEquipment->RefreshCosmetics();
		}
	}
}

void UCameraStateComponent::SyncActiveModifierRigs()
{
	const APawn* OwnerPawn = GetPawn<APawn>();
	AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn);

	if (!ViewingManager || !CameraCatalog)
	{
		// 角色不再被本地观看时立即移除 Global/Visual 修饰器，防止其残留到新目标或在上下文销毁后被 PersistentBlendStack 永久冻结
		StopAllLocalModifiersAndOverrides(/*bImmediately=*/!ViewingManager);
		return;
	}

	TArray<FCameraShotEntry> AllEntries;
	GatherAllActiveShots(AllEntries);

	// 收集当前仍然存活的 Global / Visual 条目编号
	TSet<int32> DesiredEntryIds;
	for (const FCameraShotEntry& Entry : AllEntries)
	{
		if (Entry.Layer == ECameraShotLayer::Global || Entry.Layer == ECameraShotLayer::Visual)
		{
			DesiredEntryIds.Add(Entry.EntryId);
		}
	}

	// 停用已经移除的修饰器 Rig 与参数覆写
	for (int32 Index = RunningModifiers.Num() - 1; Index >= 0; --Index)
	{
		const FActiveModifierInstance& Running = RunningModifiers[Index];
		if (!DesiredEntryIds.Contains(Running.SourceEntryId))
		{
			if (Running.RigInstanceID.IsValid())
			{
				ViewingManager->StopCameraModifierRig(Running.RigInstanceID, /*bImmediately=*/false);
			}
			if (Running.ParameterOverrideHandle != INDEX_NONE)
			{
				ViewingManager->StopParameterOverrides(Running.ParameterOverrideHandle, /*bImmediately=*/false);
			}
			RunningModifiers.RemoveAt(Index);
		}
	}

	// 启动新增的 Global / Visual 修饰器 Rig 与参数覆写
	for (const FCameraShotEntry& Entry : AllEntries)
	{
		if (Entry.Layer != ECameraShotLayer::Global && Entry.Layer != ECameraShotLayer::Visual)
		{
			continue;
		}

		const bool bAlreadyRunning = RunningModifiers.ContainsByPredicate([EntryId = Entry.EntryId](const FActiveModifierInstance& Running)
		{
			return Running.SourceEntryId == EntryId;
		});
		if (bAlreadyRunning)
		{
			continue;
		}

		FCameraShotConfig Config;
		if (!CameraCatalog->FindShotConfig(Entry.ShotTag, Config))
		{
			continue;
		}

		FActiveModifierInstance Instance;
		Instance.SourceEntryId = Entry.EntryId;
		Instance.ShotTag = Entry.ShotTag;

		if (Config.CameraRig)
		{
			if (Entry.Layer == ECameraShotLayer::Global)
			{
				Instance.RigInstanceID = ViewingManager->StartManagedGlobalModifierRig(Config.CameraRig, Entry.Priority);
			}
			else if (Entry.Layer == ECameraShotLayer::Visual)
			{
				Instance.RigInstanceID = ViewingManager->StartManagedVisualModifierRig(Config.CameraRig, Entry.Priority);
			}
		}

		if (!Config.ParameterOverrides.IsEmpty())
		{
			Instance.ParameterOverrideHandle = ViewingManager->StartParameterOverrides(Config.ParameterOverrides);
		}

		if (Instance.RigInstanceID.IsValid() || Instance.ParameterOverrideHandle != INDEX_NONE)
		{
			RunningModifiers.Add(Instance);
		}
	}
}

void UCameraStateComponent::StopAllLocalModifiersAndOverrides(bool bImmediately)
{
	AGameplayCameraManager* Manager = AGameplayCameraManager::FindManagerViewingPawn(GetPawn<APawn>());
	if (!Manager)
	{
		Manager = AGameplayCameraManager::FindForLocalPlayer(this);
	}

	if (Manager)
	{
		for (const FActiveModifierInstance& Running : RunningModifiers)
		{
			if (Running.RigInstanceID.IsValid())
			{
				Manager->StopCameraModifierRig(Running.RigInstanceID, bImmediately);
			}
			if (Running.ParameterOverrideHandle != INDEX_NONE)
			{
				Manager->StopParameterOverrides(Running.ParameterOverrideHandle, bImmediately);
			}
		}

		for (const FActiveParameterHandleRecord& Record : ActiveParameterHandles)
		{
			if (Record.ManagerHandle != INDEX_NONE)
			{
				Manager->StopParameterOverrides(Record.ManagerHandle, bImmediately);
			}
		}
	}

	RunningModifiers.Reset();
	ActiveParameterHandles.Reset();
}

void UCameraStateComponent::BindMoverDelegates()
{
	AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		return;
	}

	if (UMoverComponent* Mover = OwnerActor->FindComponentByClass<UMoverComponent>())
	{
		if (BoundMover.Get() != Mover)
		{
			UnbindMoverDelegates();
			BoundMover = Mover;
			Mover->OnMovementModeChanged.AddUniqueDynamic(this, &ThisClass::HandleMoverMovementModeChanged);

			if (UCharacterMoverComponent* CharMover = Cast<UCharacterMoverComponent>(Mover))
			{
				BoundCharacterMover = CharMover;
				bCrouchStance = CharMover->IsCrouching();
				CharMover->OnStanceChanged.AddUniqueDynamic(this, &ThisClass::HandleMoverStanceChanged);
			}

			HandleMoverMovementModeChanged(NAME_None, Mover->GetMovementModeName());
		}
	}
}

void UCameraStateComponent::UnbindMoverDelegates()
{
	if (UMoverComponent* Mover = BoundMover.Get())
	{
		Mover->OnMovementModeChanged.RemoveDynamic(this, &ThisClass::HandleMoverMovementModeChanged);
	}
	if (UCharacterMoverComponent* CharMover = BoundCharacterMover.Get())
	{
		CharMover->OnStanceChanged.RemoveDynamic(this, &ThisClass::HandleMoverStanceChanged);
	}
	BoundMover.Reset();
	BoundCharacterMover.Reset();
}

void UCameraStateComponent::HandleMoverMovementModeChanged(const FName& PreviousMovementModeName, const FName& NewMovementModeName)
{
	const FGameplayTag NewModeTag = CameraCatalog ? CameraCatalog->FindMoverModifierTag(NewMovementModeName) : FGameplayTag();
	if (NewModeTag == ActiveMoverModeModifierTag)
	{
		return;
	}

	if (ActiveMoverModeModifierHandle.IsValid())
	{
		PopCameraShot(ActiveMoverModeModifierHandle);
		ActiveMoverModeModifierHandle.Reset();
	}

	ActiveMoverModeModifierTag = NewModeTag;

	if (NewModeTag.IsValid())
	{
		FCameraShotRequest Request;
		Request.ShotTag = NewModeTag;
		Request.LayerOverride = ECameraShotLayer::Global;
		Request.bOverrideLayer = true;
		Request.bLocalOnly = true;
		Request.SourceObject = BoundMover.Get();
		ActiveMoverModeModifierHandle = PushCameraShot(Request);
	}
}

void UCameraStateComponent::HandleMoverStanceChanged(EStanceMode OldStance, EStanceMode NewStance)
{
	bCrouchStance = (NewStance == EStanceMode::Crouch);
}

void UCameraStateComponent::UpdateMoverCameraModifiers(FName CurrentMovementModeName, bool bIsSprinting, bool bIsWallGrinding)
{
	if (!CameraCatalog)
	{
		return;
	}

	// 若尚未通过回调同步模式，确保当前模式修饰器与实际模式一致
	if (const FGameplayTag ExpectedModeTag = CameraCatalog->FindMoverModifierTag(CurrentMovementModeName);
		ExpectedModeTag != ActiveMoverModeModifierTag)
	{
		HandleMoverMovementModeChanged(NAME_None, CurrentMovementModeName);
	}

	// 冲刺 Global 修饰器
	if (bIsSprinting && !ActiveSprintModifierHandle.IsValid())
	{
		FCameraShotConfig Config;
		if (CameraCatalog->FindShotConfig(CameraGameplayTags::Camera_Modifier_Sprint, Config))
		{
			FCameraShotRequest Request;
			Request.ShotTag = CameraGameplayTags::Camera_Modifier_Sprint;
			Request.LayerOverride = ECameraShotLayer::Global;
			Request.bOverrideLayer = true;
			Request.bLocalOnly = true;
			Request.SourceObject = BoundMover.Get();
			ActiveSprintModifierHandle = PushCameraShot(Request);
		}
	}
	else if (!bIsSprinting && ActiveSprintModifierHandle.IsValid())
	{
		PopCameraShot(ActiveSprintModifierHandle);
		ActiveSprintModifierHandle.Reset();
	}

	// 贴墙滑行 Global 修饰器
	if (bIsWallGrinding && !ActiveWallGrindModifierHandle.IsValid())
	{
		FCameraShotConfig Config;
		if (CameraCatalog->FindShotConfig(CameraGameplayTags::Camera_Modifier_WallGrind, Config))
		{
			FCameraShotRequest Request;
			Request.ShotTag = CameraGameplayTags::Camera_Modifier_WallGrind;
			Request.LayerOverride = ECameraShotLayer::Global;
			Request.bOverrideLayer = true;
			Request.bLocalOnly = true;
			Request.SourceObject = BoundMover.Get();
			ActiveWallGrindModifierHandle = PushCameraShot(Request);
		}
	}
	else if (!bIsWallGrinding && ActiveWallGrindModifierHandle.IsValid())
	{
		PopCameraShot(ActiveWallGrindModifierHandle);
		ActiveWallGrindModifierHandle.Reset();
	}
}

void UCameraStateComponent::UpdateCameraVariables(float DeltaTime)
{
	const AActor* OwnerActor = GetOwner();
	if (!IsValid(OwnerActor))
	{
		return;
	}

	const UMoverComponent* Mover = BoundMover.Get();
	const FMoverAnimData MoverData = UMoverAnimLibrary::GetAnimData(Mover);
	const FName CurrentModeName = Mover ? Mover->GetMovementModeName() : NAME_None;
	const bool bIsWallGrinding = Mover && Mover->HasGameplayTag(Mover_IsWallGrinding, /*bExactMatch=*/false);

	static const FName SlidingModeName(TEXT("Sliding"));
	const bool bSliding = MoverData.bIsSliding || CurrentModeName == SlidingModeName;
	const bool bCrouching = bCrouchStance || MoverData.bIsCrouching;

	TargetCrouchOffsetZ = (bCrouching || bSliding) ? CrouchCameraOffsetZ : 0.0f;
	SmoothedCrouchOffsetZ = CrouchOffsetInterpSpeed > 0.0f
		? FMath::FInterpTo(SmoothedCrouchOffsetZ, TargetCrouchOffsetZ, DeltaTime, CrouchOffsetInterpSpeed)
		: TargetCrouchOffsetZ;

	const float TargetADS = bIsAimingDownSights ? 1.0f : 0.0f;
	SmoothedADSAlpha = ADSInterpSpeed > 0.0f
		? FMath::FInterpTo(SmoothedADSAlpha, TargetADS, DeltaTime, ADSInterpSpeed)
		: TargetADS;

	const FVector Velocity = Mover ? MoverData.Velocity : OwnerActor->GetVelocity();
	CurrentSpeedRatio = ReferenceMaxSpeed > KINDA_SMALL_NUMBER
		? static_cast<float>(Velocity.Size2D() / static_cast<double>(ReferenceMaxSpeed))
		: 0.0f;

	if (bIsWallGrinding)
	{
		const FVector RightVector = OwnerActor->GetActorRightVector();
		const double LateralDot = FVector::DotProduct(RightVector, Velocity.GetSafeNormal2D());
		CurrentWallGrindSide = LateralDot >= 0.0 ? 1.0f : -1.0f;
	}
	else
	{
		CurrentWallGrindSide = 0.0f;
	}

	UpdateMoverCameraModifiers(CurrentModeName, MoverData.bIsSprinting, bIsWallGrinding);

	// 将双精度玩法状态写入 GameplayCameraComponent 的 InitialResult VariableTable
	if (!CameraCatalog)
	{
		return;
	}

	UGameplayCameraComponentBase* CameraComp = OwnerActor->FindComponentByClass<UGameplayCameraComponentBase>();
	if (!CameraComp || !CameraComp->HasEvaluationContext())
	{
		return;
	}

	TSharedPtr<UE::Cameras::FCameraEvaluationContext> Context = CameraComp->GetEvaluationContext();
	if (!Context.IsValid())
	{
		return;
	}

	UE::Cameras::FCameraVariableTable& VariableTable = Context->GetInitialResult().VariableTable;
	const FCameraVariableBindingTable& Bindings = CameraCatalog->GetVariableBindings();

	WriteScalarVariable(VariableTable, Bindings.SpeedRatio, static_cast<double>(CurrentSpeedRatio));
	WriteScalarVariable(VariableTable, Bindings.TargetADSAlpha, static_cast<double>(TargetADS));
	WriteScalarVariable(VariableTable, Bindings.SmoothedADSAlpha, static_cast<double>(SmoothedADSAlpha));
	WriteScalarVariable(VariableTable, Bindings.TargetCrouchOffsetZ, static_cast<double>(TargetCrouchOffsetZ));
	WriteScalarVariable(VariableTable, Bindings.SmoothedCrouchOffsetZ, static_cast<double>(SmoothedCrouchOffsetZ));
	WriteScalarVariable(VariableTable, Bindings.WallGrindSide, static_cast<double>(CurrentWallGrindSide));

	FCameraShotEntry ActiveMainShot;
	const bool bHasMainShot = GetActiveMainShot(ActiveMainShot);
	const double ElapsedShotTime = bHasMainShot
		? FMath::Max(0.0, static_cast<double>(GetNetworkServerTimeSeconds(GetWorld()) - ActiveMainShot.StartServerTime))
		: 0.0;
	WriteScalarVariable(VariableTable, Bindings.ShotElapsedTime, ElapsedShotTime);
	WriteScalarVariable(VariableTable, Bindings.ShotScalarParam, bHasMainShot ? static_cast<double>(ActiveMainShot.ScalarParam) : 0.0);

	AActor* FocusActor = bHasMainShot ? ActiveMainShot.FocusTarget.Get() : nullptr;
	if (Bindings.FocusTargetLocation)
	{
		const FVector3d FocusLoc = IsValid(FocusActor) ? FVector3d(FocusActor->GetActorLocation()) : FVector3d::ZeroVector;
		VariableTable.SetValue<UVector3dCameraVariable>(Bindings.FocusTargetLocation, FocusLoc, /*bCreateIfMissing=*/true);
	}
	if (Bindings.HasFocusTarget)
	{
		VariableTable.SetValue<UBooleanCameraVariable>(Bindings.HasFocusTarget, IsValid(FocusActor), /*bCreateIfMissing=*/true);
	}
	if (Bindings.IsFirstPerson)
	{
		const bool bIsFP = (GetLocalViewingPerspective() == ECameraPerspective::FirstPerson);
		VariableTable.SetValue<UBooleanCameraVariable>(Bindings.IsFirstPerson, bIsFP, /*bCreateIfMissing=*/true);
	}

	if (const AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(GetPawn<APawn>()))
	{
		WriteScalarVariable(VariableTable, Bindings.SpectatorOrbitDistance, static_cast<double>(ViewingManager->GetSpectatorOrbitDistance()));
	}
}

void UCameraStateComponent::BroadcastActiveMainShotIfChanged()
{
	const FGameplayTag CurrentMainTag = GetActiveMainShotTag();
	if (CurrentMainTag != LastBroadcastMainShotTag)
	{
		LastBroadcastMainShotTag = CurrentMainTag;
		OnCameraShotChanged.Broadcast(CurrentMainTag);
	}
}

void UCameraStateComponent::GatherAllActiveShots(TArray<FCameraShotEntry>& OutEntries) const
{
	OutEntries.Reserve(ReplicatedShots.Items.Num() + LocalOnlyShots.Num());
	OutEntries.Append(ReplicatedShots.Items);
	OutEntries.Append(LocalOnlyShots);
}

bool UCameraStateComponent::IsEquipmentFirstPersonViewed() const
{
	return ShouldRenderFirstPersonMeshes(GetLocalViewingPerspective());
}

float UCameraStateComponent::GetEquipmentAimingAlpha() const
{
	return SmoothedADSAlpha;
}

USkeletalMeshComponent* UCameraStateComponent::GetEquipmentAttachMesh(bool bFirstPerson) const
{
	if (const IPerspectiveVisualTarget* VisualTarget = Cast<IPerspectiveVisualTarget>(GetOwner()))
	{
		return bFirstPerson ? VisualTarget->GetFirstPersonMesh() : VisualTarget->GetThirdPersonMesh();
	}
	return nullptr;
}
