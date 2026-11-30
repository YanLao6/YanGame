using UnrealBuildTool;

public class YanGameMover : ModuleRules
{
	public YanGameMover(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new[]
			{
				"Core",
				"CoreUObject",
				"ModularGameplayData",
				"Engine",
				"Mover",
				"ChaosMover",
				"MoverExamples",
				"GameplayTags",
				"ModularGameplay",
				"ModularGameplayAbilities",
				"YanGameAbility",
				"GameplayAbilities",
				"InputCore",
				"UMG",
				"ModularGameplayUI"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"Slate",
				"SlateCore",
				"GameFeatures",
				"NetCore",
				"ModularGameplayExperiences",
				"GameplayTasks",
				"EnhancedInput",
				"MotionWarping",
				"Niagara"
			}
		);

		// 编辑器内把 Pawn 模板上的 Mover 配置锁成只读，需要 PropertyEditor 的 EditConst 策略钩子
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("PropertyEditor");
		}

		SetupModulePhysicsSupport(Target);
	}
}
