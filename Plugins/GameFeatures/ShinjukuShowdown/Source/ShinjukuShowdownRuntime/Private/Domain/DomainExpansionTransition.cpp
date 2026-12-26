#include "Domain/DomainExpansionComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AttributeSets/YanHealthSet.h"
#include "Camera/CameraStateComponent.h"
#include "Components/CapsuleComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "Domain/DomainExpansionClientComponent.h"
#include "Domain/DomainExpansionInternal.h"
#include "Domain/DomainExteriorActor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "ModularTeamSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogDomainTransition, Log, All);

FTransform UDomainExpansionComponent::ComputeBehindHeadHorizontalTransform(
	const APawn* Caster,
	float        BehindHeadDistanceCm,
	float        VerticalOffsetCm)
{
	if (!IsValid(Caster))
	{
		return FTransform::Identity;
	}

	// 以胶囊体顶部作为基准点，避开骨骼待机/结印动画带来的偏移与晃动；无胶囊体时回退至碰撞半高或眼高
	const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Caster->GetRootComponent());
	if (!Capsule)
	{
		Capsule = Caster->FindComponentByClass<UCapsuleComponent>();
	}

	FVector AnchorOrigin = FVector::ZeroVector;
	if (Capsule)
	{
		AnchorOrigin = Capsule->GetComponentLocation() + FVector(0.0, 0.0, Capsule->GetScaledCapsuleHalfHeight());
	}
	else
	{
		const float SimpleHalfHeight = Caster->GetSimpleCollisionHalfHeight();
		AnchorOrigin                 = (SimpleHalfHeight > KINDA_SMALL_NUMBER)
			                               ? (Caster->GetActorLocation() + FVector(0.0, 0.0, SimpleHalfHeight))
			                               : Caster->GetPawnViewLocation();
	}
	AnchorOrigin.Z += VerticalOffsetCm;

	// 仅取胶囊体/角色正前方的 World XY 水平投影，忽略 Pitch/Roll
	FVector HorizontalForward = Capsule ? Capsule->GetForwardVector() : Caster->GetActorForwardVector();
	HorizontalForward.Z       = 0.0;
	HorizontalForward         = HorizontalForward.GetSafeNormal();
	if (HorizontalForward.IsNearlyZero())
	{
		HorizontalForward = FVector::ForwardVector;
	}

	const FVector  SpawnLocation = AnchorOrigin - HorizontalForward * FMath::Max(BehindHeadDistanceCm, 0.0f);
	const FRotator SpawnRotation(0.0, HorizontalForward.Rotation().Yaw, 0.0);
	return FTransform(SpawnRotation, SpawnLocation);
}

FTransform UDomainExpansionComponent::ComputeBehindReferenceHorizontalTransform(
	const FTransform& ReferenceTransform,
	float             BehindHeadDistanceCm,
	float             TopHeightFallbackCm,
	float             VerticalOffsetCm)
{
	FVector HorizontalForward = ReferenceTransform.GetRotation().GetForwardVector();
	HorizontalForward.Z       = 0.0;
	HorizontalForward         = HorizontalForward.GetSafeNormal();
	if (HorizontalForward.IsNearlyZero())
	{
		HorizontalForward = FVector::ForwardVector;
	}

	const FVector  AnchorOrigin  = ReferenceTransform.GetLocation() + FVector(0.0, 0.0, TopHeightFallbackCm + VerticalOffsetCm);
	const FVector  SpawnLocation = AnchorOrigin - HorizontalForward * FMath::Max(BehindHeadDistanceCm, 0.0f);
	const FRotator SpawnRotation(0.0, HorizontalForward.Rotation().Yaw, 0.0);
	return FTransform(SpawnRotation, SpawnLocation);
}

void UDomainExpansionComponent::ComputeInteriorEntryTransforms(
	const FTransform& SelfPreTransform,
	const FTransform& TargetPreTransform,
	bool              bHasTarget,
	const FVector&    InteriorAnchor,
	float             MaxHorizontalRadiusCm,
	FVector&          OutMainWorldAnchor,
	FTransform&       OutSelfEntry,
	FTransform&       OutTargetEntry)
{
	constexpr double MaxInteriorVerticalOffsetCm = 1500.0;

	const FVector SelfLoc   = SelfPreTransform.GetLocation();
	const FVector TargetLoc = bHasTarget ? TargetPreTransform.GetLocation() : SelfLoc;

	if (bHasTarget)
	{
		OutMainWorldAnchor = FVector(
			(SelfLoc.X + TargetLoc.X) * 0.5,
			(SelfLoc.Y + TargetLoc.Y) * 0.5,
			FMath::Min(SelfLoc.Z, TargetLoc.Z));
	}
	else
	{
		OutMainWorldAnchor = SelfLoc;
	}

	FVector2D SelfOffsetXY(SelfLoc.X - OutMainWorldAnchor.X, SelfLoc.Y - OutMainWorldAnchor.Y);
	FVector2D TargetOffsetXY = bHasTarget
		                           ? FVector2D(TargetLoc.X - OutMainWorldAnchor.X, TargetLoc.Y - OutMainWorldAnchor.Y)
		                           : FVector2D::ZeroVector;

	const double MaxExtentXY = FMath::Max(SelfOffsetXY.Size(), TargetOffsetXY.Size());
	const double XYScale     = (MaxHorizontalRadiusCm > KINDA_SMALL_NUMBER && MaxExtentXY > MaxHorizontalRadiusCm)
		                           ? (static_cast<double>(MaxHorizontalRadiusCm) / MaxExtentXY)
		                           : 1.0;
	SelfOffsetXY   *= XYScale;
	TargetOffsetXY *= XYScale;

	const double SelfOffsetZ   = FMath::Clamp(SelfLoc.Z - OutMainWorldAnchor.Z, 0.0, MaxInteriorVerticalOffsetCm);
	const double TargetOffsetZ = bHasTarget
		                             ? FMath::Clamp(TargetLoc.Z - OutMainWorldAnchor.Z, 0.0, MaxInteriorVerticalOffsetCm)
		                             : 0.0;

	const FRotator SelfEntryRot(0.0, SelfPreTransform.Rotator().Yaw, 0.0);
	OutSelfEntry = FTransform(
		SelfEntryRot,
		FVector(InteriorAnchor.X + SelfOffsetXY.X, InteriorAnchor.Y + SelfOffsetXY.Y, InteriorAnchor.Z + SelfOffsetZ));

	if (bHasTarget)
	{
		const FRotator TargetEntryRot(0.0, TargetPreTransform.Rotator().Yaw, 0.0);
		OutTargetEntry = FTransform(
			TargetEntryRot,
			FVector(InteriorAnchor.X + TargetOffsetXY.X, InteriorAnchor.Y + TargetOffsetXY.Y, InteriorAnchor.Z + TargetOffsetZ));
	}
	else
	{
		OutTargetEntry = OutSelfEntry;
	}
}

void UDomainExpansionComponent::ComputeMainWorldReturnTransforms(
	const FTransform& SelfInteriorTransform,
	const FTransform& TargetInteriorTransform,
	bool              bHasTarget,
	const FVector&    InteriorAnchor,
	const FVector&    MainWorldAnchor,
	float             MaxHorizontalRadiusCm,
	FTransform&       OutSelfReturn,
	FTransform&       OutTargetReturn)
{
	constexpr double MaxReturnVerticalOffsetCm = 1500.0;

	const FVector SelfDelta   = SelfInteriorTransform.GetLocation() - InteriorAnchor;
	const FVector TargetDelta = bHasTarget ? (TargetInteriorTransform.GetLocation() - InteriorAnchor) : SelfDelta;

	FVector2D SelfOffsetXY(SelfDelta.X, SelfDelta.Y);
	FVector2D TargetOffsetXY(TargetDelta.X, TargetDelta.Y);

	if (MaxHorizontalRadiusCm > KINDA_SMALL_NUMBER)
	{
		const double MaxRadius = static_cast<double>(MaxHorizontalRadiusCm);
		if (bHasTarget)
		{
			// 先将双方中点收敛进安全半径，尽量保持两人之间的相对站位与间距，再对极端分离做等比缩放。
			FVector2D       MidXY         = (SelfOffsetXY + TargetOffsetXY) * 0.5;
			const FVector2D SelfFromMid   = SelfOffsetXY - MidXY;
			const FVector2D TargetFromMid = TargetOffsetXY - MidXY;
			const double    MidDist       = MidXY.Size();
			if (MidDist > MaxRadius)
			{
				MidXY *= (MaxRadius / MidDist);
			}
			SelfOffsetXY   = MidXY + SelfFromMid;
			TargetOffsetXY = MidXY + TargetFromMid;

			const double MaxPointDist = FMath::Max(SelfOffsetXY.Size(), TargetOffsetXY.Size());
			if (MaxPointDist > MaxRadius)
			{
				const double ExcessScale = MaxRadius / MaxPointDist;
				SelfOffsetXY   *= ExcessScale;
				TargetOffsetXY *= ExcessScale;
			}
		}
		else
		{
			const double SelfDist = SelfOffsetXY.Size();
			if (SelfDist > MaxRadius)
			{
				SelfOffsetXY *= (MaxRadius / SelfDist);
			}
		}
	}

	const double SelfOffsetZ   = FMath::Clamp(SelfDelta.Z, 0.0, MaxReturnVerticalOffsetCm);
	const double TargetOffsetZ = bHasTarget ? FMath::Clamp(TargetDelta.Z, 0.0, MaxReturnVerticalOffsetCm) : SelfOffsetZ;

	const FRotator SelfReturnRot(0.0, SelfInteriorTransform.Rotator().Yaw, 0.0);
	OutSelfReturn = FTransform(
		SelfReturnRot,
		FVector(MainWorldAnchor.X + SelfOffsetXY.X, MainWorldAnchor.Y + SelfOffsetXY.Y, MainWorldAnchor.Z + SelfOffsetZ));

	if (bHasTarget)
	{
		const FRotator TargetReturnRot(0.0, TargetInteriorTransform.Rotator().Yaw, 0.0);
		OutTargetReturn = FTransform(
			TargetReturnRot,
			FVector(MainWorldAnchor.X + TargetOffsetXY.X, MainWorldAnchor.Y + TargetOffsetXY.Y, MainWorldAnchor.Z + TargetOffsetZ));
	}
	else
	{
		OutTargetReturn = OutSelfReturn;
	}
}

bool UDomainExpansionComponent::FindInteriorAnchor(ULevelStreamingDynamic* InteriorLevel, FVector& OutInteriorAnchor)
{
	ULevel* Loaded = InteriorLevel ? InteriorLevel->GetLoadedLevel() : nullptr;
	if (!Loaded)
	{
		return false;
	}

	ADomainEntryPoint* Points[2] = {};
	for (AActor* Actor : Loaded->Actors)
	{
		if (ADomainEntryPoint* Point = Cast<ADomainEntryPoint>(Actor))
		{
			if (Point->ParticipantIndex >= 0 && Point->ParticipantIndex < 2)
			{
				if (Points[Point->ParticipantIndex])
				{
					return false;
				}
				Points[Point->ParticipantIndex] = Point;
			}
		}
	}

	if (!Points[0])
	{
		return false;
	}

	if (Points[1])
	{
		const FVector P0 = Points[0]->GetActorLocation();
		const FVector P1 = Points[1]->GetActorLocation();
		OutInteriorAnchor = FVector((P0.X + P1.X) * 0.5, (P0.Y + P1.Y) * 0.5, FMath::Max(P0.Z, P1.Z));
	}
	else
	{
		OutInteriorAnchor = Points[0]->GetActorLocation();
	}
	return true;
}

FTransform UDomainExpansionComponent::ResolveSafeMainWorldReturnTransform(
	APawn*                       Pawn,
	const FTransform&            DesiredTransform,
	const FTransform&            SafeFallbackTransform,
	const TArray<const AActor*>& IgnoredActors) const
{
	const FRotator PreservedRot(0.0, DesiredTransform.Rotator().Yaw, 0.0);
	UWorld*        World = GetWorld();
	if (!World || !IsValid(Pawn))
	{
		return FTransform(PreservedRot, DesiredTransform.GetLocation());
	}

	float CapsuleRadius     = 34.0f;
	float CapsuleHalfHeight = 88.0f;
	if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn->GetRootComponent()))
	{
		CapsuleRadius     = FMath::Max(Capsule->GetScaledCapsuleRadius(), 10.0f);
		CapsuleHalfHeight = FMath::Max(Capsule->GetScaledCapsuleHalfHeight(), 20.0f);
	}

	const FCollisionShape CapsuleShape = FCollisionShape::MakeCapsule(CapsuleRadius, CapsuleHalfHeight);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(DomainReturnResolve), false);
	QueryParams.AddIgnoredActor(Pawn);
	for (const AActor* Ignored : IgnoredActors)
	{
		if (IsValid(Ignored))
		{
			QueryParams.AddIgnoredActor(Ignored);
		}
	}

	// 1. 从已验证可通行的原始主世界站位向目标水平位置扫掠，避免从空旷内景退出时穿入主世界建筑或墙体内部。
	const FVector SafeOrigin   = SafeFallbackTransform.GetLocation();
	const FVector DesiredLoc   = DesiredTransform.GetLocation();
	FVector       CandidateLoc = DesiredLoc;

	const FVector SweepStart(SafeOrigin.X, SafeOrigin.Y, SafeOrigin.Z + 10.0);
	const FVector SweepEnd(DesiredLoc.X, DesiredLoc.Y, SafeOrigin.Z + 10.0);
	if (FVector::DistSquared2D(SweepStart, SweepEnd) > FMath::Square(5.0))
	{
		FHitResult WallHit;
		if (World->SweepSingleByChannel(WallHit, SweepStart, SweepEnd, FQuat::Identity, ECC_Pawn, CapsuleShape, QueryParams))
		{
			const FVector MoveDir2D = (SweepEnd - SweepStart).GetSafeNormal2D();
			const FVector StoppedXY = WallHit.bStartPenetrating
				                          ? SweepStart
				                          : (WallHit.Location - MoveDir2D * 8.0);
			CandidateLoc.X = StoppedXY.X;
			CandidateLoc.Y = StoppedXY.Y;
		}
	}

	// 2. 对目标水平位置执行贴地探测，适配斜坡与台阶；若在空物理测试场景无地面则保留映射高度。
	constexpr double GroundTraceUpCm   = 250.0;
	constexpr double GroundTraceDownCm = 800.0;
	const FVector    TraceStart(CandidateLoc.X, CandidateLoc.Y, FMath::Max(SafeOrigin.Z, CandidateLoc.Z) + GroundTraceUpCm);
	const FVector    TraceEnd(CandidateLoc.X, CandidateLoc.Y, FMath::Min(SafeOrigin.Z, CandidateLoc.Z) - GroundTraceDownCm);
	FHitResult       GroundHit;
	if (World->SweepSingleByChannel(GroundHit, TraceStart, TraceEnd, FQuat::Identity, ECC_Pawn, CapsuleShape, QueryParams)
	    && !GroundHit.bStartPenetrating && GroundHit.ImpactNormal.Z > 0.5f)
	{
		const double AirborneExtraZ = FMath::Max(0.0, DesiredLoc.Z - SafeOrigin.Z);
		const double GroundedZ      = GroundHit.Location.Z + 2.0;
		CandidateLoc.Z              = (AirborneExtraZ > 50.0) ? (GroundedZ + AirborneExtraZ) : GroundedZ;
	}

	// 3. 最终以 FindTeleportSpot 消除局部擦碰；若仍无法落脚则回退至展开前安全位置并保留当前退出朝向。
	FVector ValidatedLoc = CandidateLoc;
	if (World->FindTeleportSpot(Pawn, ValidatedLoc, PreservedRot))
	{
		return FTransform(PreservedRot, ValidatedLoc);
	}

	FVector FallbackLoc = SafeOrigin;
	World->FindTeleportSpot(Pawn, FallbackLoc, PreservedRot);
	UE_LOGF(LogDomainTransition, Warning, "ResolveSafeMainWorldReturnTransform fell back to initial position for Pawn=%ls",
		*GetNameSafe(Pawn));
	return FTransform(PreservedRot, FallbackLoc);
}

void UDomainExpansionComponent::UpdateDynamicReturnTransformsFromInterior(FDomainExpansionSession& Session)
{
	if (!Session.bNeedsReturn || !Session.bHasSpatialAnchors)
	{
		return;
	}

	// 若尚未正式抵达内景就被打断返程，直接回到展开前主世界安全位姿，避免用主世界坐标做内景逆映射。
	if (!Session.bEntered)
	{
		Session.SelfReturn   = Session.InitialSelfMainTransform;
		Session.TargetReturn = Session.bHasInitialTarget ? Session.InitialTargetMainTransform : Session.SelfReturn;
		return;
	}

	const bool bSelfValid   = IsValid(Session.Self);
	const bool bTargetValid = Session.bHasInitialTarget && IsValid(Session.Target);
	if (!bSelfValid && !bTargetValid)
	{
		return;
	}

	const FTransform SelfInterior   = bSelfValid ? Session.Self->GetActorTransform() : FTransform(Session.InteriorAnchor);
	const FTransform TargetInterior = bTargetValid ? Session.Target->GetActorTransform() : SelfInterior;

	FTransform DesiredSelfReturn;
	FTransform DesiredTargetReturn;
	ComputeMainWorldReturnTransforms(
		SelfInterior,
		TargetInterior,
		bSelfValid && bTargetValid,
		Session.InteriorAnchor,
		Session.MainWorldAnchor,
		Session.Settings.Rules.MaxReturnHorizontalRadiusCm,
		DesiredSelfReturn,
		DesiredTargetReturn);

	// 收集双方角色与所有外部演出 Actor 供扫掠忽略，防止正在溶解的外结界干扰主世界落点判定。
	TArray<const AActor*> IgnoredActors;
	if (bSelfValid)
	{
		IgnoredActors.Add(Session.Self);
	}
	if (bTargetValid)
	{
		IgnoredActors.Add(Session.Target);
	}
	for (const FDomainStreamedInstance& Instance : Session.Instances)
	{
		if (Instance.Slot != 2 && Instance.Level)
		{
			if (const ULevel* Loaded = Instance.Level->GetLoadedLevel())
			{
				for (const AActor* Actor : Loaded->Actors)
				{
					if (Cast<ADomainExteriorActor>(Actor))
					{
						IgnoredActors.Add(Actor);
					}
				}
			}
		}
	}

	if (bSelfValid)
	{
		Session.SelfReturn = ResolveSafeMainWorldReturnTransform(
			Session.Self, DesiredSelfReturn, Session.InitialSelfMainTransform, IgnoredActors);
		if (Session.SelfReturnSource)
		{
			Session.SelfReturnSource->SetActorTransform(Session.SelfReturn);
		}
	}
	if (bTargetValid)
	{
		const FTransform TargetDesired = bSelfValid ? DesiredTargetReturn : DesiredSelfReturn;
		Session.TargetReturn           = ResolveSafeMainWorldReturnTransform(
			Session.Target, TargetDesired, Session.InitialTargetMainTransform, IgnoredActors);
		if (Session.TargetReturnSource)
		{
			Session.TargetReturnSource->SetActorTransform(Session.TargetReturn);
		}
	}
}

const FDomainTransitionStageConfig& UDomainExpansionComponent::GetTransitionStageConfig(
	const FDomainExpansionSettings& Settings,
	EDomainTransitionStage          Stage)
{
	return Stage == EDomainTransitionStage::Open ? Settings.Rules.OpenPresentation : Settings.Rules.ClosePresentation;
}

bool UDomainExpansionComponent::TriggerTransitionStage(FDomainExpansionSession& Session, EDomainTransitionStage Stage, double Now)
{
	const FDomainTransitionStageConfig& Config = GetTransitionStageConfig(Session.Settings, Stage);
	if (!Config.bEnabled)
	{
		return false;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	// 开场在进入内景前、结束在离开独立关卡回到主世界后触发，参与者和观战者共享同一主世界胶囊体顶部后方 5m 水平位姿
	const FTransform SpawnTransform = IsValid(Session.Self)
		                                  ? ComputeBehindHeadHorizontalTransform(
			                                  Session.Self, Config.BehindHeadDistanceCm, Config.VerticalOffsetCm)
		                                  : ComputeBehindReferenceHorizontalTransform(
			                                  Session.SelfReturn, Config.BehindHeadDistanceCm, 90.0f, Config.VerticalOffsetCm);

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Player = It->Get();
		if (!Player)
		{
			continue;
		}
		const bool bIsParticipant = (Session.SelfPlayer == Player || Session.TargetPlayer == Player);
		UDomainExpansionClientComponent::GetOrCreate(Player)->ClientPlayTransitionStage(
			Session.Id, Stage, Config, SpawnTransform, bIsParticipant);
	}

	const double TransitionDelay = static_cast<double>(FMath::Max(Config.ParticleDelaySeconds, 0.0f)
	                                                   + FMath::Max(Config.PostParticleTransitionDelay, 0.0f));
	if (Stage == EDomainTransitionStage::Open)
	{
		Session.bOpenPresentationTriggered = true;
		Session.OpenTransitionReadyTime    = Now + TransitionDelay;
	}
	else
	{
		Session.bClosePresentationTriggered = true;
		Session.ClosePresentationEndTime    = Now + TransitionDelay;
	}

	UE_LOGF(LogDomainTransition, Log, "Session %d triggered transition stage=%d Delay=%.2fs+%.2fs SpawnLoc=(%.1f, %.1f, %.1f)",
		Session.Id, static_cast<int32>(Stage), Config.ParticleDelaySeconds, Config.PostParticleTransitionDelay,
		SpawnTransform.GetLocation().X, SpawnTransform.GetLocation().Y, SpawnTransform.GetLocation().Z);
	return true;
}

bool UDomainExpansionComponent::TryTriggerPostReturnClosePresentation(FDomainExpansionSession& Session, double Now)
{
	if (bDestroyAfterReturn || Session.bClosePresentationTriggered
	    || !Session.Settings.Rules.ClosePresentation.bEnabled || !IsValid(Session.Self))
	{
		return false;
	}

	if (!TriggerTransitionStage(Session, EDomainTransitionStage::Close, Now))
	{
		return false;
	}

	Session.ReturnNotBefore = FMath::Max(Session.ReturnNotBefore, Session.ClosePresentationEndTime);
	RefreshComponentTickInterval();
	return true;
}

void UDomainExpansionComponent::StartPreparationPresentation(APawn* Pawn, const FDomainPreparationPresentationConfig& Presentation)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsValid(Pawn))
	{
		return;
	}

	FDomainPreparation* FoundPrep = Preparations.FindByPredicate([Pawn](const FDomainPreparation& Item) { return Item.Pawn == Pawn; });
	if (!FoundPrep)
	{
		return;
	}

	ReleasePreparationPresentation(*FoundPrep, true);
	FoundPrep->Presentation            = Presentation;
	FoundPrep->StartTime               = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	FoundPrep->ActiveCloseupStageIndex = INDEX_NONE;
	FoundPrep->Presentation.CloseupStages.StableSort([](const FDomainPreparationCloseupStage& A, const FDomainPreparationCloseupStage& B)
	{
		return A.StartTimeSeconds < B.StartTimeSeconds;
	});

	// 收集施术者本人及（可选）领域范围内敌方目标，共享同一锚定施术者的正面特写与前摇台词
	FoundPrep->CloseupParticipants.Add(Pawn);
	if (APlayerController* CasterPC = Cast<APlayerController>(Pawn->GetController()))
	{
		FoundPrep->VoiceRecipients.AddUnique(CasterPC);
	}

	UWorld* World = GetWorld();
	if (Presentation.bApplyToNearbyTargets && World)
	{
		const double          MaxDistSq = FMath::Square(static_cast<double>(MatchDistance));
		UModularTeamSubsystem* Teams    = World->GetSubsystem<UModularTeamSubsystem>();
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			APawn* Candidate = *It;
			if (!IsValid(Candidate) || Candidate == Pawn || GetSessionId(Candidate) != 0 || Reserved.Contains(Candidate))
			{
				continue;
			}
			if (FVector::DistSquared(Pawn->GetActorLocation(), Candidate->GetActorLocation()) > MaxDistSq)
			{
				continue;
			}
			UAbilitySystemComponent* CandidateASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Candidate);
			if (!CandidateASC || (CandidateASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute())
			                      && CandidateASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()) <= 0.0f))
			{
				continue;
			}
			if (Teams && !Teams->CanCauseDamage(Pawn, Candidate))
			{
				continue;
			}
			FoundPrep->CloseupParticipants.AddUnique(Candidate);
			if (APlayerController* TargetPC = Cast<APlayerController>(Candidate->GetController()))
			{
				FoundPrep->VoiceRecipients.AddUnique(TargetPC);
			}
		}
	}

	if (Presentation.VoiceSound)
	{
		for (const TWeakObjectPtr<APlayerController>& WeakPC : FoundPrep->VoiceRecipients)
		{
			if (APlayerController* RecipientPC = WeakPC.Get())
			{
				UDomainExpansionClientComponent::GetOrCreate(RecipientPC)->ClientPlayPreparationVoice(
					Presentation.VoiceSound, Presentation.VoiceVolumeMultiplier);
			}
		}
	}

	TickPreparationPresentation(*FoundPrep, FoundPrep->StartTime);
	RefreshComponentTickInterval();

	UE_LOGF(LogDomainTransition, Log, "StartPreparationPresentation: Caster=%ls Stages=%d Participants=%d Voice=%ls",
		*GetNameSafe(Pawn), FoundPrep->Presentation.CloseupStages.Num(), FoundPrep->CloseupParticipants.Num(),
		*GetNameSafe(Presentation.VoiceSound));
}

void UDomainExpansionComponent::TickPreparationPresentation(FDomainPreparation& Preparation, double Now)
{
	if (Preparation.Presentation.CloseupStages.IsEmpty())
	{
		return;
	}

	const float ElapsedSeconds = static_cast<float>(FMath::Max(0.0, Now - Preparation.StartTime));
	int32       DesiredStage   = INDEX_NONE;
	for (int32 Index = 0; Index < Preparation.Presentation.CloseupStages.Num(); ++Index)
	{
		const FDomainPreparationCloseupStage& Stage = Preparation.Presentation.CloseupStages[Index];
		if (Stage.ShotTag.IsValid() && ElapsedSeconds + KINDA_SMALL_NUMBER >= Stage.StartTimeSeconds)
		{
			DesiredStage = Index;
		}
	}

	if (DesiredStage != INDEX_NONE && DesiredStage != Preparation.ActiveCloseupStageIndex)
	{
		ApplyPreparationCloseupStage(Preparation, DesiredStage);
	}
}

void UDomainExpansionComponent::ApplyPreparationCloseupStage(FDomainPreparation& Preparation, int32 StageIndex)
{
	if (!Preparation.Presentation.CloseupStages.IsValidIndex(StageIndex) || !IsValid(Preparation.Pawn))
	{
		return;
	}

	const FDomainPreparationCloseupStage& Stage = Preparation.Presentation.CloseupStages[StageIndex];
	if (!Stage.ShotTag.IsValid())
	{
		return;
	}

	// 先推入高优先级新阶段特写，再弹出旧阶段句柄，确保阶段切换零闪烁硬切
	TArray<FDomainActiveCloseupHandle> OldHandles = MoveTemp(Preparation.ActiveCloseupHandles);
	Preparation.ActiveCloseupHandles.Reset();

	for (const TWeakObjectPtr<APawn>& WeakParticipant : Preparation.CloseupParticipants)
	{
		APawn* Participant = WeakParticipant.Get();
		if (!IsValid(Participant))
		{
			continue;
		}
		if (UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(Participant))
		{
			FCameraShotRequest Request;
			Request.ShotTag          = Stage.ShotTag;
			Request.AnchorActor      = Preparation.Pawn;
			Request.LayerOverride    = ECameraShotLayer::Main;
			Request.bOverrideLayer   = true;
			Request.PriorityOverride = Stage.PriorityOverride;
			Request.bLocalOnly       = false;
			Request.SourceObject     = this;

			const FCameraShotHandle NewHandle = CameraState->PushCameraShot(Request);
			if (NewHandle.IsValid())
			{
				FDomainActiveCloseupHandle& Record = Preparation.ActiveCloseupHandles.AddDefaulted_GetRef();
				Record.Pawn                        = Participant;
				Record.ShotHandle                  = NewHandle;
				Record.ShotTag                     = Stage.ShotTag;
			}
		}
	}

	ReleaseCloseupHandles(OldHandles);
	Preparation.ActiveCloseupStageIndex = StageIndex;

	UE_LOGF(LogDomainTransition, Log, "Preparation closeup switched: Caster=%ls Stage=%d Tag=%ls ActiveHandles=%d",
		*GetNameSafe(Preparation.Pawn), StageIndex, *Stage.ShotTag.ToString(), Preparation.ActiveCloseupHandles.Num());
}

void UDomainExpansionComponent::ReleasePreparationPresentation(FDomainPreparation& Preparation, bool bStopVoice)
{
	ReleaseCloseupHandles(Preparation.ActiveCloseupHandles);
	Preparation.ActiveCloseupStageIndex = INDEX_NONE;

	if (bStopVoice)
	{
		for (const TWeakObjectPtr<APlayerController>& WeakPC : Preparation.VoiceRecipients)
		{
			if (APlayerController* RecipientPC = WeakPC.Get())
			{
				UDomainExpansionClientComponent::GetOrCreate(RecipientPC)->ClientStopPreparationVoice();
			}
		}
	}
	Preparation.VoiceRecipients.Reset();
	Preparation.CloseupParticipants.Reset();
}

void UDomainExpansionComponent::ReleaseCloseupHandles(TArray<FDomainActiveCloseupHandle>& Handles)
{
	for (const FDomainActiveCloseupHandle& Record : Handles)
	{
		if (APawn* Participant = Record.Pawn.Get())
		{
			if (UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(Participant))
			{
				CameraState->PopCameraShot(Record.ShotHandle);
			}
		}
	}
	Handles.Reset();
}

void UDomainExpansionComponent::AttachHandOffCloseupToSession(FDomainExpansionSession& Session, double Now, bool bPlayedOpenStage)
{
	TArray<FDomainActiveCloseupHandle> HandedOff;
	if (!IsValid(Session.Self) || !PendingHandOffCloseups.RemoveAndCopyValue(Session.Self, HandedOff) || HandedOff.IsEmpty())
	{
		return;
	}

	Session.ActiveOpenCloseupHandles = MoveTemp(HandedOff);
	const float DelaySeconds         = bPlayedOpenStage
		                                   ? FMath::Max(Session.Settings.Rules.OpenPresentation.ParticleDelaySeconds, 0.0f)
		                                   : 0.0f;
	if (!bPlayedOpenStage || DelaySeconds <= KINDA_SMALL_NUMBER)
	{
		ReleaseSessionOpenCloseup(Session);
		return;
	}

	Session.OpenCloseupEndTime  = Now + static_cast<double>(DelaySeconds);
	Session.bHasOpenCloseupHold = true;
	RefreshComponentTickInterval();

	UE_LOGF(LogDomainTransition, Log, "Session %d inherited %d open closeup handle(s); will release at t+%.2fs when open VFX spawns",
		Session.Id, Session.ActiveOpenCloseupHandles.Num(), DelaySeconds);
}

void UDomainExpansionComponent::ReleaseSessionOpenCloseup(FDomainExpansionSession& Session)
{
	const int32 ReleasedCount = Session.ActiveOpenCloseupHandles.Num();
	ReleaseCloseupHandles(Session.ActiveOpenCloseupHandles);
	Session.bHasOpenCloseupHold = false;
	Session.OpenCloseupEndTime  = 0.0;
	if (ReleasedCount > 0)
	{
		UE_LOGF(LogDomainTransition, Log, "Session %d released %d open closeup handle(s) on open VFX spawn",
			Session.Id, ReleasedCount);
	}
}

void UDomainExpansionComponent::ClearAllPendingHandOffCloseups()
{
	for (auto& Pair : PendingHandOffCloseups)
	{
		ReleaseCloseupHandles(Pair.Value);
	}
	PendingHandOffCloseups.Reset();
}

void UDomainExpansionComponent::RefreshComponentTickInterval()
{
	const bool bNeedsFastPreparationTick = !bDestroyAfterReturn && Preparations.ContainsByPredicate([](const FDomainPreparation& Prep)
	{
		return Prep.Presentation.CloseupStages.Num() > 1;
	});
	const bool bNeedsFastSessionTick = !bDestroyAfterReturn && Sessions.ContainsByPredicate([](const FDomainExpansionSession& Session)
	{
		return Session.bHasOpenCloseupHold
		       || (Session.Phase == EDomainSessionPhase::Returning
		           && Session.bNeedsReturn
		           && !Session.bClosePresentationTriggered
		           && Session.Settings.Rules.ClosePresentation.bEnabled);
	});
	SetComponentTickInterval((bNeedsFastPreparationTick || bNeedsFastSessionTick) ? 0.0f : DomainExpansionInternal::IdleCoordinatorTickInterval);
}
