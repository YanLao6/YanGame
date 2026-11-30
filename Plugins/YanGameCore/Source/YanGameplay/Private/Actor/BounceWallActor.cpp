#include "Actor/BounceWallActor.h"

#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "GameFramework/Pawn.h"
#include "Messages/VerbMessageHelpers.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "MoverLibrary/MoverGameplayLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BounceWallActor)

DEFINE_LOG_CATEGORY_STATIC(LogBounceWall, Log, All);

ABounceWallActor::ABounceWallActor()
{
	TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerBox"));
	SetRootComponent(TriggerBox);
	TriggerBox->InitBoxExtent(FVector(300.0, 1500.0, 1000.0));
}

void ABounceWallActor::BeginPlay()
{
	Super::BeginPlay();
	TriggerBox->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	TriggerBox->SetGenerateOverlapEvents(true);
	TriggerBox->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandleBeginOverlap);
}

void ABounceWallActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	TriggerBox->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::HandleBeginOverlap);
	Super::EndPlay(EndPlayReason);
}

void ABounceWallActor::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!HasAuthority() || !BounceLaunchEffect)
	{
		return;
	}

	APawn* OtherPawn = Cast<APawn>(OtherActor);
	if (!OtherPawn)
	{
		return;
	}

	UAbilitySystemComponent* TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(OtherPawn);
	if (!TargetASC || (CooldownTag.IsValid() && TargetASC->HasMatchingGameplayTag(CooldownTag)))
	{
		return;
	}

	const FVector BounceVelocity = ComputeBounceVelocity();
	if (BounceVelocity.IsNearlyZero())
	{
		return;
	}

	UMoverGameplayLibrary::ApplyLaunchEffectToTarget(TargetASC, TargetASC, BounceLaunchEffect, BounceVelocity);
	if (NoLandingDuration > 0.f)
	{
		if (UMoverComponent* MoverComp = OtherPawn->FindComponentByClass<UMoverComponent>())
		{
			UMoverAuthorityLibrary::ApplyNoLanding(MoverComp, NoLandingDuration);
		}
	}
	StartCooldown(*TargetASC);
}

FVector ABounceWallActor::ComputeBounceVelocity() const
{
	const FVector InwardDirection = GetActorForwardVector().GetSafeNormal2D();
	if (InwardDirection.IsNearlyZero())
	{
		return FVector::ZeroVector;
	}

	const float UpwardRadians = FMath::DegreesToRadians(UpwardAngleDegrees);
	return (InwardDirection * FMath::Cos(UpwardRadians) + FVector::UpVector * FMath::Sin(UpwardRadians)) * BounceSpeed;
}

void ABounceWallActor::StartCooldown(UAbilitySystemComponent& TargetASC)
{
	if (!BounceCooldownEffect)
	{
		UE_LOG(LogBounceWall, Log, TEXT("%s: 未配置 BounceCooldownEffect，弹射不受冷却限制。"), *GetName());
		return;
	}

	FGameplayEffectContextHandle Context = TargetASC.MakeEffectContext();
	Context.AddInstigator(this, this);
	const FGameplayEffectSpecHandle Spec = TargetASC.MakeOutgoingSpec(BounceCooldownEffect, 1.f, Context);
	if (Spec.IsValid())
	{
		TargetASC.ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
	}
}
