/**************************************************************************/
/*  hybrid_shallow_water_3d.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_shallow_water_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"

HybridShallowWater3D::HybridShallowWater3D() {
	_ensure_grid();
}

void HybridShallowWater3D::_ensure_grid() {
	const int total = grid_w * grid_h;
	if (bed_height.size() != total) {
		bed_height.resize(total);
		fluid_depth.resize(total);
		flux_l.resize(total);
		flux_r.resize(total);
		flux_t.resize(total);
		flux_b.resize(total);
		velocity_xz.resize(total);
		for (int i = 0; i < total; i++) {
			bed_height.write[i] = 0.0f;
			fluid_depth.write[i] = 0.0f;
			flux_l.write[i] = 0.0f;
			flux_r.write[i] = 0.0f;
			flux_t.write[i] = 0.0f;
			flux_b.write[i] = 0.0f;
			velocity_xz.write[i] = Vector2();
		}
	}
}

void HybridShallowWater3D::configure_grid(int p_w, int p_h, const Vector2 &p_world_size) {
	grid_w = CLAMP(p_w, 8, 160);
	grid_h = CLAMP(p_h, 8, 160);
	world_size = Vector2(MAX(2.0f, float(p_world_size.x)), MAX(2.0f, float(p_world_size.y)));
	bed_height.clear();
	_ensure_grid();
}

void HybridShallowWater3D::set_fluid_preset(FluidPreset p_preset) {
	fluid_preset = p_preset;
	if (p_preset == FLUID_LAVA) {
		viscosity_damping = 0.92f;
		body_push_strength = 28.0f;
	} else if (p_preset == FLUID_MUD) {
		viscosity_damping = 0.95f;
		body_push_strength = 22.0f;
	} else {
		viscosity_damping = 0.992f;
		body_push_strength = 18.0f;
	}
	if (default_mat.is_valid()) {
		if (p_preset == FLUID_LAVA) {
			default_mat->set_albedo(Color(0.95f, 0.28f, 0.04f, 0.96f));
			default_mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
			default_mat->set_emission(Color(1.0f, 0.32f, 0.05f));
		} else if (p_preset == FLUID_MUD) {
			default_mat->set_albedo(Color(0.32f, 0.22f, 0.14f, 0.92f));
			default_mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, false);
		} else {
			default_mat->set_albedo(Color(0.06f, 0.36f, 0.48f, 0.78f));
			default_mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, false);
		}
	}
}

void HybridShallowWater3D::set_sloped_bed(float p_slope_x, float p_slope_z, float p_base_y) {
	_ensure_grid();
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	for (int z = 0; z < grid_h; z++) {
		float lz = float(z) * dz - world_size.y * 0.5f;
		for (int x = 0; x < grid_w; x++) {
			float lx = float(x) * dx - world_size.x * 0.5f;
			bed_height.write[z * grid_w + x] = p_base_y + lx * p_slope_x + lz * p_slope_z;
		}
	}
}

bool HybridShallowWater3D::load_terrain_heights(Node *p_terrain_node) {
	ERR_FAIL_NULL_V(p_terrain_node, false);
	if (!p_terrain_node->has_method(SNAME("get_height_at"))) {
		return false;
	}
	_ensure_grid();
	const Vector3 origin = is_inside_tree() ? get_global_position() : get_position();
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	for (int z = 0; z < grid_h; z++) {
		float wz = float(origin.z) + float(z) * dz - world_size.y * 0.5f;
		for (int x = 0; x < grid_w; x++) {
			float wx = float(origin.x) + float(x) * dx - world_size.x * 0.5f;
			float h = float(p_terrain_node->call(SNAME("get_height_at"), Vector3(real_t(wx), 0.0, real_t(wz))));
			bed_height.write[z * grid_w + x] = h - float(origin.y);
		}
	}
	return true;
}

void HybridShallowWater3D::set_bed_box(const Vector2 &p_min_xz, const Vector2 &p_max_xz, float p_height) {
	_ensure_grid();
	const Vector3 origin = is_inside_tree() ? get_global_position() : get_position();
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	for (int z = 0; z < grid_h; z++) {
		float wz = float(origin.z) + float(z) * dz - world_size.y * 0.5f;
		if (wz < p_min_xz.y || wz > p_max_xz.y) {
			continue;
		}
		for (int x = 0; x < grid_w; x++) {
			float wx = float(origin.x) + float(x) * dx - world_size.x * 0.5f;
			if (wx >= p_min_xz.x && wx <= p_max_xz.x) {
				bed_height.write[z * grid_w + x] = p_height - float(origin.y);
			}
		}
	}
}

void HybridShallowWater3D::add_fluid_volume(const Vector3 &p_world_pos, float p_radius, float p_depth) {
	_ensure_grid();
	const Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	const float r2 = MAX(0.05f, p_radius * p_radius);
	for (int z = 0; z < grid_h; z++) {
		float lz = float(z) * dz - world_size.y * 0.5f;
		for (int x = 0; x < grid_w; x++) {
			float lx = float(x) * dx - world_size.x * 0.5f;
			float d2 = (lx - float(local.x)) * (lx - float(local.x)) + (lz - float(local.z)) * (lz - float(local.z));
			if (d2 <= r2) {
				float w = 1.0f - Math::sqrt(d2 / r2) * 0.35f;
				fluid_depth.write[z * grid_w + x] = MAX(0.0f, fluid_depth[z * grid_w + x] + p_depth * w);
			}
		}
	}
}

void HybridShallowWater3D::clear_fluid() {
	_ensure_grid();
	for (int i = 0; i < fluid_depth.size(); i++) {
		fluid_depth.write[i] = 0.0f;
		flux_l.write[i] = 0.0f;
		flux_r.write[i] = 0.0f;
		flux_t.write[i] = 0.0f;
		flux_b.write[i] = 0.0f;
		velocity_xz.write[i] = Vector2();
	}
}

void HybridShallowWater3D::register_pushed_body(RigidBody3D *p_body) {
	ERR_FAIL_NULL(p_body);
	ObjectID id = p_body->get_instance_id();
	if (!pushed_bodies.has(id)) {
		pushed_bodies.push_back(id);
	}
}

void HybridShallowWater3D::clear_pushed_bodies() {
	pushed_bodies.clear();
}

void HybridShallowWater3D::step_fluid(float p_delta) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	_ensure_grid();

	const float dt = CLAMP(p_delta, 0.001f, 0.025f);
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	const float cell_area = dx * dz;
	const float pipe_k = dt * gravity * (dx + dz) * 0.5f;

	// 1. Update virtual pipe outflows from hydrostatic head differences (strictly mass-conserving!).
	for (int z = 0; z < grid_h; z++) {
		const int row = z * grid_w;
		for (int x = 0; x < grid_w; x++) {
			const int i = row + x;
			const float h_i = fluid_depth[i];
			if (h_i <= 1e-6f) {
				flux_l.write[i] = 0.0f;
				flux_r.write[i] = 0.0f;
				flux_t.write[i] = 0.0f;
				flux_b.write[i] = 0.0f;
				continue;
			}
			const float surf_i = bed_height[i] + h_i;

			float fL = (x > 0) ? MAX(0.0f, flux_l[i] * viscosity_damping + pipe_k * (surf_i - (bed_height[i - 1] + fluid_depth[i - 1]))) : 0.0f;
			float fR = (x + 1 < grid_w) ? MAX(0.0f, flux_r[i] * viscosity_damping + pipe_k * (surf_i - (bed_height[i + 1] + fluid_depth[i + 1]))) : 0.0f;
			float fT = (z > 0) ? MAX(0.0f, flux_t[i] * viscosity_damping + pipe_k * (surf_i - (bed_height[i - grid_w] + fluid_depth[i - grid_w]))) : 0.0f;
			float fB = (z + 1 < grid_h) ? MAX(0.0f, flux_b[i] * viscosity_damping + pipe_k * (surf_i - (bed_height[i + grid_w] + fluid_depth[i + grid_w]))) : 0.0f;

			// Scale outflows so total outflow in dt never exceeds available cell volume (guaranteed h >= 0 & exact mass conservation!).
			float out_sum = (fL + fR + fT + fB) * dt;
			float max_vol = h_i * cell_area;
			if (out_sum > max_vol && out_sum > 1e-8f) {
				float scale = max_vol / out_sum;
				fL *= scale;
				fR *= scale;
				fT *= scale;
				fB *= scale;
			}
			flux_l.write[i] = fL;
			flux_r.write[i] = fR;
			flux_t.write[i] = fT;
			flux_b.write[i] = fB;
		}
	}

	// 2. Integrate depth & compute velocity field.
	const float inv_area = 1.0f / MAX(1e-5f, cell_area);
	for (int z = 0; z < grid_h; z++) {
		const int row = z * grid_w;
		for (int x = 0; x < grid_w; x++) {
			const int i = row + x;
			float inflow = 0.0f;
			float in_from_l = (x > 0) ? flux_r[i - 1] : 0.0f;
			float in_from_r = (x + 1 < grid_w) ? flux_l[i + 1] : 0.0f;
			float in_from_t = (z > 0) ? flux_b[i - grid_w] : 0.0f;
			float in_from_b = (z + 1 < grid_h) ? flux_t[i + grid_w] : 0.0f;
			inflow = in_from_l + in_from_r + in_from_t + in_from_b;
			float outflow = flux_l[i] + flux_r[i] + flux_t[i] + flux_b[i];

			float h_old = fluid_depth[i];
			float h_new = MAX(0.0f, h_old + dt * (inflow - outflow) * inv_area);
			fluid_depth.write[i] = h_new;

			float avg_h = MAX(0.02f, 0.5f * (h_old + h_new));
			float qx = 0.5f * ((in_from_l - flux_l[i]) + (flux_r[i] - in_from_r));
			float qz = 0.5f * ((in_from_t - flux_t[i]) + (flux_b[i] - in_from_b));
			velocity_xz.write[i] = Vector2(CLAMP(qx / (dz * avg_h), -25.0f, 25.0f), CLAMP(qz / (dx * avg_h), -25.0f, 25.0f));
		}
	}

	// 3. Apply hydrodynamic push to registered dynamic rigid bodies.
	for (int i = 0; i < pushed_bodies.size(); i++) {
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(pushed_bodies[i]))) {
			if (rb->is_inside_tree()) {
				Vector3 bp = rb->get_global_position();
				float d = get_fluid_depth_at(bp);
				if (d > 0.02f) {
					Vector3 fv = get_fluid_velocity_at(bp);
					rb->apply_central_force(fv * real_t(body_push_strength * MIN(d, 2.0f) * float(rb->get_mass())));
				}
			}
		}
	}

	if (is_inside_tree()) {
		_update_mesh();
	}
	if (Time::get_singleton()) {
		last_step_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

void HybridShallowWater3D::_update_mesh() {
	if (surface_mesh.is_null()) {
		surface_mesh.instantiate();
	}
	if (default_mat.is_null()) {
		default_mat.instantiate();
		default_mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		default_mat->set_roughness(0.12f);
		set_fluid_preset(fluid_preset);
	}

	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedInt32Array indices;
	verts.resize(grid_w * grid_h);
	norms.resize(grid_w * grid_h);

	for (int z = 0; z < grid_h; z++) {
		float lz = float(z) * dz - world_size.y * 0.5f;
		for (int x = 0; x < grid_w; x++) {
			int i = z * grid_w + x;
			float lx = float(x) * dx - world_size.x * 0.5f;
			float y = bed_height[i] + fluid_depth[i];
			verts.set(i, Vector3(lx, y, lz));
			norms.set(i, Vector3(0.0f, 1.0f, 0.0f));
		}
	}
	for (int z = 0; z < grid_h - 1; z++) {
		for (int x = 0; x < grid_w - 1; x++) {
			int i00 = z * grid_w + x;
			int i10 = i00 + 1;
			int i01 = (z + 1) * grid_w + x;
			int i11 = i01 + 1;
			if (fluid_depth[i00] + fluid_depth[i10] + fluid_depth[i01] + fluid_depth[i11] > 0.01f) {
				indices.push_back(i00);
				indices.push_back(i10);
				indices.push_back(i01);
				indices.push_back(i10);
				indices.push_back(i11);
				indices.push_back(i01);
			}
		}
	}

	surface_mesh->clear_surfaces();
	if (!indices.is_empty()) {
		Array arr;
		arr.resize(Mesh::ARRAY_MAX);
		arr[Mesh::ARRAY_VERTEX] = verts;
		arr[Mesh::ARRAY_NORMAL] = norms;
		arr[Mesh::ARRAY_INDEX] = indices;
		surface_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
	}

	if (!mesh_instance) {
		mesh_instance = memnew(MeshInstance3D);
		mesh_instance->set_name("_ShallowWaterMesh");
		mesh_instance->set_material_override(default_mat);
		add_child(mesh_instance);
	}
	mesh_instance->set_mesh(surface_mesh);
}

float HybridShallowWater3D::get_fluid_depth_at(const Vector3 &p_world_pos) const {
	if (fluid_depth.is_empty()) {
		return 0.0f;
	}
	const Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	float u = (float(local.x) + world_size.x * 0.5f) / MAX(0.01f, world_size.x);
	float v = (float(local.z) + world_size.y * 0.5f) / MAX(0.01f, world_size.y);
	if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
		return 0.0f;
	}
	int gx = CLAMP(int(u * float(grid_w - 1)), 0, grid_w - 1);
	int gz = CLAMP(int(v * float(grid_h - 1)), 0, grid_h - 1);
	return fluid_depth[gz * grid_w + gx];
}

Vector3 HybridShallowWater3D::get_fluid_velocity_at(const Vector3 &p_world_pos) const {
	if (velocity_xz.is_empty()) {
		return Vector3();
	}
	const Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	float u = (float(local.x) + world_size.x * 0.5f) / MAX(0.01f, world_size.x);
	float v = (float(local.z) + world_size.y * 0.5f) / MAX(0.01f, world_size.y);
	if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
		return Vector3();
	}
	int gx = CLAMP(int(u * float(grid_w - 1)), 0, grid_w - 1);
	int gz = CLAMP(int(v * float(grid_h - 1)), 0, grid_h - 1);
	Vector2 vel = velocity_xz[gz * grid_w + gx];
	return Vector3(vel.x, 0.0f, vel.y);
}

float HybridShallowWater3D::get_total_volume() const {
	const float cell_area = (world_size.x / float(MAX(1, grid_w - 1))) * (world_size.y / float(MAX(1, grid_h - 1)));
	double sum = 0.0;
	for (int i = 0; i < fluid_depth.size(); i++) {
		sum += double(fluid_depth[i]);
	}
	return float(sum * double(cell_area));
}

Vector2 HybridShallowWater3D::get_fluid_center_of_mass_xz() const {
	const float dx = world_size.x / float(MAX(1, grid_w - 1));
	const float dz = world_size.y / float(MAX(1, grid_h - 1));
	double sum_h = 0.0;
	double sum_x = 0.0;
	double sum_z = 0.0;
	for (int z = 0; z < grid_h; z++) {
		double lz = double(z) * double(dz) - double(world_size.y) * 0.5;
		for (int x = 0; x < grid_w; x++) {
			double h = double(fluid_depth[z * grid_w + x]);
			if (h > 1e-6) {
				double lx = double(x) * double(dx) - double(world_size.x) * 0.5;
				sum_h += h;
				sum_x += lx * h;
				sum_z += lz * h;
			}
		}
	}
	if (sum_h <= 1e-8) {
		return Vector2();
	}
	return Vector2(float(sum_x / sum_h), float(sum_z / sum_h));
}

bool HybridShallowWater3D::has_finite_state() const {
	for (int i = 0; i < fluid_depth.size(); i++) {
		if (!Math::is_finite(fluid_depth[i]) || fluid_depth[i] < 0.0f) {
			return false;
		}
	}
	return true;
}

Dictionary HybridShallowWater3D::get_stats() const {
	float max_d = 0.0f;
	int wet = 0;
	for (int i = 0; i < fluid_depth.size(); i++) {
		if (fluid_depth[i] > 0.005f) {
			wet++;
			max_d = MAX(max_d, fluid_depth[i]);
		}
	}
	Dictionary d;
	d["grid_size"] = Vector2i(grid_w, grid_h);
	d["world_size"] = world_size;
	d["total_volume"] = get_total_volume();
	d["max_depth"] = max_d;
	d["wet_cells"] = wet;
	d["center_of_mass_xz"] = get_fluid_center_of_mass_xz();
	d["finite"] = has_finite_state();
	d["last_step_ms"] = last_step_ms;
	return d;
}

void HybridShallowWater3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_grid();
			set_physics_process(true);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (auto_simulate && !Engine::get_singleton()->is_editor_hint()) {
				step_fluid(float(get_physics_process_delta_time()));
			}
		} break;
	}
}

void HybridShallowWater3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_grid", "width", "height", "world_size"), &HybridShallowWater3D::configure_grid);
	ClassDB::bind_method(D_METHOD("set_fluid_preset", "preset"), &HybridShallowWater3D::set_fluid_preset);
	ClassDB::bind_method(D_METHOD("get_fluid_preset"), &HybridShallowWater3D::get_fluid_preset);
	ClassDB::bind_method(D_METHOD("set_auto_simulate", "auto_simulate"), &HybridShallowWater3D::set_auto_simulate);
	ClassDB::bind_method(D_METHOD("is_auto_simulating"), &HybridShallowWater3D::is_auto_simulating);
	ClassDB::bind_method(D_METHOD("set_sloped_bed", "slope_x", "slope_z", "base_y"), &HybridShallowWater3D::set_sloped_bed, DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("load_terrain_heights", "terrain_node"), &HybridShallowWater3D::load_terrain_heights);
	ClassDB::bind_method(D_METHOD("set_bed_box", "min_xz", "max_xz", "height"), &HybridShallowWater3D::set_bed_box);
	ClassDB::bind_method(D_METHOD("add_fluid_volume", "world_pos", "radius", "depth"), &HybridShallowWater3D::add_fluid_volume);
	ClassDB::bind_method(D_METHOD("clear_fluid"), &HybridShallowWater3D::clear_fluid);
	ClassDB::bind_method(D_METHOD("register_pushed_body", "body"), &HybridShallowWater3D::register_pushed_body);
	ClassDB::bind_method(D_METHOD("clear_pushed_bodies"), &HybridShallowWater3D::clear_pushed_bodies);
	ClassDB::bind_method(D_METHOD("step_fluid", "delta"), &HybridShallowWater3D::step_fluid);
	ClassDB::bind_method(D_METHOD("get_fluid_depth_at", "world_pos"), &HybridShallowWater3D::get_fluid_depth_at);
	ClassDB::bind_method(D_METHOD("get_fluid_velocity_at", "world_pos"), &HybridShallowWater3D::get_fluid_velocity_at);
	ClassDB::bind_method(D_METHOD("get_total_volume"), &HybridShallowWater3D::get_total_volume);
	ClassDB::bind_method(D_METHOD("get_fluid_center_of_mass_xz"), &HybridShallowWater3D::get_fluid_center_of_mass_xz);
	ClassDB::bind_method(D_METHOD("has_finite_state"), &HybridShallowWater3D::has_finite_state);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridShallowWater3D::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "fluid_preset", PROPERTY_HINT_ENUM, "Water,Lava,Mud"), "set_fluid_preset", "get_fluid_preset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_simulate"), "set_auto_simulate", "is_auto_simulating");

	BIND_ENUM_CONSTANT(FLUID_WATER);
	BIND_ENUM_CONSTANT(FLUID_LAVA);
	BIND_ENUM_CONSTANT(FLUID_MUD);
}

#endif // _3D_DISABLED
