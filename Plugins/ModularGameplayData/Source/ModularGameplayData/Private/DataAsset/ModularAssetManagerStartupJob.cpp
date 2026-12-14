// Copyright Chronicler.


#include "DataAsset/ModularAssetManagerStartupJob.h"

#include "ModularGameplayDataLogs.h"

TSharedPtr<FStreamableHandle> FModularAssetManagerStartupJob::DoJob() const
{
	const double JobStartTime = FPlatformTime::Seconds();

	TSharedPtr<FStreamableHandle> Handle;
	UE_LOGF(LogModularGameplayData, Display, "Startup job \"%ls\" starting", *JobName);
	JobFunc(*this, Handle);

	if (Handle.IsValid())
	{
		Handle->BindUpdateDelegate(FStreamableUpdateDelegate::CreateRaw(this, &FModularAssetManagerStartupJob::UpdateSubstepProgressFromStreamable));
		Handle->WaitUntilComplete(0.0f, false);
		Handle->BindUpdateDelegate(FStreamableUpdateDelegate());
	}

	UE_LOGF(LogModularGameplayData, Display, "Startup job \"%ls\" took %.2f seconds to complete", *JobName, FPlatformTime::Seconds() - JobStartTime);

	return Handle;
}
