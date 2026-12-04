// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "GameMode/ModularExperienceGameMode.h"

#include "YanGameMode.generated.h"

#define UE_API YANGAMEPLAY_API

/**
 * 项目基础游戏模式。
 *
 * 承载观战准入与观战模式权限策略（防非裁判玩家自由透视报点），以及角色分配协同。
 */
UCLASS(MinimalAPI)
class AYanGameMode : public AModularExperienceGameMode
{
	GENERATED_BODY()

public:
	UE_API explicit AYanGameMode(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 裁决指定观战者是否允许切换至目标观战观察模式。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Yan|Spectate")
	UE_API bool CanSpectatorUseViewMode(const APlayerController* Viewer, ESpectatorViewMode Mode) const;

	//~Begin AGameModeBase Interface
	UE_API virtual bool CanSpectate_Implementation(APlayerController* Viewer, APlayerState* ViewTarget) override;
	UE_API virtual void GenericPlayerInitialization(AController* NewPlayer) override;
	//~End AGameModeBase Interface

	//~Begin AModularExperienceGameMode Interface
	UE_API virtual const UModularPawnData* GetPawnDataForController(const AController* InController) const override;
	//~End AModularExperienceGameMode Interface

protected:
	/** 是否允许非纯观战/裁判的普通玩家在观战期间切出 MirrorTarget（使用 OrbitTarget 或 FreeCamera）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Spectate")
	bool bAllowNonRefereeFreeSpectateModes = true;
};

#undef UE_API
