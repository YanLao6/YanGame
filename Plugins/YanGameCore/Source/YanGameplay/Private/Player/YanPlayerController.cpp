// Fill out your copyright notice in the Description page of Project Settings.

#include "Player/YanPlayerController.h"

#include "Camera/CameraStateComponent.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpectatorPawn.h"
#include "GameMode/ModularExperienceGameState.h"
#include "GameMode/YanGameMode.h"
#include "Hero/YanHealthComponent.h"
#include "Hero/YanPawn.h"
#include "ModularTeams.h"
#include "Net/UnrealNetwork.h"
#include "Player/YanPlayerState.h"
#include "YanReplaySubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanPlayerController)

#define LOCTEXT_NAMESPACE "YanPlayerController"

namespace
{
	FText FormatActiveShotLabel(FGameplayTag ShotTag)
	{
		if (!ShotTag.IsValid())
		{
			return FText::GetEmpty();
		}

		FString TagString = ShotTag.ToString();
		static const FString ShotPrefix(TEXT("Camera.Shot."));
		if (TagString.StartsWith(ShotPrefix))
		{
			TagString.RightChopInline(ShotPrefix.Len());
		}

		return FText::FromString(TagString);
	}

	APawn* ResolvePawnForSpectateTarget(const APlayerState* TargetPlayerState)
	{
		if (!IsValid(TargetPlayerState))
		{
			return nullptr;
		}
		if (APawn* DirectPawn = TargetPlayerState->GetPawn(); IsValid(DirectPawn))
		{
			return DirectPawn;
		}
		const AController* TargetController = Cast<AController>(TargetPlayerState->GetOwner());
		APawn* ControllerPawn = TargetController ? TargetController->GetPawn() : nullptr;
		return IsValid(ControllerPawn) ? ControllerPawn : nullptr;
	}
}

AYanPlayerController::AYanPlayerController(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PlayerCameraManagerClass = AGameplayCameraManager::StaticClass();
}

void AYanPlayerController::BeginPlay()
{
	Super::BeginPlay();
	BindCameraManagerDelegates();
}

void AYanPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AutoSpectateSwitchTimerHandle);
	}
	UnbindObservedPawnDelegates();
	UnbindCameraManagerDelegates();

	Super::EndPlay(EndPlayReason);
}

void AYanPlayerController::SpawnPlayerCameraManager()
{
	Super::SpawnPlayerCameraManager();
	BindCameraManagerDelegates();
}

bool AYanPlayerController::ShouldRecordClientReplay()
{
	const UWorld* World = GetWorld();
	return World
		&& !World->IsPlayingReplay()
		&& !IsRunningDedicatedServer()
		&& IsLocalPlayerController()
		&& UYanReplaySubsystem::DoesPlatformSupportReplays()
		&& UYanReplaySubsystem::IsAutoRecordEnabledFor(this);
}

bool AYanPlayerController::TryToRecordClientReplay()
{
	if (!ShouldRecordClientReplay())
	{
		return false;
	}

	UGameInstance* GameInstance = GetGameInstance();
	UYanReplaySubsystem* ReplaySubsystem = GameInstance ? GameInstance->GetSubsystem<UYanReplaySubsystem>() : nullptr;
	if (!ReplaySubsystem)
	{
		return false;
	}

	// 只由首个本地玩家录制，避免分屏时重复录制同一场对局
	if (GameInstance->GetFirstLocalPlayerController() != this)
	{
		return false;
	}

	if (AModularExperienceGameState* GameState = Cast<AModularExperienceGameState>(GetWorld()->GetGameState()))
	{
		// 登记为回放的观察目标，本地回放据此确定跟随视角
		GameState->SetRecorderPlayerState(PlayerState);
		ReplaySubsystem->RecordClientReplay(this);
		return true;
	}

	return false;
}

AYanPlayerState* AYanPlayerController::GetYanPlayerState() const
{
	return Cast<AYanPlayerState>(PlayerState);
}

void AYanPlayerController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	// 观战目标由客户端随时切换，服务端无法预知，故弃用只对 Owner 复制的 TargetViewRotation，
	// 改由被观战者的 PlayerState 广播视角旋转（见 AYanPlayerState::ReplicatedViewRotation）。
	DISABLE_REPLICATED_PROPERTY(APlayerController, TargetViewRotation);
}

void AYanPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	if (BoundCameraManager.Get() != Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		BindCameraManagerDelegates();
	}

	// 仅服务端将自身受控角色（非 SpectatorPawn）的权威观察旋转写入 PlayerState，
	// 杜绝客户端本地覆写导致与权威旋转竞争
	if (HasAuthority())
	{
		if (APawn* PossessedPawn = GetPawn(); IsValid(PossessedPawn) && !PossessedPawn->IsA<ASpectatorPawn>())
		{
			if (AYanPlayerState* YanPlayerState = GetYanPlayerState())
			{
				YanPlayerState->SetReplicatedViewRotation(PossessedPawn->GetViewRotation());
			}
		}
	}

	if (PlayerCameraManager == nullptr)
	{
		return;
	}

	APawn* TargetPawn = nullptr;
	if (const AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		TargetPawn = GameplayCameraManager->GetResolvedViewTargetPawn();
	}
	else
	{
		TargetPawn = PlayerCameraManager->GetViewTargetPawn();
	}

	if (TargetPawn == nullptr)
	{
		return;
	}

	// 观战他人时，从被观战者的 PlayerState 取回视角旋转并让 SpectatorPawn 跟随以维持网络相关性
	if (!TargetPawn->IsLocallyControlled() && !TargetPawn->IsA<ASpectatorPawn>())
	{
		if (const AYanPlayerState* TargetPlayerState = TargetPawn->GetPlayerState<AYanPlayerState>())
		{
			TargetViewRotation = TargetPlayerState->GetReplicatedViewRotation();
		}

		if (GetSpectatorViewMode() != ESpectatorViewMode::FreeCamera)
		{
			FollowSpectateTargetWithSpectatorPawn(TargetPawn);
		}
	}
}

void AYanPlayerController::FollowSpectateTargetWithSpectatorPawn(const APawn* TargetPawn)
{
	ASpectatorPawn* Spectator = GetSpectatorPawn();
	if (Spectator == nullptr || Spectator == TargetPawn)
	{
		return;
	}

	// 服务端在观战状态下用客户端上报的 SpectatorPawn 位置做网络相关性判定
	// （见 APlayerController::GetPlayerViewPoint），不跟随会把被观战者判为不相关而剔除。
	Spectator->SetActorLocation(TargetPawn->GetActorLocation(), /*bSweep=*/false, /*OutSweepHitResult=*/nullptr, ETeleportType::TeleportPhysics);
}

static FVector ResolveCurrentCameraLocation(const APlayerCameraManager* CameraManager)
{
	if (CameraManager == nullptr)
	{
		return FVector::ZeroVector;
	}

	FVector CameraLoc = CameraManager->GetCameraLocation();
	if (const AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(CameraManager);
		GameplayCameraManager != nullptr && GameplayCameraManager->HasEvaluatedCameraPose() && CameraLoc.IsNearlyZero())
	{
		CameraLoc = GameplayCameraManager->GetLastEvaluatedCameraLocation();
	}
	return CameraLoc;
}

void AYanPlayerController::AutoManageActiveCameraTarget(AActor* SuggestedTarget)
{
	// 客户端进入他人观战时，ClientSetViewTarget 可能先于复制下来的 OnRep_Pawn(nullptr) 执行；
	// 此时绝不能让引擎默认的 AutoManageActiveCameraTarget(this) 把 ViewTarget 覆盖回本地 SpectatorPawn。
	const bool bTargetsSelfOrSpectator = SuggestedTarget == this
		|| (IsValid(GetSpectatorPawn()) && SuggestedTarget == GetSpectatorPawn());
	if (IsSpectating() && bTargetsSelfOrSpectator)
	{
		if (GetSpectateTargetPlayerState() != nullptr
			|| (IsValid(GetSpectatorPawn()) && GetViewTarget() == GetSpectatorPawn()))
		{
			return;
		}
	}

	Super::AutoManageActiveCameraTarget(SuggestedTarget);
}

void AYanPlayerController::BeginSpectatingState()
{
	if (const APawn* PreviousPawn = GetPawn())
	{
		SetSpawnLocation(PreviousPawn->GetActorLocation());
	}
	else if (IsLocalController())
	{
		const FVector FallbackLoc = ResolveCurrentCameraLocation(PlayerCameraManager);
		if (!FallbackLoc.IsNearlyZero())
		{
			SetSpawnLocation(FallbackLoc);
		}
	}

	Super::BeginSpectatingState();

	BindCameraManagerDelegates();

	if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		const ESpectatorViewMode InitialMode = GetSpectateTargetPlayerState() != nullptr
			? ESpectatorViewMode::MirrorTarget
			: ESpectatorViewMode::FreeCamera;
		GameplayCameraManager->SetSpectatorViewMode(InitialMode);
	}

	NotifySpectateStatusChanged();
}

void AYanPlayerController::EndSpectatingState()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AutoSpectateSwitchTimerHandle);
	}

	if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		GameplayCameraManager->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
	}

	Super::EndSpectatingState();
	NotifySpectateStatusChanged();
}

bool AYanPlayerController::IsSpectating() const
{
	return IsInState(NAME_Spectating);
}

void AYanPlayerController::EnterSpectate()
{
	if (HasAuthority())
	{
		AuthEnterSpectate();
	}
	else
	{
		ServerEnterSpectate();
	}
}

void AYanPlayerController::LeaveSpectate()
{
	if (HasAuthority())
	{
		AuthLeaveSpectate();
	}
	else
	{
		ServerLeaveSpectate();
	}
}

void AYanPlayerController::ServerEnterSpectate_Implementation()
{
	AuthEnterSpectate();
}

void AYanPlayerController::ServerLeaveSpectate_Implementation()
{
	AuthLeaveSpectate();
}

void AYanPlayerController::AuthEnterSpectate()
{
	if (IsSpectating())
	{
		return;
	}

	SpectateReturnPawn = GetPawn();
	bSavedRetainAbilitySystemOnReturnPawn = false;
	if (AYanPawn* ReturnYanPawn = Cast<AYanPawn>(SpectateReturnPawn.Get()))
	{
		bSavedRetainAbilitySystemOnReturnPawn = ReturnYanPawn->bRetainAbilitySystemOnUnpossess;
		ReturnYanPawn->bRetainAbilitySystemOnUnpossess = true;
	}
	if (const APawn* CurrentPawn = SpectateReturnPawn.Get())
	{
		SetSpawnLocation(CurrentPawn->GetActorLocation());
	}

	// 与 StartSpectatingOnly 相反：本状态可逆，须放行后续的重生请求
	bPlayerIsWaiting = true;

	// 进入观战无对称的引擎入口，服务端与客户端各自切换一次状态
	ChangeState(NAME_Spectating);
	ClientGotoState(NAME_Spectating);

	if (APlayerState* DefaultTarget = FindDefaultSpectateTargetPlayerState())
	{
		SetViewTarget(DefaultTarget);
		AuthSetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
	}
	else
	{
		AuthSetSpectatorViewMode(ESpectatorViewMode::FreeCamera);
	}

	UE_LOGF(LogYanCamera, Log, "YanPlayerController [%ls] 进入观战状态", *GetNameSafe(this));
}

APlayerState* AYanPlayerController::FindDefaultSpectateTargetPlayerState()
{
	APlayerState* Candidate = GetNextViewablePlayer(+1);
	if (!IsValid(Candidate) || Candidate == PlayerState)
	{
		return nullptr;
	}
	return ResolvePawnForSpectateTarget(Candidate) != nullptr ? Candidate : nullptr;
}

void AYanPlayerController::SeedFreeCameraTransformFromCurrentView()
{
	if (!IsLocalController() || PlayerCameraManager == nullptr)
	{
		return;
	}

	const FVector CameraLoc = ResolveCurrentCameraLocation(PlayerCameraManager);
	FRotator CameraRot = PlayerCameraManager->GetCameraRotation();

	CameraRot.Pitch = FMath::Clamp(FRotator::NormalizeAxis(CameraRot.Pitch), -89.0f, 89.0f);
	CameraRot.Yaw = FRotator::ClampAxis(CameraRot.Yaw);
	CameraRot.Roll = 0.0f;

	SetControlRotation(CameraRot);
	SetInitialLocationAndRotation(CameraLoc, CameraRot);
	if (ASpectatorPawn* Spectator = GetSpectatorPawn(); IsValid(Spectator))
	{
		Spectator->SetActorLocation(CameraLoc, /*bSweep=*/false, /*OutSweepHitResult=*/nullptr, ETeleportType::TeleportPhysics);
	}
}

void AYanPlayerController::AuthLeaveSpectate()
{
	if (!IsSpectating())
	{
		return;
	}

	APawn* ReturnPawn = SpectateReturnPawn.Get();
	const bool bRestoreRetainAbilitySystem = bSavedRetainAbilitySystemOnReturnPawn;
	SpectateReturnPawn.Reset();
	bSavedRetainAbilitySystemOnReturnPawn = false;

	if (AYanPawn* ReturnYanPawn = Cast<AYanPawn>(ReturnPawn))
	{
		ReturnYanPawn->bRetainAbilitySystemOnUnpossess = bRestoreRetainAbilitySystem;
	}

	// Possess 内部会切回 Playing 并驱动客户端 ClientRestart，无需手动切状态
	if (IsValid(ReturnPawn) && ReturnPawn->GetController() == nullptr)
	{
		Possess(ReturnPawn);
		return;
	}

	// 原 Pawn 已失效（如死亡销毁），退回常规重生流程
	AGameModeBase* GameMode = GetWorld() != nullptr ? GetWorld()->GetAuthGameMode() : nullptr;
	if (IsValid(GameMode) && GameMode->PlayerCanRestart(this))
	{
		GameMode->RestartPlayer(this);
	}
}

void AYanPlayerController::SpectateNextPlayer()
{
	if (!IsSpectating())
	{
		return;
	}

	if (GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera)
	{
		if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
		{
			GameplayCameraManager->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
		}
	}

	ServerViewNextPlayer();
	NotifySpectateStatusChanged();
}

void AYanPlayerController::SpectatePreviousPlayer()
{
	if (!IsSpectating())
	{
		return;
	}

	if (GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera)
	{
		if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
		{
			GameplayCameraManager->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
		}
	}

	ServerViewPrevPlayer();
	NotifySpectateStatusChanged();
}

void AYanPlayerController::SpectateFreeCamera()
{
	if (IsSpectating())
	{
		SetSpectatorViewMode(ESpectatorViewMode::FreeCamera);
	}
}

void AYanPlayerController::SpectatePlayerState(APlayerState* TargetPlayerState)
{
	if (!IsSpectating())
	{
		return;
	}

	if (GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera)
	{
		if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
		{
			GameplayCameraManager->SetSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
		}
	}

	ServerSpectatePlayerState(TargetPlayerState);
}

void AYanPlayerController::SetSpectatorViewMode(ESpectatorViewMode Mode)
{
	if (HasAuthority())
	{
		AuthSetSpectatorViewMode(Mode);
	}
	else
	{
		ServerRequestSpectatorViewMode(Mode);
	}
}

void AYanPlayerController::CycleSpectatorViewMode()
{
	if (!IsSpectating())
	{
		return;
	}

	const ESpectatorViewMode CurrentMode = GetSpectatorViewMode();
	ESpectatorViewMode NextMode = ESpectatorViewMode::MirrorTarget;
	switch (CurrentMode)
	{
	case ESpectatorViewMode::MirrorTarget:
		NextMode = ESpectatorViewMode::OrbitTarget;
		break;
	case ESpectatorViewMode::OrbitTarget:
		NextMode = ESpectatorViewMode::FreeCamera;
		break;
	case ESpectatorViewMode::FreeCamera:
	default:
		NextMode = ESpectatorViewMode::MirrorTarget;
		break;
	}

	SetSpectatorViewMode(NextMode);
}

ESpectatorViewMode AYanPlayerController::GetSpectatorViewMode() const
{
	if (const AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		return GameplayCameraManager->GetSpectatorViewMode();
	}

	return ESpectatorViewMode::MirrorTarget;
}

void AYanPlayerController::ServerRequestSpectatorViewMode_Implementation(ESpectatorViewMode RequestedMode)
{
	AuthSetSpectatorViewMode(RequestedMode);
}

void AYanPlayerController::AuthSetSpectatorViewMode(ESpectatorViewMode RequestedMode)
{
	ESpectatorViewMode ApprovedMode = RequestedMode;

	if (const UWorld* World = GetWorld())
	{
		if (const AYanGameMode* YanGameMode = World->GetAuthGameMode<AYanGameMode>())
		{
			if (!YanGameMode->CanSpectatorUseViewMode(this, RequestedMode))
			{
				UE_LOGF(LogYanCamera, Warning, "YanPlayerController [%ls] 观战模式请求 [%d] 被 GameMode 策略拒绝，回退 MirrorTarget",
					*GetNameSafe(this), static_cast<int32>(RequestedMode));
				ApprovedMode = ESpectatorViewMode::MirrorTarget;
			}
		}
	}

	if (ApprovedMode != ESpectatorViewMode::FreeCamera && GetSpectateTargetPlayerState() == nullptr && IsSpectating())
	{
		if (APlayerState* DefaultTarget = FindDefaultSpectateTargetPlayerState())
		{
			SetViewTarget(DefaultTarget);
		}
	}

	if (ApprovedMode == ESpectatorViewMode::FreeCamera)
	{
		// 远程客户端先应用视角采样与状态切换，再切换 ViewTarget，使自由视角恰好停在当前观看位置与朝向
		if (!IsLocalController())
		{
			ClientApplySpectatorViewMode(ApprovedMode);
			SetViewTarget(this);
		}
		else
		{
			ApplyApprovedSpectatorViewMode(ApprovedMode);
			SetViewTarget(this);
		}
		return;
	}

	ApplyApprovedSpectatorViewMode(ApprovedMode);

	if (!IsLocalController())
	{
		ClientApplySpectatorViewMode(ApprovedMode);
	}
}

void AYanPlayerController::ClientApplySpectatorViewMode_Implementation(ESpectatorViewMode ApprovedMode)
{
	ApplyApprovedSpectatorViewMode(ApprovedMode);
}

void AYanPlayerController::ApplyApprovedSpectatorViewMode(ESpectatorViewMode ApprovedMode)
{
	if (ApprovedMode == ESpectatorViewMode::FreeCamera && IsLocalController())
	{
		SeedFreeCameraTransformFromCurrentView();
	}

	if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		GameplayCameraManager->SetSpectatorViewMode(ApprovedMode);
	}

	NotifySpectateStatusChanged();
}

void AYanPlayerController::SpectateKillerOrNextAlive(float DelaySeconds)
{
	if (DelaySeconds <= 0.0f)
	{
		ExecuteSpectateKillerOrNextAlive();
		return;
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(
			AutoSpectateSwitchTimerHandle,
			this,
			&ThisClass::ExecuteSpectateKillerOrNextAlive,
			DelaySeconds,
			/*bInLoop=*/false);
	}
}

void AYanPlayerController::ExecuteSpectateKillerOrNextAlive()
{
	if (!IsSpectating())
	{
		return;
	}

	const AYanPlayerState* CurrentTargetPS = Cast<AYanPlayerState>(GetSpectateTargetPlayerState());
	if (!CurrentTargetPS)
	{
		CurrentTargetPS = GetYanPlayerState();
	}

	if (CurrentTargetPS)
	{
		APlayerState* KillerPS = CurrentTargetPS->GetLastKillerPlayerState();
		if (IsValid(KillerPS) && KillerPS != CurrentTargetPS && IsValid(KillerPS->GetPawn()))
		{
			UE_LOGF(LogYanCamera, Log, "YanPlayerController [%ls] 死亡观战自动切换至击杀者 [%ls]",
				*GetNameSafe(this), *KillerPS->GetPlayerName());
			SpectatePlayerState(KillerPS);
			return;
		}
	}

	SpectateNextPlayer();
}

void AYanPlayerController::RouteSpectatorLookInput(float DeltaYaw, float DeltaPitch)
{
	if (!IsSpectating())
	{
		AddYawInput(DeltaYaw);
		AddPitchInput(DeltaPitch);
		return;
	}

	const ESpectatorViewMode CurrentMode = GetSpectatorViewMode();
	if (CurrentMode == ESpectatorViewMode::OrbitTarget)
	{
		if (AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
		{
			GameplayCameraManager->AddSpectatorOrbitInput(DeltaYaw, DeltaPitch);
		}
		return;
	}

	if (CurrentMode == ESpectatorViewMode::FreeCamera)
	{
		AddYawInput(DeltaYaw);
		AddPitchInput(DeltaPitch);
	}
}

void AYanPlayerController::ServerSpectatePlayerState_Implementation(APlayerState* TargetPlayerState)
{
	if (!IsSpectating() || TargetPlayerState == nullptr)
	{
		return;
	}

	AGameModeBase* GameMode = GetWorld() != nullptr ? GetWorld()->GetAuthGameMode() : nullptr;
	if (GameMode == nullptr || !GameMode->CanSpectate(this, TargetPlayerState))
	{
		return;
	}

	// 目标须有存活 Pawn，否则镜头会落到无处可看的 PlayerState 上
	if (ResolvePawnForSpectateTarget(TargetPlayerState) == nullptr)
	{
		return;
	}

	if (GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera)
	{
		ApplyApprovedSpectatorViewMode(ESpectatorViewMode::MirrorTarget);
		if (!IsLocalController())
		{
			ClientApplySpectatorViewMode(ESpectatorViewMode::MirrorTarget);
		}
	}

	// 传 PlayerState 而非 Pawn：被观战者重生换 Pawn 后由 AGameplayCameraManager 热重绑自动跟上
	SetViewTarget(TargetPlayerState);
}

APlayerState* AYanPlayerController::GetSpectateTargetPlayerState() const
{
	if (const AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
	{
		if (APlayerState* TrackedPlayerState = GameplayCameraManager->GetTrackedViewTargetPlayerState())
		{
			return TrackedPlayerState;
		}
	}

	return PlayerCameraManager != nullptr ? PlayerCameraManager->ViewTarget.GetPlayerState() : nullptr;
}

void AYanPlayerController::SetSpectatorStartLocation(const FVector& Location, const FRotator& Rotation)
{
	SetInitialLocationAndRotation(Location, Rotation);

	if (!IsLocalController())
	{
		ClientSetSpectatorStartLocation(Location, Rotation);
	}
}

void AYanPlayerController::ClientSetSpectatorStartLocation_Implementation(FVector Location, FRotator Rotation)
{
	// 已生成的 SpectatorPawn 会被瞬移过去，尚未生成的则按新的 SpawnLocation 生成
	SetInitialLocationAndRotation(Location, Rotation);
}

FSpectateDisplayStatus AYanPlayerController::GetSpectateDisplayStatus() const
{
	FSpectateDisplayStatus Status;
	Status.bIsSpectating = IsSpectating();
	Status.TargetPlayerState = GetSpectateTargetPlayerState();

	const ESpectatorViewMode ViewMode = GetSpectatorViewMode();
	if (IsValid(Status.TargetPlayerState) && ViewMode != ESpectatorViewMode::FreeCamera)
	{
		Status.TargetPlayerName = Status.TargetPlayerState->GetPlayerName();
	}

	const UCameraStateComponent* TargetCameraState = ObservedCameraState.Get();
	if (!TargetCameraState)
	{
		if (const AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager))
		{
			TargetCameraState = UCameraStateComponent::FindCameraStateComponent(GameplayCameraManager->GetResolvedViewTargetPawn());
		}
	}

	if (ViewMode == ESpectatorViewMode::FreeCamera || !IsValid(Status.TargetPlayerState))
	{
		Status.SpectateModeLabel = LOCTEXT("ModeFreeCamera", "自由飞行");
		Status.PerspectiveLabel = LOCTEXT("PerspectiveFree", "自由视角");
	}
	else if (ViewMode == ESpectatorViewMode::OrbitTarget)
	{
		Status.SpectateModeLabel = LOCTEXT("ModeOrbitTarget", "自由环绕");
		Status.PerspectiveLabel = LOCTEXT("PerspectiveThirdPerson", "第三人称");
	}
	else
	{
		const bool bIsFirstPerson = TargetCameraState != nullptr
			&& TargetCameraState->GetLocalViewingPerspective() == ECameraPerspective::FirstPerson;
		Status.SpectateModeLabel = bIsFirstPerson
			? LOCTEXT("ModeMirror1P", "镜像 1P")
			: LOCTEXT("ModeMirror3P", "镜像 3P");
		Status.PerspectiveLabel = bIsFirstPerson
			? LOCTEXT("PerspectiveFirstPerson", "第一人称")
			: LOCTEXT("PerspectiveThirdPerson", "第三人称");
	}

	if (TargetCameraState)
	{
		Status.ActiveShotLabel = FormatActiveShotLabel(TargetCameraState->GetActiveMainShotTag());
	}

	return Status;
}

FOnSpectateDisplayStatusChanged& AYanPlayerController::GetOnSpectateDisplayStatusChanged()
{
	return OnSpectateDisplayStatusChangedDelegate;
}

void AYanPlayerController::BindCameraManagerDelegates()
{
	AGameplayCameraManager* GameplayCameraManager = Cast<AGameplayCameraManager>(PlayerCameraManager);
	if (BoundCameraManager.Get() == GameplayCameraManager)
	{
		return;
	}

	UnbindCameraManagerDelegates();

	if (GameplayCameraManager)
	{
		BoundCameraManager = GameplayCameraManager;
		GameplayCameraManager->OnViewTargetPawnChanged.AddUniqueDynamic(this, &ThisClass::HandleCameraManagerViewTargetPawnChanged);
		GameplayCameraManager->OnSpectatorViewModeChanged.AddUniqueDynamic(this, &ThisClass::HandleCameraManagerSpectatorViewModeChanged);
		BindObservedPawnDelegates(GameplayCameraManager->GetResolvedViewTargetPawn());
	}
}

void AYanPlayerController::UnbindCameraManagerDelegates()
{
	if (AGameplayCameraManager* PrevManager = BoundCameraManager.Get())
	{
		PrevManager->OnViewTargetPawnChanged.RemoveDynamic(this, &ThisClass::HandleCameraManagerViewTargetPawnChanged);
		PrevManager->OnSpectatorViewModeChanged.RemoveDynamic(this, &ThisClass::HandleCameraManagerSpectatorViewModeChanged);
	}
	BoundCameraManager.Reset();
}

void AYanPlayerController::BindObservedPawnDelegates(APawn* NewPawn)
{
	UnbindObservedPawnDelegates();

	if (!IsValid(NewPawn))
	{
		return;
	}

	if (UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(NewPawn))
	{
		ObservedCameraState = CameraState;
		CameraState->OnPerspectiveChanged.AddUniqueDynamic(this, &ThisClass::HandleObservedPawnPerspectiveChanged);
		CameraState->OnCameraShotChanged.AddUniqueDynamic(this, &ThisClass::HandleObservedPawnCameraShotChanged);
	}

	if (UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(NewPawn))
	{
		ObservedHealthComponent = HealthComp;
		HealthComp->OnDeathFinished.AddUniqueDynamic(this, &ThisClass::HandleObservedPawnDeathFinished);
	}
}

void AYanPlayerController::UnbindObservedPawnDelegates()
{
	if (UCameraStateComponent* PrevCameraState = ObservedCameraState.Get())
	{
		PrevCameraState->OnPerspectiveChanged.RemoveDynamic(this, &ThisClass::HandleObservedPawnPerspectiveChanged);
		PrevCameraState->OnCameraShotChanged.RemoveDynamic(this, &ThisClass::HandleObservedPawnCameraShotChanged);
	}
	ObservedCameraState.Reset();

	if (UYanHealthComponent* PrevHealth = ObservedHealthComponent.Get())
	{
		PrevHealth->OnDeathFinished.RemoveDynamic(this, &ThisClass::HandleObservedPawnDeathFinished);
	}
	ObservedHealthComponent.Reset();
}

void AYanPlayerController::NotifySpectateStatusChanged()
{
	const FSpectateDisplayStatus DisplayStatus = GetSpectateDisplayStatus();
	OnSpectateStateChanged.Broadcast(DisplayStatus.TargetPlayerState, GetSpectatorViewMode());
	OnSpectateDisplayStatusChangedDelegate.Broadcast(DisplayStatus);
}

void AYanPlayerController::HandleCameraManagerViewTargetPawnChanged(APawn* PreviousPawn, APawn* NewPawn)
{
	BindObservedPawnDelegates(NewPawn);
	NotifySpectateStatusChanged();
}

void AYanPlayerController::HandleCameraManagerSpectatorViewModeChanged(ESpectatorViewMode OldMode, ESpectatorViewMode NewMode)
{
	NotifySpectateStatusChanged();
}

void AYanPlayerController::HandleObservedPawnPerspectiveChanged(ECameraPerspective EffectivePerspective, ECameraPerspective LocalViewingPerspective)
{
	NotifySpectateStatusChanged();
}

void AYanPlayerController::HandleObservedPawnCameraShotChanged(FGameplayTag ActiveMainShotTag)
{
	NotifySpectateStatusChanged();
}

void AYanPlayerController::HandleObservedPawnDeathFinished(AActor* OwningActor)
{
	if (!bAutoSwitchOnSpectatedTargetDeath || !IsSpectating() || GetSpectatorViewMode() == ESpectatorViewMode::FreeCamera)
	{
		return;
	}

	SpectateKillerOrNextAlive(AutoSwitchAfterTargetDeathDelay);
}

void AYanPlayerController::InitPlayerState()
{
	Super::InitPlayerState();
	BroadcastOnPlayerStateChanged();
}

void AYanPlayerController::CleanupPlayerState()
{
	Super::CleanupPlayerState();
	BroadcastOnPlayerStateChanged();
}

void AYanPlayerController::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	BroadcastOnPlayerStateChanged();
}

void AYanPlayerController::OnPlayerStateChanged()
{
}

void AYanPlayerController::BroadcastOnPlayerStateChanged()
{
	OnPlayerStateChanged();

	// 从旧 PlayerState 上摘除监听
	FGenericTeamId OldTeamID = FGenericTeamId::NoTeam;
	if (LastSeenPlayerState != nullptr)
	{
		if (IModularTeamAgentInterface* PlayerStateTeamInterface = Cast<IModularTeamAgentInterface>(LastSeenPlayerState))
		{
			OldTeamID = PlayerStateTeamInterface->GetGenericTeamId();
			PlayerStateTeamInterface->GetTeamChangedDelegateChecked().RemoveAll(this);
		}
	}

	// 挂到新 PlayerState 上
	FGenericTeamId NewTeamID = FGenericTeamId::NoTeam;
	if (PlayerState != nullptr)
	{
		if (IModularTeamAgentInterface* PlayerStateTeamInterface = Cast<IModularTeamAgentInterface>(PlayerState))
		{
			NewTeamID = PlayerStateTeamInterface->GetGenericTeamId();
			PlayerStateTeamInterface->GetTeamChangedDelegateChecked().AddDynamic(this, &ThisClass::OnPlayerStateChangedTeam);
		}
	}

	ConditionalBroadcastTeamChanged(this, OldTeamID, NewTeamID);

	LastSeenPlayerState = PlayerState;
}

void AYanPlayerController::OnPlayerStateChangedTeam(UObject* TeamAgent, int32 OldTeam, int32 NewTeam)
{
	ConditionalBroadcastTeamChanged(this, IntegerToGenericTeamId(OldTeam), IntegerToGenericTeamId(NewTeam));
}

void AYanPlayerController::SetGenericTeamId(const FGenericTeamId& NewTeamID)
{
	UE_LOGF(LogModularTeams, Error, "You can't set the team ID on a player controller (%ls); it's driven by the associated player state", *GetPathNameSafe(this));
}

FGenericTeamId AYanPlayerController::GetGenericTeamId() const
{
	if (const IModularTeamAgentInterface* PSWithTeamInterface = Cast<IModularTeamAgentInterface>(PlayerState))
	{
		return PSWithTeamInterface->GetGenericTeamId();
	}

	return FGenericTeamId::NoTeam;
}

FOnModularTeamIndexChangedDelegate* AYanPlayerController::GetOnTeamIndexChangedDelegate()
{
	return &OnTeamChangedDelegate;
}

#undef LOCTEXT_NAMESPACE
