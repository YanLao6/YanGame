#include "ChaosPipeline/ChaosFractureMeshValidator.h"

#include "ChaosPipeline/StaticMeshManifoldAnalyzer.h"
#include "Engine/StaticMesh.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Misc/DataValidation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFractureMeshValidator)

UChaosFractureMeshValidator::UChaosFractureMeshValidator()
{
	bIsEnabled = true;
}

bool UChaosFractureMeshValidator::CanValidateAsset_Implementation(
	const FAssetData& InAssetData,
	UObject* InObject,
	FDataValidationContext& InContext) const
{
	if (InObject == nullptr)
	{
		return false;
	}

	if (InObject->IsA<UGeometryCollection>())
	{
		return true;
	}

	if (InObject->IsA<UStaticMesh>())
	{
		const FString PackagePath = InAssetData.PackagePath.ToString();
		return PackagePath.StartsWith(TEXT("/ShinjukuShowdown/Environment"));
	}

	return false;
}

EDataValidationResult UChaosFractureMeshValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& InAssetData,
	UObject* InAsset,
	FDataValidationContext& Context)
{
	if (const UGeometryCollection* GeometryCollection = Cast<UGeometryCollection>(InAsset))
	{
		bool bHasError = false;

		if (!GeometryCollection->bStripOnCook)
		{
			AssetFails(InAsset, FText::FromString(
				TEXT("GeometryCollection 未开启 Strip Source Data On Cook（bStripOnCook=false），打包后将驻留冗余源几何内存。")));
			bHasError = true;
		}

		if (GeometryCollection->bStripRenderDataOnCook)
		{
			AssetFails(InAsset, FText::FromString(
				TEXT("GeometryCollection 错误勾选了 Strip Render Data On Cook（bStripRenderDataOnCook=true），打包后将丢失破碎渲染数据。")));
			bHasError = true;
		}

		if (GeometryCollection->bRemoveOnMaxSleep && GeometryCollection->bAutomaticCrumblePartialClusters)
		{
			AssetFails(InAsset, FText::FromString(
				TEXT("GeometryCollection 同时开启了 bRemoveOnMaxSleep 与 bAutomaticCrumblePartialClusters，脱离的动态集群将在下一帧立即崩碎。")));
			bHasError = true;
		}

		// 审计关联源静态网格的流形合规性，以 Warning 提示美术/策划修复非流形源模型
		for (const TObjectPtr<UStaticMesh>& ProxyMesh : GeometryCollection->RootProxyData.ProxyMeshes)
		{
			if (!IsValid(ProxyMesh))
			{
				continue;
			}

			const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeStaticMesh(ProxyMesh.Get(), 0);
			if (!Report.bIsFractureReady)
			{
				AssetWarning(InAsset, FText::FromString(FString::Printf(
					TEXT("关联源静态网格 %s 存在非流形拓扑风险：%s"),
					*ProxyMesh->GetName(),
					*Report.Summary)));
			}
		}

		if (!bHasError)
		{
			AssetPasses(InAsset);
			return EDataValidationResult::Valid;
		}
		return EDataValidationResult::Invalid;
	}

	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(InAsset))
	{
		const FStaticMeshManifoldAuditReport Report = FStaticMeshManifoldAnalyzer::AnalyzeStaticMesh(StaticMesh, 0);
		if (!Report.bIsFractureReady)
		{
			AssetWarning(InAsset, FText::FromString(FString::Printf(
				TEXT("静态模型 %s 若用于 Chaos 切割需先修复非流形拓扑：%s"),
				*StaticMesh->GetName(),
				*Report.Summary)));
		}
		AssetPasses(InAsset);
		return EDataValidationResult::Valid;
	}

	return EDataValidationResult::NotValidated;
}
