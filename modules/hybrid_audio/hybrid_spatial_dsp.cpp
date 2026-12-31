/**************************************************************************/
/*  hybrid_spatial_dsp.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_spatial_dsp.h"

#include "core/io/file_access.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

#include <complex>
#include <vector>

// ============================================================================
// T062: HybridHRTFProcessor
// ============================================================================

Dictionary HybridHRTFProcessor::compute_binaural_params(const Vector3 &p_relative_dir) const {
	Vector3 d = p_relative_dir.length_squared() > real_t(1e-6) ? p_relative_dir.normalized() : Vector3(0, 0, -1);
	// Listener convention: +X = right, +Y = up, -Z = front.
	const float azimuth_sin = CLAMP(float(d.x), -1.0f, 1.0f);
	const float azimuth_rad = Math::asin(azimuth_sin);
	const float elevation_rad = Math::asin(CLAMP(float(d.y), -1.0f, 1.0f));
	const bool is_behind = float(d.z) > 0.0f;

	// Woodworth formula for Interaural Time Difference (ITD).
	const float itd_sec = (head_radius_m / MAX(100.0f, speed_of_sound)) * (azimuth_rad + azimuth_sin);

	// Head-shadow ILD (far ear attenuated up to ~10 dB at 90 degrees).
	const float shadow_db = Math::abs(azimuth_sin) * 10.0f;
	const float gain_l = azimuth_sin >= 0.0f ? Math::db_to_linear(-shadow_db) : 1.0f;
	const float gain_r = azimuth_sin <= 0.0f ? Math::db_to_linear(-shadow_db) : 1.0f;

	// Front/back pinna low-pass cue + elevation notch cue (6-11 kHz).
	const float fb_cutoff_hz = is_behind ? Math::lerp(18000.0f, 5200.0f, CLAMP(float(d.z), 0.0f, 1.0f)) : 19500.0f;
	const float elev_notch_hz = Math::lerp(6200.0f, 10800.0f, CLAMP(elevation_rad / float(Math::PI * 0.5) * 0.5f + 0.5f, 0.0f, 1.0f));

	Dictionary out;
	out["itd_us"] = itd_sec * 1e6f;
	out["left_gain"] = gain_l;
	out["right_gain"] = gain_r;
	out["ild_db"] = (azimuth_sin >= 0.0f ? 1.0f : -1.0f) * shadow_db;
	out["front_back_cutoff_hz"] = fb_cutoff_hz;
	out["elevation_notch_hz"] = elev_notch_hz;
	out["is_behind"] = is_behind;
	out["elevation_deg"] = Math::rad_to_deg(elevation_rad);
	return out;
}

PackedVector2Array HybridHRTFProcessor::process_mono_to_stereo(const PackedFloat32Array &p_mono_samples, const Vector3 &p_relative_dir, float p_sample_rate) const {
	const int n = p_mono_samples.size();
	PackedVector2Array stereo;
	stereo.resize(n);
	if (n == 0) {
		return stereo;
	}
	if (!enabled) {
		for (int i = 0; i < n; i++) {
			const float s = p_mono_samples[i];
			stereo.set(i, Vector2(s, s));
		}
		return stereo;
	}

	Dictionary params = compute_binaural_params(p_relative_dir);
	const float sr = MAX(8000.0f, p_sample_rate);
	const float itd_samples = (float(params["itd_us"]) * 1e-6f) * sr;
	const int delay_l = itd_samples > 0.0f ? int(Math::round(itd_samples)) : 0;
	const int delay_r = itd_samples < 0.0f ? int(Math::round(-itd_samples)) : 0;
	const float gain_l = float(params["left_gain"]);
	const float gain_r = float(params["right_gain"]);
	const float cutoff = float(params["front_back_cutoff_hz"]);
	const float alpha = CLAMP((2.0f * float(Math::PI) * cutoff / sr) / (1.0f + 2.0f * float(Math::PI) * cutoff / sr), 0.05f, 1.0f);

	float flt_l = 0.0f;
	float flt_r = 0.0f;
	for (int i = 0; i < n; i++) {
		const float sl = (i - delay_l >= 0) ? p_mono_samples[i - delay_l] : 0.0f;
		const float sr_in = (i - delay_r >= 0) ? p_mono_samples[i - delay_r] : 0.0f;
		flt_l += alpha * (sl * gain_l - flt_l);
		flt_r += alpha * (sr_in * gain_r - flt_r);
		stereo.set(i, Vector2(flt_l, flt_r));
	}
	return stereo;
}

void HybridHRTFProcessor::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridHRTFProcessor::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridHRTFProcessor::is_enabled);
	ClassDB::bind_method(D_METHOD("compute_binaural_params", "relative_dir"), &HybridHRTFProcessor::compute_binaural_params);
	ClassDB::bind_method(D_METHOD("process_mono_to_stereo", "mono_samples", "relative_dir", "sample_rate"), &HybridHRTFProcessor::process_mono_to_stereo, DEFVAL(48000.0f));
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
}

#ifndef _3D_DISABLED
// ============================================================================
// T063: HybridAcousticPortal3D
// ============================================================================

Dictionary HybridAcousticPortal3D::evaluate_through_portal(const Vector3 &p_listener_pos, const Vector3 &p_source_pos) const {
	const Vector3 portal_pos = is_inside_tree() ? get_global_position() : get_position();
	const real_t d_src_portal = p_source_pos.distance_to(portal_pos);
	const real_t d_portal_list = portal_pos.distance_to(p_listener_pos);
	const real_t path_dist = d_src_portal + d_portal_list;
	const real_t direct_dist = p_source_pos.distance_to(p_listener_pos);

	// Apparent direction bends toward the portal aperture proportionally to path diffraction.
	Vector3 dir_direct = (p_source_pos - p_listener_pos).normalized();
	Vector3 dir_portal = (portal_pos - p_listener_pos).normalized();
	const float bend = CLAMP(float((path_dist - direct_dist) / MAX(real_t(0.5), direct_dist)) + (1.0f - open_amount) * 0.5f, 0.0f, 1.0f);
	Vector3 apparent = dir_direct.lerp(dir_portal, real_t(bend)).normalized();

	// Aperture opening smoothly controls attenuation dB & low-pass cutoff Hz.
	const float area_factor = CLAMP((portal_size.x * portal_size.y) / 2.64f, 0.25f, 1.5f);
	const float transmission = CLAMP(open_amount * MIN(1.0f, area_factor), 0.0f, 1.0f);
	const float att_db = Math::lerp(closed_attenuation_db, 0.0f, transmission);
	const float lp_hz = closed_lowpass_hz * Math::pow(open_lowpass_hz / MAX(1.0f, closed_lowpass_hz), transmission);

	Dictionary out;
	out["portal_position"] = portal_pos;
	out["apparent_direction"] = apparent;
	out["effective_distance"] = double(path_dist);
	out["open_amount"] = open_amount;
	out["transmission"] = transmission;
	out["attenuation_db"] = att_db;
	out["lowpass_hz"] = lp_hz;
	return out;
}

void HybridAcousticPortal3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_open_amount", "open_amount"), &HybridAcousticPortal3D::set_open_amount);
	ClassDB::bind_method(D_METHOD("get_open_amount"), &HybridAcousticPortal3D::get_open_amount);
	ClassDB::bind_method(D_METHOD("set_portal_size", "size"), &HybridAcousticPortal3D::set_portal_size);
	ClassDB::bind_method(D_METHOD("get_portal_size"), &HybridAcousticPortal3D::get_portal_size);
	ClassDB::bind_method(D_METHOD("set_closed_attenuation_db", "db"), &HybridAcousticPortal3D::set_closed_attenuation_db);
	ClassDB::bind_method(D_METHOD("get_closed_attenuation_db"), &HybridAcousticPortal3D::get_closed_attenuation_db);
	ClassDB::bind_method(D_METHOD("evaluate_through_portal", "listener_pos", "source_pos"), &HybridAcousticPortal3D::evaluate_through_portal);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "open_amount", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_open_amount", "get_open_amount");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "portal_size"), "set_portal_size", "get_portal_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "closed_attenuation_db", PROPERTY_HINT_RANGE, "-60.0,0.0,0.5,suffix:dB"), "set_closed_attenuation_db", "get_closed_attenuation_db");
}
#endif

// ============================================================================
// T064: HybridProceduralAudio
// ============================================================================

float HybridProceduralAudio::_next_white() {
	rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
	uint32_t u = uint32_t(rng_state >> 32);
	return (float(u) / 2147483648.0f) - 1.0f;
}

void HybridProceduralAudio::reset_seed(uint64_t p_seed) {
	rng_state = p_seed != 0 ? p_seed : 1337ULL;
	lp_state = 0.0f;
	bp_state = 0.0f;
}

PackedFloat32Array HybridProceduralAudio::synthesize_wind(int p_sample_count, float p_wind_speed_01, float p_sample_rate) {
	const int n = CLAMP(p_sample_count, 1, 262144);
	const float speed = CLAMP(p_wind_speed_01, 0.0f, 1.0f);
	const float sr = MAX(8000.0f, p_sample_rate);
	PackedFloat32Array buf;
	buf.resize(n);
	const float base_fc = Math::lerp(180.0f, 1100.0f, speed);
	for (int i = 0; i < n; i++) {
		const float gust = 0.65f + 0.35f * Math::sin(float(i) * (2.0f * float(Math::PI) * (0.25f + speed * 0.6f) / sr));
		const float fc = base_fc * gust;
		const float f = CLAMP(2.0f * Math::sin(float(Math::PI) * fc / sr), 0.005f, 0.45f);
		const float q = Math::lerp(0.6f, 0.25f, speed);
		const float in_s = _next_white() * (0.15f + 0.65f * speed) * gust;
		const float hp = in_s - lp_state - q * bp_state;
		bp_state += f * hp;
		lp_state += f * bp_state;
		buf.set(i, CLAMP(bp_state * 0.8f, -1.0f, 1.0f));
	}
	return buf;
}

PackedFloat32Array HybridProceduralAudio::synthesize_rain(int p_sample_count, float p_rain_intensity_01, float p_sample_rate) {
	const int n = CLAMP(p_sample_count, 1, 262144);
	const float inten = CLAMP(p_rain_intensity_01, 0.0f, 1.0f);
	const float sr = MAX(8000.0f, p_sample_rate);
	PackedFloat32Array buf;
	buf.resize(n);
	const float alpha = CLAMP(2.0f * float(Math::PI) * 3200.0f / sr, 0.05f, 0.8f);
	const float drop_prob = 0.001f + inten * 0.012f;
	for (int i = 0; i < n; i++) {
		const float w = _next_white();
		lp_state += alpha * (w - lp_state);
		float s = lp_state * (0.08f + 0.35f * inten);
		if (Math::abs(w) > (1.0f - drop_prob)) {
			s += (w >= 0.0f ? 0.45f : -0.45f) * inten;
		}
		buf.set(i, CLAMP(s, -1.0f, 1.0f));
	}
	return buf;
}

PackedFloat32Array HybridProceduralAudio::synthesize_river(int p_sample_count, float p_flow_rate_01, float p_sample_rate) {
	const int n = CLAMP(p_sample_count, 1, 262144);
	const float flow = CLAMP(p_flow_rate_01, 0.0f, 1.0f);
	const float sr = MAX(8000.0f, p_sample_rate);
	PackedFloat32Array buf;
	buf.resize(n);
	const float alpha = CLAMP(2.0f * float(Math::PI) * Math::lerp(420.0f, 1600.0f, flow) / sr, 0.02f, 0.5f);
	for (int i = 0; i < n; i++) {
		const float bubble_mod = 0.75f + 0.25f * Math::sin(float(i) * (2.0f * float(Math::PI) * (3.5f + flow * 9.0f) / sr));
		lp_state += alpha * (_next_white() - lp_state);
		buf.set(i, CLAMP(lp_state * (0.2f + 0.55f * flow) * bubble_mod, -1.0f, 1.0f));
	}
	return buf;
}

void HybridProceduralAudio::_bind_methods() {
	ClassDB::bind_method(D_METHOD("reset_seed", "seed"), &HybridProceduralAudio::reset_seed, DEFVAL(uint64_t(1337)));
	ClassDB::bind_method(D_METHOD("synthesize_wind", "sample_count", "wind_speed_01", "sample_rate"), &HybridProceduralAudio::synthesize_wind, DEFVAL(0.5f), DEFVAL(48000.0f));
	ClassDB::bind_method(D_METHOD("synthesize_rain", "sample_count", "rain_intensity_01", "sample_rate"), &HybridProceduralAudio::synthesize_rain, DEFVAL(0.7f), DEFVAL(48000.0f));
	ClassDB::bind_method(D_METHOD("synthesize_river", "sample_count", "flow_rate_01", "sample_rate"), &HybridProceduralAudio::synthesize_river, DEFVAL(0.6f), DEFVAL(48000.0f));
}

// ============================================================================
// T067: HybridAudioPrebufferCache
// ============================================================================

Error HybridAudioPrebufferCache::prebuffer_file(const String &p_path, int p_max_bytes) {
	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::READ);
	if (fa.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}
	const int64_t to_read = MIN(int64_t(MAX(256, p_max_bytes)), int64_t(fa->get_length()));
	PackedByteArray buf = fa->get_buffer(to_read);
	prebuffer_bytes(p_path, buf);
	return OK;
}

void HybridAudioPrebufferCache::prebuffer_bytes(const String &p_key, const PackedByteArray &p_bytes) {
	if (cache.has(p_key)) {
		total_bytes -= cache[p_key].size();
	}
	cache[p_key] = p_bytes;
	total_bytes += p_bytes.size();
}

PackedByteArray HybridAudioPrebufferCache::get_prebuffered_bytes(const String &p_key) const {
	return cache.has(p_key) ? cache[p_key] : PackedByteArray();
}

void HybridAudioPrebufferCache::clear() {
	cache.clear();
	total_bytes = 0;
}

Dictionary HybridAudioPrebufferCache::get_stats() const {
	Dictionary d;
	d["cached_files"] = cache.size();
	d["total_bytes"] = total_bytes;
	return d;
}

void HybridAudioPrebufferCache::_bind_methods() {
	ClassDB::bind_method(D_METHOD("prebuffer_file", "path", "max_bytes"), &HybridAudioPrebufferCache::prebuffer_file, DEFVAL(65536));
	ClassDB::bind_method(D_METHOD("prebuffer_bytes", "key", "bytes"), &HybridAudioPrebufferCache::prebuffer_bytes);
	ClassDB::bind_method(D_METHOD("has_prebuffer", "key"), &HybridAudioPrebufferCache::has_prebuffer);
	ClassDB::bind_method(D_METHOD("get_prebuffered_bytes", "key"), &HybridAudioPrebufferCache::get_prebuffered_bytes);
	ClassDB::bind_method(D_METHOD("clear"), &HybridAudioPrebufferCache::clear);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridAudioPrebufferCache::get_stats);
}

// ============================================================================
// T068: HybridAudioSnapshot
// ============================================================================

HybridAudioSnapshot::HybridAudioSnapshot() {
	Dictionary combat;
	combat["Music"] = 1.5f;
	combat["SFX"] = 2.0f;
	combat["Ambience"] = -4.0f;
	register_snapshot(SNAME("Combat"), 10, combat);

	Dictionary dialogue;
	dialogue["Music"] = -9.0f;
	dialogue["SFX"] = -6.0f;
	dialogue["Voice"] = 1.0f;
	register_snapshot(SNAME("Dialogue"), 20, dialogue);

	Dictionary underwater;
	underwater["Music"] = -6.0f;
	underwater["SFX"] = -8.0f;
	underwater["Ambience"] = -10.0f;
	register_snapshot(SNAME("Underwater"), 30, underwater);

	Dictionary pause_m;
	pause_m["Music"] = -12.0f;
	pause_m["SFX"] = -24.0f;
	pause_m["Ambience"] = -24.0f;
	register_snapshot(SNAME("Pause"), 50, pause_m);

	Dictionary critical;
	critical["Music"] = -10.0f;
	critical["SFX"] = -3.0f;
	register_snapshot(SNAME("Critical"), 40, critical);
}

void HybridAudioSnapshot::register_snapshot(const StringName &p_name, int p_priority, const Dictionary &p_bus_gains_db) {
	SnapshotDef def;
	def.name = p_name;
	def.priority = p_priority;
	def.bus_gains_db = p_bus_gains_db.duplicate();
	definitions[p_name] = def;
}

bool HybridAudioSnapshot::push_snapshot(const StringName &p_name, float p_fade_sec) {
	const SnapshotDef *def = definitions.getptr(p_name);
	if (!def) {
		return false;
	}
	const float rate = p_fade_sec > 0.005f ? (1.0f / p_fade_sec) : 1000.0f;
	for (uint32_t i = 0; i < stack.size(); i++) {
		if (stack[i].name == p_name) {
			stack[i].target_weight = 1.0f;
			stack[i].fade_rate = rate;
			return true;
		}
	}
	ActiveLayer l;
	l.name = p_name;
	l.priority = def->priority;
	l.weight = p_fade_sec <= 0.005f ? 1.0f : 0.0f;
	l.target_weight = 1.0f;
	l.fade_rate = rate;
	stack.push_back(l);
	step_mix(0.0f);
	return true;
}

bool HybridAudioSnapshot::pop_snapshot(const StringName &p_name, float p_fade_sec) {
	const float rate = p_fade_sec > 0.005f ? (1.0f / p_fade_sec) : 1000.0f;
	for (uint32_t i = 0; i < stack.size(); i++) {
		if (stack[i].name == p_name) {
			stack[i].target_weight = 0.0f;
			stack[i].fade_rate = rate;
			if (p_fade_sec <= 0.005f) {
				stack[i].weight = 0.0f;
			}
			step_mix(0.0f);
			return true;
		}
	}
	return false;
}

void HybridAudioSnapshot::step_mix(float p_delta) {
	const float dt = MAX(0.0f, p_delta);
	for (int i = int(stack.size()) - 1; i >= 0; i--) {
		ActiveLayer &l = stack[uint32_t(i)];
		if (dt > 0.0f) {
			if (l.weight < l.target_weight) {
				l.weight = MIN(l.target_weight, l.weight + l.fade_rate * dt);
			} else if (l.weight > l.target_weight) {
				l.weight = MAX(l.target_weight, l.weight - l.fade_rate * dt);
			}
		}
		if (l.target_weight <= 0.0f && l.weight <= 0.001f) {
			stack.remove_at(uint32_t(i));
		}
	}

	resolved_bus_db.clear();
	// Blend highest-priority layers with smooth weight dominance.
	for (uint32_t i = 0; i < stack.size(); i++) {
		const SnapshotDef *def = definitions.getptr(stack[i].name);
		if (!def) {
			continue;
		}
		const float w = stack[i].weight;
		Array ks = def->bus_gains_db.keys();
		for (int k = 0; k < ks.size(); k++) {
			StringName bus = StringName(String(ks[k]));
			float g = float(def->bus_gains_db[ks[k]]) * w;
			if (!resolved_bus_db.has(bus)) {
				resolved_bus_db[bus] = g;
			} else {
				// Higher priority overrides proportionally; otherwise blend cleanly.
				resolved_bus_db[bus] = Math::lerp(resolved_bus_db[bus], float(def->bus_gains_db[ks[k]]), w);
			}
		}
	}
}

float HybridAudioSnapshot::get_bus_gain_db(const StringName &p_bus_name) const {
	return resolved_bus_db.has(p_bus_name) ? resolved_bus_db[p_bus_name] : 0.0f;
}

StringName HybridAudioSnapshot::get_dominant_snapshot() const {
	int best_prio = -1000000;
	StringName best;
	for (uint32_t i = 0; i < stack.size(); i++) {
		if (stack[i].weight > 0.05f && stack[i].priority >= best_prio) {
			best_prio = stack[i].priority;
			best = stack[i].name;
		}
	}
	return best;
}

void HybridAudioSnapshot::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_snapshot", "name", "priority", "bus_gains_db"), &HybridAudioSnapshot::register_snapshot);
	ClassDB::bind_method(D_METHOD("push_snapshot", "name", "fade_sec"), &HybridAudioSnapshot::push_snapshot, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("pop_snapshot", "name", "fade_sec"), &HybridAudioSnapshot::pop_snapshot, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("step_mix", "delta"), &HybridAudioSnapshot::step_mix);
	ClassDB::bind_method(D_METHOD("get_bus_gain_db", "bus_name"), &HybridAudioSnapshot::get_bus_gain_db);
	ClassDB::bind_method(D_METHOD("get_dominant_snapshot"), &HybridAudioSnapshot::get_dominant_snapshot);
	ClassDB::bind_method(D_METHOD("get_active_count"), &HybridAudioSnapshot::get_active_count);
}

// ============================================================================
// T069 + P056: HybridAudioFFT
// ============================================================================

HybridAudioFFT::HybridAudioFFT() {
	bass_history.resize(32);
	reset_beat_history();
}

void HybridAudioFFT::reset_beat_history() {
	for (uint32_t i = 0; i < bass_history.size(); i++) {
		bass_history[i] = 0.0f;
	}
	history_head = 0;
	history_count = 0;
}

Dictionary HybridAudioFFT::analyze_pcm(const PackedFloat32Array &p_samples, float p_sample_rate) {
	// Choose power-of-two FFT size (up to 1024).
	int n_in = p_samples.size();
	int N = 64;
	while (N * 2 <= n_in && N < 1024) {
		N *= 2;
	}
	std::vector<std::complex<float>> buf;
	buf.resize(size_t(N), std::complex<float>(0.0f, 0.0f));

	double sq_sum = 0.0;
	const int copy_n = MIN(N, n_in);
	for (int i = 0; i < copy_n; i++) {
		const float s = p_samples[i];
		sq_sum += double(s) * double(s);
		const float win = 0.5f * (1.0f - Math::cos(2.0f * float(Math::PI) * float(i) / float(MAX(1, N - 1))));
		buf[size_t(i)] = std::complex<float>(s * win, 0.0f);
	}

	// Iterative Radix-2 Cooley-Tukey FFT.
	for (int i = 1, j = 0; i < N; i++) {
		int bit = N >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			std::swap(buf[size_t(i)], buf[size_t(j)]);
		}
	}
	for (int len = 2; len <= N; len <<= 1) {
		const float ang = -2.0f * float(Math::PI) / float(len);
		const std::complex<float> wlen(Math::cos(ang), Math::sin(ang));
		for (int i = 0; i < N; i += len) {
			std::complex<float> w(1.0f, 0.0f);
			for (int j = 0; j < len / 2; j++) {
				const std::complex<float> u = buf[size_t(i + j)];
				const std::complex<float> v = buf[size_t(i + j + len / 2)] * w;
				buf[size_t(i + j)] = u + v;
				buf[size_t(i + j + len / 2)] = u - v;
				w *= wlen;
			}
		}
	}

	const float sr = MAX(8000.0f, p_sample_rate);
	const float bin_hz = sr / float(N);
	float sub_bass = 0.0f;
	float bass = 0.0f;
	float mid = 0.0f;
	float treble = 0.0f;
	int c_sub = 0, c_bass = 0, c_mid = 0, c_treb = 0;

	const float norm = 2.0f / float(N);
	for (int k = 1; k < N / 2; k++) {
		const float hz = float(k) * bin_hz;
		const float mag = std::abs(buf[size_t(k)]) * norm;
		if (hz < 60.0f) {
			sub_bass += mag;
			c_sub++;
		} else if (hz < 250.0f) {
			bass += mag;
			c_bass++;
		} else if (hz < 2000.0f) {
			mid += mag;
			c_mid++;
		} else if (hz <= 16000.0f) {
			treble += mag;
			c_treb++;
		}
	}
	if (c_sub > 0) {
		sub_bass /= float(c_sub);
	}
	if (c_bass > 0) {
		bass /= float(c_bass);
	}
	if (c_mid > 0) {
		mid /= float(c_mid);
	}
	if (c_treb > 0) {
		treble /= float(c_treb);
	}

	const float bass_energy = sub_bass + bass;
	float avg_hist = 0.0f;
	for (int i = 0; i < history_count; i++) {
		avg_hist += bass_history[uint32_t(i)];
	}
	if (history_count > 0) {
		avg_hist /= float(history_count);
	}
	const bool beat = (history_count >= 4) && (bass_energy > avg_hist * 1.45f) && (bass_energy > 0.04f);

	bass_history[uint32_t(history_head)] = bass_energy;
	history_head = (history_head + 1) % int(bass_history.size());
	if (history_count < int(bass_history.size())) {
		history_count++;
	}

	const float rms = copy_n > 0 ? float(Math::sqrt(sq_sum / double(copy_n))) : 0.0f;
	const float rms_db = rms > 1e-6f ? Math::linear_to_db(rms) : -96.0f;

	Dictionary out;
	out["fft_size"] = N;
	out["sub_bass"] = sub_bass;
	out["bass"] = bass;
	out["mid"] = mid;
	out["treble"] = treble;
	out["beat_detected"] = beat;
	out["rms_db"] = rms_db;
	out["lufs_approx"] = rms_db - 0.691f;
	return out;
}

Dictionary HybridAudioFFT::measure_bus_loudness(const PackedFloat32Array &p_samples) const {
	double sq_sum = 0.0;
	float peak = 0.0f;
	for (int i = 0; i < p_samples.size(); i++) {
		const float s = p_samples[i];
		sq_sum += double(s) * double(s);
		peak = MAX(peak, Math::abs(s));
	}
	const float rms = p_samples.size() > 0 ? float(Math::sqrt(sq_sum / double(p_samples.size()))) : 0.0f;
	const float rms_db = rms > 1e-6f ? Math::linear_to_db(rms) : -96.0f;
	const float peak_db = peak > 1e-6f ? Math::linear_to_db(peak) : -96.0f;
	const float lufs = rms_db - 0.691f;
	Dictionary d;
	d["rms_db"] = rms_db;
	d["peak_db"] = peak_db;
	d["lufs_approx"] = lufs;
	d["clipping"] = peak >= 0.99f;
	return d;
}

void HybridAudioFFT::_bind_methods() {
	ClassDB::bind_method(D_METHOD("reset_beat_history"), &HybridAudioFFT::reset_beat_history);
	ClassDB::bind_method(D_METHOD("analyze_pcm", "samples", "sample_rate"), &HybridAudioFFT::analyze_pcm, DEFVAL(48000.0f));
	ClassDB::bind_method(D_METHOD("measure_bus_loudness", "samples"), &HybridAudioFFT::measure_bus_loudness);
}

// ============================================================================
// P053: HybridRandomAudioBank
// ============================================================================

void HybridRandomAudioBank::clear_clips() {
	clips.clear();
	recent_indices.clear();
}

void HybridRandomAudioBank::add_clip(const String &p_clip_id) {
	if (!p_clip_id.is_empty()) {
		clips.push_back(p_clip_id);
	}
}

void HybridRandomAudioBank::set_pitch_range(float p_min, float p_max) {
	pitch_min = CLAMP(p_min, 0.25f, 4.0f);
	pitch_max = MAX(pitch_min, CLAMP(p_max, 0.25f, 4.0f));
}

void HybridRandomAudioBank::set_volume_db_range(float p_min, float p_max) {
	volume_db_min = CLAMP(p_min, -48.0f, 12.0f);
	volume_db_max = MAX(volume_db_min, CLAMP(p_max, -48.0f, 12.0f));
}

Dictionary HybridRandomAudioBank::pick_next(uint64_t p_seed_override) {
	Dictionary out;
	if (clips.is_empty()) {
		return out;
	}
	if (p_seed_override != 0) {
		rng_state = p_seed_override;
	}
	auto next_u32 = [&]() -> uint32_t {
		rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
		return uint32_t(rng_state >> 32);
	};
	auto next_f01 = [&]() -> float {
		return float(next_u32()) / 4294967296.0f;
	};

	LocalVector<int> allowed;
	const int max_hist = MIN(no_repeat_history, MAX(0, clips.size() - 1));
	for (int i = 0; i < clips.size(); i++) {
		bool in_recent = false;
		const int check_cnt = MIN(max_hist, int(recent_indices.size()));
		for (int h = 0; h < check_cnt; h++) {
			if (recent_indices[uint32_t(int(recent_indices.size()) - 1 - h)] == i) {
				in_recent = true;
				break;
			}
		}
		if (!in_recent) {
			allowed.push_back(i);
		}
	}
	const int chosen = !allowed.is_empty() ? allowed[next_u32() % allowed.size()] : int(next_u32() % uint32_t(clips.size()));
	recent_indices.push_back(chosen);
	if (int(recent_indices.size()) > 32) {
		recent_indices.remove_at(0);
	}

	out["index"] = chosen;
	out["clip"] = clips[chosen];
	out["pitch"] = Math::lerp(pitch_min, pitch_max, next_f01());
	out["volume_db"] = Math::lerp(volume_db_min, volume_db_max, next_f01());
	return out;
}

void HybridRandomAudioBank::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_clips"), &HybridRandomAudioBank::clear_clips);
	ClassDB::bind_method(D_METHOD("add_clip", "clip_id"), &HybridRandomAudioBank::add_clip);
	ClassDB::bind_method(D_METHOD("get_clips"), &HybridRandomAudioBank::get_clips);
	ClassDB::bind_method(D_METHOD("get_clip_count"), &HybridRandomAudioBank::get_clip_count);
	ClassDB::bind_method(D_METHOD("set_pitch_range", "min_pitch", "max_pitch"), &HybridRandomAudioBank::set_pitch_range);
	ClassDB::bind_method(D_METHOD("set_volume_db_range", "min_db", "max_db"), &HybridRandomAudioBank::set_volume_db_range);
	ClassDB::bind_method(D_METHOD("set_no_repeat_history", "history"), &HybridRandomAudioBank::set_no_repeat_history);
	ClassDB::bind_method(D_METHOD("get_no_repeat_history"), &HybridRandomAudioBank::get_no_repeat_history);
	ClassDB::bind_method(D_METHOD("pick_next", "seed_override"), &HybridRandomAudioBank::pick_next, DEFVAL(uint64_t(0)));
	ADD_PROPERTY(PropertyInfo(Variant::INT, "no_repeat_history", PROPERTY_HINT_RANGE, "0,16,1"), "set_no_repeat_history", "get_no_repeat_history");
}
