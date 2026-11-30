#include "Actor/LauncherActor.h"

#include "AIController.h"
#include "AbilitySystemComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Messages/VerbMessageHelpers.h"
#include "MoverComponent.h"
#include "WorldTrigger/WorldTriggerInputComponent.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LauncherActor)

ALauncherActor::ALauncherActor()
{
	ActivateCueTag = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.World.Launcher.Activate"));
}

void ALauncherActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (UStaticMeshComponent* LauncherMesh = FindComponentByClass<UStaticMeshComponent>())
	{
		if (UMaterialInstanceDynamic* Material = LauncherMesh->CreateDynamicMaterialInstance(0, LauncherMesh->GetMaterial(0)))
		{
			Material->SetScalarParameterValue(TEXT("Intensity"), GlowIntensity);
			Material->SetVectorParameterValue(TEXT("Color"), LightColor);
		}
	}

	if (UPointLightComponent* PointLight = FindComponentByClass<UPointLightComponent>())
	{
		PointLight->SetLightColor(LightColor);
		PointLight->SetIntensity(LightIntensity);
		PointLight->SetAttenuationRadius(LightAttenuation);
	}

	if (USphereComponent* Sphere = FindComponentByClass<USphereComponent>())
	{
		Sphere->SetSphereRadius(SphereRadius);
	}

	Target.X = FMath::Clamp(Target.X, -5500.0, 5500.0);
	Target.Y = 0.0;
	Target.Z = FMath::Clamp(Target.Z, -500.0, 500.0);
}

void ALauncherActor::BeginPlay()
{
	Super::BeginPlay();
	USphereComponent* Sphere = FindComponentByClass<USphereComponent>();
	if (!Sphere)
	{
		return;
	}

	FYanLaunchPadRegistration Registration;
	Registration.bVerticalOnly = LaunchMode == ELauncherMode::Up;
	Registration.UpOverride = UpOverride;
	Registration.Multiplier = Multiplier;
	Registration.bUseTarget = bUseTarget;
	Registration.Target = Target;
	Registration.bDoNotActivateOnFallEntry = bDoNotActivateOnFallEntry;
	Registration.MinimumVerticalVelocityAllowed = MinimumVerticalVelocityAllowed;
	RegisteredTriggerId = UYanWorldTriggerSubsystem::RegisterLaunchPad(this, Sphere, Registration);
	if (RegisteredTriggerId == 0)
	{
		return;
	}

	BoundSphere = Sphere;
	Sphere->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandleBeginOverlap);
	if (HasAuthority())
	{
		if (UYanWorldTriggerSubsystem* Triggers = GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Triggers->OnLaunchApplied.AddUniqueDynamic(this, &ThisClass::HandleLaunchApplied);
		}
	}
}

void ALauncherActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (USphereComponent* Sphere = BoundSphere.Get())
	{
		Sphere->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::HandleBeginOverlap);
	}
	BoundSphere.Reset();

	if (RegisteredTriggerId != 0)
	{
		if (UYanWorldTriggerSubsystem* Triggers = GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Triggers->OnLaunchApplied.RemoveDynamic(this, &ThisClass::HandleLaunchApplied);
		}
		UYanWorldTriggerSubsystem::UnregisterTrigger(this);
		RegisteredTriggerId = 0;
	}
	Super::EndPlay(EndPlayReason);
}

void ALauncherActor::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	APawn* OtherPawn = Cast<APawn>(OtherActor);
	if (RegisteredTriggerId == 0 || !OtherPawn || !OtherPawn->IsLocallyControlled() || Cast<AAIController>(OtherPawn->GetController()))
	{
		return;
	}

	const UMoverComponent* MoverComp = OtherPawn->FindComponentByClass<UMoverComponent>();
	if (!MoverComp || (bDoNotActivateOnFallEntry && MoverComp->GetVelocity().Z < MinimumVerticalVelocityAllowed))
	{
		return;
	}

	if (UWorldTriggerInputComponent* TriggerInput = UWorldTriggerInputComponent::FindOrAdd(OtherPawn))
	{
		TriggerInput->RequestLaunch(RegisteredTriggerId);
	}
}

void ALauncherActor::HandleLaunchApplied(APawn* TargetPawn, int32 TriggerId, int32 RequestId)
{
	if (!HasAuthority() || TriggerId != RegisteredTriggerId || RequestId <= 0 || !TargetPawn || !ActivateCueTag.IsValid())
	{
		return;
	}

	if (UAbilitySystemComponent* TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(TargetPawn))
	{
		FGameplayCueParameters CueParams;
		// 允许现有 Cue 在本地受控 Pawn 上播放；此处无预测副本。
		CueParams.RawMagnitude = 1.f;
		CueParams.Location = GetActorLocation();
		CueParams.EffectCauser = this;
		CueParams.Instigator = TargetPawn;
		TargetASC->ExecuteGameplayCue(ActivateCueTag, CueParams);
	}
}
