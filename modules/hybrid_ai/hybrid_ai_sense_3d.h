/**************************************************************************/
/*  hybrid_ai_sense_3d.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

// #50: Vision cone with real physics raycast occlusion, auditory radius, suspicion 0..1 & memory.
class HybridAISense3D : public Node3D {
	GDCLASS(HybridAISense3D, Node3D);

public:
	enum AlertState {
		ALERT_UNAWARE = 0,
		ALERT_SUSPICIOUS = 1,
		ALERT_DETECTED = 2,
	};

private:
	float fov_deg = 110.0f;
	float view_distance = 24.0f;
	float hearing_radius = 18.0f;
	uint32_t occlusion_mask = 1;
	float suspicion_rise_rate = 0.85f;
	float suspicion_decay_rate = 0.25f;
	float eye_height = 1.6f;

	float suspicion = 0.0f;
	AlertState alert_state = ALERT_UNAWARE;
	Vector3 last_known_position;
	bool has_last_known = false;
	bool target_currently_visible = false;

	// T059: Light/Fog/Rain environmental modulation & temporary footprint/scent track memory.
	float ambient_light_factor = 1.0f;
	float fog_factor = 0.0f;
	float rain_noise_factor = 0.0f;
	struct TrackPoint {
		Vector3 pos;
		StringName tag;
		float age = 0.0f;
		float lifetime = 20.0f;
	};
	Vector<TrackPoint> tracks;

	void _update_alert_state();

protected:
	static void _bind_methods();

public:
	void set_fov_deg(float p_deg) { fov_deg = CLAMP(p_deg, 10.0f, 360.0f); }
	float get_fov_deg() const { return fov_deg; }

	void set_view_distance(float p_dist) { view_distance = MAX(1.0f, p_dist); }
	float get_view_distance() const { return view_distance; }

	void set_hearing_radius(float p_rad) { hearing_radius = MAX(1.0f, p_rad); }
	float get_hearing_radius() const { return hearing_radius; }

	void set_occlusion_mask(uint32_t p_mask) { occlusion_mask = p_mask; }
	uint32_t get_occlusion_mask() const { return occlusion_mask; }

	bool can_see_point(const Vector3 &p_world_point, const Array &p_exclude_rids = Array()) const;
	bool step_vision(float p_delta, const Vector3 &p_target_world_pos, const Array &p_exclude_rids = Array());
	bool notify_sound_event(const Vector3 &p_sound_world_pos, float p_loudness = 1.0f);

	float get_suspicion() const { return suspicion; }
	void set_suspicion(float p_val);
	int get_alert_state() const { return int(alert_state); }
	Vector3 get_last_known_position() const { return last_known_position; }
	bool has_memory() const { return has_last_known; }
	bool is_target_visible() const { return target_currently_visible; }
	void reset_memory();

	// T059: Environmental sensors (light/fog/rain) & track following.
	void set_environment_modifiers(float p_ambient_light_01, float p_fog_01, float p_rain_01);
	void sync_weather_environment(Node *p_sky_weather);
	float get_effective_view_distance() const;
	float get_effective_hearing_radius() const;
	void record_track_point(const Vector3 &p_world_pos, const StringName &p_tag = SNAME("Footprint"), float p_lifetime_sec = 20.0f);
	void step_tracks(float p_delta);
	Dictionary find_freshest_track(float p_search_radius = 12.0f) const;

	HybridAISense3D() = default;
};

VARIANT_ENUM_CAST(HybridAISense3D::AlertState);

#endif // _3D_DISABLED
