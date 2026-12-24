#pragma once

#include "CoreMinimal.h"
#include "PairedMovement/GameplayAbility_PairedActionBase.h"

#include "GameplayAbility_PairedMovement.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UContextualAnimSceneAsset;

/**
 * 推人、贴墙拖行与贴墙终结甩飞技能：
 * 继承 UGameplayAbility_PairedActionBase，扩展左/右墙循环 CAS、贴墙终结 CAS 与终结特写镜头切换，
 * 并由 MotionParams 驱动平地/空中/贴墙渐进加速与离墙甩飞。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_PairedMovement : public UGameplayAbility_PairedActionBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_PairedMovement(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 按当前贴墙侧方位解析应播放的 CAS 资产（左/右墙任一留空时回退另一侧，均留空时回退常规 SceneAsset）。 */
	UE_API UContextualAnimSceneAsset* ResolveSceneAssetForWallState(EPairedWallState WallState) const;

	/** 按当前贴墙侧方位与演出阶段解析应播放的 CAS 资产（终结阶段优先左/右墙终结资产）。 */
	UE_API UContextualAnimSceneAsset* ResolveSceneAssetForState(EPairedWallState WallState, EPairedMovementPhase Phase) const;

protected:
	//~Begin UGameplayAbility_PairedActionBase Interface
	virtual FName ResolveLeaderWallModeName() const override { return LeaderWallModeName; }
	UE_API virtual bool BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const override;
	UE_API virtual void BuildSceneSessionConfig(APawn& Leader, APawn& Follower, const FPairedMovementMotionParams& EffectiveParams, FPairedSceneSessionConfig& OutConfig) const override;
	UE_API virtual float ComputeWatchdogExtraSessionDuration(const FPairedMovementMotionParams& EffectiveParams) const override;
	UE_API virtual void OnPairedSessionStarted(APawn& Leader, APawn& Follower, const FPairedMovementMotionParams& EffectiveParams) override;
	UE_API virtual void OnPairedInputReleased(float TimeHeld) override;
	UE_API virtual void OnPairedLeaderMoverActiveFrame(const FMoverSyncState& SyncState, const FPairedMovementSyncState& PairedState) override;
	UE_API virtual void OnPairedSessionStopping(APawn* Leader, APawn* Follower, bool bCompletedNaturally, const TCHAR* Reason) override;
	//~End UGameplayAbility_PairedActionBase Interface

	/** 左墙贴墙推进时切换播放的 CAS 资产（墙在 A 左侧，左手推 B 摁墙）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallSceneAsset;

	/** 右墙贴墙推进时切换播放的 CAS 资产（墙在 A 右侧，右手推 B 摁墙）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> RightWallSceneAsset;

	/** 左墙贴墙结束时切换播放的单次终结 CAS 资产（左墙镜像版，留空时回退右墙终结资产）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallFinishSceneAsset;

	/** 右墙贴墙结束时切换播放的单次终结 CAS 资产（留空时回退左墙终结资产）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> RightWallFinishSceneAsset;

	/** 是否自动从终结 CAS 蒙太奇有效时长推导 WallFinishDurationSeconds（关闭时沿用 MotionParams.WallParams 中手动配置的时长）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	bool bUseWallFinishSceneDuration = true;

	/** 贴墙终结 CAS 播放期间切入的导演特写镜头标签（播完自动恢复原视角）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish", meta = (Categories = "Camera.Shot"))
	FGameplayTag WallFinishCameraShotTag;

	/** 贴墙终结特写镜头的运镜优先级覆写（<0 使用目录默认优先级）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	int32 WallFinishCameraShotPriority = 110;

	/** 贴墙终结特写镜头是否同步作用于跟随方（B）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	bool bApplyWallFinishCameraToFollower = true;

	/** 主导方（A）推到墙面贴墙推进时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderWallModeName = UChaosPairedMoveWallMode::ModeName;

	/** 主导方推进速度、0.2 控制权、最大时长、贴墙与跟随方飞出参数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Motion")
	FPairedMovementMotionParams MotionParams;

private:
	void TrySwitchActiveSceneForState(EPairedWallState NewWallState, EPairedMovementPhase NewPhase);
	void RequestWallFinishStop(const TCHAR* Reason, float FinishDurationSeconds);

	TWeakObjectPtr<UContextualAnimSceneAsset> ActiveSceneAsset;
	EPairedWallState ActiveCasWallState = EPairedWallState::None;
	EPairedMovementPhase ActiveCasPhase = EPairedMovementPhase::Active;
	bool bWallFinishPending = false;
};

#undef UE_API
