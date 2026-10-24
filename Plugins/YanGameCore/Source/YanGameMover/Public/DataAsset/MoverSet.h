#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MovementModifier.h"
#include "StructUtils/InstancedStruct.h"
#include "MoverSet.generated.h"

class UChaosMovementMode;
class UChaosMovementModeTransition;

/** 给合并配置中的指定 Mode 追加转换，也可引用组件已有的 Mode。 */
USTRUCT(BlueprintType)
struct FMoverSetModeTransitions
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover")
	FName ModeName;

	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Yan|Mover")
	TArray<TObjectPtr<UChaosMovementModeTransition>> Transitions;
};

/** 按类型创建设置模板，支持未标记 EditInlineNew 的引擎 SharedSettings 类。 */
USTRUCT(BlueprintType)
struct FMoverSetSharedSettings
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover", meta = (MustImplement = "/Script/Mover.MovementSettingsInterface", AllowAbstract = "false"))
	TSubclassOf<UObject> SettingsClass;

	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Yan|Mover", meta = (ShowOnlyInnerProperties))
	TObjectPtr<UObject> Settings;
};

/** 
 * 可复用的移动配置模板；运行时安装必须复制对象，不能修改资产。
 * TODO: InitialModifiers SharedSettings 未验证
 */
UCLASS(BlueprintType, Const)
class YANGAMEMOVER_API UMoverSet : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Yan|Mover")
	TMap<FName, TObjectPtr<UChaosMovementMode>> MovementModes;

	/** 按 FName 匹配目标并追加；目标不存在时跳过，保留 Mode 原有转换。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover", meta = (TitleProperty = "ModeName"))
	TArray<FMoverSetModeTransitions> ModeTransitions;

	/** 加入出生状态的 Modifier 队列，由模拟激活并参与回滚。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover", meta = (BaseStruct = "/Script/Mover.MovementModifierBase", ExcludeBaseStruct))
	TArray<FInstancedStruct> InitialModifiers;

	/** 按数组顺序求值；仅用于跨模式的转换。 */
	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Yan|Mover")
	TArray<TObjectPtr<UChaosMovementModeTransition>> GlobalTransitions;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover")
	TArray<FMoverSetSharedSettings> SharedSettings;

	/** 校验单个集合的模板；跨集合冲突由配置 Fragment 校验。 */
	bool ValidateConfiguration(TArray<FText>& Errors) const;

	//~Begin UObject Interface
#if WITH_EDITOR
	virtual void                  PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
	//~End UObject Interface
};
