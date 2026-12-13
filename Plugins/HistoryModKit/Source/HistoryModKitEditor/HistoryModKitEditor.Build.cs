using UnrealBuildTool;

public class HistoryModKitEditor : ModuleRules
{
	public HistoryModKitEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "HistoryModMarkers" });
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd", "Slate", "SlateCore", "ToolMenus", "LevelEditor", "EditorFramework",
			"Json", "JsonUtilities", "Projects", "AssetRegistry", "NavigationSystem",
			"MessageLog", "DeveloperSettings", "PluginUtils", "BSPUtils",
			"Landscape", "Foliage", "Navmesh", "AssetTools",
			"EditorWidgets", "ToolWidgets", "InputCore", "AppFramework", "DesktopPlatform",
			"PakFile", // addendum 28: read the MOD pak index (PK-FILE-OUTSIDE-MOD)
			"glTFRuntime" // addendum 34: preview and check the spot markers' Look (.glb), same loader as the game
		});
	}
}
