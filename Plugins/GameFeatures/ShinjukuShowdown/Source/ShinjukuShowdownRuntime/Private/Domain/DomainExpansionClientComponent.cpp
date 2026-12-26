#include "Domain/DomainExpansionClientComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Domain/DomainExpansionComponent.h"
#include "Domain/DomainExpansionInternal.h"
#include "Domain/DomainShadowFilterCameraModifier.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DomainExpansionClientComponent)

DEFINE_LOG_CATEGORY_STATIC(LogDomainExpansionClient, Log, All);

namespace
{
	constexpr float IdleClientTickInterval = 0.1f;
}

UDomainExpansionClientComponent::UDomainExpansionClientComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = IdleClientTickInterval;
}

UDomainExpansionClientComponent* UDomainExpansionClientComponent::GetOrCreate(APlayerController* Player)
{
	UDomainExpansionClientComponent* Component = Player->FindComponentByClass<UDomainExpansionClientComponent>();
	if (!Component)
	{
		Component = NewObject<UDomainExpansionClientComponent>(Player);
		Player->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	return Component;
}

void UDomainExpansionClientComponent::ClientLoad_Implementation(int32                         SessionId,
                                                                int32                         Slot,
                                                                const TSoftObjectPtr<UWorld>& Map,
                                                                FTransform                    Transform,
                                                                const FString&                InstanceName)
{
	if (Instances.ContainsByPredicate([SessionId, Slot](const FDomainClientInstance& Item) { return Item.SessionId == SessionId && Item.Slot == Slot; }))
	{
		return;
	}
	FDomainClientInstance& Instance = Instances.AddDefaulted_GetRef();
	Instance.SessionId              = SessionId;
	Instance.Slot                   = Slot;
	if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
	{
		Instance.OriginalPawn = Player->GetPawn();
	}
	// Listen Server 的本地玩家与服务器共用 World，不重复创建同名实例。
	if (GetOwner()->HasAuthority())
	{
		Instance.bReady = true;
		ServerReady(SessionId, Slot, true, false);
		return;
	}
	bool bSuccess  = false;
	Instance.Level = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(this, Map, Transform, bSuccess, InstanceName);
	if (!bSuccess || !Instance.Level)
	{
		ServerReady(SessionId, Slot, false, false);
	}
}

void UDomainExpansionClientComponent::ClientUnload_Implementation(int32 SessionId, bool bWaitForReturn, FTransform ReturnTransform, int32 SpecificSlot)
{
	for (FDomainClientInstance& Instance : Instances)
	{
		if (Instance.SessionId == SessionId && !Instance.bUnloading
		    && (SpecificSlot == INDEX_NONE || Instance.Slot == SpecificSlot))
		{
			Instance.bUnloading      = true;
			Instance.bWaitForReturn  = bWaitForReturn;
			Instance.ReturnTransform = ReturnTransform;
			if (bWaitForReturn)
			{
				Instance.ReturnSource = DomainExpansionInternal::KeepReturnArea(GetWorld(), ReturnTransform);
			}
		}
	}
}

void UDomainExpansionClientComponent::ClientSetView_Implementation(FRotator Rotation)
{
	if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
	{
		Player->SetControlRotation(Rotation);
	}
}

void UDomainExpansionClientComponent::ClientTransitionLock_Implementation(bool bLocked)
{
	if (bTransitionLocked != bLocked)
	{
		if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
		{
			Player->SetIgnoreMoveInput(bLocked);
		}
		bTransitionLocked = bLocked;
	}
}

void UDomainExpansionClientComponent::ClientNotifyExteriorPhase_Implementation(int32 SessionId, int32 Slot, EDomainExteriorPhase Phase, float CrackAlpha)
{
	// Listen Server 本地玩家与服务器共享 World，由服务器直接驱动外部 Actor
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		return;
	}
	for (FDomainClientInstance& Instance : Instances)
	{
		if (Instance.SessionId == SessionId && Instance.Slot == Slot)
		{
			Instance.PendingExteriorPhase      = Phase;
			Instance.PendingExteriorCrackAlpha = CrackAlpha;
			Instance.bHasPendingExteriorState  = true;
			ApplyPendingExteriorState(Instance);
			break;
		}
	}
}

void UDomainExpansionClientComponent::ClientPlayTransitionFade_Implementation(bool bFadeToColor, float Duration, FLinearColor Color)
{
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!Player || !Player->PlayerCameraManager)
	{
		return;
	}
	const float FromAlpha = bFadeToColor ? 0.0f : 1.0f;
	const float ToAlpha   = bFadeToColor ? 1.0f : 0.0f;
	Player->PlayerCameraManager->StartCameraFade(FromAlpha, ToAlpha, FMath::Max(0.01f, Duration), Color, false, bFadeToColor);
}

void UDomainExpansionClientComponent::ClientPlayTransitionStage_Implementation(
	int32                               SessionId,
	EDomainTransitionStage              Stage,
	const FDomainTransitionStageConfig& Config,
	FTransform                          SpawnTransform,
	bool                                bApplyShadowFilter)
{
	if (!Config.bEnabled)
	{
		return;
	}

	// 第一步：参与者立即呈现黑色阴影氛围滤镜
	if (bApplyShadowFilter)
	{
		if (UDomainShadowFilterCameraModifier* Modifier = GetOrCreateShadowFilterModifier())
		{
			Modifier->StartShadowFilter(Config);
		}
		else
		{
			UE_LOGF(LogDomainExpansionClient, Warning, "ClientPlayTransitionStage: Session=%d Stage=%d missing PlayerCameraManager for shadow filter",
				SessionId, static_cast<int32>(Stage));
		}
	}

	// 第二步：登记粒子与单次音效延迟队列（默认 0.3s 后在胶囊体顶部后方 5m 水平位置同步触发）
	if (Config.ParticleSystem || Config.ParticleSound)
	{
		FDomainPendingTransitionVFX& Pending = PendingTransitionVFX.AddDefaulted_GetRef();
		Pending.SessionId                    = SessionId;
		Pending.Stage                        = Stage;
		Pending.ParticleSystem               = Config.ParticleSystem;
		Pending.ParticleSound                = Config.ParticleSound;
		Pending.SpawnTransform               = SpawnTransform;
		Pending.ParticleScale                = FMath::Max(Config.ParticleScale, 0.1f);
		Pending.SoundVolumeMultiplier        = FMath::Max(Config.SoundVolumeMultiplier, 0.0f);
		Pending.bPlaySound2D                 = bApplyShadowFilter;
		Pending.RemainingDelaySeconds        = FMath::Max(Config.ParticleDelaySeconds, 0.0f);

		if (Pending.RemainingDelaySeconds <= KINDA_SMALL_NUMBER)
		{
			TickPendingTransitionVFX(0.0f);
		}
		else
		{
			// 存在待触发粒子或音效时切至逐帧计时以保证 0.3s 延迟精度
			SetComponentTickInterval(0.0f);
		}
	}

	UE_LOGF(LogDomainExpansionClient, Log, "ClientPlayTransitionStage: Session=%d Stage=%d ApplyFilter=%d Delay=%.2fs Loc=(%.1f, %.1f, %.1f) System=%ls Sound=%ls",
		SessionId, static_cast<int32>(Stage), bApplyShadowFilter ? 1 : 0, Config.ParticleDelaySeconds,
		SpawnTransform.GetLocation().X, SpawnTransform.GetLocation().Y, SpawnTransform.GetLocation().Z,
		*GetNameSafe(Config.ParticleSystem), *GetNameSafe(Config.ParticleSound));
}

void UDomainExpansionClientComponent::ClientStopShadowFilter_Implementation(bool bImmediate)
{
	if (UDomainShadowFilterCameraModifier* Modifier = ShadowFilterModifier.Get())
	{
		Modifier->StopShadowFilter(bImmediate);
	}
}

void UDomainExpansionClientComponent::ClientPlayPreparationVoice_Implementation(USoundBase* VoiceSound, float VolumeMultiplier)
{
	ClientStopPreparationVoice_Implementation();
	if (!VoiceSound)
	{
		return;
	}

	if (UWorld* World = GetWorld(); World && World->bAllowAudioPlayback)
	{
		if (UAudioComponent* AudioComp = UGameplayStatics::CreateSound2D(
			World,
			VoiceSound,
			FMath::Max(VolumeMultiplier, 0.0f),
			1.0f,
			0.0f,
			nullptr,
			/*bPersistAcrossLevelTransition=*/false,
			/*bAutoDestroy=*/true))
		{
			AudioComp->bIsUISound = false;
			AudioComp->Play(0.0f);
			ActivePreparationVoice = AudioComp;
		}
	}

	++PlayedPreparationVoiceCount;
	bPreparationVoiceActive = true;

	UE_LOGF(LogDomainExpansionClient, Log, "ClientPlayPreparationVoice: Sound=%ls Vol=%.2f",
		*GetNameSafe(VoiceSound), VolumeMultiplier);
}

void UDomainExpansionClientComponent::ClientStopPreparationVoice_Implementation()
{
	if (UAudioComponent* AudioComp = ActivePreparationVoice.Get())
	{
		AudioComp->Stop();
	}
	ActivePreparationVoice.Reset();
	bPreparationVoiceActive = false;
}

void UDomainExpansionClientComponent::ClientSetOverloadLock_Implementation(bool bLocked)
{
	if (bOverloadLocked != bLocked)
	{
		if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
		{
			Player->SetIgnoreMoveInput(bLocked);
			Player->SetIgnoreLookInput(bLocked);
		}
		bOverloadLocked = bLocked;
	}
}

void UDomainExpansionClientComponent::ServerReady_Implementation(int32 SessionId, int32 Slot, bool bSuccess, bool bReturned)
{
	if (AGameStateBase* State = GetWorld()->GetGameState())
	{
		TInlineComponentArray<UDomainExpansionComponent*> Components(State);
		for (UDomainExpansionComponent* Manager : Components)
		{
			Manager->ClientReady(Cast<APlayerController>(GetOwner()), SessionId, Slot, bSuccess, bReturned);
		}
	}
}

void UDomainExpansionClientComponent::ApplyPendingExteriorState(FDomainClientInstance& Instance)
{
	if (!Instance.bHasPendingExteriorState || !Instance.Level || !Instance.Level->IsLevelVisible())
	{
		return;
	}
	DomainExpansionInternal::ApplyExteriorPhaseToLevel(Instance.Level, Instance.PendingExteriorPhase, Instance.PendingExteriorCrackAlpha);
	Instance.bHasPendingExteriorState = false;
}

void UDomainExpansionClientComponent::TickPendingTransitionVFX(float DeltaTime)
{
	if (PendingTransitionVFX.IsEmpty())
	{
		return;
	}

	UWorld* World = GetWorld();
	for (int32 Index = PendingTransitionVFX.Num() - 1; Index >= 0; --Index)
	{
		FDomainPendingTransitionVFX& Item = PendingTransitionVFX[Index];
		Item.RemainingDelaySeconds -= FMath::Max(DeltaTime, 0.0f);
		if (Item.RemainingDelaySeconds > KINDA_SMALL_NUMBER)
		{
			continue;
		}

		const FVector  Location = Item.SpawnTransform.GetLocation();
		const FRotator Rotation = Item.SpawnTransform.GetRotation().Rotator();
		const FVector  Scale(Item.ParticleScale);

		if (World && Item.ParticleSystem)
		{
			UNiagaraComponent* SpawnedComp = nullptr;
			if (Item.ParticleSystem->IsValid())
			{
				SpawnedComp = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
					World,
					Item.ParticleSystem,
					Location,
					Rotation,
					Scale,
					/*bAutoDestroy=*/true,
					/*bAutoActivate=*/true,
					ENCPoolMethod::None,
					/*bPreCullCheck=*/false);
				if (SpawnedComp)
				{
					ActiveTransitionVFX.Add(SpawnedComp);
				}
			}
			else
			{
				UE_LOGF(LogDomainExpansionClient, Verbose, "Skipped spawning uncompiled or empty NiagaraSystem=%ls for Session=%d Stage=%d",
					*GetNameSafe(Item.ParticleSystem), Item.SessionId, static_cast<int32>(Item.Stage));
			}
			++SpawnedTransitionVFXCount;
			LastSpawnedTransitionVFXTransform = Item.SpawnTransform;

			UE_LOGF(LogDomainExpansionClient, Log, "Spawned domain transition VFX: Session=%d Stage=%d Loc=(%.1f, %.1f, %.1f) Yaw=%.1f Scale=%.2f Comp=%ls",
				Item.SessionId, static_cast<int32>(Item.Stage), Location.X, Location.Y, Location.Z, Rotation.Yaw, Item.ParticleScale, *GetNameSafe(SpawnedComp));
		}

		if (World && Item.ParticleSound)
		{
			UAudioComponent* SpawnedAudio = nullptr;
			if (World->bAllowAudioPlayback)
			{
				if (Item.bPlaySound2D)
				{
					SpawnedAudio = UGameplayStatics::CreateSound2D(
						World,
						Item.ParticleSound,
						Item.SoundVolumeMultiplier,
						1.0f,
						0.0f,
						nullptr,
						/*bPersistAcrossLevelTransition=*/false,
						/*bAutoDestroy=*/true);
					if (SpawnedAudio)
					{
						SpawnedAudio->bIsUISound = false;
						SpawnedAudio->Play(0.0f);
					}
				}
				else
				{
					SpawnedAudio = UGameplayStatics::SpawnSoundAtLocation(
						World,
						Item.ParticleSound,
						Location,
						Rotation,
						Item.SoundVolumeMultiplier,
						1.0f,
						0.0f,
						nullptr,
						nullptr,
						/*bAutoDestroy=*/true);
				}
				if (SpawnedAudio)
				{
					ActiveTransitionAudio.Add(SpawnedAudio);
				}
			}
			++SpawnedTransitionSoundCount;
			LastPlayedTransitionSound = Item.ParticleSound;

			UE_LOGF(LogDomainExpansionClient, Log, "Played domain transition SFX: Session=%d Stage=%d 2D=%d Sound=%ls Vol=%.2f Comp=%ls",
				Item.SessionId, static_cast<int32>(Item.Stage), Item.bPlaySound2D ? 1 : 0,
				*GetNameSafe(Item.ParticleSound), Item.SoundVolumeMultiplier, *GetNameSafe(SpawnedAudio));
		}

		PendingTransitionVFX.RemoveAt(Index);
	}

	ActiveTransitionVFX.RemoveAll([](const TWeakObjectPtr<UNiagaraComponent>& Comp) { return !Comp.IsValid(); });
	ActiveTransitionAudio.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& Audio) { return !Audio.IsValid(); });

	if (PendingTransitionVFX.IsEmpty())
	{
		SetComponentTickInterval(IdleClientTickInterval);
	}
}

UDomainShadowFilterCameraModifier* UDomainExpansionClientComponent::GetOrCreateShadowFilterModifier()
{
	if (UDomainShadowFilterCameraModifier* Existing = ShadowFilterModifier.Get())
	{
		return Existing;
	}

	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!Player || !Player->PlayerCameraManager)
	{
		return nullptr;
	}

	if (UCameraModifier* Found = Player->PlayerCameraManager->FindCameraModifierByClass(UDomainShadowFilterCameraModifier::StaticClass()))
	{
		ShadowFilterModifier = Cast<UDomainShadowFilterCameraModifier>(Found);
		return ShadowFilterModifier.Get();
	}

	UDomainShadowFilterCameraModifier* Created = Cast<UDomainShadowFilterCameraModifier>(
		Player->PlayerCameraManager->AddNewCameraModifier(UDomainShadowFilterCameraModifier::StaticClass()));
	ShadowFilterModifier = Created;
	return Created;
}

void UDomainExpansionClientComponent::CleanupTransitionPresentation(bool bDestroyActiveVFX)
{
	PendingTransitionVFX.Reset();
	SetComponentTickInterval(IdleClientTickInterval);

	if (UDomainShadowFilterCameraModifier* Modifier = ShadowFilterModifier.Get())
	{
		Modifier->StopShadowFilter(true);
		if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
		{
			if (Player->PlayerCameraManager)
			{
				Player->PlayerCameraManager->RemoveCameraModifier(Modifier);
			}
		}
	}
	ShadowFilterModifier.Reset();

	if (bDestroyActiveVFX)
	{
		ClientStopPreparationVoice_Implementation();
		for (const TWeakObjectPtr<UNiagaraComponent>& WeakComp : ActiveTransitionVFX)
		{
			if (UNiagaraComponent* Comp = WeakComp.Get())
			{
				Comp->DestroyComponent();
			}
		}
		for (const TWeakObjectPtr<UAudioComponent>& WeakAudio : ActiveTransitionAudio)
		{
			if (UAudioComponent* Audio = WeakAudio.Get())
			{
				Audio->Stop();
			}
		}
	}
	ActiveTransitionVFX.Reset();
	ActiveTransitionAudio.Reset();
}

void UDomainExpansionClientComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	TickPendingTransitionVFX(DeltaTime);

	TSet<int32> Returned;
	for (int32 Index = Instances.Num() - 1; Index >= 0; --Index)
	{
		FDomainClientInstance& Instance = Instances[Index];
		if (!Instance.bReady && !Instance.bUnloading && Instance.Level && Instance.Level->IsLevelVisible())
		{
			Instance.bReady = true;
			ApplyPendingExteriorState(Instance);
			ServerReady(Instance.SessionId, Instance.Slot, true, false);
		}
		else if (Instance.bReady && Instance.bHasPendingExteriorState)
		{
			ApplyPendingExteriorState(Instance);
		}
		if (!Instance.bUnloading)
		{
			continue;
		}
		APlayerController* Player        = Cast<APlayerController>(GetOwner());
		APawn*             Pawn          = Instance.OriginalPawn.Get();
		const bool         bPawnReplaced = !Pawn || !Player || Player->GetPawn() != Pawn;
		if (!Instance.bWaitForReturn || bPawnReplaced
		    || (DomainExpansionInternal::ReturnAreaReady(Instance.ReturnSource)
		        && DomainExpansionInternal::AtDestination(Pawn, Instance.ReturnTransform)))
		{
			if (Instance.Level)
			{
				Instance.Level->SetIsRequestingUnloadAndRemoval(true);
			}
			if (Instance.ReturnSource)
			{
				Instance.ReturnSource->Destroy();
			}
			Returned.Add(Instance.SessionId);
			Instances.RemoveAt(Index);
		}
	}
	for (int32 Id : Returned)
	{
		const bool bStillUnloading = Instances.ContainsByPredicate([Id](const FDomainClientInstance& Item) { return Item.SessionId == Id && Item.bUnloading; });
		if (!bStillUnloading)
		{
			ServerReady(Id, 0, true, true);
		}
	}
}

void UDomainExpansionClientComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ClientTransitionLock_Implementation(false);
	ClientSetOverloadLock_Implementation(false);
	CleanupTransitionPresentation(true);
	for (FDomainClientInstance& Instance : Instances)
	{
		if (Instance.ReturnSource)
		{
			Instance.ReturnSource->Destroy();
		}
		if (Instance.Level)
		{
			Instance.Level->SetIsRequestingUnloadAndRemoval(true);
		}
	}
	Super::EndPlay(Reason);
}
