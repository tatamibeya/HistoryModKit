#include "HistoryModKitSettings.h"

UHistoryModKitSettings::UHistoryModKitSettings()
{
	// Defaults; Config/DefaultHistoryModKit.ini of the kit overrides them.
	AllowedLevelActorClasses = { TEXT("StaticMeshActor"), TEXT("Landscape"), TEXT("LandscapeStreamingProxy"), TEXT("InstancedFoliageActor"), TEXT("NavMeshBoundsVolume"), TEXT("NavModifierVolume"), TEXT("HistoryRoadNavSpline"), TEXT("HistoryBattlementCollision"),
		TEXT("RuntimeVirtualTextureVolume") }; // addendum 30: a runtime virtual texture works only with its volume
	AllowedAssetClasses = { TEXT("StaticMesh"), TEXT("SkeletalMesh"), TEXT("Material"), TEXT("MaterialInstanceConstant"), TEXT("Texture2D"),
		TEXT("World"), TEXT("MapBuildDataRegistry"), TEXT("PhysicalMaterial"), TEXT("Skeleton"), TEXT("AnimSequence"), TEXT("PhysicsAsset"),
		TEXT("LandscapeLayerInfoObject"),
		// Addendum 30 (owner's decision: allow them together). Module of each in UE 5.7: /Script/Engine unless noted.
		TEXT("MaterialFunction"), TEXT("MaterialFunctionMaterialLayer"), TEXT("MaterialFunctionMaterialLayerBlend"),
		TEXT("LandscapeGrassType") /* /Script/Landscape */, TEXT("MaterialParameterCollection"),
		TEXT("RuntimeVirtualTexture"), TEXT("VirtualTextureBuilder") /* streaming mips of a runtime virtual texture */,
		TEXT("TextureRenderTarget2D"), TEXT("TextureCube"), TEXT("Texture2DArray"), TEXT("VolumeTexture"),
		TEXT("FoliageType_InstancedStaticMesh") /* /Script/Foliage */, TEXT("SubsurfaceProfile") };
	AllowedModFileExtensions = { TEXT(".pak"), TEXT(".utoc"), TEXT(".ucas"), TEXT(".uplugin"), TEXT(".json"), TEXT(".png"), TEXT(".jpg"), TEXT(".glb"), TEXT(".ogg"), TEXT(".wav"), TEXT(".txt") };
}
