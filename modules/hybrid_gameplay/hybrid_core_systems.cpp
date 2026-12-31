/**************************************************************************/
/*  hybrid_core_systems.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_core_systems.h"

#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/input/input_map.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "servers/display/display_server.h"

// ======================== HybridEventBus (#66) ========================

HybridEventBus::HybridEventBus() {
	if (!singleton) {
		singleton = this;
	}
}

HybridEventBus::~HybridEventBus() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridEventBus::subscribe(const StringName &p_event, const Callable &p_callback) {
	ERR_FAIL_COND(p_event == StringName() || !p_callback.is_valid());
	if (!listeners[p_event].has(p_callback)) {
		listeners[p_event].push_back(p_callback);
	}
}

void HybridEventBus::unsubscribe(const StringName &p_event, const Callable &p_callback) {
	if (listeners.has(p_event)) {
		listeners[p_event].erase(p_callback);
	}
}

int HybridEventBus::publish(const StringName &p_event, const Dictionary &p_payload) {
	Dictionary rec;
	rec["event"] = p_event;
	rec["payload"] = p_payload.duplicate(true);
	rec["time_ms"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_ticks_msec()) : int64_t(0);
	history.push_back(rec);
	if (history.size() > max_history) {
		history.remove_at(0);
	}

	int delivered = 0;
	if (listeners.has(p_event)) {
		Vector<Callable> copy = listeners[p_event];
		for (int i = 0; i < copy.size(); i++) {
			if (copy[i].is_valid()) {
				Variant args[1] = { p_payload };
				const Variant *argptrs[1] = { &args[0] };
				Variant ret;
				Callable::CallError ce;
				copy[i].callp(argptrs, 1, ret, ce);
				if (ce.error == Callable::CallError::CALL_OK) {
					delivered++;
				}
			}
		}
	}
	emit_signal(SNAME("event_published"), p_event, p_payload);
	return delivered;
}

Array HybridEventBus::get_history() const {
	Array out;
	for (int i = 0; i < history.size(); i++) {
		out.push_back(history[i]);
	}
	return out;
}

void HybridEventBus::_bind_methods() {
	ClassDB::bind_method(D_METHOD("subscribe", "event", "callback"), &HybridEventBus::subscribe);
	ClassDB::bind_method(D_METHOD("unsubscribe", "event", "callback"), &HybridEventBus::unsubscribe);
	ClassDB::bind_method(D_METHOD("publish", "event", "payload"), &HybridEventBus::publish, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_history"), &HybridEventBus::get_history);
	ClassDB::bind_method(D_METHOD("clear_history"), &HybridEventBus::clear_history);

	ADD_SIGNAL(MethodInfo("event_published", PropertyInfo(Variant::STRING_NAME, "event"), PropertyInfo(Variant::DICTIONARY, "payload")));
}

// ======================== HybridInputManager (#67) ========================

HybridInputManager::HybridInputManager() {
	if (!singleton) {
		singleton = this;
	}
	_init_default_glyphs();
}

HybridInputManager::~HybridInputManager() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridInputManager::_init_default_glyphs() {
	auto add = [&](const char *p_act, const char *p_kb, const char *p_xb, const char *p_ps, const char *p_sw) {
		Dictionary g;
		g[int(DEVICE_KEYBOARD_MOUSE)] = String(p_kb);
		g[int(DEVICE_XBOX)] = String(p_xb);
		g[int(DEVICE_PLAYSTATION)] = String(p_ps);
		g[int(DEVICE_SWITCH)] = String(p_sw);
		action_glyphs[StringName(p_act)] = g;
	};
	add("confirm", "key_e", "xbox_a", "ps_cross", "switch_b");
	add("cancel", "key_esc", "xbox_b", "ps_circle", "switch_a");
	add("attack", "mouse_left", "xbox_x", "ps_square", "switch_y");
	add("dodge", "key_shift", "xbox_rb", "ps_r1", "switch_r");
	add("jump", "key_space", "xbox_a", "ps_cross", "switch_b");
}

void HybridInputManager::set_active_device(int p_device_type) {
	InputDeviceType next = InputDeviceType(CLAMP(p_device_type, int(DEVICE_KEYBOARD_MOUSE), int(DEVICE_SWITCH)));
	if (next != active_device) {
		active_device = next;
		emit_signal(SNAME("device_changed"), int(active_device));
	}
}

int HybridInputManager::detect_device_from_joy_name(const String &p_joy_name) {
	String low = p_joy_name.to_lower();
	if (low.contains("dualsense") || low.contains("dualshock") || low.contains("playstation") || low.contains("ps4") || low.contains("ps5")) {
		set_active_device(DEVICE_PLAYSTATION);
	} else if (low.contains("nintendo") || low.contains("switch") || low.contains("joy-con") || low.contains("pro controller")) {
		set_active_device(DEVICE_SWITCH);
	} else if (!low.is_empty()) {
		set_active_device(DEVICE_XBOX);
	} else {
		set_active_device(DEVICE_KEYBOARD_MOUSE);
	}
	return int(active_device);
}

String HybridInputManager::get_action_icon_name(const StringName &p_action) const {
	if (action_glyphs.has(p_action)) {
		const Dictionary &g = action_glyphs[p_action];
		if (g.has(int(active_device))) {
			return String(g[int(active_device)]);
		}
	}
	return String(p_action);
}

void HybridInputManager::remap_action_key(const StringName &p_action, int p_keycode) {
	custom_key_bindings[p_action] = p_keycode;
	emit_signal(SNAME("binding_changed"), p_action, p_keycode);
}

int HybridInputManager::get_action_key(const StringName &p_action) const {
	return custom_key_bindings.has(p_action) ? custom_key_bindings[p_action] : 0;
}

Error HybridInputManager::save_bindings(const String &p_path) const {
	Dictionary d;
	for (const KeyValue<StringName, int> &E : custom_key_bindings) {
		d[String(E.key)] = E.value;
	}
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(d, "\t"));
	return OK;
}

Error HybridInputManager::load_bindings(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null(), ERR_FILE_NOT_FOUND);
	Variant parsed = JSON::parse_string(f->get_as_text());
	ERR_FAIL_COND_V(parsed.get_type() != Variant::DICTIONARY, ERR_INVALID_DATA);
	Dictionary d = parsed;
	Array ks = d.keys();
	for (int i = 0; i < ks.size(); i++) {
		custom_key_bindings[StringName(String(ks[i]))] = int(d[ks[i]]);
	}
	return OK;
}

void HybridInputManager::trigger_rumble(int p_device_id, float p_weak, float p_strong, float p_duration_sec) {
	if (Input::get_singleton()) {
		Input::get_singleton()->start_joy_vibration(p_device_id, CLAMP(p_weak, 0.0f, 1.0f), CLAMP(p_strong, 0.0f, 1.0f), MAX(0.0f, p_duration_sec));
	}
}

int HybridInputManager::detect_keyboard_layout() {
	DisplayServer *ds = DisplayServer::get_singleton();
	if (ds) {
		const int idx = ds->keyboard_get_current_layout();
		if (idx >= 0) {
			const String lname = (ds->keyboard_get_layout_name(idx) + " " + ds->keyboard_get_layout_language(idx)).to_lower();
			if (lname.contains("french") || lname.contains("belgian") || lname.contains("azerty") || lname.contains("fr")) {
				keyboard_layout = LAYOUT_AZERTY;
				return int(keyboard_layout);
			}
			if (lname.contains("german") || lname.contains("qwertz") || lname.contains("de")) {
				keyboard_layout = LAYOUT_QWERTZ;
				return int(keyboard_layout);
			}
		}
	}
	keyboard_layout = LAYOUT_QWERTY;
	return int(keyboard_layout);
}

void HybridInputManager::set_keyboard_layout(int p_layout) {
	keyboard_layout = KeyboardLayout(CLAMP(p_layout, int(LAYOUT_QWERTY), int(LAYOUT_QWERTZ)));
	emit_signal(SNAME("keyboard_layout_changed"), int(keyboard_layout));
}

String HybridInputManager::get_keyboard_layout_name() const {
	switch (keyboard_layout) {
		case LAYOUT_AZERTY:
			return "AZERTY";
		case LAYOUT_QWERTZ:
			return "QWERTZ";
		case LAYOUT_QWERTY:
		default:
			return "QWERTY";
	}
}

Dictionary HybridInputManager::setup_international_movement_actions() {
	InputMap *im = InputMap::get_singleton();
	Dictionary bound;
	if (!im) {
		return bound;
	}
	struct ActionBind {
		const char *name;
		Key phys;
		Key alt_key;
	};
	// physical_keycode ensures identical hand position on AZERTY (ZQSD + &/é/"/'), QWERTY (WASD + 1..4) and QWERTZ.
	const ActionBind specs[8] = {
		{ "move_forward", Key::W, Key::UP },
		{ "move_back", Key::S, Key::DOWN },
		{ "move_left", Key::A, Key::LEFT },
		{ "move_right", Key::D, Key::RIGHT },
		{ "slot_1", Key::KEY_1, Key::KP_1 },
		{ "slot_2", Key::KEY_2, Key::KP_2 },
		{ "slot_3", Key::KEY_3, Key::KP_3 },
		{ "slot_4", Key::KEY_4, Key::KP_4 },
	};
	for (int i = 0; i < 8; i++) {
		StringName act = StringName(specs[i].name);
		if (!im->has_action(act)) {
			im->add_action(act);
		}
		Ref<InputEventKey> ev_phys;
		ev_phys.instantiate();
		ev_phys->set_physical_keycode(specs[i].phys);
		if (!im->action_has_event(act, ev_phys)) {
			im->action_add_event(act, ev_phys);
		}
		Ref<InputEventKey> ev_alt;
		ev_alt.instantiate();
		ev_alt->set_physical_keycode(specs[i].alt_key);
		if (!im->action_has_event(act, ev_alt)) {
			im->action_add_event(act, ev_alt);
		}
		bound[specs[i].name] = get_action_display_key(act);
	}
	return bound;
}

String HybridInputManager::get_action_display_key(const StringName &p_action) const {
	if (active_device != DEVICE_KEYBOARD_MOUSE) {
		return get_action_icon_name(p_action);
	}
	const String a = String(p_action);
	if (keyboard_layout == LAYOUT_AZERTY) {
		if (a == "move_forward") {
			return "Z";
		}
		if (a == "move_back") {
			return "S";
		}
		if (a == "move_left") {
			return "Q";
		}
		if (a == "move_right") {
			return "D";
		}
		if (a == "slot_1") {
			return "& (1)";
		}
		if (a == "slot_2") {
			return String::utf8("é (2)");
		}
		if (a == "slot_3") {
			return "\" (3)";
		}
		if (a == "slot_4") {
			return "' (4)";
		}
	} else {
		if (a == "move_forward") {
			return "W";
		}
		if (a == "move_back") {
			return "S";
		}
		if (a == "move_left") {
			return "A";
		}
		if (a == "move_right") {
			return "D";
		}
		if (a == "slot_1") {
			return "1";
		}
		if (a == "slot_2") {
			return "2";
		}
		if (a == "slot_3") {
			return "3";
		}
		if (a == "slot_4") {
			return "4";
		}
	}
	return get_action_icon_name(p_action);
}

void HybridInputManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_active_device", "device_type"), &HybridInputManager::set_active_device);
	ClassDB::bind_method(D_METHOD("get_active_device"), &HybridInputManager::get_active_device);
	ClassDB::bind_method(D_METHOD("detect_device_from_joy_name", "joy_name"), &HybridInputManager::detect_device_from_joy_name);
	ClassDB::bind_method(D_METHOD("detect_keyboard_layout"), &HybridInputManager::detect_keyboard_layout);
	ClassDB::bind_method(D_METHOD("set_keyboard_layout", "layout"), &HybridInputManager::set_keyboard_layout);
	ClassDB::bind_method(D_METHOD("get_keyboard_layout"), &HybridInputManager::get_keyboard_layout);
	ClassDB::bind_method(D_METHOD("get_keyboard_layout_name"), &HybridInputManager::get_keyboard_layout_name);
	ClassDB::bind_method(D_METHOD("setup_international_movement_actions"), &HybridInputManager::setup_international_movement_actions);
	ClassDB::bind_method(D_METHOD("get_action_display_key", "action"), &HybridInputManager::get_action_display_key);
	ClassDB::bind_method(D_METHOD("get_action_icon_name", "action"), &HybridInputManager::get_action_icon_name);
	ClassDB::bind_method(D_METHOD("remap_action_key", "action", "keycode"), &HybridInputManager::remap_action_key);
	ClassDB::bind_method(D_METHOD("get_action_key", "action"), &HybridInputManager::get_action_key);
	ClassDB::bind_method(D_METHOD("save_bindings", "path"), &HybridInputManager::save_bindings);
	ClassDB::bind_method(D_METHOD("load_bindings", "path"), &HybridInputManager::load_bindings);
	ClassDB::bind_method(D_METHOD("trigger_rumble", "device_id", "weak", "strong", "duration_sec"), &HybridInputManager::trigger_rumble);

	BIND_ENUM_CONSTANT(DEVICE_KEYBOARD_MOUSE);
	BIND_ENUM_CONSTANT(DEVICE_XBOX);
	BIND_ENUM_CONSTANT(DEVICE_PLAYSTATION);
	BIND_ENUM_CONSTANT(DEVICE_SWITCH);

	BIND_ENUM_CONSTANT(LAYOUT_QWERTY);
	BIND_ENUM_CONSTANT(LAYOUT_AZERTY);
	BIND_ENUM_CONSTANT(LAYOUT_QWERTZ);

	ADD_SIGNAL(MethodInfo("device_changed", PropertyInfo(Variant::INT, "device_type")));
	ADD_SIGNAL(MethodInfo("keyboard_layout_changed", PropertyInfo(Variant::INT, "layout")));
	ADD_SIGNAL(MethodInfo("binding_changed", PropertyInfo(Variant::STRING_NAME, "action"), PropertyInfo(Variant::INT, "keycode")));
}

// ======================== HybridLocalization (#68) ========================

HybridLocalization::HybridLocalization() {
	if (!singleton) {
		singleton = this;
	}
}

HybridLocalization::~HybridLocalization() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridLocalization::set_locale(const String &p_locale) {
	if (!p_locale.is_empty() && p_locale != current_locale) {
		current_locale = p_locale;
		emit_signal(SNAME("locale_changed"), current_locale);
	}
}

void HybridLocalization::register_translation(const String &p_locale, const StringName &p_key, const String &p_text) {
	if (!locale_tables.has(p_locale)) {
		locale_tables[p_locale] = Dictionary();
	}
	locale_tables[p_locale][String(p_key)] = p_text;
}

void HybridLocalization::register_locale_table(const String &p_locale, const Dictionary &p_entries) {
	if (!locale_tables.has(p_locale)) {
		locale_tables[p_locale] = Dictionary();
	}
	Array ks = p_entries.keys();
	for (int i = 0; i < ks.size(); i++) {
		locale_tables[p_locale][String(ks[i])] = String(p_entries[ks[i]]);
	}
}

String HybridLocalization::tr_key(const StringName &p_key, const Dictionary &p_params) const {
	String key_s = String(p_key);
	String text = key_s;
	if (locale_tables.has(current_locale) && locale_tables[current_locale].has(key_s)) {
		text = String(locale_tables[current_locale][key_s]);
	} else if (locale_tables.has("en") && locale_tables["en"].has(key_s)) {
		text = String(locale_tables["en"][key_s]);
	}
	if (!p_params.is_empty()) {
		Array ks = p_params.keys();
		for (int i = 0; i < ks.size(); i++) {
			text = text.replace("{" + String(ks[i]) + "}", String(p_params[ks[i]]));
		}
	}
	return text;
}

void HybridLocalization::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_locale", "locale"), &HybridLocalization::set_locale);
	ClassDB::bind_method(D_METHOD("get_locale"), &HybridLocalization::get_locale);
	ClassDB::bind_method(D_METHOD("register_translation", "locale", "key", "text"), &HybridLocalization::register_translation);
	ClassDB::bind_method(D_METHOD("register_locale_table", "locale", "entries"), &HybridLocalization::register_locale_table);
	ClassDB::bind_method(D_METHOD("set_locale_font_path", "locale", "font_path"), &HybridLocalization::set_locale_font_path);
	ClassDB::bind_method(D_METHOD("get_active_font_path"), &HybridLocalization::get_active_font_path);
	ClassDB::bind_method(D_METHOD("set_locale_voice_dir", "locale", "dir"), &HybridLocalization::set_locale_voice_dir);
	ClassDB::bind_method(D_METHOD("get_active_voice_dir"), &HybridLocalization::get_active_voice_dir);
	ClassDB::bind_method(D_METHOD("tr_key", "key", "params"), &HybridLocalization::tr_key, DEFVAL(Dictionary()));

	ADD_SIGNAL(MethodInfo("locale_changed", PropertyInfo(Variant::STRING, "new_locale")));
}

// ======================== HybridCoopSession (#69) ========================

HybridCoopSession::~HybridCoopSession() {
	leave_session();
}

Error HybridCoopSession::host_session(int p_port, int p_max_players) {
	leave_session();
	max_players = CLAMP(p_max_players, 1, 16);
	ERR_FAIL_COND_V_MSG(!ClassDB::class_exists(SNAME("ENetMultiplayerPeer")), ERR_UNAVAILABLE, "HybridCoopSession: ENetMultiplayerPeer module is not enabled.");
	Variant inst = ClassDB::instantiate(SNAME("ENetMultiplayerPeer"));
	Ref<MultiplayerPeer> enet = inst;
	ERR_FAIL_COND_V(enet.is_null(), ERR_CANT_CREATE);
	Error err = Error(int(enet->call(SNAME("create_server"), p_port, max_players)));
	if (err != OK) {
		return err;
	}
	peer = enet;
	is_host = true;
	emit_signal(SNAME("session_started"), true, p_port);
	return OK;
}

Error HybridCoopSession::join_session(const String &p_address, int p_port) {
	leave_session();
	ERR_FAIL_COND_V_MSG(!ClassDB::class_exists(SNAME("ENetMultiplayerPeer")), ERR_UNAVAILABLE, "HybridCoopSession: ENetMultiplayerPeer module is not enabled.");
	Variant inst = ClassDB::instantiate(SNAME("ENetMultiplayerPeer"));
	Ref<MultiplayerPeer> enet = inst;
	ERR_FAIL_COND_V(enet.is_null(), ERR_CANT_CREATE);
	Error err = Error(int(enet->call(SNAME("create_client"), p_address, p_port)));
	if (err != OK) {
		return err;
	}
	peer = enet;
	is_host = false;
	emit_signal(SNAME("session_started"), false, p_port);
	return OK;
}

void HybridCoopSession::leave_session() {
	if (peer.is_valid()) {
		peer->close();
		peer.unref();
	}
	is_host = false;
	dedicated_headless = false;
	peer_positions.clear();
	peer_join_order.clear();
}

void HybridCoopSession::poll_session() {
	if (peer.is_valid()) {
		peer->poll();
	}
}

bool HybridCoopSession::is_session_active() const {
	return peer.is_valid() && peer->get_connection_status() != MultiplayerPeer::CONNECTION_DISCONNECTED;
}

int HybridCoopSession::get_connection_status() const {
	return peer.is_valid() ? int(peer->get_connection_status()) : int(MultiplayerPeer::CONNECTION_DISCONNECTED);
}

int HybridCoopSession::get_unique_id() const {
	return peer.is_valid() ? peer->get_unique_id() : 0;
}

void HybridCoopSession::update_peer_position(int p_peer_id, const Vector3 &p_pos) {
	peer_positions[p_peer_id] = p_pos;
	register_peer_member(p_peer_id);
}

Vector2i HybridCoopSession::get_peer_cell(int p_peer_id) const {
	if (!peer_positions.has(p_peer_id)) {
		return Vector2i();
	}
	const Vector3 p = peer_positions[p_peer_id];
	return Vector2i(int(Math::floor(p.x / real_t(cell_size_m))), int(Math::floor(p.z / real_t(cell_size_m))));
}

PackedInt32Array HybridCoopSession::get_peers_in_interest_radius(int p_observer_peer_id, float p_radius_override) const {
	PackedInt32Array out;
	if (!peer_positions.has(p_observer_peer_id)) {
		return out;
	}
	Vector3 origin = peer_positions[p_observer_peer_id];
	float r = (p_radius_override > 0.0f) ? p_radius_override : interest_radius;
	float r_sq = r * r;
	for (const KeyValue<int, Vector3> &E : peer_positions) {
		if (E.key != p_observer_peer_id && float(origin.distance_squared_to(E.value)) <= r_sq) {
			out.push_back(E.key);
		}
	}
	return out;
}

PackedInt32Array HybridCoopSession::get_peers_in_active_cells(int p_observer_peer_id, int p_cell_radius) const {
	PackedInt32Array out;
	if (!peer_positions.has(p_observer_peer_id)) {
		return out;
	}
	const Vector2i obs_cell = get_peer_cell(p_observer_peer_id);
	const int cr = MAX(0, p_cell_radius);
	for (const KeyValue<int, Vector3> &E : peer_positions) {
		if (E.key == p_observer_peer_id) {
			continue;
		}
		const Vector2i c = get_peer_cell(E.key);
		if (Math::abs(c.x - obs_cell.x) <= cr && Math::abs(c.y - obs_cell.y) <= cr) {
			out.push_back(E.key);
		}
	}
	return out;
}

void HybridCoopSession::register_peer_member(int p_peer_id) {
	if (!peer_join_order.has(p_peer_id)) {
		peer_join_order.push_back(p_peer_id);
	}
}

Dictionary HybridCoopSession::migrate_host(int p_disconnected_host_id) {
	Dictionary out;
	out["migrated"] = false;
	peer_join_order.erase(p_disconnected_host_id);
	peer_positions.erase(p_disconnected_host_id);
	if (peer_join_order.is_empty()) {
		out["new_host_id"] = 0;
		return out;
	}
	const int new_host = peer_join_order[0];
	is_host = true;
	out["migrated"] = true;
	out["new_host_id"] = new_host;
	out["preserved_state_keys"] = shared_world_state.size();
	out["shared_world_state"] = shared_world_state.duplicate(true);
	emit_signal(SNAME("host_migrated"), new_host, shared_world_state);
	return out;
}

bool HybridCoopSession::is_dedicated_server_cli_enabled() {
	List<String> args = OS::get_singleton()->get_cmdline_args();
	for (const String &a : args) {
		if (a == "--hybrid-dedicated") {
			return true;
		}
	}
	return false;
}

Dictionary HybridCoopSession::start_dedicated_server(int p_port, int p_max_players) {
	Error err = host_session(p_port, p_max_players);
	dedicated_headless = (err == OK);
	Dictionary out;
	out["ok"] = (err == OK);
	out["error"] = int(err);
	out["port"] = p_port;
	out["max_players"] = max_players;
	out["headless"] = dedicated_headless;
	out["cli_flag_detected"] = is_dedicated_server_cli_enabled();
	return out;
}

void HybridCoopSession::_bind_methods() {
	ClassDB::bind_method(D_METHOD("host_session", "port", "max_players"), &HybridCoopSession::host_session, DEFVAL(27845), DEFVAL(4));
	ClassDB::bind_method(D_METHOD("join_session", "address", "port"), &HybridCoopSession::join_session, DEFVAL("127.0.0.1"), DEFVAL(27845));
	ClassDB::bind_method(D_METHOD("leave_session"), &HybridCoopSession::leave_session);
	ClassDB::bind_method(D_METHOD("poll_session"), &HybridCoopSession::poll_session);
	ClassDB::bind_method(D_METHOD("is_session_active"), &HybridCoopSession::is_session_active);
	ClassDB::bind_method(D_METHOD("is_session_host"), &HybridCoopSession::is_session_host);
	ClassDB::bind_method(D_METHOD("get_connection_status"), &HybridCoopSession::get_connection_status);
	ClassDB::bind_method(D_METHOD("get_unique_id"), &HybridCoopSession::get_unique_id);
	ClassDB::bind_method(D_METHOD("set_interest_radius", "radius"), &HybridCoopSession::set_interest_radius);
	ClassDB::bind_method(D_METHOD("get_interest_radius"), &HybridCoopSession::get_interest_radius);
	ClassDB::bind_method(D_METHOD("set_cell_size", "size"), &HybridCoopSession::set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &HybridCoopSession::get_cell_size);
	ClassDB::bind_method(D_METHOD("update_peer_position", "peer_id", "position"), &HybridCoopSession::update_peer_position);
	ClassDB::bind_method(D_METHOD("get_peer_cell", "peer_id"), &HybridCoopSession::get_peer_cell);
	ClassDB::bind_method(D_METHOD("get_peers_in_interest_radius", "observer_peer_id", "radius_override"), &HybridCoopSession::get_peers_in_interest_radius, DEFVAL(-1.0f));
	ClassDB::bind_method(D_METHOD("get_peers_in_active_cells", "observer_peer_id", "cell_radius"), &HybridCoopSession::get_peers_in_active_cells, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("register_peer_member", "peer_id"), &HybridCoopSession::register_peer_member);
	ClassDB::bind_method(D_METHOD("set_shared_world_state", "state"), &HybridCoopSession::set_shared_world_state);
	ClassDB::bind_method(D_METHOD("get_shared_world_state"), &HybridCoopSession::get_shared_world_state);
	ClassDB::bind_method(D_METHOD("migrate_host", "disconnected_host_id"), &HybridCoopSession::migrate_host, DEFVAL(1));
	ClassDB::bind_static_method("HybridCoopSession", D_METHOD("is_dedicated_server_cli_enabled"), &HybridCoopSession::is_dedicated_server_cli_enabled);
	ClassDB::bind_method(D_METHOD("start_dedicated_server", "port", "max_players"), &HybridCoopSession::start_dedicated_server, DEFVAL(27845), DEFVAL(8));
	ClassDB::bind_method(D_METHOD("is_dedicated_headless"), &HybridCoopSession::is_dedicated_headless);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "interest_radius", PROPERTY_HINT_RANGE, "10.0,2000.0,5.0,suffix:m"), "set_interest_radius", "get_interest_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cell_size", PROPERTY_HINT_RANGE, "16.0,1024.0,8.0,suffix:m"), "set_cell_size", "get_cell_size");
	ADD_SIGNAL(MethodInfo("session_started", PropertyInfo(Variant::BOOL, "is_host"), PropertyInfo(Variant::INT, "port")));
	ADD_SIGNAL(MethodInfo("host_migrated", PropertyInfo(Variant::INT, "new_host_id"), PropertyInfo(Variant::DICTIONARY, "shared_world_state")));
}
