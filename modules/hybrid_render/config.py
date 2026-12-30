def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridDecalPool3D",
        "HybridLightLODManager",
        "HybridMaterialLibrary",
        "HybridMemoryBudget",
        "HybridOutline",
        "HybridPool",
        "HybridPostFXVolume3D",
        "HybridProfilerOverlay",
        "HybridTexturePolicy",
        "HybridToonMaterial",
        "HybridVFX3D",
    ]


def get_doc_path():
    return "doc_classes"
