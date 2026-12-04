#include "Camera/CameraCueLibrary.h"

#include "Camera/CameraCatalogDataAsset.h"
#include "Camera/CameraStateComponent.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/GameplayCameraTypes.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CameraCueLibrary)

namespace
{
	APawn* ResolveTargetPawn(AActor* TargetActor)
	{
		if (!IsValid(TargetActor))
		{
			return nullptr;
		}

		if (APawn* DirectPawn = Cast<APawn>(TargetActor))
		{
			return DirectPawn;
		}

		if (APawn* InstigatorPawn = TargetActor->GetInstigator())
		{
			return InstigatorPawn;
		}

		return Cast<APawn>(TargetActor->GetOwner());
	}

	FGameplayTag FindFirstCameraShakeTag(const FGameplayTagContainer& Tags)
	{
		static const FGameplayTag ShakeRootTag = FGameplayTag::RequestGameplayTag(TEXT("Camera.Shake"), false);
		if (!ShakeRootTag.IsValid())
		{
			return FGameplayTag();
		}

		for (const FGameplayTag& Tag : Tags)
		{
			if (Tag.MatchesTag(ShakeRootTag))
			{
				return Tag;
			}
		}

		return FGameplayTag();
	}
}

bool UCameraCueLibrary::PlayCameraImpulseForViewedTarget(
	AActor* TargetActor,
	FGameplayTag ShakeTag,
	float Scale,
	FGameplayTag OptionalTransientModifierTag,
	float Duration,
	ECameraShakePlaySpace PlaySpace)
{
	APawn* TargetPawn = ResolveTargetPawn(TargetActor);
	if (!IsValid(TargetPawn))
	{
		return false;
	}

	if (!AGameplayCameraManager::IsPawnLocallyViewedByAnyPlayer(TargetPawn))
	{
		return false;
	}

	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(TargetPawn);
	if (!CameraState)
	{
		return false;
	}

	bool bTriggered = false;

	if (ShakeTag.IsValid() && Scale > 0.0f)
	{
		const FCameraShakeInstanceID ShakeID = CameraState->PlayCameraShakeByTag(ShakeTag, Scale, PlaySpace);
		bTriggered |= ShakeID.IsValid();
	}

	if (OptionalTransientModifierTag.IsValid())
	{
		const UCameraCatalogDataAsset* Catalog = CameraState->GetCameraCatalog();
		const float EffectiveDuration = Duration > 0.0f ? Duration : 0.15f;
		UWorld* World = TargetPawn->GetWorld();

		if (Catalog && Catalog->FindParameterSetterPreset(OptionalTransientModifierTag) != nullptr)
		{
			const FCameraShotHandle ParamHandle = CameraState->PushParameterOverridePreset(OptionalTransientModifierTag);
			if (ParamHandle.IsValid())
			{
				bTriggered = true;
				if (World)
				{
					TWeakObjectPtr<UCameraStateComponent> WeakState(CameraState);
					FTimerHandle TimerHandle;
					World->GetTimerManager().SetTimer(
						TimerHandle,
						FTimerDelegate::CreateLambda([WeakState, ParamHandle]()
						{
							if (UCameraStateComponent* StrongState = WeakState.Get())
							{
								StrongState->PopParameterOverride(ParamHandle, /*bImmediately=*/false);
							}
						}),
						EffectiveDuration,
						/*bInLoop=*/false);
				}
			}
		}
		else if (Catalog)
		{
			FCameraShotConfig DummyConfig;
			if (Catalog->FindShotConfig(OptionalTransientModifierTag, DummyConfig))
			{
				FCameraShotRequest Request;
				Request.ShotTag = OptionalTransientModifierTag;
				Request.LayerOverride = ECameraShotLayer::Global;
				Request.bOverrideLayer = true;
				Request.bLocalOnly = true;
				Request.SourceObject = TargetPawn;

				const FCameraShotHandle ShotHandle = CameraState->PushCameraShot(Request);
				if (ShotHandle.IsValid())
				{
					bTriggered = true;
					if (World)
					{
						TWeakObjectPtr<UCameraStateComponent> WeakState(CameraState);
						FTimerHandle TimerHandle;
						World->GetTimerManager().SetTimer(
							TimerHandle,
							FTimerDelegate::CreateLambda([WeakState, ShotHandle]()
							{
								if (UCameraStateComponent* StrongState = WeakState.Get())
								{
									StrongState->PopCameraShot(ShotHandle);
								}
							}),
							EffectiveDuration,
							/*bInLoop=*/false);
					}
				}
			}
		}
	}

	return bTriggered;
}

bool UGameplayCueNotify_CameraImpulse::OnExecute_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) const
{
	FGameplayTag ResolvedShakeTag = DefaultShakeTag;
	if (!ResolvedShakeTag.IsValid())
	{
		ResolvedShakeTag = FindFirstCameraShakeTag(Parameters.AggregatedSourceTags);
	}

	float EffectiveScale = DefaultScale;
	if (bUseCueMagnitudeAsScale && Parameters.RawMagnitude > 0.0f)
	{
		EffectiveScale *= Parameters.RawMagnitude;
	}

	return UCameraCueLibrary::PlayCameraImpulseForViewedTarget(
		MyTarget,
		ResolvedShakeTag,
		EffectiveScale,
		OptionalTransientModifierTag,
		TransientDuration,
		DefaultPlaySpace);
}
