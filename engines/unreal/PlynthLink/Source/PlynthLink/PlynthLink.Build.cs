using UnrealBuildTool;

public class PlynthLink : ModuleRules
{
	public PlynthLink(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"RHI"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Json",
			"MeshDescription",
			"StaticMeshDescription",
			"PhysicsCore",
			"RenderCore",
			"UnrealEd",
			"AssetTools",
			"AssetRegistry",
			"DataValidation",
			"ImageWrapper",
			"MaterialEditor",
			"Sockets",
			"SourceControl",
			"UncontrolledChangelists",
			"Projects",
			"PythonScriptPlugin"
		});
	}
}
