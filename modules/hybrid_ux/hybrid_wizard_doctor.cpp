/**************************************************************************/
/*  hybrid_wizard_doctor.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_wizard_doctor.h"
#include "hybrid_learning_tools.h"

#include "hybrid_project_tools.h"

#include "core/config/project_settings.h"
#include "core/io/config_file.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/object/class_db.h"

#include <algorithm>
#include <vector>
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/node.h"
#ifndef _3D_DISABLED
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#endif

// ======================== HybridQuickSetupWizard (#89 + #110) ========================

Dictionary HybridQuickSetupWizard::build_recommended_settings(int p_style, int p_scale, int p_target, int p_audio_profile) {
	Dictionary s;
	s["hybrid_engine/graphics/enabled"] = true;
	s["hybrid_engine/ux/guided_inspector_mode"] = true;
	s["hybrid_engine/audio/default_mix_profile"] = CLAMP(p_audio_profile, 0, 2);

	// Step 1: Visual Style (never combine MSAA 4x + SDFGI on RX 580!)
	if (p_style == STYLE_ANIME_TOON) {
		s["hybrid_engine/graphics/preset"] = 2; // Balanced
		s["hybrid_engine/graphics/post_fx_cinematic"] = true;
		s["hybrid_engine/graphics/software_rt_gi"] = false;
		s["hybrid_engine/render/default_style"] = "anime_toon";
	} else if (p_style == STYLE_STYLIZED) {
		s["hybrid_engine/graphics/preset"] = 2;
		s["hybrid_engine/graphics/software_rt_gi"] = false;
		s["hybrid_engine/render/default_style"] = "stylized";
	} else {
		s["hybrid_engine/graphics/preset"] = (p_target == TARGET_DESKTOP_HIGH) ? 3 : 2;
		s["hybrid_engine/graphics/software_rt_gi"] = (p_target == TARGET_DESKTOP_HIGH);
		s["hybrid_engine/render/default_style"] = "realistic";
	}

	// Step 2: World Scale
	s["hybrid_engine/world/floating_origin_enabled"] = (p_scale == SCALE_OPEN_WORLD);
	s["hybrid_engine/world/volumetric_clouds_enabled"] = (p_scale == SCALE_OPEN_WORLD && p_target != TARGET_LOW_SPEC);
	s["hybrid_engine/world/chunk_size"] = (p_scale == SCALE_OPEN_WORLD) ? 128.0f : 64.0f;

	// Step 3: Hardware Target (including Handheld 800p Steam Deck / ROG Ally #110)
	s["rendering/anti_aliasing/quality/msaa_3d"] = 1; // Safe MSAA 2x
	s["rendering/anti_aliasing/quality/use_taa"] = false;
	if (p_target == TARGET_HANDHELD_800P) {
		s["display/window/size/viewport_width"] = 1280;
		s["display/window/size/viewport_height"] = 800;
		s["application/run/max_fps"] = 60;
		s["hybrid_engine/graphics/upscaling_mode"] = 2; // FSR 2.2 Balanced
		s["hybrid_engine/graphics/preset"] = 1; // Performance
		s["hybrid_engine/ux/handheld_800p_profile"] = true;
	} else if (p_target == TARGET_LOW_SPEC) {
		s["hybrid_engine/graphics/upscaling_mode"] = 3; // FSR 2.2 Performance
		s["hybrid_engine/graphics/preset"] = 1;
	} else if (p_target == TARGET_DESKTOP_MID_RX580) {
		s["hybrid_engine/graphics/upscaling_mode"] = 1; // FSR 2.2 Quality
		s["hybrid_engine/graphics/detailed_shadows"] = true;
	} else {
		s["hybrid_engine/graphics/upscaling_mode"] = 0; // Native
		s["hybrid_engine/graphics/detailed_shadows"] = true;
	}

	return s;
}

Dictionary HybridQuickSetupWizard::apply_to_project_settings(int p_style, int p_scale, int p_target, int p_audio_profile, bool p_save_project_godot) {
	Dictionary settings = build_recommended_settings(p_style, p_scale, p_target, p_audio_profile);
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (ps) {
		Array keys = settings.keys();
		for (int i = 0; i < keys.size(); i++) {
			String k = String(keys[i]);
			ps->set_setting(k, settings[k]);
		}
		if (p_save_project_godot) {
			ps->save();
		}
	}
	return settings;
}

void HybridQuickSetupWizard::_bind_methods() {
	ClassDB::bind_static_method("HybridQuickSetupWizard", D_METHOD("build_recommended_settings", "style", "scale", "target", "audio_profile"), &HybridQuickSetupWizard::build_recommended_settings, DEFVAL(int(STYLE_REALISTIC)), DEFVAL(int(SCALE_OPEN_WORLD)), DEFVAL(int(TARGET_DESKTOP_MID_RX580)), DEFVAL(0));
	ClassDB::bind_static_method("HybridQuickSetupWizard", D_METHOD("apply_to_project_settings", "style", "scale", "target", "audio_profile", "save_project_godot"), &HybridQuickSetupWizard::apply_to_project_settings, DEFVAL(int(STYLE_REALISTIC)), DEFVAL(int(SCALE_OPEN_WORLD)), DEFVAL(int(TARGET_DESKTOP_MID_RX580)), DEFVAL(0), DEFVAL(false));

	BIND_ENUM_CONSTANT(STYLE_REALISTIC);
	BIND_ENUM_CONSTANT(STYLE_ANIME_TOON);
	BIND_ENUM_CONSTANT(STYLE_STYLIZED);
	BIND_ENUM_CONSTANT(SCALE_LEVELS);
	BIND_ENUM_CONSTANT(SCALE_OPEN_WORLD);
	BIND_ENUM_CONSTANT(TARGET_DESKTOP_MID_RX580);
	BIND_ENUM_CONSTANT(TARGET_DESKTOP_HIGH);
	BIND_ENUM_CONSTANT(TARGET_HANDHELD_800P);
	BIND_ENUM_CONSTANT(TARGET_LOW_SPEC);
}

// ======================== HybridStarterKit (#90, #92, #100) ========================

static Node *_spawn_class_node(const StringName &p_cls, const String &p_name) {
	if (!ClassDB::class_exists(p_cls)) {
		return nullptr;
	}
	Variant v = ClassDB::instantiate(p_cls);
	Node *n = Object::cast_to<Node>(v.get_validated_object());
	if (n && !p_name.is_empty()) {
		n->set_name(p_name);
	}
	return n;
}

PackedStringArray HybridStarterKit::get_available_prefabs() {
	return PackedStringArray({ "WaterLake", "Player3P", "DayNightCycle", "DialogueNPC", "TreasureChest", "InteractiveDoor", "BossZone" });
}

Node *HybridStarterKit::create_prefab(const String &p_prefab_name) {
#ifndef _3D_DISABLED
	if (p_prefab_name == "WaterLake") {
		Node *w = _spawn_class_node(SNAME("HybridWater3D"), "HybridWaterLake");
		if (w) {
			w->set(SNAME("water_size"), Vector2(64.0f, 64.0f));
			return w;
		}
	} else if (p_prefab_name == "Player3P") {
		CharacterBody3D *player = memnew(CharacterBody3D);
		player->set_name("HybridPlayer3P");
		CollisionShape3D *cs = memnew(CollisionShape3D);
		Ref<CapsuleShape3D> cap;
		cap.instantiate();
		cap->set_radius(0.35f);
		cap->set_height(1.75f);
		cs->set_shape(cap);
		player->add_child(cs);
		if (Node *loco = _spawn_class_node(SNAME("HybridLocomotionController3D"), "Locomotion")) {
			player->add_child(loco);
		}
		if (Node *rig = _spawn_class_node(SNAME("HybridCameraRig3D"), "CameraRig")) {
			player->add_child(rig);
		}
		return player;
	} else if (p_prefab_name == "DayNightCycle") {
		Node *sky = _spawn_class_node(SNAME("HybridSkyWeather3D"), "HybridDayNightCycle");
		if (sky) {
			return sky;
		}
	} else if (p_prefab_name == "DialogueNPC") {
		Node3D *npc = memnew(Node3D);
		npc->set_name("HybridDialogueNPC");
		if (Node *dlg = _spawn_class_node(SNAME("HybridDialogueRunner"), "DialogueRunner")) {
			npc->add_child(dlg);
		}
		if (Node *sched = _spawn_class_node(SNAME("HybridNPCSchedule"), "DailySchedule")) {
			npc->add_child(sched);
		}
		return npc;
	} else if (p_prefab_name == "TreasureChest") {
		Node3D *chest = memnew(Node3D);
		chest->set_name("HybridTreasureChest");
		MeshInstance3D *mi = memnew(MeshInstance3D);
		Ref<BoxMesh> bm;
		bm.instantiate();
		bm->set_size(Vector3(1.0f, 0.7f, 0.65f));
		mi->set_mesh(bm);
		chest->add_child(mi);
		if (Node *trig = _spawn_class_node(SNAME("HybridFlowTrigger3D"), "InteractTrigger")) {
			chest->add_child(trig);
		}
		return chest;
	} else if (p_prefab_name == "InteractiveDoor") {
		Node3D *door = memnew(Node3D);
		door->set_name("HybridInteractiveDoor");
		MeshInstance3D *mi = memnew(MeshInstance3D);
		Ref<BoxMesh> bm;
		bm.instantiate();
		bm->set_size(Vector3(1.4f, 2.4f, 0.16f));
		mi->set_mesh(bm);
		door->add_child(mi);
		if (Node *trig = _spawn_class_node(SNAME("HybridFlowTrigger3D"), "DoorTrigger")) {
			door->add_child(trig);
		}
		return door;
	} else if (p_prefab_name == "BossZone") {
		Node3D *zone = memnew(Node3D);
		zone->set_name("HybridBossZone");
		if (Node *squad = _spawn_class_node(SNAME("HybridSquadDirector"), "BossSquadDirector")) {
			zone->add_child(squad);
		}
		if (Node *music = _spawn_class_node(SNAME("HybridMusicDirector"), "BossMusicDirector")) {
			zone->add_child(music);
		}
		if (Node *trig = _spawn_class_node(SNAME("HybridFlowTrigger3D"), "ArenaTrigger")) {
			zone->add_child(trig);
		}
		return zone;
	}
#endif
	Node *fallback = memnew(Node);
	fallback->set_name(p_prefab_name.is_empty() ? String("HybridPrefab") : p_prefab_name);
	return fallback;
}

Node *HybridStarterKit::create_menus_ui() {
	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_name("HybridMenusUI");
	layer->set_layer(50);

	ColorRect *bg = memnew(ColorRect);
	bg->set_name("Backdrop");
	bg->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	bg->set_color(Color(0.05f, 0.06f, 0.09f, 0.86f));
	layer->add_child(bg);

	VBoxContainer *box = memnew(VBoxContainer);
	box->set_name("MenuContainer");
	box->set_position(Vector2(64, 64));
	box->set_size(Vector2(380, 420));
	layer->add_child(box);

	Label *title = memnew(Label);
	title->set_text("HYBRID ENGINE 3.0 — MAIN / PAUSE / OPTIONS");
	box->add_child(title);

	Button *btn_play = memnew(Button);
	btn_play->set_name("PlayResumeButton");
	btn_play->set_text("Play / Resume");
	box->add_child(btn_play);

	OptionButton *opt_gfx = memnew(OptionButton);
	opt_gfx->set_name("GraphicsPresetOption");
	opt_gfx->add_item("Graphics: Performance");
	opt_gfx->add_item("Graphics: Balanced (RX 580)");
	opt_gfx->add_item("Graphics: Ultra / Pseudo-RT");
	opt_gfx->select(1);
	box->add_child(opt_gfx);

	OptionButton *opt_fsr = memnew(OptionButton);
	opt_fsr->set_name("UpscalingOption");
	opt_fsr->add_item("FSR 2.2: Off");
	opt_fsr->add_item("FSR 2.2: Quality");
	opt_fsr->add_item("FSR 2.2: Balanced");
	opt_fsr->select(1);
	box->add_child(opt_fsr);

	OptionButton *opt_audio = memnew(OptionButton);
	opt_audio->set_name("AudioProfileOption");
	opt_audio->add_item("Audio: Headphones 3D");
	opt_audio->add_item("Audio: Speakers");
	opt_audio->add_item("Audio: Night Mode");
	box->add_child(opt_audio);

	OptionButton *opt_lang = memnew(OptionButton);
	opt_lang->set_name("LocaleOption");
	opt_lang->add_item("Language: Español (es)");
	opt_lang->add_item("Language: English (en)");
	opt_lang->add_item("Language: Français (fr)");
	opt_lang->add_item("Language: 日本語 (ja)");
	box->add_child(opt_lang);

	Button *btn_quit = memnew(Button);
	btn_quit->set_name("QuitButton");
	btn_quit->set_text("Quit Game");
	box->add_child(btn_quit);

	layer->set_meta(SNAME("hybrid_menu_bindings"), PackedStringArray({ "HybridGraphics", "HybridAmbientSoundscape", "HybridInputManager", "HybridLocalization" }));
	return layer;
}

PackedStringArray HybridStarterKit::get_available_samples() {
	return PackedStringArray({ "Water", "Sky", "Terrain", "Toon", "Combat", "Dialogue", "AI", "Audio" });
}

Node *HybridStarterKit::create_sample_scene(const String &p_sample_name) {
#ifndef _3D_DISABLED
	Node3D *root = memnew(Node3D);
	root->set_name("Sample_" + p_sample_name);

	Camera3D *cam = memnew(Camera3D);
	cam->set_position(Vector3(0, 4.0f, 10.0f));
	root->add_child(cam);

	DirectionalLight3D *sun = memnew(DirectionalLight3D);
	sun->set_rotation_degrees(Vector3(-42.0f, 35.0f, 0.0f));
	root->add_child(sun);

	if (p_sample_name == "Water") {
		if (Node *w = create_prefab("WaterLake")) {
			root->add_child(w);
		}
	} else if (p_sample_name == "Sky") {
		if (Node *s = _spawn_class_node(SNAME("HybridSkyWeather3D"), "SampleSkyWeather")) {
			root->add_child(s);
		}
		if (Node *occ = _spawn_class_node(SNAME("HybridWeatherOcclusion"), "SampleWeatherOcclusion")) {
			root->add_child(occ);
		}
	} else if (p_sample_name == "Terrain") {
		if (Node *t = _spawn_class_node(SNAME("HybridTerrain3D"), "SampleTerrain")) {
			root->add_child(t);
		}
	} else if (p_sample_name == "Toon") {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		Ref<SphereMesh> sm;
		sm.instantiate();
		mi->set_mesh(sm);
		if (ClassDB::class_exists(SNAME("HybridToonMaterial"))) {
			Variant mat = ClassDB::instantiate(SNAME("HybridToonMaterial"));
			mi->set_surface_override_material(0, mat);
		}
		root->add_child(mi);
	} else if (p_sample_name == "Combat") {
		if (Node *ck = _spawn_class_node(SNAME("HybridCombatKit"), "SampleCombatKit")) {
			root->add_child(ck);
		}
	} else if (p_sample_name == "Dialogue") {
		if (Node *npc = create_prefab("DialogueNPC")) {
			root->add_child(npc);
		}
	} else if (p_sample_name == "AI") {
		if (Node *sq = _spawn_class_node(SNAME("HybridSquadDirector"), "SampleSquadDirector")) {
			root->add_child(sq);
		}
		if (Node *bt = _spawn_class_node(SNAME("HybridBehaviorTree"), "SampleBehaviorTree")) {
			root->add_child(bt);
		}
	} else if (p_sample_name == "Audio") {
		if (Node *md = _spawn_class_node(SNAME("HybridMusicDirector"), "SampleMusicDirector")) {
			root->add_child(md);
		}
		if (Node *ae = _spawn_class_node(SNAME("HybridAcousticEngine"), "SampleAcousticEngine")) {
			root->add_child(ae);
		}
	}
	return root;
#else
	Node *n = memnew(Node);
	n->set_name("Sample_" + p_sample_name);
	return n;
#endif
}

void HybridStarterKit::_bind_methods() {
	ClassDB::bind_static_method("HybridStarterKit", D_METHOD("get_available_prefabs"), &HybridStarterKit::get_available_prefabs);
	ClassDB::bind_static_method("HybridStarterKit", D_METHOD("create_prefab", "prefab_name"), &HybridStarterKit::create_prefab);
	ClassDB::bind_static_method("HybridStarterKit", D_METHOD("create_menus_ui"), &HybridStarterKit::create_menus_ui);
	ClassDB::bind_static_method("HybridStarterKit", D_METHOD("get_available_samples"), &HybridStarterKit::get_available_samples);
	ClassDB::bind_static_method("HybridStarterKit", D_METHOD("create_sample_scene", "sample_name"), &HybridStarterKit::create_sample_scene);
}

// ======================== HybridDoctor (#97 + #98) ========================

Dictionary HybridDoctor::audit_project(const String &p_project_dir, Node *p_scene_root) {
	Array issues;
	Array warnings;

	// 1. Audit project.godot if path given (or live ProjectSettings).
	int msaa_3d = 0;
	bool sdfgi_on = false;
	bool taa_on = false;
	String phys_engine;

	if (!p_project_dir.is_empty()) {
		String pfile = p_project_dir.path_join("project.godot");
		Ref<ConfigFile> cf;
		cf.instantiate();
		if (cf->load(pfile) == OK) {
			msaa_3d = int(cf->get_value("rendering", "anti_aliasing/quality/msaa_3d", 0));
			taa_on = bool(cf->get_value("rendering", "anti_aliasing/quality/use_taa", false));
			sdfgi_on = bool(cf->get_value("hybrid_engine", "graphics/software_rt_gi", false));
			phys_engine = String(cf->get_value("physics", "3d/physics_engine", ""));
		}
	} else if (ProjectSettings::get_singleton()) {
		ProjectSettings *ps = ProjectSettings::get_singleton();
		msaa_3d = int(ps->get_setting_with_override("rendering/anti_aliasing/quality/msaa_3d"));
		taa_on = bool(ps->get_setting_with_override("rendering/anti_aliasing/quality/use_taa"));
		if (ps->has_setting("hybrid_engine/graphics/software_rt_gi")) {
			sdfgi_on = bool(ps->get_setting_with_override("hybrid_engine/graphics/software_rt_gi"));
		}
		phys_engine = String(ps->get_setting_with_override("physics/3d/physics_engine"));
	}

	if (msaa_3d >= 2 && sdfgi_on) {
		Dictionary iss;
		iss["code"] = "RX580_MSAA4X_SDFGI";
		iss["severity"] = "critical";
		iss["message"] = "MSAA 4x combined with SDFGI causes severe performance drop on AMD RX 580; switch to MSAA 2x + SMAA.";
		iss["auto_fixable"] = true;
		issues.push_back(iss);
	}
	if (taa_on) {
		Dictionary warn;
		warn["code"] = "TAA_GHOSTING";
		warn["severity"] = "warning";
		warn["message"] = "TAA is enabled; Hybrid Engine recommends MSAA 2x + SMAA 1x (use_taa=false) for crisp anime/PBR visuals.";
		warn["auto_fixable"] = true;
		warnings.push_back(warn);
	}
	if (!p_project_dir.is_empty() && (phys_engine.is_empty() || phys_engine == "DEFAULT")) {
		Dictionary warn;
		warn["code"] = "PHYSICS_NOT_JOLT";
		warn["severity"] = "warning";
		warn["message"] = "3D physics engine is not set to Jolt Physics.";
		warn["auto_fixable"] = true;
		warnings.push_back(warn);
	}

	// 2. Optional scene check for meshes without visibility range / LOD on large worlds.
	int unoptimized_meshes = 0;
#ifndef _3D_DISABLED
	if (p_scene_root) {
		Vector<Node *> stack;
		stack.push_back(p_scene_root);
		while (!stack.is_empty()) {
			Node *cur = stack[stack.size() - 1];
			stack.resize(stack.size() - 1);
			if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(cur)) {
				if (mi->get_visibility_range_end() <= 0.0f) {
					unoptimized_meshes++;
				}
			}
			for (int i = 0; i < cur->get_child_count(); i++) {
				stack.push_back(cur->get_child(i));
			}
		}
	}
#else
	(void)p_scene_root;
#endif
	if (unoptimized_meshes > 25) {
		Dictionary warn;
		warn["code"] = "MESHES_NO_VIS_RANGE";
		warn["severity"] = "warning";
		warn["message"] = vformat("%d MeshInstance3D nodes have no visibility_range_end/LOD culling.", unoptimized_meshes);
		warn["auto_fixable"] = false;
		warnings.push_back(warn);
	}

	Dictionary report;
	report["healthy"] = issues.is_empty();
	report["issue_count"] = issues.size();
	report["warning_count"] = warnings.size();
	report["issues"] = issues;
	report["warnings"] = warnings;
	return report;
}

Dictionary HybridDoctor::auto_fix_project(const String &p_project_dir) {
	Dictionary out;
	Array fixed;
	out["ok"] = false;
	String pfile = p_project_dir.path_join("project.godot");
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(pfile) != OK) {
		out["error"] = "Cannot load project.godot";
		return out;
	}

	int msaa_3d = int(cf->get_value("rendering", "anti_aliasing/quality/msaa_3d", 0));
	bool sdfgi_on = bool(cf->get_value("hybrid_engine", "graphics/software_rt_gi", false));
	if (msaa_3d >= 2 && sdfgi_on) {
		cf->set_value("rendering", "anti_aliasing/quality/msaa_3d", 1);
		fixed.push_back("Lowered MSAA 3D from 4x to safe 2x while SDFGI is enabled.");
	}
	if (bool(cf->get_value("rendering", "anti_aliasing/quality/use_taa", false))) {
		cf->set_value("rendering", "anti_aliasing/quality/use_taa", false);
		fixed.push_back("Disabled TAA (use_taa=false).");
	}
	String phys = String(cf->get_value("physics", "3d/physics_engine", ""));
	if (phys.is_empty() || phys == "DEFAULT") {
		cf->set_value("physics", "3d/physics_engine", "Jolt Physics");
		fixed.push_back("Set physics/3d/physics_engine to Jolt Physics.");
	}

	if (!fixed.is_empty()) {
		cf->save(pfile);
		// Preserve Godot's config_version=5 header.
		Ref<FileAccess> rf = FileAccess::open(pfile, FileAccess::READ);
		if (rf.is_valid()) {
			String txt = rf->get_as_text();
			rf.unref();
			if (!txt.contains("config_version=")) {
				Ref<FileAccess> wf = FileAccess::open(pfile, FileAccess::WRITE);
				if (wf.is_valid()) {
					wf->store_string("; Engine configuration file.\n\nconfig_version=5\n\n" + txt);
				}
			}
		}
	}
	out["ok"] = true;
	out["fixed"] = fixed;
	return out;
}

Dictionary HybridDoctor::build_smart_3d_import_config(const String &p_asset_path, bool p_use_toon_material, int p_vhacd_preset) {
	String ext = p_asset_path.get_extension().to_lower();
	Dictionary cfg;
	cfg["asset_path"] = p_asset_path;
	cfg["detected_format"] = ext;
	cfg["root_scale"] = (ext == "fbx") ? 0.01f : 1.0f;
	cfg["normalize_forward_axis"] = true;
	cfg["generate_lods"] = true;
	cfg["vhacd_preset"] = CLAMP(p_vhacd_preset, 0, 2);
	cfg["auto_retarget_humanoid"] = (ext == "vrm" || ext == "fbx" || ext == "glb");
	cfg["convert_to_hybrid_toon"] = p_use_toon_material || (ext == "vrm");
	return cfg;
}

static void _scan_texture_files(const String &p_dir, Vector<String> &r_paths) {
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (fn == "." || fn == "..") {
			fn = da->get_next();
			continue;
		}
		String full = p_dir.path_join(fn);
		if (da->current_is_dir()) {
			if (!fn.begins_with(".")) {
				_scan_texture_files(full, r_paths);
			}
		} else {
			String ext = fn.get_extension().to_lower();
			if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "tga" || ext == "dds") {
				r_paths.push_back(full);
			}
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

Array HybridDoctor::audit_textures_vram(const String &p_project_dir) {
	struct TexRow {
		String path;
		int w = 0;
		int h = 0;
		double vram_mb = 0.0;
		bool has_import = false;
	};
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	Vector<String> files;
	_scan_texture_files(abs_dir, files);

	std::vector<TexRow> rows;
	rows.reserve(size_t(files.size()));
	for (int i = 0; i < files.size(); i++) {
		Ref<Image> img = Image::load_from_file(files[i]);
		if (img.is_null() || img->is_empty()) {
			continue;
		}
		TexRow r;
		r.path = files[i];
		r.w = img->get_width();
		r.h = img->get_height();
		// Uncompressed RGBA8 estimate with mipmap chain (1.333x), or BC7 (~1 B/px) if .import specifies VRAM compression.
		double bpp = 4.0;
		String imp_path = files[i] + ".import";
		r.has_import = FileAccess::exists(imp_path);
		if (r.has_import) {
			Ref<ConfigFile> cf;
			cf.instantiate();
			if (cf->load(imp_path) == OK && int(cf->get_value("params", "compress/mode", 0)) == 2) {
				bpp = 1.0;
			}
		}
		r.vram_mb = (double(r.w) * double(r.h) * bpp * 1.3333) / (1024.0 * 1024.0);
		rows.push_back(r);
	}

	std::sort(rows.begin(), rows.end(), [](const TexRow &a, const TexRow &b) {
		return a.vram_mb > b.vram_mb;
	});

	Array out;
	for (size_t i = 0; i < rows.size(); i++) {
		Dictionary d;
		d["path"] = rows[i].path;
		d["width"] = rows[i].w;
		d["height"] = rows[i].h;
		d["vram_mb"] = rows[i].vram_mb;
		d["has_import"] = rows[i].has_import;
		out.push_back(d);
	}
	return out;
}

Dictionary HybridDoctor::optimize_texture_import(const String &p_texture_path, const String &p_action) {
	Dictionary out;
	out["ok"] = false;
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_texture_path) : p_texture_path;
	String imp_path = abs.ends_with(".import") ? abs : (abs + ".import");
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (FileAccess::exists(imp_path)) {
		cf->load(imp_path);
	} else {
		cf->set_value("remap", "importer", "texture");
		cf->set_value("remap", "type", "CompressedTexture2D");
	}

	String act = p_action.strip_edges().to_lower();
	if (act == "downscale_2k") {
		cf->set_value("params", "process/size_limit", 2048);
	} else if (act == "force_bc7") {
		cf->set_value("params", "compress/mode", 2);
		cf->set_value("params", "compress/high_quality", true);
	} else if (act == "enable_mipmaps") {
		cf->set_value("params", "mipmaps/generate", true);
	} else {
		out["error"] = "Unknown action (expected downscale_2k, force_bc7, or enable_mipmaps).";
		return out;
	}

	Error err = cf->save(imp_path);
	out["ok"] = (err == OK);
	out["import_path"] = imp_path;
	out["action"] = act;
	return out;
}

Dictionary HybridDoctor::audit_pre_release(const String &p_project_dir) {
	Dictionary out;
	Array checks;
	int failed = 0;
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	String pfile = abs_dir.path_join("project.godot");

	Ref<ConfigFile> cf;
	cf.instantiate();
	bool loaded = (cf->load(pfile) == OK);

	auto add_check = [&](const String &p_name, bool p_ok, const String &p_detail) {
		Dictionary c;
		c["name"] = p_name;
		c["passed"] = p_ok;
		c["detail"] = p_detail;
		checks.push_back(c);
		if (!p_ok) {
			failed++;
		}
	};

	String icon = loaded ? String(cf->get_value("application", "config/icon", "")) : String();
	add_check("App Icon Configured", !icon.is_empty(), icon.is_empty() ? "Missing application/config/icon" : icon);

	int vw = loaded ? int(cf->get_value("display", "window/size/viewport_width", 1152)) : 0;
	int vh = loaded ? int(cf->get_value("display", "window/size/viewport_height", 648)) : 0;
	add_check("Resolution >= 720p", vw >= 1280 && vh >= 720, vformat("%dx%d", vw, vh));

	Dictionary base_audit = audit_project(abs_dir);
	add_check("RX 580 Safe Settings", bool(base_audit.get("healthy", true)), vformat("%d critical issues", int(base_audit.get("issue_count", 0))));

	Dictionary links = HybridProjectCleaner::validate_broken_links(abs_dir);
	add_check("Zero Broken res:// Links", bool(links.get("ok", false)), vformat("%d broken refs", int(links.get("broken_count", 0))));

	out["ready_for_release"] = (failed == 0);
	out["failed_count"] = failed;
	out["checks"] = checks;
	return out;
}

void HybridDoctor::_bind_methods() {
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("audit_project", "project_dir", "scene_root"), &HybridDoctor::audit_project, DEFVAL(String()), DEFVAL(Variant()));
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("auto_fix_project", "project_dir"), &HybridDoctor::auto_fix_project);
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("build_smart_3d_import_config", "asset_path", "use_toon_material", "vhacd_preset"), &HybridDoctor::build_smart_3d_import_config, DEFVAL(false), DEFVAL(1));
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("audit_textures_vram", "project_dir"), &HybridDoctor::audit_textures_vram);
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("optimize_texture_import", "texture_path", "action"), &HybridDoctor::optimize_texture_import);
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("audit_pre_release", "project_dir"), &HybridDoctor::audit_pre_release);
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("get_gpu_budget_guide", "profile_name"), &HybridDoctor::get_gpu_budget_guide, DEFVAL(String()));
	ClassDB::bind_static_method("HybridDoctor", D_METHOD("audit_uncompressed_audio", "project_dir", "max_wav_mb"), &HybridDoctor::audit_uncompressed_audio, DEFVAL(2.0));
}

Dictionary HybridDoctor::get_gpu_budget_guide(const String &p_profile_name) {
	String prof = p_profile_name.is_empty() ? HybridGPUBudgetGuide::detect_recommended_profile() : p_profile_name;
	return HybridGPUBudgetGuide::get_profile(prof);
}

static void _scan_wav_files(const String &p_dir, Vector<String> &r_paths) {
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (fn == "." || fn == "..") {
			fn = da->get_next();
			continue;
		}
		String full = p_dir.path_join(fn);
		if (da->current_is_dir()) {
			if (!fn.begins_with(".")) {
				_scan_wav_files(full, r_paths);
			}
		} else if (fn.get_extension().to_lower() == "wav") {
			r_paths.push_back(full);
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

Array HybridDoctor::audit_uncompressed_audio(const String &p_project_dir, double p_max_wav_mb) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	Vector<String> files;
	_scan_wav_files(abs_dir, files);
	Array warnings;
	for (int i = 0; i < files.size(); i++) {
		Ref<FileAccess> fa = FileAccess::open(files[i], FileAccess::READ);
		if (fa.is_null()) {
			continue;
		}
		const double mb = double(fa->get_length()) / (1024.0 * 1024.0);
		const String low = files[i].to_lower();
		const bool looks_like_music = low.contains("music") || low.contains("bgm") || low.contains("ost") || low.contains("theme");
		if (mb >= p_max_wav_mb || (looks_like_music && mb >= 0.5)) {
			Dictionary w;
			w["path"] = files[i];
			w["size_mb"] = mb;
			w["likely_music"] = looks_like_music;
			w["recommendation"] = "Convert long WAV to OGG Vorbis / Opus streaming to save RAM and disk space.";
			warnings.push_back(w);
		}
	}
	return warnings;
}
