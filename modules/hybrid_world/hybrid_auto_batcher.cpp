/**************************************************************************/
/*  hybrid_auto_batcher.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_auto_batcher.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"
#include "core/templates/hash_map.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/3d/physics/collision_object_3d.h"
#include "scene/resources/multimesh.h"

namespace hybrid_batcher_detail {

struct BatchKey {
	uint64_t mesh_id = 0;
	uint64_t mat_id = 0;
	bool operator==(const BatchKey &p_o) const { return mesh_id == p_o.mesh_id && mat_id == p_o.mat_id; }
};

struct BatchKeyHasher {
	static _FORCE_INLINE_ uint32_t hash(const BatchKey &p_k) {
		return hash_murmur3_one_64(p_k.mat_id, hash_murmur3_one_64(p_k.mesh_id));
	}
};

} // namespace hybrid_batcher_detail

void HybridAutoBatcher::_collect_mesh_instances(Node *p_node, Vector<MeshInstance3D *> &r_meshes) {
	if (!p_node) {
		return;
	}
	if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(p_node)) {
		if (mi->is_visible_in_tree() && mi->get_mesh().is_valid() && mi->get_skeleton_path().is_empty()) {
			r_meshes.push_back(mi);
		}
	}
	int count = p_node->get_child_count();
	for (int i = 0; i < count; i++) {
		_collect_mesh_instances(p_node->get_child(i), r_meshes);
	}
}

Dictionary HybridAutoBatcher::batch_static_meshes(Node3D *p_root, int p_min_instances, bool p_preserve_collisions, bool p_remove_source_visuals) {
	Dictionary stats;
	stats["batches_created"] = 0;
	stats["meshes_consolidated"] = 0;
	stats["draw_calls_saved"] = 0;
	ERR_FAIL_NULL_V(p_root, stats);

	Vector<MeshInstance3D *> candidates;
	_collect_mesh_instances(p_root, candidates);

	HashMap<hybrid_batcher_detail::BatchKey, Vector<MeshInstance3D *>, hybrid_batcher_detail::BatchKeyHasher> groups;
	for (int i = 0; i < candidates.size(); i++) {
		MeshInstance3D *mi = candidates[i];
		Ref<Mesh> mesh = mi->get_mesh();
		Ref<Material> mat = mi->get_material_override();
		if (mat.is_null() && mesh->get_surface_count() > 0) {
			mat = mi->get_active_material(0);
		}
		hybrid_batcher_detail::BatchKey key;
		key.mesh_id = mesh->get_rid().get_id();
		key.mat_id = mat.is_valid() ? mat->get_rid().get_id() : 0;
		groups[key].push_back(mi);
	}

	int min_count = MAX(2, p_min_instances);
	int batches = 0;
	int consolidated = 0;
	Transform3D root_inv = p_root->is_inside_tree() ? p_root->get_global_transform().affine_inverse() : Transform3D();

	for (const KeyValue<hybrid_batcher_detail::BatchKey, Vector<MeshInstance3D *>> &E : groups) {
		const Vector<MeshInstance3D *> &list = E.value;
		if (list.size() < min_count) {
			continue;
		}
		Ref<Mesh> mesh = list[0]->get_mesh();
		Ref<Material> mat = list[0]->get_material_override();

		Ref<MultiMesh> mm;
		mm.instantiate();
		mm->set_transform_format(MultiMesh::TRANSFORM_3D);
		mm->set_mesh(mesh);
		mm->set_instance_count(list.size());

		for (int i = 0; i < list.size(); i++) {
			MeshInstance3D *mi = list[i];
			Transform3D local_xf = p_root->is_inside_tree() ? (root_inv * mi->get_global_transform()) : mi->get_transform();
			mm->set_instance_transform(i, local_xf);

			if (p_preserve_collisions) {
				// Reparent any StaticBody3D / CollisionObject3D children to root before hiding/removing visual mesh.
				Vector<Node3D *> colliders;
				for (int c = 0; c < mi->get_child_count(); c++) {
					if (CollisionObject3D *co = Object::cast_to<CollisionObject3D>(mi->get_child(c))) {
						colliders.push_back(co);
					}
				}
				for (int c = 0; c < colliders.size(); c++) {
					Transform3D col_xf = colliders[c]->is_inside_tree() ? (root_inv * colliders[c]->get_global_transform()) : (local_xf * colliders[c]->get_transform());
					mi->remove_child(colliders[c]);
					p_root->add_child(colliders[c]);
					colliders[c]->set_transform(col_xf);
				}
			}

			if (p_remove_source_visuals) {
				mi->queue_free();
			} else {
				mi->set_visible(false);
			}
		}

		MultiMeshInstance3D *mmi = memnew(MultiMeshInstance3D);
		mmi->set_name(vformat("_HybridAutoBatch_%d", batches));
		mmi->set_multimesh(mm);
		if (mat.is_valid()) {
			mmi->set_material_override(mat);
		}
		p_root->add_child(mmi);

		batches++;
		consolidated += list.size();
	}

	stats["batches_created"] = batches;
	stats["meshes_consolidated"] = consolidated;
	stats["draw_calls_saved"] = MAX(0, consolidated - batches);
	return stats;
}

void HybridAutoBatcher::_bind_methods() {
	ClassDB::bind_method(D_METHOD("batch_static_meshes", "root", "min_instances", "preserve_collisions", "remove_source_visuals"), &HybridAutoBatcher::batch_static_meshes, DEFVAL(3), DEFVAL(true), DEFVAL(false));
}

#endif // _3D_DISABLED
