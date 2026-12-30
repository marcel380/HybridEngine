/**************************************************************************/
/*  hybrid_world_map_calendar.h                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #64: Minimap, World Map Capture, Persistent Fog-of-War, Pins & Fast Travel coordinated with Streamer & Floating Origin.
class HybridWorldMapSystem : public Node {
	GDCLASS(HybridWorldMapSystem, Node);

private:
	struct MapPin {
		StringName id;
		String label;
		StringName category;
		Vector3 world_pos;
		bool fast_travel_enabled = false;
	};

	Vector2 world_min = Vector2(-2048.0f, -2048.0f);
	Vector2 world_max = Vector2(2048.0f, 2048.0f);
	int fog_resolution = 64;
	PackedByteArray fog_grid;
	HashMap<StringName, MapPin> pins;

	void _ensure_fog();

protected:
	static void _bind_methods();

public:
	void configure_bounds(const Vector2 &p_min, const Vector2 &p_max, int p_fog_res = 64);
	int reveal_area(const Vector3 &p_world_pos, float p_radius);
	bool is_explored(const Vector3 &p_world_pos) const;
	float get_exploration_percent() const;
	PackedByteArray serialize_fog() const { return fog_grid; }
	void deserialize_fog(const PackedByteArray &p_data);

	void add_pin(const StringName &p_id, const String &p_label, const Vector3 &p_world_pos, const StringName &p_category = SNAME("POI"), bool p_fast_travel = false);
	void remove_pin(const StringName &p_id);
	Array get_pins() const;

	Ref<Image> generate_map_image_from_terrain(Node *p_terrain, int p_image_size = 128) const;
	bool request_fast_travel(const Vector3 &p_target_world_pos, Node *p_player_node, Node *p_world_streamer = nullptr, Node *p_floating_origin = nullptr);

	HybridWorldMapSystem();
};

// #65: Game Calendar, Seasons, Day Phases & Scheduled Events synchronized with HybridSkyWeather3D.
class HybridCalendarSystem : public Node {
	GDCLASS(HybridCalendarSystem, Node);

public:
	enum Season {
		SEASON_SPRING = 0,
		SEASON_SUMMER = 1,
		SEASON_AUTUMN = 2,
		SEASON_WINTER = 3,
	};

	enum DayPhase {
		PHASE_MORNING = 0,
		PHASE_AFTERNOON = 1,
		PHASE_EVENING = 2,
		PHASE_NIGHT = 3,
		PHASE_LATE_NIGHT = 4,
	};

private:
	struct CalendarEvent {
		StringName id;
		int day_of_year = 1;
		int phase = -1; // -1 = all day
		String title;
		Dictionary payload;
	};

	int year = 1;
	int day_of_year = 1; // 1..120 (30 days per season)
	int days_per_season = 30;
	float current_hour = 8.0f;
	LocalVector<CalendarEvent> events;

	DayPhase _compute_phase(float p_hour) const;

protected:
	static void _bind_methods();

public:
	int get_year() const { return year; }
	int get_day_of_year() const { return day_of_year; }
	int get_day_of_week() const { return (day_of_year - 1) % 7; } // 0=Mon..6=Sun
	int get_season() const { return ((day_of_year - 1) / MAX(1, days_per_season)) % 4; }
	int get_day_phase() const { return int(_compute_phase(current_hour)); }
	float get_current_hour() const { return current_hour; }

	void advance_hours(float p_hours, Node *p_sky_weather = nullptr);
	void advance_to_next_phase(Node *p_sky_weather = nullptr);
	void schedule_event(const StringName &p_id, int p_day_of_year, const String &p_title, int p_phase = -1, const Dictionary &p_payload = Dictionary());
	Array get_events_for_today() const;
	Dictionary get_date_summary() const;

	HybridCalendarSystem() = default;
};

VARIANT_ENUM_CAST(HybridCalendarSystem::Season);
VARIANT_ENUM_CAST(HybridCalendarSystem::DayPhase);
