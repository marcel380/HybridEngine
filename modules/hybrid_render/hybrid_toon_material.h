/**************************************************************************/
/*  hybrid_toon_material.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

class HybridToonMaterial : public ShaderMaterial {
	GDCLASS(HybridToonMaterial, ShaderMaterial);

private:
	static Ref<Shader> shared_toon_shader;

	// Base & Cel Shading (#13).
	Color albedo_color = Color(0.95f, 0.90f, 0.86f, 1.0f);
	Ref<Texture2D> albedo_texture;
	Color shadow_tint = Color(0.56f, 0.50f, 0.64f, 1.0f);
	float shadow_threshold = 0.08f;
	float shadow_smoothness = 0.045f;
	float pbr_blend = 0.0f; // 0 = pure anime cel, 1 = hybrid stylized PBR.
	float roughness = 0.45f;
	float metallic = 0.0f;

	// Stylized Specular.
	Color specular_color = Color(1.0f, 0.98f, 0.95f, 1.0f);
	float specular_size = 0.16f;
	float specular_smoothness = 0.05f;
	float specular_intensity = 0.45f;

	// Depth-based Rim Light (#13).
	bool rim_enabled = true;
	Color rim_color = Color(1.0f, 0.96f, 0.88f, 1.0f);
	float rim_width = 0.35f;
	float rim_intensity = 0.55f;
	float rim_depth_threshold = 0.0025f;

	// SDF Face Shadows (#14).
	bool sdf_face_enabled = false;
	Ref<Texture2D> sdf_face_map;
	Vector3 face_forward = Vector3(0.0f, 0.0f, 1.0f);
	Vector3 face_right = Vector3(1.0f, 0.0f, 0.0f);
	float sdf_smoothness = 0.04f;

	void _ensure_shader();
	void _sync_all_parameters();

protected:
	static void _bind_methods();

public:
	void set_albedo_color(const Color &p_color);
	Color get_albedo_color() const { return albedo_color; }

	void set_albedo_texture(const Ref<Texture2D> &p_tex);
	Ref<Texture2D> get_albedo_texture() const { return albedo_texture; }

	void set_shadow_tint(const Color &p_color);
	Color get_shadow_tint() const { return shadow_tint; }

	void set_shadow_threshold(float p_val);
	float get_shadow_threshold() const { return shadow_threshold; }

	void set_shadow_smoothness(float p_val);
	float get_shadow_smoothness() const { return shadow_smoothness; }

	void set_pbr_blend(float p_val);
	float get_pbr_blend() const { return pbr_blend; }

	void set_roughness(float p_val);
	float get_roughness() const { return roughness; }

	void set_metallic(float p_val);
	float get_metallic() const { return metallic; }

	void set_specular_color(const Color &p_color);
	Color get_specular_color() const { return specular_color; }

	void set_specular_size(float p_val);
	float get_specular_size() const { return specular_size; }

	void set_specular_smoothness(float p_val);
	float get_specular_smoothness() const { return specular_smoothness; }

	void set_specular_intensity(float p_val);
	float get_specular_intensity() const { return specular_intensity; }

	void set_rim_enabled(bool p_enabled);
	bool is_rim_enabled() const { return rim_enabled; }

	void set_rim_color(const Color &p_color);
	Color get_rim_color() const { return rim_color; }

	void set_rim_width(float p_val);
	float get_rim_width() const { return rim_width; }

	void set_rim_intensity(float p_val);
	float get_rim_intensity() const { return rim_intensity; }

	void set_rim_depth_threshold(float p_val);
	float get_rim_depth_threshold() const { return rim_depth_threshold; }

	void set_sdf_face_enabled(bool p_enabled);
	bool is_sdf_face_enabled() const { return sdf_face_enabled; }

	void set_sdf_face_map(const Ref<Texture2D> &p_tex);
	Ref<Texture2D> get_sdf_face_map() const { return sdf_face_map; }

	void set_face_forward(const Vector3 &p_dir);
	Vector3 get_face_forward() const { return face_forward; }

	void set_face_right(const Vector3 &p_dir);
	Vector3 get_face_right() const { return face_right; }

	void set_sdf_smoothness(float p_val);
	float get_sdf_smoothness() const { return sdf_smoothness; }

	static Ref<ImageTexture> create_procedural_sdf_face_map(int p_size = 256);
	static void cleanup_shared_shader();

	HybridToonMaterial();
};

#endif // _3D_DISABLED
