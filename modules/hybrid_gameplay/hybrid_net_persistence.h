/**************************************************************************/
/*  hybrid_net_persistence.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// T071: Client-side prediction input buffer + authoritative server reconciliation.
class HybridNetLocomotion : public Node {
	GDCLASS(HybridNetLocomotion, Node);

private:
	struct PredictedInput {
		uint32_t tick = 0;
		Vector3 move_input;
		bool jump = false;
		float dt = 0.016667f;
		Vector3 predicted_pos;
		Vector3 predicted_vel;
	};

	LocalVector<PredictedInput> history;
	Vector3 current_pos;
	Vector3 current_vel;
	float move_speed = 6.0f;
	float gravity = 20.0f;
	float jump_speed = 7.5f;
	float reconciliation_tolerance = 0.02f;
	int max_history = 128;

	void _simulate_step(const Vector3 &p_input, bool p_jump, float p_dt, Vector3 &r_pos, Vector3 &r_vel) const;

protected:
	static void _bind_methods();

public:
	void reset_state(const Vector3 &p_pos, const Vector3 &p_vel = Vector3());
	void set_move_speed(float p_speed) { move_speed = MAX(0.1f, p_speed); }
	float get_move_speed() const { return move_speed; }

	Vector3 predict_tick(uint32_t p_tick, const Vector3 &p_move_input, bool p_jump, float p_dt);
	Dictionary reconcile_server_state(uint32_t p_authoritative_tick, const Vector3 &p_server_pos, const Vector3 &p_server_vel);
	Vector3 get_predicted_position() const { return current_pos; }
	Vector3 get_predicted_velocity() const { return current_vel; }
	int get_buffered_input_count() const { return int(history.size()); }

	HybridNetLocomotion() = default;
};

// T072: Snapshot interpolation & server-side lag-compensated combat hit validation.
class HybridNetCombat : public Node {
	GDCLASS(HybridNetCombat, Node);

private:
	struct HurtboxSnapshot {
		double timestamp_ms = 0.0;
		Vector3 center;
		float radius = 0.6f;
	};

	HashMap<int, LocalVector<HurtboxSnapshot>> entity_history;
	double max_rewind_ms = 250.0;
	int max_snapshots_per_entity = 64;

protected:
	static void _bind_methods();

public:
	void set_max_rewind_ms(double p_ms) { max_rewind_ms = CLAMP(p_ms, 10.0, 1000.0); }
	double get_max_rewind_ms() const { return max_rewind_ms; }

	void clear_history();
	void record_hurtbox_snapshot(int p_entity_id, double p_timestamp_ms, const Vector3 &p_center, float p_radius = 0.6f);
	Dictionary interpolate_entity(int p_entity_id, double p_render_time_ms) const;
	Dictionary validate_lag_compensated_hit(int p_entity_id, const Vector3 &p_shot_origin, const Vector3 &p_shot_dir, float p_max_range, double p_client_shot_time_ms, double p_server_now_ms) const;

	HybridNetCombat() = default;
};

// T073: Bit-level delta compression & smallest-three quaternion packing (60-80% bandwidth reduction).
class HybridBitPacker : public RefCounted {
	GDCLASS(HybridBitPacker, RefCounted);

private:
	PackedByteArray buffer;
	int write_bit_pos = 0;
	int read_bit_pos = 0;

public:
	void reset();
	void load_bytes(const PackedByteArray &p_bytes);
	PackedByteArray get_bytes() const;
	int get_bit_count() const { return write_bit_pos; }
	int get_byte_count() const { return (write_bit_pos + 7) / 8; }

	void write_bits(uint32_t p_value, int p_bits);
	uint32_t read_bits(int p_bits);
	void write_bool(bool p_v) { write_bits(p_v ? 1u : 0u, 1); }
	bool read_bool() { return read_bits(1) != 0; }

	void write_quantized_vector3(const Vector3 &p_v, const Vector3 &p_min, const Vector3 &p_max, int p_bits_per_axis = 12);
	Vector3 read_quantized_vector3(const Vector3 &p_min, const Vector3 &p_max, int p_bits_per_axis = 12);

	void write_quat_smallest_three(const Quaternion &p_q, int p_bits_per_comp = 10);
	Quaternion read_quat_smallest_three(int p_bits_per_comp = 10);

	static PackedByteArray pack_entity_delta(const Dictionary &p_baseline, const Dictionary &p_current);
	static Dictionary unpack_entity_delta(const Dictionary &p_baseline, const PackedByteArray &p_packet);

protected:
	static void _bind_methods();

public:
	HybridBitPacker() = default;
};

// T075: NAT Punchthrough / Relay Transport Abstraction (ENet Direct, STUN/Relay, Steam, EOS).
class HybridNetTransport : public RefCounted {
	GDCLASS(HybridNetTransport, RefCounted);

public:
	enum TransportMode {
		TRANSPORT_ENET_DIRECT = 0,
		TRANSPORT_STUN_RELAY = 1,
		TRANSPORT_STEAM_RELAY = 2,
		TRANSPORT_EOS_RELAY = 3,
	};

private:
	TransportMode mode = TRANSPORT_ENET_DIRECT;
	String relay_endpoint;
	String room_code;
	HashMap<StringName, Dictionary> registered_backends;

protected:
	static void _bind_methods();

public:
	void configure_transport(TransportMode p_mode, const String &p_relay_endpoint = String(), const String &p_room_code = String());
	TransportMode get_transport_mode() const { return mode; }
	void register_relay_backend(const StringName &p_name, const Dictionary &p_config);
	PackedStringArray get_registered_backends() const;
	Dictionary perform_nat_handshake(int p_local_peer_id, int p_remote_peer_id) const;

	HybridNetTransport();
};

VARIANT_ENUM_CAST(HybridNetTransport::TransportMode);

// T076: Compact Incremental World Delta Save (chests, bosses, destructibles, inventory) in a few KB.
class HybridWorldDeltaSave : public RefCounted {
	GDCLASS(HybridWorldDeltaSave, RefCounted);

private:
	Dictionary deltas; // category -> { key -> variant }
	int last_saved_bytes = 0;

protected:
	static void _bind_methods();

public:
	void clear();
	void set_world_delta(const StringName &p_category, const StringName &p_key, const Variant &p_value);
	Variant get_world_delta(const StringName &p_category, const StringName &p_key, const Variant &p_default = Variant()) const;
	void mark_chest_opened(const StringName &p_chest_id) { set_world_delta(SNAME("chests"), p_chest_id, true); }
	void mark_boss_defeated(const StringName &p_boss_id) { set_world_delta(SNAME("bosses"), p_boss_id, true); }
	void mark_destructible_broken(const StringName &p_obj_id) { set_world_delta(SNAME("destructibles"), p_obj_id, true); }
	int get_delta_count() const;
	int get_last_saved_bytes() const { return last_saved_bytes; }

	Error save_delta_file(const String &p_path);
	Error load_delta_file(const String &p_path);

	HybridWorldDeltaSave() = default;
};

// T077: Atomic Transactional Binary Key-Value Persistence Store for 10,000+ world objects.
class HybridWorldDB : public RefCounted {
	GDCLASS(HybridWorldDB, RefCounted);

private:
	String db_path;
	bool opened = false;
	bool in_transaction = false;
	HashMap<String, Variant> store;
	HashMap<String, Variant> pending_puts;
	LocalVector<String> pending_erases;

	Error _flush_atomic();

protected:
	static void _bind_methods();

public:
	Error open(const String &p_path);
	void close();
	bool is_open() const { return opened; }

	void begin_transaction();
	Error commit_transaction();
	void rollback_transaction();

	void put(const String &p_key, const Variant &p_value);
	Variant get_value(const String &p_key, const Variant &p_default = Variant()) const;
	bool has_key(const String &p_key) const;
	bool erase(const String &p_key);
	int get_key_count() const { return store.size(); }

	HybridWorldDB() = default;
};

// T080: Compact Binary Match Replay Recorder & Variable-Speed Playback.
class HybridMatchReplay : public RefCounted {
	GDCLASS(HybridMatchReplay, RefCounted);

private:
	struct ReplayInputFrame {
		uint32_t tick = 0;
		int peer_id = 1;
		Vector3 move_input;
		uint32_t buttons = 0;
	};

	struct ReplayKeyframe {
		uint32_t tick = 0;
		Dictionary state;
	};

	bool recording = false;
	float tick_rate = 60.0f;
	float playback_speed = 1.0f;
	double playback_time_sec = 0.0;
	int playback_cursor = 0;

	LocalVector<ReplayInputFrame> input_frames;
	LocalVector<ReplayKeyframe> keyframes;

protected:
	static void _bind_methods();

public:
	void start_recording(float p_tick_rate = 60.0f);
	void stop_recording() { recording = false; }
	bool is_recording() const { return recording; }

	void record_input(uint32_t p_tick, int p_peer_id, const Vector3 &p_move_input, uint32_t p_buttons = 0);
	void record_snapshot(uint32_t p_tick, const Dictionary &p_state);

	Error save_replay(const String &p_path) const;
	Error load_replay(const String &p_path);

	void reset_playback();
	void set_playback_speed(float p_speed) { playback_speed = CLAMP(p_speed, 0.1f, 8.0f); }
	float get_playback_speed() const { return playback_speed; }
	Dictionary step_playback(float p_delta);

	int get_input_frame_count() const { return int(input_frames.size()); }
	int get_keyframe_count() const { return int(keyframes.size()); }

	HybridMatchReplay() = default;
};
