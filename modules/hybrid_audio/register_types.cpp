/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_acoustic_engine.h"
#include "hybrid_audio_systems.h"
#include "hybrid_music_director.h"

#include "core/object/class_db.h"

void initialize_hybrid_audio_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_CLASS(HybridMusicDirector);
	GDREGISTER_CLASS(HybridSurfaceAudio);
	GDREGISTER_CLASS(HybridVoiceManager);
	GDREGISTER_CLASS(HybridAmbientSoundscape);
#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridAcousticEngine);
	GDREGISTER_CLASS(HybridReverbZone3D);
	GDREGISTER_CLASS(HybridSoundPool3D);
#endif
}

void uninitialize_hybrid_audio_module(ModuleInitializationLevel p_level) {
	(void)p_level;
}
