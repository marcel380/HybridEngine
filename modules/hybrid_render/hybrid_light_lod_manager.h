/**************************************************************************/
/*  hybrid_light_lod_manager.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

class Light3D;

class HybridLightLODManager : public Node3D {
	GDCLASS(HybridLightLODManager, Node3D);

private:
	struct ManagedLight {
		ObjectID light_id;
		ObjectID halo_id;
		real_t base_energy = 1.0;
		bool orig_shadow = false;
		float priority = 1.0f;
	};

	bool enabled = true;
	int max_shadow_lights = 4;
	int max_active_lights = 24;
	float shadow_distance = 35.0f;
	float fade_start_distance = 55.0f;
	float cull_distance = 110.0f;
	bool auto_collect_children = true;

	HashMap<ObjectID, ManagedLight> lights;
	int last_shadow_count = 0;
	int last_active_count = 0;
	int last_halo_only_count = 0;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_max_shadow_lights(int p_max);
	int get_max_shadow_lights() const { return max_shadow_lights; }

	void set_max_active_lights(int p_max);
	int get_max_active_lights() const { return max_active_lights; }

	void set_shadow_distance(float p_dist);
	float get_shadow_distance() const { return shadow_distance; }

	void set_fade_start_distance(float p_dist);
	float get_fade_start_distance() const { return fade_start_distance; }

	void set_cull_distance(float p_dist);
	float get_cull_distance() const { return cull_distance; }

	void set_auto_collect_children(bool p_auto);
	bool is_auto_collecting_children() const { return auto_collect_children; }

	void register_light(Light3D *p_light, Node3D *p_optional_halo = nullptr, float p_priority = 1.0f);
	void unregister_light(Light3D *p_light);
	int collect_lights_from(Node *p_root);
	void clear_lights();

	void update_lights(const Vector3 &p_camera_pos);
	Dictionary get_stats() const;

	HybridLightLODManager() = default;
};

#endif // _3D_DISABLED
