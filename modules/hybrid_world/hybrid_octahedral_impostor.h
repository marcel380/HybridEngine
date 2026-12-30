/**************************************************************************/
/*  hybrid_octahedral_impostor.h                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/node_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class MeshInstance3D;

class HybridOctahedralImpostor : public Node3D {
	GDCLASS(HybridOctahedralImpostor, Node3D);

private:
	int grid_size = 8; // 8x8 octahedral hemisphere directions = 64 views.
	float quad_size = 8.0f;
	float alpha_scissor = 0.35f;
	bool full_sphere = false;

	Ref<ImageTexture> albedo_atlas;
	Ref<ImageTexture> normal_atlas;
	Ref<ImageTexture> depth_atlas;
	Ref<QuadMesh> quad_mesh;
	Ref<Shader> impostor_shader;
	Ref<ShaderMaterial> impostor_material;
	MeshInstance3D *quad_instance = nullptr;

	void _ensure_internal_nodes();
	void _sync_material();

	static Vector3 _octahedral_grid_to_dir(float p_u, float p_v, bool p_full_sphere);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_grid_size(int p_size);
	int get_grid_size() const { return grid_size; }

	void set_quad_size(float p_size);
	float get_quad_size() const { return quad_size; }

	void set_alpha_scissor(float p_scissor);
	float get_alpha_scissor() const { return alpha_scissor; }

	void set_full_sphere(bool p_full);
	bool is_full_sphere() const { return full_sphere; }

	void set_albedo_atlas(const Ref<ImageTexture> &p_tex);
	Ref<ImageTexture> get_albedo_atlas() const { return albedo_atlas; }

	void set_normal_atlas(const Ref<ImageTexture> &p_tex);
	Ref<ImageTexture> get_normal_atlas() const { return normal_atlas; }

	void set_depth_atlas(const Ref<ImageTexture> &p_tex);
	Ref<ImageTexture> get_depth_atlas() const { return depth_atlas; }

	// Bakes an octahedral albedo + normal + depth atlas directly from any Mesh or Node3D scene (SubViewport-assisted).
	bool bake_from_mesh(const Ref<Mesh> &p_mesh, int p_atlas_resolution = 512, int p_grid_size = 8, const Color &p_base_tint = Color(0.22f, 0.45f, 0.18f));
	bool bake_from_scene_subviewport(Node3D *p_scene_root, int p_atlas_resolution = 256, int p_grid_size = 4);
	Ref<ShaderMaterial> get_impostor_material() const { return impostor_material; }

	HybridOctahedralImpostor();
	~HybridOctahedralImpostor();
};

#endif // _3D_DISABLED
