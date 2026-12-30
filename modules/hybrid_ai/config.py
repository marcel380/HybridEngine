def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridBehaviorTree",
        "HybridHSM",
        "HybridAISense3D",
        "HybridCrowdManager",
        "HybridNPCSchedule",
        "HybridSquadDirector",
        "HybridNavLink3D",
        "HybridUtilityAI",
        "HybridAIDebugger",
    ]


def get_doc_path():
    return "doc_classes"
