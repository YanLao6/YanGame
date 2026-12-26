#include "Camera/CameraAssetAuthoringLibrary.h"

#include "Camera/CameraCatalogDataAsset.h"
#include "Core/CameraAsset.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableCollection.h"
#include "Core/ShakeCameraNode.h"
#include "Directors/SingleCameraDirector.h"
#include "Hero/HeroCamera.h"
#include "Math/PerlinNoise.h"
#include "Nodes/Blends/PopBlendCameraNode.h"
#include "Nodes/Blends/SmoothBlendCameraNode.h"
#include "Nodes/Collision/CollisionPushCameraNode.h"
#include "Nodes/Common/ArrayCameraNode.h"
#include "Nodes/Common/BoomArmCameraNode.h"
#include "Nodes/Common/DampenPositionCameraNode.h"
#include "Nodes/Common/DampenRotationCameraNode.h"
#include "Nodes/Common/FieldOfViewCameraNode.h"
#include "Nodes/Common/FirstPersonCameraNode.h"
#include "Nodes/Common/OffsetCameraNode.h"
#include "Nodes/Common/PostProcessCameraNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CameraAssetAuthoringLibrary)

namespace
{
#if WITH_EDITOR
	template <typename TVariableClass>
	TVariableClass* FindOrCreateCameraVariable(UCameraVariableCollection* Collection, const TCHAR* VariableName, const FString& DisplayName)
	{
		if (!Collection)
		{
			return nullptr;
		}

		for (UCameraVariableAsset* Existing : Collection->Variables)
		{
			if (TVariableClass* Typed = Cast<TVariableClass>(Existing))
			{
				if (Typed->GetFName() == FName(VariableName) || Typed->DisplayName == DisplayName)
				{
					Typed->DisplayName = DisplayName;
					return Typed;
				}
			}
		}

		TVariableClass* NewVar = NewObject<TVariableClass>(Collection, FName(VariableName), RF_Public | RF_Transactional);
		NewVar->DisplayName = DisplayName;
		Collection->Variables.Add(NewVar);
		return NewVar;
	}

	template <typename TObjectClass>
	TObjectClass* CreateRigChildObject(UObject* Outer, const TCHAR* ObjectName, UClass* OverrideClass = nullptr)
	{
		const FName DesiredName(ObjectName);
		if (UObject* Existing = StaticFindObjectFast(nullptr, Outer, DesiredName))
		{
			// 若旧子节点仍带 RootSet 或同包残留，直接覆盖同名槽位会在事务内触发 StaticConstructObject_Internal 的 check(!IsRooted())；
			// 先清除标志并移入 Transient 包，再新建干净子节点。
			Existing->RemoveFromRoot();
			Existing->ClearFlags(RF_Public | RF_Standalone);
			Existing->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
		}

		UClass* SpawnClass = OverrideClass ? OverrideClass : TObjectClass::StaticClass();
		return NewObject<TObjectClass>(Outer, SpawnClass, DesiredName, RF_Transactional);
	}

	UCameraRigTransition* MakeSmoothTransition(UObject* Outer, float BlendTime)
	{
		UCameraRigTransition* Transition = NewObject<UCameraRigTransition>(Outer, NAME_None, RF_Transactional);
		USmoothBlendCameraNode* BlendNode = NewObject<USmoothBlendCameraNode>(Outer, NAME_None, RF_Transactional);
		BlendNode->SetDefaultBlendTime(FMath::Max(BlendTime, 0.01f));
		BlendNode->SetCameraBlendType(ESmoothCameraBlendType::SmoothStep);
		Transition->Blend = BlendNode;
		return Transition;
	}

	UCameraRigTransition* MakePopTransition(UObject* Outer)
	{
		UCameraRigTransition* Transition = NewObject<UCameraRigTransition>(Outer, NAME_None, RF_Transactional);
		Transition->Blend = NewObject<UPopBlendCameraNode>(Outer, NAME_None, RF_Transactional);
		return Transition;
	}

	void ApplySmoothTransitions(UCameraRigAsset* Rig, float EnterBlendTime, float ExitBlendTime)
	{
		Rig->EnterTransitions.Reset();
		Rig->ExitTransitions.Reset();

		if (EnterBlendTime > 0.0f)
		{
			Rig->EnterTransitions.Add(MakeSmoothTransition(Rig, EnterBlendTime));
		}
		else if (FMath::IsNearlyZero(EnterBlendTime))
		{
			Rig->EnterTransitions.Add(MakePopTransition(Rig));
		}

		if (ExitBlendTime > 0.0f)
		{
			Rig->ExitTransitions.Add(MakeSmoothTransition(Rig, ExitBlendTime));
		}
		else if (FMath::IsNearlyZero(ExitBlendTime))
		{
			Rig->ExitTransitions.Add(MakePopTransition(Rig));
		}
	}

	bool SetFloatCameraParamProperty(UObject* Target, FName PropertyName, float Value)
	{
		if (!Target)
		{
			return false;
		}

		if (FStructProperty* StructProp = FindFProperty<FStructProperty>(Target->GetClass(), PropertyName))
		{
			if (FFloatCameraParameter* Param = StructProp->ContainerPtrToValuePtr<FFloatCameraParameter>(Target))
			{
				Param->Value = Value;
				return true;
			}
		}
		return false;
	}

	bool SetPerlinNoiseProperty(UObject* Target, FName PropertyName, float Amplitude, float Frequency)
	{
		if (!Target)
		{
			return false;
		}

		if (FStructProperty* StructProp = FindFProperty<FStructProperty>(Target->GetClass(), PropertyName))
		{
			if (FPerlinNoiseData* Data = StructProp->ContainerPtrToValuePtr<FPerlinNoiseData>(Target))
			{
				Data->Amplitude = Amplitude;
				Data->Frequency = Frequency;
				return true;
			}
		}
		return false;
	}
#endif // WITH_EDITOR
}

FCameraVariableBindingTable UCameraAssetAuthoringLibrary::PopulateDefaultVariableCollection(UCameraVariableCollection* VariableCollection)
{
	FCameraVariableBindingTable Bindings;
#if WITH_EDITOR
	if (!VariableCollection)
	{
		return Bindings;
	}

	VariableCollection->Modify();

	Bindings.SpeedRatio = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_SpeedRatio"), TEXT("SpeedRatio"));
	Bindings.TargetADSAlpha = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_TargetADSAlpha"), TEXT("TargetADSAlpha"));
	Bindings.SmoothedADSAlpha = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_SmoothedADSAlpha"), TEXT("SmoothedADSAlpha"));
	Bindings.TargetCrouchOffsetZ = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_TargetCrouchOffsetZ"), TEXT("TargetCrouchOffsetZ"));
	Bindings.SmoothedCrouchOffsetZ = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_SmoothedCrouchOffsetZ"), TEXT("SmoothedCrouchOffsetZ"));
	Bindings.WallGrindSide = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_WallGrindSide"), TEXT("WallGrindSide"));
	Bindings.ShotElapsedTime = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_ShotElapsedTime"), TEXT("ShotElapsedTime"));
	Bindings.ShotScalarParam = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_ShotScalarParam"), TEXT("ShotScalarParam"));
	Bindings.FocusTargetLocation = FindOrCreateCameraVariable<UVector3dCameraVariable>(VariableCollection, TEXT("Var_FocusTargetLocation"), TEXT("FocusTargetLocation"));
	Bindings.HasFocusTarget = FindOrCreateCameraVariable<UBooleanCameraVariable>(VariableCollection, TEXT("Var_HasFocusTarget"), TEXT("HasFocusTarget"));
	Bindings.IsFirstPerson = FindOrCreateCameraVariable<UBooleanCameraVariable>(VariableCollection, TEXT("Var_IsFirstPerson"), TEXT("IsFirstPerson"));
	Bindings.SpectatorOrbitDistance = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_SpectatorOrbitDistance"), TEXT("SpectatorOrbitDistance"));
	Bindings.SpectatorFreeCamFOV = FindOrCreateCameraVariable<UDoubleCameraVariable>(VariableCollection, TEXT("Var_SpectatorFreeCamFOV"), TEXT("SpectatorFreeCamFOV"));

	if (UDoubleCameraVariable* OrbitDistVar = Cast<UDoubleCameraVariable>(Bindings.SpectatorOrbitDistance))
	{
		OrbitDistVar->DefaultValue = 380.0;
	}
	if (UDoubleCameraVariable* FreeCamFovVar = Cast<UDoubleCameraVariable>(Bindings.SpectatorFreeCamFOV))
	{
		FreeCamFovVar->DefaultValue = 90.0;
	}

	VariableCollection->MarkPackageDirty();
#endif
	return Bindings;
}

bool UCameraAssetAuthoringLibrary::ConfigureFirstPersonRig(
	UCameraRigAsset* CameraRig,
	const FCameraVariableBindingTable& VariableBindings,
	FName HeadSocketName,
	FVector EyeOffset,
	float DefaultFOV,
	float FirstPersonFOV,
	float FirstPersonScale,
	float BlendTime)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	// 资产侧平滑变量节点（将目标 ADS / 蹲伏偏移平滑到输出变量）
	if (VariableBindings.TargetADSAlpha && VariableBindings.SmoothedADSAlpha)
	{
		UInterpolateCameraVariableNode* ADSInterp = CreateRigChildObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateADS"));
		ADSInterp->InputVariable = VariableBindings.TargetADSAlpha;
		ADSInterp->OutputVariable = VariableBindings.SmoothedADSAlpha;
		ADSInterp->InterpSpeed = 12.0f;
		RootArray->Children.Add(ADSInterp);
	}

	if (VariableBindings.TargetCrouchOffsetZ && VariableBindings.SmoothedCrouchOffsetZ)
	{
		UInterpolateCameraVariableNode* CrouchInterp = CreateRigChildObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateCrouch"));
		CrouchInterp->InputVariable = VariableBindings.TargetCrouchOffsetZ;
		CrouchInterp->OutputVariable = VariableBindings.SmoothedCrouchOffsetZ;
		CrouchInterp->InterpSpeed = 10.0f;
		RootArray->Children.Add(CrouchInterp);
	}

	UFirstPersonHeadCameraNode* HeadNode = CreateRigChildObject<UFirstPersonHeadCameraNode>(CameraRig, TEXT("FirstPersonHead"));
	HeadNode->HeadSocketName = HeadSocketName;
	HeadNode->EyeOffset = EyeOffset;
	HeadNode->bInheritHeadRotation = false;
	RootArray->Children.Add(HeadNode);

	UResolvedViewRotationCameraNode* RotationNode = CreateRigChildObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ResolvedViewRotation"));
	RotationNode->SpectatorRotationInterpSpeed = 18.0f;
	RotationNode->PitchMin = -85.0f;
	RotationNode->PitchMax = 85.0f;
	RotationNode->bApplyToCameraPose = true;
	RootArray->Children.Add(RotationNode);

	UFirstPersonCameraNode* FPNode = CreateRigChildObject<UFirstPersonCameraNode>(CameraRig, TEXT("FirstPersonRenderParams"));
	FPNode->EnableFirstPerson.Value = true;
	FPNode->bEnableFirstPersonFieldOfView = true;
	FPNode->FirstPersonFieldOfView.Value = FirstPersonFOV;
	FPNode->bEnableFirstPersonScale = true;
	FPNode->FirstPersonScale.Value = FirstPersonScale;
	RootArray->Children.Add(FPNode);

	UHeroLensCameraNode* LensNode = CreateRigChildObject<UHeroLensCameraNode>(CameraRig, TEXT("HeroLens"));
	LensNode->FieldOfView = DefaultFOV;
	LensNode->bApplyADSFieldOfView = true;
	RootArray->Children.Add(LensNode);

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, BlendTime, BlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureThirdPersonRig(
	UCameraRigAsset* CameraRig,
	const FCameraVariableBindingTable& VariableBindings,
	FVector BoomOffset,
	float DefaultFOV,
	float CollisionSphereRadius,
	float PositionDamping,
	float BlendTime)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	if (VariableBindings.TargetADSAlpha && VariableBindings.SmoothedADSAlpha)
	{
		UInterpolateCameraVariableNode* ADSInterp = CreateRigChildObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateADS"));
		ADSInterp->InputVariable = VariableBindings.TargetADSAlpha;
		ADSInterp->OutputVariable = VariableBindings.SmoothedADSAlpha;
		ADSInterp->InterpSpeed = 12.0f;
		RootArray->Children.Add(ADSInterp);
	}

	if (VariableBindings.TargetCrouchOffsetZ && VariableBindings.SmoothedCrouchOffsetZ)
	{
		UInterpolateCameraVariableNode* CrouchInterp = CreateRigChildObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateCrouch"));
		CrouchInterp->InputVariable = VariableBindings.TargetCrouchOffsetZ;
		CrouchInterp->OutputVariable = VariableBindings.SmoothedCrouchOffsetZ;
		CrouchInterp->InterpSpeed = 10.0f;
		RootArray->Children.Add(CrouchInterp);
	}

	UBoomArmCameraNode* BoomNode = CreateRigChildObject<UBoomArmCameraNode>(CameraRig, TEXT("ThirdPersonBoomArm"));
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = CreateRigChildObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ResolvedViewRotation"));
	InputNode->SpectatorRotationInterpSpeed = 16.0f;
	InputNode->PitchMin = -80.0f;
	InputNode->PitchMax = 80.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	UCollisionPushCameraNode* CollisionNode = CreateRigChildObject<UCollisionPushCameraNode>(CameraRig, TEXT("CollisionPush"));
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = CollisionSphereRadius;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenNode = CreateRigChildObject<UDampenPositionCameraNode>(CameraRig, TEXT("DampenPosition"));
		DampenNode->ForwardDampingFactor.Value = PositionDamping;
		DampenNode->LateralDampingFactor.Value = PositionDamping;
		DampenNode->VerticalDampingFactor.Value = PositionDamping * 0.8f;
		RootArray->Children.Add(DampenNode);
	}

	UHeroLensCameraNode* LensNode = CreateRigChildObject<UHeroLensCameraNode>(CameraRig, TEXT("HeroLens"));
	LensNode->FieldOfView = DefaultFOV;
	LensNode->bApplyADSFieldOfView = true;
	RootArray->Children.Add(LensNode);

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, BlendTime, BlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureSpectatorOrbitRig(
	UCameraRigAsset* CameraRig,
	FVector BoomOffset,
	float CollisionSphereRadius,
	float PositionDamping,
	float BlendTime)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	UBoomArmCameraNode* BoomNode = CreateRigChildObject<UBoomArmCameraNode>(CameraRig, TEXT("SpectatorOrbitBoom"));
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = CreateRigChildObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("SpectatorOrbitInput"));
	InputNode->SpectatorRotationInterpSpeed = 14.0f;
	InputNode->PitchMin = -80.0f;
	InputNode->PitchMax = 80.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	UCollisionPushCameraNode* CollisionNode = CreateRigChildObject<UCollisionPushCameraNode>(CameraRig, TEXT("SpectatorCollisionPush"));
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = CollisionSphereRadius;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenNode = CreateRigChildObject<UDampenPositionCameraNode>(CameraRig, TEXT("SpectatorDampenPosition"));
		DampenNode->ForwardDampingFactor.Value = PositionDamping;
		DampenNode->LateralDampingFactor.Value = PositionDamping;
		DampenNode->VerticalDampingFactor.Value = PositionDamping;
		RootArray->Children.Add(DampenNode);
	}

	UFieldOfViewCameraNode* FovNode = CreateRigChildObject<UFieldOfViewCameraNode>(CameraRig, TEXT("SpectatorFOV"));
	FovNode->FieldOfView.Value = 90.0f;
	RootArray->Children.Add(FovNode);

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, BlendTime, BlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureSpectatorFreeRig(
	UCameraRigAsset* CameraRig,
	float DefaultFOV,
	float PositionDamping,
	float RotationDamping,
	float BlendTime)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	// SpectatorPawn 默认未开启 bUseControllerRotationPitch/Yaw，须由旋转解析节点把 ControlRotation 写入相机姿态
	UResolvedViewRotationCameraNode* RotationNode = CreateRigChildObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("FreeCamRotation"));
	RotationNode->SpectatorRotationInterpSpeed = 0.0f;
	RotationNode->PitchMin = -89.0f;
	RotationNode->PitchMax = 89.0f;
	RotationNode->bApplyToCameraPose = true;
	RootArray->Children.Add(RotationNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenPos = CreateRigChildObject<UDampenPositionCameraNode>(CameraRig, TEXT("FreeCamDampenPosition"));
		DampenPos->ForwardDampingFactor.Value = PositionDamping;
		DampenPos->LateralDampingFactor.Value = PositionDamping;
		DampenPos->VerticalDampingFactor.Value = PositionDamping;
		RootArray->Children.Add(DampenPos);
	}

	if (RotationDamping > 0.0f)
	{
		UDampenRotationCameraNode* DampenRot = CreateRigChildObject<UDampenRotationCameraNode>(CameraRig, TEXT("FreeCamDampenRotation"));
		DampenRot->YawDampingFactor.Value = RotationDamping;
		DampenRot->PitchDampingFactor.Value = RotationDamping;
		DampenRot->RollDampingFactor.Value = RotationDamping;
		RootArray->Children.Add(DampenRot);
	}

	UFieldOfViewCameraNode* FovNode = CreateRigChildObject<UFieldOfViewCameraNode>(CameraRig, TEXT("FreeCamFOV"));
	FovNode->FieldOfView.Value = DefaultFOV;
	RootArray->Children.Add(FovNode);

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, BlendTime, BlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureModifierRig(
	UCameraRigAsset* CameraRig,
	FVector TranslationOffset,
	FRotator RotationOffset,
	float OverrideFOV,
	float EnterBlendTime,
	float ExitBlendTime,
	bool bEnablePostProcess,
	float VignetteIntensity,
	float ChromaticAberration)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	if (!TranslationOffset.IsNearlyZero() || !RotationOffset.IsNearlyZero())
	{
		UOffsetCameraNode* OffsetNode = CreateRigChildObject<UOffsetCameraNode>(CameraRig, TEXT("ModifierOffset"));
		OffsetNode->TranslationOffset.Value = TranslationOffset;
		OffsetNode->RotationOffset.Value = RotationOffset;
		OffsetNode->OffsetSpace = ECameraNodeSpace::CameraPose;
		RootArray->Children.Add(OffsetNode);
	}

	if (OverrideFOV > 1.0f)
	{
		UFieldOfViewCameraNode* FovNode = CreateRigChildObject<UFieldOfViewCameraNode>(CameraRig, TEXT("ModifierFOV"));
		FovNode->FieldOfView.Value = OverrideFOV;
		RootArray->Children.Add(FovNode);
	}

	if (bEnablePostProcess)
	{
		UPostProcessCameraNode* PPNode = CreateRigChildObject<UPostProcessCameraNode>(CameraRig, TEXT("ModifierPostProcess"));
		if (VignetteIntensity > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_VignetteIntensity = true;
			PPNode->PostProcessSettings.VignetteIntensity = VignetteIntensity;
		}
		if (ChromaticAberration > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_SceneFringeIntensity = true;
			PPNode->PostProcessSettings.SceneFringeIntensity = ChromaticAberration;
		}
		RootArray->Children.Add(PPNode);
	}

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, EnterBlendTime, ExitBlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureShotRig(
	UCameraRigAsset* CameraRig,
	FVector BoomOffset,
	FRotator RotationOffset,
	float FieldOfView,
	float PositionDamping,
	float EnterBlendTime,
	float ExitBlendTime,
	bool bEnablePostProcess,
	float VignetteIntensity,
	float ChromaticAberration)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	UBoomArmCameraNode* BoomNode = CreateRigChildObject<UBoomArmCameraNode>(CameraRig, TEXT("ShotBoomArm"));
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = CreateRigChildObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ShotRotationInput"));
	InputNode->SpectatorRotationInterpSpeed = 14.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	if (!RotationOffset.IsNearlyZero())
	{
		UOffsetCameraNode* OffsetNode = CreateRigChildObject<UOffsetCameraNode>(CameraRig, TEXT("ShotRotationOffset"));
		OffsetNode->RotationOffset.Value = RotationOffset;
		OffsetNode->OffsetSpace = ECameraNodeSpace::CameraPose;
		RootArray->Children.Add(OffsetNode);
	}

	UCollisionPushCameraNode* CollisionNode = CreateRigChildObject<UCollisionPushCameraNode>(CameraRig, TEXT("ShotCollisionPush"));
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = 12.0f;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenNode = CreateRigChildObject<UDampenPositionCameraNode>(CameraRig, TEXT("ShotDampenPosition"));
		DampenNode->ForwardDampingFactor.Value = PositionDamping;
		DampenNode->LateralDampingFactor.Value = PositionDamping;
		DampenNode->VerticalDampingFactor.Value = PositionDamping;
		RootArray->Children.Add(DampenNode);
	}

	UFieldOfViewCameraNode* FovNode = CreateRigChildObject<UFieldOfViewCameraNode>(CameraRig, TEXT("ShotFOV"));
	FovNode->FieldOfView.Value = FieldOfView;
	RootArray->Children.Add(FovNode);

	if (bEnablePostProcess)
	{
		UPostProcessCameraNode* PPNode = CreateRigChildObject<UPostProcessCameraNode>(CameraRig, TEXT("ShotPostProcess"));
		if (VignetteIntensity > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_VignetteIntensity = true;
			PPNode->PostProcessSettings.VignetteIntensity = VignetteIntensity;
		}
		if (ChromaticAberration > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_SceneFringeIntensity = true;
			PPNode->PostProcessSettings.SceneFringeIntensity = ChromaticAberration;
		}
		RootArray->Children.Add(PPNode);
	}

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, EnterBlendTime, ExitBlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureDirectedShotRig(
	UCameraRigAsset* CameraRig,
	FVector          LocalCameraOffset,
	FVector          LookAtOffset,
	float            TargetBlendAlpha,
	float            DutchRollDegrees,
	bool             bMirrorLateralByShotScalar,
	float            FieldOfView,
	float            CollisionProbeRadius,
	float            EnterBlendTime,
	float            ExitBlendTime,
	bool             bEnablePostProcess,
	float            VignetteIntensity,
	float            ChromaticAberration,
	FName            AnchorSocketName,
	float            NearClippingPlane)
{
#if WITH_EDITOR
	if (!CameraRig)
	{
		return false;
	}

	CameraRig->Modify();

	UArrayCameraNode* RootArray = CreateRigChildObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"));

	UDirectedShotCameraNode* DirectedNode = CreateRigChildObject<UDirectedShotCameraNode>(CameraRig, TEXT("DirectedShotPose"));
	DirectedNode->LocalCameraOffset = LocalCameraOffset;
	DirectedNode->LookAtOffset = LookAtOffset;
	DirectedNode->TargetBlendAlpha = FMath::Clamp(TargetBlendAlpha, 0.0f, 1.0f);
	DirectedNode->DutchRollDegrees = DutchRollDegrees;
	DirectedNode->bMirrorLateralByShotScalar = bMirrorLateralByShotScalar;
	DirectedNode->CollisionProbeRadius = FMath::Max(CollisionProbeRadius, 0.0f);
	DirectedNode->AnchorSocketName = AnchorSocketName;
	DirectedNode->NearClippingPlane = NearClippingPlane;
	RootArray->Children.Add(DirectedNode);

	UFieldOfViewCameraNode* FovNode = CreateRigChildObject<UFieldOfViewCameraNode>(CameraRig, TEXT("ShotFOV"));
	FovNode->FieldOfView.Value = FieldOfView;
	RootArray->Children.Add(FovNode);

	if (bEnablePostProcess)
	{
		UPostProcessCameraNode* PPNode = CreateRigChildObject<UPostProcessCameraNode>(CameraRig, TEXT("ShotPostProcess"));
		if (VignetteIntensity > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_VignetteIntensity = true;
			PPNode->PostProcessSettings.VignetteIntensity = VignetteIntensity;
		}
		if (ChromaticAberration > 0.0f)
		{
			PPNode->PostProcessSettings.bOverride_SceneFringeIntensity = true;
			PPNode->PostProcessSettings.SceneFringeIntensity = ChromaticAberration;
		}
		RootArray->Children.Add(PPNode);
	}

	CameraRig->RootNode = RootArray;
	ApplySmoothTransitions(CameraRig, EnterBlendTime, ExitBlendTime);
	CameraRig->BuildCameraRig();
	CameraRig->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigurePerlinShakeAsset(
	UCameraShakeAsset* ShakeAsset,
	float Duration,
	float EaseInTime,
	float EaseOutTime,
	FVector LocationAmplitude,
	float LocationFrequency,
	FRotator RotationAmplitude,
	float RotationFrequency)
{
#if WITH_EDITOR
	if (!ShakeAsset)
	{
		return false;
	}

	UClass* EnvelopeClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayCameras.EnvelopeShakeCameraNode"));
	UClass* CompositeClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayCameras.CompositeShakeCameraNode"));
	UClass* PerlinLocClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayCameras.PerlinNoiseLocationShakeCameraNode"));
	UClass* PerlinRotClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayCameras.PerlinNoiseRotationShakeCameraNode"));
	if (!EnvelopeClass || !CompositeClass || !PerlinLocClass || !PerlinRotClass)
	{
		UE_LOGF(LogYanCamera, Warning, "CameraAssetAuthoringLibrary 找不到 GameplayCameras 震屏节点类");
		return false;
	}

	ShakeAsset->Modify();

	UShakeCameraNode* EnvelopeNode = CreateRigChildObject<UShakeCameraNode>(ShakeAsset, TEXT("Envelope"), EnvelopeClass);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("TotalTime"), Duration);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("EaseInTime"), EaseInTime);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("EaseOutTime"), EaseOutTime);

	UShakeCameraNode* CompositeNode = CreateRigChildObject<UShakeCameraNode>(ShakeAsset, TEXT("CompositeShake"), CompositeClass);

	UShakeCameraNode* LocNode = CreateRigChildObject<UShakeCameraNode>(ShakeAsset, TEXT("LocationNoise"), PerlinLocClass);
	SetPerlinNoiseProperty(LocNode, TEXT("X"), static_cast<float>(LocationAmplitude.X), LocationFrequency);
	SetPerlinNoiseProperty(LocNode, TEXT("Y"), static_cast<float>(LocationAmplitude.Y), LocationFrequency);
	SetPerlinNoiseProperty(LocNode, TEXT("Z"), static_cast<float>(LocationAmplitude.Z), LocationFrequency);

	UShakeCameraNode* RotNode = CreateRigChildObject<UShakeCameraNode>(ShakeAsset, TEXT("RotationNoise"), PerlinRotClass);
	SetPerlinNoiseProperty(RotNode, TEXT("Pitch"), static_cast<float>(RotationAmplitude.Pitch), RotationFrequency);
	SetPerlinNoiseProperty(RotNode, TEXT("Yaw"), static_cast<float>(RotationAmplitude.Yaw), RotationFrequency);
	SetPerlinNoiseProperty(RotNode, TEXT("Roll"), static_cast<float>(RotationAmplitude.Roll), RotationFrequency);

	if (FArrayProperty* ShakesProp = FindFProperty<FArrayProperty>(CompositeClass, TEXT("Shakes")))
	{
		TArray<TObjectPtr<UShakeCameraNode>>* ShakesArray = ShakesProp->ContainerPtrToValuePtr<TArray<TObjectPtr<UShakeCameraNode>>>(CompositeNode);
		if (ShakesArray)
		{
			ShakesArray->Add(LocNode);
			ShakesArray->Add(RotNode);
		}
	}

	if (FObjectProperty* InnerShakeProp = FindFProperty<FObjectProperty>(EnvelopeClass, TEXT("Shake")))
	{
		InnerShakeProp->SetObjectPropertyValue_InContainer(EnvelopeNode, CompositeNode);
	}

	ShakeAsset->RootNode = EnvelopeNode;
	ShakeAsset->BuildCameraShake();
	ShakeAsset->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureHeroCameraAsset(
	UCameraAsset* CameraAsset,
	UCameraRigAsset* FirstPersonRig,
	UCameraRigAsset* ThirdPersonRig,
	UCameraRigAsset* SpectatorOrbitRig,
	UCameraCatalogDataAsset* CameraCatalog,
	float DefaultBlendTime)
{
#if WITH_EDITOR
	if (!CameraAsset)
	{
		return false;
	}

	CameraAsset->Modify();

	UHeroCameraDirector* Director = CreateRigChildObject<UHeroCameraDirector>(CameraAsset, TEXT("HeroCameraDirector"));
	Director->FirstPersonRig = FirstPersonRig;
	Director->ThirdPersonRig = ThirdPersonRig;
	Director->SpectatorOrbitRig = SpectatorOrbitRig;
	Director->CameraCatalog = CameraCatalog;
	Director->bAllowProxyRedirect = true;

	CameraAsset->SetCameraDirector(Director);
	if (DefaultBlendTime > 0.0f && CameraAsset->GetEnterTransitions().IsEmpty())
	{
		CameraAsset->AddEnterTransition(MakeSmoothTransition(CameraAsset, DefaultBlendTime));
	}

	CameraAsset->BuildCamera();
	CameraAsset->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}

bool UCameraAssetAuthoringLibrary::ConfigureSingleRigCameraAsset(
	UCameraAsset* CameraAsset,
	UCameraRigAsset* CameraRig,
	float DefaultBlendTime)
{
#if WITH_EDITOR
	if (!CameraAsset)
	{
		return false;
	}

	CameraAsset->Modify();

	USingleCameraDirector* Director = CreateRigChildObject<USingleCameraDirector>(CameraAsset, TEXT("SingleCameraDirector"));
	Director->CameraRig = CameraRig;

	CameraAsset->SetCameraDirector(Director);
	if (DefaultBlendTime > 0.0f && CameraAsset->GetEnterTransitions().IsEmpty())
	{
		CameraAsset->AddEnterTransition(MakeSmoothTransition(CameraAsset, DefaultBlendTime));
	}

	CameraAsset->BuildCamera();
	CameraAsset->MarkPackageDirty();
	return true;
#else
	return false;
#endif
}
