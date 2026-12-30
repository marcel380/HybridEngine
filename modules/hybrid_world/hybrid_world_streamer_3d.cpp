/**************************************************************************/
/*  hybrid_world_streamer_3d.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_streamer_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/compression.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/packed_scene.h"

namespace hybrid_streamer_detail {

struct ScoredChunk {
	Vector3i coord;
	float score = 0.0f;
	bool operator<(const ScoredChunk &p_other) const {
		return score < p_other.score;
	}
};

} // namespace hybrid_streamer_detail

HybridWorldStreamer3D::HybridWorldStreamer3D() {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/world/streamer_frame_budget_ms")) {
		float cfg = float(ProjectSettings::get_singleton()->get_setting("hybrid_engine/world/streamer_frame_budget_ms", 2.5f));
		if (cfg >= 0.25f) {
			frame_budget_ms = cfg;
		}
	}
}

HybridWorldStreamer3D::~HybridWorldStreamer3D() {
	chunks.clear();
	tracked_bodies.clear();
}

void HybridWorldStreamer3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			add_to_group(SNAME("hybrid_floating_origin_listeners"));
			if (!manifest_path.is_empty() && chunks.is_empty()) {
				load_manifest(manifest_path);
			}
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_process(true);
			}
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				step_streaming(get_process_delta_time());
			}
		} break;
	}
}

Node3D *HybridWorldStreamer3D::_resolve_target() const {
	if (!target_path.is_empty() && is_inside_tree()) {
		if (Node3D *n3d = Object::cast_to<Node3D>(get_node_or_null(target_path))) {
			return n3d;
		}
	}
	if (is_inside_tree() && get_viewport()) {
		return get_viewport()->get_camera_3d();
	}
	return nullptr;
}

Vector3 HybridWorldStreamer3D::_get_viewer_forward(Node3D *p_target) const {
	if (!p_target) {
		return Vector3(0, 0, -1);
	}
	Vector3 fwd = -p_target->get_global_transform().basis.get_column(2);
	if (fwd.length_squared() < real_t(1e-6)) {
		return Vector3(0, 0, -1);
	}
	return fwd.normalized();
}

void HybridWorldStreamer3D::_on_floating_origin_shifted(const Vector3 &p_delta) {
	origin_offset += p_delta;
	last_viewer_pos -= p_delta;
	for (KeyValue<ObjectID, HibernatedBody> &E : tracked_bodies) {
		E.value.saved_transform.origin -= p_delta;
	}
}

void HybridWorldStreamer3D::_collect_rigid_bodies(Node *p_root) {
	if (!p_root) {
		return;
	}
	if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(p_root)) {
		register_physics_body(rb);
	}
	int c = p_root->get_child_count();
	for (int i = 0; i < c; i++) {
		_collect_rigid_bodies(p_root->get_child(i));
	}
}

void HybridWorldStreamer3D::_step_physics_streaming(const Vector3 &p_viewer_pos) {
	if (!physics_streaming_enabled || tracked_bodies.is_empty()) {
		return;
	}
	const real_t radius_sq = physics_active_radius * physics_active_radius;
	const real_t wake_radius_sq = (physics_active_radius * real_t(0.92)) * (physics_active_radius * real_t(0.92));

	Vector<ObjectID> dead_ids;
	for (KeyValue<ObjectID, HibernatedBody> &E : tracked_bodies) {
		RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(E.key));
		if (!rb || !rb->is_inside_tree()) {
			dead_ids.push_back(E.key);
			continue;
		}
		HibernatedBody &hb = E.value;
		real_t dist_sq = rb->get_global_position().distance_squared_to(p_viewer_pos);

		if (!hb.hibernated && dist_sq > radius_sq) {
			hb.saved_transform = rb->get_global_transform();
			hb.saved_linear_velocity = rb->get_linear_velocity();
			hb.saved_angular_velocity = rb->get_angular_velocity();
			hb.orig_freeze = rb->is_freeze_enabled();
			hb.orig_freeze_mode = int(rb->get_freeze_mode());
			rb->set_freeze_mode(RigidBody3D::FREEZE_MODE_STATIC);
			rb->set_freeze_enabled(true);
			rb->set_sleeping(true);
			hb.hibernated = true;
		} else if (hb.hibernated && dist_sq <= wake_radius_sq) {
			rb->set_global_transform(hb.saved_transform);
			rb->set_freeze_mode(RigidBody3D::FreezeMode(hb.orig_freeze_mode));
			rb->set_freeze_enabled(hb.orig_freeze);
			rb->set_linear_velocity(hb.saved_linear_velocity);
			rb->set_angular_velocity(hb.saved_angular_velocity);
			rb->set_sleeping(false);
			rb->reset_physics_interpolation();
			hb.hibernated = false;
		}
	}

	for (int i = 0; i < dead_ids.size(); i++) {
		tracked_bodies.erase(dead_ids[i]);
	}
}

Vector3i HybridWorldStreamer3D::world_to_chunk(const Vector3 &p_world_pos) const {
	Vector3 abs_pos = p_world_pos + origin_offset;
	int cx = int(Math::floor(double(abs_pos.x) / double(chunk_size)));
	int cy = stream_y_axis ? int(Math::floor(double(abs_pos.y) / double(chunk_size))) : 0;
	int cz = int(Math::floor(double(abs_pos.z) / double(chunk_size)));
	return Vector3i(cx, cy, cz);
}

Vector3 HybridWorldStreamer3D::chunk_to_world_center(const Vector3i &p_coord) const {
	Vector3 abs_center(
			(real_t(p_coord.x) + real_t(0.5)) * chunk_size,
			stream_y_axis ? (real_t(p_coord.y) + real_t(0.5)) * chunk_size : real_t(0.0),
			(real_t(p_coord.z) + real_t(0.5)) * chunk_size);
	return abs_center - origin_offset;
}

void HybridWorldStreamer3D::step_streaming(double p_delta) {
	Node3D *target = _resolve_target();
	Vector3 viewer_pos = target ? target->get_global_position() : get_global_position();

	if (has_last_viewer_pos && p_delta > 1e-5) {
		Vector3 inst_vel = (viewer_pos - last_viewer_pos) / real_t(p_delta);
		viewer_velocity = viewer_velocity.lerp(inst_vel, real_t(0.35));
	}
	last_viewer_pos = viewer_pos;
	has_last_viewer_pos = true;

	const uint64_t start_us = OS::get_singleton()->get_ticks_usec();
	last_loaded_this_step = 0;
	last_unloaded_this_step = 0;

	// Predictive prefetch target position (#8).
	Vector3 effective_pos = viewer_pos;
	Vector3 predict_dir = _get_viewer_forward(target);
	if (prefetch_enabled) {
		if (viewer_velocity.length_squared() > real_t(0.25)) {
			effective_pos += viewer_velocity * real_t(prefetch_lookahead_seconds);
			predict_dir = viewer_velocity.normalized();
		} else {
			effective_pos += predict_dir * (chunk_size * real_t(0.35));
		}
	}

	const Vector3i center = world_to_chunk(viewer_pos);
	const Vector3i prefetch_center = world_to_chunk(effective_pos);

	// 1. Discover needed chunks in load_radius around center (and prefetch_center) if procedural generator is bound.
	if (procedural_generator.is_valid()) {
		int ymin = stream_y_axis ? -load_radius_chunks : 0;
		int ymax = stream_y_axis ? load_radius_chunks : 0;
		for (int dy = ymin; dy <= ymax; dy++) {
			for (int dz = -load_radius_chunks; dz <= load_radius_chunks; dz++) {
				for (int dx = -load_radius_chunks; dx <= load_radius_chunks; dx++) {
					Vector3i c = center + Vector3i(dx, dy, dz);
					if (!chunks.has(c)) {
						ChunkEntry entry;
						entry.coord = c;
						entry.state = CHUNK_UNLOADED;
						chunks[c] = entry;
					}
				}
			}
		}
	}

	// 2. Gather unload candidates & prioritized load candidates.
	Vector<Vector3i> to_unload;
	Vector<hybrid_streamer_detail::ScoredChunk> to_load;
	Vector<Vector3i> in_flight_coords;

	for (KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		const Vector3i &c = E.key;
		ChunkEntry &entry = E.value;
		int dist_cheb = MAX(Math::abs(c.x - center.x), Math::abs(c.z - center.z));
		if (stream_y_axis) {
			dist_cheb = MAX(dist_cheb, Math::abs(c.y - center.y));
		}
		int prefetch_dist = MAX(Math::abs(c.x - prefetch_center.x), Math::abs(c.z - prefetch_center.z));

		if (entry.state == CHUNK_LOADED) {
			if (dist_cheb > unload_radius_chunks) {
				to_unload.push_back(c);
			}
		} else if (entry.state == CHUNK_LOADING) {
			in_flight_coords.push_back(c);
		} else if (dist_cheb <= load_radius_chunks || (prefetch_enabled && prefetch_dist <= load_radius_chunks)) {
			Vector3 chunk_center = chunk_to_world_center(c);
			Vector3 to_chunk = chunk_center - viewer_pos;
			float dist = float(to_chunk.length());
			float dir_bias = 0.0f;
			if (prefetch_enabled && dist > 0.01f) {
				float alignment = float(to_chunk.normalized().dot(predict_dir));
				dir_bias = -alignment * float(chunk_size) * 0.75f;
			}
			hybrid_streamer_detail::ScoredChunk sc;
			sc.coord = c;
			sc.score = dist + dir_bias;
			entry.priority_score = sc.score;
			to_load.push_back(sc);
		}
	}

	auto budget_exceeded = [&]() -> bool {
		double elapsed_ms = double(OS::get_singleton()->get_ticks_usec() - start_us) / 1000.0;
		return elapsed_ms >= double(frame_budget_ms);
	};

	// 3. Poll in-flight threaded resource loads and instantiate within frame budget.
	for (int i = 0; i < in_flight_coords.size(); i++) {
		if (budget_exceeded()) {
			break;
		}
		Vector3i c = in_flight_coords[i];
		ChunkEntry &entry = chunks[c];
		ResourceLoader::ThreadLoadStatus st = ResourceLoader::load_threaded_get_status(entry.scene_path);
		if (st == ResourceLoader::THREAD_LOAD_LOADED) {
			Ref<PackedScene> ps = ResourceLoader::load_threaded_get(entry.scene_path);
			if (ps.is_valid()) {
				Node *inst = ps->instantiate();
				Node3D *n3d = Object::cast_to<Node3D>(inst);
				if (!n3d && inst) {
					n3d = memnew(Node3D);
					n3d->add_child(inst);
				}
				if (n3d) {
					n3d->set_name(vformat("Chunk_%d_%d_%d", c.x, c.y, c.z));
					add_child(n3d);
					if (physics_streaming_enabled) {
						_collect_rigid_bodies(n3d);
					}
					entry.instance = n3d;
					entry.state = CHUNK_LOADED;
					last_loaded_this_step++;
					emit_signal(SNAME("chunk_loaded"), c, n3d);
				} else {
					entry.state = CHUNK_UNLOADED;
				}
			} else {
				entry.state = CHUNK_UNLOADED;
			}
		} else if (st == ResourceLoader::THREAD_LOAD_FAILED || st == ResourceLoader::THREAD_LOAD_INVALID_RESOURCE) {
			entry.state = CHUNK_UNLOADED;
		}
	}

	// 4. Kick off new loads (sorted by predictive priority) within max_concurrent_loads & frame budget.
	to_load.sort();
	int active_loading = in_flight_coords.size();

	for (int i = 0; i < to_load.size(); i++) {
		if (budget_exceeded()) {
			break;
		}
		Vector3i c = to_load[i].coord;
		ChunkEntry &entry = chunks[c];
		if (!entry.scene_path.is_empty()) {
			if (active_loading >= max_concurrent_loads) {
				continue;
			}
			Error err = ResourceLoader::load_threaded_request(entry.scene_path, "PackedScene", false, ResourceLoader::CACHE_MODE_REUSE);
			if (err == OK) {
				entry.state = CHUNK_LOADING;
				active_loading++;
			}
		} else if (procedural_generator.is_valid()) {
			Variant res = procedural_generator.call(c, chunk_to_world_center(c), chunk_size);
			Node3D *n3d = Object::cast_to<Node3D>(res);
			if (n3d) {
				if (!n3d->get_parent()) {
					n3d->set_name(vformat("Chunk_%d_%d_%d", c.x, c.y, c.z));
					add_child(n3d);
				}
				if (physics_streaming_enabled) {
					_collect_rigid_bodies(n3d);
				}
				entry.instance = n3d;
				entry.state = CHUNK_LOADED;
				last_loaded_this_step++;
				emit_signal(SNAME("chunk_loaded"), c, n3d);
			}
		}
	}

	// 5. Unload out-of-range chunks within budget.
	for (int i = 0; i < to_unload.size(); i++) {
		if (budget_exceeded()) {
			break;
		}
		Vector3i c = to_unload[i];
		ChunkEntry &entry = chunks[c];
		if (entry.instance && entry.instance->is_inside_tree()) {
			entry.instance->queue_free();
		} else if (entry.instance) {
			memdelete(entry.instance);
		}
		entry.instance = nullptr;
		entry.state = CHUNK_UNLOADED;
		last_unloaded_this_step++;
		emit_signal(SNAME("chunk_unloaded"), c);

		if (entry.scene_path.is_empty()) {
			chunks.erase(c);
		}
	}

	// 6. Synchronized physics hibernation (#45).
	_step_physics_streaming(viewer_pos);

	last_step_ms = double(OS::get_singleton()->get_ticks_usec() - start_us) / 1000.0;
}

void HybridWorldStreamer3D::update_streaming_now() {
	step_streaming(0.016);
}

void HybridWorldStreamer3D::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridWorldStreamer3D::set_chunk_size(real_t p_size) { chunk_size = MAX(real_t(8.0), p_size); }
void HybridWorldStreamer3D::set_stream_y_axis(bool p_enable) { stream_y_axis = p_enable; }
void HybridWorldStreamer3D::set_load_radius_chunks(int p_radius) {
	load_radius_chunks = CLAMP(p_radius, 0, 32);
	if (unload_radius_chunks < load_radius_chunks + 1) {
		unload_radius_chunks = load_radius_chunks + 1;
	}
}
void HybridWorldStreamer3D::set_unload_radius_chunks(int p_radius) {
	unload_radius_chunks = MAX(load_radius_chunks + 1, p_radius);
}
void HybridWorldStreamer3D::set_physics_active_radius(real_t p_radius) { physics_active_radius = MAX(real_t(16.0), p_radius); }
void HybridWorldStreamer3D::set_frame_budget_ms(float p_ms) { frame_budget_ms = MAX(0.25f, p_ms); }
void HybridWorldStreamer3D::set_prefetch_enabled(bool p_enable) { prefetch_enabled = p_enable; }
void HybridWorldStreamer3D::set_prefetch_lookahead_seconds(float p_seconds) { prefetch_lookahead_seconds = CLAMP(p_seconds, 0.0f, 15.0f); }
void HybridWorldStreamer3D::set_physics_streaming_enabled(bool p_enable) { physics_streaming_enabled = p_enable; }
void HybridWorldStreamer3D::set_max_concurrent_loads(int p_max) { max_concurrent_loads = CLAMP(p_max, 1, 32); }
void HybridWorldStreamer3D::set_target_path(const NodePath &p_path) { target_path = p_path; }
void HybridWorldStreamer3D::set_manifest_path(const String &p_path) { manifest_path = p_path; }

void HybridWorldStreamer3D::register_chunk(const Vector3i &p_coord, const String &p_scene_path) {
	ChunkEntry entry;
	if (chunks.has(p_coord)) {
		entry = chunks[p_coord];
	}
	entry.coord = p_coord;
	entry.scene_path = p_scene_path;
	chunks[p_coord] = entry;
}

void HybridWorldStreamer3D::unregister_chunk(const Vector3i &p_coord) {
	if (!chunks.has(p_coord)) {
		return;
	}
	ChunkEntry &entry = chunks[p_coord];
	if (entry.instance) {
		entry.instance->queue_free();
		entry.instance = nullptr;
	}
	chunks.erase(p_coord);
}

void HybridWorldStreamer3D::clear_chunks() {
	for (KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.instance) {
			E.value.instance->queue_free();
			E.value.instance = nullptr;
		}
	}
	chunks.clear();
}

void HybridWorldStreamer3D::set_chunk_generator(const Callable &p_callable) {
	procedural_generator = p_callable;
}

Error HybridWorldStreamer3D::load_manifest(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	ERR_FAIL_COND_V_MSG(f.is_null(), ERR_FILE_CANT_OPEN, vformat("HybridWorldStreamer3D: cannot open manifest '%s'.", p_path));
	String text = f->get_as_text();
	Variant parsed = JSON::parse_string(text);
	ERR_FAIL_COND_V_MSG(parsed.get_type() != Variant::DICTIONARY, ERR_PARSE_ERROR, "HybridWorldStreamer3D: invalid JSON manifest.");

	Dictionary root = parsed;
	if (root.has("chunk_size")) {
		set_chunk_size(real_t(double(root["chunk_size"])));
	}
	if (root.has("chunks") && root["chunks"].get_type() == Variant::ARRAY) {
		Array arr = root["chunks"];
		for (int i = 0; i < arr.size(); i++) {
			Dictionary item = arr[i];
			int cx = int(item.get("x", 0));
			int cy = int(item.get("y", 0));
			int cz = int(item.get("z", 0));
			String sp = String(item.get("path", ""));
			if (!sp.is_empty()) {
				register_chunk(Vector3i(cx, cy, cz), sp);
			}
		}
	}
	manifest_path = p_path;
	return OK;
}

Error HybridWorldStreamer3D::save_manifest(const String &p_path) const {
	Dictionary root;
	root["chunk_size"] = double(chunk_size);
	Array arr;
	for (const KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.scene_path.is_empty()) {
			continue;
		}
		Dictionary item;
		item["x"] = E.key.x;
		item["y"] = E.key.y;
		item["z"] = E.key.z;
		item["path"] = E.value.scene_path;
		arr.push_back(item);
	}
	root["chunks"] = arr;

	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V_MSG(f.is_null(), ERR_FILE_CANT_WRITE, vformat("HybridWorldStreamer3D: cannot write manifest '%s'.", p_path));
	f->store_string(JSON::stringify(root, "\t"));
	return OK;
}

Dictionary HybridWorldStreamer3D::save_manifest_compressed(const String &p_path) const {
	Dictionary out;
	out["ok"] = false;
	Dictionary root;
	root["chunk_size"] = double(chunk_size);
	Array arr;
	for (const KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.scene_path.is_empty()) {
			continue;
		}
		Dictionary item;
		item["x"] = E.key.x;
		item["y"] = E.key.y;
		item["z"] = E.key.z;
		item["path"] = E.value.scene_path;
		arr.push_back(item);
	}
	root["chunks"] = arr;
	CharString utf8 = JSON::stringify(root).utf8();
	int64_t raw_len = utf8.length();
	int64_t max_comp = Compression::get_max_compressed_buffer_size(raw_len, Compression::MODE_ZSTD);
	Vector<uint8_t> comp;
	comp.resize(int(max_comp));
	int64_t comp_len = Compression::compress(comp.ptrw(), reinterpret_cast<const uint8_t *>(utf8.get_data()), raw_len, Compression::MODE_ZSTD);
	ERR_FAIL_COND_V(comp_len <= 0, out);

	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), out);
	f->store_32(0x4D5A5948u); // "HYZM"
	f->store_32(uint32_t(raw_len));
	f->store_32(uint32_t(comp_len));
	f->store_buffer(comp.ptr(), uint64_t(comp_len));
	f->flush();

	out["ok"] = true;
	out["raw_bytes"] = raw_len;
	out["compressed_bytes"] = comp_len + 12;
	out["savings_pct"] = raw_len > 0 ? (1.0 - double(comp_len + 12) / double(raw_len)) * 100.0 : 0.0;
	return out;
}

Error HybridWorldStreamer3D::load_manifest_compressed(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null(), ERR_FILE_CANT_OPEN);
	if (f->get_length() < 12) {
		return ERR_FILE_CORRUPT;
	}
	uint32_t magic = f->get_32();
	if (magic != 0x4D5A5948u) {
		return load_manifest(p_path);
	}
	uint32_t raw_len = f->get_32();
	uint32_t comp_len = f->get_32();
	PackedByteArray comp = f->get_buffer(int64_t(comp_len));
	Vector<uint8_t> raw;
	raw.resize(int(raw_len));
	int64_t dec = Compression::decompress(raw.ptrw(), int64_t(raw_len), comp.ptr(), int64_t(comp.size()), Compression::MODE_ZSTD);
	ERR_FAIL_COND_V(dec != int64_t(raw_len), ERR_FILE_CORRUPT);

	String text = String::utf8(reinterpret_cast<const char *>(raw.ptr()), int(raw_len));
	Variant parsed = JSON::parse_string(text);
	ERR_FAIL_COND_V(parsed.get_type() != Variant::DICTIONARY, ERR_PARSE_ERROR);
	Dictionary root = parsed;
	if (root.has("chunk_size")) {
		set_chunk_size(real_t(double(root["chunk_size"])));
	}
	if (root.has("chunks") && root["chunks"].get_type() == Variant::ARRAY) {
		Array arr = root["chunks"];
		for (int i = 0; i < arr.size(); i++) {
			Dictionary item = arr[i];
			String sp = String(item.get("path", ""));
			if (!sp.is_empty()) {
				register_chunk(Vector3i(int(item.get("x", 0)), int(item.get("y", 0)), int(item.get("z", 0))), sp);
			}
		}
	}
	manifest_path = p_path;
	return OK;
}

void HybridWorldStreamer3D::register_physics_body(RigidBody3D *p_body) {
	ERR_FAIL_NULL(p_body);
	ObjectID id = p_body->get_instance_id();
	if (!tracked_bodies.has(id)) {
		HibernatedBody hb;
		hb.saved_transform = p_body->get_global_transform();
		hb.orig_freeze = p_body->is_freeze_enabled();
		hb.orig_freeze_mode = int(p_body->get_freeze_mode());
		tracked_bodies[id] = hb;
	}
}

void HybridWorldStreamer3D::unregister_physics_body(RigidBody3D *p_body) {
	if (!p_body) {
		return;
	}
	tracked_bodies.erase(p_body->get_instance_id());
}

int HybridWorldStreamer3D::get_hibernated_body_count() const {
	int count = 0;
	for (const KeyValue<ObjectID, HibernatedBody> &E : tracked_bodies) {
		if (E.value.hibernated) {
			count++;
		}
	}
	return count;
}

bool HybridWorldStreamer3D::is_chunk_loaded(const Vector3i &p_coord) const {
	return chunks.has(p_coord) && chunks[p_coord].state == CHUNK_LOADED;
}

TypedArray<Vector3i> HybridWorldStreamer3D::get_loaded_chunks() const {
	TypedArray<Vector3i> out;
	for (const KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.state == CHUNK_LOADED) {
			out.push_back(E.key);
		}
	}
	return out;
}

TypedArray<Vector3i> HybridWorldStreamer3D::get_loading_chunks() const {
	TypedArray<Vector3i> out;
	for (const KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.state == CHUNK_LOADING) {
			out.push_back(E.key);
		}
	}
	return out;
}

Dictionary HybridWorldStreamer3D::get_stats() const {
	int loaded = 0;
	int loading = 0;
	for (const KeyValue<Vector3i, ChunkEntry> &E : chunks) {
		if (E.value.state == CHUNK_LOADED) {
			loaded++;
		} else if (E.value.state == CHUNK_LOADING) {
			loading++;
		}
	}
	Dictionary d;
	d["registered_chunks"] = chunks.size();
	d["loaded_chunks"] = loaded;
	d["loading_chunks"] = loading;
	d["hibernated_bodies"] = get_hibernated_body_count();
	d["tracked_bodies"] = tracked_bodies.size();
	d["last_step_ms"] = last_step_ms;
	d["frame_budget_ms"] = frame_budget_ms;
	d["loaded_last_step"] = last_loaded_this_step;
	d["unloaded_last_step"] = last_unloaded_this_step;
	d["viewer_velocity"] = viewer_velocity;
	return d;
}

void HybridWorldStreamer3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridWorldStreamer3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridWorldStreamer3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_chunk_size", "size"), &HybridWorldStreamer3D::set_chunk_size);
	ClassDB::bind_method(D_METHOD("get_chunk_size"), &HybridWorldStreamer3D::get_chunk_size);
	ClassDB::bind_method(D_METHOD("set_stream_y_axis", "enable"), &HybridWorldStreamer3D::set_stream_y_axis);
	ClassDB::bind_method(D_METHOD("is_stream_y_axis"), &HybridWorldStreamer3D::is_stream_y_axis);
	ClassDB::bind_method(D_METHOD("set_load_radius_chunks", "radius"), &HybridWorldStreamer3D::set_load_radius_chunks);
	ClassDB::bind_method(D_METHOD("get_load_radius_chunks"), &HybridWorldStreamer3D::get_load_radius_chunks);
	ClassDB::bind_method(D_METHOD("set_unload_radius_chunks", "radius"), &HybridWorldStreamer3D::set_unload_radius_chunks);
	ClassDB::bind_method(D_METHOD("get_unload_radius_chunks"), &HybridWorldStreamer3D::get_unload_radius_chunks);
	ClassDB::bind_method(D_METHOD("set_physics_active_radius", "radius"), &HybridWorldStreamer3D::set_physics_active_radius);
	ClassDB::bind_method(D_METHOD("get_physics_active_radius"), &HybridWorldStreamer3D::get_physics_active_radius);
	ClassDB::bind_method(D_METHOD("set_frame_budget_ms", "budget_ms"), &HybridWorldStreamer3D::set_frame_budget_ms);
	ClassDB::bind_method(D_METHOD("get_frame_budget_ms"), &HybridWorldStreamer3D::get_frame_budget_ms);
	ClassDB::bind_method(D_METHOD("set_prefetch_enabled", "enable"), &HybridWorldStreamer3D::set_prefetch_enabled);
	ClassDB::bind_method(D_METHOD("is_prefetch_enabled"), &HybridWorldStreamer3D::is_prefetch_enabled);
	ClassDB::bind_method(D_METHOD("set_prefetch_lookahead_seconds", "seconds"), &HybridWorldStreamer3D::set_prefetch_lookahead_seconds);
	ClassDB::bind_method(D_METHOD("get_prefetch_lookahead_seconds"), &HybridWorldStreamer3D::get_prefetch_lookahead_seconds);
	ClassDB::bind_method(D_METHOD("set_physics_streaming_enabled", "enable"), &HybridWorldStreamer3D::set_physics_streaming_enabled);
	ClassDB::bind_method(D_METHOD("is_physics_streaming_enabled"), &HybridWorldStreamer3D::is_physics_streaming_enabled);
	ClassDB::bind_method(D_METHOD("set_max_concurrent_loads", "max_loads"), &HybridWorldStreamer3D::set_max_concurrent_loads);
	ClassDB::bind_method(D_METHOD("get_max_concurrent_loads"), &HybridWorldStreamer3D::get_max_concurrent_loads);
	ClassDB::bind_method(D_METHOD("set_target_path", "target_path"), &HybridWorldStreamer3D::set_target_path);
	ClassDB::bind_method(D_METHOD("get_target_path"), &HybridWorldStreamer3D::get_target_path);
	ClassDB::bind_method(D_METHOD("set_manifest_path", "path"), &HybridWorldStreamer3D::set_manifest_path);
	ClassDB::bind_method(D_METHOD("get_manifest_path"), &HybridWorldStreamer3D::get_manifest_path);

	ClassDB::bind_method(D_METHOD("register_chunk", "coord", "scene_path"), &HybridWorldStreamer3D::register_chunk);
	ClassDB::bind_method(D_METHOD("unregister_chunk", "coord"), &HybridWorldStreamer3D::unregister_chunk);
	ClassDB::bind_method(D_METHOD("clear_chunks"), &HybridWorldStreamer3D::clear_chunks);
	ClassDB::bind_method(D_METHOD("set_chunk_generator", "callable"), &HybridWorldStreamer3D::set_chunk_generator);
	ClassDB::bind_method(D_METHOD("get_chunk_generator"), &HybridWorldStreamer3D::get_chunk_generator);

	ClassDB::bind_method(D_METHOD("load_manifest", "path"), &HybridWorldStreamer3D::load_manifest);
	ClassDB::bind_method(D_METHOD("save_manifest", "path"), &HybridWorldStreamer3D::save_manifest);
	ClassDB::bind_method(D_METHOD("save_manifest_compressed", "path"), &HybridWorldStreamer3D::save_manifest_compressed);
	ClassDB::bind_method(D_METHOD("load_manifest_compressed", "path"), &HybridWorldStreamer3D::load_manifest_compressed);
	ClassDB::bind_method(D_METHOD("register_physics_body", "body"), &HybridWorldStreamer3D::register_physics_body);
	ClassDB::bind_method(D_METHOD("unregister_physics_body", "body"), &HybridWorldStreamer3D::unregister_physics_body);
	ClassDB::bind_method(D_METHOD("get_hibernated_body_count"), &HybridWorldStreamer3D::get_hibernated_body_count);

	ClassDB::bind_method(D_METHOD("world_to_chunk", "world_pos"), &HybridWorldStreamer3D::world_to_chunk);
	ClassDB::bind_method(D_METHOD("chunk_to_world_center", "coord"), &HybridWorldStreamer3D::chunk_to_world_center);
	ClassDB::bind_method(D_METHOD("is_chunk_loaded", "coord"), &HybridWorldStreamer3D::is_chunk_loaded);
	ClassDB::bind_method(D_METHOD("get_loaded_chunks"), &HybridWorldStreamer3D::get_loaded_chunks);
	ClassDB::bind_method(D_METHOD("get_loading_chunks"), &HybridWorldStreamer3D::get_loading_chunks);
	ClassDB::bind_method(D_METHOD("step_streaming", "delta"), &HybridWorldStreamer3D::step_streaming);
	ClassDB::bind_method(D_METHOD("update_streaming_now"), &HybridWorldStreamer3D::update_streaming_now);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridWorldStreamer3D::get_stats);
	ClassDB::bind_method(D_METHOD("_on_floating_origin_shifted", "delta"), &HybridWorldStreamer3D::_on_floating_origin_shifted);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "chunk_size", PROPERTY_HINT_RANGE, "8.0,2048.0,8.0,suffix:m"), "set_chunk_size", "get_chunk_size");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "stream_y_axis"), "set_stream_y_axis", "is_stream_y_axis");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "load_radius_chunks", PROPERTY_HINT_RANGE, "0,16,1"), "set_load_radius_chunks", "get_load_radius_chunks");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "unload_radius_chunks", PROPERTY_HINT_RANGE, "1,24,1"), "set_unload_radius_chunks", "get_unload_radius_chunks");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "physics_active_radius", PROPERTY_HINT_RANGE, "16.0,4096.0,8.0,suffix:m"), "set_physics_active_radius", "get_physics_active_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frame_budget_ms", PROPERTY_HINT_RANGE, "0.25,16.0,0.25,suffix:ms"), "set_frame_budget_ms", "get_frame_budget_ms");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "prefetch_enabled"), "set_prefetch_enabled", "is_prefetch_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "prefetch_lookahead_seconds", PROPERTY_HINT_RANGE, "0.0,15.0,0.25,suffix:s"), "set_prefetch_lookahead_seconds", "get_prefetch_lookahead_seconds");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "physics_streaming_enabled"), "set_physics_streaming_enabled", "is_physics_streaming_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_concurrent_loads", PROPERTY_HINT_RANGE, "1,32,1"), "set_max_concurrent_loads", "get_max_concurrent_loads");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_target_path", "get_target_path");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "manifest_path", PROPERTY_HINT_FILE, "*.json"), "set_manifest_path", "get_manifest_path");

	BIND_ENUM_CONSTANT(CHUNK_UNLOADED);
	BIND_ENUM_CONSTANT(CHUNK_QUEUED);
	BIND_ENUM_CONSTANT(CHUNK_LOADING);
	BIND_ENUM_CONSTANT(CHUNK_LOADED);

	ADD_SIGNAL(MethodInfo("chunk_loaded", PropertyInfo(Variant::VECTOR3I, "coord"), PropertyInfo(Variant::OBJECT, "chunk_root", PROPERTY_HINT_NODE_TYPE, "Node3D")));
	ADD_SIGNAL(MethodInfo("chunk_unloaded", PropertyInfo(Variant::VECTOR3I, "coord")));
}

#endif // _3D_DISABLED
