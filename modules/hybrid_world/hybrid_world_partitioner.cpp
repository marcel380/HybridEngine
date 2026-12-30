/**************************************************************************/
/*  hybrid_world_partitioner.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_partitioner.h"

#ifndef _3D_DISABLED

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/templates/hash_map.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/packed_scene.h"

void HybridWorldPartitioner::_assign_owner_recursive(Node *p_node, Node *p_owner) {
	if (!p_node) {
		return;
	}
	if (p_node != p_owner) {
		p_node->set_owner(p_owner);
	}
	int count = p_node->get_child_count();
	for (int i = 0; i < count; i++) {
		_assign_owner_recursive(p_node->get_child(i), p_owner);
	}
}

Dictionary HybridWorldPartitioner::partition_scene(Node3D *p_source_root, real_t p_chunk_size, const String &p_output_dir, const String &p_manifest_path, bool p_partition_y) {
	Dictionary result;
	result["ok"] = false;
	result["chunks_created"] = 0;
	result["nodes_partitioned"] = 0;

	ERR_FAIL_NULL_V_MSG(p_source_root, result, "HybridWorldPartitioner: source_root cannot be null.");
	ERR_FAIL_COND_V_MSG(p_chunk_size < real_t(8.0), result, "HybridWorldPartitioner: chunk_size must be >= 8.0.");
	ERR_FAIL_COND_V_MSG(p_output_dir.is_empty(), result, "HybridWorldPartitioner: output_dir cannot be empty.");

	Error dir_err = DirAccess::make_dir_recursive_absolute(p_output_dir);
	ERR_FAIL_COND_V_MSG(dir_err != OK, result, vformat("HybridWorldPartitioner: failed to create directory '%s'.", p_output_dir));

	HashMap<Vector3i, Vector<Node3D *>> buckets;
	int nodes_partitioned = 0;

	int child_count = p_source_root->get_child_count();
	for (int i = 0; i < child_count; i++) {
		Node3D *child = Object::cast_to<Node3D>(p_source_root->get_child(i));
		if (!child) {
			continue;
		}
		Vector3 pos = child->is_inside_tree() ? child->get_global_position() : child->get_position();
		int cx = int(Math::floor(double(pos.x) / double(p_chunk_size)));
		int cy = p_partition_y ? int(Math::floor(double(pos.y) / double(p_chunk_size))) : 0;
		int cz = int(Math::floor(double(pos.z) / double(p_chunk_size)));
		Vector3i key(cx, cy, cz);
		buckets[key].push_back(child);
		nodes_partitioned++;
	}

	Dictionary manifest;
	manifest["chunk_size"] = double(p_chunk_size);
	Array chunk_entries;
	PackedStringArray saved_files;

	for (const KeyValue<Vector3i, Vector<Node3D *>> &E : buckets) {
		const Vector3i &coord = E.key;
		const Vector<Node3D *> &items = E.value;

		Node3D *chunk_root = memnew(Node3D);
		chunk_root->set_name(vformat("Chunk_%d_%d_%d", coord.x, coord.y, coord.z));

		for (int i = 0; i < items.size(); i++) {
			Node *dup = items[i]->duplicate(Node::DUPLICATE_GROUPS | Node::DUPLICATE_SCRIPTS | Node::DUPLICATE_SIGNALS);
			if (dup) {
				chunk_root->add_child(dup);
				_assign_owner_recursive(dup, chunk_root);
			}
		}

		Ref<PackedScene> packed;
		packed.instantiate();
		Error pack_err = packed->pack(chunk_root);
		memdelete(chunk_root);

		if (pack_err != OK) {
			continue;
		}

		String file_path = p_output_dir.path_join(vformat("chunk_%d_%d_%d.tscn", coord.x, coord.y, coord.z));
		Error save_err = ResourceSaver::save(packed, file_path);
		if (save_err == OK) {
			saved_files.push_back(file_path);
			Dictionary entry;
			entry["x"] = coord.x;
			entry["y"] = coord.y;
			entry["z"] = coord.z;
			entry["path"] = file_path;
			chunk_entries.push_back(entry);
		}
	}

	manifest["chunks"] = chunk_entries;
	String manifest_file = p_manifest_path.is_empty() ? p_output_dir.path_join("world_manifest.json") : p_manifest_path;

	Ref<FileAccess> f = FileAccess::open(manifest_file, FileAccess::WRITE);
	ERR_FAIL_COND_V_MSG(f.is_null(), result, vformat("HybridWorldPartitioner: failed to write manifest '%s'.", manifest_file));
	f->store_string(JSON::stringify(manifest, "\t"));

	result["ok"] = true;
	result["chunks_created"] = saved_files.size();
	result["nodes_partitioned"] = nodes_partitioned;
	result["manifest_path"] = manifest_file;
	result["chunk_files"] = saved_files;
	return result;
}

void HybridWorldPartitioner::_bind_methods() {
	ClassDB::bind_method(D_METHOD("partition_scene", "source_root", "chunk_size", "output_dir", "manifest_path", "partition_y"), &HybridWorldPartitioner::partition_scene, DEFVAL(128.0), DEFVAL("res://world_chunks"), DEFVAL(""), DEFVAL(false));
}

#endif // _3D_DISABLED
