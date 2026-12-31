/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_async_loader.h"
#include "hybrid_texture_budget_manager.h"
#include "hybrid_tick_scheduler.h"

#ifndef _3D_DISABLED
#include "hybrid_auto_batcher.h"
#include "hybrid_biome_volume_3d.h"
#include "hybrid_floating_origin_3d.h"
#include "hybrid_foliage_3d.h"
#include "hybrid_hlod_builder.h"
#include "hybrid_nav_streamer_3d.h"
#include "hybrid_octahedral_impostor.h"
#include "hybrid_shader_prewarmer.h"
#include "hybrid_sky_weather_3d.h"
#include "hybrid_spawner_zone_3d.h"
#include "hybrid_spline_3d.h"
#include "hybrid_terrain_3d.h"
#include "hybrid_volumetric_nav_3d.h"
#include "hybrid_voxel_cave_erosion.h"
#include "hybrid_weather_fx.h"
#include "hybrid_world_partitioner.h"
#include "hybrid_world_streamer_3d.h"
#endif // _3D_DISABLED

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/message_queue.h"

static HybridAsyncLoader *hybrid_async_loader_singleton = nullptr;
static HybridTextureBudgetManager *hybrid_texture_budget_singleton = nullptr;
static HybridTickScheduler *hybrid_tick_scheduler_singleton = nullptr;

void initialize_hybrid_world_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HybridAsyncLoader);
	GDREGISTER_CLASS(HybridTextureBudgetManager);
	GDREGISTER_CLASS(HybridTickScheduler);

#ifndef _3D_DISABLED
	GDREGISTER_CLASS(HybridFloatingOrigin3D);
	GDREGISTER_CLASS(HybridWorldStreamer3D);
	GDREGISTER_CLASS(HybridWorldPartitioner);
	GDREGISTER_CLASS(HybridShaderPrewarmer);
	GDREGISTER_CLASS(HybridTerrain3D);
	GDREGISTER_CLASS(HybridFoliage3D);
	GDREGISTER_CLASS(HybridAutoBatcher);
	GDREGISTER_CLASS(HybridHLODBuilder);
	GDREGISTER_CLASS(HybridOctahedralImpostor);
	GDREGISTER_CLASS(HybridBiomeVolume3D);
	GDREGISTER_CLASS(HybridSplineRoad3D);
	GDREGISTER_CLASS(HybridSplineRiver3D);
	GDREGISTER_CLASS(HybridSkyWeather3D);
	GDREGISTER_CLASS(HybridNavStreamer3D);
	GDREGISTER_CLASS(HybridVolumetricNav3D);
	GDREGISTER_CLASS(HybridSpawnerZone3D);
	GDREGISTER_CLASS(HybridVoxelCave3D);
	GDREGISTER_CLASS(HybridTerrainErosion);
	GDREGISTER_CLASS(HybridInteriorPortal3D);
	GDREGISTER_CLASS(HybridWeatherOcclusion);
	GDREGISTER_CLASS(HybridSurfaceWeatherFX);
#endif // _3D_DISABLED

	hybrid_async_loader_singleton = memnew(HybridAsyncLoader);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridAsyncLoader", hybrid_async_loader_singleton));

	hybrid_texture_budget_singleton = memnew(HybridTextureBudgetManager);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridTextureBudgetManager", hybrid_texture_budget_singleton));

	hybrid_tick_scheduler_singleton = memnew(HybridTickScheduler);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridTickScheduler", hybrid_tick_scheduler_singleton));

	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->push_callable(callable_mp(hybrid_async_loader_singleton, &HybridAsyncLoader::_on_deferred_init));
		MessageQueue::get_singleton()->push_callable(callable_mp(hybrid_texture_budget_singleton, &HybridTextureBudgetManager::_on_deferred_init));
		MessageQueue::get_singleton()->push_callable(callable_mp(hybrid_tick_scheduler_singleton, &HybridTickScheduler::_on_deferred_init));
	}
}

void uninitialize_hybrid_world_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	if (hybrid_tick_scheduler_singleton) {
		hybrid_tick_scheduler_singleton->_disconnect_signals();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridTickScheduler")) {
			Engine::get_singleton()->remove_singleton("HybridTickScheduler");
		}
		memdelete(hybrid_tick_scheduler_singleton);
		hybrid_tick_scheduler_singleton = nullptr;
	}

	if (hybrid_texture_budget_singleton) {
		hybrid_texture_budget_singleton->_disconnect_signals();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridTextureBudgetManager")) {
			Engine::get_singleton()->remove_singleton("HybridTextureBudgetManager");
		}
		memdelete(hybrid_texture_budget_singleton);
		hybrid_texture_budget_singleton = nullptr;
	}

	if (hybrid_async_loader_singleton) {
		hybrid_async_loader_singleton->_disconnect_signals();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridAsyncLoader")) {
			Engine::get_singleton()->remove_singleton("HybridAsyncLoader");
		}
		memdelete(hybrid_async_loader_singleton);
		hybrid_async_loader_singleton = nullptr;
	}
}
