#include "ShinjukuShowdownEditorModule.h"

#include "ChaosPipeline/MultiMaterialFractureDataflowNodes.h"
#include "Modules/ModuleManager.h"

void FShinjukuShowdownEditorModule::StartupModule()
{
	UE::ShinjukuShowdown::Dataflow::RegisterMultiMaterialFractureNodes();
}

void FShinjukuShowdownEditorModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FShinjukuShowdownEditorModule, ShinjukuShowdownEditor)
