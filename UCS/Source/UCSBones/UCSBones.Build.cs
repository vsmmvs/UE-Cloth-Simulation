// Copyright (c) 2026 vsmmvs. All Rights Reserved.

using UnrealBuildTool;

public class UCSBones : ModuleRules
{
	public UCSBones(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"AnimGraphRuntime",
			"RenderCore"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"RHI",
			"Renderer"
		});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"DerivedDataCache",
				"MeshDescription",
				"SkeletalMeshDescription",
				"UnrealEd"
			});
			AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
		}
	}
}
