/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_graphics.h"
#include "hybrid_upscaler_backend.h"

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

	GLOBAL_DEF_BASIC(
			PropertyInfo(
					Variant::INT,
					"hybrid_engine/graphics/upscaling_mode",
					PROPERTY_HINT_ENUM,
					String::utf8("Desactivado,FSR 2.2 Calidad (0.67x),FSR 2.2 Equilibrado (0.59x),FSR 2.2 Rendimiento (0.50x),FSR Ultra Rendimiento (0.33x)")),
			HybridGraphics::UPSCALING_OFF);

	GLOBAL_DEF(
			PropertyInfo(Variant::FLOAT, "hybrid_engine/graphics/upscaling_sharpness", PROPERTY_HINT_RANGE, "0.0,2.0,0.05"),
			0.25f);

	GLOBAL_DEF(
			PropertyInfo(
					Variant::INT,
					"hybrid_engine/graphics/upscaling_backend",
					PROPERTY_HINT_ENUM,
					String::utf8("Auto (FSR 2.2),FSR 1.0 (Espacial),FSR 2.2 (Temporal),XeSS (Interfaz Lista),DLSS (Interfaz Lista)")),
			HybridGraphics::BACKEND_AUTO_FSR2);

	GLOBAL_DEF(
			PropertyInfo(Variant::BOOL, "hybrid_engine/graphics/shadow_texel_snapping"),
			true);

	GLOBAL_DEF(
			PropertyInfo(Variant::FLOAT, "hybrid_engine/graphics/foliage_shadow_max_distance", PROPERTY_HINT_RANGE, "8.0,256.0,1.0,suffix:m"),
			45.0f);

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

	// C. hybrid_engine/world/ (Hybrid Engine 3.0 Open World)
	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::FLOAT, "hybrid_engine/world/floating_origin_threshold", PROPERTY_HINT_RANGE, "64.0,32768.0,64.0,suffix:m"),
			2048.0);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::FLOAT, "hybrid_engine/world/streamer_frame_budget_ms", PROPERTY_HINT_RANGE, "0.25,16.0,0.25,suffix:ms"),
			2.5);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::INT, "hybrid_engine/world/texture_vram_budget_mb", PROPERTY_HINT_RANGE, "512,32768,256,suffix:MB"),
			6144);

	GLOBAL_DEF_BASIC(
			PropertyInfo(Variant::BOOL, "hybrid_engine/world/volumetric_clouds_enabled"),
			false);

	GLOBAL_DEF(
			PropertyInfo(Variant::BOOL, "hybrid_engine/world/tick_scheduler_enabled"),
			true);
}

void initialize_hybrid_graphics_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}

	_register_hybrid_project_settings();

	GDREGISTER_CLASS(HybridUpscalerBackend);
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
