#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "SpectateStatusSource.generated.h"

#define UE_API YANGAMEUI_API

class APlayerState;

/** 供观战状态栏订阅显示的只读快照结构。 */
USTRUCT(BlueprintType)
struct UE_API FSpectateDisplayStatus
{
	GENERATED_BODY()

	/** 当前是否处于观战状态。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	bool bIsSpectating = false;

	/** 当前被观战玩家的 PlayerState；自由视角时为空。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	TObjectPtr<APlayerState> TargetPlayerState = nullptr;

	/** 被观战玩家显示名；自由视角时为空。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	FString TargetPlayerName;

	/** 当前观战模式文案（镜像 1P / 镜像 3P / 自由环绕 / 自由飞行）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	FText SpectateModeLabel;

	/** 当前视角文案（第一人称 / 第三人称 / 自由视角）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	FText PerspectiveLabel;

	/** 当前活跃主运镜提示文案；无独占运镜时为空。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|Spectate")
	FText ActiveShotLabel;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnSpectateDisplayStatusChanged, const FSpectateDisplayStatus& /*NewStatus*/);

/**
 * 观战状态数据源接口。
 *
 * 由玩法层 PlayerController 实现并向 UI 层推送观战目标、观察模式、1P/3P 与运镜变化，
 * 避免 UI 定时轮询或反射调用。
 */
UINTERFACE(MinimalAPI)
class USpectateStatusSource : public UInterface
{
	GENERATED_BODY()
};

class UE_API ISpectateStatusSource
{
	GENERATED_BODY()

public:
	/** 获取当前观战状态快照。 */
	virtual FSpectateDisplayStatus GetSpectateDisplayStatus() const = 0;

	/** 返回观战状态变化的多播委托，供观战条订阅。 */
	virtual FOnSpectateDisplayStatusChanged& GetOnSpectateDisplayStatusChanged() = 0;
};

#undef UE_API
