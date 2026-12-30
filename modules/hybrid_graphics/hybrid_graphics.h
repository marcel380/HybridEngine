/**************************************************************************/
/*  hybrid_graphics.h                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "hybrid_upscaler_backend.h"

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "scene/resources/environment.h"

class Node;
class Viewport;

class HybridGraphics : public Object {
	GDCLASS(HybridGraphics, Object);

public:
	enum Preset {
		PRESET_CUSTOM = 0,
		PRESET_PERFORMANCE = 1,
		PRESET_BALANCED = 2,
		PRESET_ULTRA = 3,
	};

	enum RayTracingGIMode {
		GI_DISABLED = 0,
		GI_IBL_PROBES = 1,
		GI_SOFTWARE_RT = 2,
		GI_SOFTWARE_RT_HIGH = 3,
		GI_AUTO = 4,
	};

	enum ShadowQuality {
		SHADOW_STANDARD_2K = 0,
		SHADOW_DETAILED_4K = 1,
		SHADOW_CINEMATIC_8K = 2,
	};

	enum UpscalingMode {
		UPSCALING_OFF = 0,
		UPSCALING_FSR2_QUALITY = 1,
		UPSCALING_FSR2_BALANCED = 2,
		UPSCALING_FSR2_PERFORMANCE = 3,
		UPSCALING_FSR_ULTRA_PERFORMANCE = 4,
	};

	enum UpscalingBackend {
		BACKEND_AUTO_FSR2 = 0,
		BACKEND_FSR1 = 1,
		BACKEND_FSR2 = 2,
		BACKEND_XESS_INTERFACE = 3,
		BACKEND_DLSS_INTERFACE = 4,
	};

private:
	struct HybridSettingsState {
		bool enabled = false;
		int preset = PRESET_CUSTOM;
		int ray_tracing_gi = GI_DISABLED;
		bool detailed_shadows = false;
		int shadow_quality = SHADOW_DETAILED_4K;
		bool shadow_texel_snapping = true;
		float foliage_shadow_max_distance = 45.0f;
		bool advanced_reflections = false;
		bool volumetric_atmosphere = false;
		bool cinematic_post_fx = false;
		int upscaling_mode = UPSCALING_OFF;
		float upscaling_sharpness = 0.25f;
		int upscaling_backend = BACKEND_AUTO_FSR2;
		bool override_world_environment = false;
		bool auto_realistic_sky = false;
		bool occlusion_and_lod_boost = false;
		bool enhanced_3d_physics = false;
		bool physics_interpolation_3d = false;

		bool operator==(const HybridSettingsState &p_other) const {
			return enabled == p_other.enabled &&
					preset == p_other.preset &&
					ray_tracing_gi == p_other.ray_tracing_gi &&
					detailed_shadows == p_other.detailed_shadows &&
					shadow_quality == p_other.shadow_quality &&
					shadow_texel_snapping == p_other.shadow_texel_snapping &&
					Math::is_equal_approx(foliage_shadow_max_distance, p_other.foliage_shadow_max_distance) &&
					advanced_reflections == p_other.advanced_reflections &&
					volumetric_atmosphere == p_other.volumetric_atmosphere &&
					cinematic_post_fx == p_other.cinematic_post_fx &&
					upscaling_mode == p_other.upscaling_mode &&
					Math::is_equal_approx(upscaling_sharpness, p_other.upscaling_sharpness) &&
					upscaling_backend == p_other.upscaling_backend &&
					override_world_environment == p_other.override_world_environment &&
					auto_realistic_sky == p_other.auto_realistic_sky &&
					occlusion_and_lod_boost == p_other.occlusion_and_lod_boost &&
					enhanced_3d_physics == p_other.enhanced_3d_physics &&
					physics_interpolation_3d == p_other.physics_interpolation_3d;
		}
		bool operator!=(const HybridSettingsState &p_other) const {
			return !(*this == p_other);
		}
	};

	struct EnvironmentSnapshot {
		bool sdfgi_enabled = false;
		bool sdfgi_use_occlusion = false;
		float sdfgi_bounce_feedback = 0.5f;
		bool sdfgi_read_sky_light = true;
		int sdfgi_cascades = 4;
		float sdfgi_min_cell_size = 0.2f;
		Environment::SDFGIYScale sdfgi_y_scale = Environment::SDFGI_Y_SCALE_75_PERCENT;

		bool ssil_enabled = false;
		float ssil_radius = 5.0f;
		float ssil_intensity = 1.0f;
		float ssil_sharpness = 0.98f;

		bool ssr_enabled = false;
		int ssr_max_steps = 64;
		float ssr_fade_in = 0.15f;
		float ssr_fade_out = 2.0f;
		float ssr_depth_tolerance = 0.5f;

		bool volumetric_fog_enabled = false;
		float volumetric_fog_density = 0.05f;
		float volumetric_fog_length = 64.0f;
		bool volumetric_fog_temporal_reproject = true;
		float volumetric_fog_temporal_reproject_amount = 0.9f;

		Environment::ToneMapper tone_mapper = Environment::TONE_MAPPER_LINEAR;
		bool glow_enabled = false;
		float glow_intensity = 0.3f;
		float glow_bloom = 0.0f;
		Environment::GlowBlendMode glow_blend_mode = Environment::GLOW_BLEND_MODE_SCREEN;
	};

	static inline HybridGraphics *singleton = nullptr;

	bool has_snapshot = false;
	bool is_applying = false;
	bool scene_tree_connected = false;
	int last_preset = PRESET_CUSTOM;

	HybridSettingsState last_state;
	HashMap<String, Variant> original_project_settings;
	HashMap<ObjectID, EnvironmentSnapshot> original_environments;

	// Runtime snapshot for Engine / SceneTree / root Viewport.
	int orig_max_physics_steps = 8;
	double orig_physics_jitter_fix = 0.5;
	bool orig_physics_interpolation = false;
	bool has_viewport_snapshot = false;
	int orig_vp_msaa_3d = 0;
	bool orig_vp_use_taa = false;
	int orig_vp_screen_space_aa = 0;
	bool orig_vp_use_debanding = false;
	int orig_vp_aniso_level = 2;
	bool orig_vp_occlusion_culling = false;
	float orig_vp_mesh_lod_threshold = 1.0f;
	int orig_vp_pos_shadow_atlas_size = 4096;
	int orig_vp_scaling_3d_mode = 0;
	float orig_vp_scaling_3d_scale = 1.0f;
	float orig_vp_fsr_sharpness = 0.2f;

	Ref<Environment> auto_fallback_env;
	bool auto_fallback_attached = false;

	// T008: Extensible Upscaling/FrameGen backend registry.
	mutable HashMap<StringName, Ref<HybridUpscalerBackend>> upscaler_backends;
	StringName active_upscaler_backend_id = StringName("fsr2");
	void _ensure_default_upscalers() const;

	HybridSettingsState _read_settings_state() const;
	void _capture_original_snapshot();
	void _restore_setting_key(const String &p_key);
	void _set_setting_tracked(const String &p_key, const Variant &p_value);
	void _populate_preset_settings(int p_preset_id);
	void _apply_active_state(const HybridSettingsState &p_state, bool p_emit_signal);
	void _apply_gi_settings(const HybridSettingsState &p_state);
	void _apply_shadow_settings(const HybridSettingsState &p_state, Viewport *p_root_vp);
	void _apply_reflection_settings(const HybridSettingsState &p_state);
	void _apply_volumetric_settings(const HybridSettingsState &p_state);
	void _apply_post_fx_settings(const HybridSettingsState &p_state, Viewport *p_root_vp);
	void _apply_upscaling_settings(const HybridSettingsState &p_state, Viewport *p_root_vp);
	void _apply_occlusion_lod_settings(const HybridSettingsState &p_state, Viewport *p_root_vp);
	void _apply_physics_settings(const HybridSettingsState &p_state);
	void _apply_to_active_world_environment();
	void _ensure_auto_realistic_sky(bool p_enable);
	void _restore_all_tracked_environments();
	void _ensure_scene_tree_connected();
	void _on_scene_changed();
	void _on_node_added(Node *p_node);
	Viewport *_get_root_viewport() const;
	String _resolve_active_gi_mode_name(int p_requested_mode, bool p_hw_rt) const;
	Dictionary _build_summary(const HybridSettingsState &p_state) const;

protected:
	static void _bind_methods();

public:
	static HybridGraphics *get_singleton() { return singleton; }

	void _on_deferred_init();
	void _on_project_settings_changed();
	void _disconnect_signals();

	void set_enabled(bool p_enabled);
	bool is_enabled() const;

	void apply_preset(int p_preset_id);
	void set_ray_tracing_gi_mode(int p_mode);
	void set_detailed_shadows(bool p_enabled);
	void set_advanced_reflections(bool p_enabled);
	void set_volumetric_atmosphere(bool p_enabled);
	void set_cinematic_post_fx(bool p_enabled);
	void set_occlusion_and_lod_boost(bool p_enabled);
	void set_enhanced_3d_physics(bool p_enabled);

	void apply_from_project_settings();
	void restore_original_settings();

	void apply_to_environment(const Ref<Environment> &p_env);
	void restore_environment(const Ref<Environment> &p_env);

	bool has_hardware_raytracing() const;
	Dictionary get_raytracing_diagnostics() const;
	Dictionary get_active_capabilities() const;

	void set_upscaling_mode(int p_mode, float p_sharpness = 0.25f);
	int get_upscaling_mode() const;
	bool register_upscaler_backend(const Ref<HybridUpscalerBackend> &p_backend);
	void unregister_upscaler_backend(const StringName &p_backend_id);
	PackedStringArray get_registered_upscaler_backends() const;
	Ref<HybridUpscalerBackend> get_upscaler_backend(const StringName &p_backend_id) const;
	bool select_upscaler_backend(const StringName &p_backend_id);
	StringName get_active_upscaler_backend_id() const { return active_upscaler_backend_id; }
	void configure_directional_light_shadows(Node *p_light, bool p_stabilize_cascades = true) const;
	Dictionary auto_detect_optimal_preset(bool p_apply = false);

	HybridGraphics();
	~HybridGraphics();
};

VARIANT_ENUM_CAST(HybridGraphics::Preset);
VARIANT_ENUM_CAST(HybridGraphics::RayTracingGIMode);
VARIANT_ENUM_CAST(HybridGraphics::ShadowQuality);
VARIANT_ENUM_CAST(HybridGraphics::UpscalingMode);
VARIANT_ENUM_CAST(HybridGraphics::UpscalingBackend);
