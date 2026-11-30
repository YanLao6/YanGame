#pragma once

#include "Hero/YanPawn.h"
#include "AIController.h"
#include "Mahoraga.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UComboComponent;
class UModularAbilitySystemComponent;
class UModularPawnData;
class AYanPlayerState;
class UEnhancedInputComponent;
class UGameplayEffect;
class UYanHealthComponent;
class UYanHeroInputComponent;

/** 提供 Bot PlayerState，使召唤物沿用模块化 Pawn 的初始化协议。 */
UCLASS()
class AMahoragaController : public AAIController
{
	GENERATED_BODY()

public:
	UE_API AMahoragaController();

	UPROPERTY(Transient)
	TObjectPtr<const UModularPawnData> PawnData;

	//~Begin AController Interface
	UE_API virtual void InitPlayerState() override;
	//~End AController Interface
};

/** 可自主战斗、也可被玩家接管的独立 GAS Pawn。 */
UCLASS(MinimalAPI, Blueprintable)
class AMahoraga : public AYanPawn
{
	GENERATED_BODY()

public:
	UE_API AMahoraga(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<UComboComponent> Combo;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<USkeletalMeshComponent> Mesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<UYanHealthComponent> Health;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<AYanPawn> Summoner;

	/** 设置复制状态，同时停止连招和运动；只能在服务器调用。 */
	UFUNCTION(BlueprintCallable)
	UE_API void SetSummonHidden(bool bNewHidden);

	/** 服务器判定敌我、生命和遮挡后返回最近可攻击目标。 */
	UFUNCTION(BlueprintCallable)
	UE_API APawn* FindCombatTarget(float Radius) const;

	UFUNCTION(BlueprintPure)
	UE_API bool CanAttackTarget(APawn* Target) const;

	/** 取路径下一点；无路径时只允许无遮挡的直线移动。 */
	UFUNCTION(BlueprintCallable)
	UE_API FVector FindNavigationWaypoint(FVector Destination) const;

	/** 服务器近战扫掠；伤害只通过配置的 GameplayEffect 结算。 */
	UFUNCTION(BlueprintCallable)
	UE_API void PerformMeleeAttack(TSubclassOf<UGameplayEffect> DamageEffect, float Range, float Radius);

	/** 玩家接管、隐藏或死亡时不更新自主决策。 */
	UFUNCTION(BlueprintNativeEvent)
	UE_API void UpdateAutonomy(float DeltaSeconds);
	UE_API virtual void UpdateAutonomy_Implementation(float DeltaSeconds);

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void Tick(float DeltaSeconds) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin APawn Interface
	UE_API virtual void PossessedBy(AController* NewController) override;
	UE_API virtual void UnPossessed() override;
	virtual bool        IsPlayerControlled() const override { return bPlayerControlled; }
	virtual bool        IsBotControlled() const override { return !bPlayerControlled; }
	UE_API virtual void PawnClientRestart() override;
	UE_API virtual void OnRep_Controller() override;
	UE_API virtual void OnRep_PlayerState() override;
	UE_API virtual void SpawnDefaultController() override;
	UE_API virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	//~End APawn Interface

private:
	UFUNCTION()
	void OnRep_SummonHidden();
	UFUNCTION()
	void OnRep_PlayerControlled();
	void RefreshAbilitySystem();
	void HandleAbilitySystemInitialized();
	void SubmitAttack();

	//~Begin APawn Interface
	UE_API virtual void OnPlayerStateChanged(APlayerState* NewPlayerState, APlayerState* OldPlayerState) override;
	//~End APawn Interface

	UPROPERTY(ReplicatedUsing = OnRep_SummonHidden)
	bool bSummonHidden = false;

	UPROPERTY(ReplicatedUsing = OnRep_PlayerControlled)
	bool bPlayerControlled = false;

	UPROPERTY()
	TObjectPtr<UYanHeroInputComponent> HeroInput;

	UPROPERTY()
	TObjectPtr<AYanPlayerState> SummonPlayerState;

	TWeakObjectPtr<UInputComponent> BoundAttackInput;
};

#undef UE_API
