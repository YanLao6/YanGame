#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "MovementModifier.h"
#include "DomainExpansionTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class APlayerController;
class UAbilitySystemComponent;
class UGameplayAbility;
class UGameplayEffect;
class ULevelInstanceDefinition;
class ULevelStreamingDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundBase;
class UWorld;

/** 领域展开形态分类。 */
UENUM(BlueprintType)
enum class EDomainType : uint8
{
	/** 闭结界领域（如五条悟无量空处：主世界生成黑球，参与者传送至独立内景）。 */
	ClosedBarrier,
	/** 开放结界领域（如宿傩伏魔御厨子：主世界升起神龛，按半径实时覆盖范围内目标）。 */
	OpenBarrier,
	/** 双领域押合对抗（主世界同时呈现双方外部表现，内景必中抵消直至一方破界）。 */
	AdversarialClash
};

/** 外部结界/建筑表现 Actor 的当前动画阶段。 */
UENUM(BlueprintType)
enum class EDomainExteriorPhase : uint8
{
	Expanding,
	Active,
	Collapsing,
	Collapsed
};

/** 领域过渡演出的触发阶段：开场或结束。 */
UENUM(BlueprintType)
enum class EDomainTransitionStage : uint8
{
	Open,
	Close
};

/** 单个过渡阶段（开场 / 结束）的统一演出配置：先出现黑色阴影滤镜，延迟后在角色脑后水平方向播放粒子特效。 */
USTRUCT(BlueprintType)
struct UE_API FDomainTransitionStageConfig
{
	GENERATED_BODY()

	/** 是否启用当前阶段的黑影滤镜 + 脑后粒子过渡演出。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bEnabled = false;

	/** 黑色阴影氛围后处理材质（为空时退化为原生 Vignette 与曝光压暗滤镜）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<UMaterialInterface> ShadowFilterMaterial;

	/** 阶段粒子特效（刚开为白色放射爆发，结束为蓝白 X 形星空裂隙）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<UNiagaraSystem> ParticleSystem;

	/** 粒子特效生成时同步单次播放的音效（可留空，如开场领域展开单次音效）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<USoundBase> ParticleSound;

	/** 粒子相对施术者胶囊体顶部后方的 World 水平偏移距离（cm，默认 500cm = 5m）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = cm))
	float BehindHeadDistanceCm = 500.0f;

	/** 相对胶囊体顶部的纯 World Z 高度微调（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ForceUnits = cm))
	float VerticalOffsetCm = 20.0f;

	/** 滤镜出现后延迟多久播放粒子特效（s，默认 0.3s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = s))
	float ParticleDelaySeconds = 0.3f;

	/** 黑色阴影滤镜淡入时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.01", ForceUnits = s))
	float FilterFadeInDuration = 0.25f;

	/** 滤镜从启动至开始淡出前的保持总时长（s，应覆盖 ParticleDelaySeconds 与粒子主展示期）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.05", ForceUnits = s))
	float FilterHoldDuration = 1.15f;

	/** 黑色阴影滤镜淡出时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.01", ForceUnits = s))
	float FilterFadeOutDuration = 0.35f;

	/** 粒子生成后保持演出门控的时长（开场：等待进入内景；结束：返回主世界后等待完成收尾卸载与解锁）（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = s))
	float PostParticleTransitionDelay = 0.85f;

	/** 滤镜阴影压暗强度 [0, 1]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ShadowIntensity = 0.92f;

	/** 滤镜叠加暗角强度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float VignetteIntensity = 1.1f;

	/** 粒子特效整体缩放倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.1"))
	float ParticleScale = 1.0f;

	/** 阶段音效音量倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0"))
	float SoundVolumeMultiplier = 1.0f;
};

/** 领域展开前摇台词期间的单段导演特写配置（如第 1 段头肩正面特写、第 2 段双眼极近特写）。 */
USTRUCT(BlueprintType)
struct UE_API FDomainPreparationCloseupStage
{
	GENERATED_BODY()

	/** 本段特写运镜标签（Camera.Shot.*）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (Categories = "Camera.Shot"))
	FGameplayTag ShotTag;

	/** 相对前摇开始的切换时刻（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = s))
	float StartTimeSeconds = 0.0f;

	/** 压入 UCameraStateComponent 时的仲裁优先级（后段可配置更高值实现零闪烁硬切）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 PriorityOverride = 120;
};

/** 领域展开前摇的台词语音与分阶段正面特写配置。 */
USTRUCT(BlueprintType)
struct UE_API FDomainPreparationPresentationConfig
{
	GENERATED_BODY()

	/** 按 StartTimeSeconds 升序执行的分阶段特写列表（如 0.0s 正面头特写 -> 2.65s 双眼特写）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FDomainPreparationCloseupStage> CloseupStages;

	/** 前摇期间向施术者与受影响对手同步播放的原声台词音效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<USoundBase> VoiceSound;

	/** 台词音效音量倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0"))
	float VoiceVolumeMultiplier = 1.0f;

	/** 是否对领域范围内（MatchDistance 内）敌方目标同步切入施术者的两段正面特写与台词。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bApplyToNearbyTargets = true;

	/** 正常进入领域展开时是否将末段特写无缝交接至展开粒子特效播放瞬间再结束。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bHandOffCloseupToOpenVFX = true;

	bool HasCloseupStages() const
	{
		return CloseupStages.ContainsByPredicate([](const FDomainPreparationCloseupStage& Stage)
		{
			return Stage.ShotTag.IsValid();
		});
	}
};

/** 已压入某个角色 UCameraStateComponent 的领域特写句柄记录，供切段、交接与彻底回收使用。 */
USTRUCT()
struct UE_API FDomainActiveCloseupHandle
{
	GENERATED_BODY()

	TWeakObjectPtr<APawn> Pawn;
	FCameraShotHandle     ShotHandle;
	FGameplayTag          ShotTag;
};

/** 领域押合对抗胜负归属。 */
UENUM()
enum class EDomainClashWinner : uint8
{
	None,
	Self,
	Target
};

/** 领域玩法与演出规则配置（数据驱动，由各领域 GA 资产配置）。 */
USTRUCT(BlueprintType)
struct UE_API FDomainRuleConfig
{
	GENERATED_BODY()

	/** 当前领域类型。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EDomainType DomainType = EDomainType::ClosedBarrier;

	/** 无范围内敌方目标时是否允许单人直接展开（便于单人体验与验证）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bAllowSoloExpansion = false;

	/** 是否兼容非 PlayerController 控制的敌方 Pawn（如 AI 对手或测试假人）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bAllowNonPlayerTargets = true;

	/** 开放领域物理作用半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "100.0", ForceUnits = cm))
	float OpenDomainRadiusCm = 2500.0f;

	/** 开放领域周期必中斩击间隔（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.05", ForceUnits = s))
	float OpenDomainPulseInterval = 0.45f;

	/** 开放领域每次周期斩击施加的即时伤害 GE。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayEffect> OpenDomainPulseDamageEffect;

	/** 开放领域生效期间是否随机斩击范围内的可切割建筑（ISliceableTargetInterface）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bSliceBuildingsInOpenDomain = false;

	/** 开放领域单次脉冲最多切割的可斩击建筑数量上限。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "1", ClampMax = "8"))
	int32 MaxBuildingSlicesPerPulse = 2;

	/** 开放领域随机斩击建筑的有界刀面半宽（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "50.0", ForceUnits = cm))
	float BuildingSlashHalfWidthCm = 450.0f;

	/** 开放领域随机斩击建筑的有界刀面穿透深度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "100.0", ForceUnits = cm))
	float BuildingSlashDepthCm = 900.0f;

	/** 闭结界必中压制期间是否对敌方施加移速归零与输入禁锢（无量空处信息过载）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bImmobilizeTargetOnSureHit = false;

	/** 施术者承受生命伤害时按比例折损自身 Domain 维持值的系数（0 表示不因受击掉 Domain）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0"))
	float DamageToDomainDrainRatio = 0.8f;

	/** 领域押合期间宿傩开放领域从外侧斩击五条悟黑球造成的每秒额外 Domain 损耗。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0"))
	float ClashExternalBarrierDrainPerSecond = 5.0f;

	/** 押合分出胜负后，胜者单方必中压制阶段的持续时长（s）；为 0 时破界立即结束并返回。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = s))
	float WinnerDominanceDuration = 5.0f;

	/** 押合中五条悟（Self）获胜进入压制阶段时施加给宿傩的目标 GE。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> GojoWinnerTargetEffects;

	/** 押合中宿傩（Target）获胜返回主世界进入压制阶段时施加给范围内敌方的目标 GE。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> SukunaWinnerTargetEffects;

	/** 领域结束后通过 UYanTechniqueComponent 熔断的术式标签集合。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FGameplayTagContainer BurnoutTagsOnEnd;

	/** 传送进出闭结界内景时的相机淡入淡出时长（s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ForceUnits = s))
	float TransitionFadeDuration = 0.35f;

	/** 传送进出闭结界内景时的过渡遮罩颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FLinearColor TransitionFadeColor = FLinearColor::Black;

	/** 进入独立内景时允许的最大水平映射半径（cm），防止极端间距越过内景空气墙。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "500.0", ForceUnits = cm))
	float MaxInteriorEntryRadiusCm = 6000.0f;

	/** 结束返回主世界时允许相对主世界锚点的最大水平偏移半径（cm），确保落点处于已流送安全区。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "500.0", ForceUnits = cm))
	float MaxReturnHorizontalRadiusCm = 2500.0f;

	/** 领域刚开时的黑影滤镜与脑后粒子演出配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FDomainTransitionStageConfig OpenPresentation;

	/** 领域结束时的黑影滤镜与脑后粒子演出配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FDomainTransitionStageConfig ClosePresentation;
};

USTRUCT(BlueprintType)
struct UE_API FDomainExpansionSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<ULevelInstanceDefinition> LevelDefinition;
	/** 对抗时引用另一位展开者的配置，Self 固定为 Gojo。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<ULevelInstanceDefinition> TargetLevelDefinition;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FGameplayAttribute DomainAttribute;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayEffect> InitializeDomainEffect;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> SelfGameplayEffect;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> TargetGameplayEffect;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> EndSelfGameplayEffect;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<TSubclassOf<UGameplayEffect>> EndTargetGameplayEffect;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FDomainRuleConfig Rules;
};

UENUM()
enum class EDomainSessionPhase : uint8 { Loading, Entering, Active, Dominance, Returning };

/** 开放领域范围内当前被施加持续状态的目标记录。 */
USTRUCT()
struct UE_API FDomainOpenTargetRecord
{
	GENERATED_BODY()

	TWeakObjectPtr<APawn>                   Pawn;
	TWeakObjectPtr<UAbilitySystemComponent> ASC;
	UPROPERTY()
	TArray<FActiveGameplayEffectHandle> ActiveEffects;
};

USTRUCT()
struct UE_API FDomainStreamedInstance
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Slot = 0;
	UPROPERTY()
	TSoftObjectPtr<UWorld> Map;
	UPROPERTY()
	FTransform Transform;
	UPROPERTY()
	FString Name;
	UPROPERTY()
	TObjectPtr<ULevelStreamingDynamic>      Level;
	TSet<TWeakObjectPtr<APlayerController>> Viewers;
	TSet<TWeakObjectPtr<APlayerController>> Ready;
	EDomainExteriorPhase                    ExteriorPhase         = EDomainExteriorPhase::Expanding;
	float                                   LastSyncedCrackAlpha  = -1.0f;
	bool                                    bCollapsed            = false;
};

USTRUCT()
struct UE_API FDomainExpansionSession
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Id = 0;
	UPROPERTY()
	TObjectPtr<APawn> Self;
	UPROPERTY()
	TObjectPtr<APawn> Target;
	UPROPERTY()
	TObjectPtr<ULevelStreamingDynamic> Level;
	UPROPERTY()
	TArray<FDomainStreamedInstance> Instances;
	UPROPERTY()
	FDomainExpansionSettings Settings;
	UPROPERTY()
	FTransform SelfReturn;
	UPROPERTY()
	FTransform TargetReturn;
	UPROPERTY()
	FTransform InitialSelfMainTransform;
	UPROPERTY()
	FTransform InitialTargetMainTransform;
	UPROPERTY()
	FTransform SelfExteriorTransform;
	UPROPERTY()
	FTransform TargetExteriorTransform;
	UPROPERTY()
	FTransform SelfEntry;
	UPROPERTY()
	FTransform TargetEntry;
	UPROPERTY()
	FVector MainWorldAnchor = FVector::ZeroVector;
	UPROPERTY()
	FVector InteriorAnchor = FVector::ZeroVector;
	UPROPERTY()
	TArray<FActiveGameplayEffectHandle> SelfEffects;
	UPROPERTY()
	TArray<FActiveGameplayEffectHandle> TargetEffects;
	UPROPERTY()
	TArray<FDomainOpenTargetRecord> OpenDomainTargets;
	UPROPERTY()
	TArray<FDomainActiveCloseupHandle> ActiveOpenCloseupHandles;
	UPROPERTY()
	TWeakObjectPtr<UAbilitySystemComponent> SelfASC;
	UPROPERTY()
	TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
	UPROPERTY()
	TObjectPtr<AActor> SelfReturnSource;
	UPROPERTY()
	TObjectPtr<AActor>                TargetReturnSource;
	TWeakObjectPtr<APlayerController> SelfPlayer;
	TWeakObjectPtr<APlayerController> TargetPlayer;
	EDomainSessionPhase               Phase                              = EDomainSessionPhase::Loading;
	EDomainClashWinner                ClashWinner                        = EDomainClashWinner::None;
	double                            Deadline                           = 0.0;
	double                            NextReturnAttempt                  = 0.0;
	double                            ReturnNotBefore                    = 0.0;
	double                            OpenTransitionReadyTime            = 0.0;
	double                            OpenCloseupEndTime                 = 0.0;
	double                            ClosePresentationEndTime           = 0.0;
	double                            DominanceEndTime                   = 0.0;
	double                            NextOpenDomainPulseTime            = 0.0;
	int32                             OpenDomainPulseCounter             = 0;
	bool                              bEntered                           = false;
	bool                              bHasInitialTarget                  = false;
	bool                              bSelfReturned                      = false;
	bool                              bTargetReturned                    = false;
	bool                              bReturnConfirmationRequested       = false;
	bool                              bNeedsReturn                       = false;
	bool                              bSelfDomainDepleted                = false;
	bool                              bTargetDomainDepleted              = false;
	bool                              bPendingSukunaDominanceAfterReturn = false;
	bool                              bOpenPresentationTriggered         = false;
	bool                              bHasOpenCloseupHold                = false;
	bool                              bClosePresentationTriggered        = false;
	bool                              bHasSpatialAnchors                 = false;
	bool                              bExteriorSpawned                   = false;
	FDelegateHandle                   SelfAttributeDelegate;
	FDelegateHandle                   TargetAttributeDelegate;
	FDelegateHandle                   SelfHealthDelegate;
	FDelegateHandle                   TargetHealthDelegate;
	FMovementModifierHandle           ImmobilizedTargetMoveHandle;
	TWeakObjectPtr<APawn>             ImmobilizedTargetPawn;
};

USTRUCT()
struct UE_API FDomainPreparation
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<APawn> Pawn;
	UPROPERTY()
	FGameplayTag HeroTag;
	UPROPERTY()
	TSubclassOf<UGameplayAbility> ExpansionAbility;
	UPROPERTY()
	FDomainPreparationPresentationConfig Presentation;
	UPROPERTY()
	TArray<FDomainActiveCloseupHandle> ActiveCloseupHandles;
	TArray<TWeakObjectPtr<APawn>> CloseupParticipants;
	TArray<TWeakObjectPtr<APlayerController>> VoiceRecipients;
	double StartTime               = 0.0;
	int32  ActiveCloseupStageIndex = INDEX_NONE;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDomainSessionFinished, int32, SessionId);

/** 客户端待延迟播放的领域过渡阶段粒子请求。 */
USTRUCT()
struct UE_API FDomainPendingTransitionVFX
{
	GENERATED_BODY()

	UPROPERTY()
	int32 SessionId = 0;

	UPROPERTY()
	EDomainTransitionStage Stage = EDomainTransitionStage::Open;

	UPROPERTY()
	TObjectPtr<UNiagaraSystem> ParticleSystem;

	UPROPERTY()
	TObjectPtr<USoundBase> ParticleSound;

	UPROPERTY()
	FTransform SpawnTransform;

	UPROPERTY()
	float ParticleScale = 1.0f;

	UPROPERTY()
	float SoundVolumeMultiplier = 1.0f;

	/** 参与者以 2D 非空间化方式单次播放避免跨内景瞬移时受距离衰减截断；观战者按世界位置播放。 */
	bool bPlaySound2D = false;

	/** 剩余延迟秒数（归零或以下时触发粒子生成）。 */
	float RemainingDelaySeconds = 0.0f;
};

USTRUCT()
struct UE_API FDomainClientInstance
{
	GENERATED_BODY()

	UPROPERTY()
	int32 SessionId = 0;
	UPROPERTY()
	int32 Slot = 0;
	UPROPERTY()
	TObjectPtr<ULevelStreamingDynamic> Level;
	UPROPERTY()
	TObjectPtr<AActor> ReturnSource;
	UPROPERTY()
	FTransform            ReturnTransform;
	TWeakObjectPtr<APawn> OriginalPawn;
	EDomainExteriorPhase  PendingExteriorPhase       = EDomainExteriorPhase::Expanding;
	float                 PendingExteriorCrackAlpha  = 0.0f;
	bool                  bHasPendingExteriorState   = false;
	bool                  bReady                     = false;
	bool                  bUnloading                 = false;
	bool                  bWaitForReturn             = false;
};

#undef UE_API
