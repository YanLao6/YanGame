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

	UCameraRigTransition* MakeSmoothTransition(UObject* Outer, float BlendTime)
	{
		UCameraRigTransition* Transition = NewObject<UCameraRigTransition>(Outer, NAME_None, RF_Transactional);
		USmoothBlendCameraNode* BlendNode = NewObject<USmoothBlendCameraNode>(Outer, NAME_None, RF_Transactional);
		BlendNode->SetDefaultBlendTime(FMath::Max(BlendTime, 0.01f));
		BlendNode->SetCameraBlendType(ESmoothCameraBlendType::SmoothStep);
		Transition->Blend = BlendNode;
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
		if (ExitBlendTime > 0.0f)
		{
			Rig->ExitTransitions.Add(MakeSmoothTransition(Rig, ExitBlendTime));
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	// 资产侧平滑变量节点（将目标 ADS / 蹲伏偏移平滑到输出变量）
	if (VariableBindings.TargetADSAlpha && VariableBindings.SmoothedADSAlpha)
	{
		UInterpolateCameraVariableNode* ADSInterp = NewObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateADS"), RF_Transactional);
		ADSInterp->InputVariable = VariableBindings.TargetADSAlpha;
		ADSInterp->OutputVariable = VariableBindings.SmoothedADSAlpha;
		ADSInterp->InterpSpeed = 12.0f;
		RootArray->Children.Add(ADSInterp);
	}

	if (VariableBindings.TargetCrouchOffsetZ && VariableBindings.SmoothedCrouchOffsetZ)
	{
		UInterpolateCameraVariableNode* CrouchInterp = NewObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateCrouch"), RF_Transactional);
		CrouchInterp->InputVariable = VariableBindings.TargetCrouchOffsetZ;
		CrouchInterp->OutputVariable = VariableBindings.SmoothedCrouchOffsetZ;
		CrouchInterp->InterpSpeed = 10.0f;
		RootArray->Children.Add(CrouchInterp);
	}

	UFirstPersonHeadCameraNode* HeadNode = NewObject<UFirstPersonHeadCameraNode>(CameraRig, TEXT("FirstPersonHead"), RF_Transactional);
	HeadNode->HeadSocketName = HeadSocketName;
	HeadNode->EyeOffset = EyeOffset;
	HeadNode->bInheritHeadRotation = false;
	RootArray->Children.Add(HeadNode);

	UResolvedViewRotationCameraNode* RotationNode = NewObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ResolvedViewRotation"), RF_Transactional);
	RotationNode->SpectatorRotationInterpSpeed = 18.0f;
	RotationNode->PitchMin = -85.0f;
	RotationNode->PitchMax = 85.0f;
	RotationNode->bApplyToCameraPose = true;
	RootArray->Children.Add(RotationNode);

	UFirstPersonCameraNode* FPNode = NewObject<UFirstPersonCameraNode>(CameraRig, TEXT("FirstPersonRenderParams"), RF_Transactional);
	FPNode->EnableFirstPerson.Value = true;
	FPNode->bEnableFirstPersonFieldOfView = true;
	FPNode->FirstPersonFieldOfView.Value = FirstPersonFOV;
	FPNode->bEnableFirstPersonScale = true;
	FPNode->FirstPersonScale.Value = FirstPersonScale;
	RootArray->Children.Add(FPNode);

	UHeroLensCameraNode* LensNode = NewObject<UHeroLensCameraNode>(CameraRig, TEXT("HeroLens"), RF_Transactional);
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	if (VariableBindings.TargetADSAlpha && VariableBindings.SmoothedADSAlpha)
	{
		UInterpolateCameraVariableNode* ADSInterp = NewObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateADS"), RF_Transactional);
		ADSInterp->InputVariable = VariableBindings.TargetADSAlpha;
		ADSInterp->OutputVariable = VariableBindings.SmoothedADSAlpha;
		ADSInterp->InterpSpeed = 12.0f;
		RootArray->Children.Add(ADSInterp);
	}

	if (VariableBindings.TargetCrouchOffsetZ && VariableBindings.SmoothedCrouchOffsetZ)
	{
		UInterpolateCameraVariableNode* CrouchInterp = NewObject<UInterpolateCameraVariableNode>(CameraRig, TEXT("InterpolateCrouch"), RF_Transactional);
		CrouchInterp->InputVariable = VariableBindings.TargetCrouchOffsetZ;
		CrouchInterp->OutputVariable = VariableBindings.SmoothedCrouchOffsetZ;
		CrouchInterp->InterpSpeed = 10.0f;
		RootArray->Children.Add(CrouchInterp);
	}

	UBoomArmCameraNode* BoomNode = NewObject<UBoomArmCameraNode>(CameraRig, TEXT("ThirdPersonBoomArm"), RF_Transactional);
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = NewObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ResolvedViewRotation"), RF_Transactional);
	InputNode->SpectatorRotationInterpSpeed = 16.0f;
	InputNode->PitchMin = -80.0f;
	InputNode->PitchMax = 80.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	UCollisionPushCameraNode* CollisionNode = NewObject<UCollisionPushCameraNode>(CameraRig, TEXT("CollisionPush"), RF_Transactional);
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = CollisionSphereRadius;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenNode = NewObject<UDampenPositionCameraNode>(CameraRig, TEXT("DampenPosition"), RF_Transactional);
		DampenNode->ForwardDampingFactor.Value = PositionDamping;
		DampenNode->LateralDampingFactor.Value = PositionDamping;
		DampenNode->VerticalDampingFactor.Value = PositionDamping * 0.8f;
		RootArray->Children.Add(DampenNode);
	}

	UHeroLensCameraNode* LensNode = NewObject<UHeroLensCameraNode>(CameraRig, TEXT("HeroLens"), RF_Transactional);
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	UBoomArmCameraNode* BoomNode = NewObject<UBoomArmCameraNode>(CameraRig, TEXT("SpectatorOrbitBoom"), RF_Transactional);
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = NewObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("SpectatorOrbitInput"), RF_Transactional);
	InputNode->SpectatorRotationInterpSpeed = 14.0f;
	InputNode->PitchMin = -80.0f;
	InputNode->PitchMax = 80.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	UCollisionPushCameraNode* CollisionNode = NewObject<UCollisionPushCameraNode>(CameraRig, TEXT("SpectatorCollisionPush"), RF_Transactional);
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = CollisionSphereRadius;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	UDampenPositionCameraNode* DampenNode = NewObject<UDampenPositionCameraNode>(CameraRig, TEXT("SpectatorDampenPosition"), RF_Transactional);
	DampenNode->ForwardDampingFactor.Value = PositionDamping;
	DampenNode->LateralDampingFactor.Value = PositionDamping;
	DampenNode->VerticalDampingFactor.Value = PositionDamping;
	RootArray->Children.Add(DampenNode);

	UFieldOfViewCameraNode* FovNode = NewObject<UFieldOfViewCameraNode>(CameraRig, TEXT("SpectatorFOV"), RF_Transactional);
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	UDampenPositionCameraNode* DampenPos = NewObject<UDampenPositionCameraNode>(CameraRig, TEXT("FreeCamDampenPosition"), RF_Transactional);
	DampenPos->ForwardDampingFactor.Value = PositionDamping;
	DampenPos->LateralDampingFactor.Value = PositionDamping;
	DampenPos->VerticalDampingFactor.Value = PositionDamping;
	RootArray->Children.Add(DampenPos);

	UDampenRotationCameraNode* DampenRot = NewObject<UDampenRotationCameraNode>(CameraRig, TEXT("FreeCamDampenRotation"), RF_Transactional);
	DampenRot->YawDampingFactor.Value = RotationDamping;
	DampenRot->PitchDampingFactor.Value = RotationDamping;
	DampenRot->RollDampingFactor.Value = RotationDamping;
	RootArray->Children.Add(DampenRot);

	UFieldOfViewCameraNode* FovNode = NewObject<UFieldOfViewCameraNode>(CameraRig, TEXT("FreeCamFOV"), RF_Transactional);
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	if (!TranslationOffset.IsNearlyZero() || !RotationOffset.IsNearlyZero())
	{
		UOffsetCameraNode* OffsetNode = NewObject<UOffsetCameraNode>(CameraRig, TEXT("ModifierOffset"), RF_Transactional);
		OffsetNode->TranslationOffset.Value = TranslationOffset;
		OffsetNode->RotationOffset.Value = RotationOffset;
		OffsetNode->OffsetSpace = ECameraNodeSpace::CameraPose;
		RootArray->Children.Add(OffsetNode);
	}

	if (OverrideFOV > 1.0f)
	{
		UFieldOfViewCameraNode* FovNode = NewObject<UFieldOfViewCameraNode>(CameraRig, TEXT("ModifierFOV"), RF_Transactional);
		FovNode->FieldOfView.Value = OverrideFOV;
		RootArray->Children.Add(FovNode);
	}

	if (bEnablePostProcess)
	{
		UPostProcessCameraNode* PPNode = NewObject<UPostProcessCameraNode>(CameraRig, TEXT("ModifierPostProcess"), RF_Transactional);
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

	UArrayCameraNode* RootArray = NewObject<UArrayCameraNode>(CameraRig, TEXT("RootSequence"), RF_Transactional);

	UBoomArmCameraNode* BoomNode = NewObject<UBoomArmCameraNode>(CameraRig, TEXT("ShotBoomArm"), RF_Transactional);
	BoomNode->IsEnabled.Value = true;
	BoomNode->BoomOffset.Value = BoomOffset;

	UResolvedViewRotationCameraNode* InputNode = NewObject<UResolvedViewRotationCameraNode>(CameraRig, TEXT("ShotRotationInput"), RF_Transactional);
	InputNode->SpectatorRotationInterpSpeed = 14.0f;
	InputNode->bApplyToCameraPose = false;
	BoomNode->InputSlot = InputNode;
	RootArray->Children.Add(BoomNode);

	if (!RotationOffset.IsNearlyZero())
	{
		UOffsetCameraNode* OffsetNode = NewObject<UOffsetCameraNode>(CameraRig, TEXT("ShotRotationOffset"), RF_Transactional);
		OffsetNode->RotationOffset.Value = RotationOffset;
		OffsetNode->OffsetSpace = ECameraNodeSpace::CameraPose;
		RootArray->Children.Add(OffsetNode);
	}

	UCollisionPushCameraNode* CollisionNode = NewObject<UCollisionPushCameraNode>(CameraRig, TEXT("ShotCollisionPush"), RF_Transactional);
	CollisionNode->SafePosition = ECollisionSafePosition::Pawn;
	CollisionNode->SafePositionOffset.Value = FVector(0.0, 0.0, 60.0);
	CollisionNode->CollisionSphereRadius.Value = 12.0f;
	CollisionNode->CollisionChannel = ECC_Camera;
	RootArray->Children.Add(CollisionNode);

	if (PositionDamping > 0.0f)
	{
		UDampenPositionCameraNode* DampenNode = NewObject<UDampenPositionCameraNode>(CameraRig, TEXT("ShotDampenPosition"), RF_Transactional);
		DampenNode->ForwardDampingFactor.Value = PositionDamping;
		DampenNode->LateralDampingFactor.Value = PositionDamping;
		DampenNode->VerticalDampingFactor.Value = PositionDamping;
		RootArray->Children.Add(DampenNode);
	}

	UFieldOfViewCameraNode* FovNode = NewObject<UFieldOfViewCameraNode>(CameraRig, TEXT("ShotFOV"), RF_Transactional);
	FovNode->FieldOfView.Value = FieldOfView;
	RootArray->Children.Add(FovNode);

	if (bEnablePostProcess)
	{
		UPostProcessCameraNode* PPNode = NewObject<UPostProcessCameraNode>(CameraRig, TEXT("ShotPostProcess"), RF_Transactional);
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

	UShakeCameraNode* EnvelopeNode = NewObject<UShakeCameraNode>(ShakeAsset, EnvelopeClass, TEXT("Envelope"), RF_Transactional);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("TotalTime"), Duration);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("EaseInTime"), EaseInTime);
	SetFloatCameraParamProperty(EnvelopeNode, TEXT("EaseOutTime"), EaseOutTime);

	UShakeCameraNode* CompositeNode = NewObject<UShakeCameraNode>(ShakeAsset, CompositeClass, TEXT("CompositeShake"), RF_Transactional);

	UShakeCameraNode* LocNode = NewObject<UShakeCameraNode>(ShakeAsset, PerlinLocClass, TEXT("LocationNoise"), RF_Transactional);
	SetPerlinNoiseProperty(LocNode, TEXT("X"), static_cast<float>(LocationAmplitude.X), LocationFrequency);
	SetPerlinNoiseProperty(LocNode, TEXT("Y"), static_cast<float>(LocationAmplitude.Y), LocationFrequency);
	SetPerlinNoiseProperty(LocNode, TEXT("Z"), static_cast<float>(LocationAmplitude.Z), LocationFrequency);

	UShakeCameraNode* RotNode = NewObject<UShakeCameraNode>(ShakeAsset, PerlinRotClass, TEXT("RotationNoise"), RF_Transactional);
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

	UHeroCameraDirector* Director = NewObject<UHeroCameraDirector>(CameraAsset, TEXT("HeroCameraDirector"), RF_Transactional);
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

	USingleCameraDirector* Director = NewObject<USingleCameraDirector>(CameraAsset, TEXT("SingleCameraDirector"), RF_Transactional);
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
