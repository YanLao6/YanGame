#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"

#include "ChaosFractureMeshValidator.generated.h"

#define UE_API SHINJUKUSHOWDOWNEDITOR_API

/**
 * Chaos 破碎资产与源静态模型合规性校验器（接入 UE DataValidation 子系统）。
 *
 * 负责在编辑器 Validate Assets / 保存前自动拦截两类隐患：
 * 1. UGeometryCollection 资产：校验必须开启 bStripOnCook 且关闭 bStripRenderDataOnCook，
 *    禁止同时开启 bRemoveOnMaxSleep 与 bAutomaticCrumblePartialClusters，并审计其源静态网格的流形合规性；
 * 2. Chaos 破坏源 UStaticMesh 资产：输出流形几何审计诊断，防止 T 型边/非封闭/反法线/内部多余面进入切割管线。
 */
UCLASS(MinimalAPI)
class UChaosFractureMeshValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	UE_API UChaosFractureMeshValidator();

protected:
	//~Begin UEditorValidatorBase Interface
	UE_API virtual bool CanValidateAsset_Implementation(
		const FAssetData& InAssetData,
		UObject* InObject,
		FDataValidationContext& InContext) const override;

	UE_API virtual EDataValidationResult ValidateLoadedAsset_Implementation(
		const FAssetData& InAssetData,
		UObject* InAsset,
		FDataValidationContext& Context) override;
	//~End UEditorValidatorBase Interface
};

#undef UE_API
