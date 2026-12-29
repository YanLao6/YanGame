#include "SukunaSlash/GameplayAbility_SukunaSlash.h"

#include "AbilitySystemComponent.h"
#include "Components/PrimitiveComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "Messages/VerbMessageHelpers.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"
#include "SukunaSlash/SlashScarManager.h"
#include "SukunaSlash/SukunaSlashGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_SukunaSlash)

DEFINE_LOG_CATEGORY_STATIC(LogSukunaSlashAbility, Log, All);

namespace SukunaSlashConsoleVariables
{
	static int32 bEnableChargePreview = 1;
	static FAutoConsoleVariableRef CVarEnableChargePreview(
		TEXT("SukunaSlash.EnableChargePreview"),
		bEnableChargePreview,
		TEXT("蓄力期间在本地绘制宿傩斩击倾角与有界切面预览，1 为启用，0 为关闭。"),
		ECVF_Default);

	static float DrawReleasedSlashDuration = 0.35f;
	static FAutoConsoleVariableRef CVarDrawReleasedSlashDuration(
		TEXT("SukunaSlash.DrawReleasedSlashDuration"),
		DrawReleasedSlashDuration,
		TEXT("释放宿傩斩击后绘制有界刀面线框的持续时间（秒），0 表示关闭。"),
		ECVF_Default);
}

namespace
{
	constexpr int32 MaxDestructiblePenetrationsPerRay = 8;

	bool IsPawnHit(const FHitResult& Hit)
	{
		if (Hit.HitObjectHandle.DoesRepresentClass(APawn::StaticClass()))
		{
			return true;
		}
		const AActor* HitActor = Hit.HitObjectHandle.FetchActor();
		return (HitActor != nullptr) && (Cast<APawn>(HitActor->GetAttachParentActor()) != nullptr);
	}

	bool IsChaosDestructibleHit(const FHitResult& Hit, UGeometryCollectionComponent*& OutGCComp)
	{
		OutGCComp = Cast<UGeometryCollectionComponent>(Hit.GetComponent());
		if (IsValid(OutGCComp))
		{
			return true;
		}
		const UPrimitiveComponent* Comp = Hit.GetComponent();
		return IsValid(Comp) && (Comp->GetCollisionObjectType() == ECC_Destructible);
	}
}

UGameplayAbility_SukunaSlash::UGameplayAbility_SukunaSlash(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;

	SlashArcCueTag = SukunaSlashGameplayTags::GameplayCue_ShinjukuShowdown_SukunaSlash_SlashArc;
	CutCrackCueTag = SukunaSlashGameplayTags::GameplayCue_ShinjukuShowdown_SukunaSlash_CutCrack;
	SurfaceScarCueTag = SukunaSlashGameplayTags::GameplayCue_ShinjukuShowdown_SukunaSlash_SurfaceScar;

	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(SukunaSlashGameplayTags::Ability_ShinjukuShowdown_SukunaSlash);
	SetAssetTags(AssetTags);
}

void UGameplayAbility_SukunaSlash::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	bSlashReleased = false;
	bSlashExecuted = false;
	ChargeElapsedTime = 0.0f;
	RotationSamples.Reset();

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (HasAuthority(&ActivationInfo))
	{
		if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
		{
			UnbindTargetDataDelegate();
			TargetDataDelegateHandle = ASC->AbilityTargetDataSetDelegate(Handle, ActivationInfo.GetActivationPredictionKey())
				.AddUObject(this, &ThisClass::HandleTargetDataReceived);
			ASC->CallReplicatedTargetDataDelegatesIfSet(Handle, ActivationInfo.GetActivationPredictionKey());
		}
	}

	if (ActorInfo != nullptr && ActorInfo->IsLocallyControlled())
	{
		StartRotationSampling();
	}

	UE_LOGF(LogSukunaSlashAbility, Verbose,
		"UGameplayAbility_SukunaSlash::ActivateAbility started. Avatar=%ls Authority=%d Local=%d",
		*GetNameSafe(GetAvatarActorFromActorInfo()),
		HasAuthority(&ActivationInfo) ? 1 : 0,
		(ActorInfo != nullptr && ActorInfo->IsLocallyControlled()) ? 1 : 0);
}

void UGameplayAbility_SukunaSlash::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const bool bReplicateEndAbility,
	const bool bWasCancelled)
{
	StopRotationSampling();
	UnbindTargetDataDelegate();

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_SukunaSlash::InputReleased(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);

	ReleaseSlash();
}

void UGameplayAbility_SukunaSlash::ReleaseSlash()
{
	if (bSlashReleased || !IsActive())
	{
		return;
	}
	bSlashReleased = true;

	StopRotationSampling();

	if (CurrentActorInfo != nullptr && CurrentActorInfo->IsLocallyControlled())
	{
		SubmitLocalSlashTargetData();
	}
}

float UGameplayAbility_SukunaSlash::GetChargeAlpha() const
{
	return FMath::Clamp(ChargeElapsedTime / FMath::Max(MaxChargeTime, UE_KINDA_SMALL_NUMBER), 0.0f, 1.0f);
}

float UGameplayAbility_SukunaSlash::ComputeCutDepthForCharge(const float ChargeAlpha) const
{
	return FMath::Lerp(MinSlashDepth, MaxSlashDepth, FMath::Clamp(ChargeAlpha, 0.0f, 1.0f));
}

float UGameplayAbility_SukunaSlash::ComputeCutWidthForCharge(const float ChargeAlpha) const
{
	return FMath::Lerp(MinSlashWidth, MaxSlashWidth, FMath::Clamp(ChargeAlpha, 0.0f, 1.0f));
}

void UGameplayAbility_SukunaSlash::StartRotationSampling()
{
	StopRotationSampling();

	if (const APawn* AvatarPawn = Cast<APawn>(GetAvatarActorFromActorInfo()))
	{
		if (const AController* Controller = AvatarPawn->GetController())
		{
			LastControlRotation = Controller->GetControlRotation();
		}
	}

	RotationSampleTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &ThisClass::TickSampleRotation));
}

void UGameplayAbility_SukunaSlash::StopRotationSampling()
{
	if (RotationSampleTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(RotationSampleTickerHandle);
		RotationSampleTickerHandle.Reset();
	}
}

bool UGameplayAbility_SukunaSlash::TickSampleRotation(const float DeltaTime)
{
	if (!IsActive() || bSlashReleased)
	{
		return false;
	}

	ChargeElapsedTime += DeltaTime;

	const APawn* AvatarPawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	const AController* Controller = (AvatarPawn != nullptr) ? AvatarPawn->GetController() : nullptr;
	if (Controller == nullptr)
	{
		return true;
	}

	const FRotator CurrentRotation = Controller->GetControlRotation();
	const FRotator DeltaRotation = (CurrentRotation - LastControlRotation).GetNormalized();
	LastControlRotation = CurrentRotation;

	FSlashRotationSample& Sample = RotationSamples.AddDefaulted_GetRef();
	Sample.TimeSeconds = ChargeElapsedTime;
	Sample.Delta = FVector2D(DeltaRotation.Yaw, DeltaRotation.Pitch);

	const float CutoffTime = ChargeElapsedTime - DirectionSampleWindow;
	RotationSamples.RemoveAll([CutoffTime](const FSlashRotationSample& Other)
	{
		return Other.TimeSeconds < CutoffTime;
	});

#if ENABLE_DRAW_DEBUG
	if (bShowLocalChargePreview && SukunaSlashConsoleVariables::bEnableChargePreview != 0)
	{
		FVector Origin = FVector::ZeroVector;
		FVector AimDir = FVector::ForwardVector;
		FVector SlashDir = FVector::RightVector;
		FVector PlaneNormal = FVector::UpVector;
		if (ResolveLocalViewFrame(Origin, AimDir, SlashDir, PlaneNormal))
		{
			if (UWorld* World = GetWorld())
			{
				const float ChargeAlpha = GetChargeAlpha();
				const float PreviewHalfWidth = ComputeCutWidthForCharge(ChargeAlpha) * 0.5f;
				const float PreviewDepth = ComputeCutDepthForCharge(ChargeAlpha);

				FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SukunaSlashPreview), false, GetAvatarActorFromActorInfo());
				FHitResult CenterHit;
				const bool bHit = World->LineTraceSingleByChannel(CenterHit, Origin, Origin + AimDir * MaxSlashRange, ECC_Visibility, QueryParams);
				const FVector PreviewAnchor = bHit ? CenterHit.ImpactPoint : (Origin + AimDir * 800.0f);

				const FVector FrontLeft = PreviewAnchor - SlashDir * PreviewHalfWidth;
				const FVector FrontRight = PreviewAnchor + SlashDir * PreviewHalfWidth;
				const FVector BackLeft = FrontLeft + AimDir * PreviewDepth;
				const FVector BackRight = FrontRight + AimDir * PreviewDepth;

				const FColor PreviewColor = FLinearColor::LerpUsingHSV(FLinearColor(1.0f, 0.45f, 0.1f), FLinearColor(1.0f, 0.05f, 0.15f), ChargeAlpha).ToFColor(true);
				DrawDebugLine(World, FrontLeft, FrontRight, PreviewColor, false, 0.0f, 0, 3.0f);
				DrawDebugLine(World, BackLeft, BackRight, PreviewColor, false, 0.0f, 0, 1.5f);
				DrawDebugLine(World, FrontLeft, BackLeft, PreviewColor, false, 0.0f, 0, 1.5f);
				DrawDebugLine(World, FrontRight, BackRight, PreviewColor, false, 0.0f, 0, 1.5f);
			}
		}
	}
#endif

	return true;
}

FVector2D UGameplayAbility_SukunaSlash::ComputeSampledSlashDirection() const
{
	if (RotationSamples.IsEmpty())
	{
		return FVector2D::ZeroVector;
	}

	const float WindowEnd = RotationSamples.Last().TimeSeconds;
	const float SafeWindow = FMath::Max(DirectionSampleWindow, UE_KINDA_SMALL_NUMBER);

	FVector2D Accumulated = FVector2D::ZeroVector;
	for (const FSlashRotationSample& Sample : RotationSamples)
	{
		const float Weight = FMath::Max(1.0f - (WindowEnd - Sample.TimeSeconds) / SafeWindow, 0.0f);
		Accumulated += Sample.Delta * Weight;
	}

	if (Accumulated.Size() < MinSlashInputMagnitude)
	{
		return FVector2D::ZeroVector;
	}

	return Accumulated.GetSafeNormal();
}

bool UGameplayAbility_SukunaSlash::ResolveLocalViewFrame(
	FVector& OutOrigin,
	FVector& OutAimDir,
	FVector& OutSlashDir,
	FVector& OutPlaneNormal) const
{
	const APawn* AvatarPawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	if (AvatarPawn == nullptr)
	{
		return false;
	}

	FRotator ViewRot = AvatarPawn->GetControlRotation();
	FVector ViewLoc = AvatarPawn->GetPawnViewLocation();
	if (const APlayerController* PC = Cast<APlayerController>(AvatarPawn->GetController()))
	{
		PC->GetPlayerViewPoint(ViewLoc, ViewRot);
	}

	const FRotationMatrix RotMat(ViewRot);
	OutOrigin = ViewLoc;
	OutAimDir = RotMat.GetUnitAxis(EAxis::X).GetSafeNormal();
	const FVector CameraRight = RotMat.GetUnitAxis(EAxis::Y).GetSafeNormal();
	const FVector CameraUp = RotMat.GetUnitAxis(EAxis::Z).GetSafeNormal();

	const FVector2D ScreenDir = ComputeSampledSlashDirection();
	OutSlashDir = (CameraRight * ScreenDir.X + CameraUp * ScreenDir.Y).GetSafeNormal();
	if (OutSlashDir.IsNearlyZero())
	{
		OutSlashDir = CameraRight;
	}

	OutPlaneNormal = FVector::CrossProduct(OutAimDir, OutSlashDir).GetSafeNormal();
	return !OutAimDir.IsNearlyZero() && !OutPlaneNormal.IsNearlyZero();
}

void UGameplayAbility_SukunaSlash::SubmitLocalSlashTargetData()
{
	FVector Origin = FVector::ZeroVector;
	FVector AimDir = FVector::ForwardVector;
	FVector SlashDir = FVector::RightVector;
	FVector PlaneNormal = FVector::UpVector;

	if (!ResolveLocalViewFrame(Origin, AimDir, SlashDir, PlaneNormal))
	{
		UE_LOGF(LogSukunaSlashAbility, Warning, "UGameplayAbility_SukunaSlash::SubmitLocalSlashTargetData failed to resolve view frame.");
		K2_EndAbility();
		return;
	}

	FSlashAbilityTargetData_Geometry* GeometryData = new FSlashAbilityTargetData_Geometry();
	GeometryData->SlashOrigin = Origin;
	GeometryData->AimDirection = AimDir;
	GeometryData->SlashPlaneNormal = PlaneNormal;
	GeometryData->SetChargeAlpha(GetChargeAlpha());

	FGameplayAbilityTargetDataHandle DataHandle;
	DataHandle.Add(GeometryData);

	UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
	if (ASC == nullptr)
	{
		K2_EndAbility();
		return;
	}

	FScopedPredictionWindow ScopedPrediction(ASC);

	if (HasAuthority(&CurrentActivationInfo))
	{
		HandleTargetDataReceived(DataHandle, FGameplayTag());
	}
	else
	{
		ASC->ServerSetReplicatedTargetData(
			CurrentSpecHandle,
			CurrentActivationInfo.GetActivationPredictionKey(),
			DataHandle,
			FGameplayTag(),
			ASC->ScopedPredictionKey);
	}
}

void UGameplayAbility_SukunaSlash::HandleTargetDataReceived(const FGameplayAbilityTargetDataHandle& DataHandle, const FGameplayTag ApplicationTag)
{
	if (!HasAuthority(&CurrentActivationInfo) || bSlashExecuted || !IsActive())
	{
		return;
	}

	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
	{
		ASC->ConsumeClientReplicatedTargetData(CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey());
	}
	UnbindTargetDataDelegate();

	FSlashAbilityTargetData_Geometry GeometryData;
	bool bFoundGeometry = false;
	for (int32 Index = 0; Index < DataHandle.Num(); ++Index)
	{
		const FGameplayAbilityTargetData* Item = DataHandle.Get(Index);
		if (Item != nullptr && Item->GetScriptStruct() == FSlashAbilityTargetData_Geometry::StaticStruct())
		{
			GeometryData = *static_cast<const FSlashAbilityTargetData_Geometry*>(Item);
			bFoundGeometry = true;
			break;
		}
	}

	if (!bFoundGeometry)
	{
		UE_LOGF(LogSukunaSlashAbility, Warning, "UGameplayAbility_SukunaSlash::HandleTargetDataReceived missing geometry target data.");
		K2_EndAbility();
		return;
	}

	bSlashExecuted = true;
	ExecuteAuthoritativeSlash(GeometryData);
	K2_EndAbility();
}

void UGameplayAbility_SukunaSlash::ExecuteAuthoritativeSlash(const FSlashAbilityTargetData_Geometry& GeometryData)
{
	UWorld* World = GetWorld();
	APawn* AvatarPawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	if (World == nullptr || AvatarPawn == nullptr)
	{
		return;
	}

	const FVector AuthoritativeViewLoc = AvatarPawn->GetPawnViewLocation();
	FVector SlashOrigin = FVector(GeometryData.SlashOrigin);
	if (FVector::DistSquared(SlashOrigin, AuthoritativeViewLoc) > FMath::Square(MaxAllowedOriginDeviationCm))
	{
		UE_LOGF(LogSukunaSlashAbility, Warning,
			"UGameplayAbility_SukunaSlash clamped suspicious client slash origin. Avatar=%ls Dist=%.1f",
			*AvatarPawn->GetName(), FVector::Dist(SlashOrigin, AuthoritativeViewLoc));
		SlashOrigin = AuthoritativeViewLoc;
	}

	const FVector AimDir = FVector(GeometryData.AimDirection).GetSafeNormal();
	FVector PlaneNormal = FVector(GeometryData.SlashPlaneNormal).GetSafeNormal();
	if (AimDir.IsNearlyZero() || PlaneNormal.IsNearlyZero())
	{
		return;
	}

	PlaneNormal = (PlaneNormal - AimDir * FVector::DotProduct(PlaneNormal, AimDir)).GetSafeNormal();
	const FVector SlashDir = FVector::CrossProduct(PlaneNormal, AimDir).GetSafeNormal();
	if (PlaneNormal.IsNearlyZero() || SlashDir.IsNearlyZero())
	{
		return;
	}

	const float ChargeAlpha = GeometryData.GetChargeAlpha();
	const float CutWidth = ComputeCutWidthForCharge(ChargeAlpha);
	const float HalfWidth = CutWidth * 0.5f;
	const float CutDepth = ComputeCutDepthForCharge(ChargeAlpha);

	struct FSurfaceScarSample
	{
		FVector Point = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		double ForwardDist = 0.0;
	};

	TArray<AActor*> HitDestructibleActors;
	TSet<AActor*> UniqueDestructibleSet;
	TArray<FChaosSlashDirectHit> DirectChaosHits;
	TArray<FSurfaceScarSample> SurfaceScarSamples;
	TArray<FHitResult> PawnHits;
	TSet<AActor*> DamagedPawns;

	double MinChaosForwardDist = TNumericLimits<double>::Max();
	double MaxChaosForwardDist = 0.0;
	FVector ClosestChaosImpactPoint = FVector::ZeroVector;

	const int32 RayCount = FMath::Max(FanTraceCount, 1);
	for (int32 RayIdx = 0; RayIdx < RayCount; ++RayIdx)
	{
		const float Alpha = (RayCount > 1) ? ((static_cast<float>(RayIdx) / static_cast<float>(RayCount - 1)) * 2.0f - 1.0f) : 0.0f;
		const FVector LateralOffset = SlashDir * (HalfWidth * Alpha);
		const FVector RayOrigin = SlashOrigin + LateralOffset;
		const FVector RayEnd = RayOrigin + AimDir * MaxSlashRange;

		TArray<AActor*> IgnoredActors;
		IgnoredActors.Add(AvatarPawn);

		double FirstDestructibleDistAlongRay = TNumericLimits<double>::Max();
		int32 DestructiblePenetrations = 0;
		int32 PawnPenetrations = 0;

		while (DestructiblePenetrations <= MaxDestructiblePenetrationsPerRay && PawnPenetrations <= MaxPawnPenetrations)
		{
			FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(SukunaSlashRay), /*bTraceComplex=*/false);
			TraceParams.bReturnPhysicalMaterial = true;
			TraceParams.AddIgnoredActors(IgnoredActors);

			FHitResult Hit;
			const bool bHit = World->LineTraceSingleByChannel(Hit, RayOrigin, RayEnd, ECC_Visibility, TraceParams);
			if (!bHit || !Hit.bBlockingHit)
			{
				break;
			}

			AActor* HitActor = Hit.GetActor();
			UPrimitiveComponent* HitComp = Hit.GetComponent();
			if (HitActor == nullptr || HitComp == nullptr)
			{
				break;
			}

			if (IsPawnHit(Hit))
			{
				if (!DamagedPawns.Contains(HitActor))
				{
					DamagedPawns.Add(HitActor);
					PawnHits.Add(Hit);
				}
				IgnoredActors.Add(HitActor);
				++PawnPenetrations;
				continue;
			}

			UGeometryCollectionComponent* GCComp = nullptr;
			if (IsChaosDestructibleHit(Hit, GCComp))
			{
				const double DistAlongRay = FVector::DotProduct(Hit.ImpactPoint - SlashOrigin, AimDir);
				const AChaosDestructibleActor* ChaosActor = Cast<AChaosDestructibleActor>(HitActor);
				const bool bIsPenetrableProp = (ChaosActor != nullptr) && ChaosActor->bAllowSlashRayPenetration;

				if (!bIsPenetrableProp)
				{
					if (FirstDestructibleDistAlongRay == TNumericLimits<double>::Max())
					{
						FirstDestructibleDistAlongRay = DistAlongRay;
					}
					else if (DistAlongRay - FirstDestructibleDistAlongRay > static_cast<double>(CutDepth))
					{
						break;
					}
				}

				if (!UniqueDestructibleSet.Contains(HitActor))
				{
					UniqueDestructibleSet.Add(HitActor);
					HitDestructibleActors.Add(HitActor);
				}

				if (IsValid(GCComp))
				{
					FChaosSlashDirectHit& DirectHit = DirectChaosHits.Emplace_GetRef();
					DirectHit.GeometryCollectionComp = GCComp;
					DirectHit.ItemIndex = Hit.Item;
					DirectHit.ImpactPoint = Hit.ImpactPoint;
					DirectHit.ImpactNormal = Hit.ImpactNormal;
				}

				if (DistAlongRay < MinChaosForwardDist)
				{
					MinChaosForwardDist = DistAlongRay;
					ClosestChaosImpactPoint = Hit.ImpactPoint;
				}
				MaxChaosForwardDist = FMath::Max(MaxChaosForwardDist, DistAlongRay);

				IgnoredActors.Add(HitActor);
				++DestructiblePenetrations;
				continue;
			}

			// 命中不可破坏静态基底（地面 DEM、道路、桥梁、远景）：采样用于贴合宿傩斩痕 Decal
			const double DistAlongRay = FVector::DotProduct(Hit.ImpactPoint - SlashOrigin, AimDir);
			FSurfaceScarSample& Sample = SurfaceScarSamples.Emplace_GetRef();
			Sample.Point = Hit.ImpactPoint;
			Sample.Normal = Hit.ImpactNormal;
			Sample.ForwardDist = DistAlongRay;
			break;
		}
	}

	// 1. 结算敌方 Pawn 伤害
	UAbilitySystemComponent* SourceASC = GetAbilitySystemComponentFromActorInfo();
	if (SourceASC != nullptr && SlashDamageEffect != nullptr)
	{
		for (const FHitResult& PawnHit : PawnHits)
		{
			if (UAbilitySystemComponent* TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(PawnHit.GetActor()))
			{
				FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(SlashDamageEffect, GetAbilityLevel());
				if (SpecHandle.IsValid())
				{
					SpecHandle.Data->GetContext().AddHitResult(PawnHit);
					SourceASC->ApplyGameplayEffectSpecToTarget(*SpecHandle.Data.Get(), TargetASC);
				}
			}
		}
	}

	// 2. 仅针对射线实际命中的每个 Chaos 可破坏目标，按各自入射距离与精确 CutDepth 分别下发局部断连斩击，
	//    避免单条射线击中远处物体时拉伸深度误穿前排物体
	bool bDispatchedChaosField = false;
	FVector CueRepresentativePoint = SlashOrigin + AimDir * FMath::Min(800.0f, MaxSlashRange);
	double ClosestImpactDist = TNumericLimits<double>::Max();

	if (!HitDestructibleActors.IsEmpty() && MinChaosForwardDist < TNumericLimits<double>::Max())
	{
		if (UChaosSlashDestructionSubsystem* DestructionSubsystem = World->GetSubsystem<UChaosSlashDestructionSubsystem>())
		{
			struct FPerActorSlashGroup
			{
				AActor* TargetActor = nullptr;
				double MinForwardDist = TNumericLimits<double>::Max();
				TArray<FChaosSlashDirectHit> ActorDirectHits;
			};

			TMap<AActor*, int32> ActorToGroupIdx;
			TArray<FPerActorSlashGroup> ActorGroups;
			ActorGroups.Reserve(HitDestructibleActors.Num());

			for (AActor* DestructibleActor : HitDestructibleActors)
			{
				if (!IsValid(DestructibleActor))
				{
					continue;
				}
				const int32 GroupIdx = ActorGroups.Num();
				FPerActorSlashGroup& Group = ActorGroups.AddDefaulted_GetRef();
				Group.TargetActor = DestructibleActor;
				ActorToGroupIdx.Add(DestructibleActor, GroupIdx);
			}

			for (const FChaosSlashDirectHit& DirectHit : DirectChaosHits)
			{
				UGeometryCollectionComponent* GCComp = DirectHit.GeometryCollectionComp.Get();
				AActor* OwnerActor = IsValid(GCComp) ? GCComp->GetOwner() : nullptr;
				if (const int32* GroupIdx = ActorToGroupIdx.Find(OwnerActor))
				{
					FPerActorSlashGroup& Group = ActorGroups[*GroupIdx];
					const double HitDist = FMath::Max(FVector::DotProduct(DirectHit.ImpactPoint - SlashOrigin, AimDir), 0.0);
					Group.MinForwardDist = FMath::Min(Group.MinForwardDist, HitDist);
					Group.ActorDirectHits.Add(DirectHit);
				}
			}

			const double FallbackEntryDist = FMath::Max(MinChaosForwardDist, 0.0);
			for (const FPerActorSlashGroup& Group : ActorGroups)
			{
				const double ActorEntryDist = (Group.MinForwardDist < TNumericLimits<double>::Max())
					? Group.MinForwardDist
					: FallbackEntryDist;

				FWorldBoundedSlash WorldSlash;
				WorldSlash.CutOrigin = SlashOrigin + AimDir * ActorEntryDist;
				WorldSlash.PlaneNormal = PlaneNormal;
				WorldSlash.CutForward = AimDir;
				WorldSlash.HalfWidthCm = HalfWidth;
				WorldSlash.DepthCm = CutDepth;
				WorldSlash.ShearSlideSpeed = ShearSlideSpeed;
				WorldSlash.SeparationSpeed = SeparationSpeed;
				WorldSlash.ChargeAlpha = ChargeAlpha;
				WorldSlash.bCanCollapseSkyscrapers = bAllowSkyscraperCollapse;

				TArray<AActor*> SingleTargetList;
				SingleTargetList.Add(Group.TargetActor);
				if (DestructionSubsystem->ApplySlashField(
					WorldSlash,
					SingleTargetList,
					Group.ActorDirectHits,
					DestructionProfileOverride.Get()))
				{
					bDispatchedChaosField = true;
				}
			}

			if (bDispatchedChaosField)
			{
				ClosestImpactDist = FallbackEntryDist;
				CueRepresentativePoint = ClosestChaosImpactPoint;
			}
		}
	}

	// 3. 聚合静态不可破坏地表/道路/桥梁射线采样点，生成一条沿真实刀面交线贴合的宿傩斩痕 Decal
	if (!SurfaceScarSamples.IsEmpty())
	{
		if (ASlashScarManager* ScarManager = ASlashScarManager::FindInWorld(World))
		{
			FVector AvgPoint = FVector::ZeroVector;
			FVector AvgNormal = FVector::ZeroVector;
			double MinLateral = TNumericLimits<double>::Max();
			double MaxLateral = TNumericLimits<double>::Lowest();
			double ClosestScarDist = TNumericLimits<double>::Max();

			for (const FSurfaceScarSample& Sample : SurfaceScarSamples)
			{
				AvgPoint += Sample.Point;
				AvgNormal += Sample.Normal;
				const double LateralProj = FVector::DotProduct(Sample.Point - SlashOrigin, SlashDir);
				MinLateral = FMath::Min(MinLateral, LateralProj);
				MaxLateral = FMath::Max(MaxLateral, LateralProj);
				ClosestScarDist = FMath::Min(ClosestScarDist, Sample.ForwardDist);
			}

			AvgPoint /= static_cast<double>(SurfaceScarSamples.Num());
			AvgNormal = AvgNormal.GetSafeNormal();
			if (AvgNormal.IsNearlyZero())
			{
				AvgNormal = FVector::UpVector;
			}

			const UChaosDestructionProfile* Profile = (DestructionProfileOverride != nullptr)
				? DestructionProfileOverride.Get()
				: ScarManager->GetEffectiveProfile();
			const float SpanLength = static_cast<float>(FMath::Max(MaxLateral - MinLateral, 180.0));
			const float ScarLength = FMath::Clamp(SpanLength + 120.0f, 180.0f, CutWidth);
			const float ScarWidth = (Profile != nullptr) ? Profile->DefaultScarWidthCm : 46.0f;

			FVector SurfaceScarAxis = FVector::CrossProduct(PlaneNormal, AvgNormal).GetSafeNormal();
			if (SurfaceScarAxis.IsNearlyZero())
			{
				SurfaceScarAxis = SlashDir;
			}

			ScarManager->RecordSurfaceScar(AvgPoint, AvgNormal, SurfaceScarAxis, ScarLength, ScarWidth);

			if (ClosestScarDist < ClosestImpactDist)
			{
				ClosestImpactDist = ClosestScarDist;
				CueRepresentativePoint = AvgPoint;
			}
		}
	}

	// 4. 触发刀光弧线、Chaos 切口裂响与地表斩痕 GameplayCue
	if (SourceASC != nullptr)
	{
		if (SlashArcCueTag.IsValid())
		{
			FGameplayCueParameters CueParams;
			CueParams.Location = CueRepresentativePoint;
			CueParams.Normal = PlaneNormal;
			CueParams.RawMagnitude = ChargeAlpha;
			SourceASC->ExecuteGameplayCue(SlashArcCueTag, CueParams);
		}

		if (bDispatchedChaosField && CutCrackCueTag.IsValid())
		{
			FGameplayCueParameters CrackParams;
			CrackParams.Location = CueRepresentativePoint;
			CrackParams.Normal = PlaneNormal;
			CrackParams.RawMagnitude = CutWidth;
			SourceASC->ExecuteGameplayCue(CutCrackCueTag, CrackParams);
		}

		if (!SurfaceScarSamples.IsEmpty() && SurfaceScarCueTag.IsValid())
		{
			FGameplayCueParameters ScarParams;
			ScarParams.Location = SurfaceScarSamples[SurfaceScarSamples.Num() / 2].Point;
			ScarParams.Normal = SurfaceScarSamples[SurfaceScarSamples.Num() / 2].Normal;
			ScarParams.RawMagnitude = ChargeAlpha;
			SourceASC->ExecuteGameplayCue(SurfaceScarCueTag, ScarParams);
		}
	}

#if ENABLE_DRAW_DEBUG
	if (SukunaSlashConsoleVariables::DrawReleasedSlashDuration > 0.0f)
	{
		const FVector AnchorPoint = (bDispatchedChaosField || !SurfaceScarSamples.IsEmpty())
			? CueRepresentativePoint
			: (SlashOrigin + AimDir * 800.0f);
		const FVector FL = AnchorPoint - SlashDir * HalfWidth;
		const FVector FR = AnchorPoint + SlashDir * HalfWidth;
		const FVector BL = FL + AimDir * CutDepth;
		const FVector BR = FR + AimDir * CutDepth;
		const float Dur = SukunaSlashConsoleVariables::DrawReleasedSlashDuration;
		DrawDebugLine(World, FL, FR, FColor::Red, false, Dur, 0, 4.0f);
		DrawDebugLine(World, BL, BR, FColor::Orange, false, Dur, 0, 2.0f);
		DrawDebugLine(World, FL, BL, FColor::Orange, false, Dur, 0, 2.0f);
		DrawDebugLine(World, FR, BR, FColor::Orange, false, Dur, 0, 2.0f);
	}
#endif

	UE_LOGF(LogSukunaSlashAbility, Log,
		"UGameplayAbility_SukunaSlash (Chaos) executed. Avatar=%ls Charge=%.2f Width=%.0f Depth=%.0f DestructibleActors=%d DirectHits=%d Scars=%d PawnHits=%d",
		*AvatarPawn->GetName(), ChargeAlpha, CutWidth, CutDepth, HitDestructibleActors.Num(), DirectChaosHits.Num(), SurfaceScarSamples.Num(), PawnHits.Num());
}

void UGameplayAbility_SukunaSlash::UnbindTargetDataDelegate()
{
	if (!TargetDataDelegateHandle.IsValid())
	{
		return;
	}

	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
	{
		ASC->AbilityTargetDataSetDelegate(CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey())
			.Remove(TargetDataDelegateHandle);
	}
	TargetDataDelegateHandle.Reset();
}
