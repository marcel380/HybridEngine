/**************************************************************************/
/*  hybrid_level_tools.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_level_tools.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

#ifndef _3D_DISABLED
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/path_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/curve.h"
#include "scene/resources/surface_tool.h"

#include <cmath>

// ======================== HybridLevelTools (P001, P002, P007, P009) ========================

Dictionary HybridLevelTools::drop_to_physics(const Array &p_nodes, Node *p_terrain, float p_floor_y, float p_vertical_offset) {
	Dictionary undo_map;
	int dropped = 0;
	bool has_th = p_terrain && p_terrain->has_method(SNAME("get_height_at"));
	bool has_tn = p_terrain && p_terrain->has_method(SNAME("get_normal_at"));

	for (int i = 0; i < p_nodes.size(); i++) {
		Node3D *n = Object::cast_to<Node3D>(p_nodes[i].get_validated_object());
		if (!n) {
			continue;
		}
		Transform3D orig = n->is_inside_tree() ? n->get_global_transform() : n->get_transform();
		undo_map[int64_t(n->get_instance_id())] = orig;

		Vector3 pos = orig.origin;
		float target_y = p_floor_y;
		if (has_th) {
			target_y = float(p_terrain->call(SNAME("get_height_at"), pos));
		}
		pos.y = real_t(target_y + p_vertical_offset);

		Basis basis = orig.basis;
		if (has_tn) {
			Vector3 normal = Vector3(p_terrain->call(SNAME("get_normal_at"), pos));
			if (normal.length_squared() > real_t(0.1)) {
				Vector3 scale = basis.get_scale();
				Vector3 up = normal.normalized();
				Vector3 fwd = basis.get_column(2);
				fwd = (fwd - up * fwd.dot(up));
				fwd = fwd.length_squared() > real_t(1e-4) ? fwd.normalized() : Vector3(0, 0, 1);
				Vector3 right = up.cross(fwd).normalized();
				basis = Basis(right, up, right.cross(up).normalized()).scaled(scale);
			}
		}

		Transform3D final_xf(basis, pos);
		if (n->is_inside_tree()) {
			n->set_global_transform(final_xf);
		} else {
			n->set_transform(final_xf);
		}
		dropped++;
	}

	Dictionary out;
	out["ok"] = true;
	out["dropped_count"] = dropped;
	out["undo_snapshot"] = undo_map;
	return out;
}

int HybridLevelTools::revert_transform_snapshot(const Dictionary &p_snapshot) {
	int reverted = 0;
	Array keys = p_snapshot.keys();
	for (int i = 0; i < keys.size(); i++) {
		int64_t oid = int64_t(keys[i]);
		if (Node3D *n = Object::cast_to<Node3D>(ObjectDB::get_instance(ObjectID(uint64_t(oid))))) {
			Transform3D xf = p_snapshot[keys[i]];
			if (n->is_inside_tree()) {
				n->set_global_transform(xf);
			} else {
				n->set_transform(xf);
			}
			reverted++;
		}
	}
	return reverted;
}

Transform3D HybridLevelTools::snap_to_surface(Node3D *p_node, const Vector3 &p_hit_pos, const Vector3 &p_hit_normal, float p_normal_offset, bool p_align_normal) {
	Vector3 up = p_hit_normal.length_squared() > real_t(1e-5) ? p_hit_normal.normalized() : Vector3(0, 1, 0);
	Vector3 target_pos = p_hit_pos + up * real_t(p_normal_offset);
	Basis b;
	if (p_node) {
		Transform3D cur = p_node->is_inside_tree() ? p_node->get_global_transform() : p_node->get_transform();
		b = cur.basis;
	}
	if (p_align_normal) {
		Vector3 sc = b.get_scale();
		Vector3 ref_fwd = (std::abs(float(up.y)) < 0.99f) ? Vector3(0, 1, 0) : Vector3(0, 0, 1);
		Vector3 right = ref_fwd.cross(up).normalized();
		Vector3 fwd = up.cross(right).normalized();
		b = Basis(right, up, fwd).scaled(sc);
	}
	Transform3D xf(b, target_pos);
	if (p_node) {
		if (p_node->is_inside_tree()) {
			p_node->set_global_transform(xf);
		} else {
			p_node->set_transform(xf);
		}
	}
	return xf;
}

Dictionary HybridLevelTools::batch_replace_nodes(const Array &p_nodes, const Ref<PackedScene> &p_scene, const Ref<Mesh> &p_mesh) {
	Dictionary out;
	Array replacements;
	int replaced = 0;

	for (int i = 0; i < p_nodes.size(); i++) {
		Node3D *old_n = Object::cast_to<Node3D>(p_nodes[i].get_validated_object());
		if (!old_n) {
			continue;
		}
		if (p_mesh.is_valid()) {
			if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(old_n)) {
				mi->set_mesh(p_mesh);
				replacements.push_back(mi);
				replaced++;
				continue;
			}
		}
		if (p_scene.is_valid()) {
			Node *inst = p_scene->instantiate();
			if (Node3D *new_n = Object::cast_to<Node3D>(inst)) {
				new_n->set_transform(old_n->get_transform());
				new_n->set_name(old_n->get_name());
				List<StringName> metas;
				old_n->get_meta_list(&metas);
				for (const StringName &mk : metas) {
					new_n->set_meta(mk, old_n->get_meta(mk));
				}
				if (Node *parent = old_n->get_parent()) {
					int idx = old_n->get_index();
					parent->remove_child(old_n);
					parent->add_child(new_n);
					parent->move_child(new_n, idx);
					old_n->queue_free();
				}
				replacements.push_back(new_n);
				replaced++;
			} else if (inst) {
				memdelete(inst);
			}
		}
	}

	out["ok"] = replaced > 0;
	out["replaced_count"] = replaced;
	out["replacements"] = replacements;
	return out;
}

Dictionary HybridLevelTools::apply_random_variation(const Array &p_nodes, float p_max_yaw_deg, float p_max_tilt_deg, const Vector2 &p_scale_range, int p_seed) {
	Dictionary undo_map;
	int modified = 0;
	uint64_t rng = uint64_t(p_seed) * 6364136223846793005ULL + 1442695040888963407ULL;
	auto next_f = [&]() -> float {
		rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
		return float((rng >> 33) & 0x7FFFFFFFu) / float(0x7FFFFFFFu);
	};

	float min_s = MAX(0.1f, float(p_scale_range.x));
	float max_s = MAX(min_s, float(p_scale_range.y));

	for (int i = 0; i < p_nodes.size(); i++) {
		Node3D *n = Object::cast_to<Node3D>(p_nodes[i].get_validated_object());
		if (!n) {
			continue;
		}
		Transform3D orig = n->get_transform();
		undo_map[int64_t(n->get_instance_id())] = orig;

		float yaw = Math::deg_to_rad((next_f() * 2.0f - 1.0f) * p_max_yaw_deg);
		float tx = Math::deg_to_rad((next_f() * 2.0f - 1.0f) * p_max_tilt_deg);
		float tz = Math::deg_to_rad((next_f() * 2.0f - 1.0f) * p_max_tilt_deg);
		float sc = Math::lerp(min_s, max_s, next_f());

		Basis rot = Basis::from_euler(Vector3(tx, yaw, tz));
		rot.scale(Vector3(sc, sc, sc));
		n->set_transform(Transform3D(rot, orig.origin));
		modified++;
	}

	Dictionary out;
	out["ok"] = true;
	out["modified_count"] = modified;
	out["undo_snapshot"] = undo_map;
	return out;
}

void HybridLevelTools::_bind_methods() {
	ClassDB::bind_static_method("HybridLevelTools", D_METHOD("drop_to_physics", "nodes", "terrain", "floor_y", "vertical_offset"), &HybridLevelTools::drop_to_physics, DEFVAL(Variant()), DEFVAL(0.0f), DEFVAL(0.0f));
	ClassDB::bind_static_method("HybridLevelTools", D_METHOD("revert_transform_snapshot", "snapshot"), &HybridLevelTools::revert_transform_snapshot);
	ClassDB::bind_static_method("HybridLevelTools", D_METHOD("snap_to_surface", "node", "hit_pos", "hit_normal", "normal_offset", "align_normal"), &HybridLevelTools::snap_to_surface, DEFVAL(0.0f), DEFVAL(true));
	ClassDB::bind_static_method("HybridLevelTools", D_METHOD("batch_replace_nodes", "nodes", "scene", "mesh"), &HybridLevelTools::batch_replace_nodes, DEFVAL(Ref<PackedScene>()), DEFVAL(Ref<Mesh>()));
	ClassDB::bind_static_method("HybridLevelTools", D_METHOD("apply_random_variation", "nodes", "max_yaw_deg", "max_tilt_deg", "scale_range", "seed"), &HybridLevelTools::apply_random_variation, DEFVAL(180.0f), DEFVAL(6.0f), DEFVAL(Vector2(0.85f, 1.20f)), DEFVAL(1337));
}

// ======================== HybridPropSpline3D (P003) ========================

int HybridPropSpline3D::rebuild_props(Node *p_terrain, Path3D *p_path) {
	// Remove previously spawned child props.
	for (int i = get_child_count() - 1; i >= 0; i--) {
		Node *ch = get_child(i);
		if (ch->has_meta(SNAME("_hybrid_spline_prop"))) {
			remove_child(ch);
			memdelete(ch);
		}
	}
	placed_count = 0;

	PackedVector3Array pts = control_points;
	if (p_path && p_path->get_curve().is_valid()) {
		pts = p_path->get_curve()->get_baked_points();
	}
	if (pts.size() < 2) {
		return 0;
	}

	bool has_th = p_terrain && p_terrain->has_method(SNAME("get_height_at"));
	float accum = 0.0f;

	for (int i = 0; i < pts.size() - 1; i++) {
		Vector3 a = pts[i];
		Vector3 b = pts[i + 1];
		Vector3 seg = b - a;
		float seg_len = float(seg.length());
		if (seg_len < 0.001f) {
			continue;
		}
		Vector3 tangent = seg / real_t(seg_len);
		Vector3 right = Vector3(0, 1, 0).cross(tangent);
		right = right.length_squared() > real_t(1e-4) ? right.normalized() : Vector3(1, 0, 0);

		float d = accum;
		while (d <= seg_len) {
			Vector3 pos = a + tangent * real_t(d) + right * real_t(lateral_offset);
			if (has_th) {
				pos.y = real_t(float(p_terrain->call(SNAME("get_height_at"), pos)));
			}
			Node3D *item = nullptr;
			if (prop_scene.is_valid()) {
				item = Object::cast_to<Node3D>(prop_scene->instantiate());
			} else if (prop_mesh.is_valid()) {
				MeshInstance3D *mi = memnew(MeshInstance3D);
				mi->set_mesh(prop_mesh);
				item = mi;
			}
			if (item) {
				item->set_meta(SNAME("_hybrid_spline_prop"), true);
				Basis rot = align_to_tangent ? Basis(right, Vector3(0, 1, 0), tangent) : Basis();
				item->set_transform(Transform3D(rot, pos));
				add_child(item);
				placed_count++;
			}
			d += spacing;
		}
		accum = d - seg_len;
	}
	return placed_count;
}

void HybridPropSpline3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_prop_mesh", "mesh"), &HybridPropSpline3D::set_prop_mesh);
	ClassDB::bind_method(D_METHOD("get_prop_mesh"), &HybridPropSpline3D::get_prop_mesh);
	ClassDB::bind_method(D_METHOD("set_prop_scene", "scene"), &HybridPropSpline3D::set_prop_scene);
	ClassDB::bind_method(D_METHOD("get_prop_scene"), &HybridPropSpline3D::get_prop_scene);
	ClassDB::bind_method(D_METHOD("set_spacing", "spacing"), &HybridPropSpline3D::set_spacing);
	ClassDB::bind_method(D_METHOD("get_spacing"), &HybridPropSpline3D::get_spacing);
	ClassDB::bind_method(D_METHOD("set_lateral_offset", "offset"), &HybridPropSpline3D::set_lateral_offset);
	ClassDB::bind_method(D_METHOD("get_lateral_offset"), &HybridPropSpline3D::get_lateral_offset);
	ClassDB::bind_method(D_METHOD("set_align_to_tangent", "align"), &HybridPropSpline3D::set_align_to_tangent);
	ClassDB::bind_method(D_METHOD("is_align_to_tangent"), &HybridPropSpline3D::is_align_to_tangent);
	ClassDB::bind_method(D_METHOD("set_control_points", "points"), &HybridPropSpline3D::set_control_points);
	ClassDB::bind_method(D_METHOD("get_control_points"), &HybridPropSpline3D::get_control_points);
	ClassDB::bind_method(D_METHOD("rebuild_props", "terrain", "path"), &HybridPropSpline3D::rebuild_props, DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_placed_count"), &HybridPropSpline3D::get_placed_count);
}

// ======================== HybridCameraBookmarks (P004) ========================

bool HybridCameraBookmarks::save_bookmark(const String &p_scene_key, int p_slot_1_to_9, const Transform3D &p_transform) {
	ERR_FAIL_COND_V(p_slot_1_to_9 < 1 || p_slot_1_to_9 > MAX_SLOTS, false);
	String key = p_scene_key.is_empty() ? String("default") : p_scene_key;
	bookmarks[key][p_slot_1_to_9] = p_transform;
	return true;
}

bool HybridCameraBookmarks::has_bookmark(const String &p_scene_key, int p_slot_1_to_9) const {
	String key = p_scene_key.is_empty() ? String("default") : p_scene_key;
	const HashMap<int, Transform3D> *scene_map = bookmarks.getptr(key);
	return scene_map && scene_map->has(p_slot_1_to_9);
}

Transform3D HybridCameraBookmarks::get_bookmark(const String &p_scene_key, int p_slot_1_to_9) const {
	String key = p_scene_key.is_empty() ? String("default") : p_scene_key;
	const HashMap<int, Transform3D> *scene_map = bookmarks.getptr(key);
	if (scene_map) {
		if (const Transform3D *xf = scene_map->getptr(p_slot_1_to_9)) {
			return *xf;
		}
	}
	return Transform3D();
}

Dictionary HybridCameraBookmarks::list_scene_bookmarks(const String &p_scene_key) const {
	Dictionary out;
	String key = p_scene_key.is_empty() ? String("default") : p_scene_key;
	if (const HashMap<int, Transform3D> *scene_map = bookmarks.getptr(key)) {
		for (const KeyValue<int, Transform3D> &kv : *scene_map) {
			out[kv.key] = kv.value;
		}
	}
	return out;
}

Error HybridCameraBookmarks::persist_to_disk() const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(storage_path) : storage_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());
	Dictionary root;
	for (const KeyValue<String, HashMap<int, Transform3D>> &skv : bookmarks) {
		Dictionary slots;
		for (const KeyValue<int, Transform3D> &kv : skv.value) {
			Dictionary d;
			Vector3 pos = kv.value.origin;
			Vector3 rot = kv.value.basis.get_euler();
			d["pos"] = Array({ double(pos.x), double(pos.y), double(pos.z) });
			d["rot"] = Array({ double(rot.x), double(rot.y), double(rot.z) });
			slots[itos(kv.key)] = d;
		}
		root[skv.key] = slots;
	}
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(root, "\t"));
	f->flush();
	return OK;
}

Error HybridCameraBookmarks::load_from_disk() {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(storage_path) : storage_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		return ERR_PARSE_ERROR;
	}
	bookmarks.clear();
	Dictionary root = parsed;
	Array skeys = root.keys();
	for (int i = 0; i < skeys.size(); i++) {
		String sk = String(skeys[i]);
		Dictionary slots = root[skeys[i]];
		Array slkeys = slots.keys();
		for (int j = 0; j < slkeys.size(); j++) {
			int slot = String(slkeys[j]).to_int();
			Dictionary d = slots[slkeys[j]];
			Array pa = d.get("pos", Array());
			Array ra = d.get("rot", Array());
			if (pa.size() == 3 && ra.size() == 3) {
				Vector3 pos = Vector3(real_t(double(pa[0])), real_t(double(pa[1])), real_t(double(pa[2])));
				Vector3 rot = Vector3(real_t(double(ra[0])), real_t(double(ra[1])), real_t(double(ra[2])));
				bookmarks[sk][slot] = Transform3D(Basis::from_euler(rot), pos);
			}
		}
	}
	return OK;
}

void HybridCameraBookmarks::_bind_methods() {
	ClassDB::bind_method(D_METHOD("save_bookmark", "scene_key", "slot_1_to_9", "transform"), &HybridCameraBookmarks::save_bookmark);
	ClassDB::bind_method(D_METHOD("has_bookmark", "scene_key", "slot_1_to_9"), &HybridCameraBookmarks::has_bookmark);
	ClassDB::bind_method(D_METHOD("get_bookmark", "scene_key", "slot_1_to_9"), &HybridCameraBookmarks::get_bookmark);
	ClassDB::bind_method(D_METHOD("list_scene_bookmarks", "scene_key"), &HybridCameraBookmarks::list_scene_bookmarks);
	ClassDB::bind_method(D_METHOD("persist_to_disk"), &HybridCameraBookmarks::persist_to_disk);
	ClassDB::bind_method(D_METHOD("load_from_disk"), &HybridCameraBookmarks::load_from_disk);
}

// ======================== HybridMeasureTool3D (P005) ========================

void HybridMeasureTool3D::set_points(const Vector3 &p_a, const Vector3 &p_b) {
	point_a = p_a;
	point_b = p_b;
}

Dictionary HybridMeasureTool3D::measure(const Vector3 &p_a, const Vector3 &p_b) {
	Vector3 delta = p_b - p_a;
	double dist_3d = double(delta.length());
	double horiz = std::sqrt(double(delta.x) * double(delta.x) + double(delta.z) * double(delta.z));
	double vert = double(delta.y);
	double slope_deg = (horiz > 1e-6) ? Math::rad_to_deg(std::atan2(std::abs(vert), horiz)) : (std::abs(vert) > 1e-6 ? 90.0 : 0.0);

	Dictionary d;
	d["distance_3d_m"] = dist_3d;
	d["horizontal_m"] = horiz;
	d["vertical_m"] = vert;
	d["slope_deg"] = slope_deg;
	d["walkable"] = slope_deg < 38.0;
	return d;
}

void HybridMeasureTool3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_points", "point_a", "point_b"), &HybridMeasureTool3D::set_points);
	ClassDB::bind_static_method("HybridMeasureTool3D", D_METHOD("measure", "point_a", "point_b"), &HybridMeasureTool3D::measure);
	ClassDB::bind_method(D_METHOD("get_measurement"), &HybridMeasureTool3D::get_measurement);
}

// ======================== HybridGreybox3D (P006) ========================

Ref<Shader> HybridGreybox3D::grid_shader;

static const char *HYBRID_GREYBOX_GRID_SHADER = R"GODOT(
shader_type spatial;
render_mode cull_back, diffuse_lambert, specular_schlick_ggx;

uniform vec4 base_color : source_color = vec4(0.56, 0.60, 0.66, 1.0);
varying vec3 v_wpos;
varying vec3 v_wnorm;

void vertex() {
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wnorm = abs((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec2 uv = (v_wnorm.y > 0.6) ? v_wpos.xz : ((v_wnorm.x > 0.6) ? v_wpos.zy : v_wpos.xy);
	vec2 g1 = abs(fract(uv - 0.5) - 0.5) / max(fwidth(uv), vec2(0.001));
	float line_1m = 1.0 - min(min(g1.x, g1.y), 1.0);
	float checker = mod(floor(uv.x) + floor(uv.y), 2.0);
	vec3 col = mix(base_color.rgb * 0.88, base_color.rgb * 1.05, checker);
	col = mix(col, vec3(0.14, 0.16, 0.20), line_1m * 0.55);
	ALBEDO = col;
	ROUGHNESS = 0.78;
}
)GODOT";

void HybridGreybox3D::_ensure_grid_shader() {
	if (grid_shader.is_null()) {
		grid_shader.instantiate();
		grid_shader->set_code(String::utf8(HYBRID_GREYBOX_GRID_SHADER));
	}
}

void HybridGreybox3D::cleanup_shared_shader() {
	grid_shader.unref();
}

static void _add_box_to_st(Ref<SurfaceTool> &p_st, const Vector3 &p_min, const Vector3 &p_max, PackedVector3Array &r_col) {
	const Vector3 c[8] = {
		Vector3(p_min.x, p_min.y, p_min.z), Vector3(p_max.x, p_min.y, p_min.z),
		Vector3(p_max.x, p_max.y, p_min.z), Vector3(p_min.x, p_max.y, p_min.z),
		Vector3(p_min.x, p_min.y, p_max.z), Vector3(p_max.x, p_min.y, p_max.z),
		Vector3(p_max.x, p_max.y, p_max.z), Vector3(p_min.x, p_max.y, p_max.z)
	};
	const int faces[6][4] = {
		{ 4, 5, 6, 7 }, { 1, 0, 3, 2 }, { 3, 7, 6, 2 },
		{ 0, 1, 5, 4 }, { 5, 1, 2, 6 }, { 0, 4, 7, 3 }
	};
	const Vector3 norms[6] = {
		Vector3(0, 0, 1), Vector3(0, 0, -1), Vector3(0, 1, 0),
		Vector3(0, -1, 0), Vector3(1, 0, 0), Vector3(-1, 0, 0)
	};
	const int tri[6] = { 0, 1, 2, 0, 2, 3 };
	for (int f = 0; f < 6; f++) {
		for (int k = 0; k < 6; k++) {
			Vector3 v = c[faces[f][tri[k]]];
			p_st->set_normal(norms[f]);
			p_st->add_vertex(v);
			r_col.push_back(v);
		}
	}
}

void HybridGreybox3D::rebuild_geometry() {
	Ref<SurfaceTool> st;
	st.instantiate();
	st->begin(Mesh::PRIMITIVE_TRIANGLES);
	PackedVector3Array col_faces;

	Vector3 half = dimensions * real_t(0.5);
	if (shape_type == SHAPE_BOX) {
		_add_box_to_st(st, Vector3(-half.x, 0.0f, -half.z), Vector3(half.x, dimensions.y, half.z), col_faces);
	} else if (shape_type == SHAPE_STAIRS) {
		int steps = CLAMP(stair_steps, 2, 64);
		float step_h = float(dimensions.y) / float(steps);
		float step_d = float(dimensions.z) / float(steps);
		for (int s = 0; s < steps; s++) {
			float z0 = -float(half.z) + float(s) * step_d;
			float z1 = z0 + step_d;
			float y1 = float(s + 1) * step_h;
			_add_box_to_st(st, Vector3(-half.x, 0.0f, real_t(z0)), Vector3(half.x, real_t(y1), real_t(z1)), col_faces);
		}
	} else if (shape_type == SHAPE_ARCH) {
		float pillar_w = MAX(0.25f, float(dimensions.x) * 0.25f);
		float lintel_h = MAX(0.25f, float(dimensions.y) * 0.28f);
		_add_box_to_st(st, Vector3(-half.x, 0.0f, -half.z), Vector3(-half.x + real_t(pillar_w), dimensions.y - real_t(lintel_h), half.z), col_faces);
		_add_box_to_st(st, Vector3(half.x - real_t(pillar_w), 0.0f, -half.z), Vector3(half.x, dimensions.y - real_t(lintel_h), half.z), col_faces);
		_add_box_to_st(st, Vector3(-half.x, dimensions.y - real_t(lintel_h), -half.z), Vector3(half.x, dimensions.y, half.z), col_faces);
	} else {
		// SHAPE_RAMP wedge.
		Vector3 bl(-half.x, 0, -half.z), br(half.x, 0, -half.z);
		Vector3 fl(-half.x, 0, half.z), fr(half.x, 0, half.z);
		Vector3 tl(-half.x, dimensions.y, half.z), tr(half.x, dimensions.y, half.z);
		auto add_tri = [&](const Vector3 &a, const Vector3 &b, const Vector3 &c) {
			Vector3 n = (c - a).cross(b - a).normalized();
			st->set_normal(n);
			st->add_vertex(a);
			st->set_normal(n);
			st->add_vertex(b);
			st->set_normal(n);
			st->add_vertex(c);
			col_faces.push_back(a);
			col_faces.push_back(b);
			col_faces.push_back(c);
		};
		add_tri(bl, br, tr);
		add_tri(bl, tr, tl);
		add_tri(fl, tl, tr);
		add_tri(fl, tr, fr);
		add_tri(bl, fl, fr);
		add_tri(bl, fr, br);
		add_tri(bl, tl, fl);
		add_tri(br, fr, tr);
	}

	Ref<ArrayMesh> mesh = st->commit();
	_ensure_grid_shader();
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(grid_shader);
	mat->set_shader_parameter(SNAME("base_color"), grid_color);

	if (!mesh_inst) {
		mesh_inst = memnew(MeshInstance3D);
		mesh_inst->set_name("_GreyboxMesh");
		add_child(mesh_inst);
	}
	mesh_inst->set_mesh(mesh);
	mesh_inst->set_material_override(mat);

	if (collision_enabled && !col_faces.is_empty()) {
		if (!body) {
			body = memnew(StaticBody3D);
			body->set_name("_GreyboxBody");
			col_shape = memnew(CollisionShape3D);
			body->add_child(col_shape);
			add_child(body);
		}
		Ref<ConcavePolygonShape3D> sh;
		sh.instantiate();
		sh->set_faces(col_faces);
		col_shape->set_shape(sh);
	}
}

void HybridGreybox3D::set_shape_type(int p_type) {
	shape_type = ShapeType(CLAMP(p_type, int(SHAPE_BOX), int(SHAPE_ARCH)));
	rebuild_geometry();
}

void HybridGreybox3D::set_dimensions(const Vector3 &p_dims) {
	dimensions = Vector3(MAX(real_t(0.25), p_dims.x), MAX(real_t(0.25), p_dims.y), MAX(real_t(0.25), p_dims.z));
	rebuild_geometry();
}

void HybridGreybox3D::set_stair_steps(int p_steps) {
	stair_steps = CLAMP(p_steps, 2, 64);
	rebuild_geometry();
}

void HybridGreybox3D::set_grid_color(const Color &p_col) {
	grid_color = p_col;
	rebuild_geometry();
}

void HybridGreybox3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !mesh_inst) {
		rebuild_geometry();
	}
}

void HybridGreybox3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_shape_type", "type"), &HybridGreybox3D::set_shape_type);
	ClassDB::bind_method(D_METHOD("get_shape_type"), &HybridGreybox3D::get_shape_type);
	ClassDB::bind_method(D_METHOD("set_dimensions", "dims"), &HybridGreybox3D::set_dimensions);
	ClassDB::bind_method(D_METHOD("get_dimensions"), &HybridGreybox3D::get_dimensions);
	ClassDB::bind_method(D_METHOD("set_stair_steps", "steps"), &HybridGreybox3D::set_stair_steps);
	ClassDB::bind_method(D_METHOD("get_stair_steps"), &HybridGreybox3D::get_stair_steps);
	ClassDB::bind_method(D_METHOD("set_grid_color", "color"), &HybridGreybox3D::set_grid_color);
	ClassDB::bind_method(D_METHOD("get_grid_color"), &HybridGreybox3D::get_grid_color);
	ClassDB::bind_method(D_METHOD("rebuild_geometry"), &HybridGreybox3D::rebuild_geometry);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape_type", PROPERTY_HINT_ENUM, "Box,Ramp,Stairs,Arch"), "set_shape_type", "get_shape_type");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "dimensions"), "set_dimensions", "get_dimensions");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "stair_steps", PROPERTY_HINT_RANGE, "2,64,1"), "set_stair_steps", "get_stair_steps");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "grid_color"), "set_grid_color", "get_grid_color");

	BIND_ENUM_CONSTANT(SHAPE_BOX);
	BIND_ENUM_CONSTANT(SHAPE_RAMP);
	BIND_ENUM_CONSTANT(SHAPE_STAIRS);
	BIND_ENUM_CONSTANT(SHAPE_ARCH);
}

// ======================== HybridStickyNote3D (P010) ========================

Dictionary HybridStickyNote3D::to_summary() const {
	Dictionary d;
	d["name"] = String(get_name());
	d["text"] = note_text;
	d["author"] = author;
	d["priority"] = int(priority);
	d["resolved"] = resolved;
	d["position"] = is_inside_tree() ? get_global_position() : get_position();
	return d;
}

Array HybridStickyNote3D::collect_notes(Node *p_root) {
	Array out;
	if (!p_root) {
		return out;
	}
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (HybridStickyNote3D *note = Object::cast_to<HybridStickyNote3D>(n)) {
			out.push_back(note->to_summary());
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return out;
}

void HybridStickyNote3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_note_text", "text"), &HybridStickyNote3D::set_note_text);
	ClassDB::bind_method(D_METHOD("get_note_text"), &HybridStickyNote3D::get_note_text);
	ClassDB::bind_method(D_METHOD("set_author", "author"), &HybridStickyNote3D::set_author);
	ClassDB::bind_method(D_METHOD("get_author"), &HybridStickyNote3D::get_author);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &HybridStickyNote3D::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &HybridStickyNote3D::get_priority);
	ClassDB::bind_method(D_METHOD("set_resolved", "resolved"), &HybridStickyNote3D::set_resolved);
	ClassDB::bind_method(D_METHOD("is_resolved"), &HybridStickyNote3D::is_resolved);
	ClassDB::bind_method(D_METHOD("to_summary"), &HybridStickyNote3D::to_summary);
	ClassDB::bind_static_method("HybridStickyNote3D", D_METHOD("collect_notes", "root"), &HybridStickyNote3D::collect_notes);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "note_text", PROPERTY_HINT_MULTILINE_TEXT), "set_note_text", "get_note_text");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "author"), "set_author", "get_author");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority", PROPERTY_HINT_ENUM, "Low,Normal,High"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "resolved"), "set_resolved", "is_resolved");

	BIND_ENUM_CONSTANT(PRIORITY_LOW);
	BIND_ENUM_CONSTANT(PRIORITY_NORMAL);
	BIND_ENUM_CONSTANT(PRIORITY_HIGH);
}
#endif // _3D_DISABLED

// ======================== HybridPrefabLibrary (P008) ========================

static void _scan_prefabs_recursive(const String &p_dir, Array &r_entries) {
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (fn == "." || fn == "..") {
			fn = da->get_next();
			continue;
		}
		String full = p_dir.path_join(fn);
		if (da->current_is_dir()) {
			if (!fn.begins_with(".")) {
				_scan_prefabs_recursive(full, r_entries);
			}
		} else {
			String ext = fn.get_extension().to_lower();
			if (ext == "tscn" || ext == "scn" || ext == "glb" || ext == "gltf") {
				Dictionary e;
				e["name"] = fn.get_basename();
				e["path"] = full;
				e["tag"] = p_dir.get_file();
				r_entries.push_back(e);
			}
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

int HybridPrefabLibrary::scan_directory(const String &p_dir) {
	entries.clear();
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_dir) : p_dir;
	_scan_prefabs_recursive(abs, entries);
	return entries.size();
}

Array HybridPrefabLibrary::search_prefabs(const String &p_query) const {
	String q = p_query.strip_edges().to_lower();
	if (q.is_empty()) {
		return entries.duplicate(true);
	}
	Array out;
	for (int i = 0; i < entries.size(); i++) {
		Dictionary e = entries[i];
		if (String(e["name"]).to_lower().contains(q) || String(e["tag"]).to_lower().contains(q)) {
			out.push_back(e);
		}
	}
	return out;
}

Node *HybridPrefabLibrary::instantiate_prefab(const String &p_scene_path) const {
	Ref<PackedScene> ps = ResourceLoader::load(p_scene_path);
	return ps.is_valid() ? ps->instantiate() : nullptr;
}

void HybridPrefabLibrary::_bind_methods() {
	ClassDB::bind_method(D_METHOD("scan_directory", "dir"), &HybridPrefabLibrary::scan_directory, DEFVAL("res://prefabs"));
	ClassDB::bind_method(D_METHOD("search_prefabs", "query"), &HybridPrefabLibrary::search_prefabs, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("instantiate_prefab", "scene_path"), &HybridPrefabLibrary::instantiate_prefab);
	ClassDB::bind_method(D_METHOD("get_prefab_count"), &HybridPrefabLibrary::get_prefab_count);
}
