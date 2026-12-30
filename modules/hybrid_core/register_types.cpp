/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_async_pack_reader.h"
#include "hybrid_dev_diagnostics.h"
#include "hybrid_frame_arena.h"
#include "hybrid_job_graph.h"
#include "hybrid_visual_regression.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

static HybridFrameArena *hybrid_frame_arena_singleton = nullptr;
static HybridAsyncPackReader *hybrid_async_pack_singleton = nullptr;
static HybridNativeReloadWatcher *hybrid_native_reload_singleton = nullptr;
static HybridLeakWatchdog *hybrid_leak_watchdog_singleton = nullptr;
static HybridBudgetTracker *hybrid_budget_tracker_singleton = nullptr;

void initialize_hybrid_core_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	GDREGISTER_CLASS(HybridFrameArena);
	GDREGISTER_CLASS(HybridJobGraph);
	GDREGISTER_CLASS(HybridAsyncPackReader);
	GDREGISTER_CLASS(HybridNativeReloadWatcher);
	GDREGISTER_CLASS(HybridLeakWatchdog);
	GDREGISTER_CLASS(HybridBudgetTracker);
	GDREGISTER_CLASS(HybridVisualRegression);

	hybrid_frame_arena_singleton = memnew(HybridFrameArena);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridFrameArena", hybrid_frame_arena_singleton));

	hybrid_async_pack_singleton = memnew(HybridAsyncPackReader);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridAsyncPackReader", hybrid_async_pack_singleton));

	hybrid_native_reload_singleton = memnew(HybridNativeReloadWatcher);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridNativeReloadWatcher", hybrid_native_reload_singleton));

	hybrid_leak_watchdog_singleton = memnew(HybridLeakWatchdog);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridLeakWatchdog", hybrid_leak_watchdog_singleton));

	hybrid_budget_tracker_singleton = memnew(HybridBudgetTracker);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridBudgetTracker", hybrid_budget_tracker_singleton));
}

void uninitialize_hybrid_core_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	if (hybrid_budget_tracker_singleton) {
		Engine::get_singleton()->remove_singleton("HybridBudgetTracker");
		memdelete(hybrid_budget_tracker_singleton);
		hybrid_budget_tracker_singleton = nullptr;
	}
	if (hybrid_leak_watchdog_singleton) {
		Engine::get_singleton()->remove_singleton("HybridLeakWatchdog");
		memdelete(hybrid_leak_watchdog_singleton);
		hybrid_leak_watchdog_singleton = nullptr;
	}
	if (hybrid_native_reload_singleton) {
		Engine::get_singleton()->remove_singleton("HybridNativeReloadWatcher");
		memdelete(hybrid_native_reload_singleton);
		hybrid_native_reload_singleton = nullptr;
	}
	if (hybrid_async_pack_singleton) {
		Engine::get_singleton()->remove_singleton("HybridAsyncPackReader");
		memdelete(hybrid_async_pack_singleton);
		hybrid_async_pack_singleton = nullptr;
	}
	if (hybrid_frame_arena_singleton) {
		Engine::get_singleton()->remove_singleton("HybridFrameArena");
		memdelete(hybrid_frame_arena_singleton);
		hybrid_frame_arena_singleton = nullptr;
	}
}
