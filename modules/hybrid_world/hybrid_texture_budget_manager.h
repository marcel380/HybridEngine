/**************************************************************************/
/*  hybrid_texture_budget_manager.h                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"

class GeometryInstance3D;
class Node3D;

class HybridTextureBudgetManager : public Object {
	GDCLASS(HybridTextureBudgetManager, Object);

private:
	struct TrackedEntry {
		ObjectID node_id;
		float priority = 1.0f;
		float orig_lod_bias = 1.0f;
		float last_distance = 0.0f;
		String deferred_texture_path;
		bool deferred_loaded = false;
	};

	static inline HybridTextureBudgetManager *singleton = nullptr;

	int budget_mb = 6144; // Default 6.0 GB ceiling (< 6.5 GB safe margin for 8 GB RX 580).
	float soft_pressure_ratio = 0.72f;
	float hard_pressure_ratio = 0.90f;
	float far_distance_m = 160.0f;
	float current_recommended_mipmap_bias = 0.0f;
	bool auto_manage = true;
	double update_accum = 0.0;
	bool tree_connected = false;

	HashMap<ObjectID, TrackedEntry> tracked_entries;

	void _ensure_connected();
	void _on_process_frame();

protected:
	static void _bind_methods();

public:
	static HybridTextureBudgetManager *get_singleton() { return singleton; }

	void _on_deferred_init();
	void _disconnect_signals();

	void set_budget_mb(int p_mb);
	int get_budget_mb() const { return budget_mb; }

	void set_auto_manage(bool p_enable);
	bool is_auto_manage_enabled() const { return auto_manage; }

	void set_far_distance(float p_dist);
	float get_far_distance() const { return far_distance_m; }

	void register_tracked_node(Node3D *p_node, float p_priority = 1.0f, const String &p_deferred_texture_path = "");
	void unregister_tracked_node(Node3D *p_node);
	void clear_tracked_nodes();

	double get_current_vram_mb() const;
	double get_current_texture_mem_mb() const;
	float get_vram_pressure() const;
	float get_recommended_lod_bias() const { return current_recommended_mipmap_bias; }

	void update_budget(const Vector3 &p_camera_pos);
	Dictionary get_stats() const;

	HybridTextureBudgetManager();
	~HybridTextureBudgetManager();
};
