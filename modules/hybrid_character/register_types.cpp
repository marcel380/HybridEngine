/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#ifndef _3D_DISABLED
#include "hybrid_active_ragdoll_3d.h"
#include "hybrid_anim_advanced.h"
#include "hybrid_anim_layers.h"
#include "hybrid_camera_rig_3d.h"
#include "hybrid_combat_kit.h"
#include "hybrid_cutscene_director.h"
#include "hybrid_facial_controller_3d.h"
#include "hybrid_full_body_ik_3d.h"
#include "hybrid_locomotion_controller_3d.h"
#include "hybrid_motion_matcher.h"
#include "hybrid_retarget_preset.h"
#include "hybrid_spring_bone_3d.h"
#include "hybrid_vrm_importer.h"
#endif // _3D_DISABLED

#include "core/object/class_db.h"

void initialize_hybrid_character_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridVRMImporter);
	GDREGISTER_CLASS(HybridSpringBone3D);
	GDREGISTER_CLASS(HybridSpringBoneManager);
	GDREGISTER_CLASS(HybridRetargetPreset);
	GDREGISTER_CLASS(HybridFullBodyIK3D);
	GDREGISTER_CLASS(HybridMotionMatcher);
	GDREGISTER_CLASS(HybridFacialController3D);
	GDREGISTER_CLASS(HybridAnimLayers);
	GDREGISTER_CLASS(HybridActiveRagdoll3D);
	GDREGISTER_CLASS(HybridCameraRig3D);
	GDREGISTER_CLASS(HybridLocomotionController3D);
	GDREGISTER_CLASS(HybridHitbox3D);
	GDREGISTER_CLASS(HybridHurtbox3D);
	GDREGISTER_CLASS(HybridCombatKit);
	GDREGISTER_CLASS(HybridCutsceneDirector);
	GDREGISTER_CLASS(HybridRuntimeRetargeter);
	GDREGISTER_CLASS(HybridPoseCorrective3D);
	GDREGISTER_CLASS(HybridAnimCompressor);
	GDREGISTER_CLASS(HybridAnimStreamer);
#endif // _3D_DISABLED
}

void uninitialize_hybrid_character_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
}
