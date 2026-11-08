#pragma once

#include "Components/ActorComponent.h"
#include "GameplayAbilitySpecHandle.h"
#include "GameplayTagContainer.h"
#include "ComboComponent.generated.h"

#define UE_API YANGAMEABILITY_API

class UAbilitySystemComponent;
class UGameplayAbility_ComboMode;
class UGameplayAbility_ComboTransition;
struct FAbilityEndedData;

/** 有序过渡规则；模式内规则优先于全局规则。 */
USTRUCT(BlueprintType)
struct FComboTransition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName NextMode;

	/** 无输入的规则仅在上一招正常完成时评估。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FGameplayTag InputTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FGameplayTagContainer RequiredTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FGameplayTagContainer BlockedTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bRequireWindow = true;

	/** 可选的两招之间的能力。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayAbility_ComboTransition> Ability;
};

/** 一招及其局部过渡，Ability 的授予与回收由组件持有。 */
USTRUCT(BlueprintType)
struct FComboMode
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UGameplayAbility_ComboMode> Ability;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FComboTransition> Transitions;
};

/** 服务器权威连招会话；GAS 负责招式本身的激活、消耗与互斥。 */
UCLASS(BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class UComboComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UComboComponent();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	TMap<FName, FComboMode> ComboModes;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	TArray<FComboTransition> ComboTransitions;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	FName StartingMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	FGameplayTag AttackInputTag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo", meta = (ClampMin = "0.0"))
	float InputBufferSeconds = 0.35f;

	/** 绑定独立的 ASC；只能由服务器授予技能。 */
	UFUNCTION(BlueprintCallable)
	UE_API void InitializeCombo(UAbilitySystemComponent* AbilitySystem);

	/** 缓存一次输入，客户端请求经所属 Pawn 的网络所有权交给服务器。 */
	UFUNCTION(BlueprintCallable)
	UE_API void SubmitInput(FGameplayTag InputTag);

	/** 仅由当前招式打开或关闭切招窗口。 */
	UFUNCTION(BlueprintCallable)
	UE_API void SetComboWindow(bool bOpen);

	/** 中止会话并清空待切换状态。 */
	UFUNCTION(BlueprintCallable)
	UE_API void StopCombo();

	UFUNCTION(BlueprintPure)
	bool IsComboActive() const { return CurrentMode != NAME_None; }

	UFUNCTION(BlueprintPure)
	FName GetCurrentMode() const { return CurrentMode; }

	/** 检查组件是否正请求此 Spec，避免绕开状态机直接激活招式。 */
	UE_API bool IsRequestedAbility(FGameplayAbilitySpecHandle Handle) const;

protected:
	//~Begin UActorComponent Interface
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

private:
	UFUNCTION(Server, Reliable)
	UE_API void ServerSubmitInput(FGameplayTag InputTag);

	void HandleAbilityEnded(const FAbilityEndedData& Data);
	bool SelectTransition(bool bCompleted);
	bool TryStartAbility(FGameplayAbilitySpecHandle Handle);
	void ResetSession();
	void ReleaseAbilities();

	UPROPERTY(Transient)
	TObjectPtr<UAbilitySystemComponent> ASC;

	UPROPERTY(Replicated)
	FName CurrentMode;

	TMap<FName, FGameplayAbilitySpecHandle> ModeHandles;
	TMap<TSubclassOf<UGameplayAbility_ComboTransition>, FGameplayAbilitySpecHandle> TransitionHandles;
	FGameplayAbilitySpecHandle ActiveHandle;
	FGameplayTag BufferedInput;
	double InputExpiresAt = 0.0;
	FName PendingMode;
	FGameplayAbilitySpecHandle PendingTransition;
	FDelegateHandle EndedDelegate;
	bool bWindowOpen = false;
	bool bAdvancePending = false;
	bool bPlayingTransition = false;
	bool bStopping = false;
};

#undef UE_API
