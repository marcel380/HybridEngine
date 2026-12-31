def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridActiveRagdoll3D",
        "HybridAnimLayers",
        "HybridCameraRig3D",
        "HybridCombatKit",
        "HybridCutsceneDirector",
        "HybridFacialController3D",
        "HybridFullBodyIK3D",
        "HybridHitbox3D",
        "HybridHurtbox3D",
        "HybridLocomotionController3D",
        "HybridMotionMatcher",
        "HybridRetargetPreset",
        "HybridSpringBone3D",
        "HybridSpringBoneManager",
        "HybridVRMImporter",
    ]


def get_doc_path():
    return "doc_classes"
