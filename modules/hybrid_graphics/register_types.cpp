/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_graphics.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/message_queue.h"

static HybridGraphics *hybrid_graphics_singleton = nullptr;

static void _register_hybrid_project_settings() {
	// A. hybrid_engine/graphics/
	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/enabled"),
			false);

	GLOBAL_DEF_BASIC(
			PropertyInfo(
					Variant::INT,
					"hybrid_engine/graphics/preset",
					PROPERTY_HINT_ENUM,
					String::utf8("Personnalisé (Custom),Performance (RX 580 / Monde Ouvert Dense),Équilibré (1080p60 Recommandé),Ultra / Pseudo-RT (Haute Fidélité)")),
			HybridGraphics::PRESET_CUSTOM);

	GLOBAL_DEF_BASIC(
			PropertyInfo(
					Variant::INT,
					"hybrid_engine/graphics/ray_tracing_gi",
					PROPERTY_HINT_ENUM,
					String::utf8("Désactivé,IBL / Sondes (Léger),GI Temps Réel Logiciel (SDFGI + SSIL),GI Haute Précision (SDFGI Rebond Haut + SSIL + Full-Res),Auto (HW-RT si supporté sinon GI Temps Réel Logiciel)")),
			HybridGraphics::GI_DISABLED);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/detailed_shadows"),
			false);

	GLOBAL_DEF(
			PropertyInfo(
					Variant::INT,
					"hybrid_engine/graphics/shadow_quality",
					PROPERTY_HINT_ENUM,
					String::utf8("Standard (2K),Détaillé (4K),Cinématique (8K)")),
			HybridGraphics::SHADOW_DETAILED_4K);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/advanced_reflections"),
			false);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/volumetric_atmosphere"),
			false);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/cinematic_post_fx"),
			false);

	GLOBAL_DEF(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/override_world_environment"),
			false);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/auto_realistic_sky"),
			false);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/occlusion_and_lod_boost"),
			false);

	// B. hybrid_engine/physics/
	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/physics/enhanced_3d_physics"),
			false);

	GLOBAL_DEF(
			PropertyInfo(Variant::BOOL, "hybrid_engine/physics/physics_interpolation_3d"),
			false);
}

void initialize_hybrid_graphics_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	_register_hybrid_project_settings();

	GDREGISTER_CLASS(HybridGraphics);
	hybrid_graphics_singleton = memnew(HybridGraphics);
	Engine::get_singleton()->add_singleton(Engine::Singleton("HybridGraphics", hybrid_graphics_singleton));

	if (ProjectSettings::get_singleton()) {
		ProjectSettings::get_singleton()->connect(
				SNAME("settings_changed"),
				callable_mp(hybrid_graphics_singleton, &HybridGraphics::_on_project_settings_changed));
	}

	if (MessageQueue::get_singleton()) {
		MessageQueue::get_singleton()->push_callable(
				callable_mp(hybrid_graphics_singleton, &HybridGraphics::_on_deferred_init));
	}
}

void uninitialize_hybrid_graphics_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	if (hybrid_graphics_singleton) {
		hybrid_graphics_singleton->_disconnect_signals();
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridGraphics")) {
			Engine::get_singleton()->remove_singleton("HybridGraphics");
		}
		memdelete(hybrid_graphics_singleton);
		hybrid_graphics_singleton = nullptr;
	}
}
