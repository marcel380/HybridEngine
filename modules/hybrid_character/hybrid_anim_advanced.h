/**************************************************************************/
/*  hybrid_anim_advanced.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/animation.h"

class MeshInstance3D;
class Skeleton3D;

// T043: Live Runtime Retargeter between humanoid Skeleton3D rigs of different proportions.
class HybridRuntimeRetargeter : public Node3D {
	GDCLASS(HybridRuntimeRetargeter, Node3D);

private:
	struct BoneLink {
		int src_idx = -1;
		int dst_idx = -1;
		Quaternion src_rest_inv;
		Quaternion dst_rest;
		bool is_root_hips = false;
	};

	bool enabled = true;
	NodePath source_skeleton_path;
	NodePath target_skeleton_path;
	float leg_height_ratio = 1.0f;
	float shoulder_width_ratio = 1.0f;
	Vector<BoneLink> bone_links;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	void set_source_skeleton_path(const NodePath &p_path) { source_skeleton_path = p_path; }
	NodePath get_source_skeleton_path() const { return source_skeleton_path; }

	void set_target_skeleton_path(const NodePath &p_path) { target_skeleton_path = p_path; }
	NodePath get_target_skeleton_path() const { return target_skeleton_path; }

	Dictionary calibrate_proportions(Skeleton3D *p_source = nullptr, Skeleton3D *p_target = nullptr);
	int retarget_pose_now(Skeleton3D *p_source = nullptr, Skeleton3D *p_target = nullptr);
	float get_leg_height_ratio() const { return leg_height_ratio; }
	float get_shoulder_width_ratio() const { return shoulder_width_ratio; }
	int get_mapped_bone_count() const { return bone_links.size(); }

	HybridRuntimeRetargeter() = default;
};

// T044: Pose-Driven Corrective Blendshapes (prevents shoulder/hip/knee mesh collapse at extreme joint angles).
class HybridPoseCorrective3D : public Node3D {
	GDCLASS(HybridPoseCorrective3D, Node3D);

private:
	struct CorrectiveRule {
		String bone_name;
		StringName blendshape_name;
		Vector3 axis = Vector3(1, 0, 0);
		float min_deg = 25.0f;
		float max_deg = 120.0f;
		float max_weight = 1.0f;
		float last_weight = 0.0f;
	};

	bool enabled = true;
	NodePath skeleton_path;
	NodePath target_mesh_path;
	Vector<CorrectiveRule> rules;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	void set_skeleton_path(const NodePath &p_path) { skeleton_path = p_path; }
	NodePath get_skeleton_path() const { return skeleton_path; }

	void set_target_mesh_path(const NodePath &p_path) { target_mesh_path = p_path; }
	NodePath get_target_mesh_path() const { return target_mesh_path; }

	void add_corrective_rule(const String &p_bone_name, const StringName &p_blendshape, const Vector3 &p_axis = Vector3(1, 0, 0), float p_min_deg = 25.0f, float p_max_deg = 120.0f, float p_max_weight = 1.0f);
	void clear_rules();
	Dictionary evaluate_correctives(Skeleton3D *p_skel = nullptr, MeshInstance3D *p_mesh = nullptr);
	int get_rule_count() const { return rules.size(); }

	HybridPoseCorrective3D() = default;
};

// T045: Animation Compressor using Smallest-Three 48-bit Quaternion Quantization & keyframe pruning.
class HybridAnimCompressor : public RefCounted {
	GDCLASS(HybridAnimCompressor, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedByteArray pack_quaternion_48(const Quaternion &p_q);
	static Quaternion unpack_quaternion_48(const PackedByteArray &p_bytes, int p_byte_offset = 0);
	static Dictionary compress_animation(const Ref<Animation> &p_anim, float p_rot_tolerance_deg = 0.25f, float p_pos_tolerance = 0.002f);
	static Ref<Animation> decompress_animation(const Dictionary &p_compressed);

	HybridAnimCompressor() = default;
};

// T046: On-Demand Animation Clip Streamer (keeps locomotion resident, streams heavy cinematics/abilities under LRU cap).
class HybridAnimStreamer : public Node {
	GDCLASS(HybridAnimStreamer, Node);

private:
	struct ClipEntry {
		StringName name;
		String resource_path;
		Ref<Animation> anim;
		bool resident = false;
		bool loaded = false;
		uint64_t last_used_tick = 0;
		int priority = 0;
	};

	int max_streamed_clips = 8;
	uint64_t access_counter = 0;
	HashMap<StringName, ClipEntry> clips;

	void _evict_lru_if_needed();

protected:
	static void _bind_methods();

public:
	void set_max_streamed_clips(int p_max) { max_streamed_clips = CLAMP(p_max, 1, 256); }
	int get_max_streamed_clips() const { return max_streamed_clips; }

	void register_resident_clip(const StringName &p_name, const Ref<Animation> &p_anim);
	void register_streamed_clip(const StringName &p_name, const String &p_resource_path, const Ref<Animation> &p_fallback_anim = Ref<Animation>(), int p_priority = 0);
	Ref<Animation> request_clip(const StringName &p_name);
	void release_clip(const StringName &p_name);
	bool is_clip_loaded(const StringName &p_name) const;
	Dictionary get_stats() const;

	HybridAnimStreamer() = default;
};

#endif // _3D_DISABLED
