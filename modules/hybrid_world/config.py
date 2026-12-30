def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridAsyncLoader",
        "HybridAutoBatcher",
        "HybridBiomeVolume3D",
        "HybridFloatingOrigin3D",
        "HybridFoliage3D",
        "HybridHLODBuilder",
        "HybridNavStreamer3D",
        "HybridOctahedralImpostor",
        "HybridShaderPrewarmer",
        "HybridSkyWeather3D",
        "HybridSpawnerZone3D",
        "HybridSplineRiver3D",
        "HybridSplineRoad3D",
        "HybridTerrain3D",
        "HybridTextureBudgetManager",
        "HybridTickScheduler",
        "HybridVolumetricNav3D",
        "HybridWorldPartitioner",
        "HybridWorldStreamer3D",
    ]


def get_doc_path():
    return "doc_classes"
