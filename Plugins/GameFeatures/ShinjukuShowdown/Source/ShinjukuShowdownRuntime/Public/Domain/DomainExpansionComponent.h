#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Domain/DomainExpansionTypes.h"
#include "DomainExpansionComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** GameState 上的服务器裁决、领域流送会话、必中结算与押合生命周期协调器。 */
UCLASS(MinimalAPI, Blueprintable, meta = (BlueprintSpawnableComponent))
class UDomainExpansionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UDomainExpansionComponent();

	/** 查找当前世界的领域协调组件。 */
	UFUNCTION(BlueprintPure)
	static UE_API UDomainExpansionComponent* Find(AActor* Context);

	/** 登记前摇；匹配成功时立即锁定双方并触发 GameState 的对抗能力。 */
	UFUNCTION(BlueprintCallable)
	UE_API bool RegisterPreparation(APawn* Pawn, FGameplayTag HeroTag, TSubclassOf<UGameplayAbility> ExpansionAbility);

	/** 为已登记前摇启动分阶段正面特写与同步台词语音演出（支持同步至范围内对手并交接至展开特效播放瞬间）。 */
	UE_API void StartPreparationPresentation(APawn* Pawn, const FDomainPreparationPresentationConfig& Presentation);

	/** 仅正常结束的前摇可以尝试独立展开。 */
	UFUNCTION(BlueprintCallable)
	UE_API void FinishPreparation(APawn* Pawn, bool bCancelled);

	/** 由已授权激活的领域 Ability 建立流送会话（单人测试展开时 Target 可为空）。 */
	UFUNCTION(BlueprintCallable)
	UE_API int32 BeginDomain(APawn* DomainOwner, APawn* Target, const FDomainExpansionSettings& Settings);

	/** 请求返回；实际落地确认后才释放实例。 */
	UFUNCTION(BlueprintCallable)
	UE_API void EndDomain(int32 SessionId);

	/** 供目标选择和效果应用判断领域边界。 */
	UFUNCTION(BlueprintPure)
	UE_API bool CanInteract(AActor* Source, AActor* Target) const;

	UFUNCTION(BlueprintPure)
	UE_API bool IsPreparing(APawn* Pawn) const;

	/** 查询指定会话当前所处的生命周期阶段；不存在则返回 Returning。 */
	UE_API EDomainSessionPhase GetSessionPhase(int32 SessionId) const;

	/** 查询指定会话的押合胜者；未分出胜负时返回 None。 */
	UE_API EDomainClashWinner GetSessionClashWinner(int32 SessionId) const;

	/** 返回当前仍存活的会话数量。 */
	UE_API int32 GetActiveSessionCount() const { return Sessions.Num(); }

	/** 计算施术者胶囊体顶部后方指定 World 水平距离处的粒子生成位姿（不受骨骼待机动作影响，纯水平偏移，Pitch/Roll 归零）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Domain")
	static UE_API FTransform ComputeBehindHeadHorizontalTransform(const APawn* Caster, float BehindHeadDistanceCm, float VerticalOffsetCm = 20.0f);

	/** 基于参考世界位姿计算其胶囊体顶部水平后方的粒子生成位姿（施术者失效时的回退定位）。 */
	static UE_API FTransform ComputeBehindReferenceHorizontalTransform(const FTransform& ReferenceTransform, float BehindHeadDistanceCm, float TopHeightFallbackCm = 90.0f, float VerticalOffsetCm = 20.0f);

	/** 按展开领域前双方的站位与朝向，平移映射计算进入独立领域内景后的落点与朝向（保持相对站位与水平朝向）。 */
	static UE_API void ComputeInteriorEntryTransforms(
		const FTransform& SelfPreTransform,
		const FTransform& TargetPreTransform,
		bool              bHasTarget,
		const FVector&    InteriorAnchor,
		float             MaxHorizontalRadiusCm,
		FVector&          OutMainWorldAnchor,
		FTransform&       OutSelfEntry,
		FTransform&       OutTargetEntry);

	/** 按离开领域前双方在独立内景中的当前站位与朝向，逆向平移映射计算返回主世界的目标位姿。 */
	static UE_API void ComputeMainWorldReturnTransforms(
		const FTransform& SelfInteriorTransform,
		const FTransform& TargetInteriorTransform,
		bool              bHasTarget,
		const FVector&    InteriorAnchor,
		const FVector&    MainWorldAnchor,
		float             MaxHorizontalRadiusCm,
		FTransform&       OutSelfReturn,
		FTransform&       OutTargetReturn);

	UPROPERTY(BlueprintAssignable)
	FDomainSessionFinished OnSessionFinished;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayAbility> AdversarialAbility;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "1"))
	float MatchDistance = 2000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector InstanceOrigin = FVector(0.0, 0.0, 100000.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "10000"))
	float InstanceSpacing = 50000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "1"))
	float LoadTimeout = 30.0f;

	UE_API void ClientReady(APlayerController* Player, int32 SessionId, int32 Slot, bool bSuccess, bool bReturned);

	//~Begin UActorComponent Interface
	UE_API virtual void DestroyComponent(bool bPromoteChildren = false) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	//~End UActorComponent Interface

private:
	friend class FDomainRemovalTest;
	friend class FDomainOpenRadiusAndSliceTest;
	friend class FDomainClashAndDominanceTest;
	friend class FDomainTransitionStageTimingTest;
	friend class FDomainSpatialContinuityTest;
	friend class FDomainDeferredExteriorSpawnTest;
	friend class FDomainTwoStageCloseupTest;

	UPROPERTY()
	TArray<FDomainExpansionSession> Sessions;
	UPROPERTY()
	TArray<FDomainPreparation> Preparations;

	TSet<TWeakObjectPtr<APawn>>                                    Reserved;
	TMap<TWeakObjectPtr<UAbilitySystemComponent>, FDelegateHandle> EffectGuards;
	TMap<TWeakObjectPtr<APawn>, TArray<FDomainActiveCloseupHandle>> PendingHandOffCloseups;
	bool                                                           bDestroyAfterReturn       = false;
	bool                                                           bPromoteChildrenOnDestroy = false;

private:
	int32 GetSessionId(AActor* Actor) const;
	bool  Trigger(AActor* Host, TSubclassOf<UGameplayAbility> Ability, APawn* Self, APawn* Target);
	void  StartReturn(FDomainExpansionSession& Session);
	void  InstallEffectGuards();
	void  ActivateSession(FDomainExpansionSession& Session);
	void  RemoveAttributeListeners(FDomainExpansionSession& Session);
	void  UpdateViewers(FDomainExpansionSession& Session);

	// 带有独立内景的领域延迟至双方进入内景后再在主世界生成外部结界（黑球/神龛）
	static bool ShouldDeferExteriorSpawn(const FDomainExpansionSettings& Settings);

	// 按主世界记录位姿流送外部结界槽位（Slot 0 / 可选 Slot 1），返回是否加载成功
	bool SpawnExteriorInstances(FDomainExpansionSession& Session, bool bSyncViewers);

	// 同步并驱动指定外部槽位（服务端与全部客户端观战者/参与者）的表现阶段与裂纹强度
	void NotifyExteriorSlotPhase(FDomainExpansionSession& Session, int32 Slot, EDomainExteriorPhase Phase, float CrackAlpha, bool bForceSync = false);

	// 坍塌并立即关闭指定外部槽位碰撞；bAllSlots 为 true 时坍塌会话全部外部槽位
	void CollapseExteriorSlots(FDomainExpansionSession& Session, int32 SpecificSlot = INDEX_NONE);

	// 施加/解除无量空处必中禁锢（Mover 移速归零 + 客户端移动与视角锁）
	void ApplySureHitImmobilize(FDomainExpansionSession& Session, APawn* TargetPawn);
	void ClearSureHitImmobilize(FDomainExpansionSession& Session);

	// 驱动开放领域按物理半径实时更新范围内敌方 GE、周期必中斩击与建筑切割
	void TickOpenDomain(FDomainExpansionSession& Session, APawn* Caster, UAbilitySystemComponent* CasterASC, const FVector& Center, const TArray<TSubclassOf<UGameplayEffect>>& ActiveTargetEffects, double Now);
	void ClearOpenDomainTargets(FDomainExpansionSession& Session);

	// 切割开放领域半径内随机选取的可斩击建筑块
	void SliceBuildingsInRadius(FDomainExpansionSession& Session, const FVector& Center);

	// 结算领域押合期间的持续外侧削弱、裂纹同步与胜负切换
	void TickAdversarialClash(FDomainExpansionSession& Session, float DeltaTime, double Now);

	// 押合中分出胜负后切换至胜者压制阶段或直接返程
	void ResolveClashOutcome(FDomainExpansionSession& Session, double Now);

	// 领域结束时应用收尾 GE 与术式熔断
	void ApplySessionEndEffectsAndBurnout(FDomainExpansionSession& Session);

	// 播放传送过渡镜头淡入淡出（仅面向拥有本地 PlayerController 的参与者）
	void PlayTransitionFadeForParticipants(const FDomainExpansionSession& Session, bool bFadeToColor);

	// 统一触发领域开场或结束阶段的黑影滤镜与脑后水平粒子演出（参与者含滤镜，观战者同步粒子）
	bool TriggerTransitionStage(FDomainExpansionSession& Session, EDomainTransitionStage Stage, double Now);

	// 角色已离开独立领域关卡回到主世界后触发结束阶段黑影滤镜与脑后粒子演出
	bool TryTriggerPostReturnClosePresentation(FDomainExpansionSession& Session, double Now);

	// 根据是否存在待落地触发结束演出或需逐帧计时的特写交接动态调整组件 Tick 频率
	void RefreshComponentTickInterval();

	// 推进前摇分阶段正面特写并在到达下一段时刻时无闪烁硬切
	void TickPreparationPresentation(FDomainPreparation& Preparation, double Now);

	// 将指定前摇阶段特写压入所有受影响角色后再回收旧阶段句柄，实现零闪烁硬切
	void ApplyPreparationCloseupStage(FDomainPreparation& Preparation, int32 StageIndex);

	// 释放单条前摇的活跃特写句柄并可选停止所有受影响客户端的前摇台词语音
	void ReleasePreparationPresentation(FDomainPreparation& Preparation, bool bStopVoice);

	// 回收一组领域特写句柄
	void ReleaseCloseupHandles(TArray<FDomainActiveCloseupHandle>& Handles);

	// 将前摇交接来的特写句柄挂接到新会话，在展开粒子触发瞬间精确释放
	void AttachHandOffCloseupToSession(FDomainExpansionSession& Session, double Now, bool bPlayedOpenStage);

	// 释放会话上保持至展开粒子触发瞬间的特写句柄
	void ReleaseSessionOpenCloseup(FDomainExpansionSession& Session);

	// 清理尚未被会话接管的待交接特写句柄（防止触发失败或异常销毁时残留）
	void ClearAllPendingHandOffCloseups();

	// 返回指定阶段对应的过渡演出配置
	static const FDomainTransitionStageConfig& GetTransitionStageConfig(const FDomainExpansionSettings& Settings, EDomainTransitionStage Stage);

	// 从独立内景关卡的 ADomainEntryPoint 提取内景中心锚点与安全落点高度
	static bool FindInteriorAnchor(ULevelStreamingDynamic* InteriorLevel, FVector& OutInteriorAnchor);

	// 将内景逆映射得到的主世界目标位姿做防穿墙扫掠、贴地修正与防重叠校验，异常时回退至安全原位并保留朝向
	FTransform ResolveSafeMainWorldReturnTransform(
		APawn*                       Pawn,
		const FTransform&            DesiredTransform,
		const FTransform&            SafeFallbackTransform,
		const TArray<const AActor*>& IgnoredActors) const;

	// 在即将退出独立领域内景时，基于当前内景站位与朝向刷新主世界安全返程位姿
	void UpdateDynamicReturnTransformsFromInterior(FDomainExpansionSession& Session);
};

#undef UE_API
