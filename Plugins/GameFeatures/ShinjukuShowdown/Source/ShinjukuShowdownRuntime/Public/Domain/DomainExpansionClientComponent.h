#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Domain/DomainExpansionTypes.h"
#include "DomainExpansionClientComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UAudioComponent;
class UDomainShadowFilterCameraModifier;
class UNiagaraComponent;
class USoundBase;

/** PlayerController 拥有的客户端加载确认与本地演出同步通道，不接受客户端指定目标地图或位置。 */
UCLASS(MinimalAPI)
class UDomainExpansionClientComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UDomainExpansionClientComponent();
	static UE_API UDomainExpansionClientComponent* GetOrCreate(APlayerController* Player);

	UFUNCTION(Client, Reliable)
	UE_API void ClientLoad(int32 SessionId, int32 Slot, const TSoftObjectPtr<UWorld>& Map, FTransform Transform, const FString& InstanceName);

	UFUNCTION(Client, Reliable)
	UE_API void ClientUnload(int32 SessionId, bool bWaitForReturn, FTransform ReturnTransform, int32 SpecificSlot = -1);

	UFUNCTION(Client, Reliable)
	UE_API void ClientSetView(FRotator Rotation);

	UFUNCTION(Client, Reliable)
	UE_API void ClientTransitionLock(bool bLocked);

	/** 同步驱动客户端本地流送关卡内的外部结界/建筑表现阶段与裂纹强度。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientNotifyExteriorPhase(int32 SessionId, int32 Slot, EDomainExteriorPhase Phase, float CrackAlpha);

	/** 播放进入或离开闭结界领域时的本地镜头遮罩淡入淡出。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientPlayTransitionFade(bool bFadeToColor, float Duration, FLinearColor Color);

	/** 统一播放领域开场或结束过渡演出：参与者立即启用黑色阴影滤镜，延迟后在指定水平位姿生成粒子特效。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientPlayTransitionStage(int32 SessionId, EDomainTransitionStage Stage, const FDomainTransitionStageConfig& Config, FTransform SpawnTransform, bool bApplyShadowFilter);

	/** 停止当前活跃的本地黑色阴影氛围滤镜。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientStopShadowFilter(bool bImmediate = false);

	/** 在本地播放领域前摇原声台词（非 UI 2D 单次播放，取消或打断时可即时止音）。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientPlayPreparationVoice(USoundBase* VoiceSound, float VolumeMultiplier = 1.0f);

	/** 停止当前正在播放的领域前摇原声台词。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientStopPreparationVoice();

	/** 无量空处必中压制期间锁定或恢复目标玩家的移动与视角输入。 */
	UFUNCTION(Client, Reliable)
	UE_API void ClientSetOverloadLock(bool bLocked);

	/** 返回待延迟触发的粒子请求数量（便于测试与状态诊断）。 */
	int32 GetPendingTransitionVFXCount() const { return PendingTransitionVFX.Num(); }

	/** 返回已生成的阶段粒子触发总次数（便于测试校验延迟触发时机）。 */
	int32 GetSpawnedTransitionVFXCount() const { return SpawnedTransitionVFXCount; }

	/** 返回已触发的阶段单次音效播放总次数（便于测试校验同步触发与防重复播放）。 */
	int32 GetSpawnedTransitionSoundCount() const { return SpawnedTransitionSoundCount; }

	/** 返回最近一次触发的阶段音效资产。 */
	USoundBase* GetLastPlayedTransitionSound() const { return LastPlayedTransitionSound.Get(); }

	/** 返回已播放的前摇台词总次数（便于测试校验同步播放与止音）。 */
	int32 GetPlayedPreparationVoiceCount() const { return PlayedPreparationVoiceCount; }

	/** 返回当前前摇台词是否处于活跃播放状态。 */
	bool IsPreparationVoiceActive() const { return bPreparationVoiceActive; }

	/** 返回最近一次触发的粒子生成位姿。 */
	FTransform GetLastSpawnedTransitionVFXTransform() const { return LastSpawnedTransitionVFXTransform; }

	/** 返回当前挂在本地相机管理器上的黑影滤镜修饰器。 */
	UDomainShadowFilterCameraModifier* GetShadowFilterModifier() const { return ShadowFilterModifier.Get(); }

	//~Begin UActorComponent Interface
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	//~End UActorComponent Interface

private:
	UFUNCTION(Server, Reliable)
	UE_API void ServerReady(int32 SessionId, int32 Slot, bool bSuccess, bool bReturned);

	// 将同步来的阶段和裂纹状态应用到本地已加载的外部演出 Actor
	void ApplyPendingExteriorState(FDomainClientInstance& Instance);

	// 推进待播过渡粒子延迟队列并在到期时于本地世界生成 Niagara 特效
	void TickPendingTransitionVFX(float DeltaTime);

	// 按本地相机管理器获取或创建黑影滤镜修饰器
	UDomainShadowFilterCameraModifier* GetOrCreateShadowFilterModifier();

	// 清理已失效或当前仍活跃的本地过渡粒子与滤镜修饰器
	void CleanupTransitionPresentation(bool bDestroyActiveVFX);

	UPROPERTY()
	TArray<FDomainClientInstance> Instances;

	UPROPERTY()
	TArray<FDomainPendingTransitionVFX> PendingTransitionVFX;

	TArray<TWeakObjectPtr<UNiagaraComponent>> ActiveTransitionVFX;
	TArray<TWeakObjectPtr<UAudioComponent>> ActiveTransitionAudio;
	TWeakObjectPtr<UAudioComponent> ActivePreparationVoice;
	TWeakObjectPtr<UDomainShadowFilterCameraModifier> ShadowFilterModifier;
	TWeakObjectPtr<USoundBase> LastPlayedTransitionSound;
	FTransform LastSpawnedTransitionVFXTransform = FTransform::Identity;
	int32 SpawnedTransitionVFXCount = 0;
	int32 SpawnedTransitionSoundCount = 0;
	int32 PlayedPreparationVoiceCount = 0;
	bool bPreparationVoiceActive = false;
	bool bTransitionLocked = false;
	bool bOverloadLocked = false;
};

#undef UE_API
