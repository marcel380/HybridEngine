/**************************************************************************/
/*  hybrid_outline.h                                                      */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/binder_common.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

class MeshInstance3D;
class Node3D;

class HybridOutline : public RefCounted {
	GDCLASS(HybridOutline, RefCounted);

public:
	enum OutlineMode {
		MODE_INVERTED_HULL = 0,
		MODE_POST_PROCESS = 1,
	};

private:
	static Ref<Shader> inverted_hull_shader;
	static Ref<Shader> post_outline_shader;

protected:
	static void _bind_methods();

public:
	static Ref<ShaderMaterial> create_inverted_hull_material(const Color &p_color = Color(0.08f, 0.06f, 0.10f, 1.0f), float p_width = 0.018f, float p_distance_scale = 0.06f, float p_max_width = 0.08f, bool p_use_vertex_color_width = true);
	static Ref<ShaderMaterial> apply_inverted_hull_to_mesh(MeshInstance3D *p_mesh_instance, const Color &p_color = Color(0.08f, 0.06f, 0.10f, 1.0f), float p_width = 0.018f, float p_distance_scale = 0.06f, bool p_use_vertex_color_width = true);
	static Ref<ShaderMaterial> create_post_process_material(const Color &p_color = Color(0.05f, 0.04f, 0.07f, 1.0f), float p_depth_threshold = 0.0022f, float p_normal_threshold = 0.35f, float p_thickness = 1.25f, float p_sky_depth_cutoff = 0.00015f);
	static MeshInstance3D *create_post_process_overlay(Node3D *p_parent, const Color &p_color = Color(0.05f, 0.04f, 0.07f, 1.0f), float p_depth_threshold = 0.0022f, float p_normal_threshold = 0.35f, float p_thickness = 1.25f);
	static void cleanup_shared_shaders();

	HybridOutline() = default;
};

VARIANT_ENUM_CAST(HybridOutline::OutlineMode);

#endif // _3D_DISABLED
