#pragma once

#include "DataAsset/PawnDataFragment.h"
#include "PawnDataFragment_MoverSets.generated.h"

class UMoverSet;

/** 由 Mover 在模拟初始化前查询；不依赖 Controller 或 GameplayReady。 */
UCLASS(Const, DisplayName = "Mover Sets")
class YANGAMEMOVER_API UPawnDataFragment_MoverSets : public UPawnDataFragment
{
	GENERATED_BODY()

public:
	/** 扩展组件默认配置；同名模式覆盖，全局转换按集合顺序追加。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover")
	TArray<TObjectPtr<UMoverSet>> MoverSets;

	/** 检查全部集合及其名称、设置和 Modifier 冲突。 */
	bool ValidateConfiguration(TArray<FText>& Errors) const;

	//~Begin UPawnDataFragment Interface
	virtual bool RequiresAuthority() const override { return false; }
	virtual bool AllowsMultipleInstances() const override { return false; }
#if WITH_EDITOR
	virtual EDataValidationResult IsFragmentValid(FDataValidationContext& Context) const override;
#endif
	//~End UPawnDataFragment Interface
};
