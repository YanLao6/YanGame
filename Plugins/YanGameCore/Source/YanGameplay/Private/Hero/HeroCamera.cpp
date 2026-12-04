#include "Hero/HeroCamera.h"

#include "Camera/CameraCatalogDataAsset.h"
#include "Camera/CameraStateComponent.h"
#include "Camera/GameplayCameraManager.h"
#include "Camera/PerspectiveVisualTarget.h"
#include "Components/ActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/BuiltInCameraVariables.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraNodeEvaluator.h"
#include "Core/CameraPose.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableTable.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Player/YanPlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeroCamera)

namespace UE::Cameras
{
namespace
{
	UWorld* OuterWorld(const UObject* Object)
	{
		if (!Object || Object->HasAllFlags(RF_ClassDefaultObject))
		{
			return nullptr;
		}
		for (UObject* Outer = Object->GetOuter(); Outer; Outer = Outer->GetOuter())
		{
			if (UWorld* World = Outer->GetWorld())
			{
				return World;
			}
		}
		return nullptr;
	}

	AActor* FindOwnerActor(UObject* Owner)
	{
		if (const UActorComponent* Component = Cast<UActorComponent>(Owner))
		{
			return Component->GetOwner();
		}
		return Cast<AActor>(Owner);
	}

	APawn* FindOwnerPawn(const FCameraEvaluationContext* Context)
	{
		return Cast<APawn>(FindOwnerActor(Context ? Context->GetOwner() : nullptr));
	}

	UCameraStateComponent* FindCameraState(const FCameraEvaluationContext* Context)
	{
		return UCameraStateComponent::FindCameraStateComponent(FindOwnerActor(Context ? Context->GetOwner() : nullptr));
	}

	UCameraRigAsset* ResolveProxyFromDirector(const UHeroCameraDirector* Director, const UCameraRigProxyAsset* Proxy)
	{
		if (!Director || !Director->bAllowProxyRedirect || !Proxy)
		{
			return nullptr;
		}

		for (const FCameraRigProxyRedirectTableEntry& Entry : Director->CameraRigProxyRedirectTable.Entries)
		{
			if (Entry.CameraRigProxy == Proxy && Entry.CameraRig)
			{
				return Entry.CameraRig.Get();
			}
		}

		return nullptr;
	}

	UCameraRigAsset* SelectRigForDirector(
		const UHeroCameraDirector* Director,
		const FCameraEvaluationContext* Context,
		UCameraRigProxyAsset*& OutFallbackProxy)
	{
		OutFallbackProxy = nullptr;
		if (!Director)
		{
			return nullptr;
		}

		const APawn* OwnerPawn = FindOwnerPawn(Context);
		const UCameraStateComponent* StateComp = FindCameraState(Context);
		const UCameraCatalogDataAsset* Catalog = Director->CameraCatalog
			? Director->CameraCatalog.Get()
			: (StateComp ? StateComp->GetCameraCatalog() : nullptr);

		// 1. 最高优先级 Main 层运镜覆盖（处决、大招、锁敌、死亡等）
		if (StateComp && Catalog)
		{
			FCameraShotEntry MainShot;
			if (StateComp->GetActiveMainShot(MainShot))
			{
				FCameraShotConfig ShotConfig;
				if (Catalog->FindShotConfig(MainShot.ShotTag, ShotConfig))
				{
					if (ShotConfig.CameraRigProxy)
					{
						if (UCameraRigAsset* Redirected = ResolveProxyFromDirector(Director, ShotConfig.CameraRigProxy))
						{
							return Redirected;
						}
						if (!ShotConfig.CameraRig)
						{
							OutFallbackProxy = ShotConfig.CameraRigProxy.Get();
							return nullptr;
						}
					}
					if (ShotConfig.CameraRig)
					{
						return ShotConfig.CameraRig.Get();
					}
				}
			}
		}

		// 2. 观战者处于 OrbitTarget 模式时切换至环绕 Rig
		if (const AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn))
		{
			if (ViewingManager->GetSpectatorViewMode() == ESpectatorViewMode::OrbitTarget)
			{
				if (Director->SpectatorOrbitRig)
				{
					return Director->SpectatorOrbitRig.Get();
				}
				if (Director->ThirdPersonRig)
				{
					return Director->ThirdPersonRig.Get();
				}
			}
		}

		// 3. 按本地观察视角选择基础 1P / 3P Rig（支持 Proxy 重定向）
		const ECameraPerspective LocalPerspective = StateComp
			? StateComp->GetLocalViewingPerspective()
			: ECameraPerspective::ThirdPerson;

		if (LocalPerspective == ECameraPerspective::FirstPerson)
		{
			if (UCameraRigAsset* Redirected = ResolveProxyFromDirector(Director, Director->FirstPersonRigProxy))
			{
				return Redirected;
			}
			if (Director->FirstPersonRig)
			{
				return Director->FirstPersonRig.Get();
			}
			if (Director->FirstPersonRigProxy)
			{
				OutFallbackProxy = Director->FirstPersonRigProxy.Get();
				return nullptr;
			}
			return Director->ThirdPersonRig.Get();
		}

		if (UCameraRigAsset* Redirected = ResolveProxyFromDirector(Director, Director->ThirdPersonRigProxy))
		{
			return Redirected;
		}
		if (Director->ThirdPersonRig)
		{
			return Director->ThirdPersonRig.Get();
		}
		if (Director->ThirdPersonRigProxy)
		{
			OutFallbackProxy = Director->ThirdPersonRigProxy.Get();
			return nullptr;
		}
		return Director->FirstPersonRig.Get();
	}

	UCameraRigAsset* SelectBasicRig(const UCameraStateComponent* StateComp, UCameraRigAsset* FirstPersonRig, UCameraRigAsset* ThirdPersonRig)
	{
		const bool bThirdPerson = !StateComp || StateComp->GetLocalViewingPerspective() == ECameraPerspective::ThirdPerson;
		if (bThirdPerson && ThirdPersonRig)
		{
			return ThirdPersonRig;
		}
		return FirstPersonRig ? FirstPersonRig : ThirdPersonRig;
	}

	void ApplyLens(FCameraPose& Pose, const UCameraStateComponent* StateComp, float FieldOfView, bool bApplyADSFieldOfView,
		bool bConstrainAspectRatio, float NearClippingPlane)
	{
		const float FOV = (bApplyADSFieldOfView && StateComp)
			? FMath::Lerp(FieldOfView, StateComp->ADSFieldOfView, StateComp->GetADSAlpha())
			: FieldOfView;
		Pose.SetFieldOfView(FOV);
		Pose.SetFocalLength(-1.0f);
		Pose.SetConstrainAspectRatio(bConstrainAspectRatio);
		if (NearClippingPlane > 0.0f)
		{
			Pose.SetNearClippingPlane(NearClippingPlane);
		}
	}

	void ApplyHead(FCameraPose& Pose, AActor* OwnerActor, FName HeadSocketName, const FVector& EyeOffset,
		bool bInheritHeadRotation, const FRotator& HeadRotationCorrection)
	{
		if (!IsValid(OwnerActor))
		{
			return;
		}

		const IPerspectiveVisualTarget* VisualTarget = Cast<IPerspectiveVisualTarget>(OwnerActor);
		const USkeletalMeshComponent* Mesh = VisualTarget ? VisualTarget->GetFirstPersonMesh() : nullptr;
		if (!Mesh)
		{
			Mesh = OwnerActor->FindComponentByClass<USkeletalMeshComponent>();
		}
		if (!Mesh)
		{
			return;
		}

		FName EffectiveSocket = HeadSocketName;
		if (EffectiveSocket.IsNone() && VisualTarget)
		{
			EffectiveSocket = VisualTarget->GetFirstPersonEyeSocketName();
		}

		static const FName FallbackHeadSocket(TEXT("head"));
		if ((EffectiveSocket.IsNone() || !Mesh->DoesSocketExist(EffectiveSocket)) && Mesh->DoesSocketExist(FallbackHeadSocket))
		{
			EffectiveSocket = FallbackHeadSocket;
		}

		if (EffectiveSocket.IsNone() || !Mesh->DoesSocketExist(EffectiveSocket))
		{
			const UCameraStateComponent* StateComp = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
			const double StanceOffsetZ = StateComp ? static_cast<double>(StateComp->GetStanceCameraOffsetZ()) : 0.0;
			const APawn* OwnerPawn = Cast<APawn>(OwnerActor);
			const FVector BaseEyeLocation = OwnerPawn ? OwnerPawn->GetPawnViewLocation() : OwnerActor->GetActorLocation();
			const FVector Position = BaseEyeLocation + OwnerActor->GetActorQuat().RotateVector(EyeOffset);
			Pose.SetLocation(Position + FVector(0.0, 0.0, StanceOffsetZ));
			return;
		}

		const FTransform Head = Mesh->GetSocketTransform(EffectiveSocket);
		Pose.SetLocation(Head.TransformPosition(EyeOffset));
		if (bInheritHeadRotation)
		{
			Pose.SetRotation((Head.GetRotation() * HeadRotationCorrection.Quaternion()).Rotator());
		}
	}

	bool ReadScalarVariable(const FCameraVariableTable& Table, const UCameraVariableAsset* VariableAsset, double& OutValue)
	{
		if (!VariableAsset)
		{
			return false;
		}

		switch (VariableAsset->GetVariableType())
		{
		case ECameraVariableType::Double:
			if (const UDoubleCameraVariable* DoubleVar = Cast<UDoubleCameraVariable>(VariableAsset))
			{
				OutValue = Table.GetValue<UDoubleCameraVariable>(DoubleVar);
				return true;
			}
			break;
		case ECameraVariableType::Float:
			if (const UFloatCameraVariable* FloatVar = Cast<UFloatCameraVariable>(VariableAsset))
			{
				OutValue = static_cast<double>(Table.GetValue<UFloatCameraVariable>(FloatVar));
				return true;
			}
			break;
		default:
			break;
		}
		return false;
	}

	void WriteScalarVariable(FCameraVariableTable& Table, const UCameraVariableAsset* VariableAsset, double Value)
	{
		if (!VariableAsset)
		{
			return;
		}

		switch (VariableAsset->GetVariableType())
		{
		case ECameraVariableType::Double:
			if (const UDoubleCameraVariable* DoubleVar = Cast<UDoubleCameraVariable>(VariableAsset))
			{
				Table.SetValue<UDoubleCameraVariable>(DoubleVar, Value, /*bCreateIfMissing=*/true);
			}
			break;
		case ECameraVariableType::Float:
			if (const UFloatCameraVariable* FloatVar = Cast<UFloatCameraVariable>(VariableAsset))
			{
				Table.SetValue<UFloatCameraVariable>(FloatVar, static_cast<float>(Value), /*bCreateIfMissing=*/true);
			}
			break;
		default:
			break;
		}
	}
}

class FHeroCameraDirectorEvaluator final : public FCameraDirectorEvaluator
{
	UE_DECLARE_CAMERA_DIRECTOR_EVALUATOR(YANGAMEPLAY_API, FHeroCameraDirectorEvaluator)

protected:
	//~Begin FCameraDirectorEvaluator Interface
	virtual void OnRun(const FCameraDirectorEvaluationParams& Params, FCameraDirectorEvaluationResult& OutResult) override
	{
		const UHeroCameraDirector* Director = GetCameraDirectorAs<UHeroCameraDirector>();
		const TSharedPtr<FCameraEvaluationContext> Context = GetEvaluationContext();
		if (!Director || !Context.IsValid())
		{
			return;
		}

		UCameraRigProxyAsset* FallbackProxy = nullptr;
		if (UCameraRigAsset* Rig = SelectRigForDirector(Director, Context.Get(), FallbackProxy))
		{
			OutResult.Add(Context, Rig);
		}
		else if (FallbackProxy)
		{
			OutResult.Add(Context, FallbackProxy);
		}
	}
	//~End FCameraDirectorEvaluator Interface
};

UE_DEFINE_CAMERA_DIRECTOR_EVALUATOR(FHeroCameraDirectorEvaluator)

class FResolvedViewRotationCameraNodeEvaluator final : public FInput2DCameraNodeEvaluator
{
	UE_DECLARE_CAMERA_NODE_EVALUATOR_EX(YANGAMEPLAY_API, FResolvedViewRotationCameraNodeEvaluator, FInput2DCameraNodeEvaluator)

protected:
	//~Begin FCameraNodeEvaluator Interface
	virtual void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& OutResult) override
	{
		const UResolvedViewRotationCameraNode* Node = GetCameraNodeAs<UResolvedViewRotationCameraNode>();
		const APawn* OwnerPawn = FindOwnerPawn(Params.EvaluationContext.Get());
		if (!Node || !OwnerPawn)
		{
			return;
		}

		FRotator TargetRotation = FRotator::ZeroRotator;
		bool bShouldSmooth = false;

		if (const AGameplayCameraManager* ViewingManager = AGameplayCameraManager::FindManagerViewingPawn(OwnerPawn);
			ViewingManager && ViewingManager->GetSpectatorViewMode() == ESpectatorViewMode::OrbitTarget)
		{
			TargetRotation = ViewingManager->GetSpectatorOrbitRotation();
		}
		else if (OwnerPawn->IsLocallyControlled())
		{
			TargetRotation = OwnerPawn->GetControlRotation();
		}
		else
		{
			if (const AYanPlayerState* OwnerPS = OwnerPawn->GetPlayerState<AYanPlayerState>())
			{
				TargetRotation = OwnerPS->GetReplicatedViewRotation();
			}
			else
			{
				TargetRotation = OwnerPawn->GetBaseAimRotation();
			}
			bShouldSmooth = true;
		}

		TargetRotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(TargetRotation.Pitch), Node->PitchMin, Node->PitchMax);
		TargetRotation.Yaw = FRotator::ClampAxis(TargetRotation.Yaw);
		TargetRotation.Roll = 0.0;

		if (!bHasInitializedRotation || !bShouldSmooth || Node->SpectatorRotationInterpSpeed <= 0.0f)
		{
			CurrentRotation = TargetRotation;
			bHasInitializedRotation = true;
		}
		else
		{
			CurrentRotation = FMath::RInterpTo(CurrentRotation, TargetRotation, Params.DeltaTime, Node->SpectatorRotationInterpSpeed);
			CurrentRotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(CurrentRotation.Pitch), Node->PitchMin, Node->PitchMax);
			CurrentRotation.Yaw = FRotator::ClampAxis(CurrentRotation.Yaw);
			CurrentRotation.Roll = 0.0;
		}

		InputValue = FVector2d(CurrentRotation.Yaw, CurrentRotation.Pitch);

		if (Node->bApplyToCameraPose)
		{
			OutResult.CameraPose.SetRotation(FRotator3d(CurrentRotation));
		}

		const FBuiltInCameraVariables& BuiltInVars = FBuiltInCameraVariables::Get();
		OutResult.VariableTable.SetValue<FVector2d>(BuiltInVars.YawPitchDefinition, InputValue, /*bCreateIfMissing=*/true);
	}

	virtual void OnSerialize(const FCameraNodeEvaluatorSerializeParams& Params, FArchive& Ar) override
	{
		Super::OnSerialize(Params, Ar);
		Ar << CurrentRotation;
		Ar << bHasInitializedRotation;
	}
	//~End FCameraNodeEvaluator Interface

private:
	FRotator CurrentRotation = FRotator::ZeroRotator;
	bool bHasInitializedRotation = false;
};

UE_DEFINE_CAMERA_NODE_EVALUATOR(FResolvedViewRotationCameraNodeEvaluator)

class FInterpolateCameraVariableNodeEvaluator final : public FCameraNodeEvaluator
{
	UE_DECLARE_CAMERA_NODE_EVALUATOR(YANGAMEPLAY_API, FInterpolateCameraVariableNodeEvaluator)

protected:
	//~Begin FCameraNodeEvaluator Interface
	virtual void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& OutResult) override
	{
		const UInterpolateCameraVariableNode* Node = GetCameraNodeAs<UInterpolateCameraVariableNode>();
		if (!Node || !Node->InputVariable || !Node->OutputVariable)
		{
			return;
		}

		double TargetValue = 0.0;
		if (!ReadScalarVariable(OutResult.VariableTable, Node->InputVariable, TargetValue))
		{
			return;
		}

		if (!bHasInitialized || Node->InterpSpeed <= 0.0f)
		{
			CurrentValue = TargetValue;
			bHasInitialized = true;
		}
		else
		{
			CurrentValue = FMath::FInterpTo(CurrentValue, TargetValue, static_cast<double>(Params.DeltaTime), static_cast<double>(Node->InterpSpeed));
		}

		WriteScalarVariable(OutResult.VariableTable, Node->OutputVariable, CurrentValue);
	}

	virtual void OnSerialize(const FCameraNodeEvaluatorSerializeParams& Params, FArchive& Ar) override
	{
		Ar << CurrentValue;
		Ar << bHasInitialized;
	}
	//~End FCameraNodeEvaluator Interface

private:
	double CurrentValue = 0.0;
	bool bHasInitialized = false;
};

UE_DEFINE_CAMERA_NODE_EVALUATOR(FInterpolateCameraVariableNodeEvaluator)

class FHeroLensCameraNodeEvaluator final : public FCameraNodeEvaluator
{
	UE_DECLARE_CAMERA_NODE_EVALUATOR(YANGAMEPLAY_API, FHeroLensCameraNodeEvaluator)

protected:
	//~Begin FCameraNodeEvaluator Interface
	virtual void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& OutResult) override
	{
		const UHeroLensCameraNode* Node = GetCameraNodeAs<UHeroLensCameraNode>();
		if (!Node)
		{
			return;
		}

		ApplyLens(OutResult.CameraPose, FindCameraState(Params.EvaluationContext.Get()), Node->FieldOfView,
			Node->bApplyADSFieldOfView, Node->bConstrainAspectRatio, Node->NearClippingPlane);
	}
	//~End FCameraNodeEvaluator Interface
};

UE_DEFINE_CAMERA_NODE_EVALUATOR(FHeroLensCameraNodeEvaluator)

class FFirstPersonHeadCameraNodeEvaluator final : public FCameraNodeEvaluator
{
	UE_DECLARE_CAMERA_NODE_EVALUATOR(YANGAMEPLAY_API, FFirstPersonHeadCameraNodeEvaluator)

protected:
	//~Begin FCameraNodeEvaluator Interface
	virtual void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& OutResult) override
	{
		const UFirstPersonHeadCameraNode* Node = GetCameraNodeAs<UFirstPersonHeadCameraNode>();
		if (!Node)
		{
			return;
		}

		ApplyHead(OutResult.CameraPose, FindOwnerActor(Params.EvaluationContext ? Params.EvaluationContext->GetOwner() : nullptr),
			Node->HeadSocketName, Node->EyeOffset, Node->bInheritHeadRotation, Node->HeadRotationCorrection);
	}
	//~End FCameraNodeEvaluator Interface
};

UE_DEFINE_CAMERA_NODE_EVALUATOR(FFirstPersonHeadCameraNodeEvaluator)
}

FCameraDirectorEvaluatorPtr UHeroCameraDirector::OnBuildEvaluator(FCameraDirectorEvaluatorBuilder& Builder) const
{
	return Builder.BuildEvaluator<UE::Cameras::FHeroCameraDirectorEvaluator>();
}

void UHeroCameraDirector::OnGatherRigUsageInfo(FCameraDirectorRigUsageInfo& UsageInfo) const
{
	if (FirstPersonRig)
	{
		UsageInfo.CameraRigs.AddUnique(FirstPersonRig.Get());
	}
	if (ThirdPersonRig)
	{
		UsageInfo.CameraRigs.AddUnique(ThirdPersonRig.Get());
	}
	if (SpectatorOrbitRig)
	{
		UsageInfo.CameraRigs.AddUnique(SpectatorOrbitRig.Get());
	}
	if (FirstPersonRigProxy)
	{
		UsageInfo.CameraRigProxies.AddUnique(FirstPersonRigProxy.Get());
	}
	if (ThirdPersonRigProxy)
	{
		UsageInfo.CameraRigProxies.AddUnique(ThirdPersonRigProxy.Get());
	}
	if (CameraCatalog)
	{
		CameraCatalog->GatherReferencedCameraRigs(UsageInfo.CameraRigs);
	}
}

FCameraNodeEvaluatorPtr UResolvedViewRotationCameraNode::OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const
{
	return Builder.BuildEvaluator<UE::Cameras::FResolvedViewRotationCameraNodeEvaluator>();
}

FCameraNodeEvaluatorPtr UInterpolateCameraVariableNode::OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const
{
	return Builder.BuildEvaluator<UE::Cameras::FInterpolateCameraVariableNodeEvaluator>();
}

FCameraNodeEvaluatorPtr UHeroLensCameraNode::OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const
{
	return Builder.BuildEvaluator<UE::Cameras::FHeroLensCameraNodeEvaluator>();
}

FCameraNodeEvaluatorPtr UFirstPersonHeadCameraNode::OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const
{
	return Builder.BuildEvaluator<UE::Cameras::FFirstPersonHeadCameraNodeEvaluator>();
}

void UCompatibleHeroCameraDirector::ProcessEvent(UFunction* Function, void* Parameters)
{
	if (Function && Function->GetFName() == TEXT("RunCameraDirector"))
	{
		const AActor* OwnerActor = FindEvaluationContextOwnerActor(AActor::StaticClass());
		const UCameraStateComponent* StateComp = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
		if (UCameraRigAsset* Rig = UE::Cameras::SelectBasicRig(StateComp, FirstPersonRig, ThirdPersonRig))
		{
			ActivateCameraRig(Rig);
		}
		return;
	}
	Super::ProcessEvent(Function, Parameters);
}

UWorld* UCompatibleHeroCameraDirector::GetWorld() const
{
	return UE::Cameras::OuterWorld(this);
}

void UCompatibleHeroLensNode::ProcessEvent(UFunction* Function, void* Parameters)
{
	if (Function && Function->GetFName() == TEXT("TickCameraNode"))
	{
		if (FCameraNodeEvaluationResult* Result = CameraData.GetResult())
		{
			const AActor* OwnerActor = UE::Cameras::FindOwnerActor(EvaluationContextOwner);
			UE::Cameras::ApplyLens(Result->CameraPose, UCameraStateComponent::FindCameraStateComponent(OwnerActor),
				FieldOfView, bApplyADSFieldOfView, bConstrainAspectRatio, NearClippingPlane);
		}
		return;
	}
	Super::ProcessEvent(Function, Parameters);
}

UWorld* UCompatibleHeroLensNode::GetWorld() const
{
	return UE::Cameras::OuterWorld(this);
}

void UCompatibleFirstPersonHeadNode::ProcessEvent(UFunction* Function, void* Parameters)
{
	if (Function && Function->GetFName() == TEXT("TickCameraNode"))
	{
		if (FCameraNodeEvaluationResult* Result = CameraData.GetResult())
		{
			UE::Cameras::ApplyHead(Result->CameraPose, UE::Cameras::FindOwnerActor(EvaluationContextOwner),
				HeadSocketName, EyeOffset, bInheritHeadRotation, HeadRotationCorrection);
		}
		return;
	}
	Super::ProcessEvent(Function, Parameters);
}

UWorld* UCompatibleFirstPersonHeadNode::GetWorld() const
{
	return UE::Cameras::OuterWorld(this);
}
