#include "SukunaSlash/GameplayAbility_SukunaSlash.h"

#include "AbilitySystemComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Messages/VerbMessageHelpers.h"
#include "SukunaSlash/SliceableBuildingActor.h"
#include "SukunaSlash/SliceableTargetInterface.h"
#include "SukunaSlash/SliceableWorldDestructionManager.h"
#include "SukunaSlash/SliceableWorldProfile.h"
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
	constexpr int32 MaxBuildingPenetrationsPerRay = 6;
	constexpr int32 MaxCosmeticPenetrationsPerRay = 8;
	constexpr double CosmeticStepThroughCm = 90.0;

	bool IsPawnHit(const FHitResult& Hit)
	{
		if (Hit.HitObjectHandle.DoesRepresentClass(APawn::StaticClass()))
		{
			return true;
		}
		const AActor* HitActor = Hit.HitObjectHandle.FetchActor();
		return (HitActor != nullptr) && (Cast<APawn>(HitActor->GetAttachParentActor()) != nullptr);
	}

	struct FWorldComponentHitKey
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		int32 InstanceIndex = INDEX_NONE;

		bool operator==(const FWorldComponentHitKey& Other) const
		{
			return Component == Other.Component && InstanceIndex == Other.InstanceIndex;
		}

		friend uint32 GetTypeHash(const FWorldComponentHitKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Component), GetTypeHash(Key.InstanceIndex));
		}
	};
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

	// 服务端绑定 TargetData 到达回调，等待本地控制端松手后提交挥刀几何参数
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
		// 未主动挥动鼠标时退化为水平横斩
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

	// 服务端防作弊边界校验：将客户端上报原点限制在权威角色周围合法距离内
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

	// 严格正交化切面法线与挥砍宽度方向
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

	ASliceableWorldDestructionManager* WorldManager = ASliceableWorldDestructionManager::FindInWorld(World);

	struct FSliceableHitRecord
	{
		AActor* Actor = nullptr;
		double MinForwardDist = TNumericLimits<double>::Max();
		FVector FirstImpactPoint = FVector::ZeroVector;
	};

	struct FWorldComponentHitRecord
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		int32 InstanceIndex = INDEX_NONE;
		ESliceSurfaceTier Tier = ESliceSurfaceTier::Tier4_SurfaceScar;
		double MinForwardDist = TNumericLimits<double>::Max();
		FVector FirstImpactPoint = FVector::ZeroVector;
		FVector FirstImpactNormal = FVector::UpVector;
	};

	struct FSurfaceScarSample
	{
		FVector Point = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		double ForwardDist = 0.0;
	};

	TMap<TWeakObjectPtr<AActor>, FSliceableHitRecord> SliceableHits;
	TMap<FWorldComponentHitKey, FWorldComponentHitRecord> WorldComponentHits;
	TMap<TWeakObjectPtr<AActor>, FWorldComponentHitRecord> SkyscraperActorHits;
	TArray<FSurfaceScarSample> SurfaceScarSamples;
	TArray<FHitResult> PawnHits;
	TSet<AActor*> DamagedPawns;

	const int32 RayCount = FMath::Max(FanTraceCount, 1);
	for (int32 RayIdx = 0; RayIdx < RayCount; ++RayIdx)
	{
		const float Alpha = (RayCount > 1) ? ((static_cast<float>(RayIdx) / static_cast<float>(RayCount - 1)) * 2.0f - 1.0f) : 0.0f;
		const FVector LateralOffset = SlashDir * (HalfWidth * Alpha);
		const FVector RayOrigin = SlashOrigin + LateralOffset;
		const FVector RayEnd = RayOrigin + AimDir * MaxSlashRange;

		FVector CurrentStart = RayOrigin;
		TArray<AActor*> IgnoredActors;
		TArray<UPrimitiveComponent*> IgnoredComponents;
		IgnoredActors.Add(AvatarPawn);

		double FirstBuildingDistAlongRay = TNumericLimits<double>::Max();
		int32 BuildingPenetrations = 0;
		int32 CosmeticPenetrations = 0;
		int32 PawnPenetrations = 0;
		FWorldComponentHitKey LastCosmeticKey;

		while (BuildingPenetrations <= MaxBuildingPenetrationsPerRay
			&& CosmeticPenetrations <= MaxCosmeticPenetrationsPerRay
			&& PawnPenetrations <= MaxPawnPenetrations)
		{
			if (FVector::DotProduct(RayEnd - CurrentStart, AimDir) <= 10.0)
			{
				break;
			}

			FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(SukunaSlashRay), /*bTraceComplex=*/false);
			TraceParams.bReturnPhysicalMaterial = true;
			TraceParams.AddIgnoredActors(IgnoredActors);
			TraceParams.AddIgnoredComponents(IgnoredComponents);

			FHitResult Hit;
			const bool bHit = World->LineTraceSingleByChannel(Hit, CurrentStart, RayEnd, ECC_Visibility, TraceParams);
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

			// 1. 直接命中的可斩击建筑或动态大块刚体（兼容独立测试关与已按需实体化建筑）
			if (ISliceableTargetInterface* Sliceable = Cast<ISliceableTargetInterface>(HitActor);
				Sliceable != nullptr && Sliceable->CanBeSliced())
			{
				const double DistAlongRay = FVector::DotProduct(Hit.ImpactPoint - SlashOrigin, AimDir);
				if (FirstBuildingDistAlongRay == TNumericLimits<double>::Max())
				{
					FirstBuildingDistAlongRay = DistAlongRay;
				}
				else if (DistAlongRay - FirstBuildingDistAlongRay > static_cast<double>(CutDepth))
				{
					break;
				}

				FSliceableHitRecord& Record = SliceableHits.FindOrAdd(HitActor);
				Record.Actor = HitActor;
				if (DistAlongRay < Record.MinForwardDist)
				{
					Record.MinForwardDist = DistAlongRay;
					Record.FirstImpactPoint = Hit.ImpactPoint;
				}

				IgnoredActors.Add(HitActor);
				++BuildingPenetrations;
				continue;
			}

			// 2. 命中大地图普通 StaticMesh / ISM / HISM：交由全局破坏管理器按 Tier 1~4 分流
			if (WorldManager != nullptr && HitComp->IsA<UStaticMeshComponent>())
			{
				const USliceableBuildingProfile* UnusedOverride = nullptr;
				const ESliceSurfaceTier Tier = WorldManager->ClassifyHitComponent(HitComp, UnusedOverride);
				const int32 InstanceIdx = HitComp->IsA<UInstancedStaticMeshComponent>() ? Hit.Item : INDEX_NONE;
				const double DistAlongRay = FVector::DotProduct(Hit.ImpactPoint - SlashOrigin, AimDir);

				if (Tier == ESliceSurfaceTier::Tier3_CosmeticProp)
				{
					FWorldComponentHitKey CompKey;
					CompKey.Component = HitComp;
					CompKey.InstanceIndex = InstanceIdx;

					if (!WorldComponentHits.Contains(CompKey))
					{
						FWorldComponentHitRecord& Record = WorldComponentHits.Add(CompKey);
						Record.Component = HitComp;
						Record.InstanceIndex = InstanceIdx;
						Record.Tier = Tier;
						Record.MinForwardDist = DistAlongRay;
						Record.FirstImpactPoint = Hit.ImpactPoint;
						Record.FirstImpactNormal = Hit.ImpactNormal;
					}

					// 轻小街具与树木允许刀光穿透继续斩向后方建筑；若步进后仍打中同一实例则跳过该组件防卡死
					if (CompKey == LastCosmeticKey)
					{
						IgnoredComponents.Add(HitComp);
					}
					else
					{
						LastCosmeticKey = CompKey;
						CurrentStart = Hit.ImpactPoint + AimDir * CosmeticStepThroughCm;
					}
					++CosmeticPenetrations;
					continue;
				}

				if (Tier == ESliceSurfaceTier::Tier2_SkyscraperSection)
				{
					// 单次挥刀对同一栋摩天楼严格合并为 1 次命中，避免扇区多条射线把 1 刀轻斩累计成多刀瞬间坍塌
					FWorldComponentHitRecord& TowerRecord = SkyscraperActorHits.FindOrAdd(HitActor);
					const bool bIncomingIsInstancedFloor = (InstanceIdx != INDEX_NONE);
					const bool bExistingIsInstancedFloor = (TowerRecord.InstanceIndex != INDEX_NONE);
					const bool bShouldReplace =
						!TowerRecord.Component.IsValid()
						|| (bIncomingIsInstancedFloor && !bExistingIsInstancedFloor)
						|| (bIncomingIsInstancedFloor == bExistingIsInstancedFloor && DistAlongRay < TowerRecord.MinForwardDist);

					if (bShouldReplace)
					{
						TowerRecord.Component = HitComp;
						TowerRecord.InstanceIndex = InstanceIdx;
						TowerRecord.Tier = Tier;
						TowerRecord.MinForwardDist = DistAlongRay;
						TowerRecord.FirstImpactPoint = Hit.ImpactPoint;
						TowerRecord.FirstImpactNormal = Hit.ImpactNormal;
					}
					break;
				}

				if (Tier == ESliceSurfaceTier::Tier1_InteractiveSlice)
				{
					if (FirstBuildingDistAlongRay == TNumericLimits<double>::Max())
					{
						FirstBuildingDistAlongRay = DistAlongRay;
					}
					else if (DistAlongRay - FirstBuildingDistAlongRay > static_cast<double>(CutDepth))
					{
						break;
					}

					FWorldComponentHitKey CompKey;
					CompKey.Component = HitComp;
					CompKey.InstanceIndex = InstanceIdx;

					FWorldComponentHitRecord& Record = WorldComponentHits.FindOrAdd(CompKey);
					Record.Component = HitComp;
					Record.InstanceIndex = InstanceIdx;
					Record.Tier = Tier;
					if (DistAlongRay < Record.MinForwardDist)
					{
						Record.MinForwardDist = DistAlongRay;
						Record.FirstImpactPoint = Hit.ImpactPoint;
						Record.FirstImpactNormal = Hit.ImpactNormal;
					}

					if (InstanceIdx == INDEX_NONE)
					{
						IgnoredComponents.Add(HitComp);
					}
					else
					{
						CurrentStart = Hit.ImpactPoint + AimDir * CosmeticStepThroughCm;
					}
					++BuildingPenetrations;
					continue;
				}

				if (Tier == ESliceSurfaceTier::Tier4_SurfaceScar)
				{
					FSurfaceScarSample& Sample = SurfaceScarSamples.Emplace_GetRef();
					Sample.Point = Hit.ImpactPoint;
					Sample.Normal = Hit.ImpactNormal;
					Sample.ForwardDist = DistAlongRay;
					break;
				}
			}

			// 未启用世界破坏管理器或命中 Ignore 物体，终止当前射线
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

	// 2. 向所有已实体化的可斩击建筑目标提交有界切割请求
	int32 SubmittedTargetCount = 0;
	FVector CueRepresentativePoint = SlashOrigin + AimDir * FMath::Min(800.0f, MaxSlashRange);
	double ClosestImpactDist = TNumericLimits<double>::Max();

	for (const TPair<TWeakObjectPtr<AActor>, FSliceableHitRecord>& Pair : SliceableHits)
	{
		AActor* TargetActor = Pair.Key.Get();
		ISliceableTargetInterface* Sliceable = Cast<ISliceableTargetInterface>(TargetActor);
		if (Sliceable == nullptr || !Sliceable->CanBeSliced())
		{
			continue;
		}

		const double ForwardDist = FMath::Max(Pair.Value.MinForwardDist, 0.0);
		const FVector BoundedCutOrigin = SlashOrigin + AimDir * ForwardDist;

		FWorldBoundedSlash WorldSlash;
		WorldSlash.CutOrigin = BoundedCutOrigin;
		WorldSlash.PlaneNormal = PlaneNormal;
		WorldSlash.CutForward = AimDir;
		WorldSlash.HalfWidthCm = HalfWidth;
		WorldSlash.DepthCm = CutDepth;
		WorldSlash.ShearSlideSpeed = ShearSlideSpeed;
		WorldSlash.SeparationSpeed = SeparationSpeed;
		WorldSlash.ChargeAlpha = ChargeAlpha;
		WorldSlash.bCanCollapseSkyscrapers = bAllowSkyscraperCollapse;
		WorldSlash.bIgnoreMaxTargetSize = bIgnoreTargetSizeLimit;

		if (Sliceable->TrySubmitWorldSlice(WorldSlash))
		{
			++SubmittedTargetCount;
			if (ForwardDist < ClosestImpactDist)
			{
				ClosestImpactDist = ForwardDist;
				CueRepresentativePoint = BoundedCutOrigin;
			}
		}
	}

	// 3. 向大地图全局破坏管理器提交 Tier 1 / Tier 2 / Tier 3 命中目标
	int32 WorldDestructionCount = 0;
	if (WorldManager != nullptr)
	{
		// 将按栋去重后的摩天楼命中并入提交列表
		for (const TPair<TWeakObjectPtr<AActor>, FWorldComponentHitRecord>& TowerPair : SkyscraperActorHits)
		{
			FWorldComponentHitKey Key;
			Key.Component = TowerPair.Value.Component;
			Key.InstanceIndex = TowerPair.Value.InstanceIndex;
			WorldComponentHits.Add(Key, TowerPair.Value);
		}

		for (const TPair<FWorldComponentHitKey, FWorldComponentHitRecord>& Pair : WorldComponentHits)
		{
			UPrimitiveComponent* TargetComp = Pair.Value.Component.Get();
			if (!IsValid(TargetComp))
			{
				continue;
			}

			const double ForwardDist = FMath::Max(Pair.Value.MinForwardDist, 0.0);
			const FVector BoundedCutOrigin = SlashOrigin + AimDir * ForwardDist;

			FWorldBoundedSlash WorldSlash;
			WorldSlash.CutOrigin = BoundedCutOrigin;
			WorldSlash.PlaneNormal = PlaneNormal;
			WorldSlash.CutForward = AimDir;
			WorldSlash.HalfWidthCm = HalfWidth;
			WorldSlash.DepthCm = CutDepth;
			WorldSlash.ShearSlideSpeed = ShearSlideSpeed;
			WorldSlash.SeparationSpeed = SeparationSpeed;
			WorldSlash.ChargeAlpha = ChargeAlpha;
			WorldSlash.bCanCollapseSkyscrapers = bAllowSkyscraperCollapse;
			WorldSlash.bIgnoreMaxTargetSize = bIgnoreTargetSizeLimit;

			if (WorldManager->HandleWorldComponentSlash(
				TargetComp,
				Pair.Value.InstanceIndex,
				WorldSlash,
				Pair.Value.FirstImpactPoint,
				Pair.Value.FirstImpactNormal))
			{
				++WorldDestructionCount;
				if (ForwardDist < ClosestImpactDist)
				{
					ClosestImpactDist = ForwardDist;
					CueRepresentativePoint = Pair.Value.FirstImpactPoint;
				}
			}
		}

		// 4. 聚合 Tier 4 地表/道路/桥梁射线采样点，生成一条沿刀面交线贴合的连贯宿傩斩痕
		if (!SurfaceScarSamples.IsEmpty())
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

			const USliceableWorldProfile* WorldProf = WorldManager->GetEffectiveProfile();
			const float SpanLength = static_cast<float>(FMath::Max(MaxLateral - MinLateral, 180.0));
			const float ScarLength = FMath::Clamp(SpanLength + 120.0f, 180.0f, CutWidth);
			const float ScarWidth = (WorldProf != nullptr) ? WorldProf->DefaultScarWidthCm : 42.0f;

			// 取刀面与命中表面的真实 3D 交线作为斩痕延伸主轴，避免竖斩地面时投影退化
			FVector SurfaceScarAxis = FVector::CrossProduct(PlaneNormal, AvgNormal).GetSafeNormal();
			if (SurfaceScarAxis.IsNearlyZero())
			{
				SurfaceScarAxis = SlashDir;
			}

			WorldManager->RecordSurfaceScar(AvgPoint, AvgNormal, SurfaceScarAxis, ScarLength, ScarWidth);

			if (ClosestScarDist < ClosestImpactDist)
			{
				ClosestImpactDist = ClosestScarDist;
				CueRepresentativePoint = AvgPoint;
			}
		}
	}

	// 5. 触发刀光弧线、切口裂痕与地表斩痕 GameplayCue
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

		if ((SubmittedTargetCount > 0 || WorldDestructionCount > 0) && CutCrackCueTag.IsValid())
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
		const FVector AnchorPoint = (SubmittedTargetCount > 0 || WorldDestructionCount > 0 || !SurfaceScarSamples.IsEmpty())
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
		"UGameplayAbility_SukunaSlash executed. Avatar=%ls Charge=%.2f Width=%.0f Depth=%.0f SliceTargets=%d WorldTargets=%d Scars=%d PawnHits=%d",
		*AvatarPawn->GetName(), ChargeAlpha, CutWidth, CutDepth, SubmittedTargetCount, WorldDestructionCount, SurfaceScarSamples.Num(), PawnHits.Num());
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
