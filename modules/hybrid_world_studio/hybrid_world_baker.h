/**************************************************************************/
/*  hybrid_world_baker.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "hybrid_world_blueprint.h"
#include "hybrid_world_ruleset.h"

#include "core/object/object.h"
#include "core/variant/dictionary.h"

class Node3D;

// HybridWorldStudio Phase 1 MVP: Parallel incremental chunk baker over WorkerThreadPool.
class HybridWorldBaker : public Object {
	GDCLASS(HybridWorldBaker, Object);

private:
	struct ChunkBakeTask {
		Vector2i coord;
		uint64_t expected_hash = 0;
		const HybridWorldBlueprint *blueprint = nullptr;
		const HybridWorldRuleSet *ruleset = nullptr;
		String output_dir;
		int samples_per_side = 17;
		int foliage_spawned = 0;
		int64_t compressed_bytes = 0;
		String chunk_file;
		bool ok = false;
	};

	static inline HybridWorldBaker *singleton = nullptr;

	static float _eval_world_height(double p_wx, double p_wz, int p_seed, const HybridWorldRuleSet::BiomeRule &p_rule);
	static void _bake_chunk_worker(void *p_userdata, uint32_t p_index);

protected:
	static void _bind_methods();

public:
	static HybridWorldBaker *get_singleton() { return singleton; }

	Dictionary bake_dirty_chunks(
			const Ref<HybridWorldBlueprint> &p_blueprint,
			const Ref<HybridWorldRuleSet> &p_ruleset,
			const String &p_output_dir = "user://hybrid_world_baked",
			int p_samples_per_chunk = 17);

	float sample_world_height(
			const Ref<HybridWorldBlueprint> &p_blueprint,
			const Ref<HybridWorldRuleSet> &p_ruleset,
			double p_wx,
			double p_wz) const;

	Node3D *build_world_preview_scene(
			const Ref<HybridWorldBlueprint> &p_blueprint,
			const Ref<HybridWorldRuleSet> &p_ruleset,
			const Vector2 &p_region_center_xz = Vector2(),
			float p_region_size = 128.0f) const;

	HybridWorldBaker();
	~HybridWorldBaker();
};
