/**************************************************************************/
/*  hybrid_world_tools.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_tools.h"

#include "hybrid_playtest_tools.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/main/scene_tree.h"

#ifndef _3D_DISABLED
#include "scene/3d/camera_3d.h"

// ======================== HybridScatterTool (#93) ========================

float HybridScatterTool::_randf() {
	rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
	return float((rng_state >> 33) & 0x7FFFFFFFu) / float(0x7FFFFFFFu);
}

void HybridScatterTool::set_scale_range(float p_min, float p_max) {
	min_scale = MAX(0.05f, p_min);
	max_scale = MAX(min_scale, p_max);
}

TypedArray<Transform3D> HybridScatterTool::paint_stroke(const Vector3 &p_center, float p_radius, int p_count, Node *p_terrain, Node *p_water, const PackedVector3Array &p_road_points) {
	TypedArray<Transform3D> placed;
	int count = CLAMP(p_count, 1, 2000);
	float rad = MAX(0.5f, p_radius);
	float road_r_sq = road_exclusion_radius * road_exclusion_radius;

	bool has_th = p_terrain && p_terrain->has_method(SNAME("get_height_at"));
	bool has_tn = p_terrain && p_terrain->has_method(SNAME("get_normal_at"));
	bool has_wh = p_water && p_water->has_method(SNAME("get_water_height_at"));

	for (int i = 0; i < count; i++) {
		float ang = _randf() * Math::TAU;
		float dist = Math::sqrt(_randf()) * rad;
		Vector3 pos(p_center.x + Math::cos(ang) * dist, p_center.y, p_center.z + Math::sin(ang) * dist);

		// Exclude road spline corridors.
		bool near_road = false;
		for (int r = 0; r < p_road_points.size(); r++) {
			Vector3 d = pos - p_road_points[r];
			d.y = 0.0f;
			if (float(d.length_squared()) < road_r_sq) {
				near_road = true;
				break;
			}
		}
		if (near_road) {
			continue;
		}

		if (has_th) {
			pos.y = float(p_terrain->call(SNAME("get_height_at"), pos));
		}
		// Exclude submerged water areas automatically.
		if (has_wh) {
			float wy = float(p_water->call(SNAME("get_water_height_at"), pos));
			if (float(pos.y) < wy + water_clearance) {
				continue;
			}
		}

		Vector3 up(0, 1, 0);
		if (align_to_normal && has_tn) {
			Vector3 n = Vector3(p_terrain->call(SNAME("get_normal_at"), pos));
			if (n.length_squared() > real_t(0.1)) {
				up = n.normalized();
			}
		}
		Basis rot = Basis(Quaternion(Vector3(0, 1, 0), up)) * Basis(Vector3(0, 1, 0), _randf() * Math::TAU);
		float sc = Math::lerp(min_scale, max_scale, _randf());
		rot.scale(Vector3(sc, sc, sc));
		placed.push_back(Transform3D(rot, pos));
	}
	return placed;
}

void HybridScatterTool::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_scale_range", "min_scale", "max_scale"), &HybridScatterTool::set_scale_range);
	ClassDB::bind_method(D_METHOD("set_align_to_normal", "enabled"), &HybridScatterTool::set_align_to_normal);
	ClassDB::bind_method(D_METHOD("is_align_to_normal"), &HybridScatterTool::is_align_to_normal);
	ClassDB::bind_method(D_METHOD("paint_stroke", "center", "radius", "count", "terrain", "water", "road_points"), &HybridScatterTool::paint_stroke, DEFVAL(Variant()), DEFVAL(Variant()), DEFVAL(PackedVector3Array()));
}

// ======================== HybridFreeCam (#94) ========================

void HybridFreeCam::set_active(bool p_active) {
	active = p_active;
	if (is_inside_tree()) {
		if (!cam) {
			cam = memnew(Camera3D);
			cam->set_name("_HybridPhotoCam");
			add_child(cam);
		}
		if (active) {
			cam->make_current();
		}
		if (pause_tree_when_active && SceneTree::get_singleton()) {
			SceneTree::get_singleton()->set_pause(active);
		}
	}
	emit_signal(SNAME("photo_mode_toggled"), active);
}

void HybridFreeCam::toggle() {
	set_active(!active);
}

void HybridFreeCam::move_freecam(const Vector3 &p_local_input, float p_delta) {
	if (!active) {
		return;
	}
	Vector3 delta = get_transform().basis.xform(p_local_input) * real_t(fly_speed * MAX(0.0f, p_delta));
	set_position(get_position() + delta);
}

void HybridFreeCam::preview_time_of_day(Node *p_sky_weather, float p_hour_24) {
	if (p_sky_weather) {
		p_sky_weather->set(SNAME("time_of_day"), Math::fposmod(p_hour_24, 24.0f));
	}
}

void HybridFreeCam::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_active", "active"), &HybridFreeCam::set_active);
	ClassDB::bind_method(D_METHOD("is_active"), &HybridFreeCam::is_active);
	ClassDB::bind_method(D_METHOD("toggle"), &HybridFreeCam::toggle);
	ClassDB::bind_method(D_METHOD("set_fly_speed", "speed"), &HybridFreeCam::set_fly_speed);
	ClassDB::bind_method(D_METHOD("get_fly_speed"), &HybridFreeCam::get_fly_speed);
	ClassDB::bind_method(D_METHOD("move_freecam", "local_input", "delta"), &HybridFreeCam::move_freecam);
	ClassDB::bind_method(D_METHOD("preview_time_of_day", "sky_weather", "hour_24"), &HybridFreeCam::preview_time_of_day);

	ADD_SIGNAL(MethodInfo("photo_mode_toggled", PropertyInfo(Variant::BOOL, "active")));
}

// ======================== HybridFlowTrigger3D (#99) ========================

void HybridFlowTrigger3D::add_action(const StringName &p_action_type, const Dictionary &p_params) {
	ActionItem item;
	item.action_type = p_action_type;
	item.params = p_params.duplicate(true);
	actions.push_back(item);
}

int HybridFlowTrigger3D::fire_trigger(Node *p_actor) {
	if (one_shot && fired) {
		return 0;
	}
	fired = true;
	int executed = 0;
	for (uint32_t i = 0; i < actions.size(); i++) {
		emit_signal(SNAME("action_executed"), actions[i].action_type, actions[i].params, p_actor);
		executed++;
	}
	emit_signal(SNAME("triggered"), p_actor, executed);
	return executed;
}

void HybridFlowTrigger3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_trigger_mode", "mode"), &HybridFlowTrigger3D::set_trigger_mode);
	ClassDB::bind_method(D_METHOD("get_trigger_mode"), &HybridFlowTrigger3D::get_trigger_mode);
	ClassDB::bind_method(D_METHOD("set_one_shot", "one_shot"), &HybridFlowTrigger3D::set_one_shot);
	ClassDB::bind_method(D_METHOD("is_one_shot"), &HybridFlowTrigger3D::is_one_shot);
	ClassDB::bind_method(D_METHOD("add_action", "action_type", "params"), &HybridFlowTrigger3D::add_action, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("clear_actions"), &HybridFlowTrigger3D::clear_actions);
	ClassDB::bind_method(D_METHOD("get_action_count"), &HybridFlowTrigger3D::get_action_count);
	ClassDB::bind_method(D_METHOD("fire_trigger", "actor"), &HybridFlowTrigger3D::fire_trigger, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("has_fired"), &HybridFlowTrigger3D::has_fired);
	ClassDB::bind_method(D_METHOD("reset_trigger"), &HybridFlowTrigger3D::reset_trigger);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "trigger_mode", PROPERTY_HINT_ENUM, "On Enter,On Interact,On Defeat"), "set_trigger_mode", "get_trigger_mode");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "one_shot"), "set_one_shot", "is_one_shot");

	BIND_ENUM_CONSTANT(TRIGGER_ON_ENTER);
	BIND_ENUM_CONSTANT(TRIGGER_ON_INTERACT);
	BIND_ENUM_CONSTANT(TRIGGER_ON_DEFEAT);

	ADD_SIGNAL(MethodInfo("action_executed", PropertyInfo(Variant::STRING_NAME, "action_type"), PropertyInfo(Variant::DICTIONARY, "params"), PropertyInfo(Variant::OBJECT, "actor")));
	ADD_SIGNAL(MethodInfo("triggered", PropertyInfo(Variant::OBJECT, "actor"), PropertyInfo(Variant::INT, "action_count")));
}
#endif // _3D_DISABLED

// ======================== HybridHotReloader (#95) ========================

HybridHotReloader::HybridHotReloader() {
	if (!singleton) {
		singleton = this;
	}
}

HybridHotReloader::~HybridHotReloader() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridHotReloader::track_data_table(Object *p_table) {
	ERR_FAIL_NULL(p_table);
	ObjectID id = p_table->get_instance_id();
	if (!tracked_tables.has(id)) {
		tracked_tables.push_back(id);
	}
}

int HybridHotReloader::reload_all_tracked() {
	int ok_cnt = 0;
	for (int i = tracked_tables.size() - 1; i >= 0; i--) {
		Object *obj = ObjectDB::get_instance(tracked_tables[i]);
		if (!obj) {
			tracked_tables.remove_at(i);
			continue;
		}
		if (obj->has_method(SNAME("reload_from_source"))) {
			Error err = Error(int(obj->call(SNAME("reload_from_source"))));
			if (err == OK) {
				ok_cnt++;
			}
		}
	}
	reload_count += ok_cnt;
	emit_signal(SNAME("hot_reload_completed"), ok_cnt);
	return ok_cnt;
}

void HybridHotReloader::_bind_methods() {
	ClassDB::bind_method(D_METHOD("track_data_table", "table"), &HybridHotReloader::track_data_table);
	ClassDB::bind_method(D_METHOD("reload_all_tracked"), &HybridHotReloader::reload_all_tracked);
	ClassDB::bind_method(D_METHOD("get_reload_count"), &HybridHotReloader::get_reload_count);

	ADD_SIGNAL(MethodInfo("hot_reload_completed", PropertyInfo(Variant::INT, "reloaded_count")));
}

// ======================== HybridDebugConsole (#101 + P043, P044, P049) ========================

HybridDebugConsole::HybridDebugConsole() {
	set_layer(110);
}

void HybridDebugConsole::set_time_scale(double p_scale) {
	current_time_scale = CLAMP(p_scale, 0.01, 8.0);
	if (Engine::get_singleton()) {
		Engine::get_singleton()->set_time_scale(current_time_scale);
	}
	emit_signal(SNAME("time_scale_changed"), current_time_scale);
}

int HybridDebugConsole::step_single_frame() {
	frame_step_count++;
	if (SceneTree *st = SceneTree::get_singleton()) {
		st->set_pause(true);
	}
	emit_signal(SNAME("frame_stepped"), frame_step_count);
	return frame_step_count;
}

void HybridDebugConsole::register_teleport_marker(const StringName &p_id, const Vector3 &p_world_pos, const String &p_biome) {
	ERR_FAIL_COND(p_id == StringName());
	TeleportMarker m;
	m.world_pos = p_world_pos;
	m.biome = p_biome;
	teleport_markers[p_id] = m;
}

void HybridDebugConsole::unregister_teleport_marker(const StringName &p_id) {
	teleport_markers.erase(p_id);
}

Dictionary HybridDebugConsole::get_teleport_markers() const {
	Dictionary out;
	for (const KeyValue<StringName, TeleportMarker> &kv : teleport_markers) {
		Dictionary d;
		d["world_pos"] = kv.value.world_pos;
		d["biome"] = kv.value.biome;
		out[String(kv.key)] = d;
	}
	return out;
}

Dictionary HybridDebugConsole::teleport_to_world_pos(const Vector3 &p_world_pos, const Dictionary &p_context) {
	Dictionary out;
	Vector3 local_dest = p_world_pos;
	bool origin_coordinated = false;
	bool streamer_coordinated = false;

	Object *origin = p_context.has("floating_origin") ? p_context["floating_origin"].get_validated_object() : nullptr;
	if (origin && origin->has_method(SNAME("world_to_local_origin"))) {
		local_dest = Vector3(origin->call(SNAME("world_to_local_origin"), p_world_pos));
		origin_coordinated = true;
	}

#ifndef _3D_DISABLED
	if (p_context.has("player")) {
		if (Node3D *pl = Object::cast_to<Node3D>(p_context["player"].get_validated_object())) {
			if (pl->is_inside_tree()) {
				pl->set_global_position(local_dest);
			} else {
				pl->set_position(local_dest);
			}
		}
	}
#endif

	if (origin && origin->has_method(SNAME("force_recenter"))) {
		origin->call(SNAME("force_recenter"));
		origin_coordinated = true;
	}
	if (p_context.has("world_streamer")) {
		if (Object *ws = p_context["world_streamer"].get_validated_object()) {
			if (ws->has_method(SNAME("update_streaming_now"))) {
				ws->call(SNAME("update_streaming_now"));
				streamer_coordinated = true;
			}
		}
	}

	out["ok"] = true;
	out["world_pos"] = p_world_pos;
	out["position"] = local_dest;
	out["floating_origin_synced"] = origin_coordinated;
	out["world_streamer_synced"] = streamer_coordinated;
	out["message"] = vformat("Teleported to (%.1f, %.1f, %.1f)", p_world_pos.x, p_world_pos.y, p_world_pos.z);
	return out;
}

Dictionary HybridDebugConsole::teleport_to_marker(const StringName &p_id, const Dictionary &p_context) {
	const TeleportMarker *m = teleport_markers.getptr(p_id);
	if (!m) {
		Dictionary err;
		err["ok"] = false;
		err["message"] = "Unknown teleport marker: " + String(p_id);
		return err;
	}
	Dictionary res = teleport_to_world_pos(m->world_pos, p_context);
	res["marker"] = String(p_id);
	res["biome"] = m->biome;
	return res;
}

void HybridDebugConsole::set_safe_checkpoint(const Vector3 &p_pos, const Vector3 &p_rot) {
	safe_checkpoint_pos = p_pos;
	safe_checkpoint_rot = p_rot;
	has_safe_checkpoint = true;
}

Dictionary HybridDebugConsole::get_safe_checkpoint() const {
	Dictionary d;
	d["valid"] = has_safe_checkpoint;
	d["position"] = safe_checkpoint_pos;
	d["rotation"] = safe_checkpoint_rot;
	return d;
}

void HybridDebugConsole::register_resettable_zone(const StringName &p_zone_id, const Callable &p_reset_callback) {
	ERR_FAIL_COND(p_zone_id == StringName());
	zone_reset_callbacks[p_zone_id] = p_reset_callback;
}

Dictionary HybridDebugConsole::reset_active_zone(const Dictionary &p_context) {
	Dictionary out;
	int reset_entities = 0;

#ifndef _3D_DISABLED
	if (has_safe_checkpoint && p_context.has("player")) {
		if (Node3D *pl = Object::cast_to<Node3D>(p_context["player"].get_validated_object())) {
			Transform3D xf(Basis::from_euler(safe_checkpoint_rot), safe_checkpoint_pos);
			if (pl->is_inside_tree()) {
				pl->set_global_transform(xf);
			} else {
				pl->set_transform(xf);
			}
		}
	}
#endif

	if (p_context.has("entities")) {
		Array ents = p_context["entities"];
		for (int i = 0; i < ents.size(); i++) {
			Object *obj = ents[i].get_validated_object();
			if (!obj) {
				continue;
			}
			if (obj->has_method(SNAME("reset_state"))) {
				obj->call(SNAME("reset_state"));
				reset_entities++;
			} else if (obj->has_method(SNAME("reset_trigger"))) {
				obj->call(SNAME("reset_trigger"));
				reset_entities++;
			}
		}
	}

	bool callback_invoked = false;
	if (const Callable *cb = zone_reset_callbacks.getptr(active_zone_id)) {
		if (cb->is_valid()) {
			cb->call(active_zone_id);
			callback_invoked = true;
		}
	}

	out["ok"] = true;
	out["zone_id"] = String(active_zone_id);
	out["checkpoint"] = safe_checkpoint_pos;
	out["reset_entities"] = reset_entities;
	out["callback_invoked"] = callback_invoked;
	out["message"] = vformat("Zone '%s' reset cleanly.", String(active_zone_id));
	emit_signal(SNAME("zone_reset"), active_zone_id, safe_checkpoint_pos);
	return out;
}

Dictionary HybridDebugConsole::execute_command(const String &p_command_line, const Dictionary &p_context) {
	Dictionary out;
	out["ok"] = false;
	String trimmed = p_command_line.strip_edges();
	if (trimmed.is_empty()) {
		return out;
	}
	command_log.push_back(trimmed);
	HybridBugReporter::push_log_line("[Console] " + trimmed);
	Vector<String> parts = trimmed.split(" ", false);
	String cmd = parts[0].to_lower();

	if (cmd == "god") {
		god_mode = (parts.size() >= 2) ? (parts[1].to_lower() == "on" || parts[1] == "1" || parts[1].to_lower() == "true") : !god_mode;
		out["ok"] = true;
		out["god_mode"] = god_mode;
		out["message"] = god_mode ? "God mode ENABLED" : "God mode DISABLED";
	} else if (cmd == "tp" && parts.size() >= 4) {
		Vector3 dest(parts[1].to_float(), parts[2].to_float(), parts[3].to_float());
		out = teleport_to_world_pos(dest, p_context);
	} else if (cmd == "tp_marker" && parts.size() >= 2) {
		out = teleport_to_marker(StringName(parts[1]), p_context);
	} else if (cmd == "markers") {
		out["ok"] = true;
		out["markers"] = get_teleport_markers();
		out["message"] = vformat("%d teleport markers registered", int(teleport_markers.size()));
	} else if (cmd == "timescale" && parts.size() >= 2) {
		double sc = double(parts[1].to_float());
		set_time_scale(sc);
		out["ok"] = true;
		out["time_scale"] = current_time_scale;
		out["message"] = vformat("Time scale set to %.2fx", current_time_scale);
	} else if (cmd == "step") {
		int n = step_single_frame();
		out["ok"] = true;
		out["step_count"] = n;
		out["message"] = vformat("Stepped frame #%d", n);
	} else if (cmd == "reset_zone") {
		out = reset_active_zone(p_context);
	} else if (cmd == "res" && parts.size() >= 2) {
		if (HybridPlaytestSession *sess = HybridPlaytestSession::get_singleton()) {
			out = sess->apply_resolution_preset(parts[1]);
		}
	} else if (cmd == "budget" && parts.size() >= 2) {
		if (HybridPlaytestSession *sess = HybridPlaytestSession::get_singleton()) {
			int fps = parts[1].to_int();
			float sc = (parts.size() >= 3) ? float(parts[2].to_float()) : 1.0f;
			double vram = (parts.size() >= 4) ? double(parts[3].to_float()) : 4096.0;
			out = sess->apply_hardware_budget(fps, sc, vram);
			out["ok"] = true;
		}
	} else if (cmd == "bug") {
		String summary = trimmed.length() > 4 ? trimmed.substr(4) : String("Console bug report");
		Node *pl = p_context.has("player") ? Object::cast_to<Node>(p_context["player"].get_validated_object()) : nullptr;
		out = HybridBugReporter::create_bug_report(summary, pl, Node::get_viewport(), p_context);
	} else if (cmd == "time" && parts.size() >= 2) {
		float h = Math::fposmod(float(parts[1].to_float()), 24.0f);
		if (p_context.has("sky_weather")) {
			if (Object *sw = p_context["sky_weather"].get_validated_object()) {
				sw->set(SNAME("time_of_day"), h);
			}
		}
		out["ok"] = true;
		out["hour"] = h;
		out["message"] = vformat("Time set to %.2fh", h);
	} else if (cmd == "give" && parts.size() >= 2) {
		StringName item_id(parts[1]);
		int count = (parts.size() >= 3) ? MAX(1, parts[2].to_int()) : 1;
		if (p_context.has("inventory")) {
			if (Object *inv = p_context["inventory"].get_validated_object()) {
				inv->call(SNAME("add_item"), item_id, count);
			}
		}
		out["ok"] = true;
		out["item_id"] = item_id;
		out["count"] = count;
		out["message"] = vformat("Gave %dx %s", count, String(item_id));
	} else {
		out["message"] = "Unknown command: " + cmd;
	}
	emit_signal(SNAME("command_executed"), cmd, out);
	return out;
}

void HybridDebugConsole::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_god_mode"), &HybridDebugConsole::is_god_mode);
	ClassDB::bind_method(D_METHOD("set_time_scale", "scale"), &HybridDebugConsole::set_time_scale);
	ClassDB::bind_method(D_METHOD("get_time_scale"), &HybridDebugConsole::get_time_scale);
	ClassDB::bind_method(D_METHOD("step_single_frame"), &HybridDebugConsole::step_single_frame);
	ClassDB::bind_method(D_METHOD("get_frame_step_count"), &HybridDebugConsole::get_frame_step_count);
	ClassDB::bind_method(D_METHOD("register_teleport_marker", "id", "world_pos", "biome"), &HybridDebugConsole::register_teleport_marker, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("unregister_teleport_marker", "id"), &HybridDebugConsole::unregister_teleport_marker);
	ClassDB::bind_method(D_METHOD("get_teleport_markers"), &HybridDebugConsole::get_teleport_markers);
	ClassDB::bind_method(D_METHOD("teleport_to_world_pos", "world_pos", "context"), &HybridDebugConsole::teleport_to_world_pos, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("teleport_to_marker", "id", "context"), &HybridDebugConsole::teleport_to_marker, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("set_safe_checkpoint", "pos", "rot"), &HybridDebugConsole::set_safe_checkpoint, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("get_safe_checkpoint"), &HybridDebugConsole::get_safe_checkpoint);
	ClassDB::bind_method(D_METHOD("register_resettable_zone", "zone_id", "reset_callback"), &HybridDebugConsole::register_resettable_zone);
	ClassDB::bind_method(D_METHOD("set_active_zone_id", "zone_id"), &HybridDebugConsole::set_active_zone_id);
	ClassDB::bind_method(D_METHOD("get_active_zone_id"), &HybridDebugConsole::get_active_zone_id);
	ClassDB::bind_method(D_METHOD("reset_active_zone", "context"), &HybridDebugConsole::reset_active_zone, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("execute_command", "command_line", "context"), &HybridDebugConsole::execute_command, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_command_log"), &HybridDebugConsole::get_command_log);

	ADD_SIGNAL(MethodInfo("command_executed", PropertyInfo(Variant::STRING, "command"), PropertyInfo(Variant::DICTIONARY, "result")));
	ADD_SIGNAL(MethodInfo("time_scale_changed", PropertyInfo(Variant::FLOAT, "time_scale")));
	ADD_SIGNAL(MethodInfo("frame_stepped", PropertyInfo(Variant::INT, "step_count")));
	ADD_SIGNAL(MethodInfo("zone_reset", PropertyInfo(Variant::STRING_NAME, "zone_id"), PropertyInfo(Variant::VECTOR3, "checkpoint")));
}
