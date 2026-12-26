#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "Domain/DomainExpansionTypes.h"
#include "GameplayAbility_DomainExpansion.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APlayerCameraManager;
class UAbilityTask_PlayCameraShot;
class UAudioComponent;
class UCameraShakeBase;
class UDomainExpansionComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundBase;

/** 编排领域会话，由协调组件处理异步流送、必中结算、押合与返回。 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_DomainExpansion : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_DomainExpansion();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	FDomainExpansionSettings Domain;

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	friend class FDomainSoloAndAITargetTest;

	UFUNCTION()
	void HandleSessionFinished(int32 FinishedSession);

	TWeakObjectPtr<UDomainExpansionComponent> Coordinator;
	int32 SessionId = 0;
};

/** GameState 承载的领域对抗，参与者由游戏事件给出。 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_DomainAdversarial : public UGameplayAbility_DomainExpansion
{
	GENERATED_BODY()
};

/** 管理领域前摇登记、相机特写及本地演出。 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_PreDomainExpansion : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_PreDomainExpansion();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	TSubclassOf<UGameplayEffect> PreparationEffect;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	FGameplayTag HeroTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	TSubclassOf<UGameplayAbility> ExpansionAbility;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain", meta = (ClampMin = "0.1", ForceUnits = s))
	float PreparationDuration = 2.0f;

	/** 前摇期间播放的运镜目录标签（默认指向 Camera.Shot.DomainExpansion）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	FGameplayTag CameraShotTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	TSubclassOf<UCameraShakeBase> CameraMotion;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	TObjectPtr<UNiagaraSystem> PreparationVFX;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	TObjectPtr<USoundBase> PreparationSound;

	/** 分阶段正面特写与同步台词配置；配置 CloseupStages 后由协调组件统一驱动施术者及范围内对手特写并延续至展开粒子触发瞬间。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Domain")
	FDomainPreparationPresentationConfig PreparationPresentation;

	/** 按真实世界时间判断前摇窗口是否已满并输出剩余秒数（避免多次轮询累计帧误差漂移）。 */
	static UE_API bool HasPreparationWindowElapsed(double NowSeconds, double StartTimeSeconds, float DurationSeconds, float& OutRemainingSeconds);

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	friend class FDomainSoloAndAITargetTest;
	friend class FDomainTwoStageCloseupTest;

	UFUNCTION()
	void HandleWindowElapsed();

	void WaitForWindow(float DelaySeconds);

	FActiveGameplayEffectHandle               PreparationHandle;
	TWeakObjectPtr<UDomainExpansionComponent> Coordinator;
	TWeakObjectPtr<APawn>                     Participant;
	TWeakObjectPtr<UNiagaraComponent>         VFX;
	TWeakObjectPtr<UAudioComponent>           Audio;
	TWeakObjectPtr<APlayerCameraManager>      CameraManager;
	TWeakObjectPtr<UCameraShakeBase>          CameraInstance;
	TWeakObjectPtr<UAbilityTask_PlayCameraShot> CameraShotTask;
	double                                    ActivationStartTime = 0.0;
	bool                                      bWindowElapsed      = false;
	bool                                      bRegistered         = false;
};

#undef UE_API
