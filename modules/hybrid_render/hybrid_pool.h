/**************************************************************************/
/*  hybrid_pool.h                                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/resources/packed_scene.h"

class Node;

class HybridPool : public Object {
	GDCLASS(HybridPool, Object);

private:
	struct PoolBucket {
		Ref<PackedScene> scene;
		ObjectID storage_parent_id;
		int max_size = 256;
		Vector<ObjectID> idle_ids;
		int total_created = 0;
		int active_count = 0;
		int acquire_hits = 0;
		int acquire_misses = 0;
	};

	static inline HybridPool *singleton = nullptr;
	HashMap<StringName, PoolBucket> buckets;

	Node *_instantiate_into_bucket(PoolBucket &r_bucket);
	void _set_node_active(Node *p_node, bool p_active);

protected:
	static void _bind_methods();

public:
	static HybridPool *get_singleton() { return singleton; }

	Error register_pool(const StringName &p_name, const Ref<PackedScene> &p_scene, int p_prewarm_count = 16, int p_max_size = 256, Node *p_storage_parent = nullptr);
	int prewarm(const StringName &p_name, int p_count);
	Node *acquire(const StringName &p_name, Node *p_target_parent = nullptr);
	bool release(const StringName &p_name, Node *p_node);
	bool has_pool(const StringName &p_name) const { return buckets.has(p_name); }
	void clear_pool(const StringName &p_name);
	void clear_all();

	Dictionary get_pool_stats(const StringName &p_name) const;
	Dictionary get_all_stats() const;

	HybridPool();
	~HybridPool();
};
