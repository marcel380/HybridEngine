def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridDataTable",
        "HybridSaveSystem",
        "HybridDialogueGraph",
        "HybridDialogueRunner",
        "HybridQuestManager",
        "HybridAttributeSet",
        "HybridAbilitySystem",
        "HybridInventory",
        "HybridWorldMapSystem",
        "HybridCalendarSystem",
        "HybridEventBus",
        "HybridInputManager",
        "HybridLocalization",
        "HybridCoopSession",
        "HybridLootTable",
        "HybridShopInventory",
        "HybridEnemyWizard",
        "HybridLiveGameInspector",
        "HybridNetLocomotion",
        "HybridNetCombat",
        "HybridBitPacker",
        "HybridNetTransport",
        "HybridWorldDeltaSave",
        "HybridWorldDB",
        "HybridMatchReplay",
    ]


def get_doc_path():
    return "doc_classes"
