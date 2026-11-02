#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Domain/DomainExpansionTypes.h"
#include "DomainExpansionComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** GameState 上的服务器裁决与领域实例生命周期。 */
UCLASS(MinimalAPI, Blueprintable, meta=(BlueprintSpawnableComponent))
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

	/** 仅正常结束的前摇可以尝试独立展开。 */
	UFUNCTION(BlueprintCallable)
	UE_API void FinishPreparation(APawn* Pawn, bool bCancelled);

	/** 由已授权激活的领域 Ability 建立流送会话。 */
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

	UPROPERTY(BlueprintAssignable)
	FDomainSessionFinished OnSessionFinished;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayAbility> AdversarialAbility;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	float MatchDistance = 2000.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector InstanceOrigin = FVector(0, 0, 100000);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="10000"))
	float InstanceSpacing = 50000.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	float LoadTimeout = 30.f;

	UE_API void ClientReady(APlayerController* Player, int32 SessionId, int32 Slot, bool bSuccess, bool bReturned);

	//~Begin UActorComponent Interface
	UE_API virtual void DestroyComponent(bool bPromoteChildren = false) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	//~End UActorComponent Interface

private:
	friend class FDomainRemovalTest;

	UPROPERTY()
	TArray<FDomainExpansionSession> Sessions;
	UPROPERTY()
	TArray<FDomainPreparation>                                     Preparations;
	TSet<TWeakObjectPtr<APawn>>                                    Reserved;
	TMap<TWeakObjectPtr<UAbilitySystemComponent>, FDelegateHandle> EffectGuards;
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
};

#undef UE_API
