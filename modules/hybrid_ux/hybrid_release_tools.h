/**************************************************************************/
/*  hybrid_release_tools.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/gui/control.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/node.h"

class ColorRect;
class Shader;
class ShaderMaterial;
class VBoxContainer;

// T091, T092, T095, T097, T099, T100: Cross-platform Asset Cooking, Tree-Shaking, Shader Parity, Steam Deck & Telemetry.
class HybridAssetCooker : public RefCounted {
	GDCLASS(HybridAssetCooker, RefCounted);

protected:
	static void _bind_methods();

public:
	// T091: Non-destructive per-platform texture cooking profiles (desktop=BC7, mobile/web=ASTC/WebP + mipmaps).
	static Dictionary cook_project_profile(const String &p_project_dir, const String &p_platform_profile = "desktop");
	// T092: Static usage analysis for tree-shaking unused hybrid_* modules.
	static Dictionary analyze_used_hybrid_modules(const String &p_project_dir);
	// T095: Vulkan 1.3 + D3D12 shader parity audit across hybrid_water, hybrid_render & hybrid_world.
	static Dictionary audit_shader_parity(const String &p_root_dir);
	// T097: Linux / Steam Deck / Proton validator (case sensitivity, 800p, gamepad, shaders).
	static Dictionary validate_linux_steam_deck(const String &p_project_dir);
	// T099: Local opt-in anonymous beta telemetry summary JSON exporter.
	static Dictionary export_beta_telemetry(const String &p_output_path, const Dictionary &p_metrics = Dictionary());
	// T100: Godot 4.8 backwards compatibility check (project.godot SHA-256 & graphics/enabled == false).
	static Dictionary verify_godot48_compat(const String &p_project_dir);

	HybridAssetCooker() = default;
};

// T093: Differential binary patch generator & SHA-256 verified patcher for exported builds.
class HybridGamePatcher : public RefCounted {
	GDCLASS(HybridGamePatcher, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary create_differential_patch(const String &p_old_dir, const String &p_new_dir, const String &p_output_patch_zip);
	static Dictionary apply_differential_patch(const String &p_target_dir, const String &p_patch_zip);

	HybridGamePatcher() = default;
};

// T094: Official Sandboxed Modding API loading external .pck mods with mod.json priority & version checks.
class HybridModManager : public Node {
	GDCLASS(HybridModManager, Node);

private:
	Array loaded_mods;
	String engine_version = "4.0.0";

	static bool _is_safe_relative_path(const String &p_rel);

protected:
	static void _bind_methods();

public:
	void set_engine_version(const String &p_ver) { engine_version = p_ver; }
	String get_engine_version() const { return engine_version; }

	Array scan_mods(const String &p_mods_dir = "user://mods") const;
	Dictionary load_mod_from_manifest(const String &p_manifest_path);
	Dictionary load_all_mods(const String &p_mods_dir = "user://mods");
	Array get_loaded_mods() const { return loaded_mods; }
	bool is_mod_loaded(const String &p_mod_id) const;
	void clear_loaded_mods() { loaded_mods.clear(); }

	HybridModManager() = default;
};

// T096: Engine-level Accessibility (Protanopia/Deuteranopia/Tritanopia shader, native TTS hook & global UI scale).
class HybridAccessibility : public CanvasLayer {
	GDCLASS(HybridAccessibility, CanvasLayer);

public:
	enum ColorblindMode {
		MODE_NONE = 0,
		MODE_PROTANOPIA = 1,
		MODE_DEUTERANOPIA = 2,
		MODE_TRITANOPIA = 3,
	};

private:
	static Ref<Shader> shared_cb_shader;
	ColorblindMode colorblind_mode = MODE_NONE;
	float colorblind_intensity = 1.0f;
	float global_ui_scale = 1.0f;
	ColorRect *overlay_rect = nullptr;
	Ref<ShaderMaterial> cb_material;

	void _ensure_overlay();
	void _update_shader_params();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	static void cleanup_shared_shader();

	void set_colorblind_mode(ColorblindMode p_mode);
	ColorblindMode get_colorblind_mode() const { return colorblind_mode; }

	void set_colorblind_intensity(float p_intensity);
	float get_colorblind_intensity() const { return colorblind_intensity; }

	void set_global_ui_scale(float p_scale);
	float get_global_ui_scale() const { return global_ui_scale; }

	bool speak_tts(const String &p_text, bool p_interrupt = true) const;
	Dictionary get_accessibility_state() const;

	HybridAccessibility();
};

VARIANT_ENUM_CAST(HybridAccessibility::ColorblindMode);

// T098: SHA-256 Package Integrity manifest generator, startup verifier & signing hook.
class HybridPackageIntegrity : public RefCounted {
	GDCLASS(HybridPackageIntegrity, RefCounted);

protected:
	static void _bind_methods();

public:
	static String compute_file_sha256(const String &p_file_path);
	static Dictionary generate_manifest(const String &p_base_dir, const PackedStringArray &p_relative_files, const String &p_manifest_path, const String &p_signature_hook = String());
	static Dictionary verify_manifest(const String &p_manifest_path, const String &p_base_dir = String());

	HybridPackageIntegrity() = default;
};

// P092: Auto-generated Controls UI Screen adapting live to AZERTY/QWERTY/QWERTZ & Gamepad icons.
class HybridControlsScreen : public Control {
	GDCLASS(HybridControlsScreen, Control);

private:
	VBoxContainer *list_box = nullptr;

protected:
	static void _bind_methods();

public:
	Array rebuild_controls_view(int p_layout_override = -1, int p_device_override = -1);

	HybridControlsScreen();
};

// P096: Automated Playtest Smoke Bot detecting void falls, stuck states & script errors.
class HybridSmokeBot : public Node {
	GDCLASS(HybridSmokeBot, Node);

private:
	PackedVector3Array waypoints;
	int current_waypoint = 0;
	real_t void_y_threshold = -20.0;
	real_t stuck_distance_epsilon = 0.05;
	int stuck_ticks_threshold = 30;
	int stuck_ticks = 0;
	Vector3 last_pos;
	bool has_last_pos = false;

	int void_falls = 0;
	int stuck_events = 0;
	int waypoints_reached = 0;
	PackedStringArray recorded_errors;

protected:
	static void _bind_methods();

public:
	void reset_bot(const PackedVector3Array &p_waypoints = PackedVector3Array());
	void set_void_y_threshold(real_t p_y) { void_y_threshold = p_y; }
	Dictionary step_bot(const Vector3 &p_agent_pos, real_t p_reach_radius = 1.5);
	void report_script_error(const String &p_err) { recorded_errors.push_back(p_err); }
	Dictionary get_report() const;

	HybridSmokeBot() = default;
};

// P100: Safe Boot Diagnostics detecting startup crashes and providing a safe fallback graphics profile.
class HybridSafeBoot : public RefCounted {
	GDCLASS(HybridSafeBoot, RefCounted);

protected:
	static void _bind_methods();

public:
	static bool mark_boot_start(const String &p_sentinel_path = "user://.hybrid_boot.lock");
	static bool mark_boot_success(const String &p_sentinel_path = "user://.hybrid_boot.lock");
	static bool did_previous_boot_crash(const String &p_sentinel_path = "user://.hybrid_boot.lock");
	static Dictionary get_safe_boot_profile();

	HybridSafeBoot() = default;
};

// P093, P094, P095, P097, P098, P099: Portable packaging, Smart Loading Screen, Credits, Public Demo, Store Audit & Pre-Export Optimizer.
class HybridReleaseTools : public RefCounted {
	GDCLASS(HybridReleaseTools, RefCounted);

protected:
	static void _bind_methods();

public:
	// P093: 1-Click Portable ZIP packaging & archive verification.
	static Dictionary package_portable_build(const String &p_build_dir, const String &p_out_zip, const String &p_required_exe = String());
	// P094: Smart Loading Screen generator connected to HybridAsyncLoader progress & biome tips.
	static Control *create_loading_screen_control(const PackedStringArray &p_tips = PackedStringArray(), const String &p_biome_name = "Overworld");
	// P095: Credits parser (.json / .txt) and scrollable UI builder.
	static Array parse_credits_text(const String &p_text);
	static Control *create_credits_control(const String &p_credits_text_or_path);
	// P097: Export Public Demo filtered scene manifest without duplicating the project.
	static Dictionary export_public_demo_manifest(const String &p_project_dir, const PackedStringArray &p_allowed_scenes, const String &p_out_manifest_path);
	// P098: Steam / itch.io distribution readiness check.
	static Dictionary audit_store_readiness(const String &p_project_dir, const String &p_store = "steam");
	// P099: Guided Pre-Export Optimizer running HybridDoctor + VRAM + WAV + Free RAM checks.
	static Dictionary run_pre_export_optimizer(const String &p_project_dir);

	HybridReleaseTools() = default;
};
