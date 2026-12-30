/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_core_systems.h"
#include "hybrid_data_table.h"
#include "hybrid_dialogue.h"
#include "hybrid_gas.h"
#include "hybrid_inventory.h"
#include "hybrid_quest_manager.h"
#include "hybrid_save_system.h"
#include "hybrid_world_map_calendar.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

static HybridSaveSystem *hybrid_save_singleton = nullptr;
static HybridEventBus *hybrid_event_bus_singleton = nullptr;
static HybridInputManager *hybrid_input_singleton = nullptr;
static HybridLocalization *hybrid_localization_singleton = nullptr;

void initialize_hybrid_gameplay_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_CLASS(HybridDataTable);
	GDREGISTER_CLASS(HybridSaveSystem);
	GDREGISTER_CLASS(HybridDialogueGraph);
	GDREGISTER_CLASS(HybridDialogueRunner);
	GDREGISTER_CLASS(HybridQuestManager);
	GDREGISTER_CLASS(HybridAttributeSet);
	GDREGISTER_CLASS(HybridAbilitySystem);
	GDREGISTER_CLASS(HybridInventory);
	GDREGISTER_CLASS(HybridWorldMapSystem);
	GDREGISTER_CLASS(HybridCalendarSystem);
	GDREGISTER_CLASS(HybridEventBus);
	GDREGISTER_CLASS(HybridInputManager);
	GDREGISTER_CLASS(HybridLocalization);
	GDREGISTER_CLASS(HybridCoopSession);

	hybrid_save_singleton = memnew(HybridSaveSystem);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridSaveSystem", hybrid_save_singleton));

	hybrid_event_bus_singleton = memnew(HybridEventBus);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridEventBus", hybrid_event_bus_singleton));

	hybrid_input_singleton = memnew(HybridInputManager);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridInputManager", hybrid_input_singleton));

	hybrid_localization_singleton = memnew(HybridLocalization);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridLocalization", hybrid_localization_singleton));
}

void uninitialize_hybrid_gameplay_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	if (hybrid_localization_singleton) {
		Engine::get_singleton()->remove_singleton("HybridLocalization");
		memdelete(hybrid_localization_singleton);
		hybrid_localization_singleton = nullptr;
	}
	if (hybrid_input_singleton) {
		Engine::get_singleton()->remove_singleton("HybridInputManager");
		memdelete(hybrid_input_singleton);
		hybrid_input_singleton = nullptr;
	}
	if (hybrid_event_bus_singleton) {
		Engine::get_singleton()->remove_singleton("HybridEventBus");
		memdelete(hybrid_event_bus_singleton);
		hybrid_event_bus_singleton = nullptr;
	}
	if (hybrid_save_singleton) {
		Engine::get_singleton()->remove_singleton("HybridSaveSystem");
		memdelete(hybrid_save_singleton);
		hybrid_save_singleton = nullptr;
	}
}
