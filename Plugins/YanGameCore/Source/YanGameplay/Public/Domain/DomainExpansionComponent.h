#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "GameplayAbilitySpec.h"
#include "GameFramework/Actor.h"
#include "DomainExpansionComponent.generated.h"

#define UE_API YANGAMEPLAY_API

class UGameplayAbility;
class UGameplayEffect;
class ULevelStreamingDynamic;
class UAbilitySystemComponent;
class APawn;
class UDomainExpansionClientComponent;
class ULevelInstanceDefinition;

/** 领域专用落点，不参与 GameMode 的 PlayerStart 选择。 */
UCLASS(Blueprintable)
class ADomainEntryPoint : public AActor
{
    GENERATED_BODY()
public:
    UE_API ADomainEntryPoint();
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    int32 ParticipantIndex = 0;
};

USTRUCT(BlueprintType)
struct FDomainExpansionSettings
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
struct FDomainStreamedInstance
{
    GENERATED_BODY()
    UPROPERTY() int32 Slot = 0;
    UPROPERTY() TSoftObjectPtr<UWorld> Map;
    UPROPERTY() FTransform Transform;
    UPROPERTY() FString Name;
    UPROPERTY() TObjectPtr<ULevelStreamingDynamic> Level;
    TSet<TWeakObjectPtr<APlayerController>> Viewers;
    TSet<TWeakObjectPtr<APlayerController>> Ready;
};

USTRUCT()
struct FDomainExpansionSession
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() TObjectPtr<APawn> Self;
    UPROPERTY() TObjectPtr<APawn> Target;
    UPROPERTY() TObjectPtr<ULevelStreamingDynamic> Level;
    UPROPERTY() TArray<FDomainStreamedInstance> Instances;
    UPROPERTY() FDomainExpansionSettings Settings;
    UPROPERTY() FTransform SelfReturn;
    UPROPERTY() FTransform TargetReturn;
    UPROPERTY() FTransform SelfEntry;
    UPROPERTY() FTransform TargetEntry;
    UPROPERTY() TArray<FActiveGameplayEffectHandle> SelfEffects;
    UPROPERTY() TArray<FActiveGameplayEffectHandle> TargetEffects;
    UPROPERTY() TWeakObjectPtr<UAbilitySystemComponent> SelfASC;
    UPROPERTY() TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
    UPROPERTY() TObjectPtr<AActor> SelfReturnSource;
    UPROPERTY() TObjectPtr<AActor> TargetReturnSource;
    TWeakObjectPtr<APlayerController> SelfPlayer;
    TWeakObjectPtr<APlayerController> TargetPlayer;
    EDomainSessionPhase Phase = EDomainSessionPhase::Loading;
    double Deadline = 0;
    double NextReturnAttempt = 0;
    double ReturnNotBefore = 0;
    bool bEntered = false;
    bool bSelfReturned = false;
    bool bTargetReturned = false;
    bool bReturnConfirmationRequested = false;
    bool bNeedsReturn = false;
    bool bDomainDepleted = false;
    FDelegateHandle SelfAttributeDelegate;
    FDelegateHandle TargetAttributeDelegate;
};

USTRUCT()
struct FDomainPreparation
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<APawn> Pawn;
    UPROPERTY() FGameplayTag HeroTag;
    UPROPERTY() TSubclassOf<UGameplayAbility> ExpansionAbility;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDomainSessionFinished, int32, SessionId);

/** GameState 上的服务器裁决与领域实例生命周期。 */
UCLASS(Blueprintable, meta=(BlueprintSpawnableComponent))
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
    UPROPERTY() TArray<FDomainExpansionSession> Sessions;
    UPROPERTY() TArray<FDomainPreparation> Preparations;
    TSet<TWeakObjectPtr<APawn>> Reserved;
    TMap<TWeakObjectPtr<UAbilitySystemComponent>, FDelegateHandle> EffectGuards;
    bool bDestroyAfterReturn = false;
    bool bPromoteChildrenOnDestroy = false;
    int32 GetSessionId(AActor* Actor) const;
    bool Trigger(AActor* Host, TSubclassOf<UGameplayAbility> Ability, APawn* Self, APawn* Target);
    void StartReturn(FDomainExpansionSession& Session);
    void InstallEffectGuards();
    void ActivateSession(FDomainExpansionSession& Session);
    void RemoveAttributeListeners(FDomainExpansionSession& Session);
    void UpdateViewers(FDomainExpansionSession& Session);
};

USTRUCT()
struct FDomainClientInstance
{
    GENERATED_BODY()
    UPROPERTY() int32 SessionId = 0;
    UPROPERTY() int32 Slot = 0;
    UPROPERTY() TObjectPtr<ULevelStreamingDynamic> Level;
    UPROPERTY() TObjectPtr<AActor> ReturnSource;
    UPROPERTY() FTransform ReturnTransform;
    TWeakObjectPtr<APawn> OriginalPawn;
    bool bReady = false;
    bool bUnloading = false;
    bool bWaitForReturn = false;
};

/** PlayerController 拥有的客户端加载确认通道，不接受客户端指定目标地图或位置。 */
UCLASS()
class UDomainExpansionClientComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UE_API UDomainExpansionClientComponent();
    static UE_API UDomainExpansionClientComponent* GetOrCreate(APlayerController* Player);
    UFUNCTION(Client, Reliable)
    UE_API void ClientLoad(int32 SessionId, int32 Slot, const TSoftObjectPtr<UWorld>& Map, FTransform Transform, const FString& InstanceName);
    UFUNCTION(Client, Reliable)
    UE_API void ClientUnload(int32 SessionId, bool bWaitForReturn, FTransform ReturnTransform);
    UFUNCTION(Client, Reliable)
    UE_API void ClientSetView(FRotator Rotation);
    UFUNCTION(Client, Reliable)
    UE_API void ClientTransitionLock(bool bLocked);
    //~Begin UActorComponent Interface
    UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    UE_API virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    //~End UActorComponent Interface
private:
    UFUNCTION(Server, Reliable)
    UE_API void ServerReady(int32 SessionId, int32 Slot, bool bSuccess, bool bReturned);
    UPROPERTY() TArray<FDomainClientInstance> Instances;
    bool bTransitionLocked = false;
};

#undef UE_API



