/**************************************************************************/
/*  hybrid_cloth_rope_3d.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/local_vector.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class MeshInstance3D;

class HybridCloth3D : public Node3D {
	GDCLASS(HybridCloth3D, Node3D);

private:
	struct Particle {
		Vector3 pos;
		Vector3 prev_pos;
		bool pinned = false;
	};

	int grid_w = 10;
	int grid_h = 8;
	Vector2 cloth_size = Vector2(2.4f, 1.8f);
	Vector3 wind_velocity = Vector3(2.5f, 0.0f, 0.6f);
	float gravity = 9.81f;
	float damping = 0.04f;
	int solver_iterations = 4;
	Ref<Material> cloth_material;

	LocalVector<Particle> particles;
	MeshInstance3D *mesh_instance = nullptr;
	Ref<ArrayMesh> cloth_mesh;
	double sim_time = 0.0;

	void _rebuild_grid();
	void _update_mesh();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_grid_dimensions(int p_w, int p_h);
	void set_cloth_size(const Vector2 &p_size) { cloth_size = p_size; _rebuild_grid(); }
	Vector2 get_cloth_size() const { return cloth_size; }

	void set_wind_velocity(const Vector3 &p_wind) { wind_velocity = p_wind; }
	Vector3 get_wind_velocity() const { return wind_velocity; }

	void set_cloth_material(const Ref<Material> &p_mat) { cloth_material = p_mat; }
	Ref<Material> get_cloth_material() const { return cloth_material; }

	void set_particle_pinned(int p_x, int p_y, bool p_pinned);
	void step_cloth(float p_delta);
	Vector3 get_particle_position(int p_index) const;
	int get_particle_count() const { return int(particles.size()); }
	bool has_finite_state() const;

	HybridCloth3D() = default;
};

class HybridRope3D : public Node3D {
	GDCLASS(HybridRope3D, Node3D);

private:
	struct RopeNode {
		Vector3 pos;
		Vector3 prev_pos;
		bool pinned = false;
	};

	int segment_count = 12;
	float rope_length = 6.0f;
	float rope_radius = 0.05f;
	float gravity = 9.81f;
	float damping = 0.03f;
	int solver_iterations = 6;
	NodePath start_anchor_path;
	NodePath end_anchor_path;

	LocalVector<RopeNode> nodes;
	MeshInstance3D *mesh_instance = nullptr;
	Ref<ArrayMesh> rope_mesh;

	void _rebuild_rope();
	void _update_mesh();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_segment_count(int p_count) { segment_count = CLAMP(p_count, 2, 64); _rebuild_rope(); }
	int get_segment_count() const { return segment_count; }

	void set_rope_length(float p_len) { rope_length = MAX(0.5f, p_len); _rebuild_rope(); }
	float get_rope_length() const { return rope_length; }

	void set_start_anchor_path(const NodePath &p_path) { start_anchor_path = p_path; }
	NodePath get_start_anchor_path() const { return start_anchor_path; }

	void set_end_anchor_path(const NodePath &p_path) { end_anchor_path = p_path; }
	NodePath get_end_anchor_path() const { return end_anchor_path; }

	void step_rope(float p_delta);
	Vector3 get_node_position(int p_index) const;
	int get_node_count() const { return int(nodes.size()); }
	bool has_finite_state() const;

	HybridRope3D() = default;
};

#endif // _3D_DISABLED
