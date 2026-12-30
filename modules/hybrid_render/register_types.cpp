/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_memory_budget.h"
#include "hybrid_pool.h"
#include "hybrid_profiler_overlay.h"
#include "hybrid_texture_policy.h"

#ifndef _3D_DISABLED
#include "hybrid_decal_pool_3d.h"
#include "hybrid_light_lod_manager.h"
#include "hybrid_material_library.h"
#include "hybrid_outline.h"
#include "hybrid_post_fx_volume_3d.h"
#include "hybrid_toon_material.h"
#include "hybrid_vfx_3d.h"
#endif // _3D_DISABLED

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/message_queue.h"

static HybridMemoryBudget *hybrid_memory_budget_singleton = nullptr;
static HybridPool *hybrid_pool_singleton = nullptr;

void initialize_hybrid_render_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HybridMemoryBudget);
	GDREGISTER_CLASS(HybridPool);
	GDREGISTER_CLASS(HybridProfilerOverlay);
	GDREGISTER_CLASS(HybridTexturePolicy);

#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridToonMaterial);
	GDREGISTER_CLASS(HybridOutline);
	GDREGISTER_CLASS(HybridMaterialLibrary);
	GDREGISTER_CLASS(HybridLightLODManager);
	GDREGISTER_CLASS(HybridDecalPool3D);
	GDREGISTER_CLASS(HybridPostFXVolume3D);
	GDREGISTER_CLASS(HybridVFX3D);
#endif // _3D_DISABLED

	hybrid_memory_budget_singleton = memnew(HybridMemoryBudget);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridMemoryBudget", hybrid_memory_budget_singleton));

	hybrid_pool_singleton = memnew(HybridPool);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridPool", hybrid_pool_singleton));

	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->push_callable(callable_mp(hybrid_memory_budget_singleton, &HybridMemoryBudget::_on_deferred_init));
	}
}

void uninitialize_hybrid_render_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

#ifndef _3D_DISABLED
	HybridToonMaterial::cleanup_shared_shader();
	HybridOutline::cleanup_shared_shaders();
	HybridMaterialLibrary::cleanup_shared_shaders();
	HybridPostFXVolume3D::cleanup_shared_shader();
	HybridVFX3D::cleanup_shared_shaders();
#endif // _3D_DISABLED

	if (hybrid_pool_singleton) {
		hybrid_pool_singleton->clear_all();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridPool")) {
			Engine::get_singleton()->remove_singleton("HybridPool");
		}
		memdelete(hybrid_pool_singleton);
		hybrid_pool_singleton = nullptr;
	}

	if (hybrid_memory_budget_singleton) {
		hybrid_memory_budget_singleton->_disconnect_signals();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridMemoryBudget")) {
			Engine::get_singleton()->remove_singleton("HybridMemoryBudget");
		}
		memdelete(hybrid_memory_budget_singleton);
		hybrid_memory_budget_singleton = nullptr;
	}
}
