/**************************************************************************/
/*  hybrid_world_map_calendar.cpp                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_map_calendar.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

// ======================== HybridWorldMapSystem (#64) ========================

HybridWorldMapSystem::HybridWorldMapSystem() {
	_ensure_fog();
}

void HybridWorldMapSystem::_ensure_fog() {
	int need = fog_resolution * fog_resolution;
	if (fog_grid.size() != need) {
		fog_grid.resize(need);
		fog_grid.fill(0);
	}
}

void HybridWorldMapSystem::configure_bounds(const Vector2 &p_min, const Vector2 &p_max, int p_fog_res) {
	world_min = p_min;
	world_max = Vector2(MAX(p_min.x + 16.0f, p_max.x), MAX(p_min.y + 16.0f, p_max.y));
	fog_resolution = CLAMP(p_fog_res, 16, 512);
	fog_grid.clear();
	_ensure_fog();
}

int HybridWorldMapSystem::reveal_area(const Vector3 &p_world_pos, float p_radius) {
	_ensure_fog();
	float span_x = MAX(1.0f, world_max.x - world_min.x);
	float span_z = MAX(1.0f, world_max.y - world_min.y);
	float cx = (float(p_world_pos.x) - world_min.x) / span_x * float(fog_resolution);
	float cz = (float(p_world_pos.z) - world_min.y) / span_z * float(fog_resolution);
	float rx = MAX(1.0f, p_radius / span_x * float(fog_resolution));
	float rz = MAX(1.0f, p_radius / span_z * float(fog_resolution));

	int min_x = CLAMP(int(Math::floor(cx - rx)), 0, fog_resolution - 1);
	int max_x = CLAMP(int(Math::ceil(cx + rx)), 0, fog_resolution - 1);
	int min_z = CLAMP(int(Math::floor(cz - rz)), 0, fog_resolution - 1);
	int max_z = CLAMP(int(Math::ceil(cz + rz)), 0, fog_resolution - 1);

	int newly_revealed = 0;
	for (int z = min_z; z <= max_z; z++) {
		for (int x = min_x; x <= max_x; x++) {
			float dx = (float(x) + 0.5f - cx) / rx;
			float dz = (float(z) + 0.5f - cz) / rz;
			if (dx * dx + dz * dz <= 1.0f) {
				int idx = z * fog_resolution + x;
				if (fog_grid[idx] == 0) {
					fog_grid.set(idx, 1);
					newly_revealed++;
				}
			}
		}
	}
	return newly_revealed;
}

bool HybridWorldMapSystem::is_explored(const Vector3 &p_world_pos) const {
	if (fog_grid.is_empty()) {
		return false;
	}
	float u = CLAMP((float(p_world_pos.x) - world_min.x) / MAX(1.0f, world_max.x - world_min.x), 0.0f, 0.9999f);
	float v = CLAMP((float(p_world_pos.z) - world_min.y) / MAX(1.0f, world_max.y - world_min.y), 0.0f, 0.9999f);
	int ix = int(u * float(fog_resolution));
	int iz = int(v * float(fog_resolution));
	return fog_grid[iz * fog_resolution + ix] != 0;
}

float HybridWorldMapSystem::get_exploration_percent() const {
	if (fog_grid.is_empty()) {
		return 0.0f;
	}
	int count = 0;
	for (int i = 0; i < fog_grid.size(); i++) {
		if (fog_grid[i] != 0) {
			count++;
		}
	}
	return float(count) / float(fog_grid.size()) * 100.0f;
}

void HybridWorldMapSystem::deserialize_fog(const PackedByteArray &p_data) {
	if (p_data.size() == fog_resolution * fog_resolution) {
		fog_grid = p_data;
	}
}

void HybridWorldMapSystem::add_pin(const StringName &p_id, const String &p_label, const Vector3 &p_world_pos, const StringName &p_category, bool p_fast_travel) {
	ERR_FAIL_COND(p_id == StringName());
	MapPin pin;
	pin.id = p_id;
	pin.label = p_label;
	pin.world_pos = p_world_pos;
	pin.category = p_category;
	pin.fast_travel_enabled = p_fast_travel;
	pins[p_id] = pin;
}

void HybridWorldMapSystem::remove_pin(const StringName &p_id) {
	pins.erase(p_id);
}

Array HybridWorldMapSystem::get_pins() const {
	Array out;
	for (const KeyValue<StringName, MapPin> &E : pins) {
		Dictionary d;
		d["id"] = E.value.id;
		d["label"] = E.value.label;
		d["category"] = E.value.category;
		d["world_pos"] = E.value.world_pos;
		d["fast_travel_enabled"] = E.value.fast_travel_enabled;
		out.push_back(d);
	}
	return out;
}

Ref<Image> HybridWorldMapSystem::generate_map_image_from_terrain(Node *p_terrain, int p_image_size) const {
	int sz = CLAMP(p_image_size, 16, 512);
	Ref<Image> img = Image::create_empty(sz, sz, false, Image::FORMAT_RGB8);
	bool has_h = p_terrain && p_terrain->has_method(SNAME("get_height_at"));
	for (int y = 0; y < sz; y++) {
		float wz = Math::lerp(world_min.y, world_max.y, float(y) / float(sz - 1));
		for (int x = 0; x < sz; x++) {
			float wx = Math::lerp(world_min.x, world_max.x, float(x) / float(sz - 1));
			float h = has_h ? float(p_terrain->call(SNAME("get_height_at"), Vector3(wx, 0.0f, wz))) : 0.0f;
			float n = CLAMP((h + 10.0f) / 60.0f, 0.0f, 1.0f);
			Color col = (h < 0.0f) ? Color(0.14f, 0.34f, 0.56f) : Color(0.18f + n * 0.45f, 0.36f + n * 0.35f, 0.18f + n * 0.25f);
			img->set_pixel(x, y, col);
		}
	}
	return img;
}

bool HybridWorldMapSystem::request_fast_travel(const Vector3 &p_target_world_pos, Node *p_player_node, Node *p_world_streamer, Node *p_floating_origin) {
#ifndef _3D_DISABLED
	Node3D *player = Object::cast_to<Node3D>(p_player_node);
	ERR_FAIL_NULL_V(player, false);
	player->set_global_position(p_target_world_pos);
	reveal_area(p_target_world_pos, 128.0f);
	if (p_floating_origin && p_floating_origin->has_method(SNAME("check_and_recenter"))) {
		p_floating_origin->call(SNAME("check_and_recenter"));
	}
	if (p_world_streamer && p_world_streamer->has_method(SNAME("update_streaming"))) {
		p_world_streamer->call(SNAME("update_streaming"), 0.016f);
	}
	emit_signal(SNAME("fast_travel_completed"), p_target_world_pos);
	return true;
#else
	(void)p_target_world_pos;
	(void)p_player_node;
	(void)p_world_streamer;
	(void)p_floating_origin;
	return false;
#endif
}

void HybridWorldMapSystem::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_bounds", "world_min", "world_max", "fog_resolution"), &HybridWorldMapSystem::configure_bounds, DEFVAL(64));
	ClassDB::bind_method(D_METHOD("reveal_area", "world_pos", "radius"), &HybridWorldMapSystem::reveal_area);
	ClassDB::bind_method(D_METHOD("is_explored", "world_pos"), &HybridWorldMapSystem::is_explored);
	ClassDB::bind_method(D_METHOD("get_exploration_percent"), &HybridWorldMapSystem::get_exploration_percent);
	ClassDB::bind_method(D_METHOD("serialize_fog"), &HybridWorldMapSystem::serialize_fog);
	ClassDB::bind_method(D_METHOD("deserialize_fog", "data"), &HybridWorldMapSystem::deserialize_fog);
	ClassDB::bind_method(D_METHOD("add_pin", "id", "label", "world_pos", "category", "fast_travel"), &HybridWorldMapSystem::add_pin, DEFVAL(SNAME("POI")), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("remove_pin", "id"), &HybridWorldMapSystem::remove_pin);
	ClassDB::bind_method(D_METHOD("get_pins"), &HybridWorldMapSystem::get_pins);
	ClassDB::bind_method(D_METHOD("generate_map_image_from_terrain", "terrain", "image_size"), &HybridWorldMapSystem::generate_map_image_from_terrain, DEFVAL(128));
	ClassDB::bind_method(D_METHOD("request_fast_travel", "target_world_pos", "player_node", "world_streamer", "floating_origin"), &HybridWorldMapSystem::request_fast_travel, DEFVAL(Variant()), DEFVAL(Variant()));

	ADD_SIGNAL(MethodInfo("fast_travel_completed", PropertyInfo(Variant::VECTOR3, "world_pos")));
}

// ======================== HybridCalendarSystem (#65) ========================

HybridCalendarSystem::DayPhase HybridCalendarSystem::_compute_phase(float p_hour) const {
	float h = Math::fposmod(p_hour, 24.0f);
	if (h >= 6.0f && h < 12.0f) { return PHASE_MORNING; }
	if (h >= 12.0f && h < 17.0f) { return PHASE_AFTERNOON; }
	if (h >= 17.0f && h < 20.0f) { return PHASE_EVENING; }
	if (h >= 20.0f || h < 1.0f) { return PHASE_NIGHT; }
	return PHASE_LATE_NIGHT;
}

void HybridCalendarSystem::advance_hours(float p_hours, Node *p_sky_weather) {
	if (p_hours <= 0.0f) {
		return;
	}
	DayPhase old_phase = _compute_phase(current_hour);
	int old_day = day_of_year;

	current_hour += p_hours;
	while (current_hour >= 24.0f) {
		current_hour -= 24.0f;
		day_of_year++;
		if (day_of_year > days_per_season * 4) {
			day_of_year = 1;
			year++;
		}
	}

	if (p_sky_weather) {
		p_sky_weather->set(SNAME("time_of_day"), current_hour);
	}

	DayPhase new_phase = _compute_phase(current_hour);
	if (new_phase != old_phase) {
		emit_signal(SNAME("phase_changed"), int(old_phase), int(new_phase));
	}
	if (day_of_year != old_day) {
		emit_signal(SNAME("day_changed"), year, day_of_year, get_season());
	}
}

void HybridCalendarSystem::advance_to_next_phase(Node *p_sky_weather) {
	static const float phase_starts[5] = { 6.0f, 12.0f, 17.0f, 20.0f, 1.0f };
	int cur = int(_compute_phase(current_hour));
	int next = (cur + 1) % 5;
	float target_h = phase_starts[next];
	float delta = target_h - current_hour;
	if (delta <= 0.0f) {
		delta += 24.0f;
	}
	advance_hours(delta, p_sky_weather);
}

void HybridCalendarSystem::schedule_event(const StringName &p_id, int p_day_of_year, const String &p_title, int p_phase, const Dictionary &p_payload) {
	CalendarEvent ev;
	ev.id = p_id;
	ev.day_of_year = MAX(1, p_day_of_year);
	ev.title = p_title;
	ev.phase = p_phase;
	ev.payload = p_payload.duplicate(true);
	events.push_back(ev);
}

Array HybridCalendarSystem::get_events_for_today() const {
	Array out;
	int cur_phase = int(_compute_phase(current_hour));
	for (uint32_t i = 0; i < events.size(); i++) {
		if (events[i].day_of_year == day_of_year && (events[i].phase < 0 || events[i].phase == cur_phase)) {
			Dictionary d;
			d["id"] = events[i].id;
			d["title"] = events[i].title;
			d["phase"] = events[i].phase;
			d["payload"] = events[i].payload;
			out.push_back(d);
		}
	}
	return out;
}

Dictionary HybridCalendarSystem::get_date_summary() const {
	Dictionary d;
	d["year"] = year;
	d["day_of_year"] = day_of_year;
	d["day_of_week"] = get_day_of_week();
	d["season"] = get_season();
	d["phase"] = get_day_phase();
	d["hour"] = current_hour;
	return d;
}

void HybridCalendarSystem::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_year"), &HybridCalendarSystem::get_year);
	ClassDB::bind_method(D_METHOD("get_day_of_year"), &HybridCalendarSystem::get_day_of_year);
	ClassDB::bind_method(D_METHOD("get_day_of_week"), &HybridCalendarSystem::get_day_of_week);
	ClassDB::bind_method(D_METHOD("get_season"), &HybridCalendarSystem::get_season);
	ClassDB::bind_method(D_METHOD("get_day_phase"), &HybridCalendarSystem::get_day_phase);
	ClassDB::bind_method(D_METHOD("get_current_hour"), &HybridCalendarSystem::get_current_hour);
	ClassDB::bind_method(D_METHOD("advance_hours", "hours", "sky_weather"), &HybridCalendarSystem::advance_hours, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("advance_to_next_phase", "sky_weather"), &HybridCalendarSystem::advance_to_next_phase, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("schedule_event", "id", "day_of_year", "title", "phase", "payload"), &HybridCalendarSystem::schedule_event, DEFVAL(-1), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_events_for_today"), &HybridCalendarSystem::get_events_for_today);
	ClassDB::bind_method(D_METHOD("get_date_summary"), &HybridCalendarSystem::get_date_summary);

	BIND_ENUM_CONSTANT(SEASON_SPRING);
	BIND_ENUM_CONSTANT(SEASON_SUMMER);
	BIND_ENUM_CONSTANT(SEASON_AUTUMN);
	BIND_ENUM_CONSTANT(SEASON_WINTER);

	BIND_ENUM_CONSTANT(PHASE_MORNING);
	BIND_ENUM_CONSTANT(PHASE_AFTERNOON);
	BIND_ENUM_CONSTANT(PHASE_EVENING);
	BIND_ENUM_CONSTANT(PHASE_NIGHT);
	BIND_ENUM_CONSTANT(PHASE_LATE_NIGHT);

	ADD_SIGNAL(MethodInfo("phase_changed", PropertyInfo(Variant::INT, "old_phase"), PropertyInfo(Variant::INT, "new_phase")));
	ADD_SIGNAL(MethodInfo("day_changed", PropertyInfo(Variant::INT, "year"), PropertyInfo(Variant::INT, "day"), PropertyInfo(Variant::INT, "season")));
}
