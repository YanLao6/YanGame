#include "GameplayCue/YanMoverLaunchHitCue.h"

#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanMoverLaunchHitCue)

bool UYanMoverLaunchHitCue::OnExecute_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) const
{
	if (!MyTarget)
	{
		return false;
	}

	// 命中位置优先取 cue 参数，缺省时退回目标位置
	const FVector Location = Parameters.Location.IsNearlyZero() ? MyTarget->GetActorLocation() : FVector(Parameters.Location);

	if (HitSound)
	{
		UGameplayStatics::PlaySoundAtLocation(MyTarget, HitSound, Location);
	}

	if (HitEffect)
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(MyTarget->GetWorld(), HitEffect, Location, MyTarget->GetActorRotation());
	}

	return true;
}
