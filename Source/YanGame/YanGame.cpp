// Copyright Epic Games, Inc. All Rights Reserved.

#include "YanGame.h"
#include "Modules/ModuleManager.h"

class FGameModule : public FDefaultGameModuleImpl
{
public:
	//~Begin IModuleInterface Interface
	virtual void StartupModule() override
	{
		FDefaultGameModuleImpl::StartupModule();

		// AS 在 PostDefault 绑定原生类型；这里只加载代码，玩法启停仍由 GameFeature 管理。
		FModuleManager::Get().LoadModuleChecked<IModuleInterface>(TEXT("ShinjukuShowdownRuntime"));
	}
	//~End IModuleInterface Interface
};

IMPLEMENT_PRIMARY_GAME_MODULE(FGameModule, YanGame, "YanGame");
