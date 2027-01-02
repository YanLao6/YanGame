#include "Camera/GameplayCameraManager.h"

#include "Actions/AimAtActorCameraAction.h"
#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/CameraDirectorEvaluator.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraEvaluationContextStack.h"
#include "Core/CameraOperation.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraSystemEvaluator.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableTable.h"
#include "Engine/World.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpectatorPawn.h"
#include "Nodes/Blends/SmoothBlendCameraNode.h"
#include "Player/YanPlayerState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayCameraManager)

namespace
{
	float ApplyBlendCurve(float Alpha, ECameraVariableSetterBlendType BlendType)
	{
		const float Clamped = FMath::Clamp(Alpha, 0.0f, 1.0f);
		switch (BlendType)
		{
		case ECameraVariableSetterBlendType::None:
			return Clamped >= 1.0f ? 1.0f : 0.0f;
		case ECameraVariableSetterBlendType::SmoothStep:
			return FMath::SmoothStep(0.0f, 1.0f, Clamped);
		case ECameraVariableSetterBlendType::SmootherStep:
			return Clamped * Clamped * Clamped * (Clamped * (Clamped * 6.0f - 15.0f) + 10.0f);
		case ECameraVariableSetterBlendType::Linear:
		default:
			return Clamped;
		}
	}

	UGameplayCameraComponentBase* FindManagedGameplayCamera(AActor* Actor)
	{
		if (!IsValid(Actor))
		{
			return nullptr;
		}

		TInlineComponentArray<UGameplayCameraComponentBase*> CameraComponents(Actor);
		for (UGameplayCameraComponentBase* CameraComp : CameraComponents)
		{
			if (IsValid(CameraComp) && !CameraComp->bRunStandaloneCameraSystem)
			{
				return CameraComp;
			}
		}

		return nullptr;
	}

	// FActorCameraEvaluationContext 不会主动维护 InitialResult.bIsValid，每帧同步以免 BlendStack 报初始结果无效警告
	void SyncUnmanagedViewTargetInitialResult(UE::Cameras::FCameraSystemEvaluator* Evaluator, const AActor* TargetActor)
	{
		if (!Evaluator)
		{
			return;
		}

		TSharedPtr<UE::Cameras::FCameraEvaluationContext> ActiveContext;
		Evaluator->GetEvaluationContextStack().FindContextByPredicate(
			[&ActiveContext](TSharedRef<UE::Cameras::FCameraEvaluationContext> Context)
			{
				ActiveContext = Context;
				return false;
			});

		if (!ActiveContext.IsValid() || Cast<UGameplayCameraComponentBase>(ActiveContext->GetOwner()) != nullptr)
		{
			return;
		}

		UE::Cameras::FCameraNodeEvaluationResult& InitialResult = ActiveContext->GetInitialResult();
		if (IsValid(TargetActor))
		{
			InitialResult.CameraPose.SetTransform(TargetActor->GetActorTransform(), /*bForceSet=*/true);
		}
		InitialResult.bIsValid = true;
	}
}

float AGameplayCameraManager::FActiveParameterOverride::ComputeWeight() const
{
	switch (State)
	{
	case EBlendState::BlendIn:
		{
			if (Config.BlendInTime <= KINDA_SMALL_NUMBER)
			{
				return 1.0f;
			}
			return ApplyBlendCurve(ElapsedTime / Config.BlendInTime, Config.BlendType);
		}
	case EBlendState::Full:
		return 1.0f;
	case EBlendState::BlendOut:
		{
			if (Config.BlendOutTime <= KINDA_SMALL_NUMBER)
			{
				return 0.0f;
			}
			const float RemainingRatio = 1.0f - FMath::Clamp(ElapsedTime / Config.BlendOutTime, 0.0f, 1.0f);
			return BlendOutStartWeight * ApplyBlendCurve(RemainingRatio, Config.BlendType);
		}
	default:
		return 0.0f;
	}
}

AGameplayCameraManager::AGameplayCameraManager(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SpectatorOrbitDistance = DefaultOrbitDistance;
}

void AGameplayCameraManager::InitializeFor(APlayerController* PlayerController)
{
	SpectatorOrbitDistance = DefaultOrbitDistance;
	Super::InitializeFor(PlayerController);
}

void AGameplayCameraManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/true);
	ActiveParameterOverrides.Reset();
	ActiveManagedActions.Reset();
	TrackedViewTargetPlayerState.Reset();
	ResolvedViewTargetPawn.Reset();

	Super::EndPlay(EndPlayReason);
}

void AGameplayCameraManager::SetSpectatorViewMode(ESpectatorViewMode Mode)
{
	if (SpectatorViewMode == Mode)
	{
		return;
	}

	const ESpectatorViewMode OldMode = SpectatorViewMode;
	SpectatorViewMode = Mode;

	if (SpectatorViewMode == ESpectatorViewMode::OrbitTarget)
	{
		if (const APawn* TargetPawn = GetResolvedViewTargetPawn())
		{
			if (const AYanPlayerState* TargetPS = TargetPawn->GetPlayerState<AYanPlayerState>())
			{
				SpectatorOrbitRotation = TargetPS->GetReplicatedViewRotation();
			}
			else
			{
				SpectatorOrbitRotation = TargetPawn->GetControlRotation();
			}
			SpectatorOrbitRotation.Roll = 0.0;
			SpectatorOrbitRotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(SpectatorOrbitRotation.Pitch), OrbitPitchMin, OrbitPitchMax);
		}
	}

	UE_LOGF(LogYanCamera, Log, "GameplayCameraManager [%ls] 观战模式切换 [%d] -> [%d]",
		*GetNameSafe(this), static_cast<int32>(OldMode), static_cast<int32>(SpectatorViewMode));

	RefreshPawnCameraState(ResolvedViewTargetPawn.Get());
	OnSpectatorViewModeChanged.Broadcast(OldMode, SpectatorViewMode);
}

APawn* AGameplayCameraManager::GetResolvedViewTargetPawn() const
{
	if (APawn* CachedPawn = ResolvedViewTargetPawn.Get(); IsValid(CachedPawn))
	{
		return CachedPawn;
	}

	if (const APlayerState* TrackedPS = TrackedViewTargetPlayerState.Get(); IsValid(TrackedPS))
	{
		if (APawn* PawnFromPS = ResolvePawnForPlayerState(TrackedPS))
		{
			return PawnFromPS;
		}
	}

	if (APawn* TargetPawn = Cast<APawn>(ViewTarget.Target))
	{
		return IsValid(TargetPawn) ? TargetPawn : nullptr;
	}

	if (const APlayerController* TargetPC = Cast<APlayerController>(ViewTarget.Target))
	{
		if (APawn* PossessedPawn = TargetPC->GetPawn(); IsValid(PossessedPawn))
		{
			return PossessedPawn;
		}
		if (ASpectatorPawn* SpectatorPawn = TargetPC->GetSpectatorPawn(); IsValid(SpectatorPawn))
		{
			return SpectatorPawn;
		}
	}

	return nullptr;
}

bool AGameplayCameraManager::IsPawnLocallyViewed(const APawn* Pawn) const
{
	if (!IsValid(Pawn))
	{
		return false;
	}

	if (PCOwner != nullptr && !PCOwner->IsLocalPlayerController())
	{
		return false;
	}

	return GetResolvedViewTargetPawn() == Pawn;
}

bool AGameplayCameraManager::IsPawnLocallyViewedByAnyPlayer(const APawn* Pawn)
{
	if (!IsValid(Pawn))
	{
		return false;
	}

	if (FindManagerViewingPawn(Pawn) != nullptr)
	{
		return true;
	}

	// 无托管 CameraManager 的独立测试或传统控制器场景下，退回本地拥有判断
	if (const APlayerController* PC = Cast<APlayerController>(Pawn->GetController()))
	{
		if (PC->IsLocalPlayerController() && !Cast<AGameplayCameraManager>(PC->PlayerCameraManager))
		{
			return PC->GetViewTarget() == Pawn || PC->GetPawn() == Pawn;
		}
	}

	return false;
}

AGameplayCameraManager* AGameplayCameraManager::FindManagerViewingPawn(const APawn* Pawn)
{
	if (!IsValid(Pawn))
	{
		return nullptr;
	}

	const UWorld* World = Pawn->GetWorld();
	if (!World)
	{
		return nullptr;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (!PC || !PC->IsLocalPlayerController())
		{
			continue;
		}

		if (AGameplayCameraManager* Manager = Cast<AGameplayCameraManager>(PC->PlayerCameraManager))
		{
			if (Manager->IsPawnLocallyViewed(Pawn))
			{
				return Manager;
			}
		}
	}

	return nullptr;
}

AGameplayCameraManager* AGameplayCameraManager::FindForLocalPlayer(const UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC && PC->IsLocalPlayerController())
		{
			if (AGameplayCameraManager* Manager = Cast<AGameplayCameraManager>(PC->PlayerCameraManager))
			{
				return Manager;
			}
		}
	}

	return nullptr;
}

void AGameplayCameraManager::AddSpectatorOrbitInput(float DeltaYaw, float DeltaPitch)
{
	SpectatorOrbitRotation.Yaw = FRotator::ClampAxis(SpectatorOrbitRotation.Yaw + DeltaYaw);
	SpectatorOrbitRotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(SpectatorOrbitRotation.Pitch + DeltaPitch), OrbitPitchMin, OrbitPitchMax);
	SpectatorOrbitRotation.Roll = 0.0;
}

void AGameplayCameraManager::SetSpectatorOrbitRotation(const FRotator& NewRotation)
{
	SpectatorOrbitRotation.Yaw = FRotator::ClampAxis(NewRotation.Yaw);
	SpectatorOrbitRotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(NewRotation.Pitch), OrbitPitchMin, OrbitPitchMax);
	SpectatorOrbitRotation.Roll = 0.0;
}

void AGameplayCameraManager::AdjustSpectatorOrbitDistance(float DeltaDistance)
{
	SpectatorOrbitDistance = FMath::Clamp(SpectatorOrbitDistance + DeltaDistance, OrbitMinDistance, OrbitMaxDistance);
}

APawn* AGameplayCameraManager::ResolvePawnForPlayerState(const APlayerState* InPlayerState)
{
	if (!IsValid(InPlayerState))
	{
		return nullptr;
	}

	if (APawn* DirectPawn = InPlayerState->GetPawn(); IsValid(DirectPawn))
	{
		return DirectPawn;
	}

	if (const AController* OwnerController = Cast<AController>(InPlayerState->GetOwner()))
	{
		if (APawn* ControllerPawn = OwnerController->GetPawn(); IsValid(ControllerPawn))
		{
			return ControllerPawn;
		}
	}

	return nullptr;
}

void AGameplayCameraManager::SetViewTarget(AActor* NewViewTarget, FViewTargetTransitionParams TransitionParams)
{
	EnsureCameraSystemInitialized();

	APawn* OldResolvedPawn = ResolvedViewTargetPawn.Get();
	AActor* EffectiveTarget = NewViewTarget;
	APawn* NewResolvedPawn = nullptr;

	if (APlayerState* TargetPlayerState = Cast<APlayerState>(NewViewTarget))
	{
		TrackedViewTargetPlayerState = TargetPlayerState;
		NewResolvedPawn = ResolvePawnForPlayerState(TargetPlayerState);
		if (NewResolvedPawn)
		{
			EffectiveTarget = NewResolvedPawn;
		}
	}
	else if (APawn* TargetPawn = Cast<APawn>(NewViewTarget))
	{
		NewResolvedPawn = TargetPawn;
		if (TargetPawn->IsA<ASpectatorPawn>())
		{
			TrackedViewTargetPlayerState.Reset();
		}
		else
		{
			TrackedViewTargetPlayerState = TargetPawn->GetPlayerState();
		}
	}
	else if (APlayerController* TargetPC = Cast<APlayerController>(NewViewTarget))
	{
		TrackedViewTargetPlayerState.Reset();
		if (ASpectatorPawn* SpectatorPawn = TargetPC->GetSpectatorPawn(); IsValid(SpectatorPawn))
		{
			NewResolvedPawn = SpectatorPawn;
			EffectiveTarget = SpectatorPawn;
		}
		else if (APawn* PossessedPawn = TargetPC->GetPawn(); IsValid(PossessedPawn))
		{
			NewResolvedPawn = PossessedPawn;
			EffectiveTarget = PossessedPawn;
		}
	}
	else
	{
		TrackedViewTargetPlayerState.Reset();
	}

	const bool bIsLocalViewer = (PCOwner == nullptr || PCOwner->IsLocalPlayerController());
	if (!bIsLocalViewer)
	{
		// 远端玩家在权威端仅维护 ViewTarget 与 ClientSetViewTarget 复制，避免抢占共享 Pawn 的托管求值上下文
		DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
		APlayerCameraManager::SetViewTarget(NewViewTarget, FViewTargetTransitionParams());
	}
	else if (TryActivateManagedCameraForActor(EffectiveTarget, TransitionParams))
	{
		// 走托管 GameplayCameraComponent 路径时同步基类 ViewTarget 与委托，跳过父类 FActorCameraEvaluationContext 包装
		APlayerCameraManager::SetViewTarget(EffectiveTarget, FViewTargetTransitionParams());
	}
	else if (Cast<APlayerState>(EffectiveTarget) != nullptr)
	{
		DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
		APlayerCameraManager::SetViewTarget(EffectiveTarget, FViewTargetTransitionParams());
	}
	else
	{
		DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
		Super::SetViewTarget(EffectiveTarget, TransitionParams);
		SyncUnmanagedViewTargetInitialResult(CameraSystemEvaluator.Get(), EffectiveTarget);
	}

	if (OldResolvedPawn != NewResolvedPawn)
	{
		NotifyResolvedViewTargetPawnChanged(OldResolvedPawn, NewResolvedPawn);
	}
	else
	{
		ResolvedViewTargetPawn = NewResolvedPawn;
		RefreshPawnCameraState(NewResolvedPawn);
	}
}

void AGameplayCameraManager::DoUpdateCamera(float DeltaTime)
{
	SyncTrackedViewTargetPawn();
	if (!ActiveManagedCameraComponent.IsValid())
	{
		SyncUnmanagedViewTargetInitialResult(CameraSystemEvaluator.Get(), ViewTarget.Target);
	}
	UpdateManagedCameraActions(DeltaTime);
	UpdateAndApplyParameterOverrides(DeltaTime);

	Super::DoUpdateCamera(DeltaTime);

	if (CameraSystemEvaluator.IsValid())
	{
		const UE::Cameras::FCameraSystemEvaluationResult& Evaluated = CameraSystemEvaluator->GetEvaluatedResult();
		if (Evaluated.bIsValid)
		{
			bHasEvaluatedCameraPose = true;
			LastEvaluatedCameraLocation = Evaluated.CameraPose.GetLocation();
		}
	}
}

void AGameplayCameraManager::SyncTrackedViewTargetPawn()
{
	APawn* OldResolvedPawn = ResolvedViewTargetPawn.Get();

	const bool bIsLocalViewer = (PCOwner == nullptr || PCOwner->IsLocalPlayerController());

	if (const APlayerState* TrackedPS = TrackedViewTargetPlayerState.Get(); IsValid(TrackedPS))
	{
		APawn* LatestPawn = ResolvePawnForPlayerState(TrackedPS);
		const bool bPawnChanged = LatestPawn != OldResolvedPawn;
		const bool bManagedCameraMissing = bIsLocalViewer && IsValid(LatestPawn) && !ActiveManagedCameraComponent.IsValid() && FindManagedGameplayCamera(LatestPawn) != nullptr;

		if (bPawnChanged || bManagedCameraMissing)
		{
			UE_LOGF(LogYanCamera, Log, "GameplayCameraManager [%ls] 检测到被观战 PlayerState [%ls] 的 Pawn 变更 [%ls] -> [%ls]，执行热重绑",
				*GetNameSafe(this), *GetNameSafe(TrackedPS), *GetNameSafe(OldResolvedPawn), *GetNameSafe(LatestPawn));

			if (!bIsLocalViewer)
			{
				DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
				APlayerCameraManager::SetViewTarget(const_cast<APlayerState*>(TrackedPS), FViewTargetTransitionParams());
			}
			else if (IsValid(LatestPawn))
			{
				if (TryActivateManagedCameraForActor(LatestPawn, FViewTargetTransitionParams()))
				{
					APlayerCameraManager::SetViewTarget(LatestPawn, FViewTargetTransitionParams());
				}
				else
				{
					DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
					Super::SetViewTarget(LatestPawn, FViewTargetTransitionParams());
					SyncUnmanagedViewTargetInitialResult(CameraSystemEvaluator.Get(), LatestPawn);
				}
			}
			else
			{
				DeactivateActiveManagedCamera(/*bDeactivateAllRigs=*/false);
				APlayerCameraManager::SetViewTarget(const_cast<APlayerState*>(TrackedPS), FViewTargetTransitionParams());
			}

			NotifyResolvedViewTargetPawnChanged(OldResolvedPawn, LatestPawn);
		}
		return;
	}

	// 自由视角下，若 SpectatorPawn 晚于 SetViewTarget 生成则自动补挂其托管相机
	if (bIsLocalViewer && PCOwner != nullptr && PCOwner->IsInState(NAME_Spectating))
	{
		if (ASpectatorPawn* SpectatorPawn = PCOwner->GetSpectatorPawn(); IsValid(SpectatorPawn))
		{
			if (OldResolvedPawn != SpectatorPawn && !TrackedViewTargetPlayerState.IsValid())
			{
				if (TryActivateManagedCameraForActor(SpectatorPawn, FViewTargetTransitionParams()))
				{
					APlayerCameraManager::SetViewTarget(SpectatorPawn, FViewTargetTransitionParams());
					NotifyResolvedViewTargetPawnChanged(OldResolvedPawn, SpectatorPawn);
				}
			}
		}
	}
}

bool AGameplayCameraManager::TryActivateManagedCameraForActor(AActor* TargetActor, const FViewTargetTransitionParams& TransitionParams)
{
	using namespace UE::Cameras;

	UGameplayCameraComponentBase* ManagedCamera = FindManagedGameplayCamera(TargetActor);
	if (!ManagedCamera)
	{
		return false;
	}

	EnsureCameraSystemInitialized();
	if (!CameraSystemEvaluator.IsValid())
	{
		return false;
	}

	UGameplayCameraComponentBase* PreviousManagedCamera = ActiveManagedCameraComponent.Get();
	if (PreviousManagedCamera && PreviousManagedCamera != ManagedCamera)
	{
		DeactivateGameplayCamera(PreviousManagedCamera, /*bDeactivateAllCameraRigs=*/false);
	}

	APlayerController* OwningPC = GetOwningPlayerController();
	TSharedPtr<FCameraEvaluationContext> ExistingContext = ManagedCamera->GetEvaluationContext();
	if (!ExistingContext.IsValid() || ExistingContext->GetPlayerController() != OwningPC)
	{
		ManagedCamera->ActivateCameraForPlayerController(OwningPC, /*bSetAsViewTarget=*/false);
		ExistingContext = ManagedCamera->GetEvaluationContext();
	}

	if (!ExistingContext.IsValid())
	{
		UE_LOGF(LogYanCamera, Warning, "GameplayCameraManager [%ls] 无法为 [%ls.%ls] 建立求值上下文",
			*GetNameSafe(this), *GetNameSafe(TargetActor), *GetNameSafe(ManagedCamera));
		return false;
	}

	if (PreviousManagedCamera != ManagedCamera || !ExistingContext->IsActive())
	{
		ActivateGameplayCamera(ManagedCamera, EGameplayCameraComponentActivationMode::Push);
	}

	if (TransitionParams.BlendTime > 0.0f)
	{
		if (FCameraDirectorEvaluator* DirectorEvaluator = ExistingContext->GetDirectorEvaluator())
		{
			USmoothBlendCameraNode* BlendNode = NewObject<USmoothBlendCameraNode>(GetTransientPackage());
			BlendNode->SetDefaultBlendTime(TransitionParams.BlendTime);
			BlendNode->SetCameraBlendType(ESmoothCameraBlendType::SmoothStep);

			UCameraRigTransition* Transition = NewObject<UCameraRigTransition>(GetTransientPackage());
			Transition->Blend = BlendNode;

			DirectorEvaluator->OverrideNextActivationTransition(Transition);
		}
	}

	ActiveManagedCameraComponent = ManagedCamera;
	return true;
}

void AGameplayCameraManager::DeactivateActiveManagedCamera(bool bDeactivateAllRigs)
{
	if (UGameplayCameraComponentBase* ManagedCamera = ActiveManagedCameraComponent.Get())
	{
		if (CameraSystemEvaluator.IsValid())
		{
			DeactivateGameplayCamera(ManagedCamera, bDeactivateAllRigs);
		}
	}
	ActiveManagedCameraComponent.Reset();
}

void AGameplayCameraManager::NotifyResolvedViewTargetPawnChanged(APawn* OldPawn, APawn* NewPawn)
{
	ResolvedViewTargetPawn = NewPawn;

	UE_LOGF(LogYanCamera, Log, "GameplayCameraManager [%ls] 解析观察目标变更 [%ls] -> [%ls]",
		*GetNameSafe(this), *GetNameSafe(OldPawn), *GetNameSafe(NewPawn));

	if (IsValid(OldPawn) && OldPawn != NewPawn)
	{
		RefreshPawnCameraState(OldPawn);
	}
	if (IsValid(NewPawn))
	{
		if (SpectatorViewMode == ESpectatorViewMode::OrbitTarget)
		{
			if (const AYanPlayerState* TargetPS = NewPawn->GetPlayerState<AYanPlayerState>())
			{
				SetSpectatorOrbitRotation(TargetPS->GetReplicatedViewRotation());
			}
		}
		RefreshPawnCameraState(NewPawn);
	}

	OnViewTargetPawnChanged.Broadcast(OldPawn, NewPawn);
}

void AGameplayCameraManager::RefreshPawnCameraState(APawn* Pawn) const
{
	if (!IsValid(Pawn))
	{
		return;
	}

	if (UCameraStateComponent* StateComp = UCameraStateComponent::FindCameraStateComponent(Pawn))
	{
		StateComp->RefreshPerspectiveVisuals();
		StateComp->SyncActiveModifierRigs();
	}
}

FCameraRigInstanceID AGameplayCameraManager::StartManagedGlobalModifierRig(const UCameraRigAsset* CameraRig, int32 OrderKey)
{
	return StartManagedModifierRigOnLayer(CameraRig, ECameraRigLayer::Global, OrderKey);
}

FCameraRigInstanceID AGameplayCameraManager::StartManagedVisualModifierRig(const UCameraRigAsset* CameraRig, int32 OrderKey)
{
	return StartManagedModifierRigOnLayer(CameraRig, ECameraRigLayer::Visual, OrderKey);
}

FCameraRigInstanceID AGameplayCameraManager::StartManagedModifierRigOnLayer(const UCameraRigAsset* CameraRig, ECameraRigLayer Layer, int32 OrderKey)
{
	if (!CameraRig)
	{
		return FCameraRigInstanceID();
	}

	EnsureCameraSystemInitialized();
	if (UGameplayCameraComponentBase* ManagedCamera = ActiveManagedCameraComponent.Get())
	{
		if (TSharedPtr<UE::Cameras::FCameraEvaluationContext> ActiveContext = ManagedCamera->GetEvaluationContext())
		{
			if (ActiveContext->GetInitialResult().bIsValid)
			{
				return IGameplayCameraSystemHost::StartCameraModifierRig(CameraRig, ActiveContext, Layer, OrderKey);
			}
		}
	}

	return Layer == ECameraRigLayer::Visual
		? StartVisualCameraModifierRig(CameraRig, OrderKey)
		: StartGlobalCameraModifierRig(CameraRig, OrderKey);
}

int32 AGameplayCameraManager::StartParameterOverrides(const TArray<FCameraParameterOverrideEntry>& Entries)
{
	if (Entries.IsEmpty())
	{
		return INDEX_NONE;
	}

	const int32 Handle = NextParameterOverrideHandle++;
	bool bAddedAny = false;
	for (const FCameraParameterOverrideEntry& Entry : Entries)
	{
		if (!Entry.Variable)
		{
			continue;
		}

		FActiveParameterOverride Active;
		Active.Handle = Handle;
		Active.Config = Entry;
		Active.State = Entry.BlendInTime > KINDA_SMALL_NUMBER
			? FActiveParameterOverride::EBlendState::BlendIn
			: FActiveParameterOverride::EBlendState::Full;
		Active.ElapsedTime = 0.0f;
		ActiveParameterOverrides.Add(MoveTemp(Active));
		bAddedAny = true;
	}

	return bAddedAny ? Handle : INDEX_NONE;
}

void AGameplayCameraManager::StopParameterOverrides(int32 OverrideHandle, bool bImmediately)
{
	if (OverrideHandle == INDEX_NONE)
	{
		return;
	}

	for (int32 Index = ActiveParameterOverrides.Num() - 1; Index >= 0; --Index)
	{
		FActiveParameterOverride& Item = ActiveParameterOverrides[Index];
		if (Item.Handle != OverrideHandle)
		{
			continue;
		}

		if (bImmediately || Item.Config.BlendOutTime <= KINDA_SMALL_NUMBER)
		{
			ActiveParameterOverrides.RemoveAt(Index);
		}
		else if (Item.State != FActiveParameterOverride::EBlendState::BlendOut)
		{
			Item.BlendOutStartWeight = Item.ComputeWeight();
			Item.State = FActiveParameterOverride::EBlendState::BlendOut;
			Item.ElapsedTime = 0.0f;
		}
	}
}

void AGameplayCameraManager::UpdateAndApplyParameterOverrides(float DeltaTime)
{
	using namespace UE::Cameras;

	if (ActiveParameterOverrides.IsEmpty())
	{
		return;
	}

	FCameraVariableTable* TargetTable = nullptr;
	if (UGameplayCameraComponentBase* ManagedCamera = ActiveManagedCameraComponent.Get())
	{
		if (TSharedPtr<FCameraEvaluationContext> ActiveContext = ManagedCamera->GetEvaluationContext())
		{
			TargetTable = &ActiveContext->GetInitialResult().VariableTable;
		}
	}

	for (int32 Index = ActiveParameterOverrides.Num() - 1; Index >= 0; --Index)
	{
		FActiveParameterOverride& Item = ActiveParameterOverrides[Index];
		Item.ElapsedTime += FMath::Max(DeltaTime, 0.0f);

		if (Item.State == FActiveParameterOverride::EBlendState::BlendIn && Item.ElapsedTime >= Item.Config.BlendInTime)
		{
			Item.State = FActiveParameterOverride::EBlendState::Full;
			Item.ElapsedTime = 0.0f;
		}
		else if (Item.State == FActiveParameterOverride::EBlendState::BlendOut && Item.ElapsedTime >= Item.Config.BlendOutTime)
		{
			ActiveParameterOverrides.RemoveAt(Index);
			continue;
		}

		if (!TargetTable || !Item.Config.Variable)
		{
			continue;
		}

		const float Weight = Item.ComputeWeight();
		const UCameraVariableAsset* Variable = Item.Config.Variable.Get();
		const FCameraVariableID VarId = Variable->GetVariableID();

		switch (Variable->GetVariableType())
		{
		case ECameraVariableType::Double:
			{
				const UDoubleCameraVariable* TypedVar = Cast<UDoubleCameraVariable>(Variable);
				const double BaseValue = TargetTable->GetValue<double>(VarId, TypedVar ? TypedVar->GetDefaultValue() : 0.0);
				const double Blended = FMath::Lerp(BaseValue, Item.Config.ScalarValue, static_cast<double>(Weight));
				if (TypedVar)
				{
					TargetTable->SetValue<UDoubleCameraVariable>(TypedVar, Blended, /*bCreateIfMissing=*/true);
				}
				break;
			}
		case ECameraVariableType::Float:
			{
				const UFloatCameraVariable* TypedVar = Cast<UFloatCameraVariable>(Variable);
				const float BaseValue = TargetTable->GetValue<float>(VarId, TypedVar ? TypedVar->GetDefaultValue() : 0.0f);
				const float Blended = FMath::Lerp(BaseValue, static_cast<float>(Item.Config.ScalarValue), Weight);
				if (TypedVar)
				{
					TargetTable->SetValue<UFloatCameraVariable>(TypedVar, Blended, /*bCreateIfMissing=*/true);
				}
				break;
			}
		case ECameraVariableType::Vector3d:
			{
				const UVector3dCameraVariable* TypedVar = Cast<UVector3dCameraVariable>(Variable);
				const FVector3d BaseValue = TargetTable->GetValue<FVector3d>(VarId, TypedVar ? TypedVar->GetDefaultValue() : FVector3d::ZeroVector);
				const FVector3d Blended = FMath::Lerp(BaseValue, FVector3d(Item.Config.VectorValue), static_cast<double>(Weight));
				if (TypedVar)
				{
					TargetTable->SetValue<UVector3dCameraVariable>(TypedVar, Blended, /*bCreateIfMissing=*/true);
				}
				break;
			}
		case ECameraVariableType::Boolean:
			{
				const UBooleanCameraVariable* TypedVar = Cast<UBooleanCameraVariable>(Variable);
				const bool BaseValue = TargetTable->GetValue<bool>(VarId, TypedVar ? TypedVar->GetDefaultValue() : false);
				const bool Blended = Weight >= 0.5f ? Item.Config.bBoolValue : BaseValue;
				if (TypedVar)
				{
					TargetTable->SetValue<UBooleanCameraVariable>(TypedVar, Blended, /*bCreateIfMissing=*/true);
				}
				break;
			}
		default:
			break;
		}
	}
}

FCameraActionInstanceID AGameplayCameraManager::StartManagedCameraAction(const UCameraAction* ActionTemplate, AActor* TargetActor)
{
	if (!ActionTemplate)
	{
		UE_LOGF(LogYanCamera, Warning, "GameplayCameraManager [%ls] 启动托管镜头动作失败：模板为空", *GetNameSafe(this));
		return FCameraActionInstanceID();
	}

	const uint32 RawId = NextManagedActionId++;
	FManagedAimAction Action;
	Action.ActionId = RawId;
	Action.TimeOut = ActionTemplate->TimeOut;

	if (const UAimAtActorCameraAction* AimTemplate = Cast<UAimAtActorCameraAction>(ActionTemplate))
	{
		Action.TargetActor = TargetActor ? TargetActor : AimTemplate->TargetActor.Get();
		Action.TargetSocketName = AimTemplate->TargetSocketName;
		Action.TargetBoneName = AimTemplate->TargetBoneName;
		Action.LockOnAngleTolerance = FMath::Max(AimTemplate->LockOnAngleTolerance, 0.1f);
		Action.bKeepLock = (AimTemplate->LockOnPolicy == EAimAtCameraActionLockOnPolicy::KeepLock);
	}
	else
	{
		Action.TargetActor = TargetActor;
	}

	if (!Action.TargetActor.IsValid())
	{
		UE_LOGF(LogYanCamera, Warning, "GameplayCameraManager [%ls] 启动镜头动作 [%ls] 失败：目标 Actor 无效",
			*GetNameSafe(this), *GetNameSafe(ActionTemplate));
		return FCameraActionInstanceID();
	}

	ActiveManagedActions.Add(MoveTemp(Action));
	UE_LOGF(LogYanCamera, Log, "GameplayCameraManager [%ls] 启动镜头动作 [%u] 目标 [%ls]",
		*GetNameSafe(this), RawId, *GetNameSafe(TargetActor));

	return MakeActionInstanceID(RawId);
}

bool AGameplayCameraManager::StopManagedCameraAction(FCameraActionInstanceID ActionID)
{
	if (!ActionID.IsValid())
	{
		return false;
	}

	const uint32 RawId = ExtractActionInstanceID(ActionID);
	const int32 Removed = ActiveManagedActions.RemoveAll([RawId](const FManagedAimAction& Item)
	{
		return Item.ActionId == RawId;
	});

	return Removed > 0;
}

void AGameplayCameraManager::UpdateManagedCameraActions(float DeltaTime)
{
	if (ActiveManagedActions.IsEmpty())
	{
		return;
	}

	const FVector CameraLoc = bHasEvaluatedCameraPose ? LastEvaluatedCameraLocation : GetCameraLocation();

	for (int32 Index = ActiveManagedActions.Num() - 1; Index >= 0; --Index)
	{
		FManagedAimAction& Action = ActiveManagedActions[Index];
		Action.ElapsedTime += FMath::Max(DeltaTime, 0.0f);

		if (Action.TimeOut > 0.0f && Action.ElapsedTime >= Action.TimeOut)
		{
			ActiveManagedActions.RemoveAt(Index);
			continue;
		}

		AActor* Target = Action.TargetActor.Get();
		if (!IsValid(Target))
		{
			ActiveManagedActions.RemoveAt(Index);
			continue;
		}

		FVector TargetLocation = Target->GetActorLocation();
		if (!Action.TargetSocketName.IsNone() || !Action.TargetBoneName.IsNone())
		{
			if (const USkeletalMeshComponent* TargetMesh = Target->FindComponentByClass<USkeletalMeshComponent>())
			{
				const FName SocketToQuery = !Action.TargetSocketName.IsNone() ? Action.TargetSocketName : Action.TargetBoneName;
				if (TargetMesh->DoesSocketExist(SocketToQuery))
				{
					TargetLocation = TargetMesh->GetSocketLocation(SocketToQuery);
				}
			}
		}

		const FVector ToTarget = TargetLocation - CameraLoc;
		if (ToTarget.IsNearlyZero())
		{
			continue;
		}

		const FRotator DesiredRotation = ToTarget.Rotation();
		const APawn* ViewedPawn = GetResolvedViewTargetPawn();

		if (SpectatorViewMode == ESpectatorViewMode::OrbitTarget)
		{
			const FRotator NewRot = FMath::RInterpTo(SpectatorOrbitRotation, DesiredRotation, DeltaTime, Action.InterpSpeed);
			SetSpectatorOrbitRotation(NewRot);
			const float RemainingAngle = FMath::Abs(FRotator::NormalizeAxis(DesiredRotation.Yaw - NewRot.Yaw))
				+ FMath::Abs(FRotator::NormalizeAxis(DesiredRotation.Pitch - NewRot.Pitch));
			if (!Action.bKeepLock && RemainingAngle <= Action.LockOnAngleTolerance)
			{
				ActiveManagedActions.RemoveAt(Index);
			}
		}
		else if (PCOwner != nullptr && ViewedPawn != nullptr && ViewedPawn->IsLocallyControlled())
		{
			const FRotator CurrentRot = PCOwner->GetControlRotation();
			const FRotator NewRot = FMath::RInterpTo(CurrentRot, DesiredRotation, DeltaTime, Action.InterpSpeed);
			PCOwner->SetControlRotation(NewRot);

			const float RemainingAngle = FMath::Abs(FRotator::NormalizeAxis(DesiredRotation.Yaw - NewRot.Yaw))
				+ FMath::Abs(FRotator::NormalizeAxis(DesiredRotation.Pitch - NewRot.Pitch));
			if (!Action.bKeepLock && RemainingAngle <= Action.LockOnAngleTolerance)
			{
				ActiveManagedActions.RemoveAt(Index);
			}
		}
		else if (CameraSystemEvaluator.IsValid())
		{
			UE::Cameras::FYawPitchCameraOperation YawPitchOp;
			YawPitchOp.Yaw = UE::Cameras::FConsumableDouble::Absolute(DesiredRotation.Yaw);
			YawPitchOp.Pitch = UE::Cameras::FConsumableDouble::Absolute(DesiredRotation.Pitch);
			CameraSystemEvaluator->ExecuteOperation(YawPitchOp);
		}
	}
}

FCameraActionInstanceID AGameplayCameraManager::MakeActionInstanceID(uint32 RawId)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << RawId;

	FCameraActionInstanceID Result;
	FMemoryReader Reader(Bytes);
	Reader << Result;
	return Result;
}

uint32 AGameplayCameraManager::ExtractActionInstanceID(FCameraActionInstanceID InstanceID)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << InstanceID;

	uint32 RawId = 0;
	FMemoryReader Reader(Bytes);
	Reader << RawId;
	return RawId;
}
