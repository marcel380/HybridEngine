/**************************************************************************/
/*  hybrid_graphics.cpp                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_graphics.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "scene/main/node.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/light_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/resources/3d/sky_material.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/sky.h"
#endif // _3D_DISABLED

#include "core/os/os.h"

namespace {

constexpr const char *K_ENABLED = "hybrid_engine/graphics/enabled";
constexpr const char *K_PRESET = "hybrid_engine/graphics/preset";
constexpr const char *K_RAY_TRACING_GI = "hybrid_engine/graphics/ray_tracing_gi";
constexpr const char *K_DETAILED_SHADOWS = "hybrid_engine/graphics/detailed_shadows";
constexpr const char *K_SHADOW_QUALITY = "hybrid_engine/graphics/shadow_quality";
constexpr const char *K_SHADOW_TEXEL_SNAPPING = "hybrid_engine/graphics/shadow_texel_snapping";
constexpr const char *K_FOLIAGE_SHADOW_DIST = "hybrid_engine/graphics/foliage_shadow_max_distance";
constexpr const char *K_ADVANCED_REFLECTIONS = "hybrid_engine/graphics/advanced_reflections";
constexpr const char *K_VOLUMETRIC_ATMOSPHERE = "hybrid_engine/graphics/volumetric_atmosphere";
constexpr const char *K_CINEMATIC_POST_FX = "hybrid_engine/graphics/cinematic_post_fx";
constexpr const char *K_UPSCALING_MODE = "hybrid_engine/graphics/upscaling_mode";
constexpr const char *K_UPSCALING_SHARPNESS = "hybrid_engine/graphics/upscaling_sharpness";
constexpr const char *K_UPSCALING_BACKEND = "hybrid_engine/graphics/upscaling_backend";
constexpr const char *K_OVERRIDE_WORLD_ENV = "hybrid_engine/graphics/override_world_environment";
constexpr const char *K_AUTO_REALISTIC_SKY = "hybrid_engine/graphics/auto_realistic_sky";
constexpr const char *K_OCCLUSION_LOD = "hybrid_engine/graphics/occlusion_and_lod_boost";
constexpr const char *K_ENHANCED_PHYSICS = "hybrid_engine/physics/enhanced_3d_physics";
constexpr const char *K_PHYSICS_INTERP_3D = "hybrid_engine/physics/physics_interpolation_3d";

// All standard Godot ProjectSettings keys managed by HybridGraphics.
static const char *MANAGED_SETTING_KEYS[] = {
	"rendering/lights_and_shadows/directional_shadow/size",
	"rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality",
	"rendering/lights_and_shadows/positional_shadow/atlas_size",
	"rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality",
	"rendering/lights_and_shadows/tighter_shadow_caster_culling",
	"rendering/lights_and_shadows/contact_shadow/enabled",
	"rendering/lights_and_shadows/contact_shadow/shadow_length",
	"rendering/global_illumination/gi/use_half_resolution",
	"rendering/global_illumination/voxel_gi/quality",
	"rendering/global_illumination/sdfgi/probe_ray_count",
	"rendering/global_illumination/sdfgi/frames_to_converge",
	"rendering/global_illumination/sdfgi/frames_to_update_lights",
	"rendering/environment/ssil/quality",
	"rendering/environment/ssil/half_size",
	"rendering/environment/screen_space_reflection/half_size",
	"rendering/reflections/specular_occlusion/enabled",
	"rendering/reflections/reflection_atlas/reflection_size",
	"rendering/environment/volumetric_fog/volume_size",
	"rendering/environment/volumetric_fog/volume_depth",
	"rendering/environment/volumetric_fog/use_filter",
	"rendering/anti_aliasing/quality/msaa_3d",
	"rendering/anti_aliasing/quality/use_taa",
	"rendering/anti_aliasing/quality/screen_space_aa",
	"rendering/anti_aliasing/quality/use_debanding",
	"rendering/textures/default_filters/anisotropic_filtering_level",
	"rendering/textures/default_filters/texture_mipmap_bias",
	"rendering/scaling_3d/mode",
	"rendering/scaling_3d/scale",
	"rendering/scaling_3d/fsr_sharpness",
	"rendering/occlusion_culling/use_occlusion_culling",
	"rendering/mesh_lod/lod_change/threshold_pixels",
	"physics/common/max_physics_steps_per_frame",
	"physics/common/physics_interpolation",
};

} // namespace

HybridGraphics::HybridGraphics() {
	singleton = this;
}

HybridGraphics::~HybridGraphics() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridGraphics::_disconnect_signals() {
	if (ProjectSettings::get_singleton()) {
		Callable cb = callable_mp(this, &HybridGraphics::_on_project_settings_changed);
		if (ProjectSettings::get_singleton()->is_connected(SNAME("settings_changed"), cb)) {
			ProjectSettings::get_singleton()->disconnect(SNAME("settings_changed"), cb);
		}
	}

	if (scene_tree_connected && SceneTree::get_singleton()) {
		Callable scene_cb = callable_mp(this, &HybridGraphics::_on_scene_changed);
		if (SceneTree::get_singleton()->is_connected(SNAME("scene_changed"), scene_cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("scene_changed"), scene_cb);
		}
		Callable node_cb = callable_mp(this, &HybridGraphics::_on_node_added);
		if (SceneTree::get_singleton()->is_connected(SNAME("node_added"), node_cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("node_added"), node_cb);
		}
		scene_tree_connected = false;
	}
}

HybridGraphics::HybridSettingsState HybridGraphics::_read_settings_state() const {
	HybridSettingsState s;
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return s;
	}
	s.enabled = bool(ps->get_setting(K_ENABLED, false));
	s.preset = CLAMP(int(ps->get_setting(K_PRESET, PRESET_CUSTOM)), int(PRESET_CUSTOM), int(PRESET_ULTRA));
	s.ray_tracing_gi = CLAMP(int(ps->get_setting(K_RAY_TRACING_GI, GI_DISABLED)), int(GI_DISABLED), int(GI_AUTO));
	s.detailed_shadows = bool(ps->get_setting(K_DETAILED_SHADOWS, false));
	s.shadow_quality = CLAMP(int(ps->get_setting(K_SHADOW_QUALITY, SHADOW_DETAILED_4K)), int(SHADOW_STANDARD_2K), int(SHADOW_CINEMATIC_8K));
	s.shadow_texel_snapping = bool(ps->get_setting(K_SHADOW_TEXEL_SNAPPING, true));
	s.foliage_shadow_max_distance = CLAMP(float(ps->get_setting(K_FOLIAGE_SHADOW_DIST, 45.0f)), 8.0f, 256.0f);
	s.advanced_reflections = bool(ps->get_setting(K_ADVANCED_REFLECTIONS, false));
	s.volumetric_atmosphere = bool(ps->get_setting(K_VOLUMETRIC_ATMOSPHERE, false));
	s.cinematic_post_fx = bool(ps->get_setting(K_CINEMATIC_POST_FX, false));
	s.upscaling_mode = CLAMP(int(ps->get_setting(K_UPSCALING_MODE, UPSCALING_OFF)), int(UPSCALING_OFF), int(UPSCALING_FSR_ULTRA_PERFORMANCE));
	s.upscaling_sharpness = CLAMP(float(ps->get_setting(K_UPSCALING_SHARPNESS, 0.25f)), 0.0f, 2.0f);
	s.upscaling_backend = CLAMP(int(ps->get_setting(K_UPSCALING_BACKEND, BACKEND_AUTO_FSR2)), int(BACKEND_AUTO_FSR2), int(BACKEND_DLSS_INTERFACE));
	s.override_world_environment = bool(ps->get_setting(K_OVERRIDE_WORLD_ENV, false));
	s.auto_realistic_sky = bool(ps->get_setting(K_AUTO_REALISTIC_SKY, false));
	s.occlusion_and_lod_boost = bool(ps->get_setting(K_OCCLUSION_LOD, false));
	s.enhanced_3d_physics = bool(ps->get_setting(K_ENHANCED_PHYSICS, false));
	s.physics_interpolation_3d = bool(ps->get_setting(K_PHYSICS_INTERP_3D, false));
	return s;
}

Viewport *HybridGraphics::_get_root_viewport() const {
	SceneTree *tree = SceneTree::get_singleton();
	if (!tree) {
		return nullptr;
	}
	return tree->get_root();
}

void HybridGraphics::_capture_original_snapshot() {
	if (has_snapshot) {
		return;
	}
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	original_project_settings.clear();
	for (const char *key_cstr : MANAGED_SETTING_KEYS) {
		String key(key_cstr);
		if (ps->has_setting(key)) {
			original_project_settings[key] = ps->get_setting(key);
		}
	}

	if (Engine::get_singleton()) {
		orig_max_physics_steps = Engine::get_singleton()->get_max_physics_steps_per_frame();
		orig_physics_jitter_fix = Engine::get_singleton()->get_physics_jitter_fix();
	}
	if (SceneTree::get_singleton()) {
		orig_physics_interpolation = SceneTree::get_singleton()->is_physics_interpolation_enabled();
	}

	Viewport *vp = _get_root_viewport();
	if (vp) {
		has_viewport_snapshot = true;
		orig_vp_msaa_3d = int(vp->get_msaa_3d());
		orig_vp_use_taa = vp->is_using_taa();
		orig_vp_screen_space_aa = int(vp->get_screen_space_aa());
		orig_vp_use_debanding = vp->is_using_debanding();
		orig_vp_aniso_level = int(vp->get_anisotropic_filtering_level());
		orig_vp_occlusion_culling = vp->is_using_occlusion_culling();
		orig_vp_mesh_lod_threshold = vp->get_mesh_lod_threshold();
		orig_vp_pos_shadow_atlas_size = vp->get_positional_shadow_atlas_size();
		orig_vp_scaling_3d_mode = int(vp->get_scaling_3d_mode());
		orig_vp_scaling_3d_scale = vp->get_scaling_3d_scale();
		orig_vp_fsr_sharpness = vp->get_fsr_sharpness();
	} else {
		has_viewport_snapshot = false;
	}

	has_snapshot = true;
}

void HybridGraphics::_restore_setting_key(const String &p_key) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	if (original_project_settings.has(p_key)) {
		ps->set_setting(p_key, original_project_settings[p_key]);
	}
}

void HybridGraphics::_set_setting_tracked(const String &p_key, const Variant &p_value) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	if (ps->has_setting(p_key)) {
		ps->set_setting(p_key, p_value);
	}
}

void HybridGraphics::_populate_preset_settings(int p_preset_id) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	switch (p_preset_id) {
		case PRESET_PERFORMANCE: {
			ps->set_setting(K_RAY_TRACING_GI, int(GI_IBL_PROBES));
			ps->set_setting(K_DETAILED_SHADOWS, false);
			ps->set_setting(K_SHADOW_QUALITY, int(SHADOW_STANDARD_2K));
			ps->set_setting(K_ADVANCED_REFLECTIONS, false);
			ps->set_setting(K_VOLUMETRIC_ATMOSPHERE, false);
			ps->set_setting(K_CINEMATIC_POST_FX, true);
			ps->set_setting(K_OCCLUSION_LOD, true);
		} break;
		case PRESET_BALANCED: {
			ps->set_setting(K_RAY_TRACING_GI, int(GI_SOFTWARE_RT));
			ps->set_setting(K_DETAILED_SHADOWS, true);
			ps->set_setting(K_SHADOW_QUALITY, int(SHADOW_DETAILED_4K));
			ps->set_setting(K_ADVANCED_REFLECTIONS, true);
			ps->set_setting(K_VOLUMETRIC_ATMOSPHERE, true);
			ps->set_setting(K_CINEMATIC_POST_FX, true);
			ps->set_setting(K_OCCLUSION_LOD, true);
		} break;
		case PRESET_ULTRA: {
			ps->set_setting(K_RAY_TRACING_GI, int(GI_SOFTWARE_RT_HIGH));
			ps->set_setting(K_DETAILED_SHADOWS, true);
			ps->set_setting(K_SHADOW_QUALITY, int(SHADOW_CINEMATIC_8K));
			ps->set_setting(K_ADVANCED_REFLECTIONS, true);
			ps->set_setting(K_VOLUMETRIC_ATMOSPHERE, true);
			ps->set_setting(K_CINEMATIC_POST_FX, true);
			ps->set_setting(K_OCCLUSION_LOD, true);
		} break;
		case PRESET_CUSTOM:
		default:
			// Switching back to Custom preserves all user-configured child keys.
			break;
	}
}

void HybridGraphics::_on_deferred_init() {
	_ensure_scene_tree_connected();
	HybridSettingsState current = _read_settings_state();
	last_preset = current.preset;
	last_state = current;

	// Strict default compatibility: do nothing when hybrid_engine/graphics/enabled is false.
	if (!current.enabled) {
		return;
	}

	apply_from_project_settings();
}

void HybridGraphics::_ensure_scene_tree_connected() {
	if (scene_tree_connected || !SceneTree::get_singleton()) {
		return;
	}
	SceneTree *tree = SceneTree::get_singleton();
	tree->connect(SNAME("scene_changed"), callable_mp(this, &HybridGraphics::_on_scene_changed));
	tree->connect(SNAME("node_added"), callable_mp(this, &HybridGraphics::_on_node_added));
	scene_tree_connected = true;
}

void HybridGraphics::_on_scene_changed() {
	if (is_applying) {
		return;
	}
	HybridSettingsState state = _read_settings_state();
	if (state.enabled && state.override_world_environment) {
		_apply_to_active_world_environment();
	}
}

void HybridGraphics::_on_node_added(Node *p_node) {
#ifndef _3D_DISABLED
	if (is_applying || !p_node) {
		return;
	}
	WorldEnvironment *we = Object::cast_to<WorldEnvironment>(p_node);
	if (!we) {
		return;
	}
	HybridSettingsState state = _read_settings_state();
	if (state.enabled && state.override_world_environment && we->get_environment().is_valid()) {
		apply_to_environment(we->get_environment());
	}
#endif // _3D_DISABLED
}

void HybridGraphics::_on_project_settings_changed() {
	if (is_applying) {
		return;
	}

	HybridSettingsState current = _read_settings_state();
	if (current == last_state) {
		return;
	}

	is_applying = true;

	// If preset changed to 1..3, pre-fill the child keys cleanly.
	if (current.preset != last_preset) {
		last_preset = current.preset;
		if (current.preset != PRESET_CUSTOM) {
			_populate_preset_settings(current.preset);
			current = _read_settings_state();
		}
	}

	if (!current.enabled) {
		if (has_snapshot) {
			is_applying = false;
			restore_original_settings();
			return;
		}
		last_state = current;
		is_applying = false;
		return;
	}

	_apply_active_state(current, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::_apply_gi_settings(const HybridSettingsState &p_state) {
	RenderingServer *rs = RenderingServer::get_singleton();
	const int requested = p_state.ray_tracing_gi;
	const int effective = (requested == GI_AUTO)
			? (has_hardware_raytracing() ? GI_SOFTWARE_RT_HIGH : GI_SOFTWARE_RT)
			: requested;

	switch (effective) {
		case GI_DISABLED: {
			_restore_setting_key("rendering/global_illumination/gi/use_half_resolution");
			_restore_setting_key("rendering/global_illumination/voxel_gi/quality");
			_restore_setting_key("rendering/global_illumination/sdfgi/probe_ray_count");
			_restore_setting_key("rendering/global_illumination/sdfgi/frames_to_converge");
			_restore_setting_key("rendering/global_illumination/sdfgi/frames_to_update_lights");
			_restore_setting_key("rendering/environment/ssil/quality");
			_restore_setting_key("rendering/environment/ssil/half_size");
			if (rs) {
				ProjectSettings *ps = ProjectSettings::get_singleton();
				if (ps) {
					rs->gi_set_use_half_resolution(bool(ps->get_setting("rendering/global_illumination/gi/use_half_resolution", false)));
					rs->voxel_gi_set_quality(RSE::VoxelGIQuality(int(ps->get_setting("rendering/global_illumination/voxel_gi/quality", 0))));
					rs->environment_set_sdfgi_ray_count(RSE::EnvironmentSDFGIRayCount(int(ps->get_setting("rendering/global_illumination/sdfgi/probe_ray_count", 1))));
					rs->environment_set_sdfgi_frames_to_converge(RSE::EnvironmentSDFGIFramesToConverge(int(ps->get_setting("rendering/global_illumination/sdfgi/frames_to_converge", 5))));
					rs->environment_set_sdfgi_frames_to_update_light(RSE::EnvironmentSDFGIFramesToUpdateLight(int(ps->get_setting("rendering/global_illumination/sdfgi/frames_to_update_lights", 2))));
					rs->environment_set_ssil_quality(
							RSE::EnvironmentSSILQuality(int(ps->get_setting("rendering/environment/ssil/quality", 2))),
							bool(ps->get_setting("rendering/environment/ssil/half_size", true)),
							float(ps->get_setting("rendering/environment/ssil/adaptive_target", 0.5f)),
							int(ps->get_setting("rendering/environment/ssil/blur_passes", 4)),
							float(ps->get_setting("rendering/environment/ssil/fadeout_from", 50.0f)),
							float(ps->get_setting("rendering/environment/ssil/fadeout_to", 300.0f)));
				}
			}
		} break;
		case GI_IBL_PROBES: {
			_set_setting_tracked("rendering/global_illumination/gi/use_half_resolution", true);
			_set_setting_tracked("rendering/global_illumination/voxel_gi/quality", int(RSE::VOXEL_GI_QUALITY_LOW));
			_set_setting_tracked("rendering/environment/ssil/quality", int(RSE::ENV_SSIL_QUALITY_LOW));
			_set_setting_tracked("rendering/environment/ssil/half_size", true);
			if (rs) {
				rs->gi_set_use_half_resolution(true);
				rs->voxel_gi_set_quality(RSE::VOXEL_GI_QUALITY_LOW);
				rs->environment_set_ssil_quality(RSE::ENV_SSIL_QUALITY_LOW, true, 0.5f, 3, 40.0f, 200.0f);
			}
		} break;
		case GI_SOFTWARE_RT: {
			_set_setting_tracked("rendering/global_illumination/gi/use_half_resolution", true);
			_set_setting_tracked("rendering/global_illumination/voxel_gi/quality", int(RSE::VOXEL_GI_QUALITY_LOW));
			_set_setting_tracked("rendering/global_illumination/sdfgi/probe_ray_count", int(RSE::ENV_SDFGI_RAY_COUNT_16));
			_set_setting_tracked("rendering/global_illumination/sdfgi/frames_to_converge", int(RSE::ENV_SDFGI_CONVERGE_IN_15_FRAMES));
			_set_setting_tracked("rendering/global_illumination/sdfgi/frames_to_update_lights", int(RSE::ENV_SDFGI_UPDATE_LIGHT_IN_4_FRAMES));
			_set_setting_tracked("rendering/environment/ssil/quality", int(RSE::ENV_SSIL_QUALITY_MEDIUM));
			_set_setting_tracked("rendering/environment/ssil/half_size", true);
			if (rs) {
				rs->gi_set_use_half_resolution(true);
				rs->voxel_gi_set_quality(RSE::VOXEL_GI_QUALITY_LOW);
				rs->environment_set_sdfgi_ray_count(RSE::ENV_SDFGI_RAY_COUNT_16);
				rs->environment_set_sdfgi_frames_to_converge(RSE::ENV_SDFGI_CONVERGE_IN_15_FRAMES);
				rs->environment_set_sdfgi_frames_to_update_light(RSE::ENV_SDFGI_UPDATE_LIGHT_IN_4_FRAMES);
				rs->environment_set_ssil_quality(RSE::ENV_SSIL_QUALITY_MEDIUM, true, 0.5f, 4, 50.0f, 300.0f);
			}
		} break;
		case GI_SOFTWARE_RT_HIGH:
		default: {
			_set_setting_tracked("rendering/global_illumination/gi/use_half_resolution", false);
			_set_setting_tracked("rendering/global_illumination/voxel_gi/quality", int(RSE::VOXEL_GI_QUALITY_HIGH));
			_set_setting_tracked("rendering/global_illumination/sdfgi/probe_ray_count", int(RSE::ENV_SDFGI_RAY_COUNT_32));
			_set_setting_tracked("rendering/global_illumination/sdfgi/frames_to_converge", int(RSE::ENV_SDFGI_CONVERGE_IN_10_FRAMES));
			_set_setting_tracked("rendering/global_illumination/sdfgi/frames_to_update_lights", int(RSE::ENV_SDFGI_UPDATE_LIGHT_IN_2_FRAMES));
			_set_setting_tracked("rendering/environment/ssil/quality", int(RSE::ENV_SSIL_QUALITY_HIGH));
			_set_setting_tracked("rendering/environment/ssil/half_size", false);
			if (rs) {
				rs->gi_set_use_half_resolution(false);
				rs->voxel_gi_set_quality(RSE::VOXEL_GI_QUALITY_HIGH);
				rs->environment_set_sdfgi_ray_count(RSE::ENV_SDFGI_RAY_COUNT_32);
				rs->environment_set_sdfgi_frames_to_converge(RSE::ENV_SDFGI_CONVERGE_IN_10_FRAMES);
				rs->environment_set_sdfgi_frames_to_update_light(RSE::ENV_SDFGI_UPDATE_LIGHT_IN_2_FRAMES);
				rs->environment_set_ssil_quality(RSE::ENV_SSIL_QUALITY_HIGH, false, 0.65f, 4, 60.0f, 350.0f);
			}
		} break;
	}
}

void HybridGraphics::_apply_shadow_settings(const HybridSettingsState &p_state, Viewport *p_root_vp) {
	RenderingServer *rs = RenderingServer::get_singleton();
	ProjectSettings *ps = ProjectSettings::get_singleton();

	if (!p_state.detailed_shadows) {
		_restore_setting_key("rendering/lights_and_shadows/directional_shadow/size");
		_restore_setting_key("rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality");
		_restore_setting_key("rendering/lights_and_shadows/positional_shadow/atlas_size");
		_restore_setting_key("rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality");
		_restore_setting_key("rendering/lights_and_shadows/tighter_shadow_caster_culling");
		_restore_setting_key("rendering/lights_and_shadows/contact_shadow/enabled");
		_restore_setting_key("rendering/lights_and_shadows/contact_shadow/shadow_length");

		if (rs && ps) {
			int dir_size = int(ps->get_setting("rendering/lights_and_shadows/directional_shadow/size", 4096));
			bool dir_16 = bool(ps->get_setting("rendering/lights_and_shadows/directional_shadow/16_bits", true));
			int dir_q = int(ps->get_setting("rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality", 2));
			int pos_q = int(ps->get_setting("rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality", 2));
			rs->directional_shadow_atlas_set_size(dir_size, dir_16);
			rs->directional_soft_shadow_filter_set_quality(RSE::ShadowQuality(dir_q));
			rs->positional_soft_shadow_filter_set_quality(RSE::ShadowQuality(pos_q));
		}
		if (p_root_vp && has_viewport_snapshot) {
			p_root_vp->set_positional_shadow_atlas_size(orig_vp_pos_shadow_atlas_size);
		}
		return;
	}

	int dir_size = 4096;
	int pos_size = 4096;
	RSE::ShadowQuality filter_q = RSE::SHADOW_QUALITY_SOFT_MEDIUM;
	bool enable_contact = true;
	int contact_len = 1;

	switch (p_state.shadow_quality) {
		case SHADOW_STANDARD_2K:
			dir_size = 2048;
			pos_size = 2048;
			filter_q = RSE::SHADOW_QUALITY_SOFT_LOW;
			enable_contact = false;
			contact_len = 0;
			break;
		case SHADOW_CINEMATIC_8K:
			dir_size = 8192;
			pos_size = 8192;
			filter_q = RSE::SHADOW_QUALITY_SOFT_HIGH;
			enable_contact = true;
			contact_len = 2;
			break;
		case SHADOW_DETAILED_4K:
		default:
			dir_size = 4096;
			pos_size = 4096;
			filter_q = RSE::SHADOW_QUALITY_SOFT_MEDIUM;
			enable_contact = true;
			contact_len = 1;
			break;
	}

	_set_setting_tracked("rendering/lights_and_shadows/directional_shadow/size", dir_size);
	_set_setting_tracked("rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality", int(filter_q));
	_set_setting_tracked("rendering/lights_and_shadows/positional_shadow/atlas_size", pos_size);
	_set_setting_tracked("rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality", int(filter_q));
	_set_setting_tracked("rendering/lights_and_shadows/tighter_shadow_caster_culling", true);
	_set_setting_tracked("rendering/lights_and_shadows/contact_shadow/enabled", enable_contact);
	_set_setting_tracked("rendering/lights_and_shadows/contact_shadow/shadow_length", contact_len);

	if (rs) {
		bool dir_16 = ps ? bool(ps->get_setting("rendering/lights_and_shadows/directional_shadow/16_bits", true)) : true;
		rs->directional_shadow_atlas_set_size(dir_size, dir_16);
		rs->directional_soft_shadow_filter_set_quality(filter_q);
		rs->positional_soft_shadow_filter_set_quality(filter_q);
	}
	if (p_root_vp) {
		p_root_vp->set_positional_shadow_atlas_size(pos_size);
	}
}

void HybridGraphics::_apply_reflection_settings(const HybridSettingsState &p_state) {
	RenderingServer *rs = RenderingServer::get_singleton();
	ProjectSettings *ps = ProjectSettings::get_singleton();

	if (!p_state.advanced_reflections) {
		_restore_setting_key("rendering/environment/screen_space_reflection/half_size");
		_restore_setting_key("rendering/reflections/specular_occlusion/enabled");
		_restore_setting_key("rendering/reflections/reflection_atlas/reflection_size");
		if (rs && ps) {
			rs->environment_set_ssr_half_size(bool(ps->get_setting("rendering/environment/screen_space_reflection/half_size", true)));
		}
		return;
	}

	const bool ssr_half = (p_state.preset != PRESET_ULTRA);
	const int atlas_res = (p_state.preset == PRESET_ULTRA) ? 1024 : (p_state.preset == PRESET_PERFORMANCE ? 256 : 512);

	_set_setting_tracked("rendering/environment/screen_space_reflection/half_size", ssr_half);
	_set_setting_tracked("rendering/reflections/specular_occlusion/enabled", true);
	_set_setting_tracked("rendering/reflections/reflection_atlas/reflection_size", atlas_res);

	if (rs) {
		rs->environment_set_ssr_half_size(ssr_half);
	}
}

void HybridGraphics::_apply_volumetric_settings(const HybridSettingsState &p_state) {
	RenderingServer *rs = RenderingServer::get_singleton();
	ProjectSettings *ps = ProjectSettings::get_singleton();

	if (!p_state.volumetric_atmosphere) {
		_restore_setting_key("rendering/environment/volumetric_fog/volume_size");
		_restore_setting_key("rendering/environment/volumetric_fog/volume_depth");
		_restore_setting_key("rendering/environment/volumetric_fog/use_filter");
		if (rs && ps) {
			int vs = int(ps->get_setting("rendering/environment/volumetric_fog/volume_size", 64));
			int vd = int(ps->get_setting("rendering/environment/volumetric_fog/volume_depth", 64));
			bool vf = int(ps->get_setting("rendering/environment/volumetric_fog/use_filter", 1)) != 0;
			rs->environment_set_volumetric_fog_volume_size(vs, vd);
			rs->environment_set_volumetric_fog_filter_active(vf);
		}
		return;
	}

	int vol_size = 96;
	int vol_depth = 96;
	if (p_state.preset == PRESET_PERFORMANCE) {
		vol_size = 64;
		vol_depth = 64;
	} else if (p_state.preset == PRESET_ULTRA) {
		vol_size = 128;
		vol_depth = 128;
	}

	_set_setting_tracked("rendering/environment/volumetric_fog/volume_size", vol_size);
	_set_setting_tracked("rendering/environment/volumetric_fog/volume_depth", vol_depth);
	_set_setting_tracked("rendering/environment/volumetric_fog/use_filter", 1);

	if (rs) {
		rs->environment_set_volumetric_fog_volume_size(vol_size, vol_depth);
		rs->environment_set_volumetric_fog_filter_active(true);
	}
}

void HybridGraphics::_apply_post_fx_settings(const HybridSettingsState &p_state, Viewport *p_root_vp) {
	RenderingServer *rs = RenderingServer::get_singleton();
	ProjectSettings *ps = ProjectSettings::get_singleton();

	if (!p_state.cinematic_post_fx) {
		_restore_setting_key("rendering/anti_aliasing/quality/msaa_3d");
		_restore_setting_key("rendering/anti_aliasing/quality/use_taa");
		_restore_setting_key("rendering/anti_aliasing/quality/screen_space_aa");
		_restore_setting_key("rendering/anti_aliasing/quality/use_debanding");
		_restore_setting_key("rendering/textures/default_filters/anisotropic_filtering_level");
		_restore_setting_key("rendering/textures/default_filters/texture_mipmap_bias");
		if (rs && ps) {
			rs->material_set_use_debanding(bool(ps->get_setting("rendering/anti_aliasing/quality/use_debanding", false)));
		}
		if (p_root_vp && has_viewport_snapshot) {
			p_root_vp->set_msaa_3d(Viewport::MSAA(orig_vp_msaa_3d));
			p_root_vp->set_use_taa(orig_vp_use_taa);
			p_root_vp->set_screen_space_aa(Viewport::ScreenSpaceAA(orig_vp_screen_space_aa));
			p_root_vp->set_use_debanding(orig_vp_use_debanding);
			p_root_vp->set_anisotropic_filtering_level(Viewport::AnisotropicFiltering(orig_vp_aniso_level));
		}
		return;
	}

	const int aniso_level = (p_state.preset == PRESET_PERFORMANCE) ? 3 : 4; // 16x Balanced/Ultra/Custom, 8x Performance.
	const Viewport::MSAA msaa_mode = (p_state.preset == PRESET_PERFORMANCE) ? Viewport::MSAA_DISABLED : Viewport::MSAA_2X;

	_set_setting_tracked("rendering/anti_aliasing/quality/msaa_3d", int(msaa_mode));
	_set_setting_tracked("rendering/anti_aliasing/quality/use_taa", false);
	_set_setting_tracked("rendering/anti_aliasing/quality/screen_space_aa", int(Viewport::SCREEN_SPACE_AA_SMAA));
	_set_setting_tracked("rendering/anti_aliasing/quality/use_debanding", true);
	_set_setting_tracked("rendering/textures/default_filters/anisotropic_filtering_level", aniso_level);
	_set_setting_tracked("rendering/textures/default_filters/texture_mipmap_bias", -0.2f);

	if (rs) {
		rs->material_set_use_debanding(true);
	}
	if (p_root_vp) {
		p_root_vp->set_msaa_3d(msaa_mode);
		p_root_vp->set_use_taa(false);
		p_root_vp->set_screen_space_aa(Viewport::SCREEN_SPACE_AA_SMAA);
		p_root_vp->set_use_debanding(true);
		p_root_vp->set_anisotropic_filtering_level(Viewport::AnisotropicFiltering(aniso_level));
	}
}

void HybridGraphics::_apply_upscaling_settings(const HybridSettingsState &p_state, Viewport *p_root_vp) {
	if (p_state.upscaling_mode == UPSCALING_OFF) {
		_restore_setting_key("rendering/scaling_3d/mode");
		_restore_setting_key("rendering/scaling_3d/scale");
		_restore_setting_key("rendering/scaling_3d/fsr_sharpness");
		if (p_root_vp && has_viewport_snapshot) {
			p_root_vp->set_scaling_3d_mode(Viewport::Scaling3DMode(orig_vp_scaling_3d_mode));
			p_root_vp->set_scaling_3d_scale(orig_vp_scaling_3d_scale);
			p_root_vp->set_fsr_sharpness(orig_vp_fsr_sharpness);
		}
		return;
	}

	float scale = 1.0f;
	switch (p_state.upscaling_mode) {
		case UPSCALING_FSR2_QUALITY:
			scale = 0.67f;
			break;
		case UPSCALING_FSR2_BALANCED:
			scale = 0.59f;
			break;
		case UPSCALING_FSR2_PERFORMANCE:
			scale = 0.50f;
			break;
		case UPSCALING_FSR_ULTRA_PERFORMANCE:
			scale = 0.33f;
			break;
		default:
			scale = 1.0f;
			break;
	}

	// Backend routing: FSR 1.0 spatial vs FSR 2.2 temporal (XeSS / DLSS interfaces cleanly route to FSR 2.2 until external SDK plugins are loaded).
	const Viewport::Scaling3DMode vp_mode = (p_state.upscaling_backend == BACKEND_FSR1)
			? Viewport::SCALING_3D_MODE_FSR
			: Viewport::SCALING_3D_MODE_FSR2;

	_set_setting_tracked("rendering/scaling_3d/mode", int(vp_mode));
	_set_setting_tracked("rendering/scaling_3d/scale", scale);
	_set_setting_tracked("rendering/scaling_3d/fsr_sharpness", p_state.upscaling_sharpness);

	if (p_root_vp) {
		p_root_vp->set_scaling_3d_mode(vp_mode);
		p_root_vp->set_scaling_3d_scale(scale);
		p_root_vp->set_fsr_sharpness(p_state.upscaling_sharpness);
		// FSR 2.2 handles temporal anti-aliasing natively; disable MSAA to stay RX 580-safe & sharp.
		if (vp_mode == Viewport::SCALING_3D_MODE_FSR2) {
			p_root_vp->set_msaa_3d(Viewport::MSAA_DISABLED);
			p_root_vp->set_use_taa(false);
		}
	}
}

void HybridGraphics::_apply_occlusion_lod_settings(const HybridSettingsState &p_state, Viewport *p_root_vp) {
	if (!p_state.occlusion_and_lod_boost) {
		_restore_setting_key("rendering/occlusion_culling/use_occlusion_culling");
		_restore_setting_key("rendering/mesh_lod/lod_change/threshold_pixels");
		if (p_root_vp && has_viewport_snapshot) {
			p_root_vp->set_use_occlusion_culling(orig_vp_occlusion_culling);
			p_root_vp->set_mesh_lod_threshold(orig_vp_mesh_lod_threshold);
		}
		return;
	}

	float lod_threshold = 0.5f;
	if (p_state.preset == PRESET_PERFORMANCE) {
		lod_threshold = 1.5f;
	} else if (p_state.preset == PRESET_ULTRA || p_state.preset == PRESET_CUSTOM) {
		lod_threshold = 0.35f;
	}

	_set_setting_tracked("rendering/occlusion_culling/use_occlusion_culling", true);
	_set_setting_tracked("rendering/mesh_lod/lod_change/threshold_pixels", lod_threshold);

	if (p_root_vp) {
		p_root_vp->set_use_occlusion_culling(true);
		p_root_vp->set_mesh_lod_threshold(lod_threshold);
	}
}

void HybridGraphics::_apply_physics_settings(const HybridSettingsState &p_state) {
	Engine *engine = Engine::get_singleton();
	SceneTree *tree = SceneTree::get_singleton();

	if (!p_state.enhanced_3d_physics) {
		_restore_setting_key("physics/common/max_physics_steps_per_frame");
		_restore_setting_key("physics/common/physics_interpolation");
		if (engine) {
			engine->set_max_physics_steps_per_frame(orig_max_physics_steps);
			engine->set_physics_jitter_fix(orig_physics_jitter_fix);
		}
		if (tree) {
			tree->set_physics_interpolation_enabled(orig_physics_interpolation);
		}
		return;
	}

	_set_setting_tracked("physics/common/max_physics_steps_per_frame", 8);
	_set_setting_tracked("physics/common/physics_interpolation", p_state.physics_interpolation_3d);

	if (engine) {
		engine->set_max_physics_steps_per_frame(8);
		if (p_state.physics_interpolation_3d) {
			engine->set_physics_jitter_fix(0.0);
		} else {
			engine->set_physics_jitter_fix(orig_physics_jitter_fix);
		}
	}
	if (tree) {
		tree->set_physics_interpolation_enabled(p_state.physics_interpolation_3d);
	}
}

void HybridGraphics::_apply_to_active_world_environment() {
#ifndef _3D_DISABLED
	Viewport *vp = _get_root_viewport();
	if (!vp) {
		return;
	}
	Ref<World3D> world = vp->find_world_3d();
	if (world.is_null()) {
		return;
	}
	Ref<Environment> env = world->get_environment();
	if (env.is_null()) {
		env = world->get_fallback_environment();
	}
	if (env.is_valid()) {
		apply_to_environment(env);
	}
#endif // _3D_DISABLED
}

void HybridGraphics::_restore_all_tracked_environments() {
	Vector<ObjectID> ids;
	for (const KeyValue<ObjectID, EnvironmentSnapshot> &E : original_environments) {
		ids.push_back(E.key);
	}
	for (const ObjectID &id : ids) {
		Object *obj = ObjectDB::get_instance(id);
		Environment *env_ptr = Object::cast_to<Environment>(obj);
		if (env_ptr) {
			restore_environment(Ref<Environment>(env_ptr));
		}
	}
	original_environments.clear();
}

void HybridGraphics::_ensure_auto_realistic_sky(bool p_enable) {
#ifndef _3D_DISABLED
	Viewport *vp = _get_root_viewport();
	if (!vp) {
		return;
	}
	Ref<World3D> world = vp->find_world_3d();
	if (world.is_null()) {
		return;
	}

	if (!p_enable) {
		if (auto_fallback_attached && world->get_fallback_environment() == auto_fallback_env) {
			world->set_fallback_environment(Ref<Environment>());
		}
		auto_fallback_attached = false;
		return;
	}

	// Only attach fallback sky if the scene does not already define a fallback environment.
	if (world->get_fallback_environment().is_null() || world->get_fallback_environment() == auto_fallback_env) {
		if (auto_fallback_env.is_null()) {
			Ref<ProceduralSkyMaterial> sky_mat;
			sky_mat.instantiate();
			sky_mat->set_sky_top_color(Color(0.11f, 0.27f, 0.54f));
			sky_mat->set_sky_horizon_color(Color(0.68f, 0.77f, 0.88f));
			sky_mat->set_ground_bottom_color(Color(0.10f, 0.11f, 0.12f));
			sky_mat->set_ground_horizon_color(Color(0.42f, 0.41f, 0.39f));

			Ref<Sky> sky;
			sky.instantiate();
			sky->set_material(sky_mat);

			auto_fallback_env.instantiate();
			auto_fallback_env->set_background(Environment::BG_SKY);
			auto_fallback_env->set_sky(sky);
			auto_fallback_env->set_ambient_source(Environment::AMBIENT_SOURCE_SKY);
			auto_fallback_env->set_ambient_light_sky_contribution(0.85f);
			auto_fallback_env->set_reflection_source(Environment::REFLECTION_SOURCE_SKY);
			auto_fallback_env->set_tonemapper(Environment::TONE_MAPPER_LINEAR);
			auto_fallback_env->set_fog_enabled(true);
			auto_fallback_env->set_fog_light_color(Color(0.68f, 0.76f, 0.86f));
			auto_fallback_env->set_fog_density(0.0007f);
			auto_fallback_env->set_fog_aerial_perspective(0.35f);
		}
		world->set_fallback_environment(auto_fallback_env);
		auto_fallback_attached = true;
	}
#endif // _3D_DISABLED
}

void HybridGraphics::_apply_active_state(const HybridSettingsState &p_state, bool p_emit_signal) {
	_ensure_scene_tree_connected();
	_capture_original_snapshot();

	Viewport *root_vp = _get_root_viewport();
	_apply_gi_settings(p_state);
	_apply_shadow_settings(p_state, root_vp);
	_apply_reflection_settings(p_state);
	_apply_volumetric_settings(p_state);
	_apply_post_fx_settings(p_state, root_vp);
	_apply_upscaling_settings(p_state, root_vp);
	_apply_occlusion_lod_settings(p_state, root_vp);
	_apply_physics_settings(p_state);

	_ensure_auto_realistic_sky(p_state.auto_realistic_sky);

	if (p_state.override_world_environment || p_state.auto_realistic_sky) {
		_apply_to_active_world_environment();
	} else if (!original_environments.is_empty()) {
		_restore_all_tracked_environments();
	}

	if (p_emit_signal) {
		emit_signal(SNAME("settings_applied"), _build_summary(p_state));
	}
}

void HybridGraphics::apply_from_project_settings() {
	if (is_applying) {
		return;
	}
	is_applying = true;

	HybridSettingsState state = _read_settings_state();
	last_preset = state.preset;

	if (!state.enabled) {
		is_applying = false;
		if (has_snapshot) {
			restore_original_settings();
		} else {
			last_state = state;
		}
		return;
	}

	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::restore_original_settings() {
	if (is_applying) {
		return;
	}
	is_applying = true;

	if (has_snapshot) {
		ProjectSettings *ps = ProjectSettings::get_singleton();
		for (const KeyValue<String, Variant> &E : original_project_settings) {
			if (ps && ps->has_setting(E.key)) {
				ps->set_setting(E.key, E.value);
			}
		}

		RenderingServer *rs = RenderingServer::get_singleton();
		if (rs && ps) {
			rs->directional_shadow_atlas_set_size(
					int(ps->get_setting("rendering/lights_and_shadows/directional_shadow/size", 4096)),
					bool(ps->get_setting("rendering/lights_and_shadows/directional_shadow/16_bits", true)));
			rs->directional_soft_shadow_filter_set_quality(
					RSE::ShadowQuality(int(ps->get_setting("rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality", 2))));
			rs->positional_soft_shadow_filter_set_quality(
					RSE::ShadowQuality(int(ps->get_setting("rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality", 2))));
			rs->gi_set_use_half_resolution(
					bool(ps->get_setting("rendering/global_illumination/gi/use_half_resolution", false)));
			rs->voxel_gi_set_quality(
					RSE::VoxelGIQuality(int(ps->get_setting("rendering/global_illumination/voxel_gi/quality", 0))));
			rs->environment_set_sdfgi_ray_count(
					RSE::EnvironmentSDFGIRayCount(int(ps->get_setting("rendering/global_illumination/sdfgi/probe_ray_count", 1))));
			rs->environment_set_sdfgi_frames_to_converge(
					RSE::EnvironmentSDFGIFramesToConverge(int(ps->get_setting("rendering/global_illumination/sdfgi/frames_to_converge", 5))));
			rs->environment_set_sdfgi_frames_to_update_light(
					RSE::EnvironmentSDFGIFramesToUpdateLight(int(ps->get_setting("rendering/global_illumination/sdfgi/frames_to_update_lights", 2))));
			rs->environment_set_ssil_quality(
					RSE::EnvironmentSSILQuality(int(ps->get_setting("rendering/environment/ssil/quality", 2))),
					bool(ps->get_setting("rendering/environment/ssil/half_size", true)),
					float(ps->get_setting("rendering/environment/ssil/adaptive_target", 0.5f)),
					int(ps->get_setting("rendering/environment/ssil/blur_passes", 4)),
					float(ps->get_setting("rendering/environment/ssil/fadeout_from", 50.0f)),
					float(ps->get_setting("rendering/environment/ssil/fadeout_to", 300.0f)));
			rs->environment_set_ssr_half_size(
					bool(ps->get_setting("rendering/environment/screen_space_reflection/half_size", true)));
			rs->environment_set_volumetric_fog_volume_size(
					int(ps->get_setting("rendering/environment/volumetric_fog/volume_size", 64)),
					int(ps->get_setting("rendering/environment/volumetric_fog/volume_depth", 64)));
			rs->environment_set_volumetric_fog_filter_active(
					int(ps->get_setting("rendering/environment/volumetric_fog/use_filter", 1)) != 0);
			rs->material_set_use_debanding(
					bool(ps->get_setting("rendering/anti_aliasing/quality/use_debanding", false)));
		}

		Viewport *vp = _get_root_viewport();
		if (vp && has_viewport_snapshot) {
			vp->set_msaa_3d(Viewport::MSAA(orig_vp_msaa_3d));
			vp->set_use_taa(orig_vp_use_taa);
			vp->set_screen_space_aa(Viewport::ScreenSpaceAA(orig_vp_screen_space_aa));
			vp->set_use_debanding(orig_vp_use_debanding);
			vp->set_anisotropic_filtering_level(Viewport::AnisotropicFiltering(orig_vp_aniso_level));
			vp->set_use_occlusion_culling(orig_vp_occlusion_culling);
			vp->set_mesh_lod_threshold(orig_vp_mesh_lod_threshold);
			vp->set_positional_shadow_atlas_size(orig_vp_pos_shadow_atlas_size);
			vp->set_scaling_3d_mode(Viewport::Scaling3DMode(orig_vp_scaling_3d_mode));
			vp->set_scaling_3d_scale(orig_vp_scaling_3d_scale);
			vp->set_fsr_sharpness(orig_vp_fsr_sharpness);
		}

		_ensure_auto_realistic_sky(false);

		if (Engine::get_singleton()) {
			Engine::get_singleton()->set_max_physics_steps_per_frame(orig_max_physics_steps);
			Engine::get_singleton()->set_physics_jitter_fix(orig_physics_jitter_fix);
		}
		if (SceneTree::get_singleton()) {
			SceneTree::get_singleton()->set_physics_interpolation_enabled(orig_physics_interpolation);
		}

		_restore_all_tracked_environments();
		original_project_settings.clear();
		has_snapshot = false;
		has_viewport_snapshot = false;
	}

	HybridSettingsState state = _read_settings_state();
	last_state = state;
	last_preset = state.preset;
	is_applying = false;

	emit_signal(SNAME("settings_applied"), _build_summary(state));
}

void HybridGraphics::set_enabled(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	is_applying = true;
	ps->set_setting(K_ENABLED, p_enabled);
	is_applying = false;

	if (p_enabled) {
		apply_from_project_settings();
	} else {
		restore_original_settings();
	}
}

bool HybridGraphics::is_enabled() const {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	return ps ? bool(ps->get_setting(K_ENABLED, false)) : false;
}

void HybridGraphics::apply_preset(int p_preset_id) {
	ERR_FAIL_INDEX(p_preset_id, int(PRESET_ULTRA) + 1);
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, p_preset_id);
	last_preset = p_preset_id;
	if (p_preset_id != PRESET_CUSTOM) {
		_populate_preset_settings(p_preset_id);
	}
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_ray_tracing_gi_mode(int p_mode) {
	ERR_FAIL_INDEX(p_mode, int(GI_AUTO) + 1);
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_RAY_TRACING_GI, p_mode);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_detailed_shadows(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_DETAILED_SHADOWS, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_advanced_reflections(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_ADVANCED_REFLECTIONS, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_volumetric_atmosphere(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_VOLUMETRIC_ATMOSPHERE, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_cinematic_post_fx(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_CINEMATIC_POST_FX, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_occlusion_and_lod_boost(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_PRESET, int(PRESET_CUSTOM));
	last_preset = PRESET_CUSTOM;
	ps->set_setting(K_OCCLUSION_LOD, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::set_enhanced_3d_physics(bool p_enabled) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}

	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_ENHANCED_PHYSICS, p_enabled);
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

void HybridGraphics::apply_to_environment(const Ref<Environment> &p_env) {
	ERR_FAIL_COND(p_env.is_null());

	const ObjectID id = p_env->get_instance_id();
	if (!original_environments.has(id)) {
		EnvironmentSnapshot snap;
		snap.sdfgi_enabled = p_env->is_sdfgi_enabled();
		snap.sdfgi_use_occlusion = p_env->is_sdfgi_using_occlusion();
		snap.sdfgi_bounce_feedback = p_env->get_sdfgi_bounce_feedback();
		snap.sdfgi_read_sky_light = p_env->is_sdfgi_reading_sky_light();
		snap.sdfgi_cascades = p_env->get_sdfgi_cascades();
		snap.sdfgi_min_cell_size = p_env->get_sdfgi_min_cell_size();
		snap.sdfgi_y_scale = p_env->get_sdfgi_y_scale();

		snap.ssil_enabled = p_env->is_ssil_enabled();
		snap.ssil_radius = p_env->get_ssil_radius();
		snap.ssil_intensity = p_env->get_ssil_intensity();
		snap.ssil_sharpness = p_env->get_ssil_sharpness();

		snap.ssr_enabled = p_env->is_ssr_enabled();
		snap.ssr_max_steps = p_env->get_ssr_max_steps();
		snap.ssr_fade_in = p_env->get_ssr_fade_in();
		snap.ssr_fade_out = p_env->get_ssr_fade_out();
		snap.ssr_depth_tolerance = p_env->get_ssr_depth_tolerance();

		snap.volumetric_fog_enabled = p_env->is_volumetric_fog_enabled();
		snap.volumetric_fog_density = p_env->get_volumetric_fog_density();
		snap.volumetric_fog_length = p_env->get_volumetric_fog_length();
		snap.volumetric_fog_temporal_reproject = p_env->is_volumetric_fog_temporal_reprojection_enabled();
		snap.volumetric_fog_temporal_reproject_amount = p_env->get_volumetric_fog_temporal_reprojection_amount();

		snap.tone_mapper = p_env->get_tonemapper();
		snap.glow_enabled = p_env->is_glow_enabled();
		snap.glow_intensity = p_env->get_glow_intensity();
		snap.glow_bloom = p_env->get_glow_bloom();
		snap.glow_blend_mode = p_env->get_glow_blend_mode();

		original_environments[id] = snap;
	}

	const EnvironmentSnapshot &orig = original_environments[id];
	HybridSettingsState state = _read_settings_state();

	if (!state.enabled) {
		restore_environment(p_env);
		return;
	}

	// 1. Ray Tracing / Software GI (SDFGI + SSIL)
	const int effective_gi = (state.ray_tracing_gi == GI_AUTO)
			? (has_hardware_raytracing() ? GI_SOFTWARE_RT_HIGH : GI_SOFTWARE_RT)
			: state.ray_tracing_gi;

	switch (effective_gi) {
		case GI_DISABLED:
			p_env->set_sdfgi_enabled(orig.sdfgi_enabled);
			p_env->set_sdfgi_use_occlusion(orig.sdfgi_use_occlusion);
			p_env->set_sdfgi_bounce_feedback(orig.sdfgi_bounce_feedback);
			p_env->set_ssil_enabled(orig.ssil_enabled);
			break;
		case GI_IBL_PROBES:
			p_env->set_sdfgi_enabled(false);
			p_env->set_ssil_enabled(false);
			break;
		case GI_SOFTWARE_RT:
			p_env->set_sdfgi_enabled(true);
			p_env->set_sdfgi_use_occlusion(true);
			p_env->set_sdfgi_cascades(4);
			p_env->set_sdfgi_bounce_feedback(0.5f);
			p_env->set_sdfgi_read_sky_light(true);
			p_env->set_ssil_enabled(true);
			p_env->set_ssil_radius(4.0f);
			p_env->set_ssil_intensity(0.85f);
			break;
		case GI_SOFTWARE_RT_HIGH:
		default:
			p_env->set_sdfgi_enabled(true);
			p_env->set_sdfgi_use_occlusion(true);
			p_env->set_sdfgi_cascades(6);
			p_env->set_sdfgi_bounce_feedback(0.75f);
			p_env->set_sdfgi_read_sky_light(true);
			p_env->set_ssil_enabled(true);
			p_env->set_ssil_radius(5.0f);
			p_env->set_ssil_intensity(1.0f);
			break;
	}

	// 2. Advanced Reflections (SSR)
	if (state.advanced_reflections) {
		p_env->set_ssr_enabled(true);
		p_env->set_ssr_max_steps(state.preset == PRESET_ULTRA ? 64 : (state.preset == PRESET_PERFORMANCE ? 32 : 48));
		p_env->set_ssr_fade_in(0.15f);
		p_env->set_ssr_fade_out(2.0f);
		p_env->set_ssr_depth_tolerance(0.35f);
	} else {
		p_env->set_ssr_enabled(orig.ssr_enabled);
		p_env->set_ssr_max_steps(orig.ssr_max_steps);
		p_env->set_ssr_fade_in(orig.ssr_fade_in);
		p_env->set_ssr_fade_out(orig.ssr_fade_out);
		p_env->set_ssr_depth_tolerance(orig.ssr_depth_tolerance);
	}

	// 3. Volumetric Atmosphere
	if (state.volumetric_atmosphere) {
		p_env->set_volumetric_fog_enabled(true);
		if (!orig.volumetric_fog_enabled) {
			p_env->set_volumetric_fog_density(0.015f);
			p_env->set_volumetric_fog_length(state.preset == PRESET_ULTRA ? 96.0f : 64.0f);
		}
		p_env->set_volumetric_fog_temporal_reprojection_enabled(true);
		p_env->set_volumetric_fog_temporal_reprojection_amount(0.9f);
	} else {
		p_env->set_volumetric_fog_enabled(orig.volumetric_fog_enabled);
		p_env->set_volumetric_fog_density(orig.volumetric_fog_density);
		p_env->set_volumetric_fog_length(orig.volumetric_fog_length);
		p_env->set_volumetric_fog_temporal_reprojection_enabled(orig.volumetric_fog_temporal_reproject);
		p_env->set_volumetric_fog_temporal_reprojection_amount(orig.volumetric_fog_temporal_reproject_amount);
	}

	// 4. Cinematic Post-FX (Tonemapper only if project kept Linear default, plus subtle Glow)
	if (state.cinematic_post_fx) {
		if (orig.tone_mapper == Environment::TONE_MAPPER_LINEAR) {
			p_env->set_tonemapper(state.preset == PRESET_ULTRA ? Environment::TONE_MAPPER_AGX : Environment::TONE_MAPPER_ACES);
		}
		if (!orig.glow_enabled) {
			p_env->set_glow_enabled(true);
			p_env->set_glow_intensity(0.35f);
			p_env->set_glow_bloom(0.08f);
			p_env->set_glow_blend_mode(Environment::GLOW_BLEND_MODE_SOFTLIGHT);
		}
	} else {
		p_env->set_tonemapper(orig.tone_mapper);
		p_env->set_glow_enabled(orig.glow_enabled);
		p_env->set_glow_intensity(orig.glow_intensity);
		p_env->set_glow_bloom(orig.glow_bloom);
		p_env->set_glow_blend_mode(orig.glow_blend_mode);
	}
}

void HybridGraphics::restore_environment(const Ref<Environment> &p_env) {
	ERR_FAIL_COND(p_env.is_null());

	const ObjectID id = p_env->get_instance_id();
	if (!original_environments.has(id)) {
		return;
	}
	const EnvironmentSnapshot &orig = original_environments[id];

	p_env->set_sdfgi_enabled(orig.sdfgi_enabled);
	p_env->set_sdfgi_use_occlusion(orig.sdfgi_use_occlusion);
	p_env->set_sdfgi_bounce_feedback(orig.sdfgi_bounce_feedback);
	p_env->set_sdfgi_read_sky_light(orig.sdfgi_read_sky_light);
	p_env->set_sdfgi_cascades(orig.sdfgi_cascades);
	p_env->set_sdfgi_min_cell_size(orig.sdfgi_min_cell_size);
	p_env->set_sdfgi_y_scale(orig.sdfgi_y_scale);

	p_env->set_ssil_enabled(orig.ssil_enabled);
	p_env->set_ssil_radius(orig.ssil_radius);
	p_env->set_ssil_intensity(orig.ssil_intensity);
	p_env->set_ssil_sharpness(orig.ssil_sharpness);

	p_env->set_ssr_enabled(orig.ssr_enabled);
	p_env->set_ssr_max_steps(orig.ssr_max_steps);
	p_env->set_ssr_fade_in(orig.ssr_fade_in);
	p_env->set_ssr_fade_out(orig.ssr_fade_out);
	p_env->set_ssr_depth_tolerance(orig.ssr_depth_tolerance);

	p_env->set_volumetric_fog_enabled(orig.volumetric_fog_enabled);
	p_env->set_volumetric_fog_density(orig.volumetric_fog_density);
	p_env->set_volumetric_fog_length(orig.volumetric_fog_length);
	p_env->set_volumetric_fog_temporal_reprojection_enabled(orig.volumetric_fog_temporal_reproject);
	p_env->set_volumetric_fog_temporal_reprojection_amount(orig.volumetric_fog_temporal_reproject_amount);

	p_env->set_tonemapper(orig.tone_mapper);
	p_env->set_glow_enabled(orig.glow_enabled);
	p_env->set_glow_intensity(orig.glow_intensity);
	p_env->set_glow_bloom(orig.glow_bloom);
	p_env->set_glow_blend_mode(orig.glow_blend_mode);

	original_environments.erase(id);
}

bool HybridGraphics::has_hardware_raytracing() const {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		return false;
	}
	RenderingDevice *rd = rs->get_rendering_device();
	if (!rd) {
		return false;
	}
	return rd->has_feature(RenderingDevice::SUPPORTS_RAYTRACING_PIPELINE) ||
			rd->has_feature(RenderingDevice::SUPPORTS_RAY_QUERY);
}

String HybridGraphics::_resolve_active_gi_mode_name(int p_requested_mode, bool p_hw_rt) const {
	switch (p_requested_mode) {
		case GI_DISABLED:
			return "disabled";
		case GI_IBL_PROBES:
			return "ibl_probes";
		case GI_SOFTWARE_RT:
			return "software_rt_gi_sdfgi_ssil";
		case GI_SOFTWARE_RT_HIGH:
			return "software_rt_gi_high_precision";
		case GI_AUTO:
			return p_hw_rt ? "auto_hw_rt_ready_software_gi" : "auto_fallback_software_rt_gi";
		default:
			return "disabled";
	}
}

Dictionary HybridGraphics::get_active_capabilities() const {
	Dictionary caps;
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	ProjectSettings *ps = ProjectSettings::get_singleton();

	const bool hw_rt_pipeline = rd ? rd->has_feature(RenderingDevice::SUPPORTS_RAYTRACING_PIPELINE) : false;
	const bool hw_ray_query = rd ? rd->has_feature(RenderingDevice::SUPPORTS_RAY_QUERY) : false;
	const bool hw_rt = hw_rt_pipeline || hw_ray_query;

	String gpu_name = rs ? rs->get_video_adapter_name() : String();
	if (gpu_name.is_empty() && rd) {
		gpu_name = rd->get_device_name();
	}
	String gpu_vendor = rs ? rs->get_video_adapter_vendor() : String();
	if (gpu_vendor.is_empty() && rd) {
		gpu_vendor = rd->get_device_vendor_name();
	}

	HybridSettingsState state = _read_settings_state();
	String physics_engine = ps ? String(ps->get_setting("physics/3d/physics_engine", "DEFAULT")) : String("DEFAULT");

	caps["hybrid_engine_version"] = "3.0.0";
	caps["gpu_name"] = gpu_name;
	caps["gpu_vendor"] = gpu_vendor;
	caps["rendering_driver"] = rs ? rs->get_current_rendering_driver_name() : String();
	caps["rendering_method"] = rs ? rs->get_current_rendering_method() : String();
	caps["api_version"] = rs ? rs->get_video_adapter_api_version() : String();
	caps["rd_available"] = (rd != nullptr);
	caps["hardware_raytracing_supported"] = hw_rt;
	caps["hardware_raytracing_pipeline"] = hw_rt_pipeline;
	caps["hardware_ray_query"] = hw_ray_query;
	caps["upscaling_mode"] = state.upscaling_mode;
	caps["upscaling_sharpness"] = state.upscaling_sharpness;
	caps["upscaling_backend"] = state.upscaling_backend;
	caps["shadow_texel_snapping"] = state.shadow_texel_snapping;
	caps["foliage_shadow_max_distance"] = state.foliage_shadow_max_distance;
	caps["enabled"] = state.enabled;
	caps["preset"] = state.preset;
	caps["requested_gi_mode"] = state.ray_tracing_gi;
	caps["active_gi_mode"] = state.enabled ? _resolve_active_gi_mode_name(state.ray_tracing_gi, hw_rt) : String("godot_default");
	caps["gi_software_fallback"] = (state.ray_tracing_gi == GI_AUTO && !hw_rt);
	caps["rd_memory_total_bytes"] = rd ? int64_t(rd->get_memory_usage(RenderingDevice::MEMORY_TOTAL)) : int64_t(0);
	caps["rd_memory_textures_bytes"] = rd ? int64_t(rd->get_memory_usage(RenderingDevice::MEMORY_TEXTURES)) : int64_t(0);
	caps["rd_memory_buffers_bytes"] = rd ? int64_t(rd->get_memory_usage(RenderingDevice::MEMORY_BUFFERS)) : int64_t(0);
	caps["physics_engine_3d"] = physics_engine;
	caps["jolt_physics_active"] = physics_engine.to_lower().contains("jolt");

	return caps;
}

Dictionary HybridGraphics::_build_summary(const HybridSettingsState &p_state) const {
	Dictionary summary;
	const bool hw_rt = has_hardware_raytracing();
	summary["enabled"] = p_state.enabled;
	summary["preset"] = p_state.preset;
	summary["ray_tracing_gi"] = p_state.ray_tracing_gi;
	summary["active_gi_mode"] = p_state.enabled ? _resolve_active_gi_mode_name(p_state.ray_tracing_gi, hw_rt) : String("godot_default");
	summary["hardware_raytracing_supported"] = hw_rt;
	summary["detailed_shadows"] = p_state.detailed_shadows;
	summary["shadow_quality"] = p_state.shadow_quality;
	summary["advanced_reflections"] = p_state.advanced_reflections;
	summary["volumetric_atmosphere"] = p_state.volumetric_atmosphere;
	summary["cinematic_post_fx"] = p_state.cinematic_post_fx;
	summary["override_world_environment"] = p_state.override_world_environment;
	summary["upscaling_mode"] = p_state.upscaling_mode;
	summary["upscaling_sharpness"] = p_state.upscaling_sharpness;
	summary["occlusion_and_lod_boost"] = p_state.occlusion_and_lod_boost;
	summary["enhanced_3d_physics"] = p_state.enhanced_3d_physics;
	summary["physics_interpolation_3d"] = p_state.physics_interpolation_3d;
	return summary;
}

Dictionary HybridGraphics::get_raytracing_diagnostics() const {
	Dictionary d;
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	bool rt_pipe = rd ? rd->has_feature(RenderingDevice::SUPPORTS_RAYTRACING_PIPELINE) : false;
	bool ray_query = rd ? rd->has_feature(RenderingDevice::SUPPORTS_RAY_QUERY) : false;
	bool hw_rt = rt_pipe || ray_query;

	d["hardware_raytracing_supported"] = hw_rt;
	d["vk_khr_ray_tracing_pipeline_or_dxr"] = rt_pipe;
	d["vk_khr_ray_query_or_inline_rt"] = ray_query;
	d["gpu_name"] = rs ? rs->get_video_adapter_name() : String();
	d["gpu_vendor"] = rs ? rs->get_video_adapter_vendor() : String();
	d["rendering_driver"] = rs ? rs->get_current_rendering_driver_name() : String();
	d["fallback_gi_pipeline"] = hw_rt ? "Hybrid HW-RT Ready + SDFGI/SSIL" : "Software GI (SDFGI + SSIL + LightmapGI)";
	return d;
}

void HybridGraphics::set_upscaling_mode(int p_mode, float p_sharpness) {
	ERR_FAIL_INDEX(p_mode, int(UPSCALING_FSR_ULTRA_PERFORMANCE) + 1);
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	is_applying = true;
	ps->set_setting(K_ENABLED, true);
	ps->set_setting(K_UPSCALING_MODE, p_mode);
	ps->set_setting(K_UPSCALING_SHARPNESS, CLAMP(p_sharpness, 0.0f, 2.0f));
	HybridSettingsState state = _read_settings_state();
	_apply_active_state(state, true);
	last_state = _read_settings_state();
	is_applying = false;
}

int HybridGraphics::get_upscaling_mode() const {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	return ps ? int(ps->get_setting(K_UPSCALING_MODE, int(UPSCALING_OFF))) : int(UPSCALING_OFF);
}

void HybridGraphics::configure_directional_light_shadows(Node *p_light, bool p_stabilize_cascades) const {
#ifndef _3D_DISABLED
	DirectionalLight3D *dl = Object::cast_to<DirectionalLight3D>(p_light);
	ERR_FAIL_NULL(dl);
	HybridSettingsState st = _read_settings_state();
	dl->set_shadow(true);
	dl->set_shadow_mode(DirectionalLight3D::SHADOW_PARALLEL_4_SPLITS);
	dl->set_blend_splits(true);
	dl->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, st.preset == PRESET_PERFORMANCE ? 120.0f : (st.preset == PRESET_ULTRA ? 260.0f : 180.0f));
	dl->set_param(Light3D::PARAM_SHADOW_SPLIT_1_OFFSET, 0.10f);
	dl->set_param(Light3D::PARAM_SHADOW_SPLIT_2_OFFSET, 0.28f);
	dl->set_param(Light3D::PARAM_SHADOW_SPLIT_3_OFFSET, 0.56f);
	dl->set_param(Light3D::PARAM_SHADOW_FADE_START, 0.85f);
	if (p_stabilize_cascades && st.shadow_texel_snapping) {
		dl->set_param(Light3D::PARAM_SHADOW_BIAS, 0.04f);
		dl->set_param(Light3D::PARAM_SHADOW_NORMAL_BIAS, 1.35f);
		dl->set_param(Light3D::PARAM_SHADOW_BLUR, 1.35f);
		dl->set_param(Light3D::PARAM_SHADOW_PANCAKE_SIZE, 20.0f);
	}
#endif
}

Dictionary HybridGraphics::auto_detect_optimal_preset(bool p_apply) {
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;

	String gpu_name = rs ? rs->get_video_adapter_name() : String();
	if (gpu_name.is_empty() && rd) {
		gpu_name = rd->get_device_name();
	}
	String gpu_vendor = rs ? rs->get_video_adapter_vendor() : String();
	if (gpu_vendor.is_empty() && rd) {
		gpu_vendor = rd->get_device_vendor_name();
	}

	const String lower = gpu_name.to_lower();
	const bool hw_rt = has_hardware_raytracing();
	int recommended_preset = PRESET_BALANCED;
	int recommended_upscaling = UPSCALING_OFF;
	String tier = "mid_range_1080p60";

	// Explicit calibrated detection for AMD Polaris (RX 470/480/570/580/590) & Pascal mid-range.
	if (lower.contains("rx 580") || lower.contains("rx 570") || lower.contains("rx 590") ||
			lower.contains("rx 480") || lower.contains("polaris") || lower.contains("gtx 1060") || lower.contains("gtx 1650")) {
		recommended_preset = PRESET_BALANCED;
		recommended_upscaling = UPSCALING_FSR2_QUALITY;
		tier = "amd_polaris_rx580_calibrated";
	} else if (lower.contains("uhd") || lower.contains("iris") || lower.contains("vega 8") ||
			lower.contains("vega 3") || lower.contains("gt 1030") || lower.contains("mx")) {
		recommended_preset = PRESET_PERFORMANCE;
		recommended_upscaling = UPSCALING_FSR2_BALANCED;
		tier = "igpu_or_entry_level";
	} else if (hw_rt && (lower.contains("4090") || lower.contains("4080") || lower.contains("4070") ||
								lower.contains("5090") || lower.contains("5080") || lower.contains("5070") ||
								lower.contains("3090") || lower.contains("3080") || lower.contains("7900") ||
								lower.contains("7800") || lower.contains("9070") || lower.contains("6800") || lower.contains("6900"))) {
		recommended_preset = PRESET_ULTRA;
		recommended_upscaling = UPSCALING_OFF;
		tier = "high_end_hw_rt";
	} else if (hw_rt) {
		recommended_preset = PRESET_BALANCED;
		recommended_upscaling = UPSCALING_FSR2_QUALITY;
		tier = "mid_high_hw_rt";
	}

	double ram_free_mb = 0.0;
	if (OS::get_singleton()) {
		Dictionary mem = OS::get_singleton()->get_memory_info();
		ram_free_mb = double(int64_t(mem.get("free", int64_t(0)))) / (1024.0 * 1024.0);
	}

	if (p_apply) {
		apply_preset(recommended_preset);
		set_upscaling_mode(recommended_upscaling, 0.25f);
	}

	Dictionary result;
	result["gpu_name"] = gpu_name;
	result["gpu_vendor"] = gpu_vendor;
	result["gpu_tier"] = tier;
	result["hardware_raytracing_supported"] = hw_rt;
	result["recommended_preset"] = recommended_preset;
	result["recommended_upscaling_mode"] = recommended_upscaling;
	result["ram_free_mb"] = ram_free_mb;
	result["applied"] = p_apply;
	return result;
}

void HybridGraphics::_ensure_default_upscalers() const {
	if (!upscaler_backends.has(SNAME("fsr2"))) {
		upscaler_backends[SNAME("fsr2")] = HybridUpscalerBackend::create_native_fsr2_backend();
	}
}

bool HybridGraphics::register_upscaler_backend(const Ref<HybridUpscalerBackend> &p_backend) {
	ERR_FAIL_COND_V(p_backend.is_null() || p_backend->get_backend_id() == StringName(), false);
	_ensure_default_upscalers();
	upscaler_backends[p_backend->get_backend_id()] = p_backend;
	return true;
}

void HybridGraphics::unregister_upscaler_backend(const StringName &p_backend_id) {
	if (p_backend_id == SNAME("fsr2")) {
		return; // Native FSR 2.2 fallback always remains registered.
	}
	upscaler_backends.erase(p_backend_id);
	if (active_upscaler_backend_id == p_backend_id) {
		active_upscaler_backend_id = SNAME("fsr2");
	}
}

PackedStringArray HybridGraphics::get_registered_upscaler_backends() const {
	_ensure_default_upscalers();
	PackedStringArray out;
	for (const KeyValue<StringName, Ref<HybridUpscalerBackend>> &kv : upscaler_backends) {
		out.push_back(String(kv.key));
	}
	return out;
}

Ref<HybridUpscalerBackend> HybridGraphics::get_upscaler_backend(const StringName &p_backend_id) const {
	_ensure_default_upscalers();
	const Ref<HybridUpscalerBackend> *ptr = upscaler_backends.getptr(p_backend_id);
	return ptr ? *ptr : Ref<HybridUpscalerBackend>();
}

bool HybridGraphics::select_upscaler_backend(const StringName &p_backend_id) {
	_ensure_default_upscalers();
	if (!upscaler_backends.has(p_backend_id)) {
		return false;
	}
	active_upscaler_backend_id = p_backend_id;
	return true;
}

void HybridGraphics::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridGraphics::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridGraphics::is_enabled);
	ClassDB::bind_method(D_METHOD("apply_preset", "preset_id"), &HybridGraphics::apply_preset);
	ClassDB::bind_method(D_METHOD("set_ray_tracing_gi_mode", "mode"), &HybridGraphics::set_ray_tracing_gi_mode);
	ClassDB::bind_method(D_METHOD("set_detailed_shadows", "enabled"), &HybridGraphics::set_detailed_shadows);
	ClassDB::bind_method(D_METHOD("set_advanced_reflections", "enabled"), &HybridGraphics::set_advanced_reflections);
	ClassDB::bind_method(D_METHOD("set_volumetric_atmosphere", "enabled"), &HybridGraphics::set_volumetric_atmosphere);
	ClassDB::bind_method(D_METHOD("set_cinematic_post_fx", "enabled"), &HybridGraphics::set_cinematic_post_fx);
	ClassDB::bind_method(D_METHOD("set_occlusion_and_lod_boost", "enabled"), &HybridGraphics::set_occlusion_and_lod_boost);
	ClassDB::bind_method(D_METHOD("set_enhanced_3d_physics", "enabled"), &HybridGraphics::set_enhanced_3d_physics);
	ClassDB::bind_method(D_METHOD("apply_from_project_settings"), &HybridGraphics::apply_from_project_settings);
	ClassDB::bind_method(D_METHOD("restore_original_settings"), &HybridGraphics::restore_original_settings);
	ClassDB::bind_method(D_METHOD("apply_to_environment", "env"), &HybridGraphics::apply_to_environment);
	ClassDB::bind_method(D_METHOD("restore_environment", "env"), &HybridGraphics::restore_environment);
	ClassDB::bind_method(D_METHOD("has_hardware_raytracing"), &HybridGraphics::has_hardware_raytracing);
	ClassDB::bind_method(D_METHOD("get_raytracing_diagnostics"), &HybridGraphics::get_raytracing_diagnostics);
	ClassDB::bind_method(D_METHOD("get_active_capabilities"), &HybridGraphics::get_active_capabilities);
	ClassDB::bind_method(D_METHOD("set_upscaling_mode", "mode", "sharpness"), &HybridGraphics::set_upscaling_mode, DEFVAL(0.25f));
	ClassDB::bind_method(D_METHOD("get_upscaling_mode"), &HybridGraphics::get_upscaling_mode);
	ClassDB::bind_method(D_METHOD("register_upscaler_backend", "backend"), &HybridGraphics::register_upscaler_backend);
	ClassDB::bind_method(D_METHOD("unregister_upscaler_backend", "backend_id"), &HybridGraphics::unregister_upscaler_backend);
	ClassDB::bind_method(D_METHOD("get_registered_upscaler_backends"), &HybridGraphics::get_registered_upscaler_backends);
	ClassDB::bind_method(D_METHOD("get_upscaler_backend", "backend_id"), &HybridGraphics::get_upscaler_backend);
	ClassDB::bind_method(D_METHOD("select_upscaler_backend", "backend_id"), &HybridGraphics::select_upscaler_backend);
	ClassDB::bind_method(D_METHOD("get_active_upscaler_backend_id"), &HybridGraphics::get_active_upscaler_backend_id);
	ClassDB::bind_method(D_METHOD("configure_directional_light_shadows", "light", "stabilize_cascades"), &HybridGraphics::configure_directional_light_shadows, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("auto_detect_optimal_preset", "apply"), &HybridGraphics::auto_detect_optimal_preset, DEFVAL(false));

	ADD_SIGNAL(MethodInfo("settings_applied", PropertyInfo(Variant::DICTIONARY, "summary")));

	BIND_ENUM_CONSTANT(PRESET_CUSTOM);
	BIND_ENUM_CONSTANT(PRESET_PERFORMANCE);
	BIND_ENUM_CONSTANT(PRESET_BALANCED);
	BIND_ENUM_CONSTANT(PRESET_ULTRA);

	BIND_ENUM_CONSTANT(GI_DISABLED);
	BIND_ENUM_CONSTANT(GI_IBL_PROBES);
	BIND_ENUM_CONSTANT(GI_SOFTWARE_RT);
	BIND_ENUM_CONSTANT(GI_SOFTWARE_RT_HIGH);
	BIND_ENUM_CONSTANT(GI_AUTO);

	BIND_ENUM_CONSTANT(SHADOW_STANDARD_2K);
	BIND_ENUM_CONSTANT(SHADOW_DETAILED_4K);
	BIND_ENUM_CONSTANT(SHADOW_CINEMATIC_8K);

	BIND_ENUM_CONSTANT(UPSCALING_OFF);
	BIND_ENUM_CONSTANT(UPSCALING_FSR2_QUALITY);
	BIND_ENUM_CONSTANT(UPSCALING_FSR2_BALANCED);
	BIND_ENUM_CONSTANT(UPSCALING_FSR2_PERFORMANCE);
	BIND_ENUM_CONSTANT(UPSCALING_FSR_ULTRA_PERFORMANCE);

	BIND_ENUM_CONSTANT(BACKEND_AUTO_FSR2);
	BIND_ENUM_CONSTANT(BACKEND_FSR1);
	BIND_ENUM_CONSTANT(BACKEND_FSR2);
	BIND_ENUM_CONSTANT(BACKEND_XESS_INTERFACE);
	BIND_ENUM_CONSTANT(BACKEND_DLSS_INTERFACE);
}
