/** 前摇由 GE 标记；服务器登记对抗窗口，本地只负责演出。 */
class UGameplayAbility_PreDomainExpansion : UYanGameplayAbility
{
    default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
    default ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;

    UPROPERTY(EditDefaultsOnly)
    TSubclassOf<UGameplayEffect> PreparationEffect;
    UPROPERTY(EditDefaultsOnly)
    FGameplayTag HeroTag;
    UPROPERTY(EditDefaultsOnly)
    TSubclassOf<UGameplayAbility> ExpansionAbility;
    UPROPERTY(EditDefaultsOnly)
    float PreparationDuration = 3.0f;
    UPROPERTY(EditDefaultsOnly)
    TSubclassOf<UCameraShakeBase> CameraMotion;
    UPROPERTY(EditDefaultsOnly)
    UNiagaraSystem PreparationVFX;
    UPROPERTY(EditDefaultsOnly)
    USoundBase PreparationSound;

    private FActiveGameplayEffectHandle PreparationHandle;
    private UDomainExpansionComponent Coordinator;
    private APawn Participant;
    private UNiagaraComponent VFX;
    private UAudioComponent Audio;
    private UCameraShakeBase CameraInstance;
    private bool bWindowElapsed = false;
    private float Elapsed = 0.0f;
    private bool bRegistered = false;

    //~Begin UGameplayAbility Interface
    UFUNCTION(BlueprintOverride)
    void ActivateAbility()
    {
        bWindowElapsed = false;
        Elapsed = 0.0f;
        bRegistered = false;
        Participant = Cast<APawn>(GetAvatarActorFromActorInfo());
        Coordinator = UDomainExpansionComponent::Find(Participant);
        if (Participant == nullptr || PreparationEffect.Get() == nullptr || PreparationDuration <= 0.0f)
        {
            EndAbility();
            return;
        }
        if (Participant.HasAuthority())
        {
            PreparationHandle = ApplyGameplayEffectToOwner(PreparationEffect);
            bRegistered = Coordinator != nullptr && Coordinator.RegisterPreparation(Participant, HeroTag, ExpansionAbility);
            if (!bRegistered)
            {
                EndAbility();
                return;
            }
        }
        if (IsLocallyControlled())
        {
            if (PreparationVFX != nullptr)
            {
                VFX = Niagara::SpawnSystemAttached(PreparationVFX, Participant.RootComponent, NAME_None,
                    FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true);
            }
            if (PreparationSound != nullptr)
            {
                Audio = Gameplay::SpawnSoundAttached(PreparationSound, Participant.RootComponent);
            }
            APlayerController Player = Cast<APlayerController>(Participant.GetController());
            if (Player != nullptr && Player.PlayerCameraManager != nullptr && CameraMotion.Get() != nullptr)
            {
                CameraInstance = Player.PlayerCameraManager.StartCameraShake(CameraMotion);
            }
        }
        WaitForWindow();
    }

    UFUNCTION(BlueprintOverride)
    void OnEndAbility(bool bWasCancelled)
    {
        if (IsValid(Participant) && Participant.HasAuthority())
        {
            if (bRegistered && IsValid(Coordinator))
            {
                Coordinator.FinishPreparation(Participant, bWasCancelled || !bWindowElapsed);
            }
            RemoveGameplayEffectFromOwnerWithHandle(PreparationHandle);
        }
        if (IsValid(VFX))
        {
            VFX.DestroyComponent();
        }
        if (IsValid(Audio))
        {
            Audio.Stop();
        }
        APlayerController Player = IsValid(Participant) ? Cast<APlayerController>(Participant.GetController()) : nullptr;
        if (Player != nullptr && Player.PlayerCameraManager != nullptr && CameraInstance != nullptr)
        {
            Player.PlayerCameraManager.StopCameraShake(CameraInstance, true);
        }
        CameraInstance = nullptr;
        VFX = nullptr;
        Audio = nullptr;
    }
    //~End UGameplayAbility Interface

    UFUNCTION()
    private void HandleWindowElapsed()
    {
        if (IsValid(Participant) && Participant.HasAuthority() && IsValid(Coordinator) && !Coordinator.IsPreparing(Participant))
        {
            EndAbility();
            return;
        }
        Elapsed += 0.05f;
        if (Elapsed >= PreparationDuration)
        {
            bWindowElapsed = true;
            EndAbility();
        }
        else
        {
            WaitForWindow();
        }
    }

    private void WaitForWindow()
    {
        UAbilityTask_WaitDelay Delay = AngelscriptAbilityTask::WaitDelay(this, 0.05f);
        Delay.OnFinish.AddUFunction(this, n"HandleWindowElapsed");
        Delay.ReadyForActivation();
    }
}
