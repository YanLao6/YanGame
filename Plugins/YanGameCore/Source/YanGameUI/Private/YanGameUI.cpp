#include "YanGameUI.h"

#include "Engine/GameInstance.h"
#include "YanLoadingScreenSubsystem.h"
#include "YanSessionManager.h"

namespace
{
	FDelegateHandle ExperienceLoadingScreenRequestHandle;

	void HandleExperienceLoadingScreenRequested(UGameInstance* GameInstance, TSoftClassPtr<UUserWidget> LoadingScreenWidget)
	{
		if (GameInstance)
		{
			if (UYanLoadingScreenSubsystem* LoadingScreenSubsystem = GameInstance->GetSubsystem<UYanLoadingScreenSubsystem>())
			{
				LoadingScreenSubsystem->PrepareLoadingScreenForExperience(LoadingScreenWidget);
			}
		}
	}
}

#define LOCTEXT_NAMESPACE "FYanGameUIModule"

void FYanGameUIModule::StartupModule()
{
	ExperienceLoadingScreenRequestHandle = UYanSessionManager::GetExperienceLoadingScreenRequestedDelegate()
		.AddStatic(&HandleExperienceLoadingScreenRequested);
}

void FYanGameUIModule::ShutdownModule()
{
	if (ExperienceLoadingScreenRequestHandle.IsValid())
	{
		UYanSessionManager::GetExperienceLoadingScreenRequestedDelegate().Remove(ExperienceLoadingScreenRequestHandle);
		ExperienceLoadingScreenRequestHandle.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
    
IMPLEMENT_MODULE(FYanGameUIModule, YanGameUI)