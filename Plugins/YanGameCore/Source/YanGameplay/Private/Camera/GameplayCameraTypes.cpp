#include "Camera/GameplayCameraTypes.h"

#include "Camera/CameraStateComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayCameraTypes)

DEFINE_LOG_CATEGORY(LogYanCamera);

void FCameraShotArray::PreReplicatedRemove(const TArrayView<int32> RemovedIndices, int32 FinalSize)
{
	if (OwnerComponent)
	{
		OwnerComponent->HandleReplicatedShotsChanged();
	}
}

void FCameraShotArray::PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize)
{
	if (OwnerComponent)
	{
		OwnerComponent->HandleReplicatedShotsChanged();
	}
}

void FCameraShotArray::PostReplicatedChange(const TArrayView<int32> ChangedIndices, int32 FinalSize)
{
	if (OwnerComponent)
	{
		OwnerComponent->HandleReplicatedShotsChanged();
	}
}
