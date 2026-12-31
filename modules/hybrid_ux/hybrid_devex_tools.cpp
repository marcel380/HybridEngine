/**************************************************************************/
/*  hybrid_devex_tools.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_devex_tools.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/node_3d.h"
#endif

// ======================== HybridNodePresetStore (P014) ========================

Error HybridNodePresetStore::save_node_preset(Node *p_node, const String &p_preset_name, const String &p_dir) {
	ERR_FAIL_NULL_V(p_node, ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(p_preset_name.is_empty(), ERR_INVALID_PARAMETER);

	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_dir) : p_dir;
	abs_dir = abs_dir.path_join(p_node->get_class());
	DirAccess::make_dir_recursive_absolute(abs_dir);

	Dictionary props_dict;
	List<PropertyInfo> plist;
	p_node->get_property_list(&plist);
	for (const PropertyInfo &pi : plist) {
		if (!(pi.usage & PROPERTY_USAGE_STORAGE) || pi.name == "script" || pi.name == "name") {
			continue;
		}
		Variant val = p_node->get(pi.name);
		if (val.get_type() == Variant::BOOL || val.get_type() == Variant::INT || val.get_type() == Variant::FLOAT || val.get_type() == Variant::STRING) {
			props_dict[pi.name] = val;
		} else if (val.get_type() == Variant::COLOR) {
			Color c = val;
			props_dict[pi.name] = Dictionary({ { "__type", "Color" }, { "v", Array({ c.r, c.g, c.b, c.a }) } });
		} else if (val.get_type() == Variant::VECTOR2) {
			Vector2 v = val;
			props_dict[pi.name] = Dictionary({ { "__type", "Vector2" }, { "v", Array({ double(v.x), double(v.y) }) } });
		} else if (val.get_type() == Variant::VECTOR3) {
			Vector3 v = val;
			props_dict[pi.name] = Dictionary({ { "__type", "Vector3" }, { "v", Array({ double(v.x), double(v.y), double(v.z) }) } });
		}
	}

	Dictionary doc;
	doc["class"] = p_node->get_class();
	doc["preset_name"] = p_preset_name;
	doc["properties"] = props_dict;

	String out_path = abs_dir.path_join(p_preset_name.validate_filename() + ".preset.json");
	Ref<FileAccess> f = FileAccess::open(out_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	return OK;
}

bool HybridNodePresetStore::load_node_preset(Node *p_node, const String &p_preset_name, const String &p_dir) {
	ERR_FAIL_NULL_V(p_node, false);
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_dir) : p_dir;
	String path = abs_dir.path_join(p_node->get_class()).path_join(p_preset_name.validate_filename() + ".preset.json");
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return false;
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		return false;
	}
	Dictionary doc = parsed;
	Dictionary props = doc.get("properties", Dictionary());
	Array keys = props.keys();
	for (int i = 0; i < keys.size(); i++) {
		StringName k = StringName(String(keys[i]));
		Variant v = props[keys[i]];
		if (v.get_type() == Variant::DICTIONARY) {
			Dictionary td = v;
			String t = String(td.get("__type", ""));
			Array arr = td.get("v", Array());
			if (t == "Color" && arr.size() == 4) {
				v = Color(float(double(arr[0])), float(double(arr[1])), float(double(arr[2])), float(double(arr[3])));
			} else if (t == "Vector2" && arr.size() == 2) {
				v = Vector2(real_t(double(arr[0])), real_t(double(arr[1])));
			} else if (t == "Vector3" && arr.size() == 3) {
				v = Vector3(real_t(double(arr[0])), real_t(double(arr[1])), real_t(double(arr[2])));
			}
		}
		p_node->set(k, v);
	}
	return true;
}

PackedStringArray HybridNodePresetStore::list_presets(const String &p_class_name, const String &p_dir) {
	PackedStringArray out;
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_dir) : p_dir;
	Ref<DirAccess> da = DirAccess::open(abs_dir.path_join(p_class_name));
	if (da.is_null()) {
		return out;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (!da->current_is_dir() && fn.ends_with(".preset.json")) {
			out.push_back(fn.trim_suffix(".preset.json"));
		}
		fn = da->get_next();
	}
	da->list_dir_end();
	return out;
}

void HybridNodePresetStore::_bind_methods() {
	ClassDB::bind_static_method("HybridNodePresetStore", D_METHOD("save_node_preset", "node", "preset_name", "dir"), &HybridNodePresetStore::save_node_preset, DEFVAL("user://hybrid_presets"));
	ClassDB::bind_static_method("HybridNodePresetStore", D_METHOD("load_node_preset", "node", "preset_name", "dir"), &HybridNodePresetStore::load_node_preset, DEFVAL("user://hybrid_presets"));
	ClassDB::bind_static_method("HybridNodePresetStore", D_METHOD("list_presets", "class_name", "dir"), &HybridNodePresetStore::list_presets, DEFVAL("user://hybrid_presets"));
}

// ======================== HybridEditorProductivity (P011-P020) ========================

Node *HybridEditorProductivity::convert_node_to_hybrid(Node *p_src_node, const String &p_target_class) {
#ifndef _3D_DISABLED
	ERR_FAIL_NULL_V(p_src_node, nullptr);
	StringName target_cls(p_target_class);
	ERR_FAIL_COND_V(!ClassDB::class_exists(target_cls), nullptr);

	Variant inst = ClassDB::instantiate(target_cls);
	Node3D *dst = Object::cast_to<Node3D>(inst.get_validated_object());
	ERR_FAIL_NULL_V(dst, nullptr);

	dst->set_name(p_src_node->get_name());
	if (Node3D *src3 = Object::cast_to<Node3D>(p_src_node)) {
		dst->set_transform(src3->get_transform());
	}

	// Preserve mesh & material override on a child MeshInstance3D inside the converted Hybrid* node.
	if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(p_src_node)) {
		MeshInstance3D *vis = memnew(MeshInstance3D);
		vis->set_name("MeshVisual");
		vis->set_mesh(mi->get_mesh());
		vis->set_material_override(mi->get_material_override());
		dst->add_child(vis);
	}

	if (Node *parent = p_src_node->get_parent()) {
		int idx = p_src_node->get_index();
		parent->remove_child(p_src_node);
		parent->add_child(dst);
		parent->move_child(dst, idx);
		p_src_node->queue_free();
	}
	return dst;
#else
	(void)p_src_node;
	(void)p_target_class;
	return nullptr;
#endif
}

static void _scan_text_files_recursive(const String &p_dir, Vector<String> &r_files) {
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
				_scan_text_files_recursive(full, r_files);
			}
		} else {
			String ext = fn.get_extension().to_lower();
			if (ext == "tscn" || ext == "tres" || ext == "gd" || ext == "csv" || ext == "json") {
				r_files.push_back(full);
			}
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

Array HybridEditorProductivity::find_usages(const String &p_project_dir, const String &p_needle) {
	Array matches;
	if (p_needle.is_empty()) {
		return matches;
	}
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	Vector<String> files;
	_scan_text_files_recursive(abs_dir, files);

	for (int i = 0; i < files.size(); i++) {
		Ref<FileAccess> f = FileAccess::open(files[i], FileAccess::READ);
		if (f.is_null()) {
			continue;
		}
		int line_no = 0;
		while (!f->eof_reached()) {
			String line = f->get_line();
			line_no++;
			if (line.contains(p_needle)) {
				Dictionary m;
				m["file"] = files[i];
				m["line"] = line_no;
				m["snippet"] = line.strip_edges();
				matches.push_back(m);
			}
		}
	}
	return matches;
}

Dictionary HybridEditorProductivity::safe_global_rename(const String &p_project_dir, const String &p_old_ref, const String &p_new_ref, bool p_dry_run) {
	Dictionary out;
	out["ok"] = false;
	out["dry_run"] = p_dry_run;
	ERR_FAIL_COND_V(p_old_ref.is_empty() || p_new_ref.is_empty() || p_old_ref == p_new_ref, out);

	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	Vector<String> files;
	_scan_text_files_recursive(abs_dir, files);

	PackedStringArray touched_files;
	int total_replacements = 0;
	for (int i = 0; i < files.size(); i++) {
		Ref<FileAccess> rf = FileAccess::open(files[i], FileAccess::READ);
		if (rf.is_null()) {
			continue;
		}
		String content = rf->get_as_text();
		rf.unref();
		int cnt = content.count(p_old_ref);
		if (cnt > 0) {
			touched_files.push_back(files[i]);
			total_replacements += cnt;
			if (!p_dry_run) {
				String updated = content.replace(p_old_ref, p_new_ref);
				Ref<FileAccess> wf = FileAccess::open(files[i], FileAccess::WRITE);
				if (wf.is_valid()) {
					wf->store_string(updated);
					wf->flush();
				}
			}
		}
	}

	out["ok"] = true;
	out["touched_files"] = touched_files;
	out["replacement_count"] = total_replacements;
	return out;
}

PackedStringArray HybridEditorProductivity::validate_hybrid_node(Node *p_node) {
	PackedStringArray warnings;
	if (!p_node) {
		return warnings;
	}
	String cls = p_node->get_class();
	if (cls == "HybridInteriorPortal3D") {
		if (NodePath(p_node->get(SNAME("exterior_root_path"))).is_empty()) {
			warnings.push_back("Assign 'exterior_root_path' so exterior meshes hide cleanly when entering.");
		}
		if (NodePath(p_node->get(SNAME("interior_root_path"))).is_empty()) {
			warnings.push_back("Assign 'interior_root_path' to show interior dungeon geometry.");
		}
	} else if (cls == "HybridMeshletInstance3D") {
		if (p_node->get(SNAME("source_mesh")).get_type() == Variant::NIL) {
			warnings.push_back("Assign a 'source_mesh' to build meshlet LOD clusters.");
		}
	} else if (cls == "HybridWorldStreamer3D") {
		if (NodePath(p_node->get(SNAME("target_path"))).is_empty()) {
			warnings.push_back("Set 'target_path' to the player or active Camera3D for streaming.");
		}
	} else if (cls == "HybridPropSpline3D") {
		if (p_node->get(SNAME("prop_mesh")).get_type() == Variant::NIL && p_node->get(SNAME("prop_scene")).get_type() == Variant::NIL) {
			warnings.push_back("Assign either 'prop_mesh' or 'prop_scene' to populate props along spline.");
		}
	}
	return warnings;
}

Array HybridEditorProductivity::diff_resources(const Ref<Resource> &p_res_a, const Ref<Resource> &p_res_b) {
	Array diffs;
	ERR_FAIL_COND_V(p_res_a.is_null() || p_res_b.is_null(), diffs);
	List<PropertyInfo> plist;
	p_res_a->get_property_list(&plist);
	for (const PropertyInfo &pi : plist) {
		if (!(pi.usage & PROPERTY_USAGE_STORAGE) || pi.name == "resource_path" || pi.name == "resource_name") {
			continue;
		}
		Variant va = p_res_a->get(pi.name);
		Variant vb = p_res_b->get(pi.name);
		if (va != vb) {
			Dictionary d;
			d["property"] = pi.name;
			d["value_a"] = va;
			d["value_b"] = vb;
			diffs.push_back(d);
		}
	}
	return diffs;
}

bool HybridEditorProductivity::copy_resource_property(const Ref<Resource> &p_src, const Ref<Resource> &p_dst, const StringName &p_property) {
	ERR_FAIL_COND_V(p_src.is_null() || p_dst.is_null(), false);
	bool valid = false;
	Variant val = p_src->get(p_property, &valid);
	if (!valid) {
		return false;
	}
	p_dst->set(p_property, val);
	return true;
}

int HybridEditorProductivity::batch_edit_resources(const Array &p_resources, const Dictionary &p_property_values) {
	int edited = 0;
	Array keys = p_property_values.keys();
	for (int i = 0; i < p_resources.size(); i++) {
		Ref<Resource> res = p_resources[i];
		if (res.is_null()) {
			continue;
		}
		for (int k = 0; k < keys.size(); k++) {
			res->set(StringName(String(keys[k])), p_property_values[keys[k]]);
		}
		edited++;
	}
	return edited;
}

PackedStringArray HybridEditorProductivity::install_script_templates(const String &p_target_dir) {
	PackedStringArray created;
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_target_dir) : p_target_dir;
	DirAccess::make_dir_recursive_absolute(abs_dir);

	struct Tpl {
		const char *filename;
		const char *code;
	};
	static const Tpl TEMPLATES[4] = {
		{ "HybridElementalSkill.gd", "extends Node\n# Hybrid Engine Elemental Skill Template\n@export var element_type: int = 0\n@export var power: float = 25.0\n\nfunc cast(caster: Node3D, target_pos: Vector3) -> void:\n\tpass\n" },
		{ "HybridDialogueEvent.gd", "extends Node\n# Hybrid Engine Dialogue Event Handler Template\nfunc on_dialogue_event(event_id: StringName, payload: Dictionary) -> void:\n\tpass\n" },
		{ "HybridBTNode.gd", "extends RefCounted\n# Hybrid Engine BehaviorTree Custom Task Template\nfunc tick(agent: Node, blackboard: Dictionary, delta: float) -> int:\n\treturn 0\n" },
		{ "HybridVehicleController.gd", "extends Node3D\n# Hybrid Engine Vehicle Controller Template\n@export var throttle_force: float = 3200.0\n@export var steer_angle_deg: float = 28.0\n\nfunc _physics_process(_delta: float) -> void:\n\tpass\n" }
	};

	for (int i = 0; i < 4; i++) {
		String out_p = abs_dir.path_join(TEMPLATES[i].filename);
		Ref<FileAccess> f = FileAccess::open(out_p, FileAccess::WRITE);
		if (f.is_valid()) {
			f->store_string(String::utf8(TEMPLATES[i].code));
			f->flush();
			created.push_back(out_p);
		}
	}
	return created;
}

void HybridEditorProductivity::push_recent_command(const String &p_command) {
	if (p_command.is_empty()) {
		return;
	}
	int idx = recent_commands.find(p_command);
	if (idx >= 0) {
		recent_commands.remove_at(idx);
	}
	recent_commands.insert(0, p_command);
	if (recent_commands.size() > 16) {
		recent_commands.resize(16);
	}
}

PackedStringArray HybridEditorProductivity::get_recent_commands() {
	PackedStringArray out;
	for (int i = 0; i < recent_commands.size(); i++) {
		out.push_back(recent_commands[i]);
	}
	return out;
}

String HybridEditorProductivity::get_last_command() {
	return recent_commands.is_empty() ? String() : recent_commands[0];
}

void HybridEditorProductivity::pin_favorite(const String &p_path) {
	if (!p_path.is_empty() && !pinned_favorites.has(p_path)) {
		pinned_favorites.push_back(p_path);
	}
}

void HybridEditorProductivity::unpin_favorite(const String &p_path) {
	int idx = pinned_favorites.find(p_path);
	if (idx >= 0) {
		pinned_favorites.remove_at(idx);
	}
}

PackedStringArray HybridEditorProductivity::get_favorites() {
	PackedStringArray out;
	for (int i = 0; i < pinned_favorites.size(); i++) {
		out.push_back(pinned_favorites[i]);
	}
	return out;
}

void HybridEditorProductivity::_bind_methods() {
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("convert_node_to_hybrid", "src_node", "target_class"), &HybridEditorProductivity::convert_node_to_hybrid);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("find_usages", "project_dir", "needle"), &HybridEditorProductivity::find_usages);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("safe_global_rename", "project_dir", "old_ref", "new_ref", "dry_run"), &HybridEditorProductivity::safe_global_rename, DEFVAL(true));
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("validate_hybrid_node", "node"), &HybridEditorProductivity::validate_hybrid_node);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("diff_resources", "res_a", "res_b"), &HybridEditorProductivity::diff_resources);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("copy_resource_property", "src", "dst", "property"), &HybridEditorProductivity::copy_resource_property);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("batch_edit_resources", "resources", "property_values"), &HybridEditorProductivity::batch_edit_resources);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("install_script_templates", "target_dir"), &HybridEditorProductivity::install_script_templates, DEFVAL("res://script_templates/Node"));
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("push_recent_command", "command"), &HybridEditorProductivity::push_recent_command);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("get_recent_commands"), &HybridEditorProductivity::get_recent_commands);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("get_last_command"), &HybridEditorProductivity::get_last_command);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("pin_favorite", "path"), &HybridEditorProductivity::pin_favorite);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("unpin_favorite", "path"), &HybridEditorProductivity::unpin_favorite);
	ClassDB::bind_static_method("HybridEditorProductivity", D_METHOD("get_favorites"), &HybridEditorProductivity::get_favorites);
}
