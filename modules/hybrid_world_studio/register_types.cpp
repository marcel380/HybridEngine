/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_world_baker.h"
#include "hybrid_world_blueprint.h"
#include "hybrid_world_ruleset.h"
#include "hybrid_world_stamps.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/texture_rect.h"
#include "scene/resources/image_texture.h"

// HybridWorldStudio Phase 1 MVP: Discrete native Godot EditorPlugin dock ("Mundo Gigante") preserving 100% EditorTheme.
class HybridWorldStudioPlugin : public EditorPlugin {
	GDCLASS(HybridWorldStudioPlugin, EditorPlugin);

private:
	VBoxContainer *dock = nullptr;
	OptionButton *size_option = nullptr;
	SpinBox *seed_spin = nullptr;
	OptionButton *biome_brush_option = nullptr;
	Label *status_label = nullptr;
	Ref<HybridWorldBlueprint> active_blueprint;
	Ref<HybridWorldRuleSet> active_ruleset;

	void _on_create_world() {
		if (active_blueprint.is_null()) {
			active_blueprint.instantiate();
		}
		if (active_ruleset.is_null()) {
			active_ruleset.instantiate();
		}
		static const int SIZES[4] = { 2048, 4096, 8192, 16384 };
		int idx = size_option ? CLAMP(size_option->get_selected(), 0, 3) : 1;
		int seed = seed_spin ? int(seed_spin->get_value()) : 4242;
		active_blueprint->configure_world(SIZES[idx], 128, seed, 0.0f);
		if (status_label) {
			status_label->set_text(vformat("Blueprint %dx%d m (%d chunks) ready.", SIZES[idx], SIZES[idx], active_blueprint->get_total_chunk_count()));
		}
	}

	void _on_paint_sample_biome() {
		if (active_blueprint.is_null()) {
			_on_create_world();
		}
		int bid = biome_brush_option ? CLAMP(biome_brush_option->get_selected(), 0, 3) : 1;
		active_blueprint->paint_biome_circle(Vector2(0.5f, 0.5f), 0.22f, bid);
		if (status_label) {
			status_label->set_text(vformat("Painted biome #%d (%d dirty chunks).", bid, active_blueprint->get_dirty_chunks().size()));
		}
	}

	void _on_bake_world() {
		if (active_blueprint.is_null()) {
			_on_create_world();
		}
		if (HybridWorldBaker *baker = HybridWorldBaker::get_singleton()) {
			Dictionary rep = baker->bake_dirty_chunks(active_blueprint, active_ruleset);
			if (status_label) {
				status_label->set_text(vformat("Baked %d/%d chunks in %.1f ms.",
						int(rep.get("dirty_chunks_baked", 0)),
						int(rep.get("total_chunks", 0)),
						double(rep.get("elapsed_ms", 0.0))));
			}
		}
	}

protected:
	void _notification(int p_what) {
		if (p_what == NOTIFICATION_ENTER_TREE && !dock) {
			dock = memnew(VBoxContainer);
			dock->set_name("Mundo Gigante");

			Label *hdr = memnew(Label);
			hdr->set_text("HybridWorldStudio — Fase 1");
			dock->add_child(hdr);

			size_option = memnew(OptionButton);
			size_option->add_item("2 x 2 km (128m chunks)");
			size_option->add_item("4 x 4 km (128m chunks)");
			size_option->add_item("8 x 8 km (128m chunks)");
			size_option->add_item("16 x 16 km (256m chunks)");
			size_option->select(1);
			dock->add_child(size_option);

			seed_spin = memnew(SpinBox);
			seed_spin->set_min(1);
			seed_spin->set_max(999999);
			seed_spin->set_value(4242);
			seed_spin->set_prefix("Seed: ");
			dock->add_child(seed_spin);

			Button *btn_create = memnew(Button);
			btn_create->set_text("Crear Plano del Mundo");
			btn_create->connect(SNAME("pressed"), callable_mp(this, &HybridWorldStudioPlugin::_on_create_world));
			dock->add_child(btn_create);

			biome_brush_option = memnew(OptionButton);
			biome_brush_option->add_item("Bioma 0: Pradera");
			biome_brush_option->add_item("Bioma 1: Bosque");
			biome_brush_option->add_item("Bioma 2: Montaña");
			biome_brush_option->add_item("Bioma 3: Costa");
			biome_brush_option->select(1);
			dock->add_child(biome_brush_option);

			Button *btn_paint = memnew(Button);
			btn_paint->set_text("Pintar Bioma en Centro");
			btn_paint->connect(SNAME("pressed"), callable_mp(this, &HybridWorldStudioPlugin::_on_paint_sample_biome));
			dock->add_child(btn_paint);

			Button *btn_bake = memnew(Button);
			btn_bake->set_text("Construir / Actualizar Chunks");
			btn_bake->connect(SNAME("pressed"), callable_mp(this, &HybridWorldStudioPlugin::_on_bake_world));
			dock->add_child(btn_bake);

			status_label = memnew(Label);
			status_label->set_text("Listo para crear un mundo abierto.");
			dock->add_child(status_label);

			add_control_to_dock(DOCK_SLOT_RIGHT_UL, dock);
		} else if (p_what == NOTIFICATION_EXIT_TREE && dock) {
			remove_control_from_docks(dock);
			memdelete(dock);
			dock = nullptr;
		}
	}

public:
	virtual String get_plugin_name() const override { return "HybridWorldStudio"; }
};
#endif // TOOLS_ENABLED

static HybridWorldBaker *hybrid_world_baker_singleton = nullptr;

void initialize_hybrid_world_studio_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(HybridTerrainStamp);
		GDREGISTER_CLASS(HybridSettlementStamp);
		GDREGISTER_CLASS(HybridWorldManualDelta);
		GDREGISTER_CLASS(HybridChunkLockManager);
		GDREGISTER_CLASS(HybridWorldBlueprint);
		GDREGISTER_CLASS(HybridWorldRuleSet);
		GDREGISTER_CLASS(HybridWorldBaker);

		hybrid_world_baker_singleton = memnew(HybridWorldBaker);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridWorldBaker", hybrid_world_baker_singleton));
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<HybridWorldStudioPlugin>();
	}
#endif
}

void uninitialize_hybrid_world_studio_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	if (hybrid_world_baker_singleton) {
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridWorldBaker")) {
			Engine::get_singleton()->remove_singleton("HybridWorldBaker");
		}
		memdelete(hybrid_world_baker_singleton);
		hybrid_world_baker_singleton = nullptr;
	}
}
