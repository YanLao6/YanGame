#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Domain/DomainExpansionTypes.h"
#include "DomainExpansionClientComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** PlayerController 拥有的客户端加载确认通道，不接受客户端指定目标地图或位置。 */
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

	UPROPERTY()
	TArray<FDomainClientInstance> Instances;
	bool                          bTransitionLocked = false;
};

#undef UE_API
