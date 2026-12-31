def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridAdaptivePhysicsStepper",
        "HybridAsyncCollisionBuilder",
        "HybridCloth3D",
        "HybridDestructible3D",
        "HybridElementSystem",
        "HybridElementalBody",
        "HybridGravityVolume3D",
        "HybridPhysicsDebugger",
        "HybridPhysicsIslandManager",
        "HybridPhysicsRecorder",
        "HybridRope3D",
        "HybridShallowWater3D",
        "HybridSmartCCD",
        "HybridVHACDHelper",
        "HybridVehicle3D",
        "HybridVoronoiFracturer",
    ]


def get_doc_path():
    return "doc_classes"
