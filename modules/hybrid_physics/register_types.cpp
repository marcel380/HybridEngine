/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_element_system.h"

#ifndef _3D_DISABLED
#include "hybrid_cloth_rope_3d.h"
#include "hybrid_destructible_3d.h"
#include "hybrid_jolt_systems.h"
#include "hybrid_physics_tools.h"
#include "hybrid_shallow_water_3d.h"
#include "hybrid_vehicle_3d.h"
#include "hybrid_voronoi_fracture.h"
#endif // _3D_DISABLED

#include "core/config/engine.h"
#include "core/object/class_db.h"

static HybridElementSystem *hybrid_element_system_singleton = nullptr;

void initialize_hybrid_physics_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HybridElementSystem);

#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridElementalBody);
	GDREGISTER_CLASS(HybridDestructible3D);
	GDREGISTER_CLASS(HybridVehicle3D);
	GDREGISTER_CLASS(HybridCloth3D);
	GDREGISTER_CLASS(HybridRope3D);
	GDREGISTER_CLASS(HybridSmartCCD);
	GDREGISTER_CLASS(HybridGravityVolume3D);
	GDREGISTER_CLASS(HybridVHACDHelper);
	GDREGISTER_CLASS(HybridPhysicsDebugger);
	GDREGISTER_CLASS(HybridVoronoiFracturer);
	GDREGISTER_CLASS(HybridShallowWater3D);
	GDREGISTER_CLASS(HybridAsyncCollisionBuilder);
	GDREGISTER_CLASS(HybridPhysicsIslandManager);
	GDREGISTER_CLASS(HybridAdaptivePhysicsStepper);
	GDREGISTER_CLASS(HybridPhysicsRecorder);
#endif // _3D_DISABLED

	hybrid_element_system_singleton = memnew(HybridElementSystem);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridElementSystem", hybrid_element_system_singleton));
}

void uninitialize_hybrid_physics_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

#ifndef _3D_DISABLED
	HybridDestructible3D::cleanup_all_fragments();
#endif

	if (hybrid_element_system_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridElementSystem")) {
			Engine::get_singleton()->remove_singleton("HybridElementSystem");
		}
		memdelete(hybrid_element_system_singleton);
		hybrid_element_system_singleton = nullptr;
	}
}
