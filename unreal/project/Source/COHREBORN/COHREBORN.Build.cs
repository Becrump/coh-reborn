using UnrealBuildTool;

public class COHREBORN : ModuleRules
{
	public COHREBORN(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "PhysicsCore", "Json", "JsonUtilities", "ImageWrapper",
			"EnhancedInput", "InputCore", "AIModule", "NavigationSystem",
			"MoviePlayer", "Slate", "SlateCore", "UMG", "AssetRegistry", "ProceduralMeshComponent",
			"Sockets", "Networking", "ApplicationCore", "HTTP", "RHI",
			"LevelSequence", "MovieScene", "CustomizableObject", "HairStrandsCore", "IKRig"
		});
        // UPnP router port opening (CoHPortMapper), DXGI VRAM readout (CoHPerformance), native 3D file dialog (CoHCustomMeshLoader)
        if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.AddRange(new string[] { "ole32.lib", "oleaut32.lib", "dxgi.lib", "Comdlg32.lib" });
        if (Target.bBuildEditor) PrivateDependencyModuleNames.AddRange(new string[] {
            "PhysicsUtilities", "AssetRegistry", "UnrealEd", "CustomizableObjectEditor", "ImageCore",
            "MeshDescription", "StaticMeshDescription", "SkeletalMeshDescription",
            "MetaHumanCharacter", "MetaHumanCharacterEditor", "MetaHumanCharacterPalette"
        });
	}
}
