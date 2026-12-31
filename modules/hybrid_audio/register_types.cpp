/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_acoustic_engine.h"
#include "hybrid_audio_systems.h"
#include "hybrid_music_director.h"
#include "hybrid_spatial_dsp.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/tree.h"
#include "scene/scene_string_names.h"

// P051-P060: Discrete native Godot bottom-panel dock for Hybrid Audio Workflow.
class HybridAudioStudioPlugin : public EditorPlugin {
	GDCLASS(HybridAudioStudioPlugin, EditorPlugin);

private:
	TabContainer *tabs = nullptr;
	Button *bottom_btn = nullptr;

	// P051: Music Director interactive bar-quantized tester
	HybridMusicDirector *active_music = nullptr;
	Label *music_status = nullptr;

	// P052: Terrain layer footstep mapper
	HybridSurfaceAudio *active_surface = nullptr;
	Tree *footstep_tree = nullptr;

	// P053: Random Audio Bank
	Ref<HybridRandomAudioBank> active_bank;
	Label *bank_preview = nullptr;

	// P059: Mix Profile selector + P056 Loudness status
	HybridAmbientSoundscape *active_ambient = nullptr;
	Label *profile_status = nullptr;

	void _test_music_state(const String &p_state) {
		if (!active_music) {
			if (music_status) {
				music_status->set_text("Select a HybridMusicDirector node to test bar-quantized layer switches.");
			}
			return;
		}
		active_music->request_state(StringName(p_state), true, 0.8f);
		if (music_status) {
			music_status->set_text(vformat("State requested: %s | Active: %s | Next Bar in: %.2fs", p_state, String(active_music->get_active_state()), active_music->get_time_to_next_bar()));
		}
	}

	void _test_random_bank() {
		if (active_bank.is_null()) {
			active_bank.instantiate();
			active_bank->add_clip("sfx_step_01.ogg");
			active_bank->add_clip("sfx_step_02.ogg");
			active_bank->add_clip("sfx_step_03.ogg");
		}
		Dictionary pick = active_bank->pick_next();
		if (bank_preview) {
			bank_preview->set_text(vformat("Picked: %s | Pitch: %.2f | Vol: %.2f dB", String(pick.get("clip", "")), float(pick.get("pitch", 1.0f)), float(pick.get("volume_db", 0.0f))));
		}
	}

	void _apply_mix_profile(int p_idx) {
		if (active_ambient) {
			active_ambient->set_mix_profile(HybridAmbientSoundscape::MixProfile(CLAMP(p_idx, 0, 2)));
		}
		const char *names[3] = { "Headphones 3D (HRTF)", "Speakers", "Night Mode" };
		if (profile_status) {
			profile_status->set_text(vformat("Active Mix Profile: %s", names[CLAMP(p_idx, 0, 2)]));
		}
	}

public:
	virtual String get_plugin_name() const override { return "HybridAudioStudio"; }
	virtual bool handles(Object *p_object) const override {
		return Object::cast_to<HybridMusicDirector>(p_object) != nullptr ||
				Object::cast_to<HybridSurfaceAudio>(p_object) != nullptr ||
				Object::cast_to<HybridAmbientSoundscape>(p_object) != nullptr ||
				Object::cast_to<HybridRandomAudioBank>(p_object) != nullptr;
	}

	virtual void edit(Object *p_object) override {
		if (HybridMusicDirector *m = Object::cast_to<HybridMusicDirector>(p_object)) {
			active_music = m;
			if (tabs) {
				tabs->set_current_tab(0);
			}
		} else if (HybridSurfaceAudio *s = Object::cast_to<HybridSurfaceAudio>(p_object)) {
			active_surface = s;
			if (tabs) {
				tabs->set_current_tab(1);
			}
		} else if (HybridRandomAudioBank *b = Object::cast_to<HybridRandomAudioBank>(p_object)) {
			active_bank = Ref<HybridRandomAudioBank>(b);
			if (tabs) {
				tabs->set_current_tab(2);
			}
		} else if (HybridAmbientSoundscape *a = Object::cast_to<HybridAmbientSoundscape>(p_object)) {
			active_ambient = a;
			if (tabs) {
				tabs->set_current_tab(3);
			}
		}
	}

	virtual void make_visible(bool p_visible) override {
		if (bottom_btn) {
			bottom_btn->set_visible(p_visible);
		}
	}

	HybridAudioStudioPlugin() {
		tabs = memnew(TabContainer);
		tabs->set_custom_minimum_size(Size2(0, 170));

		// Tab 0: P051 Music Director Tester
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Music Tester");
			HBoxContainer *hb = memnew(HBoxContainer);
			const char *states[4] = { "Exploration", "Stealth", "Combat", "Boss" };
			for (int i = 0; i < 4; i++) {
				Button *btn = memnew(Button);
				btn->set_text(states[i]);
				btn->connect(SceneStringName(pressed), callable_mp(this, &HybridAudioStudioPlugin::_test_music_state).bind(String(states[i])));
				hb->add_child(btn);
			}
			vb->add_child(hb);
			music_status = memnew(Label);
			music_status->set_text("Select HybridMusicDirector to audition bar-quantized layer changes.");
			vb->add_child(music_status);
			tabs->add_child(vb);
		}

		// Tab 1: P052 Terrain Footstep Mapper
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Footstep Layers");
			footstep_tree = memnew(Tree);
			footstep_tree->set_columns(2);
			footstep_tree->set_column_titles_visible(true);
			footstep_tree->set_column_title(0, "Terrain Layer");
			footstep_tree->set_column_title(1, "Sound Bank ID");
			footstep_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(footstep_tree);
			tabs->add_child(vb);
		}

		// Tab 2: P053 Random Audio Bank
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Random Bank");
			Button *b_pick = memnew(Button);
			b_pick->set_text("Test Anti-Repeat Pick");
			b_pick->connect(SceneStringName(pressed), callable_mp(this, &HybridAudioStudioPlugin::_test_random_bank));
			vb->add_child(b_pick);
			bank_preview = memnew(Label);
			vb->add_child(bank_preview);
			tabs->add_child(vb);
		}

		// Tab 3: P059 Quick Mix Profiles (HRTF / Speakers / Night Mode)
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Mix Profiles");
			HBoxContainer *hb = memnew(HBoxContainer);
			const char *pnames[3] = { "Headphones 3D (HRTF)", "Speakers", "Night Mode" };
			for (int i = 0; i < 3; i++) {
				Button *btn = memnew(Button);
				btn->set_text(pnames[i]);
				btn->connect(SceneStringName(pressed), callable_mp(this, &HybridAudioStudioPlugin::_apply_mix_profile).bind(i));
				hb->add_child(btn);
			}
			vb->add_child(hb);
			profile_status = memnew(Label);
			profile_status->set_text("Active Mix Profile: Headphones 3D (HRTF)");
			vb->add_child(profile_status);
			tabs->add_child(vb);
		}

		bottom_btn = add_control_to_bottom_panel(tabs, "Hybrid Audio");
		if (bottom_btn) {
			bottom_btn->set_visible(false);
		}
	}
};
#endif // TOOLS_ENABLED

void initialize_hybrid_audio_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(HybridMusicDirector);
		GDREGISTER_CLASS(HybridSurfaceAudio);
		GDREGISTER_CLASS(HybridVoiceManager);
		GDREGISTER_CLASS(HybridAmbientSoundscape);
		GDREGISTER_CLASS(HybridHRTFProcessor);
		GDREGISTER_CLASS(HybridProceduralAudio);
		GDREGISTER_CLASS(HybridAudioPrebufferCache);
		GDREGISTER_CLASS(HybridAudioSnapshot);
		GDREGISTER_CLASS(HybridAudioFFT);
		GDREGISTER_CLASS(HybridRandomAudioBank);
#ifndef _3D_DISABLED
		GDREGISTER_CLASS(HybridAcousticEngine);
		GDREGISTER_CLASS(HybridReverbZone3D);
		GDREGISTER_CLASS(HybridSoundPool3D);
		GDREGISTER_CLASS(HybridAcousticPortal3D);
#endif
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<HybridAudioStudioPlugin>();
	}
#endif
}

void uninitialize_hybrid_audio_module(ModuleInitializationLevel p_level) {
	(void)p_level;
}
