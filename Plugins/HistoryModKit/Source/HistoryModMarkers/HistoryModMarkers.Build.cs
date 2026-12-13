using UnrealBuildTool;

public class HistoryModMarkers : ModuleRules
{
	public HistoryModMarkers(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "NavigationSystem" });
		PrivateDependencyModuleNames.AddRange(new string[] { "RenderCore", "Json" });
	}
}
