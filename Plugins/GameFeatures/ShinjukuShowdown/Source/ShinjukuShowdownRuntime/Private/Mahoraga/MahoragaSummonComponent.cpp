#include "Mahoraga/MahoragaSummonComponent.h"

#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "ActorComponent/ModularPawnComponent.h"
#include "ActorComponent/ModularInputConfigComponent.h"
#include "Components/GameFrameworkComponentManager.h"
#include "DataAsset/ModularPawnData.h"
#include "Combo/ComboComponent.h"
#include "EnhancedInputComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/GameModeBase.h"
#include "TimerManager.h"
#include "Hero/YanHealthComponent.h"
#include "Mahoraga/Mahoraga.h"
#include "MoverComponent.h"
#include "MoverEffect/YanTeleportEffect.h"
#include "MoverLibrary/MoverQueryLibrary.h"
#include "Net/UnrealNetwork.h"
#include "NativeGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MahoragaSummonComponent)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MahoragaSummonInput, "InputTag.ShinjukuShowdown.Mahoraga.Summon");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MahoragaControlInput, "InputTag.ShinjukuShowdown.Mahoraga.Control");

UMahoragaSummonComponent::UMahoragaSummonComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	SetIsReplicatedByDefault(true);
}

void UMahoragaSummonComponent::BeginPlay()
{
	Super::BeginPlay();
	if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
	{
		Player->OnPossessedPawnChanged.AddDynamic(this, &ThisClass::HandlePossessedPawnChanged);
		if (UGameFrameworkComponentManager* Manager = UGameInstance::GetSubsystem<UGameFrameworkComponentManager>(Player->GetGameInstance()))
		{
			InputExtensionHandle = Manager->AddExtensionHandler(APawn::StaticClass(),
				UGameFrameworkComponentManager::FExtensionHandlerDelegate::CreateUObject(this, &ThisClass::HandlePawnExtension));
		}
		// Controller Fragment 可能在当前 Pawn 已完成输入初始化后才注入。
		BindInput();
	}
}

void UMahoragaSummonComponent::HandlePawnExtension(AActor* Actor, FName EventName)
{
	const APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (Player && Actor == Player->GetPawn() && EventName == UModularInputConfigComponent::NAME_BindInputsNow)
	{
		BindInput();
	}
}

void UMahoragaSummonComponent::HandlePossessedPawnChanged(APawn* OldPawn, APawn* NewPawn)
{
	UnbindInput();
	BindInput();
}

bool UMahoragaSummonComponent::FindSummonTransform(FTransform& Transform) const
{
	const APlayerController* Player = Cast<APlayerController>(GetOwner());
	const APawn* Source = OriginalPawn ? OriginalPawn.Get() : (Player ? Player->GetPawn() : nullptr);
	const TSubclassOf<AMahoraga> MahoragaClass = MahoragaPawnData ? MahoragaPawnData->PawnClass.Get() : nullptr;
	if (!Source || !MahoragaClass)
	{
		return false;
	}
	FVector ViewLocation = Source->GetActorLocation();
	FVector Forward = Source->GetActorForwardVector();
	UMoverQueryLibrary::GetOwnerViewLocationAndForward(Source->FindComponentByClass<UMoverComponent>(), ViewLocation, Forward);
	Forward.Z = 0;
	Forward = Forward.GetSafeNormal();
	if (Forward.IsNearlyZero())
	{
		Forward = Source->GetActorForwardVector();
	}
	const FRotator Rotation = Forward.Rotation();
	FVector Location = Source->GetActorLocation() + Forward * SummonDistance;
	// 使用实际 Pawn 碰撞体寻找可生成位置，不接受客户端指定的位置。
	if (!GetWorld()->FindTeleportSpot(MahoragaClass->GetDefaultObject<AMahoraga>(), Location, Rotation))
	{
		return false;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MahoragaSummon), false, Source);
	if (Mahoraga)
	{
		Params.AddIgnoredActor(Mahoraga);
	}
	FHitResult Hit;
	if (GetWorld()->LineTraceSingleByChannel(Hit, Source->GetActorLocation(), Location, ECC_WorldStatic, Params))
	{
		return false;
	}
	Transform = FTransform(Rotation, Location);
	return true;
}

void UMahoragaSummonComponent::ToggleSummon()
{
	if (!GetOwner()->HasAuthority())
	{
		ServerToggleSummon();
		return;
	}
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!Player || !IsValid(Player->GetPawn()) || Player->IsInState(NAME_Spectating))
	{
		return;
	}
	if (!Mahoraga)
	{
		AYanPawn* Source = Cast<AYanPawn>(Player->GetPawn());
		const UYanHealthComponent* Health = UYanHealthComponent::FindHealthComponent(Source);
		FTransform Transform;
		if (!Source || (Health && Health->IsDeadOrDying()) || !FindSummonTransform(Transform))
		{
			return;
		}
		AMahoraga* Spawned = GetWorld()->SpawnActorDeferred<AMahoraga>(MahoragaPawnData->PawnClass.Get(), Transform, Player, Source,
			ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding);
		if (!Spawned)
		{
			return;
		}
		OriginalPawn = Source;
		OriginalPlayerState = Source->GetPlayerState();
		bOriginalRetainedASC = Source->bRetainAbilitySystemOnUnpossess;
		Source->bRetainAbilitySystemOnUnpossess = true;
		Spawned->Summoner = Source;
		UModularPawnComponent::FindModularPawnComponent(Spawned)->SetPawnData(MahoragaPawnData);
		Spawned->SetGenericTeamId(Source->GetGenericTeamId());
		Mahoraga = Spawned;
		Spawned->FinishSpawning(Transform);
		BotController = Cast<AAIController>(Spawned->GetController());
		Spawned->OnDestroyed.AddDynamic(this, &ThisClass::HandleSummonDestroyed);
		Spawned->Health->OnDeathStarted.AddDynamic(this, &ThisClass::HandleSummonDeath);
		Source->OnDestroyed.AddDynamic(this, &ThisClass::HandleOriginalDestroyed);
		if (UYanHealthComponent* SourceHealth = UYanHealthComponent::FindHealthComponent(Source))
		{
			SourceHealth->OnDeathStarted.AddDynamic(this, &ThisClass::HandleOriginalDeath);
		}
	}
	else if (Mahoraga->IsHidden())
	{
		FTransform Transform;
		if (!FindSummonTransform(Transform))
		{
			return;
		}
		Mahoraga->SetSummonHidden(false);
		if (UMoverComponent* Mover = Mahoraga->FindComponentByClass<UMoverComponent>())
		{
			TSharedPtr<FYanTeleportEffect> Effect = MakeShared<FYanTeleportEffect>();
			Effect->TargetLocation = Transform.GetLocation();
			Effect->TargetRotation = Transform.Rotator();
			Effect->bUseActorRotation = false;
			Effect->bOverrideVelocityAfterTeleport = true;
			Effect->VelocityAfterTeleport = FVector::ZeroVector;
			Mover->QueueInstantMovementEffect(FQueueInstantMovementEffectParams(Effect));
		}
	}
	else
	{
		if (Player->GetPawn() == Mahoraga && !ReturnToOriginal())
		{
			return;
		}
		Mahoraga->SetSummonHidden(true);
	}
}

void UMahoragaSummonComponent::ServerToggleSummon_Implementation()
{
	if (GetOwner()->HasAuthority())
	{
		ToggleSummon();
	}
}

void UMahoragaSummonComponent::ToggleControl()
{
	if (!GetOwner()->HasAuthority())
	{
		ServerToggleControl();
		return;
	}
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!Player || !IsValid(Mahoraga) || !IsValid(OriginalPawn) || Mahoraga->IsHidden()
		|| Mahoraga->Health->IsDeadOrDying() || Player->IsInState(NAME_Spectating))
	{
		return;
	}
	if (Player->GetPawn() == Mahoraga)
	{
		ReturnToOriginal();
	}
	else if (Player->GetPawn() == OriginalPawn)
	{
		const UYanHealthComponent* Health = UYanHealthComponent::FindHealthComponent(OriginalPawn);
		if (Health && Health->IsDeadOrDying())
		{
			return;
		}
		BotController = Cast<AAIController>(Mahoraga->GetController());
		if (!BotController)
		{
			return;
		}
		if (UAbilitySystemComponent* ASC = OriginalPawn->GetAbilitySystemComponent())
		{
			CastChecked<UModularAbilitySystemComponent>(ASC)->CancelInputActivatedAbilities(true);
			CastChecked<UModularAbilitySystemComponent>(ASC)->ClearAbilityInput();
		}
		OriginalPawn->ConsumeMovementInputVector();
		Mahoraga->Combo->StopCombo();
		Player->Possess(Mahoraga);
		// 引擎 Possess 曾短暂关联玩家 PlayerState，恢复其与原身体的双向引用。
		OriginalPawn->SetPlayerState(OriginalPlayerState);
		Player->SetControlRotation(Mahoraga->GetActorRotation());
	}
}

void UMahoragaSummonComponent::ServerToggleControl_Implementation()
{
	if (GetOwner()->HasAuthority())
	{
		ToggleControl();
	}
}

bool UMahoragaSummonComponent::ReturnToOriginal()
{
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!Player || !IsValid(OriginalPawn) || OriginalPawn->GetController())
	{
		return Player && Player->GetPawn() == OriginalPawn && IsValid(OriginalPawn);
	}
	const UYanHealthComponent* Health = UYanHealthComponent::FindHealthComponent(OriginalPawn);
	if (Health && Health->IsDeadOrDying())
	{
		return false;
	}
	if (IsValid(Mahoraga))
	{
		Mahoraga->Combo->StopCombo();
		if (UModularAbilitySystemComponent* ASC = Cast<UModularAbilitySystemComponent>(Mahoraga->GetAbilitySystemComponent()))
		{
			ASC->CancelInputActivatedAbilities(true);
			ASC->ClearAbilityInput();
		}
	}
	Player->Possess(OriginalPawn);
	if (IsValid(Mahoraga) && !Mahoraga->Health->IsDeadOrDying())
	{
		if (IsValid(BotController))
		{
			BotController->Possess(Mahoraga);
		}
		else
		{
			Mahoraga->SpawnDefaultController();
			BotController = Cast<AAIController>(Mahoraga->GetController());
		}
	}
	return Player->GetPawn() == OriginalPawn;
}

void UMahoragaSummonComponent::BindInput()
{
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	APawn* Pawn = Player ? Player->GetPawn() : nullptr;
	UModularInputConfigComponent* Input = Pawn ? Cast<UModularInputConfigComponent>(Pawn->InputComponent) : nullptr;
	if (!Player || !Player->IsLocalController() || !Input || BoundInput == Input)
	{
		return;
	}
	const UInputAction* SummonAction = Input->FindInputActionForTag(TAG_MahoragaSummonInput);
	const UInputAction* ControlAction = Input->FindInputActionForTag(TAG_MahoragaControlInput);
	if (!SummonAction || !ControlAction)
	{
		return;
	}
	UnbindInput();
	BoundInput = Input;
	InputHandles.Add(Input->BindAction(SummonAction, ETriggerEvent::Started, this, &ThisClass::ToggleSummon).GetHandle());
	InputHandles.Add(Input->BindAction(ControlAction, ETriggerEvent::Started, this, &ThisClass::ToggleControl).GetHandle());
}

void UMahoragaSummonComponent::UnbindInput()
{
	if (UEnhancedInputComponent* Input = BoundInput.Get())
	{
		for (uint32 Handle : InputHandles)
		{
			Input->RemoveBindingByHandle(Handle);
		}
	}
	InputHandles.Reset();
	BoundInput.Reset();
}

void UMahoragaSummonComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (Player && Player->IsLocalController() && IsValid(Mahoraga) && Player->GetPawn() == Mahoraga)
	{
		if (IsValid(OriginalPawn))
		{
			TArray<UGameplayCameraComponent*> Cameras;
			OriginalPawn->GetComponents(Cameras);
			for (UGameplayCameraComponent* Camera : Cameras)
			{
				// 仅停用独立求值模式的旧式相机组件；托管模式由 AGameplayCameraManager 统一管理上下文栈
				if (Camera->bRunStandaloneCameraSystem && Camera->IsActive())
				{
					Camera->Deactivate();
				}
			}
		}
		if (Player->GetViewTarget() != Mahoraga)
		{
			Player->SetViewTarget(Mahoraga);
		}
		if (UModularAbilitySystemComponent* ASC = Cast<UModularAbilitySystemComponent>(Mahoraga->GetAbilitySystemComponent()))
		{
			ASC->ProcessAbilityInput(DeltaTime, false);
		}
	}
	if (GetOwner()->HasAuthority() && IsValid(Mahoraga) && Player
		&& Player->GetPawn() != Mahoraga && Player->GetPawn() != OriginalPawn)
	{
		ClearSession();
	}
}

void UMahoragaSummonComponent::HandleSummonDeath(AActor* DyingActor)
{
	if (GetOwner()->HasAuthority())
	{
		ReturnToOriginal();
	}
}

void UMahoragaSummonComponent::HandleSummonDestroyed(AActor* DestroyedActor)
{
	if (!bEndingSession)
	{
		ClearSession();
	}
}

void UMahoragaSummonComponent::HandleOriginalDeath(AActor* DyingActor)
{
	ClearSession();
}

void UMahoragaSummonComponent::HandleOriginalDestroyed(AActor* DestroyedActor)
{
	ClearSession();
}

void UMahoragaSummonComponent::ClearSession()
{
	if (!GetOwner()->HasAuthority() || bEndingSession)
	{
		return;
	}
	bEndingSession = true;
	APlayerController* Player = Cast<APlayerController>(GetOwner());
	if (!ReturnToOriginal() && Player && Player->GetPawn() == Mahoraga)
	{
		Player->UnPossess();
		// 本体的死亡流程仍需拿到原 Controller，才能走既有的死亡与重生处理。
		if (IsValid(OriginalPawn) && !OriginalPawn->IsActorBeingDestroyed() && !OriginalPawn->GetController())
		{
			Player->Possess(OriginalPawn);
		}
		else if (!Player->IsActorBeingDestroyed())
		{
			TWeakObjectPtr<APlayerController> WeakPlayer(Player);
			GetWorld()->GetTimerManager().SetTimerForNextTick([WeakPlayer]()
			{
				APlayerController* Controller = WeakPlayer.Get();
				if (Controller && !Controller->GetPawn())
				{
					if (AGameModeBase* GameMode = Controller->GetWorld()->GetAuthGameMode(); GameMode && GameMode->PlayerCanRestart(Controller))
					{
						GameMode->RestartPlayer(Controller);
					}
				}
			});
		}
	}
	if (IsValid(OriginalPawn))
	{
		OriginalPawn->bRetainAbilitySystemOnUnpossess = bOriginalRetainedASC;
		OriginalPawn->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleOriginalDestroyed);
		if (UYanHealthComponent* Health = UYanHealthComponent::FindHealthComponent(OriginalPawn))
		{
			Health->OnDeathStarted.RemoveDynamic(this, &ThisClass::HandleOriginalDeath);
		}
	}
	if (IsValid(Mahoraga))
	{
		Mahoraga->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleSummonDestroyed);
		Mahoraga->Health->OnDeathStarted.RemoveDynamic(this, &ThisClass::HandleSummonDeath);
		Mahoraga->Destroy();
	}
	if (IsValid(BotController))
	{
		BotController->Destroy();
	}
	Mahoraga = nullptr;
	OriginalPawn = nullptr;
	OriginalPlayerState = nullptr;
	BotController = nullptr;
	bEndingSession = false;
}

void UMahoragaSummonComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindInput();
	InputExtensionHandle.Reset();
	if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
	{
		Player->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::HandlePossessedPawnChanged);
	}
	ClearSession();
	Super::EndPlay(EndPlayReason);
}

void UMahoragaSummonComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, Mahoraga);
	DOREPLIFETIME(ThisClass, OriginalPawn);
}
