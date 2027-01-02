#include "Abilities/GameplayAbility_GojoRed.h"

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "AbilitySystemComponent.h"
#include "Actor/GojoAttractOrb.h"
#include "Actor/GojoChargeOrb.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_GojoRed)

DEFINE_LOG_CATEGORY_STATIC(LogGojoRedAbility, Log, All);

namespace GojoRedInternal
{
	// Weapon_Capsule：命中角色胶囊与世界几何体的射线检测通道，与 DefaultEngine.ini 保持一致
	constexpr ECollisionChannel ShotTraceChannel = ECC_GameTraceChannel3;

	bool GetLocalCameraAim(const APawn* Pawn, FVector& OutStart, FVector& OutDirection)
	{
		const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
		if (!PC || !PC->IsLocalController())
		{
			return false;
		}

		FRotator CameraRotation;
		PC->GetPlayerViewPoint(OutStart, CameraRotation);
		OutDirection = CameraRotation.Vector();

		// 起点沿射线推进至与 Pawn 视点齐平，避免第三人称下射线从角色背后穿过自身
		OutStart += ((Pawn->GetPawnViewLocation() - OutStart) | OutDirection) * OutDirection;
		return true;
	}
}

UGameplayAbility_GojoRed::UGameplayAbility_GojoRed(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	OrbSocket = TEXT("finger_r");
	OrbClass = AGojoChargeOrb::StaticClass();
}

void UGameplayAbility_GojoRed::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	if (IsActive() && HasAuthority(&ActivationInfo) && !ActorInfo->IsLocallyControlled())
	{
		UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
		TargetDataHandle = ASC->AbilityTargetDataSetDelegate(Handle, ActivationInfo.GetActivationPredictionKey()).AddUObject(this, &ThisClass::OnTargetDataReady);
	}
}

void UGameplayAbility_GojoRed::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && TargetDataHandle.IsValid())
	{
		UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
		ASC->AbilityTargetDataSetDelegate(Handle, ActivationInfo.GetActivationPredictionKey()).Remove(TargetDataHandle);
		ASC->ConsumeClientReplicatedTargetData(Handle, ActivationInfo.GetActivationPredictionKey());
		TargetDataHandle.Reset();
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

float UGameplayAbility_GojoRed::GetRangeForTier(int32 Tier) const
{
	const int32 ClampedTier = FMath::Clamp(Tier, 0, FMath::Max(ChargeTierCount - 1, 0));
	return FMath::Lerp(RangeByCharge.X, RangeByCharge.Y, static_cast<float>(ClampedTier) / FMath::Max(ChargeTierCount - 1, 1));
}

float UGameplayAbility_GojoRed::GetLaunchSpeedForTier(int32 Tier) const
{
	const int32 ClampedTier = FMath::Clamp(Tier, 0, FMath::Max(ChargeTierCount - 1, 0));
	return FMath::Lerp(LaunchSpeedByCharge.X, LaunchSpeedByCharge.Y, static_cast<float>(ClampedTier) / FMath::Max(ChargeTierCount - 1, 1));
}

float UGameplayAbility_GojoRed::GetRange(float ChargeSeconds) const
{
	return GetRangeForTier(GetChargeTier(ChargeSeconds));
}

void UGameplayAbility_GojoRed::TraceAttractOrbsInWorld(const UWorld* World, FHitResult& InOutHit)
{
	if (!World)
	{
		return;
	}

	const FVector Start = InOutHit.TraceStart;
	const FVector Segment = InOutHit.TraceEnd - Start;
	const double SegmentLength = Segment.Size();
	if (SegmentLength <= UE_KINDA_SMALL_NUMBER)
	{
		return;
	}

	const FVector Direction = Segment / SegmentLength;
	double NearestDistance = InOutHit.bBlockingHit ? FVector::Dist(Start, InOutHit.ImpactPoint) : SegmentLength;

	// 吸引球不参与碰撞，按根网格包围球做射线求交
	for (TActorIterator<AGojoAttractOrb> It(World); It; ++It)
	{
		AGojoAttractOrb* AttractOrb = *It;
		if (!IsValid(AttractOrb) || AttractOrb->IsActorBeingDestroyed())
		{
			continue;
		}

		UPrimitiveComponent* OrbComponent = Cast<UPrimitiveComponent>(AttractOrb->GetRootComponent());
		if (!OrbComponent)
		{
			continue;
		}

		const FVector Center = OrbComponent->Bounds.Origin;
		const double RadiusSquared = FMath::Square(OrbComponent->Bounds.SphereRadius);
		if (RadiusSquared <= UE_KINDA_SMALL_NUMBER)
		{
			continue;
		}

		const FVector ToCenter = Center - Start;
		const double Along = ToCenter | Direction;
		const double MissSquared = ToCenter.SizeSquared() - FMath::Square(Along);
		if (MissSquared > RadiusSquared)
		{
			continue;
		}

		const double HalfChord = FMath::Sqrt(RadiusSquared - MissSquared);
		if (Along + HalfChord < 0.0)
		{
			continue;
		}

		const double HitDistance = FMath::Max(Along - HalfChord, 0.0);
		if (HitDistance >= NearestDistance)
		{
			continue;
		}

		const FVector HitLocation = Start + Direction * HitDistance;
		FHitResult OrbHit(AttractOrb, OrbComponent, HitLocation, (HitLocation - Center).GetSafeNormal());
		OrbHit.TraceStart = Start;
		OrbHit.TraceEnd = InOutHit.TraceEnd;
		OrbHit.bBlockingHit = true;
		OrbHit.Distance = HitDistance;
		OrbHit.Time = HitDistance / SegmentLength;
		InOutHit = OrbHit;
		NearestDistance = HitDistance;
	}
}

void UGameplayAbility_GojoRed::OnChargeReleased(float ChargeSeconds)
{
	// 瞄准只能由本地控制端做，服务器上的远端玩家在 OnTargetDataReady 里等结果
	if (!CurrentActorInfo->IsLocallyControlled())
	{
		return;
	}

	APawn* Shooter = Cast<APawn>(GetAvatarActorFromActorInfo());
	FVector Start;
	FVector Direction;
	if (!GojoRedInternal::GetLocalCameraAim(Shooter, Start, Direction))
	{
		UE_LOGF(LogGojoRedAbility, Warning, "GojoRed failed to acquire local camera aim on release");
		Super::OnChargeReleased(ChargeSeconds);
		return;
	}

	const FVector End = Start + Direction * GetRange(ChargeSeconds);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GojoRedShot), false, Shooter);
	FHitResult AimHit;
	if (!GetWorld()->LineTraceSingleByChannel(AimHit, Start, End, GojoRedInternal::ShotTraceChannel, Params))
	{
		AimHit = FHitResult(Start, End);
		AimHit.Location = End;
		AimHit.ImpactPoint = End;
	}
	TraceAttractOrbsInWorld(GetWorld(), AimHit);

	if (HasAuthority(&CurrentActivationInfo))
	{
		AuthFire(AimHit);
		return;
	}

	UAbilitySystemComponent* ASC = CurrentActorInfo->AbilitySystemComponent.Get();
	FScopedPredictionWindow ScopedPrediction(ASC);

	FGameplayAbilityTargetDataHandle Data(new FGameplayAbilityTargetData_SingleTargetHit(AimHit));
	ASC->CallServerSetReplicatedTargetData(CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey(), Data, FGameplayTag(), ASC->ScopedPredictionKey);
}

void UGameplayAbility_GojoRed::OnTargetDataReady(const FGameplayAbilityTargetDataHandle& Data, FGameplayTag ApplicationTag)
{
	UAbilitySystemComponent* ASC = CurrentActorInfo->AbilitySystemComponent.Get();
	ASC->ConsumeClientReplicatedTargetData(CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey());

	const FHitResult* AimHit = Data.Num() > 0 ? Data.Get(0)->GetHitResult() : nullptr;
	if (!AimHit)
	{
		UE_LOGF(LogGojoRedAbility, Warning, "GojoRed received empty TargetData on server");
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	AuthFire(*AimHit);
}

void UGameplayAbility_GojoRed::AuthFire(const FHitResult& AimHit)
{
	const FVector Start = AimHit.TraceStart;
	const FVector Direction = (AimHit.TraceEnd - Start).GetSafeNormal();

	// 射程以服务器计时为准，客户端上报的命中点超出射程时按未命中处理
	const float HeldSeconds = GetHeldSeconds();
	FiredTier = GetChargeTier(HeldSeconds);
	const float Range = GetRange(HeldSeconds);
	const float HitDistance = FVector::Dist(Start, AimHit.ImpactPoint);
	const bool bInRange = AimHit.bBlockingHit && HitDistance <= Range;

	AGojoChargeOrb* FlyingOrb = Cast<AGojoChargeOrb>(Orb);
	if (!FlyingOrb)
	{
		UE_LOGF(LogGojoRedAbility, Warning, "GojoRed AuthFire missing orb instance");
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
		return;
	}

	Orb = nullptr;
	AGojoAttractOrb* HitAttractOrb = bInRange ? Cast<AGojoAttractOrb>(AimHit.GetActor()) : nullptr;
	if (IsValid(HitAttractOrb))
	{
		// 吸引球会移动，红球追踪其球心；技能保持激活直到结算完
		Orb = FlyingOrb;
		FlyingOrb->OnArrived.BindWeakLambda(this, [this, WeakAttractOrb = TWeakObjectPtr<AGojoAttractOrb>(HitAttractOrb)]()
		{
			AuthHandleAttractOrbHit(WeakAttractOrb);
		});
		FlyingOrb->AuthFlyTo(AimHit.ImpactPoint, HitAttractOrb->GetRootComponent());
		return;
	}

	APawn* Target = bInRange ? Cast<APawn>(AimHit.GetActor()) : nullptr;
	USkeletalMeshComponent* TargetMesh = Target ? Target->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	if (Target && TargetMesh)
	{
		// 红球飞到对方身上才生效；技能保持激活直到结算完，被取消时由 EndAbility 回收红球
		Orb = FlyingOrb;
		FlyingOrb->OnArrived.BindWeakLambda(this, [this, WeakTarget = TWeakObjectPtr<APawn>(Target), Direction]()
		{
			AuthHandleOrbArrived(WeakTarget, Direction);
		});
		FlyingOrb->AuthFlyTo(AimHit.ImpactPoint, TargetMesh, HitAttachSocket);
		return;
	}

	const FVector Destination = bInRange ? FVector(AimHit.ImpactPoint) : Start + Direction * Range;
	FlyingOrb->AuthFlyTo(Destination);

	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}

void UGameplayAbility_GojoRed::AuthHandleOrbArrived(TWeakObjectPtr<APawn> WeakTarget, FVector Direction)
{
	AGojoChargeOrb* ArrivedOrb = Cast<AGojoChargeOrb>(Orb);
	Orb = nullptr;

	APawn* Target = WeakTarget.Get();
	USkeletalMeshComponent* TargetMesh = Target ? Target->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	if (!Target || !TargetMesh || !ArrivedOrb)
	{
		if (ArrivedOrb)
		{
			ArrivedOrb->Destroy();
		}
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
		return;
	}

	if (UMoverComponent* TargetMover = Target->FindComponentByClass<UMoverComponent>())
	{
		// 覆盖而非叠加，击飞强度不受对方当前跑动方向影响
		const FVector LaunchVelocity = Direction * GetLaunchSpeedForTier(FiredTier) + FVector::UpVector * LaunchUpSpeed;
		UMoverAuthorityLibrary::ApplyChaosVelocity(TargetMover, LaunchVelocity, /*bOverrideVelocity=*/true, /*bScheduleForSync=*/true);
		if (NoLandingDuration > 0.0f)
		{
			UMoverAuthorityLibrary::ApplyNoLanding(TargetMover, NoLandingDuration);
		}
	}

	// 红球随对方一起飞出，停留片刻后消失
	ArrivedOrb->AttachToComponent(TargetMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, HitAttachSocket);
	ArrivedOrb->SetLifeSpan(OrbLingerTime + UE_KINDA_SMALL_NUMBER);

	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}

void UGameplayAbility_GojoRed::AuthHandleAttractOrbHit(TWeakObjectPtr<AGojoAttractOrb> WeakAttractOrb)
{
	AGojoChargeOrb* ArrivedOrb = Cast<AGojoChargeOrb>(Orb);
	Orb = nullptr;

	if (ArrivedOrb)
	{
		// 吸引球已在飞行途中消失时红球直接消散，不爆炸
		if (AGojoAttractOrb* AttractOrb = WeakAttractOrb.Get())
		{
			AttractOrb->AuthDetonate(ArrivedOrb->GetActorLocation());
		}

		ArrivedOrb->Destroy();
	}

	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}
