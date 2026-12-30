/**************************************************************************/
/*  hybrid_tick_scheduler.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/binder_common.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"

class Node3D;

class HybridTickScheduler : public Object {
	GDCLASS(HybridTickScheduler, Object);

public:
	enum TickTier {
		TIER_FULL_60HZ = 0,
		TIER_MEDIUM_20HZ = 1,
		TIER_LOW_5HZ = 2,
		TIER_SLEEPING = 3,
	};

private:
	struct ScheduledEntity {
		ObjectID node_id;
		Callable callback;
		float priority = 1.0f;
		TickTier tier = TIER_FULL_60HZ;
		double accum_delta = 0.0;
		int64_t tick_count = 0;
	};

	static inline HybridTickScheduler *singleton = nullptr;

	bool enabled = true;
	float near_distance = 40.0f;
	float mid_distance = 120.0f;
	float far_distance = 300.0f;
	bool use_manual_reference_pos = false;
	Vector3 manual_reference_pos;
	bool tree_connected = false;
	uint64_t last_frame_us = 0;
	int last_dispatched_count = 0;

	HashMap<ObjectID, ScheduledEntity> entities;

	void _ensure_connected();
	void _on_process_frame();
	Vector3 _get_reference_position() const;
	TickTier _compute_tier(float p_distance, float p_priority) const;
	static double _tier_interval(TickTier p_tier);
	static float _tier_hz(TickTier p_tier);

protected:
	static void _bind_methods();

public:
	static HybridTickScheduler *get_singleton() { return singleton; }

	void _on_deferred_init();
	void _disconnect_signals();

	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_tier_distances(float p_near, float p_mid, float p_far);
	float get_near_distance() const { return near_distance; }
	float get_mid_distance() const { return mid_distance; }
	float get_far_distance() const { return far_distance; }

	void set_reference_position(const Vector3 &p_pos);
	void clear_manual_reference_position();

	void register_entity(Node3D *p_node, const Callable &p_callback, float p_priority = 1.0f);
	void unregister_entity(Node3D *p_node);
	void clear_entities();

	int get_entity_tier(Node3D *p_node) const;
	float get_entity_hz(Node3D *p_node) const;
	int64_t get_entity_tick_count(Node3D *p_node) const;
	int get_registered_count() const { return entities.size(); }

	int step(double p_delta);
	Dictionary get_stats() const;

	HybridTickScheduler();
	~HybridTickScheduler();
};

VARIANT_ENUM_CAST(HybridTickScheduler::TickTier);
