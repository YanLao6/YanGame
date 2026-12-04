#pragma once

#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"

#include "ThrowTargetingFilter.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 保留符合距离、朝向和 CAS 可用性要求的玩家。请求的 SourceObject 必须为投技 CAS 资产。 */
UCLASS(MinimalAPI, meta = (DisplayName = "Throw Target Filter"))
class UThrowTargetingFilter : public UTargetingFilterTask_BasicFilterTemplate
{
	GENERATED_BODY()

protected:
	//~Begin UTargetingFilterTask_BasicFilterTemplate Interface
	virtual bool ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const override;
	//~End UTargetingFilterTask_BasicFilterTemplate Interface

private:
	/** 常规距离上限（厘米）；Selection 的广相范围应覆盖所有距离上限。 */
	UPROPERTY(EditAnywhere, Category = "Throw", meta = (ClampMin = "0", Units = "cm"))
	float RangeCm = 100.f;

	/** 权威端为远端控制的施术者使用的距离上限（厘米）。 */
	UPROPERTY(EditAnywhere, Category = "Throw", meta = (ClampMin = "0", Units = "cm"))
	float RemoteAuthorityRangeCm = 250.f;

	/** 目标水平方向与施术者朝向的点积必须大于此阈值。 */
	UPROPERTY(EditAnywhere, Category = "Throw", meta = (ClampMin = "-1", ClampMax = "1"))
	float MinForwardDot = 0.f;

	/** 权威端为远端控制的施术者使用的朝向阈值。 */
	UPROPERTY(EditAnywhere, Category = "Throw", meta = (ClampMin = "-1", ClampMax = "1"))
	float RemoteAuthorityMinForwardDot = -0.15f;
};

#undef UE_API
