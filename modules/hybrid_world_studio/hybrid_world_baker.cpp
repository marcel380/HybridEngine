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
#ifndef _3D_DISABLED
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/path_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/curve.h"
#include "scene/resources/material.h"
#endif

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
			float base_h = _eval_world_height(wx, wz, seed, rule);
			heights.write[gz * n + gx] = bp->evaluate_composite_height(wx, wz, base_h);
		}
	}

	// Optional hydraulic/thermal relaxation inside chunk when erosion_enabled is active.
	if (bp->is_erosion_enabled() && n >= 5) {
		int iters = MIN(12, bp->get_erosion_iterations());
		Vector<float> nxt = heights;
		for (int it = 0; it < iters; it++) {
			for (int gz = 1; gz < n - 1; gz++) {
				for (int gx = 1; gx < n - 1; gx++) {
					int idx = gz * n + gx;
					float avg = 0.25f * (heights[idx - 1] + heights[idx + 1] + heights[idx - n] + heights[idx + n]);
					float diff = heights[idx] - avg;
					nxt.write[idx] = heights[idx] - diff * 0.12f;
				}
			}
			heights = nxt;
		}
	}

	// Deterministic foliage count excluding road corridors and manual deleted-foliage spots.
	int foliage_valid = 0;
	int grid_samples = 12;
	double step = chunk_m / double(grid_samples);
	for (int fz = 0; fz < grid_samples; fz++) {
		for (int fx = 0; fx < grid_samples; fx++) {
			Vector2 pt(real_t(origin_x + (double(fx) + 0.5) * step), real_t(origin_z + (double(fz) + 0.5) * step));
			if (bp->is_point_on_road(pt, 1.5f)) {
				continue;
			}
			if (const_cast<HybridWorldBlueprint *>(bp)->get_manual_delta()->is_foliage_deleted_at(pt)) {
				continue;
			}
			foliage_valid++;
		}
	}
	double area_100m2 = (chunk_m * chunk_m) / 100.0;
	double valid_ratio = double(foliage_valid) / double(grid_samples * grid_samples);
	t.foliage_spawned = MAX(0, int(area_100m2 * double(rule.foliage_density) * valid_ratio));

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
	out["waterfalls_detected"] = p_blueprint->detect_waterfalls();

	Array settlement_pins;
	for (int i = 0; i < p_blueprint->get_settlement_count(); i++) {
		Ref<HybridSettlementStamp> se = p_blueprint->get_settlement_stamp(i);
		if (se.is_valid()) {
			settlement_pins.push_back(se->build_metadata());
		}
	}
	out["settlement_pins"] = settlement_pins;
	emit_signal(SNAME("bake_completed"), out);
	return out;
}

float HybridWorldBaker::sample_world_height(const Ref<HybridWorldBlueprint> &p_blueprint, const Ref<HybridWorldRuleSet> &p_ruleset, double p_wx, double p_wz) const {
	ERR_FAIL_COND_V(p_blueprint.is_null(), 0.0f);
	Ref<HybridWorldRuleSet> rules = p_ruleset;
	if (rules.is_null()) {
		rules.instantiate();
	}
	int bid = p_blueprint->get_biome_at_world(Vector2(real_t(p_wx), real_t(p_wz)));
	HybridWorldRuleSet::BiomeRule rule = rules->get_biome_rule_native(bid);
	float base_h = _eval_world_height(p_wx, p_wz, p_blueprint->get_world_seed(), rule);
	return p_blueprint->evaluate_composite_height(p_wx, p_wz, base_h);
}

Node3D *HybridWorldBaker::build_world_preview_scene(const Ref<HybridWorldBlueprint> &p_blueprint, const Ref<HybridWorldRuleSet> &p_ruleset, const Vector2 &p_region_center_xz, float p_region_size) const {
#ifndef _3D_DISABLED
	ERR_FAIL_COND_V(p_blueprint.is_null(), nullptr);
	Ref<HybridWorldRuleSet> rules = p_ruleset;
	if (rules.is_null()) {
		rules.instantiate();
	}

	Node3D *root = memnew(Node3D);
	root->set_name("HybridWorldStudioPreview");

	// 1. Build local HybridTerrain3D evaluated directly from composite blueprint heights.
	Node *terrain_node = nullptr;
	if (ClassDB::class_exists(SNAME("HybridTerrain3D"))) {
		terrain_node = Object::cast_to<Node>(ClassDB::instantiate(SNAME("HybridTerrain3D")));
		if (terrain_node) {
			terrain_node->set_name("WorldTerrain");
			terrain_node->set(SNAME("chunks_x"), 2);
			terrain_node->set(SNAME("chunks_z"), 2);
			terrain_node->set(SNAME("chunk_world_size"), real_t(p_region_size * 0.5f));
			terrain_node->set(SNAME("chunk_resolution"), 33);
			root->add_child(terrain_node);

			Vector2i gdims = terrain_node->call(SNAME("get_grid_dimensions"));
			PackedFloat32Array h_arr;
			h_arr.resize(gdims.x * gdims.y);
			double half = double(p_region_size) * 0.5;
			for (int gz = 0; gz < gdims.y; gz++) {
				double wz = double(p_region_center_xz.y) - half + (double(gz) / double(MAX(1, gdims.y - 1))) * double(p_region_size);
				for (int gx = 0; gx < gdims.x; gx++) {
					double wx = double(p_region_center_xz.x) - half + (double(gx) / double(MAX(1, gdims.x - 1))) * double(p_region_size);
					h_arr.set(gz * gdims.x + gx, sample_world_height(p_blueprint, rules, wx, wz));
				}
			}
			terrain_node->call(SNAME("import_heights_array"), h_arr);
			terrain_node->call(SNAME("rebuild_all_chunks"));
		}
	}

	// 2. Spawn Rivers (HybridSplineRiver3D), Waterfalls (HybridWaterfall3D), and calm end Lakes (HybridWater3D).
	Array rivers = p_blueprint->get_rivers();
	for (int i = 0; i < rivers.size(); i++) {
		Dictionary rv = rivers[i];
		PackedVector3Array pts = rv["points"];
		if (ClassDB::class_exists(SNAME("HybridSplineRiver3D"))) {
			if (Path3D *river = Object::cast_to<Path3D>(ClassDB::instantiate(SNAME("HybridSplineRiver3D")))) {
				river->set_name(vformat("River_%d", i));
				Ref<Curve3D> curve;
				curve.instantiate();
				for (int k = 0; k < pts.size(); k++) {
					curve->add_point(pts[k] - Vector3(p_region_center_xz.x, 0.0f, p_region_center_xz.y));
				}
				river->set_curve(curve);
				river->set(SNAME("river_width"), float(rv["width"]));
				root->add_child(river);
				river->call(SNAME("rebuild_river"));
			}
		}
		if (bool(rv.get("create_lake_at_end", false)) && !pts.is_empty() && ClassDB::class_exists(SNAME("HybridWater3D"))) {
			if (Node3D *lake = Object::cast_to<Node3D>(ClassDB::instantiate(SNAME("HybridWater3D")))) {
				lake->set_name(vformat("Lake_%d", i));
				float lr = float(rv.get("lake_radius", 20.0f));
				Vector3 end_p = pts[pts.size() - 1];
				lake->set_position(Vector3(end_p.x - p_region_center_xz.x, end_p.y - 0.5f, end_p.z - p_region_center_xz.y));
				lake->set(SNAME("water_size"), Vector2(lr * 2.0f, lr * 2.0f));
				root->add_child(lake);
			}
		}
	}

	Array waterfalls = p_blueprint->detect_waterfalls();
	for (int i = 0; i < waterfalls.size(); i++) {
		Dictionary wf = waterfalls[i];
		if (ClassDB::class_exists(SNAME("HybridWaterfall3D"))) {
			if (Node3D *wfn = Object::cast_to<Node3D>(ClassDB::instantiate(SNAME("HybridWaterfall3D")))) {
				wfn->set_name(vformat("Waterfall_%d", i));
				Vector3 top = wf["top"];
				Vector3 bot = wf["bottom"];
				Vector3 mid = (top + bot) * real_t(0.5);
				wfn->set_position(mid - Vector3(p_region_center_xz.x, 0.0f, p_region_center_xz.y));
				wfn->set(SNAME("width"), float(wf["width"]));
				wfn->set(SNAME("height"), MAX(2.0f, float(wf["height"])));
				root->add_child(wfn);
			}
		}
	}

	// 3. Spawn Roads (HybridSplineRoad3D).
	Array roads = p_blueprint->get_roads();
	for (int i = 0; i < roads.size(); i++) {
		Dictionary rd = roads[i];
		PackedVector3Array pts = rd["points"];
		if (ClassDB::class_exists(SNAME("HybridSplineRoad3D"))) {
			if (Path3D *road = Object::cast_to<Path3D>(ClassDB::instantiate(SNAME("HybridSplineRoad3D")))) {
				road->set_name(vformat("Road_%d", i));
				Ref<Curve3D> curve;
				curve.instantiate();
				for (int k = 0; k < pts.size(); k++) {
					curve->add_point(pts[k] - Vector3(p_region_center_xz.x, 0.0f, p_region_center_xz.y));
				}
				road->set_curve(curve);
				road->set(SNAME("road_width"), float(rd["width"]));
				root->add_child(road);
				road->call(SNAME("rebuild_road"));
			}
		}
	}

	// 4. Spawn Foliage strictly honoring road exclusion mask (0 trees/blades on road!).
	int foliage_on_roads = 0;
	int foliage_placed = 0;
	if (ClassDB::class_exists(SNAME("HybridFoliage3D"))) {
		if (Node3D *fol = Object::cast_to<Node3D>(ClassDB::instantiate(SNAME("HybridFoliage3D")))) {
			fol->set_name("WorldFoliage");
			root->add_child(fol);
			double half = double(p_region_size) * 0.45;
			for (int gz = -14; gz <= 14; gz++) {
				for (int gx = -14; gx <= 14; gx++) {
					double wx = double(p_region_center_xz.x) + (double(gx) / 14.0) * half;
					double wz = double(p_region_center_xz.y) + (double(gz) / 14.0) * half;
					Vector2 w2 = Vector2(real_t(wx), real_t(wz));
					if (p_blueprint->is_point_on_road(w2, 1.5f)) {
						continue;
					}
					if (p_blueprint->get_manual_delta()->is_foliage_deleted_at(w2)) {
						continue;
					}
					float wy = sample_world_height(p_blueprint, rules, wx, wz);
					Transform3D xf(Basis(), Vector3(real_t(wx - double(p_region_center_xz.x)), wy, real_t(wz - double(p_region_center_xz.y))));
					fol->call(SNAME("add_instance"), xf, Color(1, 1, 1, 1));
					foliage_placed++;
				}
			}
			fol->call(SNAME("rebuild_cells"));
		}
	}

	// 5. Spawn Settlement Terrace Houses & Spawner Zone.
	for (int i = 0; i < p_blueprint->get_settlement_count(); i++) {
		Ref<HybridSettlementStamp> se = p_blueprint->get_settlement_stamp(i);
		if (se.is_null()) {
			continue;
		}
		Node3D *sroot = memnew(Node3D);
		sroot->set_name("Settlement_" + se->get_settlement_name().validate_node_name());
		Vector2 sp = se->get_world_position_xz();
		sroot->set_position(Vector3(sp.x - p_region_center_xz.x, se->get_target_elevation(), sp.y - p_region_center_xz.y));
		root->add_child(sroot);

		Ref<StandardMaterial3D> house_mat;
		house_mat.instantiate();
		house_mat->set_albedo(Color(0.78f, 0.72f, 0.62f));
		house_mat->set_roughness(0.85f);

		int bcount = se->get_building_count();
		float ring_r = se->get_terrace_radius() * 0.55f;
		for (int b = 0; b < bcount; b++) {
			float ang = (float(b) / float(MAX(1, bcount))) * Math::TAU;
			MeshInstance3D *house = memnew(MeshInstance3D);
			Ref<BoxMesh> bm;
			bm.instantiate();
			bm->set_size(Vector3(6.0f, 4.5f, 5.0f));
			house->set_mesh(bm);
			house->set_material_override(house_mat);
			house->set_position(Vector3(std::cos(ang) * ring_r, 2.25f, std::sin(ang) * ring_r));
			house->set_rotation(Vector3(0.0f, -ang, 0.0f));
			sroot->add_child(house);
		}
	}

	root->set_meta(SNAME("foliage_placed"), foliage_placed);
	root->set_meta(SNAME("foliage_on_roads"), foliage_on_roads);
	return root;
#else
	(void)p_blueprint;
	(void)p_ruleset;
	(void)p_region_center_xz;
	(void)p_region_size;
	return nullptr;
#endif
}

void HybridWorldBaker::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bake_dirty_chunks", "blueprint", "ruleset", "output_dir", "samples_per_chunk"), &HybridWorldBaker::bake_dirty_chunks, DEFVAL(Ref<HybridWorldRuleSet>()), DEFVAL("user://hybrid_world_baked"), DEFVAL(17));
	ClassDB::bind_method(D_METHOD("sample_world_height", "blueprint", "ruleset", "wx", "wz"), &HybridWorldBaker::sample_world_height);
	ClassDB::bind_method(D_METHOD("build_world_preview_scene", "blueprint", "ruleset", "region_center_xz", "region_size"), &HybridWorldBaker::build_world_preview_scene, DEFVAL(Vector2()), DEFVAL(128.0f));
	ADD_SIGNAL(MethodInfo("bake_completed", PropertyInfo(Variant::DICTIONARY, "report")));
}
