/**************************************************************************/
/*  hybrid_core_systems.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"
#include "scene/main/multiplayer_peer.h"
#include "scene/main/node.h"

// #66: Decoupled Typed Event Bus with debug history ring buffer.
class HybridEventBus : public Object {
	GDCLASS(HybridEventBus, Object);

private:
	static inline HybridEventBus *singleton = nullptr;
	HashMap<StringName, Vector<Callable>> listeners;
	Vector<Dictionary> history;
	int max_history = 128;

protected:
	static void _bind_methods();

public:
	static HybridEventBus *get_singleton() { return singleton; }

	void subscribe(const StringName &p_event, const Callable &p_callback);
	void unsubscribe(const StringName &p_event, const Callable &p_callback);
	int publish(const StringName &p_event, const Dictionary &p_payload = Dictionary());
	Array get_history() const;
	void clear_history() { history.clear(); }

	HybridEventBus();
	~HybridEventBus();
};

// #67: Hot-Swap Multi-Controller Input Manager (KB/M, Xbox, PlayStation, Switch), UI Icon Provider, Remapping & Haptics.
class HybridInputManager : public Object {
	GDCLASS(HybridInputManager, Object);

public:
	enum InputDeviceType {
		DEVICE_KEYBOARD_MOUSE = 0,
		DEVICE_XBOX = 1,
		DEVICE_PLAYSTATION = 2,
		DEVICE_SWITCH = 3,
	};

	enum KeyboardLayout {
		LAYOUT_QWERTY = 0,
		LAYOUT_AZERTY = 1,
		LAYOUT_QWERTZ = 2,
	};

private:
	static inline HybridInputManager *singleton = nullptr;
	InputDeviceType active_device = DEVICE_KEYBOARD_MOUSE;
	KeyboardLayout keyboard_layout = LAYOUT_QWERTY;
	HashMap<StringName, Dictionary> action_glyphs;
	HashMap<StringName, int> custom_key_bindings;

	void _init_default_glyphs();

protected:
	static void _bind_methods();

public:
	static HybridInputManager *get_singleton() { return singleton; }

	void set_active_device(int p_device_type);
	int get_active_device() const { return int(active_device); }
	int detect_device_from_joy_name(const String &p_joy_name);

	// P091: Native AZERTY / QWERTY / QWERTZ layout detection & physical_keycode setup.
	int detect_keyboard_layout();
	void set_keyboard_layout(int p_layout);
	int get_keyboard_layout() const { return int(keyboard_layout); }
	String get_keyboard_layout_name() const;
	Dictionary setup_international_movement_actions();
	String get_action_display_key(const StringName &p_action) const;

	String get_action_icon_name(const StringName &p_action) const;
	void remap_action_key(const StringName &p_action, int p_keycode);
	int get_action_key(const StringName &p_action) const;
	Error save_bindings(const String &p_path) const;
	Error load_bindings(const String &p_path);
	void trigger_rumble(int p_device_id, float p_weak, float p_strong, float p_duration_sec);

	HybridInputManager();
	~HybridInputManager();
};

VARIANT_ENUM_CAST(HybridInputManager::InputDeviceType);
VARIANT_ENUM_CAST(HybridInputManager::KeyboardLayout);

// #68: Hot-Swap Localization (es/en/fr/ja) updating texts, font hints & voice locale paths without restart.
class HybridLocalization : public Object {
	GDCLASS(HybridLocalization, Object);

private:
	static inline HybridLocalization *singleton = nullptr;
	String current_locale = "es";
	HashMap<String, Dictionary> locale_tables; // locale -> { key -> text }
	HashMap<String, String> locale_fonts;
	HashMap<String, String> locale_voice_dirs;

protected:
	static void _bind_methods();

public:
	static HybridLocalization *get_singleton() { return singleton; }

	void set_locale(const String &p_locale);
	String get_locale() const { return current_locale; }
	void register_translation(const String &p_locale, const StringName &p_key, const String &p_text);
	void register_locale_table(const String &p_locale, const Dictionary &p_entries);
	void set_locale_font_path(const String &p_locale, const String &p_font_path) { locale_fonts[p_locale] = p_font_path; }
	String get_active_font_path() const { return locale_fonts.has(current_locale) ? locale_fonts[current_locale] : String(); }
	void set_locale_voice_dir(const String &p_locale, const String &p_dir) { locale_voice_dirs[p_locale] = p_dir; }
	String get_active_voice_dir() const { return locale_voice_dirs.has(current_locale) ? locale_voice_dirs[current_locale] : String(); }
	String tr_key(const StringName &p_key, const Dictionary &p_params = Dictionary()) const;

	HybridLocalization();
	~HybridLocalization();
};

// #69: Simplified 1-4 Player Co-op Session over ENetMultiplayerPeer with distance-based Interest Management.
class HybridCoopSession : public Node {
	GDCLASS(HybridCoopSession, Node);

private:
	Ref<MultiplayerPeer> peer;
	bool is_host = false;
	int max_players = 4;
	float interest_radius = 120.0f;
	float cell_size_m = 128.0f;
	HashMap<int, Vector3> peer_positions;
	Vector<int> peer_join_order;
	Dictionary shared_world_state;
	bool dedicated_headless = false;

protected:
	static void _bind_methods();

public:
	Error host_session(int p_port = 27845, int p_max_players = 4);
	Error join_session(const String &p_address = "127.0.0.1", int p_port = 27845);
	void leave_session();
	void poll_session();

	bool is_session_active() const;
	bool is_session_host() const { return is_host; }
	int get_connection_status() const;
	int get_unique_id() const;

	void set_interest_radius(float p_rad) { interest_radius = MAX(10.0f, p_rad); }
	float get_interest_radius() const { return interest_radius; }
	void set_cell_size(float p_size) { cell_size_m = MAX(16.0f, p_size); }
	float get_cell_size() const { return cell_size_m; }
	void update_peer_position(int p_peer_id, const Vector3 &p_pos);
	Vector2i get_peer_cell(int p_peer_id) const;
	PackedInt32Array get_peers_in_interest_radius(int p_observer_peer_id, float p_radius_override = -1.0f) const;
	PackedInt32Array get_peers_in_active_cells(int p_observer_peer_id, int p_cell_radius = 1) const;

	// T078: Co-op Host Migration preserving shared world & quest state.
	void register_peer_member(int p_peer_id);
	void set_shared_world_state(const Dictionary &p_state) { shared_world_state = p_state.duplicate(true); }
	Dictionary get_shared_world_state() const { return shared_world_state; }
	Dictionary migrate_host(int p_disconnected_host_id = 1);

	// T079: Headless Dedicated Server mode (--hybrid-dedicated).
	static bool is_dedicated_server_cli_enabled();
	Dictionary start_dedicated_server(int p_port = 27845, int p_max_players = 8);
	bool is_dedicated_headless() const { return dedicated_headless; }

	HybridCoopSession() = default;
	~HybridCoopSession();
};
