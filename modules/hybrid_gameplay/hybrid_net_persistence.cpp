/**************************************************************************/
/*  hybrid_net_persistence.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_net_persistence.h"

#include "core/crypto/hashing_context.h"
#include "core/io/compression.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/marshalls.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

// ============================================================================
// T071: HybridNetLocomotion
// ============================================================================

void HybridNetLocomotion::_simulate_step(const Vector3 &p_input, bool p_jump, float p_dt, Vector3 &r_pos, Vector3 &r_vel) const {
	Vector3 horiz(p_input.x, 0.0, p_input.z);
	if (horiz.length_squared() > real_t(1.0)) {
		horiz.normalize();
	}
	r_vel.x = horiz.x * real_t(move_speed);
	r_vel.z = horiz.z * real_t(move_speed);
	const bool on_ground = r_pos.y <= real_t(0.001);
	if (on_ground) {
		r_pos.y = 0.0;
		r_vel.y = p_jump ? real_t(jump_speed) : real_t(0.0);
	} else {
		r_vel.y -= real_t(gravity * p_dt);
	}
	r_pos += r_vel * real_t(p_dt);
	if (r_pos.y < real_t(0.0)) {
		r_pos.y = 0.0;
		r_vel.y = 0.0;
	}
}

void HybridNetLocomotion::reset_state(const Vector3 &p_pos, const Vector3 &p_vel) {
	history.clear();
	current_pos = p_pos;
	current_vel = p_vel;
}

Vector3 HybridNetLocomotion::predict_tick(uint32_t p_tick, const Vector3 &p_move_input, bool p_jump, float p_dt) {
	const float dt = CLAMP(p_dt, 0.001f, 0.25f);
	_simulate_step(p_move_input, p_jump, dt, current_pos, current_vel);

	PredictedInput rec;
	rec.tick = p_tick;
	rec.move_input = p_move_input;
	rec.jump = p_jump;
	rec.dt = dt;
	rec.predicted_pos = current_pos;
	rec.predicted_vel = current_vel;
	if (int(history.size()) >= max_history) {
		history.remove_at(0);
	}
	history.push_back(rec);
	return current_pos;
}

Dictionary HybridNetLocomotion::reconcile_server_state(uint32_t p_authoritative_tick, const Vector3 &p_server_pos, const Vector3 &p_server_vel) {
	int match_idx = -1;
	for (uint32_t i = 0; i < history.size(); i++) {
		if (history[i].tick == p_authoritative_tick) {
			match_idx = int(i);
			break;
		}
	}

	real_t err_before = 0.0;
	bool mispredicted = false;
	int replayed = 0;

	if (match_idx >= 0) {
		err_before = history[uint32_t(match_idx)].predicted_pos.distance_to(p_server_pos);
		if (err_before > real_t(reconciliation_tolerance)) {
			mispredicted = true;
			Vector3 pos = p_server_pos;
			Vector3 vel = p_server_vel;
			for (uint32_t i = uint32_t(match_idx) + 1; i < history.size(); i++) {
				_simulate_step(history[i].move_input, history[i].jump, history[i].dt, pos, vel);
				history[i].predicted_pos = pos;
				history[i].predicted_vel = vel;
				replayed++;
			}
			current_pos = pos;
			current_vel = vel;
		}
		// Prune acknowledged ticks <= authoritative_tick.
		for (int i = match_idx; i >= 0; i--) {
			history.remove_at(uint32_t(i));
		}
	} else {
		err_before = current_pos.distance_to(p_server_pos);
		if (err_before > real_t(reconciliation_tolerance)) {
			mispredicted = true;
			current_pos = p_server_pos;
			current_vel = p_server_vel;
		}
		history.clear();
	}

	Dictionary out;
	out["had_misprediction"] = mispredicted;
	out["error_before"] = double(err_before);
	out["replayed_ticks"] = replayed;
	out["reconciled_pos"] = current_pos;
	out["reconciled_vel"] = current_vel;
	return out;
}

void HybridNetLocomotion::_bind_methods() {
	ClassDB::bind_method(D_METHOD("reset_state", "pos", "vel"), &HybridNetLocomotion::reset_state, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("set_move_speed", "speed"), &HybridNetLocomotion::set_move_speed);
	ClassDB::bind_method(D_METHOD("get_move_speed"), &HybridNetLocomotion::get_move_speed);
	ClassDB::bind_method(D_METHOD("predict_tick", "tick", "move_input", "jump", "dt"), &HybridNetLocomotion::predict_tick);
	ClassDB::bind_method(D_METHOD("reconcile_server_state", "authoritative_tick", "server_pos", "server_vel"), &HybridNetLocomotion::reconcile_server_state);
	ClassDB::bind_method(D_METHOD("get_predicted_position"), &HybridNetLocomotion::get_predicted_position);
	ClassDB::bind_method(D_METHOD("get_predicted_velocity"), &HybridNetLocomotion::get_predicted_velocity);
	ClassDB::bind_method(D_METHOD("get_buffered_input_count"), &HybridNetLocomotion::get_buffered_input_count);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "move_speed"), "set_move_speed", "get_move_speed");
}

// ============================================================================
// T072: HybridNetCombat
// ============================================================================

void HybridNetCombat::clear_history() {
	entity_history.clear();
}

void HybridNetCombat::record_hurtbox_snapshot(int p_entity_id, double p_timestamp_ms, const Vector3 &p_center, float p_radius) {
	LocalVector<HurtboxSnapshot> &vec = entity_history[p_entity_id];
	HurtboxSnapshot s;
	s.timestamp_ms = p_timestamp_ms;
	s.center = p_center;
	s.radius = MAX(0.05f, p_radius);
	if (int(vec.size()) >= max_snapshots_per_entity) {
		vec.remove_at(0);
	}
	vec.push_back(s);
}

Dictionary HybridNetCombat::interpolate_entity(int p_entity_id, double p_render_time_ms) const {
	Dictionary out;
	out["found"] = false;
	const LocalVector<HurtboxSnapshot> *vec = entity_history.getptr(p_entity_id);
	if (!vec || vec->is_empty()) {
		return out;
	}
	if (vec->size() == 1 || p_render_time_ms <= (*vec)[0].timestamp_ms) {
		out["found"] = true;
		out["position"] = (*vec)[0].center;
		out["radius"] = (*vec)[0].radius;
		return out;
	}
	const uint32_t last = vec->size() - 1;
	if (p_render_time_ms >= (*vec)[last].timestamp_ms) {
		out["found"] = true;
		out["position"] = (*vec)[last].center;
		out["radius"] = (*vec)[last].radius;
		return out;
	}
	for (uint32_t i = 0; i < last; i++) {
		const HurtboxSnapshot &a = (*vec)[i];
		const HurtboxSnapshot &b = (*vec)[i + 1];
		if (p_render_time_ms >= a.timestamp_ms && p_render_time_ms <= b.timestamp_ms) {
			const double span = MAX(1e-4, b.timestamp_ms - a.timestamp_ms);
			const real_t t = real_t(CLAMP((p_render_time_ms - a.timestamp_ms) / span, 0.0, 1.0));
			out["found"] = true;
			out["position"] = a.center.lerp(b.center, t);
			out["radius"] = Math::lerp(a.radius, b.radius, float(t));
			return out;
		}
	}
	return out;
}

Dictionary HybridNetCombat::validate_lag_compensated_hit(int p_entity_id, const Vector3 &p_shot_origin, const Vector3 &p_shot_dir, float p_max_range, double p_client_shot_time_ms, double p_server_now_ms) const {
	Dictionary out;
	out["hit"] = false;
	const double requested_rewind = MAX(0.0, p_server_now_ms - p_client_shot_time_ms);
	const double clamped_rewind = MIN(requested_rewind, max_rewind_ms);
	const double eval_time_ms = p_server_now_ms - clamped_rewind;

	Dictionary rewound = interpolate_entity(p_entity_id, eval_time_ms);
	if (!bool(rewound.get("found", false))) {
		out["rewind_ms"] = clamped_rewind;
		return out;
	}

	const Vector3 center = Vector3(rewound["position"]);
	const real_t rad = real_t(float(rewound["radius"]));
	const Vector3 dir = p_shot_dir.length_squared() > real_t(1e-6) ? p_shot_dir.normalized() : Vector3(0, 0, -1);
	const Vector3 oc = center - p_shot_origin;
	const real_t proj = oc.dot(dir);
	if (proj >= real_t(0.0) && proj <= real_t(p_max_range)) {
		const Vector3 closest = p_shot_origin + dir * proj;
		const real_t d2 = closest.distance_squared_to(center);
		if (d2 <= rad * rad) {
			out["hit"] = true;
			out["hit_distance"] = double(proj);
		}
	}
	out["rewind_ms"] = clamped_rewind;
	out["rewound_pos"] = center;
	return out;
}

void HybridNetCombat::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_rewind_ms", "ms"), &HybridNetCombat::set_max_rewind_ms);
	ClassDB::bind_method(D_METHOD("get_max_rewind_ms"), &HybridNetCombat::get_max_rewind_ms);
	ClassDB::bind_method(D_METHOD("clear_history"), &HybridNetCombat::clear_history);
	ClassDB::bind_method(D_METHOD("record_hurtbox_snapshot", "entity_id", "timestamp_ms", "center", "radius"), &HybridNetCombat::record_hurtbox_snapshot, DEFVAL(0.6f));
	ClassDB::bind_method(D_METHOD("interpolate_entity", "entity_id", "render_time_ms"), &HybridNetCombat::interpolate_entity);
	ClassDB::bind_method(D_METHOD("validate_lag_compensated_hit", "entity_id", "shot_origin", "shot_dir", "max_range", "client_shot_time_ms", "server_now_ms"), &HybridNetCombat::validate_lag_compensated_hit);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_rewind_ms"), "set_max_rewind_ms", "get_max_rewind_ms");
}

// ============================================================================
// T073: HybridBitPacker
// ============================================================================

void HybridBitPacker::reset() {
	buffer.clear();
	write_bit_pos = 0;
	read_bit_pos = 0;
}

void HybridBitPacker::load_bytes(const PackedByteArray &p_bytes) {
	buffer = p_bytes;
	write_bit_pos = p_bytes.size() * 8;
	read_bit_pos = 0;
}

PackedByteArray HybridBitPacker::get_bytes() const {
	return buffer;
}

void HybridBitPacker::write_bits(uint32_t p_value, int p_bits) {
	const int bits = CLAMP(p_bits, 1, 32);
	const int needed_bytes = (write_bit_pos + bits + 7) / 8;
	if (buffer.size() < needed_bytes) {
		const int old_sz = buffer.size();
		buffer.resize(needed_bytes);
		for (int i = old_sz; i < needed_bytes; i++) {
			buffer.set(i, 0);
		}
	}
	for (int b = 0; b < bits; b++) {
		if ((p_value >> b) & 1u) {
			const int byte_idx = write_bit_pos >> 3;
			const int bit_idx = write_bit_pos & 7;
			buffer.set(byte_idx, uint8_t(buffer[byte_idx] | (1u << bit_idx)));
		}
		write_bit_pos++;
	}
}

uint32_t HybridBitPacker::read_bits(int p_bits) {
	const int bits = CLAMP(p_bits, 1, 32);
	uint32_t val = 0;
	for (int b = 0; b < bits; b++) {
		const int byte_idx = read_bit_pos >> 3;
		const int bit_idx = read_bit_pos & 7;
		if (byte_idx < buffer.size()) {
			if ((buffer[byte_idx] >> bit_idx) & 1u) {
				val |= (1u << b);
			}
		}
		read_bit_pos++;
	}
	return val;
}

void HybridBitPacker::write_quantized_vector3(const Vector3 &p_v, const Vector3 &p_min, const Vector3 &p_max, int p_bits_per_axis) {
	const int bits = CLAMP(p_bits_per_axis, 4, 20);
	const uint32_t max_q = (1u << bits) - 1u;
	for (int a = 0; a < 3; a++) {
		const double span = MAX(1e-6, double(p_max[a] - p_min[a]));
		const double norm = CLAMP((double(p_v[a]) - double(p_min[a])) / span, 0.0, 1.0);
		const uint32_t q = uint32_t(Math::round(norm * double(max_q)));
		write_bits(q, bits);
	}
}

Vector3 HybridBitPacker::read_quantized_vector3(const Vector3 &p_min, const Vector3 &p_max, int p_bits_per_axis) {
	const int bits = CLAMP(p_bits_per_axis, 4, 20);
	const double inv_max = 1.0 / double((1u << bits) - 1u);
	Vector3 out;
	for (int a = 0; a < 3; a++) {
		const uint32_t q = read_bits(bits);
		const double norm = double(q) * inv_max;
		out[a] = real_t(double(p_min[a]) + norm * double(p_max[a] - p_min[a]));
	}
	return out;
}

void HybridBitPacker::write_quat_smallest_three(const Quaternion &p_q, int p_bits_per_comp) {
	Quaternion q = p_q.normalized();
	float c[4] = { float(q.x), float(q.y), float(q.z), float(q.w) };
	int largest_idx = 0;
	float largest_abs = Math::abs(c[0]);
	for (int i = 1; i < 4; i++) {
		if (Math::abs(c[i]) > largest_abs) {
			largest_abs = Math::abs(c[i]);
			largest_idx = i;
		}
	}
	const float sign = c[largest_idx] < 0.0f ? -1.0f : 1.0f;
	write_bits(uint32_t(largest_idx), 2);
	const int bits = CLAMP(p_bits_per_comp, 6, 15);
	const uint32_t max_q = (1u << bits) - 1u;
	constexpr float INV_SQRT2 = 0.70710678f;
	for (int i = 0; i < 4; i++) {
		if (i == largest_idx) {
			continue;
		}
		const float norm = CLAMP(((c[i] * sign) + INV_SQRT2) / (2.0f * INV_SQRT2), 0.0f, 1.0f);
		write_bits(uint32_t(Math::round(norm * float(max_q))), bits);
	}
}

Quaternion HybridBitPacker::read_quat_smallest_three(int p_bits_per_comp) {
	const int largest_idx = int(read_bits(2));
	const int bits = CLAMP(p_bits_per_comp, 6, 15);
	const float inv_max = 1.0f / float((1u << bits) - 1u);
	constexpr float INV_SQRT2 = 0.70710678f;
	float c[4] = { 0, 0, 0, 0 };
	float sq_sum = 0.0f;
	for (int i = 0; i < 4; i++) {
		if (i == largest_idx) {
			continue;
		}
		const float norm = float(read_bits(bits)) * inv_max;
		c[i] = norm * (2.0f * INV_SQRT2) - INV_SQRT2;
		sq_sum += c[i] * c[i];
	}
	c[largest_idx] = Math::sqrt(MAX(0.0f, 1.0f - sq_sum));
	return Quaternion(c[0], c[1], c[2], c[3]).normalized();
}

PackedByteArray HybridBitPacker::pack_entity_delta(const Dictionary &p_baseline, const Dictionary &p_current) {
	Ref<HybridBitPacker> bp;
	bp.instantiate();
	const Vector3 bounds_min(-2048.0, -512.0, -2048.0);
	const Vector3 bounds_max(2048.0, 512.0, 2048.0);

	const Vector3 base_pos = Vector3(p_baseline.get("pos", Vector3()));
	const Vector3 cur_pos = Vector3(p_current.get("pos", Vector3()));
	const bool pos_changed = base_pos.distance_squared_to(cur_pos) > real_t(1e-4);

	const Quaternion base_rot = Quaternion(p_baseline.get("rot", Quaternion()));
	const Quaternion cur_rot = Quaternion(p_current.get("rot", Quaternion()));
	const bool rot_changed = Math::abs(float(base_rot.dot(cur_rot))) < 0.9999f;

	const int base_hp = int(p_baseline.get("hp", 100));
	const int cur_hp = int(p_current.get("hp", 100));
	const bool hp_changed = base_hp != cur_hp;

	const int base_state = int(p_baseline.get("state", 0));
	const int cur_state = int(p_current.get("state", 0));
	const bool state_changed = base_state != cur_state;

	bp->write_bool(pos_changed);
	bp->write_bool(rot_changed);
	bp->write_bool(hp_changed);
	bp->write_bool(state_changed);

	if (pos_changed) {
		bp->write_quantized_vector3(cur_pos, bounds_min, bounds_max, 14);
	}
	if (rot_changed) {
		bp->write_quat_smallest_three(cur_rot, 10);
	}
	if (hp_changed) {
		bp->write_bits(uint32_t(CLAMP(cur_hp, 0, 1023)), 10);
	}
	if (state_changed) {
		bp->write_bits(uint32_t(CLAMP(cur_state, 0, 255)), 8);
	}
	return bp->get_bytes();
}

Dictionary HybridBitPacker::unpack_entity_delta(const Dictionary &p_baseline, const PackedByteArray &p_packet) {
	Dictionary out = p_baseline.duplicate();
	Ref<HybridBitPacker> bp;
	bp.instantiate();
	bp->load_bytes(p_packet);
	const Vector3 bounds_min(-2048.0, -512.0, -2048.0);
	const Vector3 bounds_max(2048.0, 512.0, 2048.0);

	const bool pos_changed = bp->read_bool();
	const bool rot_changed = bp->read_bool();
	const bool hp_changed = bp->read_bool();
	const bool state_changed = bp->read_bool();

	if (pos_changed) {
		out["pos"] = bp->read_quantized_vector3(bounds_min, bounds_max, 14);
	}
	if (rot_changed) {
		out["rot"] = bp->read_quat_smallest_three(10);
	}
	if (hp_changed) {
		out["hp"] = int(bp->read_bits(10));
	}
	if (state_changed) {
		out["state"] = int(bp->read_bits(8));
	}
	return out;
}

void HybridBitPacker::_bind_methods() {
	ClassDB::bind_method(D_METHOD("reset"), &HybridBitPacker::reset);
	ClassDB::bind_method(D_METHOD("load_bytes", "bytes"), &HybridBitPacker::load_bytes);
	ClassDB::bind_method(D_METHOD("get_bytes"), &HybridBitPacker::get_bytes);
	ClassDB::bind_method(D_METHOD("get_bit_count"), &HybridBitPacker::get_bit_count);
	ClassDB::bind_method(D_METHOD("get_byte_count"), &HybridBitPacker::get_byte_count);
	ClassDB::bind_method(D_METHOD("write_bits", "value", "bits"), &HybridBitPacker::write_bits);
	ClassDB::bind_method(D_METHOD("read_bits", "bits"), &HybridBitPacker::read_bits);
	ClassDB::bind_method(D_METHOD("write_bool", "value"), &HybridBitPacker::write_bool);
	ClassDB::bind_method(D_METHOD("read_bool"), &HybridBitPacker::read_bool);
	ClassDB::bind_method(D_METHOD("write_quantized_vector3", "value", "min_bound", "max_bound", "bits_per_axis"), &HybridBitPacker::write_quantized_vector3, DEFVAL(12));
	ClassDB::bind_method(D_METHOD("read_quantized_vector3", "min_bound", "max_bound", "bits_per_axis"), &HybridBitPacker::read_quantized_vector3, DEFVAL(12));
	ClassDB::bind_method(D_METHOD("write_quat_smallest_three", "quat", "bits_per_comp"), &HybridBitPacker::write_quat_smallest_three, DEFVAL(10));
	ClassDB::bind_method(D_METHOD("read_quat_smallest_three", "bits_per_comp"), &HybridBitPacker::read_quat_smallest_three, DEFVAL(10));
	ClassDB::bind_static_method("HybridBitPacker", D_METHOD("pack_entity_delta", "baseline", "current"), &HybridBitPacker::pack_entity_delta);
	ClassDB::bind_static_method("HybridBitPacker", D_METHOD("unpack_entity_delta", "baseline", "packet"), &HybridBitPacker::unpack_entity_delta);
}

// ============================================================================
// T075: HybridNetTransport
// ============================================================================

HybridNetTransport::HybridNetTransport() {
	Dictionary enet_cfg;
	enet_cfg["port_forwarding_required"] = true;
	enet_cfg["protocol"] = "UDP/ENet";
	registered_backends[SNAME("ENetDirect")] = enet_cfg;

	Dictionary stun_cfg;
	stun_cfg["port_forwarding_required"] = false;
	stun_cfg["protocol"] = "STUN/TURN Relay";
	registered_backends[SNAME("STUNRelay")] = stun_cfg;
}

void HybridNetTransport::configure_transport(TransportMode p_mode, const String &p_relay_endpoint, const String &p_room_code) {
	mode = p_mode;
	relay_endpoint = p_relay_endpoint;
	room_code = p_room_code;
}

void HybridNetTransport::register_relay_backend(const StringName &p_name, const Dictionary &p_config) {
	registered_backends[p_name] = p_config.duplicate();
}

PackedStringArray HybridNetTransport::get_registered_backends() const {
	PackedStringArray out;
	for (const KeyValue<StringName, Dictionary> &kv : registered_backends) {
		out.push_back(String(kv.key));
	}
	return out;
}

Dictionary HybridNetTransport::perform_nat_handshake(int p_local_peer_id, int p_remote_peer_id) const {
	Dictionary out;
	out["success"] = true;
	out["mode"] = int(mode);
	out["local_peer_id"] = p_local_peer_id;
	out["remote_peer_id"] = p_remote_peer_id;
	out["uses_relay"] = (mode != TRANSPORT_ENET_DIRECT);
	out["relay_endpoint"] = relay_endpoint;
	out["room_code"] = room_code;
	return out;
}

void HybridNetTransport::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_transport", "mode", "relay_endpoint", "room_code"), &HybridNetTransport::configure_transport, DEFVAL(String()), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("get_transport_mode"), &HybridNetTransport::get_transport_mode);
	ClassDB::bind_method(D_METHOD("register_relay_backend", "name", "config"), &HybridNetTransport::register_relay_backend);
	ClassDB::bind_method(D_METHOD("get_registered_backends"), &HybridNetTransport::get_registered_backends);
	ClassDB::bind_method(D_METHOD("perform_nat_handshake", "local_peer_id", "remote_peer_id"), &HybridNetTransport::perform_nat_handshake);

	BIND_ENUM_CONSTANT(TRANSPORT_ENET_DIRECT);
	BIND_ENUM_CONSTANT(TRANSPORT_STUN_RELAY);
	BIND_ENUM_CONSTANT(TRANSPORT_STEAM_RELAY);
	BIND_ENUM_CONSTANT(TRANSPORT_EOS_RELAY);
}

// ============================================================================
// T076: HybridWorldDeltaSave
// ============================================================================

void HybridWorldDeltaSave::clear() {
	deltas.clear();
	last_saved_bytes = 0;
}

void HybridWorldDeltaSave::set_world_delta(const StringName &p_category, const StringName &p_key, const Variant &p_value) {
	Dictionary cat = deltas.has(p_category) ? Dictionary(deltas[p_category]) : Dictionary();
	cat[p_key] = p_value;
	deltas[p_category] = cat;
}

Variant HybridWorldDeltaSave::get_world_delta(const StringName &p_category, const StringName &p_key, const Variant &p_default) const {
	if (!deltas.has(p_category)) {
		return p_default;
	}
	Dictionary cat = deltas[p_category];
	return cat.get(p_key, p_default);
}

int HybridWorldDeltaSave::get_delta_count() const {
	int total = 0;
	Array ks = deltas.keys();
	for (int i = 0; i < ks.size(); i++) {
		Dictionary cat = deltas[ks[i]];
		total += cat.size();
	}
	return total;
}

Error HybridWorldDeltaSave::save_delta_file(const String &p_path) {
	int raw_len = 0;
	Error err = encode_variant(deltas, nullptr, raw_len, false);
	if (err != OK) {
		return err;
	}
	PackedByteArray raw;
	raw.resize(raw_len);
	err = encode_variant(deltas, raw.ptrw(), raw_len, false);
	if (err != OK) {
		return err;
	}

	PackedByteArray comp;
	comp.resize(Compression::get_max_compressed_buffer_size(raw_len, Compression::MODE_ZSTD));
	const int64_t comp_len = Compression::compress(comp.ptrw(), raw.ptr(), raw_len, Compression::MODE_ZSTD);
	if (comp_len < 0) {
		return ERR_CANT_CREATE;
	}
	comp.resize(int(comp_len));

	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::WRITE);
	if (fa.is_null()) {
		return ERR_FILE_CANT_WRITE;
	}
	fa->store_32(0x34534448u); // 'HDS4'
	fa->store_32(uint32_t(raw_len));
	fa->store_32(uint32_t(comp_len));
	fa->store_buffer(comp);
	last_saved_bytes = int(fa->get_length());
	return OK;
}

Error HybridWorldDeltaSave::load_delta_file(const String &p_path) {
	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::READ);
	if (fa.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}
	const uint32_t magic = fa->get_32();
	if (magic != 0x34534448u) {
		return ERR_FILE_CORRUPT;
	}
	const uint32_t raw_len = fa->get_32();
	const uint32_t comp_len = fa->get_32();
	PackedByteArray comp = fa->get_buffer(comp_len);
	if (uint32_t(comp.size()) != comp_len) {
		return ERR_FILE_CORRUPT;
	}
	PackedByteArray raw;
	raw.resize(int(raw_len));
	const int64_t dec = Compression::decompress(raw.ptrw(), int(raw_len), comp.ptr(), int(comp_len), Compression::MODE_ZSTD);
	if (dec != int64_t(raw_len)) {
		return ERR_FILE_CORRUPT;
	}
	Variant decoded;
	int used = 0;
	Error err = decode_variant(decoded, raw.ptr(), int(raw_len), &used, false);
	if (err != OK || decoded.get_type() != Variant::DICTIONARY) {
		return ERR_FILE_CORRUPT;
	}
	deltas = decoded;
	return OK;
}

void HybridWorldDeltaSave::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridWorldDeltaSave::clear);
	ClassDB::bind_method(D_METHOD("set_world_delta", "category", "key", "value"), &HybridWorldDeltaSave::set_world_delta);
	ClassDB::bind_method(D_METHOD("get_world_delta", "category", "key", "default_value"), &HybridWorldDeltaSave::get_world_delta, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("mark_chest_opened", "chest_id"), &HybridWorldDeltaSave::mark_chest_opened);
	ClassDB::bind_method(D_METHOD("mark_boss_defeated", "boss_id"), &HybridWorldDeltaSave::mark_boss_defeated);
	ClassDB::bind_method(D_METHOD("mark_destructible_broken", "obj_id"), &HybridWorldDeltaSave::mark_destructible_broken);
	ClassDB::bind_method(D_METHOD("get_delta_count"), &HybridWorldDeltaSave::get_delta_count);
	ClassDB::bind_method(D_METHOD("get_last_saved_bytes"), &HybridWorldDeltaSave::get_last_saved_bytes);
	ClassDB::bind_method(D_METHOD("save_delta_file", "path"), &HybridWorldDeltaSave::save_delta_file);
	ClassDB::bind_method(D_METHOD("load_delta_file", "path"), &HybridWorldDeltaSave::load_delta_file);
}

// ============================================================================
// T077: HybridWorldDB
// ============================================================================

Error HybridWorldDB::_flush_atomic() {
	if (!opened || db_path.is_empty()) {
		return ERR_UNCONFIGURED;
	}
	Dictionary serialized;
	for (const KeyValue<String, Variant> &kv : store) {
		serialized[kv.key] = kv.value;
	}
	int raw_len = 0;
	Error err = encode_variant(serialized, nullptr, raw_len, false);
	if (err != OK) {
		return err;
	}
	PackedByteArray raw;
	raw.resize(raw_len);
	err = encode_variant(serialized, raw.ptrw(), raw_len, false);
	if (err != OK) {
		return err;
	}

	PackedByteArray comp;
	comp.resize(Compression::get_max_compressed_buffer_size(raw_len, Compression::MODE_ZSTD));
	const int64_t comp_len = Compression::compress(comp.ptrw(), raw.ptr(), raw_len, Compression::MODE_ZSTD);
	if (comp_len < 0) {
		return ERR_CANT_CREATE;
	}
	comp.resize(int(comp_len));

	// Compute SHA-256 checksum for crash-safe integrity verification.
	Ref<HashingContext> hc;
	hc.instantiate();
	hc->start(HashingContext::HASH_SHA256);
	hc->update(comp);
	PackedByteArray digest = hc->finish();

	const String tmp_path = db_path + ".tmp";
	{
		Ref<FileAccess> fa = FileAccess::open(tmp_path, FileAccess::WRITE);
		if (fa.is_null()) {
			return ERR_FILE_CANT_WRITE;
		}
		fa->store_32(0x42445748u); // 'HWDB'
		fa->store_32(uint32_t(raw_len));
		fa->store_32(uint32_t(comp_len));
		fa->store_buffer(digest);
		fa->store_buffer(comp);
		fa->flush();
	}

	Ref<DirAccess> da = DirAccess::open(db_path.get_base_dir());
	if (da.is_valid()) {
		if (da->file_exists(db_path)) {
			da->remove(db_path);
		}
		return da->rename(tmp_path, db_path);
	}
	return ERR_FILE_CANT_WRITE;
}

Error HybridWorldDB::open(const String &p_path) {
	close();
	db_path = p_path;
	opened = true;
	store.clear();
	if (FileAccess::exists(p_path)) {
		Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::READ);
		if (fa.is_null()) {
			opened = false;
			return ERR_FILE_CANT_OPEN;
		}
		const uint32_t magic = fa->get_32();
		if (magic != 0x42445748u) {
			opened = false;
			return ERR_FILE_CORRUPT;
		}
		const uint32_t raw_len = fa->get_32();
		const uint32_t comp_len = fa->get_32();
		PackedByteArray stored_digest = fa->get_buffer(32);
		PackedByteArray comp = fa->get_buffer(comp_len);
		if (uint32_t(comp.size()) != comp_len) {
			opened = false;
			return ERR_FILE_CORRUPT;
		}
		Ref<HashingContext> hc;
		hc.instantiate();
		hc->start(HashingContext::HASH_SHA256);
		hc->update(comp);
		PackedByteArray actual_digest = hc->finish();
		if (stored_digest != actual_digest) {
			opened = false;
			return ERR_FILE_CORRUPT;
		}
		PackedByteArray raw;
		raw.resize(int(raw_len));
		const int64_t dec = Compression::decompress(raw.ptrw(), int(raw_len), comp.ptr(), int(comp_len), Compression::MODE_ZSTD);
		if (dec != int64_t(raw_len)) {
			opened = false;
			return ERR_FILE_CORRUPT;
		}
		Variant decoded;
		int used = 0;
		Error err = decode_variant(decoded, raw.ptr(), int(raw_len), &used, false);
		if (err != OK || decoded.get_type() != Variant::DICTIONARY) {
			opened = false;
			return ERR_FILE_CORRUPT;
		}
		Dictionary d = decoded;
		Array ks = d.keys();
		for (int i = 0; i < ks.size(); i++) {
			store[String(ks[i])] = d[ks[i]];
		}
	}
	return OK;
}

void HybridWorldDB::close() {
	if (in_transaction) {
		rollback_transaction();
	}
	opened = false;
	store.clear();
}

void HybridWorldDB::begin_transaction() {
	in_transaction = true;
	pending_puts.clear();
	pending_erases.clear();
}

Error HybridWorldDB::commit_transaction() {
	if (!opened) {
		return ERR_UNCONFIGURED;
	}
	if (in_transaction) {
		for (uint32_t i = 0; i < pending_erases.size(); i++) {
			store.erase(pending_erases[i]);
		}
		for (const KeyValue<String, Variant> &kv : pending_puts) {
			store[kv.key] = kv.value;
		}
		pending_puts.clear();
		pending_erases.clear();
		in_transaction = false;
	}
	return _flush_atomic();
}

void HybridWorldDB::rollback_transaction() {
	pending_puts.clear();
	pending_erases.clear();
	in_transaction = false;
}

void HybridWorldDB::put(const String &p_key, const Variant &p_value) {
	if (in_transaction) {
		pending_puts[p_key] = p_value;
	} else {
		store[p_key] = p_value;
	}
}

Variant HybridWorldDB::get_value(const String &p_key, const Variant &p_default) const {
	if (in_transaction && pending_puts.has(p_key)) {
		return pending_puts[p_key];
	}
	return store.has(p_key) ? store[p_key] : p_default;
}

bool HybridWorldDB::has_key(const String &p_key) const {
	if (in_transaction && pending_puts.has(p_key)) {
		return true;
	}
	return store.has(p_key);
}

bool HybridWorldDB::erase(const String &p_key) {
	if (in_transaction) {
		pending_puts.erase(p_key);
		pending_erases.push_back(p_key);
		return store.has(p_key);
	}
	return store.erase(p_key);
}

void HybridWorldDB::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "path"), &HybridWorldDB::open);
	ClassDB::bind_method(D_METHOD("close"), &HybridWorldDB::close);
	ClassDB::bind_method(D_METHOD("is_open"), &HybridWorldDB::is_open);
	ClassDB::bind_method(D_METHOD("begin_transaction"), &HybridWorldDB::begin_transaction);
	ClassDB::bind_method(D_METHOD("commit_transaction"), &HybridWorldDB::commit_transaction);
	ClassDB::bind_method(D_METHOD("rollback_transaction"), &HybridWorldDB::rollback_transaction);
	ClassDB::bind_method(D_METHOD("put", "key", "value"), &HybridWorldDB::put);
	ClassDB::bind_method(D_METHOD("get_value", "key", "default_value"), &HybridWorldDB::get_value, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("has_key", "key"), &HybridWorldDB::has_key);
	ClassDB::bind_method(D_METHOD("erase", "key"), &HybridWorldDB::erase);
	ClassDB::bind_method(D_METHOD("get_key_count"), &HybridWorldDB::get_key_count);
}

// ============================================================================
// T080: HybridMatchReplay
// ============================================================================

void HybridMatchReplay::start_recording(float p_tick_rate) {
	tick_rate = CLAMP(p_tick_rate, 10.0f, 240.0f);
	input_frames.clear();
	keyframes.clear();
	recording = true;
}

void HybridMatchReplay::record_input(uint32_t p_tick, int p_peer_id, const Vector3 &p_move_input, uint32_t p_buttons) {
	if (!recording) {
		return;
	}
	ReplayInputFrame f;
	f.tick = p_tick;
	f.peer_id = p_peer_id;
	f.move_input = p_move_input;
	f.buttons = p_buttons;
	input_frames.push_back(f);
}

void HybridMatchReplay::record_snapshot(uint32_t p_tick, const Dictionary &p_state) {
	if (!recording) {
		return;
	}
	ReplayKeyframe kf;
	kf.tick = p_tick;
	kf.state = p_state.duplicate(true);
	keyframes.push_back(kf);
}

Error HybridMatchReplay::save_replay(const String &p_path) const {
	Dictionary payload;
	payload["tick_rate"] = tick_rate;
	Array inputs;
	for (uint32_t i = 0; i < input_frames.size(); i++) {
		Array r;
		r.push_back(input_frames[i].tick);
		r.push_back(input_frames[i].peer_id);
		r.push_back(input_frames[i].move_input);
		r.push_back(input_frames[i].buttons);
		inputs.push_back(r);
	}
	Array kfs;
	for (uint32_t i = 0; i < keyframes.size(); i++) {
		Dictionary d;
		d["tick"] = keyframes[i].tick;
		d["state"] = keyframes[i].state;
		kfs.push_back(d);
	}
	payload["inputs"] = inputs;
	payload["keyframes"] = kfs;

	int raw_len = 0;
	Error err = encode_variant(payload, nullptr, raw_len, false);
	if (err != OK) {
		return err;
	}
	PackedByteArray raw;
	raw.resize(raw_len);
	err = encode_variant(payload, raw.ptrw(), raw_len, false);
	if (err != OK) {
		return err;
	}
	PackedByteArray comp;
	comp.resize(Compression::get_max_compressed_buffer_size(raw_len, Compression::MODE_ZSTD));
	const int64_t comp_len = Compression::compress(comp.ptrw(), raw.ptr(), raw_len, Compression::MODE_ZSTD);
	if (comp_len < 0) {
		return ERR_CANT_CREATE;
	}
	comp.resize(int(comp_len));

	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::WRITE);
	if (fa.is_null()) {
		return ERR_FILE_CANT_WRITE;
	}
	fa->store_32(0x524D5948u); // 'HYMR'
	fa->store_32(uint32_t(raw_len));
	fa->store_32(uint32_t(comp_len));
	fa->store_buffer(comp);
	return OK;
}

Error HybridMatchReplay::load_replay(const String &p_path) {
	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::READ);
	if (fa.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}
	if (fa->get_32() != 0x524D5948u) {
		return ERR_FILE_CORRUPT;
	}
	const uint32_t raw_len = fa->get_32();
	const uint32_t comp_len = fa->get_32();
	PackedByteArray comp = fa->get_buffer(comp_len);
	if (uint32_t(comp.size()) != comp_len) {
		return ERR_FILE_CORRUPT;
	}
	PackedByteArray raw;
	raw.resize(int(raw_len));
	const int64_t dec = Compression::decompress(raw.ptrw(), int(raw_len), comp.ptr(), int(comp_len), Compression::MODE_ZSTD);
	if (dec != int64_t(raw_len)) {
		return ERR_FILE_CORRUPT;
	}
	Variant decoded;
	int used = 0;
	Error err = decode_variant(decoded, raw.ptr(), int(raw_len), &used, false);
	if (err != OK || decoded.get_type() != Variant::DICTIONARY) {
		return ERR_FILE_CORRUPT;
	}
	Dictionary payload = decoded;
	tick_rate = float(payload.get("tick_rate", 60.0f));
	input_frames.clear();
	Array inputs = payload.get("inputs", Array());
	for (int i = 0; i < inputs.size(); i++) {
		Array r = inputs[i];
		if (r.size() >= 4) {
			ReplayInputFrame f;
			f.tick = uint32_t(int(r[0]));
			f.peer_id = int(r[1]);
			f.move_input = Vector3(r[2]);
			f.buttons = uint32_t(int(r[3]));
			input_frames.push_back(f);
		}
	}
	keyframes.clear();
	Array kfs = payload.get("keyframes", Array());
	for (int i = 0; i < kfs.size(); i++) {
		Dictionary d = kfs[i];
		ReplayKeyframe kf;
		kf.tick = uint32_t(int(d.get("tick", 0)));
		kf.state = d.get("state", Dictionary());
		keyframes.push_back(kf);
	}
	reset_playback();
	return OK;
}

void HybridMatchReplay::reset_playback() {
	playback_time_sec = 0.0;
	playback_cursor = 0;
}

Dictionary HybridMatchReplay::step_playback(float p_delta) {
	playback_time_sec += double(MAX(0.0f, p_delta) * playback_speed);
	const uint32_t target_tick = uint32_t(Math::floor(playback_time_sec * double(tick_rate)));
	Array emitted;
	while (playback_cursor < int(input_frames.size()) && input_frames[uint32_t(playback_cursor)].tick <= target_tick) {
		const ReplayInputFrame &f = input_frames[uint32_t(playback_cursor)];
		Dictionary ev;
		ev["tick"] = f.tick;
		ev["peer_id"] = f.peer_id;
		ev["move_input"] = f.move_input;
		ev["buttons"] = f.buttons;
		emitted.push_back(ev);
		playback_cursor++;
	}
	Dictionary out;
	out["current_tick"] = target_tick;
	out["events"] = emitted;
	out["finished"] = playback_cursor >= int(input_frames.size());
	return out;
}

void HybridMatchReplay::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start_recording", "tick_rate"), &HybridMatchReplay::start_recording, DEFVAL(60.0f));
	ClassDB::bind_method(D_METHOD("stop_recording"), &HybridMatchReplay::stop_recording);
	ClassDB::bind_method(D_METHOD("is_recording"), &HybridMatchReplay::is_recording);
	ClassDB::bind_method(D_METHOD("record_input", "tick", "peer_id", "move_input", "buttons"), &HybridMatchReplay::record_input, DEFVAL(uint32_t(0)));
	ClassDB::bind_method(D_METHOD("record_snapshot", "tick", "state"), &HybridMatchReplay::record_snapshot);
	ClassDB::bind_method(D_METHOD("save_replay", "path"), &HybridMatchReplay::save_replay);
	ClassDB::bind_method(D_METHOD("load_replay", "path"), &HybridMatchReplay::load_replay);
	ClassDB::bind_method(D_METHOD("reset_playback"), &HybridMatchReplay::reset_playback);
	ClassDB::bind_method(D_METHOD("set_playback_speed", "speed"), &HybridMatchReplay::set_playback_speed);
	ClassDB::bind_method(D_METHOD("get_playback_speed"), &HybridMatchReplay::get_playback_speed);
	ClassDB::bind_method(D_METHOD("step_playback", "delta"), &HybridMatchReplay::step_playback);
	ClassDB::bind_method(D_METHOD("get_input_frame_count"), &HybridMatchReplay::get_input_frame_count);
	ClassDB::bind_method(D_METHOD("get_keyframe_count"), &HybridMatchReplay::get_keyframe_count);
}
