#include "Hero/HeroCamera.h"

#include "Components/ActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraNodeEvaluator.h"
#include "Core/CameraPose.h"
#include "Core/CameraRigAsset.h"
#include "Engine/World.h"
#include "Hero/HeroPawn.h"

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

AHeroPawn* FindHeroFromOwner(UObject* Owner)
{
	if (const UActorComponent* Component = Cast<UActorComponent>(Owner))
	{
		return Cast<AHeroPawn>(Component->GetOwner());
	}
	return Cast<AHeroPawn>(Owner);
}

AHeroPawn* FindHero(const FCameraEvaluationContext* Context)
{
	return FindHeroFromOwner(Context ? Context->GetOwner() : nullptr);
}

UCameraRigAsset* SelectRig(const AHeroPawn* Hero, UCameraRigAsset* FirstPersonRig, UCameraRigAsset* ThirdPersonRig)
{
	return Hero && Hero->bThirdPerson && ThirdPersonRig ? ThirdPersonRig : FirstPersonRig;
}

void ApplyLens(FCameraPose& Pose, const AHeroPawn* Hero, float FieldOfView, bool bApplyADSFieldOfView,
	bool bConstrainAspectRatio, float NearClippingPlane)
{
	const float FOV = bApplyADSFieldOfView && Hero ? FMath::Lerp(FieldOfView, Hero->ADSFieldOfView, Hero->GetADSAlpha()) : FieldOfView;
	Pose.SetFieldOfView(FOV);
	Pose.SetFocalLength(-1.f);
	Pose.SetConstrainAspectRatio(bConstrainAspectRatio);
	if (NearClippingPlane > 0.f)
	{
		Pose.SetNearClippingPlane(NearClippingPlane);
	}
}

void ApplyHead(FCameraPose& Pose, const AHeroPawn* Hero, FName HeadSocketName, const FVector& EyeOffset,
	bool bInheritHeadRotation, const FRotator& HeadRotationCorrection)
{
	const USkeletalMeshComponent* Mesh = Hero ? Hero->FirstPersonMesh.Get() : nullptr;
	if (!Mesh)
	{
		return;
	}
	if (!Mesh->DoesSocketExist(HeadSocketName))
	{
		const FVector Position = Mesh->GetComponentTransform().TransformPosition(EyeOffset);
		Pose.SetLocation(Position + FVector(0.0, 0.0, Hero->GetStanceCameraOffsetZ()));
		return;
	}
	const FTransform Head = Mesh->GetSocketTransform(HeadSocketName);
	Pose.SetLocation(Head.TransformPosition(EyeOffset));
	if (bInheritHeadRotation)
	{
		Pose.SetRotation((Head.GetRotation() * HeadRotationCorrection.Quaternion()).Rotator());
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
		const AHeroPawn* Hero = FindHero(Context.Get());
		UCameraRigAsset* Rig = SelectRig(Hero, Director->FirstPersonRig, Director->ThirdPersonRig);
		if (Context && Rig)
		{
			OutResult.Add(Context, Rig);
		}
	}
	//~End FCameraDirectorEvaluator Interface
};

UE_DEFINE_CAMERA_DIRECTOR_EVALUATOR(FHeroCameraDirectorEvaluator)

class FHeroLensCameraNodeEvaluator final : public FCameraNodeEvaluator
{
	UE_DECLARE_CAMERA_NODE_EVALUATOR(YANGAMEPLAY_API, FHeroLensCameraNodeEvaluator)

protected:
	//~Begin FCameraNodeEvaluator Interface
	virtual void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& OutResult) override
	{
		const UHeroLensCameraNode* Node = GetCameraNodeAs<UHeroLensCameraNode>();
		ApplyLens(OutResult.CameraPose, FindHero(Params.EvaluationContext.Get()), Node->FieldOfView,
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
		ApplyHead(OutResult.CameraPose, FindHero(Params.EvaluationContext.Get()), Node->HeadSocketName,
			Node->EyeOffset, Node->bInheritHeadRotation, Node->HeadRotationCorrection);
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
		const AHeroPawn* Hero = Cast<AHeroPawn>(FindEvaluationContextOwnerActor(AHeroPawn::StaticClass()));
		if (UCameraRigAsset* Rig = UE::Cameras::SelectRig(Hero, FirstPersonRig, ThirdPersonRig))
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
			UE::Cameras::ApplyLens(Result->CameraPose, UE::Cameras::FindHeroFromOwner(EvaluationContextOwner),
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
			UE::Cameras::ApplyHead(Result->CameraPose, UE::Cameras::FindHeroFromOwner(EvaluationContextOwner),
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
