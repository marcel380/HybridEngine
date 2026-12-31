/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_buoyancy_body_3d.h"
#include "hybrid_shore_sdf.h"
#include "hybrid_water_3d.h"
#include "hybrid_waterfall_3d.h"

#include "core/object/class_db.h"

void initialize_hybrid_water_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridWater3D);
	GDREGISTER_CLASS(HybridShoreSDF);
	GDREGISTER_CLASS(HybridWaterfall3D);
	GDREGISTER_CLASS(HybridBuoyancyBody3D);
#endif
}

void uninitialize_hybrid_water_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
#ifndef _3D_DISABLED
	HybridWaterfall3D::cleanup_shared_shader();
#endif
}
