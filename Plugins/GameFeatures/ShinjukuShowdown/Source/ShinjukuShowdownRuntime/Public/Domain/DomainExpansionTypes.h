#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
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
class UWorld;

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
};

UENUM()
enum class EDomainSessionPhase : uint8 { Loading, Entering, Active, Returning };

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
	FTransform SelfEntry;
	UPROPERTY()
	FTransform TargetEntry;
	UPROPERTY()
	TArray<FActiveGameplayEffectHandle> SelfEffects;
	UPROPERTY()
	TArray<FActiveGameplayEffectHandle> TargetEffects;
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
	EDomainSessionPhase               Phase                        = EDomainSessionPhase::Loading;
	double                            Deadline                     = 0;
	double                            NextReturnAttempt            = 0;
	double                            ReturnNotBefore              = 0;
	bool                              bEntered                     = false;
	bool                              bSelfReturned                = false;
	bool                              bTargetReturned              = false;
	bool                              bReturnConfirmationRequested = false;
	bool                              bNeedsReturn                 = false;
	bool                              bDomainDepleted              = false;
	FDelegateHandle                   SelfAttributeDelegate;
	FDelegateHandle                   TargetAttributeDelegate;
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
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDomainSessionFinished, int32, SessionId);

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
	bool                  bReady         = false;
	bool                  bUnloading     = false;
	bool                  bWaitForReturn = false;
};

#undef UE_API
