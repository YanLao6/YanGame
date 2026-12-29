using UnrealBuildTool;

public class ShinjukuShowdownEditor : ModuleRules
{
	public ShinjukuShowdownEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"RenderAssets",
				"DataValidation",
				"DataflowCore",
				"DataflowEngine",
				"DataflowNodes",
				"GeometryCollectionEngine",
				"GeometryCore",
				"MeshDescription",
				"StaticMeshDescription",
				"ShinjukuShowdownRuntime"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"UnrealEd",
				"AssetRegistry",
				"ChaosCore",
				"Chaos",
				"DynamicMesh",
				"MeshConversion",
				"MeshConversionEngineTypes",
				"PlanarCut",
				"Voronoi",
				"FractureEngine",
				"GeometryCollectionNodes"
			}
		);
	}
}
