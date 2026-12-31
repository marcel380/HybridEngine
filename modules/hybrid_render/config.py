def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridAsyncComputeScheduler",
        "HybridCrowdSkinning",
        "HybridDecalPool3D",
        "HybridDeviceRecovery",
        "HybridDRSController",
        "HybridFroxelFogController",
        "HybridGPUCuller",
        "HybridLightLODManager",
        "HybridMaterialLibrary",
        "HybridMemoryBudget",
        "HybridMeshletBuilder",
        "HybridMeshletInstance3D",
        "HybridOutline",
        "HybridPool",
        "HybridPostFXVolume3D",
        "HybridProfilerOverlay",
        "HybridPSOCacheManager",
        "HybridReflectionBlender",
        "HybridShadowPageCache",
        "HybridSoftwareDDGI",
        "HybridTexturePolicy",
        "HybridToonMaterial",
        "HybridVFX3D",
        "HybridVirtualTextureManager",
    ]


def get_doc_path():
    return "doc_classes"
