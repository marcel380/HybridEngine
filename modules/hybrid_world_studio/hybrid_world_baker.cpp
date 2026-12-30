/**************************************************************************/
/*  hybrid_world_baker.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_baker.h"

#include "core/config/project_settings.h"
#include "core/io/compression.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/time.h"
#include "core/templates/local_vector.h"

#include <cmath>
#include <cstring>

HybridWorldBaker::HybridWorldBaker() {
	if (!singleton) {
		singleton = this;
	}
}

HybridWorldBaker::~HybridWorldBaker() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

static float _hws_hash2(int x, int z, int seed) {
	uint32_t n = uint32_t(x * 374761393 + z * 668265263 + seed * 1442695041);
	n = (n ^ (n >> 13)) * 1274126177u;
	return float((n ^ (n >> 16)) & 0x00FFFFFFu) / float(0x00FFFFFFu);
}

static float _hws_vnoise(double x, double z, int seed) {
	int ix = int(std::floor(x));
	int iz = int(std::floor(z));
	float fx = float(x - double(ix));
	float fz = float(z - double(iz));
	float ux = fx * fx * (3.0f - 2.0f * fx);
	float uz = fz * fz * (3.0f - 2.0f * fz);
	float a = _hws_hash2(ix, iz, seed);
	float b = _hws_hash2(ix + 1, iz, seed);
	float c = _hws_hash2(ix, iz + 1, seed);
	float d = _hws_hash2(ix + 1, iz + 1, seed);
	return Math::lerp(Math::lerp(a, b, ux), Math::lerp(c, d, ux), uz);
}

float HybridWorldBaker::_eval_world_height(double p_wx, double p_wz, int p_seed, const HybridWorldRuleSet::BiomeRule &p_rule) {
	double freq = double(p_rule.noise_frequency);
	float sum = 0.0f;
	float amp = 0.55f;
	for (int oct = 0; oct < 4; oct++) {
		sum += amp * _hws_vnoise(p_wx * freq, p_wz * freq, p_seed + oct * 97);
		freq *= 2.02;
		amp *= 0.5f;
	}
	return p_rule.height_base + (sum - 0.5f) * p_rule.height_amplitude;
}

void HybridWorldBaker::_bake_chunk_worker(void *p_userdata, uint32_t p_index) {
	LocalVector<ChunkBakeTask> *tasks = static_cast<LocalVector<ChunkBakeTask> *>(p_userdata);
	if (!tasks || p_index >= tasks->size()) {
		return;
	}
	ChunkBakeTask &t = (*tasks)[p_index];
	const HybridWorldBlueprint *bp = t.blueprint;
	const HybridWorldRuleSet *rs = t.ruleset;
	if (!bp || !rs) {
		return;
	}

	int n = t.samples_per_side;
	double chunk_m = double(bp->get_chunk_size_meters());
	double half_w = double(bp->get_world_size_meters()) * 0.5;
	double origin_x = -half_w + double(t.coord.x) * chunk_m;
	double origin_z = -half_w + double(t.coord.y) * chunk_m;
	int seed = bp->get_world_seed();

	Vector<float> heights;
	heights.resize(n * n);
	int biome_id = bp->get_biome_at_world(Vector2(real_t(origin_x + chunk_m * 0.5), real_t(origin_z + chunk_m * 0.5)));
	HybridWorldRuleSet::BiomeRule rule = rs->get_biome_rule_native(biome_id);

	for (int gz = 0; gz < n; gz++) {
		double wz = origin_z + (double(gz) / double(MAX(1, n - 1))) * chunk_m;
		for (int gx = 0; gx < n; gx++) {
			double wx = origin_x + (double(gx) / double(MAX(1, n - 1))) * chunk_m;
			heights.write[gz * n + gx] = _eval_world_height(wx, wz, seed, rule);
		}
	}

	// Deterministic foliage instance estimate for this chunk based on biome density & chunk area.
	double area_100m2 = (chunk_m * chunk_m) / 100.0;
	t.foliage_spawned = MAX(0, int(area_100m2 * double(rule.foliage_density)));

	// Compress chunk binary payload (Zstd) and write to disk.
	int64_t raw_bytes = int64_t(heights.size()) * sizeof(float);
	int64_t max_comp = Compression::get_max_compressed_buffer_size(raw_bytes, Compression::MODE_ZSTD);
	Vector<uint8_t> comp;
	comp.resize(int(max_comp));
	int64_t comp_len = Compression::compress(comp.ptrw(), reinterpret_cast<const uint8_t *>(heights.ptr()), raw_bytes, Compression::MODE_ZSTD);
	if (comp_len <= 0) {
		return;
	}

	String chunk_name = vformat("chunk_%d_%d.hybchunk", t.coord.x, t.coord.y);
	String out_path = t.output_dir.path_join(chunk_name);
	Ref<FileAccess> f = FileAccess::open(out_path, FileAccess::WRITE);
	if (f.is_null()) {
		return;
	}
	f->store_32(0x4B435748u); // "HWCK"
	f->store_32(uint32_t(n));
	f->store_32(uint32_t(biome_id));
	f->store_32(uint32_t(t.foliage_spawned));
	f->store_32(uint32_t(raw_bytes));
	f->store_32(uint32_t(comp_len));
	f->store_buffer(comp.ptr(), uint64_t(comp_len));
	f->flush();

	t.chunk_file = out_path;
	t.compressed_bytes = comp_len + 24;
	t.ok = true;
}

Dictionary HybridWorldBaker::bake_dirty_chunks(
		const Ref<HybridWorldBlueprint> &p_blueprint,
		const Ref<HybridWorldRuleSet> &p_ruleset,
		const String &p_output_dir,
		int p_samples_per_chunk) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_blueprint.is_null(), out);

	Ref<HybridWorldRuleSet> rules = p_ruleset;
	if (rules.is_null()) {
		rules.instantiate();
	}

	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;

	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_output_dir) : p_output_dir;
	String chunks_dir = abs_dir.path_join("chunks");
	DirAccess::make_dir_recursive_absolute(chunks_dir);

	Vector2i dims = p_blueprint->get_chunk_grid_dims();
	int total_chunks = dims.x * dims.y;
	TypedArray<Vector2i> dirty = p_blueprint->get_dirty_chunks();
	int samples = CLAMP(p_samples_per_chunk, 9, 65);

	LocalVector<ChunkBakeTask> tasks;
	tasks.resize(uint32_t(dirty.size()));
	for (int i = 0; i < dirty.size(); i++) {
		Vector2i c = dirty[i];
		tasks[uint32_t(i)].coord = c;
		tasks[uint32_t(i)].expected_hash = p_blueprint->compute_chunk_hash(c);
		tasks[uint32_t(i)].blueprint = p_blueprint.ptr();
		tasks[uint32_t(i)].ruleset = rules.ptr();
		tasks[uint32_t(i)].output_dir = chunks_dir;
		tasks[uint32_t(i)].samples_per_side = samples;
	}

	if (!tasks.is_empty()) {
		if (WorkerThreadPool *wtp = WorkerThreadPool::get_singleton()) {
			WorkerThreadPool::GroupID gid = wtp->add_native_group_task(&HybridWorldBaker::_bake_chunk_worker, &tasks, int(tasks.size()), -1, true, "HybridWorldBaker");
			wtp->wait_for_group_task_completion(gid);
		} else {
			for (uint32_t i = 0; i < tasks.size(); i++) {
				_bake_chunk_worker(&tasks, i);
			}
		}
	}

	int baked_ok = 0;
	int64_t total_foliage = 0;
	int64_t total_comp_bytes = 0;
	for (uint32_t i = 0; i < tasks.size(); i++) {
		if (tasks[i].ok) {
			p_blueprint->mark_chunk_clean(tasks[i].coord, tasks[i].expected_hash);
			baked_ok++;
			total_foliage += tasks[i].foliage_spawned;
			total_comp_bytes += tasks[i].compressed_bytes;
		}
	}

	// Write HybridWorldStreamer3D compatible world_manifest.json + HybridFloatingOrigin3D metadata.
	Dictionary manifest;
	manifest["world_size_meters"] = p_blueprint->get_world_size_meters();
	manifest["chunk_size"] = p_blueprint->get_chunk_size_meters();
	manifest["floating_origin_recommended"] = p_blueprint->get_world_size_meters() >= 4096;
	Array chunk_entries;
	for (int cz = 0; cz < dims.y; cz++) {
		for (int cx = 0; cx < dims.x; cx++) {
			Dictionary item;
			item["x"] = cx;
			item["y"] = 0;
			item["z"] = cz;
			item["path"] = chunks_dir.path_join(vformat("chunk_%d_%d.hybchunk", cx, cz));
			chunk_entries.push_back(item);
		}
	}
	manifest["chunks"] = chunk_entries;

	String manifest_path = abs_dir.path_join("world_manifest.json");
	if (Ref<FileAccess> mf = FileAccess::open(manifest_path, FileAccess::WRITE); mf.is_valid()) {
		mf->store_string(JSON::stringify(manifest, "\t"));
		mf->flush();
	}

	// Bake top-down biome minimap PNG for HybridWorldMapSystem.
	String minimap_path = abs_dir.path_join("world_minimap.png");
	Ref<Image> bmap = p_blueprint->get_macro_biome_map();
	if (bmap.is_valid()) {
		int mw = bmap->get_width();
		int mh = bmap->get_height();
		Ref<Image> mini = Image::create_empty(mw, mh, false, Image::FORMAT_RGBA8);
		const uint8_t *src = bmap->get_data().ptr();
		for (int py = 0; py < mh; py++) {
			for (int px = 0; px < mw; px++) {
				int bid = int(src[py * mw + px]);
				mini->set_pixel(px, py, rules->get_biome_rule_native(bid).map_color);
			}
		}
		mini->save_png(minimap_path);
	}

	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	double elapsed_ms = double((t1 >= t0) ? (t1 - t0) : 0) / 1000.0;

	out["ok"] = (baked_ok == int(tasks.size()));
	out["total_chunks"] = total_chunks;
	out["dirty_chunks_baked"] = baked_ok;
	out["skipped_clean_chunks"] = MAX(0, total_chunks - int(tasks.size()));
	out["elapsed_ms"] = elapsed_ms;
	out["total_foliage_instances"] = total_foliage;
	out["compressed_bytes_written"] = total_comp_bytes;
	out["manifest_path"] = manifest_path;
	out["minimap_path"] = minimap_path;
	emit_signal(SNAME("bake_completed"), out);
	return out;
}

void HybridWorldBaker::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bake_dirty_chunks", "blueprint", "ruleset", "output_dir", "samples_per_chunk"), &HybridWorldBaker::bake_dirty_chunks, DEFVAL(Ref<HybridWorldRuleSet>()), DEFVAL("user://hybrid_world_baked"), DEFVAL(17));
	ADD_SIGNAL(MethodInfo("bake_completed", PropertyInfo(Variant::DICTIONARY, "report")));
}
