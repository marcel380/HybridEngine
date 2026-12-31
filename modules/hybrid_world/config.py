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
        "HybridInteriorPortal3D",
        "HybridNavStreamer3D",
        "HybridOctahedralImpostor",
        "HybridShaderPrewarmer",
        "HybridSkyWeather3D",
        "HybridSpawnerZone3D",
        "HybridSplineRiver3D",
        "HybridSplineRoad3D",
        "HybridSurfaceWeatherFX",
        "HybridTerrain3D",
        "HybridTerrainErosion",
        "HybridTextureBudgetManager",
        "HybridTickScheduler",
        "HybridVolumetricNav3D",
        "HybridVoxelCave3D",
        "HybridWeatherOcclusion",
        "HybridWorldPartitioner",
        "HybridWorldStreamer3D",
    ]


def get_doc_path():
    return "doc_classes"
