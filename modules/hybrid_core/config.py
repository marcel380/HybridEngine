def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridFrameArena",
        "HybridJobGraph",
        "HybridAsyncPackReader",
        "HybridNativeReloadWatcher",
        "HybridLeakWatchdog",
        "HybridBudgetTracker",
        "HybridVisualRegression",
    ]


def get_doc_path():
    return "doc_classes"
