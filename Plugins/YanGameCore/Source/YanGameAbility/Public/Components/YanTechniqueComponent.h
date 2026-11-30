#pragma once

#include "Abilities/GameplayAbilityTypes.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "TimerManager.h"
#include "YanTechniqueComponent.generated.h"


class UAbilitySystemComponent;
class UGameplayAbility;
class UYanTechniqueAbility;
struct FGameplayAbilitySpec;

/** 重授术式所需的技能类、等级和输入标签。 */
USTRUCT()
struct YANGAMEABILITY_API FYanBurntTechnique
{
	GENERATED_BODY()

	UPROPERTY()
	TSubclassOf<UGameplayAbility> Ability;

	UPROPERTY()
	FGameplayTag TechniqueTag;

	UPROPERTY()
	FGameplayTagContainer InputTags;

	UPROPERTY()
	int32 Level = 1;
};

UCLASS(BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class YANGAMEABILITY_API UYanTechniqueComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UYanTechniqueComponent();

	UPROPERTY(EditAnywhere, Category = "Technique", meta = (Categories = "Ability.CursedTechnique"))
	FGameplayTag RestoreAbilityTag;

	UPROPERTY(Replicated)
	TArray<FYanBurntTechnique> BurntTechniques;

	/** 查找 Actor 上的术式组件。 */
	static UYanTechniqueComponent* Get(const AActor* Actor);

	/** 获取拥有者的技能系统组件。 */
	UFUNCTION(BlueprintPure, Category = "Technique")
	UAbilitySystemComponent* GetAbilitySystem();

	/** 收集可施放术式的句柄和名称。 */
	UFUNCTION(BlueprintCallable, Category = "Technique")
	void CollectAvailableTechniques(TArray<FGameplayAbilitySpecHandle>& OutHandles, TArray<FText>& OutNames);

	/** 收集已熔断术式的标签和名称。 */
	UFUNCTION(BlueprintCallable, Category = "Technique")
	void CollectRestorableTechniques(TArray<FGameplayTag>& OutTechniqueTags, TArray<FText>& OutNames) const;

	/** 查询 ASC 是否持有修复凭证。 */
	UFUNCTION(BlueprintPure, Category = "Technique")
	bool HasRestoreOpportunity() const;

	/** 下一 Tick 按标签匹配并熔断术式。 */
	UFUNCTION(BlueprintCallable, Category = "Technique")
	void ScheduleBurnout(FGameplayTagContainer BurnoutTags);

	/** 在服务器验证并执行一次术式修复。 */
	UFUNCTION(Server, Reliable, Category = "Technique")
	void ServerCommitRestore(FGameplayTag TechniqueTag);

	/** 从熔断记录中恢复修复凭证。 */
	UFUNCTION(BlueprintCallable, Category = "Technique")
	void GrantRestoreOpportunity();

	//~Begin UActorComponent Interface
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

protected:
	//~Begin UActorComponent Interface
	virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;
	//~End UActorComponent Interface

private:
	UFUNCTION()
	void ExecutePendingBurnout();

	bool IsRestoreAbility(const UYanTechniqueAbility& Ability) const;
	FGameplayAbilitySpecHandle FindRestoreOpportunity(const UAbilitySystemComponent& ASC) const;
	bool BurnoutSpec(UAbilitySystemComponent& ASC, const FGameplayAbilitySpec& Spec);
	bool RestoreFromRecord(int32 BurntIndex);
	void GrantRestoreOpportunityToOpponents();

	TWeakObjectPtr<UAbilitySystemComponent> CachedAbilitySystem;
	FGameplayTagContainer PendingBurnoutTags;
	FTimerHandle PendingBurnoutTimer;
	bool bCommittingRestore = false;
};

