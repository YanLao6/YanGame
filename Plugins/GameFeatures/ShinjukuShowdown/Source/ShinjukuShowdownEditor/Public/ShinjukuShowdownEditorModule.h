#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * ShinjukuShowdown 编辑器扩展模块。
 *
 * 承载 Chaos 破坏资产流形合规性检查、DataValidation 资产校验器，
 * 以及基于额外 UV 通道驱动的混合多材质切割 Dataflow 节点注册。
 */
class FShinjukuShowdownEditorModule : public IModuleInterface
{
public:
	//~Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~End IModuleInterface
};
