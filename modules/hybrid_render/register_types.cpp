/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_gpu_pipeline.h"
#include "hybrid_gpu_streaming.h"
#include "hybrid_memory_budget.h"
#include "hybrid_pool.h"
#include "hybrid_profiler_overlay.h"
#include "hybrid_texture_policy.h"

#ifndef _3D_DISABLED
#include "hybrid_decal_pool_3d.h"
#include "hybrid_gi_reflections.h"
#include "hybrid_gpu_culler.h"
#include "hybrid_light_lod_manager.h"
#include "hybrid_material_library.h"
#include "hybrid_meshlets.h"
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
static HybridShadowPageCache *hybrid_shadow_page_cache_singleton = nullptr;
static HybridVirtualTextureManager *hybrid_vt_manager_singleton = nullptr;
static HybridAsyncComputeScheduler *hybrid_async_compute_singleton = nullptr;
static HybridPSOCacheManager *hybrid_pso_cache_singleton = nullptr;
static HybridDeviceRecovery *hybrid_device_recovery_singleton = nullptr;

void initialize_hybrid_render_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HybridMemoryBudget);
	GDREGISTER_CLASS(HybridPool);
	GDREGISTER_CLASS(HybridProfilerOverlay);
	GDREGISTER_CLASS(HybridTexturePolicy);
	GDREGISTER_CLASS(HybridShadowPageCache);
	GDREGISTER_CLASS(HybridVirtualTextureManager);
	GDREGISTER_CLASS(HybridAsyncComputeScheduler);
	GDREGISTER_CLASS(HybridPSOCacheManager);
	GDREGISTER_CLASS(HybridDRSController);
	GDREGISTER_CLASS(HybridDeviceRecovery);

#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridToonMaterial);
	GDREGISTER_CLASS(HybridOutline);
	GDREGISTER_CLASS(HybridMaterialLibrary);
	GDREGISTER_CLASS(HybridLightLODManager);
	GDREGISTER_CLASS(HybridDecalPool3D);
	GDREGISTER_CLASS(HybridPostFXVolume3D);
	GDREGISTER_CLASS(HybridVFX3D);
	GDREGISTER_CLASS(HybridGPUCuller);
	GDREGISTER_CLASS(HybridMeshletBuilder);
	GDREGISTER_CLASS(HybridMeshletInstance3D);
	GDREGISTER_CLASS(HybridCrowdSkinning);
	GDREGISTER_CLASS(HybridSoftwareDDGI);
	GDREGISTER_CLASS(HybridReflectionBlender);
	GDREGISTER_CLASS(HybridFroxelFogController);
#endif // _3D_DISABLED

	hybrid_memory_budget_singleton = memnew(HybridMemoryBudget);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridMemoryBudget", hybrid_memory_budget_singleton));

	hybrid_pool_singleton = memnew(HybridPool);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridPool", hybrid_pool_singleton));

	hybrid_shadow_page_cache_singleton = memnew(HybridShadowPageCache);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridShadowPageCache", hybrid_shadow_page_cache_singleton));

	hybrid_vt_manager_singleton = memnew(HybridVirtualTextureManager);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridVirtualTextureManager", hybrid_vt_manager_singleton));

	hybrid_async_compute_singleton = memnew(HybridAsyncComputeScheduler);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridAsyncComputeScheduler", hybrid_async_compute_singleton));

	hybrid_pso_cache_singleton = memnew(HybridPSOCacheManager);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridPSOCacheManager", hybrid_pso_cache_singleton));

	hybrid_device_recovery_singleton = memnew(HybridDeviceRecovery);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridDeviceRecovery", hybrid_device_recovery_singleton));

	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->push_callable(callable_mp(hybrid_memory_budget_singleton, &HybridMemoryBudget::_on_deferred_init));
	}
}

void uninitialize_hybrid_render_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

#ifndef _3D_DISABLED
	ClassDB::cleanup_defaults();
	HybridToonMaterial::cleanup_shared_shader();
	HybridOutline::cleanup_shared_shaders();
	HybridMaterialLibrary::cleanup_shared_shaders();
	HybridPostFXVolume3D::cleanup_shared_shader();
	HybridVFX3D::cleanup_shared_shaders();
	HybridCrowdSkinning::cleanup_shared_shader();
#endif // _3D_DISABLED

	if (hybrid_device_recovery_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridDeviceRecovery")) {
			Engine::get_singleton()->remove_singleton("HybridDeviceRecovery");
		}
		memdelete(hybrid_device_recovery_singleton);
		hybrid_device_recovery_singleton = nullptr;
	}
	if (hybrid_pso_cache_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridPSOCacheManager")) {
			Engine::get_singleton()->remove_singleton("HybridPSOCacheManager");
		}
		memdelete(hybrid_pso_cache_singleton);
		hybrid_pso_cache_singleton = nullptr;
	}
	if (hybrid_async_compute_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridAsyncComputeScheduler")) {
			Engine::get_singleton()->remove_singleton("HybridAsyncComputeScheduler");
		}
		memdelete(hybrid_async_compute_singleton);
		hybrid_async_compute_singleton = nullptr;
	}
	if (hybrid_vt_manager_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridVirtualTextureManager")) {
			Engine::get_singleton()->remove_singleton("HybridVirtualTextureManager");
		}
		memdelete(hybrid_vt_manager_singleton);
		hybrid_vt_manager_singleton = nullptr;
	}
	if (hybrid_shadow_page_cache_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridShadowPageCache")) {
			Engine::get_singleton()->remove_singleton("HybridShadowPageCache");
		}
		memdelete(hybrid_shadow_page_cache_singleton);
		hybrid_shadow_page_cache_singleton = nullptr;
	}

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
