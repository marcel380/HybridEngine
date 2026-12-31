/**************************************************************************/
/*  hybrid_vrm_importer.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_vrm_importer.h"

#ifndef _3D_DISABLED

#include "hybrid_spring_bone_3d.h"

#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"
#include "scene/resources/material.h"

namespace hybrid_vrm_detail {

static Skeleton3D *find_first_skeleton(Node *p_node) {
	if (!p_node) {
		return nullptr;
	}
	if (Skeleton3D *s = Object::cast_to<Skeleton3D>(p_node)) {
		return s;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		if (Skeleton3D *s = find_first_skeleton(p_node->get_child(i))) {
			return s;
		}
	}
	return nullptr;
}

static void collect_meshes_vrm(Node *p_node, Vector<MeshInstance3D *> &r_out) {
	if (!p_node) {
		return;
	}
	if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(p_node)) {
		r_out.push_back(mi);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		collect_meshes_vrm(p_node->get_child(i), r_out);
	}
}

} // namespace hybrid_vrm_detail

Dictionary HybridVRMImporter::parse_vrm_json(const Dictionary &p_gltf) {
	Dictionary out;
	out["ok"] = false;
	out["vrm_version"] = "unknown";

	Dictionary exts = p_gltf.get("extensions", Dictionary());
	Array gltf_nodes = p_gltf.get("nodes", Array());
	Array node_constraints;
	Array spring_colliders;
	Array first_person_annotations;
	Dictionary vrm1_expressions;

	if (exts.has("VRMC_vrm")) {
		out["vrm_version"] = "1.0";
		Dictionary vrm1 = exts["VRMC_vrm"];
		out["vrm_ext"] = vrm1;

		// Parse VRMC_vrm firstPerson mesh annotations.
		if (vrm1.has("firstPerson")) {
			Dictionary fp = vrm1["firstPerson"];
			first_person_annotations = fp.get("meshAnnotations", Array());
		}

		// Parse VRMC_vrm standard expression preset table.
		if (vrm1.has("expressions")) {
			Dictionary exprs = vrm1["expressions"];
			Dictionary presets = exprs.get("preset", Dictionary());
			Array pkeys = presets.keys();
			for (int i = 0; i < pkeys.size(); i++) {
				vrm1_expressions[String(pkeys[i])] = presets[pkeys[i]];
			}
		}

		// Parse VRMC_springBone colliders (sphere, capsule, plane) & colliderGroups.
		if (exts.has("VRMC_springBone")) {
			Dictionary sb1 = exts["VRMC_springBone"];
			out["spring_bone_ext"] = sb1;
			Array cols = sb1.get("colliders", Array());
			for (int i = 0; i < cols.size(); i++) {
				Dictionary cd = cols[i];
				Dictionary shape = cd.get("shape", Dictionary());
				Dictionary parsed_col;
				parsed_col["node"] = int(cd.get("node", -1));
				if (shape.has("sphere")) {
					parsed_col["type"] = "sphere";
					parsed_col["params"] = shape["sphere"];
				} else if (shape.has("capsule")) {
					parsed_col["type"] = "capsule";
					parsed_col["params"] = shape["capsule"];
				} else if (shape.has("plane")) {
					parsed_col["type"] = "plane";
					parsed_col["params"] = shape["plane"];
				}
				spring_colliders.push_back(parsed_col);
			}
		}
	} else if (exts.has("VRM")) {
		out["vrm_version"] = "0.x";
		out["vrm_ext"] = exts["VRM"];
	}

	// Parse VRMC_node_constraint across all glTF nodes (aim / roll / rotation).
	for (int i = 0; i < gltf_nodes.size(); i++) {
		Dictionary nd = gltf_nodes[i];
		Dictionary nexts = nd.get("extensions", Dictionary());
		if (nexts.has("VRMC_node_constraint")) {
			Dictionary nce = nexts["VRMC_node_constraint"];
			Dictionary con = nce.get("constraint", Dictionary());
			Dictionary item;
			item["target_node"] = i;
			item["target_name"] = String(nd.get("name", ""));
			if (con.has("aim")) {
				item["type"] = "aim";
				item["spec"] = con["aim"];
			} else if (con.has("roll")) {
				item["type"] = "roll";
				item["spec"] = con["roll"];
			} else if (con.has("rotation")) {
				item["type"] = "rotation";
				item["spec"] = con["rotation"];
			}
			node_constraints.push_back(item);
		}
	}

	out["nodes"] = gltf_nodes;
	out["materials"] = p_gltf.get("materials", Array());
	out["spring_colliders"] = spring_colliders;
	out["node_constraints"] = node_constraints;
	out["first_person_annotations"] = first_person_annotations;
	out["vrm1_expressions"] = vrm1_expressions;
	out["ok"] = true;
	return out;
}

Dictionary HybridVRMImporter::parse_vrm_metadata(const String &p_vrm_path) {
	Dictionary out;
	out["ok"] = false;
	out["vrm_version"] = "unknown";

	Ref<FileAccess> f = FileAccess::open(p_vrm_path, FileAccess::READ);
	ERR_FAIL_COND_V_MSG(f.is_null(), out, vformat("HybridVRMImporter: cannot open '%s'.", p_vrm_path));
	if (f->get_length() < 20) {
		return out;
	}

	uint32_t magic = f->get_32();
	uint32_t version = f->get_32();
	uint32_t total_len = f->get_32();
	(void)version;
	(void)total_len;
	ERR_FAIL_COND_V_MSG(magic != 0x46546C67u, out, "HybridVRMImporter: file is not a valid GLB/VRM container.");

	uint32_t json_len = f->get_32();
	uint32_t chunk_type = f->get_32();
	ERR_FAIL_COND_V_MSG(chunk_type != 0x4E4F534Au, out, "HybridVRMImporter: missing GLB JSON chunk.");

	PackedByteArray json_bytes = f->get_buffer(int64_t(json_len));
	String json_str = String::utf8((const char *)json_bytes.ptr(), json_bytes.size());
	Variant parsed = JSON::parse_string(json_str);
	ERR_FAIL_COND_V_MSG(parsed.get_type() != Variant::DICTIONARY, out, "HybridVRMImporter: invalid glTF/VRM JSON.");

	return parse_vrm_json(parsed);
}

Quaternion HybridVRMImporter::evaluate_node_constraint(const Dictionary &p_constraint, const Transform3D &p_source_xf, const Transform3D &p_target_xf) {
	String type = String(p_constraint.get("type", "rotation")).to_lower();
	Dictionary spec = p_constraint.get("spec", Dictionary());
	float weight = CLAMP(float(spec.get("weight", 1.0f)), 0.0f, 1.0f);
	Quaternion base_q = p_target_xf.basis.get_rotation_quaternion();
	Quaternion src_q = p_source_xf.basis.get_rotation_quaternion();

	if (type == "aim") {
		Vector3 dir = p_source_xf.origin - p_target_xf.origin;
		if (dir.length_squared() < real_t(1e-6)) {
			return base_q;
		}
		dir.normalize();
		Vector3 aim_axis = Vector3(0, 0, 1);
		String axis_str = String(spec.get("aimAxis", "PositiveZ"));
		if (axis_str == "NegativeZ") {
			aim_axis = Vector3(0, 0, -1);
		} else if (axis_str == "PositiveY") {
			aim_axis = Vector3(0, 1, 0);
		} else if (axis_str == "PositiveX") {
			aim_axis = Vector3(1, 0, 0);
		}
		Quaternion aim_q(aim_axis, dir);
		return base_q.slerp(aim_q, real_t(weight)).normalized();
	}
	if (type == "roll") {
		Vector3 euler = src_q.get_euler();
		String axis_str = String(spec.get("rollAxis", "Z"));
		Vector3 masked;
		if (axis_str == "X") {
			masked.x = euler.x;
		} else if (axis_str == "Y") {
			masked.y = euler.y;
		} else {
			masked.z = euler.z;
		}
		Quaternion roll_q = Quaternion::from_euler(masked);
		return base_q.slerp(roll_q, real_t(weight)).normalized();
	}
	// Default: "rotation" constraint.
	return base_q.slerp(src_q, real_t(weight)).normalized();
}

Dictionary HybridVRMImporter::apply_vrm_pipeline(Node *p_character_root, const Dictionary &p_vrm_metadata) {
	Dictionary report;
	report["materials_converted"] = 0;
	report["spring_chains_created"] = 0;
	report["blendshapes_mapped"] = 0;
	ERR_FAIL_NULL_V(p_character_root, report);

	// 1. Convert MToon / standard character materials to HybridToonMaterial cleanly.
	Vector<MeshInstance3D *> meshes;
	hybrid_vrm_detail::collect_meshes_vrm(p_character_root, meshes);
	int converted = 0;
	Dictionary blendshape_map;

	const bool has_toon_class = ClassDB::class_exists(SNAME("HybridToonMaterial"));
	for (int i = 0; i < meshes.size(); i++) {
		MeshInstance3D *mi = meshes[i];
		Ref<Mesh> mesh = mi->get_mesh();
		if (mesh.is_valid() && has_toon_class) {
			for (int s = 0; s < mesh->get_surface_count(); s++) {
				Ref<Material> orig = mi->get_active_material(s);
				if (orig.is_valid() && orig->get_class() != "HybridToonMaterial") {
					Variant inst = ClassDB::instantiate(SNAME("HybridToonMaterial"));
					Ref<Material> toon = inst;
					if (toon.is_valid()) {
						if (Ref<StandardMaterial3D> std_m = orig; std_m.is_valid()) {
							toon->set("albedo_color", std_m->get_albedo());
							if (std_m->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
								toon->set("albedo_texture", std_m->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
							}
						}
						mi->set_surface_override_material(s, toon);
						converted++;
					}
				}
			}
		}
		// Extract standard VRM facial blendshapes (happy, angry, sad, surprised, blink, aa/ih/ou/ee/oh).
		int bs_count = mi->get_blend_shape_count();
		for (int b = 0; b < bs_count; b++) {
			String bname = String(mesh->get_blend_shape_name(b)).to_lower();
			if (bname.contains("joy") || bname.contains("happy")) {
				blendshape_map["happy"] = mesh->get_blend_shape_name(b);
			} else if (bname.contains("angry")) {
				blendshape_map["angry"] = mesh->get_blend_shape_name(b);
			} else if (bname.contains("sorrow") || bname.contains("sad")) {
				blendshape_map["sad"] = mesh->get_blend_shape_name(b);
			} else if (bname.contains("surprised") || bname.contains("fun")) {
				blendshape_map["surprised"] = mesh->get_blend_shape_name(b);
			} else if (bname.contains("blink")) {
				blendshape_map["blink"] = mesh->get_blend_shape_name(b);
			}
		}
	}

	// 2. Spawn HybridSpringBone3D chains from VRM 0.x secondaryAnimation or VRM 1.0 VRMC_springBone.
	Skeleton3D *skel = hybrid_vrm_detail::find_first_skeleton(p_character_root);
	int chains_created = 0;
	if (skel) {
		Array gltf_nodes = p_vrm_metadata.get("nodes", Array());
		Array spring_groups;
		if (p_vrm_metadata.has("spring_bone_ext")) {
			Dictionary sb1 = p_vrm_metadata["spring_bone_ext"];
			spring_groups = sb1.get("springs", Array());
		} else if (p_vrm_metadata.has("vrm_ext")) {
			Dictionary vrm0 = p_vrm_metadata["vrm_ext"];
			Dictionary sec = vrm0.get("secondaryAnimation", Dictionary());
			spring_groups = sec.get("boneGroups", Array());
		}

		for (int g = 0; g < spring_groups.size(); g++) {
			Dictionary grp = spring_groups[g];
			PackedStringArray chain_names;
			if (grp.has("joints")) {
				Array jarr = grp["joints"];
				for (int j = 0; j < jarr.size(); j++) {
					Dictionary jd = jarr[j];
					int nidx = int(jd.get("node", -1));
					if (nidx >= 0 && nidx < gltf_nodes.size()) {
						Dictionary nd = gltf_nodes[nidx];
						String bname = String(nd.get("name", ""));
						if (!bname.is_empty()) {
							chain_names.push_back(bname);
						}
					}
				}
			} else if (grp.has("bones")) {
				Array barr = grp["bones"];
				for (int j = 0; j < barr.size(); j++) {
					int nidx = int(barr[j]);
					if (nidx >= 0 && nidx < gltf_nodes.size()) {
						Dictionary nd = gltf_nodes[nidx];
						String bname = String(nd.get("name", ""));
						if (!bname.is_empty()) {
							chain_names.push_back(bname);
						}
					}
				}
			}

			if (!chain_names.is_empty()) {
				HybridSpringBone3D *sb = memnew(HybridSpringBone3D);
				sb->set_name(vformat("VRMSpringChain_%d", chains_created));
				sb->set_bone_names(chain_names);
				sb->set_stiffness(float(grp.get("stiffiness", grp.get("stiffness", 1.2f))));
				sb->set_drag(float(grp.get("dragForce", 0.35f)));
				sb->set_gravity_power(float(grp.get("gravityPower", 0.5f)));
				skel->add_child(sb);
				chains_created++;
			}
		}
	}

	p_character_root->set_meta(SNAME("vrm_version"), p_vrm_metadata.get("vrm_version", "1.0"));
	p_character_root->set_meta(SNAME("vrm_blendshapes"), blendshape_map);
	p_character_root->set_meta(SNAME("vrm_spring_colliders"), p_vrm_metadata.get("spring_colliders", Array()));
	p_character_root->set_meta(SNAME("vrm_node_constraints"), p_vrm_metadata.get("node_constraints", Array()));
	p_character_root->set_meta(SNAME("vrm_first_person"), p_vrm_metadata.get("first_person_annotations", Array()));
	p_character_root->set_meta(SNAME("vrm1_expressions"), p_vrm_metadata.get("vrm1_expressions", Dictionary()));

	report["materials_converted"] = converted;
	report["spring_chains_created"] = chains_created;
	report["spring_colliders_parsed"] = Array(p_vrm_metadata.get("spring_colliders", Array())).size();
	report["node_constraints_parsed"] = Array(p_vrm_metadata.get("node_constraints", Array())).size();
	report["first_person_annotations"] = Array(p_vrm_metadata.get("first_person_annotations", Array())).size();
	report["vrm1_expressions_count"] = Dictionary(p_vrm_metadata.get("vrm1_expressions", Dictionary())).size();
	report["blendshapes_mapped"] = blendshape_map.size();
	report["blendshapes"] = blendshape_map;
	return report;
}

Node *HybridVRMImporter::import_vrm_scene(const String &p_vrm_path) {
	Dictionary meta = parse_vrm_metadata(p_vrm_path);
	if (!bool(meta.get("ok", false))) {
		return nullptr;
	}
	if (!ClassDB::class_exists(SNAME("GLTFDocument")) || !ClassDB::class_exists(SNAME("GLTFState"))) {
		return nullptr;
	}
	Variant doc_v = ClassDB::instantiate(SNAME("GLTFDocument"));
	Variant state_v = ClassDB::instantiate(SNAME("GLTFState"));
	Object *doc = doc_v;
	Object *state = state_v;
	if (!doc || !state) {
		return nullptr;
	}
	Error err = Error(int(doc->call(SNAME("append_from_file"), p_vrm_path, state)));
	if (err != OK) {
		return nullptr;
	}
	Node *scene = Object::cast_to<Node>(doc->call(SNAME("generate_scene"), state));
	if (scene) {
		apply_vrm_pipeline(scene, meta);
	}
	return scene;
}

void HybridVRMImporter::_bind_methods() {
	ClassDB::bind_static_method("HybridVRMImporter", D_METHOD("parse_vrm_json", "gltf_json"), &HybridVRMImporter::parse_vrm_json);
	ClassDB::bind_static_method("HybridVRMImporter", D_METHOD("parse_vrm_metadata", "vrm_path"), &HybridVRMImporter::parse_vrm_metadata);
	ClassDB::bind_static_method("HybridVRMImporter", D_METHOD("apply_vrm_pipeline", "character_root", "vrm_metadata"), &HybridVRMImporter::apply_vrm_pipeline);
	ClassDB::bind_static_method("HybridVRMImporter", D_METHOD("evaluate_node_constraint", "constraint", "source_xf", "target_xf"), &HybridVRMImporter::evaluate_node_constraint);
	ClassDB::bind_static_method("HybridVRMImporter", D_METHOD("import_vrm_scene", "vrm_path"), &HybridVRMImporter::import_vrm_scene);
}

#endif // _3D_DISABLED
