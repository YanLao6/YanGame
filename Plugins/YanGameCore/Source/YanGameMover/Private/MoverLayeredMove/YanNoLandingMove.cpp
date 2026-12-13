#include "MoverLayeredMove/YanNoLandingMove.h"

#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"
#include "YanChaosMoverSimulation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanNoLandingMove)

FYanLayeredMove_NoLanding::FYanLayeredMove_NoLanding()
{
	DurationMs = 300.f;

	// 本 move 不产生速度，混合模式只对首帧的零向量生效，取叠加以免夺走当帧的其他提议
	MixMode = EMoveMixMode::AdditiveVelocity;
}

bool FYanLayeredMove_NoLanding::HasGameplayTag(FGameplayTag TagToFind, bool bExactMatch) const
{
	return bExactMatch ? TagToFind.MatchesTagExact(Mover_DisableLanding) : TagToFind.MatchesTag(Mover_DisableLanding);
}

void FYanLayeredMove_NoLanding::GetGameplayTags(FGameplayTagContainer& InOutTags) const
{
	InOutTags.AddTag(Mover_DisableLanding);
}

bool FYanLayeredMove_NoLanding::GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove)
{
	return GenerateMove_Async(StartState, TimeStep, SimBlackboard, OutProposedMove);
}

bool FYanLayeredMove_NoLanding::GenerateMove_Async(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove)
{
	// 未指定模式或首帧之后不再参与移动混合：滞空由 Mover.DisableLanding 标签维持，
	// 逐帧提交零向量只会平白让混合器把本 move 计入贡献
	if (ForceMovementMode.IsNone() || StartSimTimeMs < TimeStep.BaseSimTimeMs)
	{
		return false;
	}

	OutProposedMove.MixMode        = MixMode;
	OutProposedMove.LinearVelocity = FVector::ZeroVector;
	OutProposedMove.PreferredMode  = ForceMovementMode;

	return true;
}

FLayeredMoveBase* FYanLayeredMove_NoLanding::Clone() const
{
	return new FYanLayeredMove_NoLanding(*this);
}

void FYanLayeredMove_NoLanding::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	Ar << ForceMovementMode;
}

UScriptStruct* FYanLayeredMove_NoLanding::GetScriptStruct() const
{
	return FYanLayeredMove_NoLanding::StaticStruct();
}

FString FYanLayeredMove_NoLanding::ToSimpleString() const
{
	return FString::Printf(TEXT("NoLanding"));
}

void FYanLayeredMove_NoLanding::AddReferencedObjects(class FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}

bool FYanNoLandingEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	if (!ForceMovementMode.IsNone())
	{
		OutputState.MovementMode = ForceMovementMode;
	}

	if (DurationMs > 0.f)
	{
		TSharedPtr<FYanLayeredMove_NoLanding> Move = MakeShared<FYanLayeredMove_NoLanding>();
		Move->DurationMs                           = DurationMs;
		Move->ForceMovementMode                    = NAME_None;
		OutputState.LayeredMoves.QueueLayeredMove(Move);

		if (UYanChaosMoverSimulation* YanSim = Cast<UYanChaosMoverSimulation>(ApplyEffectParams.Simulation);
			YanSim && ApplyEffectParams.TimeStep != nullptr)
		{
			YanSim->ActivateImmediateLayeredMoveForCurrentTick(Move, *ApplyEffectParams.TimeStep);
		}
	}

	return true;
}

FInstantMovementEffect* FYanNoLandingEffect::Clone() const
{
	return new FYanNoLandingEffect(*this);
}

void FYanNoLandingEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	Ar << DurationMs;
	Ar << ForceMovementMode;
}

UScriptStruct* FYanNoLandingEffect::GetScriptStruct() const
{
	return FYanNoLandingEffect::StaticStruct();
}

FString FYanNoLandingEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("YanNoLandingEffect DurationMs=%.1f ForceMode=%s"), DurationMs, *ForceMovementMode.ToString());
}

void FYanNoLandingEffect::AddReferencedObjects(class FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}
