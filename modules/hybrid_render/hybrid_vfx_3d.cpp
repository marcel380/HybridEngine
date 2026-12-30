/**************************************************************************/
/*  hybrid_vfx_3d.cpp                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_vfx_3d.h"

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/gpu_particles_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/particle_process_material.h"

Ref<Shader> HybridVFX3D::trail_shader;
Ref<Shader> HybridVFX3D::shockwave_shader;

namespace hybrid_vfx_detail {

static const char *TRAIL_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_add, depth_draw_never, cull_disabled, unshaded;

uniform vec4 u_color_start : source_color = vec4(0.35, 0.85, 1.0, 0.95);
uniform vec4 u_color_end : source_color = vec4(0.10, 0.35, 1.0, 0.0);

void fragment() {
	float t = clamp(UV.y, 0.0, 1.0);
	float edge = 1.0 - abs(UV.x * 2.0 - 1.0);
	float core = pow(clamp(edge, 0.0, 1.0), 1.4);
	vec4 col = mix(u_color_start, u_color_end, t);
	ALBEDO = col.rgb * (1.2 + core * 0.8);
	ALPHA = clamp(col.a * core * (1.0 - t), 0.0, 1.0);
}
)GLSL";

static const char *SHOCKWAVE_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, unshaded;

uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform float u_progress = 0.0;
uniform float u_distortion = 0.06;
uniform vec3 u_ring_color : source_color = vec3(0.75, 0.92, 1.0);

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);
	float ring_r = clamp(u_progress, 0.02, 0.98);
	float band = exp(-pow((r - ring_r) * 14.0, 2.0)) * (1.0 - u_progress);
	if (band <= 0.01) {
		discard;
	}
	vec2 dir = (r > 0.001) ? (p / r) : vec2(1.0, 0.0);
	vec2 refr_uv = clamp(SCREEN_UV + dir * (band * u_distortion), vec2(0.002), vec2(0.998));
	vec3 bg = texture(screen_texture, refr_uv).rgb;
	ALBEDO = bg + u_ring_color * band * 0.65;
	ALPHA = clamp(band * 1.4, 0.0, 1.0);
}
)GLSL";

} // namespace hybrid_vfx_detail

void HybridVFX3D::cleanup_shared_shaders() {
	trail_shader.unref();
	shockwave_shader.unref();
}

void HybridVFX3D::_ensure_internal_nodes() {
	if (!is_inside_tree()) {
		return;
	}
	if (!particles_node) {
		particles_node = memnew(GPUParticles3D);
		particles_node->set_name("_HybridVFXParticles");
		particles_node->set_amount(particle_amount);
		particles_node->set_lifetime(double(particle_lifetime));
		particles_node->set_emitting(emitting);
		particles_node->set_visibility_aabb(AABB(Vector3(-12, -12, -12), Vector3(24, 24, 24)));

		process_mat.instantiate();
		process_mat->set_emission_shape(ParticleProcessMaterial::EMISSION_SHAPE_SPHERE);
		process_mat->set_emission_sphere_radius(0.35f);
		process_mat->set_direction(Vector3(0, 1, 0));
		process_mat->set_spread(35.0f);
		process_mat->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 2.0f);
		process_mat->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 5.0f);
		process_mat->set_collision_mode(depth_collision_enabled ? ParticleProcessMaterial::COLLISION_RIGID : ParticleProcessMaterial::COLLISION_DISABLED);
		process_mat->set_collision_bounce(0.45f);
		particles_node->set_process_material(process_mat);

		Ref<QuadMesh> qm;
		qm.instantiate();
		qm->set_size(Vector2(0.24f, 0.24f));
		// Soft radial glow alpha texture so particles look smooth and luminous (never hard white squares).
		const int p_sz = 32;
		Ref<Image> p_img = Image::create_empty(p_sz, p_sz, false, Image::FORMAT_RGBA8);
		for (int py = 0; py < p_sz; py++) {
			float fy = (float(py) / float(p_sz - 1)) * 2.0f - 1.0f;
			for (int px = 0; px < p_sz; px++) {
				float fx = (float(px) / float(p_sz - 1)) * 2.0f - 1.0f;
				float r = Math::sqrt(fx * fx + fy * fy);
				float a = Math::pow(CLAMP(1.0f - r, 0.0f, 1.0f), 2.2f);
				p_img->set_pixel(px, py, Color(1.0f, 1.0f, 1.0f, a));
			}
		}
		Ref<ImageTexture> p_tex = ImageTexture::create_from_image(p_img);
		particle_draw_mat.instantiate();
		particle_draw_mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		particle_draw_mat->set_billboard_mode(BaseMaterial3D::BILLBOARD_PARTICLES);
		particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
		particle_draw_mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		particle_draw_mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, p_tex);
		particle_draw_mat->set_albedo(Color(1.0f, 0.55f, 0.15f, 0.9f));
		qm->set_material(particle_draw_mat);
		particles_node->set_draw_pass_mesh(0, qm);

		add_child(particles_node);
	}

	if (trail_shader.is_null()) {
		trail_shader.instantiate();
		trail_shader->set_code(hybrid_vfx_detail::TRAIL_SHADER_CODE);
	}
	if (trail_material.is_null()) {
		trail_material.instantiate();
		trail_material->set_shader(trail_shader);
		trail_material->set_shader_parameter("u_color_start", trail_color_start);
		trail_material->set_shader_parameter("u_color_end", trail_color_end);
	}
	if (!trail_mesh_instance) {
		trail_mesh.instantiate();
		trail_mesh_instance = memnew(MeshInstance3D);
		trail_mesh_instance->set_name("_HybridVFXTrail");
		trail_mesh_instance->set_mesh(trail_mesh);
		trail_mesh_instance->set_material_override(trail_material);
		trail_mesh_instance->set_as_top_level(true);
		trail_mesh_instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(trail_mesh_instance);
	}

	if (shockwave_shader.is_null()) {
		shockwave_shader.instantiate();
		shockwave_shader->set_code(hybrid_vfx_detail::SHOCKWAVE_SHADER_CODE);
	}
	if (shockwave_material.is_null()) {
		shockwave_material.instantiate();
		shockwave_material->set_shader(shockwave_shader);
	}
	if (!shockwave_mesh_instance) {
		Ref<PlaneMesh> pm;
		pm.instantiate();
		pm->set_size(Vector2(2.0f, 2.0f));
		shockwave_mesh_instance = memnew(MeshInstance3D);
		shockwave_mesh_instance->set_name("_HybridVFXShockwave");
		shockwave_mesh_instance->set_mesh(pm);
		shockwave_mesh_instance->set_material_override(shockwave_material);
		shockwave_mesh_instance->set_visible(false);
		shockwave_mesh_instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(shockwave_mesh_instance);
	}
}

void HybridVFX3D::_apply_preset_config(VFXPreset p_preset) {
	if (process_mat.is_null() || particle_draw_mat.is_null()) {
		return;
	}
	switch (p_preset) {
		case PRESET_FIRE:
			particle_draw_mat->set_albedo(Color(1.0f, 0.45f, 0.10f, 0.92f));
			particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
			process_mat->set_gravity(Vector3(0, 3.2f, 0));
			process_mat->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 1.5f);
			process_mat->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 3.8f);
			break;
		case PRESET_ICE:
			particle_draw_mat->set_albedo(Color(0.55f, 0.90f, 1.0f, 0.85f));
			particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
			process_mat->set_gravity(Vector3(0, -1.8f, 0));
			process_mat->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 2.2f);
			process_mat->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 5.5f);
			break;
		case PRESET_LIGHTNING:
			particle_draw_mat->set_albedo(Color(0.70f, 0.82f, 1.0f, 1.0f));
			particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
			process_mat->set_gravity(Vector3(0, -9.8f, 0));
			process_mat->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 6.0f);
			process_mat->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 14.0f);
			break;
		case PRESET_WIND:
			particle_draw_mat->set_albedo(Color(0.72f, 0.98f, 0.86f, 0.65f));
			particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
			process_mat->set_gravity(Vector3(4.5f, 0.4f, 1.2f));
			break;
		case PRESET_ANIME_SLASH:
			trail_enabled = true;
			trail_width = 0.72f;
			trail_color_start = Color(0.95f, 0.32f, 0.68f, 1.0f);
			trail_color_end = Color(0.25f, 0.75f, 1.0f, 0.0f);
			if (trail_material.is_valid()) {
				trail_material->set_shader_parameter("u_color_start", trail_color_start);
				trail_material->set_shader_parameter("u_color_end", trail_color_end);
			}
			particle_draw_mat->set_albedo(Color(1.0f, 0.62f, 0.88f, 0.95f));
			process_mat->set_gravity(Vector3(0, -6.0f, 0));
			break;
		case PRESET_DUST:
			particle_draw_mat->set_albedo(Color(0.68f, 0.62f, 0.52f, 0.48f));
			particle_draw_mat->set_blend_mode(BaseMaterial3D::BLEND_MODE_MIX);
			process_mat->set_gravity(Vector3(0, 0.6f, 0));
			break;
		case PRESET_SHOCKWAVE:
			particle_draw_mat->set_albedo(Color(0.75f, 0.92f, 1.0f, 0.82f));
			trigger_shockwave(6.0f, 0.65f, 0.07f);
			break;
	}
}

void HybridVFX3D::_update_ribbon_trail(float p_delta) {
	if (!trail_mesh_instance || trail_mesh.is_null()) {
		return;
	}
	if (trail_enabled) {
		Vector3 cur_pos = get_global_position();
		Vector3 cur_up = get_global_transform().basis.get_column(1).normalized();
		if (trail_points.is_empty() || trail_points[trail_points.size() - 1].pos.distance_to(cur_pos) >= real_t(trail_min_step)) {
			trail_points.push_back({ cur_pos, cur_up, 0.0f });
		}
	}

	uint32_t write_idx = 0;
	for (uint32_t i = 0; i < trail_points.size(); i++) {
		trail_points[i].age += p_delta;
		if (trail_points[i].age < trail_lifetime) {
			trail_points[write_idx++] = trail_points[i];
		}
	}
	trail_points.resize(write_idx);

	trail_mesh->clear_surfaces();
	if (trail_points.size() < 2) {
		return;
	}

	int n = int(trail_points.size());
	PackedVector3Array verts;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	verts.resize(n * 2);
	uvs.resize(n * 2);
	indices.resize((n - 1) * 6);

	for (int i = 0; i < n; i++) {
		const TrailSample &s = trail_points[uint32_t(i)];
		float t = CLAMP(s.age / MAX(0.01f, trail_lifetime), 0.0f, 1.0f);
		float half_w = trail_width * 0.5f * (1.0f - t * 0.65f);
		verts.set(i * 2 + 0, s.pos - s.up * real_t(half_w));
		verts.set(i * 2 + 1, s.pos + s.up * real_t(half_w));
		uvs.set(i * 2 + 0, Vector2(0.0f, t));
		uvs.set(i * 2 + 1, Vector2(1.0f, t));
	}
	for (int i = 0; i < n - 1; i++) {
		int b = i * 2;
		indices.set(i * 6 + 0, b + 0);
		indices.set(i * 6 + 1, b + 1);
		indices.set(i * 6 + 2, b + 2);
		indices.set(i * 6 + 3, b + 1);
		indices.set(i * 6 + 4, b + 3);
		indices.set(i * 6 + 5, b + 2);
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	trail_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
}

void HybridVFX3D::_update_shockwave(float p_delta) {
	if (!shockwave_active || !shockwave_mesh_instance || shockwave_material.is_null()) {
		return;
	}
	shockwave_age += p_delta;
	float t = CLAMP(shockwave_age / MAX(0.05f, shockwave_duration), 0.0f, 1.0f);
	if (t >= 1.0f) {
		shockwave_active = false;
		shockwave_mesh_instance->set_visible(false);
		return;
	}
	shockwave_mesh_instance->set_visible(true);
	shockwave_mesh_instance->set_scale(Vector3(shockwave_max_radius, 1.0f, shockwave_max_radius));
	shockwave_material->set_shader_parameter("u_progress", t);
	shockwave_material->set_shader_parameter("u_distortion", shockwave_distortion);
}

void HybridVFX3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_internal_nodes();
			_apply_preset_config(preset);
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			float dt = float(get_process_delta_time());
			_update_ribbon_trail(dt);
			_update_shockwave(dt);
		} break;
	}
}

void HybridVFX3D::add_trail_point(const Vector3 &p_world_pos, const Vector3 &p_up) {
	Vector3 u = p_up.length_squared() > real_t(1e-5) ? p_up.normalized() : Vector3(0, 1, 0);
	trail_points.push_back({ p_world_pos, u, 0.0f });
}

void HybridVFX3D::clear_trail() {
	trail_points.clear();
	if (trail_mesh.is_valid()) {
		trail_mesh->clear_surfaces();
	}
}

void HybridVFX3D::trigger_shockwave(float p_max_radius, float p_duration, float p_distortion) {
	shockwave_max_radius = MAX(0.5f, p_max_radius);
	shockwave_duration = MAX(0.05f, p_duration);
	shockwave_distortion = CLAMP(p_distortion, 0.0f, 0.25f);
	shockwave_age = 0.0f;
	shockwave_active = true;
	if (shockwave_mesh_instance) {
		shockwave_mesh_instance->set_visible(true);
	}
}

void HybridVFX3D::set_preset(VFXPreset p_preset) { preset = p_preset; _apply_preset_config(p_preset); }
void HybridVFX3D::apply_preset(int p_preset) { set_preset(VFXPreset(CLAMP(p_preset, 0, int(PRESET_SHOCKWAVE)))); }
void HybridVFX3D::set_emitting(bool p_emitting) { emitting = p_emitting; if (particles_node) { particles_node->set_emitting(emitting); } }
void HybridVFX3D::set_particle_amount(int p_amount) { particle_amount = CLAMP(p_amount, 4, 4096); if (particles_node) { particles_node->set_amount(particle_amount); } }
void HybridVFX3D::set_particle_lifetime(float p_life) { particle_lifetime = MAX(0.05f, p_life); if (particles_node) { particles_node->set_lifetime(double(particle_lifetime)); } }
void HybridVFX3D::set_depth_collision_enabled(bool p_enable) { depth_collision_enabled = p_enable; if (process_mat.is_valid()) { process_mat->set_collision_mode(p_enable ? ParticleProcessMaterial::COLLISION_RIGID : ParticleProcessMaterial::COLLISION_DISABLED); } }
void HybridVFX3D::set_trail_enabled(bool p_enable) { trail_enabled = p_enable; }
void HybridVFX3D::set_trail_width(float p_width) { trail_width = MAX(0.02f, p_width); }
void HybridVFX3D::set_trail_lifetime(float p_life) { trail_lifetime = MAX(0.05f, p_life); }
void HybridVFX3D::set_trail_color_start(const Color &p_col) { trail_color_start = p_col; if (trail_material.is_valid()) { trail_material->set_shader_parameter("u_color_start", p_col); } }
void HybridVFX3D::set_trail_color_end(const Color &p_col) { trail_color_end = p_col; if (trail_material.is_valid()) { trail_material->set_shader_parameter("u_color_end", p_col); } }

void HybridVFX3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_preset", "preset"), &HybridVFX3D::set_preset);
	ClassDB::bind_method(D_METHOD("get_preset"), &HybridVFX3D::get_preset);
	ClassDB::bind_method(D_METHOD("apply_preset", "preset"), &HybridVFX3D::apply_preset);
	ClassDB::bind_method(D_METHOD("set_emitting", "emitting"), &HybridVFX3D::set_emitting);
	ClassDB::bind_method(D_METHOD("is_emitting"), &HybridVFX3D::is_emitting);
	ClassDB::bind_method(D_METHOD("set_particle_amount", "amount"), &HybridVFX3D::set_particle_amount);
	ClassDB::bind_method(D_METHOD("get_particle_amount"), &HybridVFX3D::get_particle_amount);
	ClassDB::bind_method(D_METHOD("set_particle_lifetime", "lifetime"), &HybridVFX3D::set_particle_lifetime);
	ClassDB::bind_method(D_METHOD("get_particle_lifetime"), &HybridVFX3D::get_particle_lifetime);
	ClassDB::bind_method(D_METHOD("set_depth_collision_enabled", "enabled"), &HybridVFX3D::set_depth_collision_enabled);
	ClassDB::bind_method(D_METHOD("is_depth_collision_enabled"), &HybridVFX3D::is_depth_collision_enabled);
	ClassDB::bind_method(D_METHOD("set_trail_enabled", "enabled"), &HybridVFX3D::set_trail_enabled);
	ClassDB::bind_method(D_METHOD("is_trail_enabled"), &HybridVFX3D::is_trail_enabled);
	ClassDB::bind_method(D_METHOD("set_trail_width", "width"), &HybridVFX3D::set_trail_width);
	ClassDB::bind_method(D_METHOD("get_trail_width"), &HybridVFX3D::get_trail_width);
	ClassDB::bind_method(D_METHOD("set_trail_lifetime", "lifetime"), &HybridVFX3D::set_trail_lifetime);
	ClassDB::bind_method(D_METHOD("get_trail_lifetime"), &HybridVFX3D::get_trail_lifetime);
	ClassDB::bind_method(D_METHOD("set_trail_color_start", "color"), &HybridVFX3D::set_trail_color_start);
	ClassDB::bind_method(D_METHOD("get_trail_color_start"), &HybridVFX3D::get_trail_color_start);
	ClassDB::bind_method(D_METHOD("set_trail_color_end", "color"), &HybridVFX3D::set_trail_color_end);
	ClassDB::bind_method(D_METHOD("get_trail_color_end"), &HybridVFX3D::get_trail_color_end);
	ClassDB::bind_method(D_METHOD("add_trail_point", "world_pos", "up"), &HybridVFX3D::add_trail_point, DEFVAL(Vector3(0, 1, 0)));
	ClassDB::bind_method(D_METHOD("clear_trail"), &HybridVFX3D::clear_trail);
	ClassDB::bind_method(D_METHOD("get_trail_point_count"), &HybridVFX3D::get_trail_point_count);
	ClassDB::bind_method(D_METHOD("trigger_shockwave", "max_radius", "duration", "distortion"), &HybridVFX3D::trigger_shockwave, DEFVAL(6.0f), DEFVAL(0.55f), DEFVAL(0.06f));

	ADD_PROPERTY(PropertyInfo(Variant::INT, "preset", PROPERTY_HINT_ENUM, "Fire,Ice,Lightning,Wind,Anime Slash,Dust,Shockwave"), "set_preset", "get_preset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "emitting"), "set_emitting", "is_emitting");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "particle_amount", PROPERTY_HINT_RANGE, "4,4096,4"), "set_particle_amount", "get_particle_amount");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "particle_lifetime", PROPERTY_HINT_RANGE, "0.05,10.0,0.05,suffix:s"), "set_particle_lifetime", "get_particle_lifetime");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "depth_collision_enabled"), "set_depth_collision_enabled", "is_depth_collision_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "trail_enabled"), "set_trail_enabled", "is_trail_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "trail_width", PROPERTY_HINT_RANGE, "0.02,8.0,0.02,suffix:m"), "set_trail_width", "get_trail_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "trail_lifetime", PROPERTY_HINT_RANGE, "0.05,4.0,0.02,suffix:s"), "set_trail_lifetime", "get_trail_lifetime");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "trail_color_start"), "set_trail_color_start", "get_trail_color_start");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "trail_color_end"), "set_trail_color_end", "get_trail_color_end");

	BIND_ENUM_CONSTANT(PRESET_FIRE);
	BIND_ENUM_CONSTANT(PRESET_ICE);
	BIND_ENUM_CONSTANT(PRESET_LIGHTNING);
	BIND_ENUM_CONSTANT(PRESET_WIND);
	BIND_ENUM_CONSTANT(PRESET_ANIME_SLASH);
	BIND_ENUM_CONSTANT(PRESET_DUST);
	BIND_ENUM_CONSTANT(PRESET_SHOCKWAVE);
}

#endif // _3D_DISABLED
