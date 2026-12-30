def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridCloth3D",
        "HybridDestructible3D",
        "HybridElementSystem",
        "HybridElementalBody",
        "HybridGravityVolume3D",
        "HybridPhysicsDebugger",
        "HybridRope3D",
        "HybridSmartCCD",
        "HybridVHACDHelper",
        "HybridVehicle3D",
    ]


def get_doc_path():
    return "doc_classes"
