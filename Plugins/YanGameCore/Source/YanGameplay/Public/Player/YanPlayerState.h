// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "Messages/ModularVerbMessage.h"
#include "ModularAbilityPlayerState.h"
#include "ModularTeamAgentInterface.h"
#include "YanPlayerState.generated.h"

#define UE_API YANGAMEPLAY_API

class AYanPlayerController;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPreferredPerspectiveChanged, ECameraPerspective, NewPerspective);

/**
 * 项目 PlayerState。
 *
 * 队伍归属的权威载体：Pawn 与 PlayerController 均从这里读取队伍并转发变更通知。
 */
UCLASS(MinimalAPI)
class AYanPlayerState : public AModularAbilityPlayerState, public IModularTeamAgentInterface
{
	GENERATED_BODY()

public:
	UE_API explicit AYanPlayerState(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 返回所属队伍编号，未分配队伍时为 INDEX_NONE。 */
	UFUNCTION(BlueprintCallable, Category = "Teams")
	int32 GetTeamId() const
	{
		return GenericTeamIdToInteger(MyTeamID);
	}

	/** 返回持有本 PlayerState 的控制器；非本项目控制器类型时为空。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|PlayerState")
	UE_API AYanPlayerController* GetYanPlayerController() const;

	/**
	 * 向该玩家的客户端投递一条消息并在其本地广播。
	 * 走 Unreliable，仅用于嘉奖、提示一类偶尔丢失也无妨的通知。
	 */
	UFUNCTION(Client, Unreliable, BlueprintCallable, Category = "Yan|PlayerState")
	UE_API void ClientBroadcastMessage(const FModularVerbMessage Message);

	/** 返回该玩家跨重生保留的偏好视角。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	ECameraPerspective GetPreferredPerspective() const
	{
		return PreferredPerspective;
	}

	/** 设置玩家偏好视角；服务端通过 PushModel 复制，本地客户端可预测写入并广播。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetPreferredPerspective(ECameraPerspective NewPerspective);

	/** 返回最近一次击杀该玩家的击杀者 PlayerState（若有）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	APlayerState* GetLastKillerPlayerState() const
	{
		return LastKillerPlayerState;
	}

	/** 服务端记录最近一次击杀该玩家的击杀者 PlayerState，供死亡后观战切换使用。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Spectate")
	UE_API void SetLastKillerPlayerState(APlayerState* KillerPlayerState);

	/** 玩家偏好视角发生变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FOnPreferredPerspectiveChanged OnPreferredPerspectiveChanged;

	//~Begin AActor Interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin IModularTeamAgentInterface Interface
	UE_API virtual void SetGenericTeamId(const FGenericTeamId& NewTeamID) override;
	UE_API virtual FGenericTeamId GetGenericTeamId() const override;
	UE_API virtual FOnModularTeamIndexChangedDelegate* GetOnTeamIndexChangedDelegate() override;
	//~End IModularTeamAgentInterface Interface

private:
	UFUNCTION()
	void OnRep_MyTeamID(FGenericTeamId OldTeamID);

	UFUNCTION()
	void OnRep_PreferredPerspective(ECameraPerspective OldPerspective);

	UPROPERTY()
	FOnModularTeamIndexChangedDelegate OnTeamChangedDelegate;

	UPROPERTY(ReplicatedUsing = OnRep_MyTeamID)
	FGenericTeamId MyTeamID;

	UPROPERTY(ReplicatedUsing = OnRep_PreferredPerspective)
	ECameraPerspective PreferredPerspective = ECameraPerspective::ThirdPerson;

	UPROPERTY(Replicated)
	TObjectPtr<APlayerState> LastKillerPlayerState;
};

#undef UE_API
