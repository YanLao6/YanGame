#pragma once

#include "Components/ActorComponent.h"
#include "MahoragaSummonComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AMahoraga;
class AYanPawn;
class UModularPawnData;
struct FComponentRequestHandle;
class APlayerState;
class UEnhancedInputComponent;
class AAIController;

/** PlayerController 上的召唤会话，由当前 Pawn 的 InputConfig 提供命令输入。 */
UCLASS(Blueprintable, meta = (BlueprintSpawnableComponent))
class UMahoragaSummonComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UMahoragaSummonComponent();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<const UModularPawnData> MahoragaPawnData;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mahoraga", meta = (ClampMin = "100.0", ClampMax = "1000.0"))
	float SummonDistance = 250.f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<AMahoraga> Mahoraga;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Mahoraga")
	TObjectPtr<AYanPawn> OriginalPawn;

	/** 首次生成，之后切换显隐；隐藏前先归还控制权。 */
	UFUNCTION(BlueprintCallable)
	UE_API void ToggleSummon();

	/** 在本体与可见且存活的魔虚罗之间切换 Possess。 */
	UFUNCTION(BlueprintCallable)
	UE_API void ToggleControl();

protected:
	//~Begin UActorComponent Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

private:
	UFUNCTION(Server, Reliable)
	UE_API void ServerToggleSummon();
	UFUNCTION(Server, Reliable)
	UE_API void ServerToggleControl();
	UFUNCTION()
	void HandleSummonDestroyed(AActor* DestroyedActor);
	UFUNCTION()
	void HandleSummonDeath(AActor* DyingActor);
	UFUNCTION()
	void HandleOriginalDeath(AActor* DyingActor);
	UFUNCTION()
	void HandleOriginalDestroyed(AActor* DestroyedActor);

	void HandlePawnExtension(AActor* Actor, FName EventName);
	UFUNCTION()
	void HandlePossessedPawnChanged(APawn* OldPawn, APawn* NewPawn);
	bool ReturnToOriginal();
	bool FindSummonTransform(FTransform& Transform) const;
	void BindInput();
	void UnbindInput();
	void ClearSession();

	UPROPERTY(Transient)
	TObjectPtr<AAIController> BotController;

	UPROPERTY(Transient)
	TObjectPtr<APlayerState> OriginalPlayerState;

	TWeakObjectPtr<UEnhancedInputComponent> BoundInput;
	TSharedPtr<FComponentRequestHandle> InputExtensionHandle;
	TArray<uint32> InputHandles;
	bool bOriginalRetainedASC = false;
	bool bEndingSession = false;
};

#undef UE_API
