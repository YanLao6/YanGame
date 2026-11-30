using UnrealBuildTool;

public class YanGameCutting : ModuleRules
{
	public YanGameCutting(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"GameplayAbilities",
				"ModularGameplayAbilities",
				"GeometryCollectionEngine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Chaos",
				"ChaosSolverEngine",
				"FieldSystemEngine",
				"PlanarCut",
			}
		);
	}
}
