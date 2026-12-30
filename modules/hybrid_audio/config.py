def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        "HybridMusicDirector",
        "HybridAcousticEngine",
        "HybridReverbZone3D",
        "HybridSurfaceAudio",
        "HybridVoiceManager",
        "HybridSoundPool3D",
        "HybridAmbientSoundscape",
    ]


def get_doc_path():
    return "doc_classes"
