/**************************************************************************/
/*  hybrid_wizard_doctor.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"

class Node;

// #89 + #110: 4-Step Quick Setup Wizard + Handheld 800p Profile (Steam Deck / ROG Ally).
class HybridQuickSetupWizard : public RefCounted {
	GDCLASS(HybridQuickSetupWizard, RefCounted);

public:
	enum VisualStyle {
		STYLE_REALISTIC = 0,
		STYLE_ANIME_TOON = 1,
		STYLE_STYLIZED = 2,
	};
	enum WorldScale {
		SCALE_LEVELS = 0,
		SCALE_OPEN_WORLD = 1,
	};
	enum HardwareTarget {
		TARGET_DESKTOP_MID_RX580 = 0,
		TARGET_DESKTOP_HIGH = 1,
		TARGET_HANDHELD_800P = 2,
		TARGET_LOW_SPEC = 3,
	};

protected:
	static void _bind_methods();

public:
	static Dictionary build_recommended_settings(int p_style = STYLE_REALISTIC, int p_scale = SCALE_OPEN_WORLD, int p_target = TARGET_DESKTOP_MID_RX580, int p_audio_profile = 0);
	static Dictionary apply_to_project_settings(int p_style = STYLE_REALISTIC, int p_scale = SCALE_OPEN_WORLD, int p_target = TARGET_DESKTOP_MID_RX580, int p_audio_profile = 0, bool p_save_project_godot = false);

	HybridQuickSetupWizard() = default;
};

VARIANT_ENUM_CAST(HybridQuickSetupWizard::VisualStyle);
VARIANT_ENUM_CAST(HybridQuickSetupWizard::WorldScale);
VARIANT_ENUM_CAST(HybridQuickSetupWizard::HardwareTarget);

// #90 + #92 + #100: 1-Click Starter Kit Prefabs, Main/Pause/Options UI Generator & Runnable Sample Scenes.
class HybridStarterKit : public RefCounted {
	GDCLASS(HybridStarterKit, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_available_prefabs();
	static Node *create_prefab(const String &p_prefab_name);
	static Node *create_menus_ui();
	static PackedStringArray get_available_samples();
	static Node *create_sample_scene(const String &p_sample_name);

	HybridStarterKit() = default;
};

// #97 + #98: Hybrid Doctor (Project/Scene Auditor + Auto-Fix) & Smart 3D Importer Config.
class HybridDoctor : public RefCounted {
	GDCLASS(HybridDoctor, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary audit_project(const String &p_project_dir = String(), Node *p_scene_root = nullptr);
	static Dictionary auto_fix_project(const String &p_project_dir);
	static Dictionary build_smart_3d_import_config(const String &p_asset_path, bool p_use_toon_material = false, int p_vhacd_preset = 1);
	// P026: Visual VRAM Texture Auditor + 1-click .import optimizer (downscale_2k, force_bc7, enable_mipmaps).
	static Array audit_textures_vram(const String &p_project_dir);
	static Dictionary optimize_texture_import(const String &p_texture_path, const String &p_action);
	// P065: Automated Pre-Release Checklist (icon, resolution, debug flags, broken links).
	static Dictionary audit_pre_release(const String &p_project_dir);
	// P084: Recommended GPU target budgets (RX 580 8GB, Steam Deck 800p, RTX 3060+).
	static Dictionary get_gpu_budget_guide(const String &p_profile_name = String());
	// P057: Detector of heavy uncompressed .wav audio files (e.g. long music left as WAV).
	static Array audit_uncompressed_audio(const String &p_project_dir, double p_max_wav_mb = 2.0);

	HybridDoctor() = default;
};
