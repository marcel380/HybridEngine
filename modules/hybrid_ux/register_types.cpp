/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_art_tools.h"
#include "hybrid_devex_tools.h"
#include "hybrid_learning_tools.h"
#include "hybrid_level_tools.h"
#include "hybrid_onboarding_tools.h"
#include "hybrid_playtest_tools.h"
#include "hybrid_project_tools.h"
#include "hybrid_release_tools.h"
#include "hybrid_stability_bench.h"
#include "hybrid_wizard_doctor.h"
#include "hybrid_world_tools.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_interface.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/item_list.h"
#include "scene/gui/line_edit.h"
#include "scene/main/viewport.h"
#include "scene/scene_string_names.h"
#ifndef _3D_DISABLED
#include "scene/3d/camera_3d.h"
#endif

// P081: Native EditorInspectorPlugin adding 1-click "Open Example Scene" button on Hybrid* nodes.
class HybridInspectorSamplePlugin : public EditorInspectorPlugin {
	GDCLASS(HybridInspectorSamplePlugin, EditorInspectorPlugin);

	void _on_open_sample_pressed(const String &p_topic) {
		String saved = HybridSampleLauncher::save_sample_scene(p_topic);
		if (!saved.is_empty() && EditorInterface::get_singleton()) {
			EditorInterface::get_singleton()->open_scene_from_path(saved);
		}
	}

public:
	virtual bool can_handle(Object *p_object) override {
		if (!p_object) {
			return false;
		}
		return !HybridSampleLauncher::get_sample_topic_for_class(p_object->get_class()).is_empty();
	}

	virtual void parse_begin(Object *p_object) override {
		if (!p_object) {
			return;
		}
		String topic = HybridSampleLauncher::get_sample_topic_for_class(p_object->get_class());
		if (topic.is_empty()) {
			return;
		}
		Button *btn = memnew(Button);
		btn->set_text(vformat("Open Example Scene (%s)", topic));
		btn->connect(SceneStringName(pressed), callable_mp(this, &HybridInspectorSamplePlugin::_on_open_sample_pressed).bind(topic));
		add_custom_control(btn);
	}
};

// #96: Universal Ctrl+K Command Palette & Tools->Hybrid Engine discrete editor plugin (preserves 100% default Godot look).
class HybridUXEditorPlugin : public EditorPlugin {
	GDCLASS(HybridUXEditorPlugin, EditorPlugin);

private:
	AcceptDialog *palette_dialog = nullptr;
	LineEdit *search_box = nullptr;
	ItemList *results_list = nullptr;
	Vector<String> all_commands;
	Ref<HybridInspectorSamplePlugin> sample_inspector_plugin;

	void _populate_list(const String &p_filter) {
		if (!results_list) {
			return;
		}
		results_list->clear();
		String f = p_filter.strip_edges().to_lower();
		// P019: Prioritize recent commands at the top of Ctrl+K palette.
		PackedStringArray recents = HybridEditorProductivity::get_recent_commands();
		for (int i = 0; i < recents.size(); i++) {
			if (f.is_empty() || recents[i].to_lower().contains(f)) {
				results_list->add_item("[Recent] " + recents[i]);
			}
		}
		for (int i = 0; i < all_commands.size(); i++) {
			if (f.is_empty() || all_commands[i].to_lower().contains(f)) {
				results_list->add_item(all_commands[i]);
			}
		}
		if (results_list->get_item_count() > 0) {
			results_list->select(0);
		}
	}

	void _open_palette() {
		if (!palette_dialog) {
			palette_dialog = memnew(AcceptDialog);
			palette_dialog->set_title("Hybrid Engine 4.0 — Command Palette (Ctrl+K)");
			palette_dialog->set_min_size(Size2i(520, 340));

			VBoxContainer *vb = memnew(VBoxContainer);
			palette_dialog->add_child(vb);

			search_box = memnew(LineEdit);
			search_box->set_placeholder("Search: Play Here, water, anime style, Hybrid Doctor, player prefab, menus...");
			search_box->connect(SceneStringName(text_changed), callable_mp(this, &HybridUXEditorPlugin::_populate_list));
			vb->add_child(search_box);

			results_list = memnew(ItemList);
			results_list->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			results_list->connect(SNAME("item_activated"), callable_mp(this, &HybridUXEditorPlugin::_on_palette_item_activated));
			vb->add_child(results_list);

			add_child(palette_dialog);
		}
		if (search_box) {
			search_box->set_text("");
		}
		_populate_list("");
		palette_dialog->popup_centered();
		if (search_box) {
			search_box->grab_focus();
		}
	}

	void _on_palette_item_activated(int p_index) {
		if (!results_list || p_index < 0 || p_index >= results_list->get_item_count()) {
			return;
		}
		String label = results_list->get_item_text(p_index).trim_prefix("[Recent] ");
		HybridEditorProductivity::push_recent_command(label);
		if (palette_dialog) {
			palette_dialog->hide();
		}
		if (label.begins_with("Play Here")) {
			_play_here_from_camera();
		} else if (label.begins_with("Run Hybrid Doctor")) {
			_run_doctor_popup();
		}
	}

	// P041: Capture active 3D editor camera transform and launch current scene from here.
	void _play_here_from_camera() {
		EditorInterface *ei = EditorInterface::get_singleton();
		if (!ei) {
			return;
		}
		Transform3D cam_xf;
		String scene_path;
		if (Node *root = ei->get_edited_scene_root()) {
			scene_path = root->get_scene_file_path();
		}
#ifndef _3D_DISABLED
		if (SubViewport *vp3d = ei->get_editor_viewport_3d(0)) {
			if (Camera3D *cam = vp3d->get_camera_3d()) {
				cam_xf = cam->get_global_transform();
			}
		}
#endif
		if (HybridPlaytestSession *sess = HybridPlaytestSession::get_singleton()) {
			sess->save_play_here_transform(cam_xf, scene_path);
		}
		ei->play_current_scene();
	}

	void _run_doctor_popup() {
		Dictionary rep = HybridDoctor::audit_project();
		AcceptDialog *dlg = memnew(AcceptDialog);
		dlg->set_title("Hybrid Doctor — Project Health Audit");
		dlg->set_text(vformat("Healthy: %s\nCritical Issues: %d\nWarnings: %d",
				bool(rep.get("healthy", true)) ? "YES" : "NO",
				int(rep.get("issue_count", 0)),
				int(rep.get("warning_count", 0))));
		add_child(dlg);
		dlg->popup_centered();
	}

	void _notification(int p_what) {
		if (p_what == NOTIFICATION_ENTER_TREE) {
			if (sample_inspector_plugin.is_null()) {
				sample_inspector_plugin.instantiate();
				add_inspector_plugin(sample_inspector_plugin);
			}
		} else if (p_what == NOTIFICATION_EXIT_TREE) {
			if (sample_inspector_plugin.is_valid()) {
				remove_inspector_plugin(sample_inspector_plugin);
				sample_inspector_plugin.unref();
			}
		}
	}

public:
	virtual String get_plugin_name() const override { return "HybridUXTools"; }

	HybridUXEditorPlugin() {
		all_commands.push_back("Play Here (Launch Scene from 3D Editor Camera)");
		all_commands.push_back("Art: Batch Convert PBR <-> HybridToonMaterial");
		all_commands.push_back("Art: Apply 1-Click Atmosphere Preset (8 Palettes)");
		all_commands.push_back("Art: Viewport Diagnostic Mode (Texel Density / Overdraw / Slopes / Biomes)");
		all_commands.push_back("Art: Safe Ordered Bake Assistant (Lightmap / Probes / HLOD)");
		all_commands.push_back("Hybrid Quick Setup Wizard (Realistic / Anime Toon / Handheld 800p)");
		all_commands.push_back("Run Hybrid Doctor (Project Audit & Auto-Fix)");
		all_commands.push_back("Starter Kit: Add HybridWater3D Lake");
		all_commands.push_back("Starter Kit: Add Third-Person Player + CameraRig3D");
		all_commands.push_back("Starter Kit: Add Day/Night Sky & Weather");
		all_commands.push_back("Starter Kit: Generate Main / Pause / Options Menu UI");
		all_commands.push_back("Sample Scene: Water / Sky / Terrain / Toon / Combat / Dialogue / AI / Audio");
		all_commands.push_back("Shader Cookbook: Insert Lava / Glass / Portal / Snow / Shield / Ground Fog");
		all_commands.push_back("Hot-Reload Tracked HybridDataTables");

		add_tool_menu_item("Hybrid Engine: Play Here (From 3D Camera)", callable_mp(this, &HybridUXEditorPlugin::_play_here_from_camera));
		add_tool_menu_item("Hybrid Engine: Command Palette (Ctrl+K)...", callable_mp(this, &HybridUXEditorPlugin::_open_palette));
		add_tool_menu_item("Hybrid Engine: Run Hybrid Doctor...", callable_mp(this, &HybridUXEditorPlugin::_run_doctor_popup));
	}
};
#endif // TOOLS_ENABLED

static HybridCrashGuard *hybrid_crash_guard_singleton = nullptr;
static HybridHotReloader *hybrid_hot_reloader_singleton = nullptr;
static HybridPlatformServices *hybrid_platform_singleton = nullptr;
static HybridPlaytestSession *hybrid_playtest_session_singleton = nullptr;

static void _register_ux_project_settings() {
	GLOBAL_DEF("hybrid_engine/ux/guided_inspector_mode", true);
	GLOBAL_DEF("hybrid_engine/ux/handheld_800p_profile", false);
}

void initialize_hybrid_ux_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(HybridCrashGuard);
		GDREGISTER_CLASS(HybridBenchmarkRunner);
		GDREGISTER_CLASS(HybridQuickSetupWizard);
		GDREGISTER_CLASS(HybridStarterKit);
		GDREGISTER_CLASS(HybridDoctor);
		GDREGISTER_CLASS(HybridHotReloader);
		GDREGISTER_CLASS(HybridDebugConsole);
		GDREGISTER_CLASS(HybridPlatformServices);
		GDREGISTER_CLASS(HybridPlaytestSession);
		GDREGISTER_CLASS(HybridBugReporter);
		GDREGISTER_CLASS(HybridChunkDebugOverlay);
		GDREGISTER_CLASS(HybridInputMacro);
		GDREGISTER_CLASS(HybridMaterialBatchConverter);
		GDREGISTER_CLASS(HybridViewportSplitCompare);
		GDREGISTER_CLASS(HybridBakeAssistant);
		GDREGISTER_CLASS(HybridPrefabLibrary);
		GDREGISTER_CLASS(HybridNodePresetStore);
		GDREGISTER_CLASS(HybridEditorProductivity);
		GDREGISTER_CLASS(HybridProjectCleaner);
		GDREGISTER_CLASS(HybridSimpleGit);
		GDREGISTER_CLASS(HybridPackageIO);
		GDREGISTER_CLASS(HybridTranslationSync);
		GDREGISTER_CLASS(HybridPromoCapture);
		GDREGISTER_CLASS(HybridSampleLauncher);
		GDREGISTER_CLASS(HybridCookbookRecipes);
		GDREGISTER_CLASS(HybridGPUBudgetGuide);
		GDREGISTER_CLASS(HybridShaderCookbook);
		GDREGISTER_CLASS(HybridSandboxLauncher);
		GDREGISTER_CLASS(HybridMultilingualTooltips);
		GDREGISTER_CLASS(HybridGameWikiExporter);
		GDREGISTER_CLASS(HybridUIAccessibilityAudit);
		GDREGISTER_CLASS(HybridGuidedTour);
		GDREGISTER_CLASS(HybridAssetCooker);
		GDREGISTER_CLASS(HybridGamePatcher);
		GDREGISTER_CLASS(HybridModManager);
		GDREGISTER_CLASS(HybridAccessibility);
		GDREGISTER_CLASS(HybridPackageIntegrity);
		GDREGISTER_CLASS(HybridControlsScreen);
		GDREGISTER_CLASS(HybridSmokeBot);
		GDREGISTER_CLASS(HybridSafeBoot);
		GDREGISTER_CLASS(HybridReleaseTools);
#ifndef _3D_DISABLED
		GDREGISTER_CLASS(HybridScatterTool);
		GDREGISTER_CLASS(HybridFreeCam);
		GDREGISTER_CLASS(HybridFlowTrigger3D);
		GDREGISTER_CLASS(HybridFaceSDFHelper);
		GDREGISTER_CLASS(HybridCharacterImportTester);
		GDREGISTER_CLASS(HybridAtmospherePresets);
		GDREGISTER_CLASS(HybridViewportDiagnostics);
		GDREGISTER_CLASS(HybridSmartCollisionAssistant);
		GDREGISTER_CLASS(HybridSceneMaterialPreviewer);
		GDREGISTER_CLASS(HybridLevelTools);
		GDREGISTER_CLASS(HybridPropSpline3D);
		GDREGISTER_CLASS(HybridCameraBookmarks);
		GDREGISTER_CLASS(HybridMeasureTool3D);
		GDREGISTER_CLASS(HybridGreybox3D);
		GDREGISTER_CLASS(HybridStickyNote3D);
#endif

		_register_ux_project_settings();

		hybrid_crash_guard_singleton = memnew(HybridCrashGuard);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridCrashGuard", hybrid_crash_guard_singleton));

		hybrid_hot_reloader_singleton = memnew(HybridHotReloader);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridHotReloader", hybrid_hot_reloader_singleton));

		hybrid_platform_singleton = memnew(HybridPlatformServices);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridPlatformServices", hybrid_platform_singleton));

		hybrid_playtest_session_singleton = memnew(HybridPlaytestSession);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridPlaytestSession", hybrid_playtest_session_singleton));
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<HybridUXEditorPlugin>();
	}
#endif
}

void uninitialize_hybrid_ux_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	HybridViewportSplitCompare::cleanup_shared_shader();
	HybridAccessibility::cleanup_shared_shader();
#ifndef _3D_DISABLED
	HybridViewportDiagnostics::cleanup_shared_shaders();
	HybridGreybox3D::cleanup_shared_shader();
#endif
	if (hybrid_playtest_session_singleton) {
		Engine::get_singleton()->remove_singleton("HybridPlaytestSession");
		memdelete(hybrid_playtest_session_singleton);
		hybrid_playtest_session_singleton = nullptr;
	}
	if (hybrid_platform_singleton) {
		Engine::get_singleton()->remove_singleton("HybridPlatformServices");
		memdelete(hybrid_platform_singleton);
		hybrid_platform_singleton = nullptr;
	}
	if (hybrid_hot_reloader_singleton) {
		Engine::get_singleton()->remove_singleton("HybridHotReloader");
		memdelete(hybrid_hot_reloader_singleton);
		hybrid_hot_reloader_singleton = nullptr;
	}
	if (hybrid_crash_guard_singleton) {
		Engine::get_singleton()->remove_singleton("HybridCrashGuard");
		memdelete(hybrid_crash_guard_singleton);
		hybrid_crash_guard_singleton = nullptr;
	}
}
