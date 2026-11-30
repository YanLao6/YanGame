#include "Mahoraga/Mahoraga.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "ActorComponent/ModularAbilityExtensionComponent.h"
#include "ActorComponent/ModularAbilitySystemComponent.h"
#include "ActorComponent/ModularPawnComponent.h"
#include "DataAsset/Fragments/PawnDataFragment_InputConfig.h"
#include "DataAsset/ModularInputConfig.h"
#include "DataAsset/ModularPawnData.h"
#include "EnhancedInputComponent.h"
#include "AttributeSets/YanHealthSet.h"
#include "AttributeSets/YanBaseCombatSet.h"
#include "Camera/CameraComponent.h"
#include "Combo/ComboComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Player/YanPlayerState.h"
#include "Hero/YanHealthComponent.h"
#include "Hero/YanHeroInputComponent.h"
#include "ModularTeamSubsystem.h"
#include "MoverComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Net/UnrealNetwork.h"
#include "NativeGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Mahoraga)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MahoragaAttackInput, "InputTag.ShinjukuShowdown.Mahoraga.Attack");

AMahoragaController::AMahoragaController()
{
	bWantsPlayerState = true;
}

void AMahoragaController::InitPlayerState()
{
	if (!HasAuthority() || PlayerState || !PawnData)
	{
		return;
	}
	AYanPlayerState* State = GetWorld()->SpawnActorDeferred<AYanPlayerState>(AYanPlayerState::StaticClass(),
		FTransform::Identity, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (State)
	{
		SetPlayerState(State);
		State->SetIsABot(true);
		State->GetModularAbilitySystemComponent()->SetIsReplicated(true);
		State->GetModularAbilitySystemComponent()->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);
		// Experience 回调查询 Controller 时必须已能取得召唤物的 PawnData。
		State->SetPawnData(PawnData);
		State->FinishSpawning(FTransform::Identity);
	}
}

AMahoraga::AMahoraga(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	bReplicates = true;
	bRetainAbilitySystemOnUnpossess = true;
	AIControllerClass = AMahoragaController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	Health = CreateDefaultSubobject<UYanHealthComponent>(TEXT("Health"));
	Combo = CreateDefaultSubobject<UComboComponent>(TEXT("Combo"));
	Combo->AttackInputTag = TAG_MahoragaAttackInput;
	HeroInput = CreateDefaultSubobject<UYanHeroInputComponent>(TEXT("HeroInput"));
	HeroInput->OrientationMode = EYanOrientationMode::FaceCamera;
	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Capsule);
	Mesh->SetCollisionProfileName(TEXT("CharacterMesh"));
	Mesh->SetRelativeLocation(FVector(0, 0, -90));
	Mesh->SetRelativeRotation(FRotator(0, -90, 0));
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	USpringArmComponent* Arm = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraArm"));
	Arm->SetupAttachment(Capsule);
	Arm->TargetArmLength = 400;
	Arm->SocketOffset = FVector(0, 60, 100);
	Arm->bUsePawnControlRotation = true;
	UCameraComponent* Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Arm);
}

void AMahoraga::RefreshAbilitySystem()
{
	if (UModularAbilitySystemComponent* ASC = Cast<UModularAbilitySystemComponent>(GetAbilitySystemComponent()))
	{
		// Owner 从玩家 Controller 换回 AI 时，GAS 的 Owner 链查找不会主动清除旧 PC。
		ASC->AbilityActorInfo->PlayerController.Reset();
		ASC->RefreshAbilityActorInfo();
		APlayerController* Player = bPlayerControlled ? Cast<APlayerController>(GetController()) : nullptr;
		const bool bNotifyPlayer = Player && !ASC->AbilityActorInfo->PlayerController.IsValid();
		// Controller 与 PlayerState.Owner 的复制可分帧到达，以当前身体的控制关系为准。
		ASC->AbilityActorInfo->PlayerController = Player;
		if (bNotifyPlayer)
		{
			ASC->OnPlayerControllerSet();
		}
	}
}

void AMahoraga::BeginPlay()
{
	Super::BeginPlay();
	// 所有 Pawn Feature 的 BeginPlay 已执行，重新推进可能等待其它 Feature 的 ASC 初始化。
	AbilityExtensionComponent->CheckDefaultInitialization();
	AbilityExtensionComponent->OnAbilitySystemInitialized_RegisterAndCall(
		FSimpleMulticastDelegate::FDelegate::CreateUObject(this, &ThisClass::HandleAbilitySystemInitialized));
	if (UMoverComponent* Mover = FindComponentByClass<UMoverComponent>())
	{
		Mover->InputProducers.AddUnique(HeroInput);
	}
	OnRep_SummonHidden();
}

void AMahoraga::HandleAbilitySystemInitialized()
{
	if (HasAuthority())
	{
		Combo->InitializeCombo(GetAbilitySystemComponent());
	}
}

void AMahoraga::SpawnDefaultController()
{
	if (!HasAuthority() || GetController())
	{
		return;
	}
	const UModularPawnData* Data = UModularPawnComponent::FindModularPawnComponent(this)->GetPawnData<UModularPawnData>();
	if (!Data)
	{
		return;
	}
	AMahoragaController* Bot = GetWorld()->SpawnActorDeferred<AMahoragaController>(AIControllerClass,
		GetActorTransform(), nullptr, GetInstigator(), ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (Bot)
	{
		Bot->PawnData = Data;
		Bot->FinishSpawning(GetActorTransform());
		Bot->Possess(this);
	}
}

void AMahoraga::OnPlayerStateChanged(APlayerState* NewPlayerState, APlayerState* OldPlayerState)
{
	// Possess/UnPossess 会替换或清空 Pawn.PlayerState；召唤物的身份与控制权分别存活。
	if (HasAuthority() && SummonPlayerState && NewPlayerState != SummonPlayerState && !IsActorBeingDestroyed())
	{
		SetPlayerState(SummonPlayerState);
		return;
	}
	Super::OnPlayerStateChanged(NewPlayerState, OldPlayerState);
}

void AMahoraga::PossessedBy(AController* NewController)
{
	Combo->StopCombo();
	ConsumeMovementInputVector();
	bPlayerControlled = NewController->IsPlayerController();
	if (!SummonPlayerState)
	{
		SummonPlayerState = NewController->GetPlayerState<AYanPlayerState>();
		if (SummonPlayerState)
		{
			SummonPlayerState->SetGenericTeamId(GetGenericTeamId());
		}
	}
	if (SummonPlayerState)
	{
		SummonPlayerState->SetOwner(NewController);
		SummonPlayerState->ForceNetUpdate();
	}
	Super::PossessedBy(NewController);
	RefreshAbilitySystem();
}

void AMahoraga::UnPossessed()
{
	bPlayerControlled = false;
	Super::UnPossessed();
}

void AMahoraga::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	if (!IsPlayerControlled() || BoundAttackInput == PlayerInputComponent)
	{
		return;
	}
	const UModularPawnData* Data = UModularPawnComponent::FindModularPawnComponent(this)->GetPawnData<UModularPawnData>();
	const UPawnDataFragment_InputConfig* Fragment = Data ? Data->FindFragment<UPawnDataFragment_InputConfig>() : nullptr;
	UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (Fragment && Input)
	{
		for (const UModularInputConfig* Config : Fragment->InputConfig)
		{
			if (const UInputAction* Action = Config ? Config->FindNativeInputActionForTag(Combo->AttackInputTag, false) : nullptr)
			{
				Input->BindAction(Action, ETriggerEvent::Started, this, &ThisClass::SubmitAttack);
			}
		}
		BoundAttackInput = PlayerInputComponent;
	}
}

void AMahoraga::SubmitAttack()
{
	Combo->SubmitInput(Combo->AttackInputTag);
}

void AMahoraga::PawnClientRestart()
{
	RefreshAbilitySystem();
	Super::PawnClientRestart();
}

void AMahoraga::OnRep_Controller()
{
	Super::OnRep_Controller();
	RefreshAbilitySystem();
}

void AMahoraga::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	RefreshAbilitySystem();
}

void AMahoraga::OnRep_PlayerControlled()
{
	RefreshAbilitySystem();
}

void AMahoraga::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (IsLocallyControlled() && IsPlayerControlled() && InputComponent && BoundAttackInput != InputComponent)
	{
		SetupPlayerInputComponent(InputComponent);
	}
	if (!HasAuthority() || bSummonHidden || !GetAbilitySystemComponent())
	{
		return;
	}
	if (Health->GetHealth() <= 0 && !Health->IsDeadOrDying())
	{
		Health->StartDeath();
		Combo->StopCombo();
		Health->FinishDeath();
		return;
	}
	if (!IsPlayerControlled() && !Health->IsDeadOrDying())
	{
		UpdateAutonomy(DeltaSeconds);
	}
}

void AMahoraga::UpdateAutonomy_Implementation(float DeltaSeconds)
{
}

void AMahoraga::SetSummonHidden(bool bNewHidden)
{
	if (!HasAuthority() || (bNewHidden && IsPlayerControlled()))
	{
		return;
	}
	bSummonHidden = bNewHidden;
	Combo->StopCombo();
	if (UModularAbilitySystemComponent* ASC = Cast<UModularAbilitySystemComponent>(GetAbilitySystemComponent()))
	{
		ASC->ClearAbilityInput();
	}
	ConsumeMovementInputVector();
	OnRep_SummonHidden();
	ForceNetUpdate();
}

void AMahoraga::OnRep_SummonHidden()
{
	SetActorHiddenInGame(bSummonHidden);
	SetActorEnableCollision(!bSummonHidden);
	Capsule->SetSimulatePhysics(!bSummonHidden);
}

bool AMahoraga::CanAttackTarget(APawn* Target) const
{
	if (!IsValid(Target) || Target == this || Target == Summoner || Target->IsHidden())
	{
		return false;
	}
	UAbilitySystemComponent* TargetASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Target);
	if (!TargetASC || (TargetASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute())
		&& TargetASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()) <= 0))
	{
		return false;
	}
	const UModularTeamSubsystem* Teams = GetWorld()->GetSubsystem<UModularTeamSubsystem>();
	return Teams && Teams->CanCauseDamage(this, Target, false);
}

APawn* AMahoraga::FindCombatTarget(float Radius) const
{
	if (!HasAuthority())
	{
		return nullptr;
	}
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MahoragaTarget), false, this);
	GetWorld()->OverlapMultiByObjectType(Overlaps, GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(FMath::Clamp(Radius, 1.f, 10000.f)), Params);
	APawn* Best = nullptr;
	double BestDistance = UE_BIG_NUMBER;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		APawn* Target = Cast<APawn>(Overlap.GetActor());
		if (CanAttackTarget(Target))
		{
			const double Distance = FVector::DistSquared(GetActorLocation(), Target->GetActorLocation());
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = Target;
			}
		}
	}
	return Best;
}

FVector AMahoraga::FindNavigationWaypoint(FVector Destination) const
{
	UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(GetWorld(), GetActorLocation(), Destination, const_cast<AMahoraga*>(this));
	if (Path && Path->IsValid() && Path->PathPoints.Num() > 1)
	{
		return Path->PathPoints[1];
	}
	// 没有 NavMesh 的测试关卡允许无遮挡的直线移动。
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MahoragaPath), false, this);
	FHitResult Hit;
	FCollisionObjectQueryParams Obstacles;
	Obstacles.AddObjectTypesToQuery(ECC_WorldStatic);
	Obstacles.AddObjectTypesToQuery(ECC_WorldDynamic);
	if (!GetWorld()->LineTraceSingleByObjectType(Hit, GetActorLocation(), Destination, Obstacles, Params))
	{
		return Destination;
	}
	return GetActorLocation();
}

void AMahoraga::PerformMeleeAttack(TSubclassOf<UGameplayEffect> DamageEffect, float Range, float Radius)
{
	UAbilitySystemComponent* AbilitySystem = GetAbilitySystemComponent();
	if (!HasAuthority() || bSummonHidden || Health->IsDeadOrDying() || !DamageEffect || !AbilitySystem)
	{
		return;
	}
	const FVector Start = GetActorLocation();
	const FVector End = Start + GetActorForwardVector() * FMath::Clamp(Range, 1.f, 500.f);
	TArray<FHitResult> Hits;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MahoragaMelee), false, this);
	Params.AddIgnoredActor(Summoner);
	GetWorld()->SweepMultiByObjectType(Hits, Start, End, FQuat::Identity,
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(FMath::Clamp(Radius, 1.f, 200.f)), Params);
	TSet<APawn*> Damaged;
	FCollisionObjectQueryParams Obstacles;
	Obstacles.AddObjectTypesToQuery(ECC_WorldStatic);
	Obstacles.AddObjectTypesToQuery(ECC_WorldDynamic);
	for (const FHitResult& Hit : Hits)
	{
		APawn* Target = Cast<APawn>(Hit.GetActor());
		if (!CanAttackTarget(Target) || Damaged.Contains(Target))
		{
			continue;
		}
		FHitResult Obstacle;
		if (GetWorld()->LineTraceSingleByObjectType(Obstacle, Start, Target->GetActorLocation(), Obstacles, Params))
		{
			continue;
		}
		Damaged.Add(Target);
		FGameplayEffectSpecHandle Spec = AbilitySystem->MakeOutgoingSpec(DamageEffect, 1, AbilitySystem->MakeEffectContext());
		if (Spec.IsValid())
		{
			Spec.Data->GetContext().AddHitResult(Hit);
			AbilitySystem->ApplyGameplayEffectSpecToTarget(*Spec.Data, UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Target));
		}
	}
}

void AMahoraga::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	AController* Bot = Cast<AAIController>(GetController());
	Super::EndPlay(EndPlayReason);
	if (HasAuthority() && IsValid(Bot))
	{
		Bot->Destroy();
	}
}

void AMahoraga::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, Summoner);
	DOREPLIFETIME(ThisClass, bSummonHidden);
	DOREPLIFETIME(ThisClass, bPlayerControlled);
}
