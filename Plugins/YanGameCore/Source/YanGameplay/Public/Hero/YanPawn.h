// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "Actor/ModularExperiencePawn.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "ModularTeamAgentInterface.h"
#include "YanPawn.generated.h"

#define UE_API YANGAMEPLAY_API

class UAnimMontage;
class UCameraStateComponent;
class UModularAbilityExtensionComponent;
class UMoverComponent;
class USkeletalMeshComponent;

/**
 * 项目基础 Pawn，集成 Mover 运动系统
 * 移动输入到 Mover 的桥接由 UYanHeroInputComponent 实现（IMoverInputProducerInterface），
 * Pawn 只负责按 MoverComponentClass 在初始化早期创建 Mover 组件，不感知其配置
 *
 * 队伍归属由控制器（最终是 PlayerState）驱动，Pawn 只缓存并复制结果，供未被控制时仍可查询
 *
 * ASC 由 PlayerState 持有本类实现 IAbilitySystemInterface 与 IGameplayTagAssetInterface，把查询
 * 转发到 Ability 扩展组件所绑定的 ASC，使按 Actor 解析 ASC 的通用代码传入 Pawn 时也能取到正确结果
 */
UCLASS(MinimalAPI)
class AYanPawn : public AModularExperiencePawn, public IAbilitySystemInterface, public IModularTeamAgentInterface
{
	GENERATED_BODY()

public:
	UE_API explicit AYanPawn(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin AActor Interface
	UE_API virtual void PreInitializeComponents() override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void Reset() override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin APawn Interface
	UE_API virtual void PossessedBy(AController* NewController) override;
	UE_API virtual void UnPossessed() override;
	UE_API virtual void OnRep_Controller() override;
	UE_API virtual void OnRep_PlayerState() override;
	UE_API virtual void PawnClientRestart() override;
	UE_API virtual UInputComponent* CreatePlayerInputComponent() override;
	UE_API virtual void NotifyRestarted() override;
	UE_API virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	//~End APawn Interface

	//~Begin IAbilitySystemInterface Interface
	UE_API virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
	//~End IAbilitySystemInterface Interface

	//~Begin IGameplayTagAssetInterface Interface
	UE_API virtual void GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const override;
	UE_API virtual bool HasMatchingGameplayTag(FGameplayTag TagToCheck) const override;
	UE_API virtual bool HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const override;
	UE_API virtual bool HasAnyMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const override;
	//~End IGameplayTagAssetInterface Interface

	/** 脚本层初始化入口，时机等同 BeginPlay */
	UFUNCTION(BlueprintImplementableEvent, Category = "Yan|Pawn")
	UE_API void OnPawnInitialized();

	/** 控制权就绪，此时可安全读取 Controller 与 Owner */
	UFUNCTION(BlueprintImplementableEvent, Category = "Yan|Pawn")
	UE_API void OnPawnRestarted();

	//~Begin IModularTeamAgentInterface Interface
	UE_API virtual void                                SetGenericTeamId(const FGenericTeamId& NewTeamID) override;
	UE_API virtual FGenericTeamId                      GetGenericTeamId() const override;
	UE_API virtual FOnModularTeamIndexChangedDelegate* GetOnTeamIndexChangedDelegate() override;
	//~End IModularTeamAgentInterface Interface

	/** 查询任意 Actor 是否处于蹲伏姿态*/
	UFUNCTION(BlueprintPure, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API bool IsActorCrouching(const AActor* Actor);

	/** 查询任意 Actor 是否处于滞空状态，含跳跃上升段 */
	UFUNCTION(BlueprintPure, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API bool IsActorFalling(const AActor* Actor);

	/** 令目标进入蹲伏*/
	UFUNCTION(BlueprintCallable, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API void CrouchActor(AActor* Actor);

	/** 令目标解除蹲伏*/
	UFUNCTION(BlueprintCallable, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API void UnCrouchActor(AActor* Actor);

	/** 目标当前能否蹲伏 */
	UFUNCTION(BlueprintPure, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API bool CanActorCrouch(AActor* Actor);

	/** 游戏逻辑所用的骨骼网格：插槽定位、命中判定与蒙太奇均以此为准*/
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Yan|Pawn")
	UE_API USkeletalMeshComponent* GetGameplayMesh();

	/** 取任意 Actor 的游戏逻辑骨骼网格，供持有 Actor 引用的蓝图免转型调用 */
	UFUNCTION(BlueprintPure, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API USkeletalMeshComponent* GetActorGameplayMesh(AActor* Actor);

	/** 停止目标身上正在播放的蒙太奇*/
	UFUNCTION(BlueprintCallable, Category = "Yan|Pawn", meta = (DefaultToSelf = "Actor"))
	static UE_API void StopActorAnimMontage(AActor* Actor, UAnimMontage* AnimMontage);

	/** Ability 扩展组件，Pawn 与 ASC 的对接入口；恒存在，不随 Experience 变化 */
	UFUNCTION(BlueprintPure, Category = "Yan|Pawn")
	UModularAbilityExtensionComponent* GetAbilityExtensionComponent() const { return AbilityExtensionComponent; }

	/** 角色镜头与视角意图组件；统一仲裁 1P/3P、运镜栈与修饰器。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UCameraStateComponent* GetCameraStateComponent() const { return CameraStateComponent; }

	/** 临时让出控制权时保留原身体的 ASC 与队伍，使其仍能被攻击。 */
	UPROPERTY(Replicated, BlueprintReadWrite, Category = "Pawn")
	bool bRetainAbilitySystemOnUnpossess = false;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TObjectPtr<UCapsuleComponent> Capsule;

	/** Mover 组件类，于 PreInitializeComponents 按类运行时创建 */
	UPROPERTY(EditDefaultsOnly, Category = "Mover")
	TSubclassOf<UMoverComponent> MoverComponentClass;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	TObjectPtr<UModularAbilityExtensionComponent> AbilityExtensionComponent;

	/** 镜头状态组件，作为 1P/3P 视角意图与运镜栈的唯一真相源。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UCameraStateComponent> CameraStateComponent;

	/** 失去控制器后应归属的队伍，默认脱离队伍 */
	virtual FGenericTeamId DetermineNewTeamAfterPossessionEnds(FGenericTeamId OldTeamID) const
	{
		return FGenericTeamId::NoTeam;
	}

	/**
	 * 死亡收尾：让出 ASC 的 Avatar 身份、脱离控制器并安排销毁
	 * 必须早于重生 Pawn 的 Possess 完成，否则新 Pawn 绑定同一 ASC 时会撞上仍在场的旧 Avatar
	 */
	UE_API virtual void UninitAndDestroy();

	/** 死亡流程结束时的蓝图回调，在销毁前触发 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Yan|Pawn", meta = (DisplayName = "On Death Finished"))
	UE_API void K2_OnDeathFinished();

	/** 在拥有端接管相机；默认使用第一个 GameplayCamera 组件。 */
	UE_API virtual void ActivateGameplayCamera();

private:
	UFUNCTION()
	void OnDeathFinished(AActor* OwningActor);

	// 让出 ASC 的 Avatar 身份；已被下一个 Pawn 接管时不做处理，可重复调用
	void ReleaseAbilitySystemAvatar();

	// 延后一帧销毁，让死亡阶段的通知在本帧走完
	void DestroyDueToDeath();

	UFUNCTION()
	void OnControllerChangedTeam(UObject* TeamAgent, int32 OldTeam, int32 NewTeam);

	UFUNCTION()
	void OnRep_MyTeamID(FGenericTeamId OldTeamID);

	UPROPERTY()
	FOnModularTeamIndexChangedDelegate OnTeamChangedDelegate;

	UPROPERTY(ReplicatedUsing = OnRep_MyTeamID)
	FGenericTeamId MyTeamID;
};

#undef UE_API
