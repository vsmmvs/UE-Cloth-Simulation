// Copyright (c) 2026 vsmmvs. All Rights Reserved.

using UnrealBuildTool;

public class UCSBonesEditor : ModuleRules
{
	public UCSBonesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"UCSBones",
			"AnimGraph",
			"AnimGraphRuntime",
			"BlueprintGraph",
			"Json"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"KismetCompiler",
			"Kismet",
			"AssetRegistry",
			"RenderCore",
			"Persona",
			"AnimationBlueprintEditor",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"InputCore",
			"SkeletalMeshEditor",
			"ToolMenus",
			"AssetTools",
			"ContentBrowser",
			"PhysicsUtilities",
			"PhysicsAssetEditor",
			"SkeletonEditor"
		});
	}
}
