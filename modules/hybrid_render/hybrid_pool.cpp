/**************************************************************************/
/*  hybrid_pool.cpp                                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_pool.h"

#include "core/object/class_db.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

HybridPool::HybridPool() {
	if (!singleton) {
		singleton = this;
	}
}

HybridPool::~HybridPool() {
	clear_all();
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridPool::_set_node_active(Node *p_node, bool p_active) {
	if (!p_node) {
		return;
	}
	p_node->set_process_mode(p_active ? Node::PROCESS_MODE_INHERIT : Node::PROCESS_MODE_DISABLED);
#ifndef _3D_DISABLED
	if (Node3D *n3d = Object::cast_to<Node3D>(p_node)) {
		n3d->set_visible(p_active);
	}
#endif
	if (p_active && p_node->has_method(SNAME("_on_pool_acquire"))) {
		p_node->call(SNAME("_on_pool_acquire"));
	} else if (!p_active && p_node->has_method(SNAME("_on_pool_release"))) {
		p_node->call(SNAME("_on_pool_release"));
	}
}

Node *HybridPool::_instantiate_into_bucket(PoolBucket &r_bucket) {
	if (r_bucket.scene.is_null()) {
		return nullptr;
	}
	Node *n = r_bucket.scene->instantiate();
	if (!n) {
		return nullptr;
	}
	r_bucket.total_created++;
	return n;
}

Error HybridPool::register_pool(const StringName &p_name, const Ref<PackedScene> &p_scene, int p_prewarm_count, int p_max_size, Node *p_storage_parent) {
	ERR_FAIL_COND_V_MSG(p_name == StringName(), ERR_INVALID_PARAMETER, "HybridPool: pool name cannot be empty.");
	ERR_FAIL_COND_V_MSG(p_scene.is_null(), ERR_INVALID_PARAMETER, "HybridPool: PackedScene cannot be null.");

	if (buckets.has(p_name)) {
		clear_pool(p_name);
	}

	PoolBucket b;
	b.scene = p_scene;
	b.max_size = MAX(1, p_max_size);
	b.storage_parent_id = p_storage_parent ? p_storage_parent->get_instance_id() : ObjectID();
	buckets[p_name] = b;

	if (p_prewarm_count > 0) {
		prewarm(p_name, MIN(p_prewarm_count, b.max_size));
	}
	return OK;
}

int HybridPool::prewarm(const StringName &p_name, int p_count) {
	ERR_FAIL_COND_V(!buckets.has(p_name), 0);
	PoolBucket &b = buckets[p_name];
	Node *storage = b.storage_parent_id.is_valid() ? Object::cast_to<Node>(ObjectDB::get_instance(b.storage_parent_id)) : nullptr;

	int created = 0;
	for (int i = 0; i < p_count && b.idle_ids.size() < b.max_size; i++) {
		Node *n = _instantiate_into_bucket(b);
		if (!n) {
			break;
		}
		if (storage) {
			storage->add_child(n);
		}
		_set_node_active(n, false);
		b.idle_ids.push_back(n->get_instance_id());
		created++;
	}
	return created;
}

Node *HybridPool::acquire(const StringName &p_name, Node *p_target_parent) {
	ERR_FAIL_COND_V_MSG(!buckets.has(p_name), nullptr, vformat("HybridPool: unknown pool '%s'.", String(p_name)));
	PoolBucket &b = buckets[p_name];

	Node *node = nullptr;
	while (!b.idle_ids.is_empty()) {
		ObjectID id = b.idle_ids[b.idle_ids.size() - 1];
		b.idle_ids.resize(b.idle_ids.size() - 1);
		node = Object::cast_to<Node>(ObjectDB::get_instance(id));
		if (node) {
			b.acquire_hits++;
			break;
		}
	}

	if (!node) {
		b.acquire_misses++;
		node = _instantiate_into_bucket(b);
		if (!node) {
			return nullptr;
		}
	}

	if (p_target_parent && node->get_parent() != p_target_parent) {
		if (Node *old_p = node->get_parent()) {
			old_p->remove_child(node);
		}
		p_target_parent->add_child(node);
	}

	b.active_count++;
	_set_node_active(node, true);
	return node;
}

bool HybridPool::release(const StringName &p_name, Node *p_node) {
	ERR_FAIL_NULL_V(p_node, false);
	ERR_FAIL_COND_V(!buckets.has(p_name), false);
	PoolBucket &b = buckets[p_name];

	b.active_count = MAX(0, b.active_count - 1);
	_set_node_active(p_node, false);

	if (b.idle_ids.size() >= b.max_size) {
		if (p_node->is_inside_tree()) {
			p_node->queue_free();
		} else {
			memdelete(p_node);
		}
		return false;
	}

	Node *storage = b.storage_parent_id.is_valid() ? Object::cast_to<Node>(ObjectDB::get_instance(b.storage_parent_id)) : nullptr;
	if (storage && p_node->get_parent() != storage) {
		if (Node *old_p = p_node->get_parent()) {
			old_p->remove_child(p_node);
		}
		storage->add_child(p_node);
	}

	b.idle_ids.push_back(p_node->get_instance_id());
	return true;
}

void HybridPool::clear_pool(const StringName &p_name) {
	if (!buckets.has(p_name)) {
		return;
	}
	PoolBucket &b = buckets[p_name];
	for (int i = 0; i < b.idle_ids.size(); i++) {
		Node *n = Object::cast_to<Node>(ObjectDB::get_instance(b.idle_ids[i]));
		if (n) {
			if (n->is_inside_tree()) {
				n->queue_free();
			} else {
				memdelete(n);
			}
		}
	}
	buckets.erase(p_name);
}

void HybridPool::clear_all() {
	Vector<StringName> keys;
	for (const KeyValue<StringName, PoolBucket> &E : buckets) {
		keys.push_back(E.key);
	}
	for (int i = 0; i < keys.size(); i++) {
		clear_pool(keys[i]);
	}
}

Dictionary HybridPool::get_pool_stats(const StringName &p_name) const {
	Dictionary d;
	if (!buckets.has(p_name)) {
		return d;
	}
	const PoolBucket &b = buckets[p_name];
	d["idle_count"] = b.idle_ids.size();
	d["active_count"] = b.active_count;
	d["total_created"] = b.total_created;
	d["acquire_hits"] = b.acquire_hits;
	d["acquire_misses"] = b.acquire_misses;
	d["max_size"] = b.max_size;
	return d;
}

Dictionary HybridPool::get_all_stats() const {
	Dictionary all;
	for (const KeyValue<StringName, PoolBucket> &E : buckets) {
		all[String(E.key)] = get_pool_stats(E.key);
	}
	return all;
}

void HybridPool::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_pool", "name", "scene", "prewarm_count", "max_size", "storage_parent"), &HybridPool::register_pool, DEFVAL(16), DEFVAL(256), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("prewarm", "name", "count"), &HybridPool::prewarm);
	ClassDB::bind_method(D_METHOD("acquire", "name", "target_parent"), &HybridPool::acquire, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("release", "name", "node"), &HybridPool::release);
	ClassDB::bind_method(D_METHOD("has_pool", "name"), &HybridPool::has_pool);
	ClassDB::bind_method(D_METHOD("clear_pool", "name"), &HybridPool::clear_pool);
	ClassDB::bind_method(D_METHOD("clear_all"), &HybridPool::clear_all);
	ClassDB::bind_method(D_METHOD("get_pool_stats", "name"), &HybridPool::get_pool_stats);
	ClassDB::bind_method(D_METHOD("get_all_stats"), &HybridPool::get_all_stats);
}
