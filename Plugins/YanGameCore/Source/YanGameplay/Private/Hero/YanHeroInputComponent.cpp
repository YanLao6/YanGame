#include "Hero/YanHeroInputComponent.h"

#include "Camera/CameraStateComponent.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "ActorComponent/ModularInputConfigComponent.h"
#include "ActorComponent/ModularPawnComponent.h"
#include "DataAsset/ModularPawnData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanHeroInputComponent)


UYanHeroInputComponent::UYanHeroInputComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UYanHeroInputComponent::BeginPlay()
{
	Super::BeginPlay();

	ThirdPersonOrientationMode = OrientationMode;
	BindCameraStateComponent();
}

void UYanHeroInputComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindCameraStateComponent();
	Super::EndPlay(EndPlayReason);
}

void UYanHeroInputComponent::InitializePlayerInput(UInputComponent* PlayerInputComponent)
{
	if (!PlayerInputComponent || BoundPlayerInputComponent == PlayerInputComponent)
	{
		return;
	}
	const APawn* InputPawn = GetPawn<APawn>();
	if (!InputPawn || !InputPawn->IsLocallyControlled() || !InputPawn->IsPlayerControlled())
	{
		return;
	}
	const UModularPawnComponent* PawnExtension = UModularPawnComponent::FindModularPawnComponent(InputPawn);
	if (!PawnExtension || !PawnExtension->GetPawnData<UModularPawnData>())
	{
		return;
	}
	TArray<const UModularInputConfig*> AdditionalConfigs;
	for (const auto& Entry : AdditionalInputBindHandles)
	{
		if (const UModularInputConfig* Config = Entry.Key.ResolveObjectPtr())
		{
			AdditionalConfigs.Add(Config);
		}
	}
	BoundPlayerInputComponent = PlayerInputComponent;
	bReadyToBindInputs = false;
	AdditionalInputBindHandles.Reset();
	// 执行基类的 MappingContext 注册与 NativeAction 绑定（Move / Look 等）
	Super::InitializePlayerInput(PlayerInputComponent);
	for (const UModularInputConfig* Config : AdditionalConfigs)
	{
		AddAdditionalInputConfig(Config);
	}

	const APawn* Pawn = GetPawn<APawn>();
	if (!Pawn)
	{
		return;
	}

	// 注册自身为 Mover 基础移动 InputProducer（写入方向/朝向/控制器旋转）。
	// 该注册与 InputConfig 无关：PawnData 未配置输入 Fragment 时移动仍须可用。
	// UInputComponent 晚于 UMoverComponent::BeginPlay 创建，BeginPlay 扫描无法找到本组件，需在此手动注册。
	if (UMoverComponent* MoverComp = Pawn->FindComponentByClass<UMoverComponent>())
	{
		MoverComp->InputProducers.AddUnique(this);
	}

	BindCameraStateComponent();
}

void UYanHeroInputComponent::CheckDefaultInitialization()
{
	Super::CheckDefaultInitialization();
	// PawnData 与 Controller 的复制可晚于 ClientRestart；已就绪的 AI 也需要重新检查输入归属。
	if (const APawn* Pawn = GetPawn<APawn>(); Pawn && Pawn->InputComponent)
	{
		InitializePlayerInput(Pawn->InputComponent);
	}
}

void UYanHeroInputComponent::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	const APawn* Pawn = GetPawn<APawn>();
	if (!Pawn)
	{
		return;
	}

	FCharacterDefaultInputs& CharInputs = InputCmdResult.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();

	// 消费本帧 AddMovementInput 累积的方向向量（Input_Move 已按控制器 Yaw 旋转为世界空间）
	const FVector MoveInput = const_cast<APawn*>(Pawn)->ConsumeMovementInputVector();
	CharInputs.SetMoveInput(EMoveInputType::DirectionalIntent, MoveInput);

	// 传递控制器旋转，供移动模式使用
	FRotator ControlRotation = FRotator::ZeroRotator;
	if (const AController* Controller = Pawn->GetController())
	{
		ControlRotation = Controller->GetControlRotation();
		CharInputs.ControlRotation = ControlRotation;
	}

	// 按朝向模式写入 OrientationIntent（世界空间单位向量）
	switch (OrientationMode)
	{
	case EYanOrientationMode::FaceCamera:
		{
			// 面朝控制器 Yaw 前向：身体恒朝镜头，后退/横移时不转身（Strafe）
			const FRotator YawRotation(0.0, ControlRotation.Yaw, 0.0);
			CharInputs.OrientationIntent = YawRotation.Vector();
			break;
		}
	case EYanOrientationMode::FaceMovement:
		{
			// 面朝移动方向：零输入时保持上一帧朝向，避免回正抖动
			if (!MoveInput.IsNearlyZero())
			{
				CharInputs.OrientationIntent = MoveInput.GetSafeNormal();
			}
			break;
		}
	}
}

void UYanHeroInputComponent::SetOrientationMode(EYanOrientationMode NewMode)
{
	ThirdPersonOrientationMode = NewMode;
	if (!bUsingFirstPersonOrientation)
	{
		OrientationMode = NewMode;
	}
}

void UYanHeroInputComponent::ToggleOrientationMode()
{
	const EYanOrientationMode NextMode = (ThirdPersonOrientationMode == EYanOrientationMode::FaceCamera)
		? EYanOrientationMode::FaceMovement
		: EYanOrientationMode::FaceCamera;
	SetOrientationMode(NextMode);
}

void UYanHeroInputComponent::BindCameraStateComponent()
{
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(GetOwner());
	if (!CameraState || BoundCameraStateComponent.Get() == CameraState)
	{
		return;
	}

	UnbindCameraStateComponent();
	BoundCameraStateComponent = CameraState;
	CameraState->OnPerspectiveChanged.AddUniqueDynamic(this, &ThisClass::HandlePerspectiveChanged);
	HandlePerspectiveChanged(CameraState->GetEffectivePerspective(), CameraState->GetLocalViewingPerspective());
}

void UYanHeroInputComponent::UnbindCameraStateComponent()
{
	if (UCameraStateComponent* PrevCameraState = BoundCameraStateComponent.Get())
	{
		PrevCameraState->OnPerspectiveChanged.RemoveDynamic(this, &ThisClass::HandlePerspectiveChanged);
	}
	BoundCameraStateComponent.Reset();
}

void UYanHeroInputComponent::HandlePerspectiveChanged(ECameraPerspective EffectivePerspective, ECameraPerspective LocalViewingPerspective)
{
	if (EffectivePerspective == ECameraPerspective::FirstPerson)
	{
		if (!bUsingFirstPersonOrientation)
		{
			ThirdPersonOrientationMode = OrientationMode;
			bUsingFirstPersonOrientation = true;
		}
		OrientationMode = EYanOrientationMode::FaceCamera;
	}
	else
	{
		if (bUsingFirstPersonOrientation)
		{
			bUsingFirstPersonOrientation = false;
			OrientationMode = ThirdPersonOrientationMode;
		}
	}
}
