/**************************************************************************/
/*  hybrid_spline_3d.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/path_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class HybridTerrain3D;
class MeshInstance3D;
class StaticBody3D;

class HybridSplineRoad3D : public Path3D {
	GDCLASS(HybridSplineRoad3D, Path3D);

private:
	float road_width = 6.0f;
	float shoulder_width = 2.0f;
	float sample_spacing = 2.0f;
	float height_offset = 0.06f;
	float uv_tiling = 0.2f;
	int terrain_paint_layer = 5; // Gravel / Road default layer.
	bool generate_collision = true;
	NodePath terrain_path;
	Ref<Material> road_material;

	MeshInstance3D *road_mesh_instance = nullptr;
	StaticBody3D *road_static_body = nullptr;
	Ref<ArrayMesh> road_mesh;

	void _ensure_default_material();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_road_width(float p_width);
	float get_road_width() const { return road_width; }

	void set_shoulder_width(float p_width);
	float get_shoulder_width() const { return shoulder_width; }

	void set_sample_spacing(float p_spacing);
	float get_sample_spacing() const { return sample_spacing; }

	void set_height_offset(float p_offset);
	float get_height_offset() const { return height_offset; }

	void set_uv_tiling(float p_tiling);
	float get_uv_tiling() const { return uv_tiling; }

	void set_terrain_paint_layer(int p_layer);
	int get_terrain_paint_layer() const { return terrain_paint_layer; }

	void set_generate_collision(bool p_gen);
	bool is_generating_collision() const { return generate_collision; }

	void set_terrain_path(const NodePath &p_path);
	NodePath get_terrain_path() const { return terrain_path; }

	void set_road_material(const Ref<Material> &p_mat);
	Ref<Material> get_road_material() const { return road_material; }

	bool conform_to_terrain(HybridTerrain3D *p_terrain);
	bool rebuild_road();
	Ref<ArrayMesh> get_generated_mesh() const { return road_mesh; }

	HybridSplineRoad3D() = default;
};

class HybridSplineRiver3D : public Path3D {
	GDCLASS(HybridSplineRiver3D, Path3D);

private:
	float river_width = 10.0f;
	float bank_width = 4.0f;
	float carve_depth = 2.4f;
	float flow_speed = 2.2f;
	float sample_spacing = 2.0f;
	int riverbed_paint_layer = 15; // Riverbed Slate default layer.
	Color shallow_color = Color(0.05f, 0.28f, 0.34f);
	Color deep_color = Color(0.01f, 0.08f, 0.14f);
	NodePath terrain_path;

	MeshInstance3D *river_mesh_instance = nullptr;
	Ref<ArrayMesh> river_mesh;
	Ref<Shader> river_shader;
	Ref<ShaderMaterial> river_material;

	void _ensure_river_material();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_river_width(float p_width);
	float get_river_width() const { return river_width; }

	void set_bank_width(float p_width);
	float get_bank_width() const { return bank_width; }

	void set_carve_depth(float p_depth);
	float get_carve_depth() const { return carve_depth; }

	void set_flow_speed(float p_speed);
	float get_flow_speed() const { return flow_speed; }

	void set_sample_spacing(float p_spacing);
	float get_sample_spacing() const { return sample_spacing; }

	void set_riverbed_paint_layer(int p_layer);
	int get_riverbed_paint_layer() const { return riverbed_paint_layer; }

	void set_shallow_color(const Color &p_color);
	Color get_shallow_color() const { return shallow_color; }

	void set_deep_color(const Color &p_color);
	Color get_deep_color() const { return deep_color; }

	void set_terrain_path(const NodePath &p_path);
	NodePath get_terrain_path() const { return terrain_path; }

	bool carve_into_terrain(HybridTerrain3D *p_terrain);
	bool rebuild_river();
	Vector3 get_flow_vector_at(const Vector3 &p_world_pos) const;
	Ref<ArrayMesh> get_generated_mesh() const { return river_mesh; }

	HybridSplineRiver3D() = default;
};

#endif // _3D_DISABLED
