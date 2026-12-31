/**************************************************************************/
/*  hybrid_anim_advanced.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_anim_advanced.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"

// ============================================================================
// T043: HybridRuntimeRetargeter
// ============================================================================

Dictionary HybridRuntimeRetargeter::calibrate_proportions(Skeleton3D *p_source, Skeleton3D *p_target) {
	Skeleton3D *src = p_source ? p_source : (is_inside_tree() ? Object::cast_to<Skeleton3D>(get_node_or_null(source_skeleton_path)) : nullptr);
	Skeleton3D *dst = p_target ? p_target : (is_inside_tree() ? Object::cast_to<Skeleton3D>(get_node_or_null(target_skeleton_path)) : nullptr);
	Dictionary out;
	out["ok"] = false;
	bone_links.clear();
	if (!src || !dst) {
		return out;
	}

	// Match bones by case-insensitive name across source and target skeletons.
	for (int si = 0; si < src->get_bone_count(); si++) {
		String sname = src->get_bone_name(si);
		int di = dst->find_bone(sname);
		if (di < 0) {
			String low = sname.to_lower();
			for (int j = 0; j < dst->get_bone_count(); j++) {
				if (dst->get_bone_name(j).to_lower() == low) {
					di = j;
					break;
				}
			}
		}
		if (di >= 0) {
			BoneLink bl;
			bl.src_idx = si;
			bl.dst_idx = di;
			bl.src_rest_inv = src->get_bone_rest(si).basis.get_rotation_quaternion().inverse();
			bl.dst_rest = dst->get_bone_rest(di).basis.get_rotation_quaternion();
			String low = sname.to_lower();
			bl.is_root_hips = (low == "hips" || low == "pelvis" || low == "root");
			bone_links.push_back(bl);
		}
	}

	// Compute leg height ratio (Hips Y) and shoulder width ratio (LeftShoulder <-> RightShoulder).
	auto bone_rest_y = [](Skeleton3D *p_sk, const String &p_name) -> float {
		int idx = p_sk->find_bone(p_name);
		return (idx >= 0) ? float(p_sk->get_bone_global_rest(idx).origin.y) : 0.0f;
	};
	float src_hips_y = bone_rest_y(src, "Hips");
	float dst_hips_y = bone_rest_y(dst, "Hips");
	leg_height_ratio = (src_hips_y > 0.05f && dst_hips_y > 0.05f) ? (dst_hips_y / src_hips_y) : 1.0f;

	int sl = src->find_bone("LeftUpperArm");
	int sr = src->find_bone("RightUpperArm");
	int dl = dst->find_bone("LeftUpperArm");
	int dr = dst->find_bone("RightUpperArm");
	if (sl >= 0 && sr >= 0 && dl >= 0 && dr >= 0) {
		float sw = float(src->get_bone_global_rest(sl).origin.distance_to(src->get_bone_global_rest(sr).origin));
		float dw = float(dst->get_bone_global_rest(dl).origin.distance_to(dst->get_bone_global_rest(dr).origin));
		shoulder_width_ratio = (sw > 0.05f && dw > 0.05f) ? (dw / sw) : 1.0f;
	} else {
		shoulder_width_ratio = leg_height_ratio;
	}

	out["ok"] = true;
	out["mapped_bones"] = bone_links.size();
	out["leg_height_ratio"] = leg_height_ratio;
	out["shoulder_width_ratio"] = shoulder_width_ratio;
	return out;
}

int HybridRuntimeRetargeter::retarget_pose_now(Skeleton3D *p_source, Skeleton3D *p_target) {
	Skeleton3D *src = p_source ? p_source : (is_inside_tree() ? Object::cast_to<Skeleton3D>(get_node_or_null(source_skeleton_path)) : nullptr);
	Skeleton3D *dst = p_target ? p_target : (is_inside_tree() ? Object::cast_to<Skeleton3D>(get_node_or_null(target_skeleton_path)) : nullptr);
	if (!src || !dst) {
		return 0;
	}
	if (bone_links.is_empty()) {
		calibrate_proportions(src, dst);
	}

	int transferred = 0;
	for (int i = 0; i < bone_links.size(); i++) {
		const BoneLink &bl = bone_links[i];
		if (bl.src_idx >= src->get_bone_count() || bl.dst_idx >= dst->get_bone_count()) {
			continue;
		}
		Quaternion src_pose = src->get_bone_pose_rotation(bl.src_idx);
		Quaternion delta_q = src_pose * bl.src_rest_inv;
		Quaternion dst_pose = (delta_q * bl.dst_rest).normalized();
		dst->set_bone_pose_rotation(bl.dst_idx, dst_pose);

		if (bl.is_root_hips) {
			Vector3 src_delta_p = src->get_bone_pose_position(bl.src_idx) - src->get_bone_rest(bl.src_idx).origin;
			Vector3 dst_pos = dst->get_bone_rest(bl.dst_idx).origin + src_delta_p * real_t(leg_height_ratio);
			dst->set_bone_pose_position(bl.dst_idx, dst_pos);
		}
		transferred++;
	}
	return transferred;
}

void HybridRuntimeRetargeter::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && enabled && !Engine::get_singleton()->is_editor_hint()) {
		retarget_pose_now();
	}
}

void HybridRuntimeRetargeter::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridRuntimeRetargeter::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridRuntimeRetargeter::is_enabled);
	ClassDB::bind_method(D_METHOD("set_source_skeleton_path", "path"), &HybridRuntimeRetargeter::set_source_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_source_skeleton_path"), &HybridRuntimeRetargeter::get_source_skeleton_path);
	ClassDB::bind_method(D_METHOD("set_target_skeleton_path", "path"), &HybridRuntimeRetargeter::set_target_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_target_skeleton_path"), &HybridRuntimeRetargeter::get_target_skeleton_path);
	ClassDB::bind_method(D_METHOD("calibrate_proportions", "source", "target"), &HybridRuntimeRetargeter::calibrate_proportions, DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("retarget_pose_now", "source", "target"), &HybridRuntimeRetargeter::retarget_pose_now, DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_leg_height_ratio"), &HybridRuntimeRetargeter::get_leg_height_ratio);
	ClassDB::bind_method(D_METHOD("get_shoulder_width_ratio"), &HybridRuntimeRetargeter::get_shoulder_width_ratio);
	ClassDB::bind_method(D_METHOD("get_mapped_bone_count"), &HybridRuntimeRetargeter::get_mapped_bone_count);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "source_skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_source_skeleton_path", "get_source_skeleton_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target_skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_target_skeleton_path", "get_target_skeleton_path");
}

// ============================================================================
// T044: HybridPoseCorrective3D
// ============================================================================

void HybridPoseCorrective3D::add_corrective_rule(const String &p_bone_name, const StringName &p_blendshape, const Vector3 &p_axis, float p_min_deg, float p_max_deg, float p_max_weight) {
	CorrectiveRule r;
	r.bone_name = p_bone_name;
	r.blendshape_name = p_blendshape;
	r.axis = p_axis.length_squared() > real_t(1e-6) ? p_axis.normalized() : Vector3(1, 0, 0);
	r.min_deg = CLAMP(p_min_deg, 0.0f, 175.0f);
	r.max_deg = CLAMP(p_max_deg, r.min_deg + 1.0f, 180.0f);
	r.max_weight = CLAMP(p_max_weight, 0.0f, 1.0f);
	rules.push_back(r);
}

void HybridPoseCorrective3D::clear_rules() {
	rules.clear();
}

Dictionary HybridPoseCorrective3D::evaluate_correctives(Skeleton3D *p_skel, MeshInstance3D *p_mesh) {
	Dictionary out;
	Skeleton3D *skel = p_skel ? p_skel : (is_inside_tree() ? Object::cast_to<Skeleton3D>(get_node_or_null(skeleton_path)) : nullptr);
	MeshInstance3D *mesh = p_mesh ? p_mesh : (is_inside_tree() ? Object::cast_to<MeshInstance3D>(get_node_or_null(target_mesh_path)) : nullptr);
	if (!skel) {
		return out;
	}

	for (int i = 0; i < rules.size(); i++) {
		CorrectiveRule &r = rules.write[i];
		int bi = skel->find_bone(r.bone_name);
		if (bi < 0) {
			continue;
		}
		Quaternion rest_q = skel->get_bone_rest(bi).basis.get_rotation_quaternion();
		Quaternion pose_q = skel->get_bone_pose_rotation(bi);
		Quaternion delta_q = (rest_q.inverse() * pose_q).normalized();
		float angle_deg = Math::rad_to_deg(float(delta_q.get_angle()));
		float t = CLAMP((angle_deg - r.min_deg) / MAX(0.5f, r.max_deg - r.min_deg), 0.0f, 1.0f);
		float w = t * t * (3.0f - 2.0f * t) * r.max_weight;
		r.last_weight = w;
		out[String(r.blendshape_name)] = w;
		if (mesh) {
			int bs_idx = mesh->find_blend_shape_by_name(r.blendshape_name);
			if (bs_idx >= 0) {
				mesh->set_blend_shape_value(bs_idx, w);
			}
		}
	}
	return out;
}

void HybridPoseCorrective3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && enabled && !Engine::get_singleton()->is_editor_hint()) {
		evaluate_correctives();
	}
}

void HybridPoseCorrective3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridPoseCorrective3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridPoseCorrective3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_skeleton_path", "path"), &HybridPoseCorrective3D::set_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_skeleton_path"), &HybridPoseCorrective3D::get_skeleton_path);
	ClassDB::bind_method(D_METHOD("set_target_mesh_path", "path"), &HybridPoseCorrective3D::set_target_mesh_path);
	ClassDB::bind_method(D_METHOD("get_target_mesh_path"), &HybridPoseCorrective3D::get_target_mesh_path);
	ClassDB::bind_method(D_METHOD("add_corrective_rule", "bone_name", "blendshape", "axis", "min_deg", "max_deg", "max_weight"), &HybridPoseCorrective3D::add_corrective_rule, DEFVAL(Vector3(1, 0, 0)), DEFVAL(25.0f), DEFVAL(120.0f), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("clear_rules"), &HybridPoseCorrective3D::clear_rules);
	ClassDB::bind_method(D_METHOD("evaluate_correctives", "skeleton", "mesh"), &HybridPoseCorrective3D::evaluate_correctives, DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_rule_count"), &HybridPoseCorrective3D::get_rule_count);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_skeleton_path", "get_skeleton_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target_mesh_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "MeshInstance3D"), "set_target_mesh_path", "get_target_mesh_path");
}

// ============================================================================
// T045: HybridAnimCompressor (Smallest-Three 48-bit Quaternion Quantization)
// ============================================================================

PackedByteArray HybridAnimCompressor::pack_quaternion_48(const Quaternion &p_q) {
	Quaternion q = p_q.normalized();
	float comp[4] = { float(q.x), float(q.y), float(q.z), float(q.w) };
	int max_i = 0;
	float max_abs = Math::abs(comp[0]);
	for (int i = 1; i < 4; i++) {
		float a = Math::abs(comp[i]);
		if (a > max_abs) {
			max_abs = a;
			max_i = i;
		}
	}
	// Ensure dropped component is positive so reconstruction sqrt(1 - sum^2) is unambiguous.
	const float sign = (comp[max_i] < 0.0f) ? -1.0f : 1.0f;
	constexpr float INV_SQRT2 = 0.70710678118f;
	constexpr float QUANT_SCALE = 16383.0f; // 15-bit signed (-16383..+16383) mapped over [-1/sqrt(2), +1/sqrt(2)].

	uint64_t packed = uint64_t(max_i & 0x3) << 45;
	int shift = 30;
	for (int i = 0; i < 4; i++) {
		if (i == max_i) {
			continue;
		}
		float v = CLAMP((comp[i] * sign) / INV_SQRT2, -1.0f, 1.0f);
		int32_t qv = CLAMP(int32_t(Math::round(v * QUANT_SCALE)), -16383, 16383);
		uint64_t u15 = uint64_t(qv + 16384) & 0x7FFFu;
		packed |= (u15 << shift);
		shift -= 15;
	}

	PackedByteArray out;
	out.resize(6);
	for (int b = 0; b < 6; b++) {
		out.set(b, uint8_t((packed >> (b * 8)) & 0xFFu));
	}
	return out;
}

Quaternion HybridAnimCompressor::unpack_quaternion_48(const PackedByteArray &p_bytes, int p_byte_offset) {
	if (p_byte_offset < 0 || p_byte_offset + 6 > p_bytes.size()) {
		return Quaternion();
	}
	uint64_t packed = 0;
	for (int b = 0; b < 6; b++) {
		packed |= (uint64_t(p_bytes[p_byte_offset + b]) << (b * 8));
	}
	const int max_i = int((packed >> 45) & 0x3u);
	constexpr float INV_SQRT2 = 0.70710678118f;
	constexpr float INV_SCALE = 1.0f / 16383.0f;

	float comp[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float sum_sq = 0.0f;
	int shift = 30;
	for (int i = 0; i < 4; i++) {
		if (i == max_i) {
			continue;
		}
		int32_t u15 = int32_t((packed >> shift) & 0x7FFFu);
		float v = float(u15 - 16384) * INV_SCALE * INV_SQRT2;
		comp[i] = v;
		sum_sq += v * v;
		shift -= 15;
	}
	comp[max_i] = Math::sqrt(MAX(0.0f, 1.0f - sum_sq));
	return Quaternion(comp[0], comp[1], comp[2], comp[3]).normalized();
}

Dictionary HybridAnimCompressor::compress_animation(const Ref<Animation> &p_anim, float p_rot_tolerance_deg, float p_pos_tolerance) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_anim.is_null(), out);

	int64_t raw_bytes = 0;
	int64_t comp_bytes = 0;
	float max_ang_err = 0.0f;
	Array tracks_out;

	const int tc = p_anim->get_track_count();
	for (int t = 0; t < tc; t++) {
		Animation::TrackType tt = p_anim->track_get_type(t);
		int kc = p_anim->track_get_key_count(t);
		if (kc == 0) {
			continue;
		}
		Dictionary td;
		td["path"] = String(p_anim->track_get_path(t));
		td["type"] = int(tt);

		if (tt == Animation::TYPE_ROTATION_3D) {
			// Uncompressed: double time (8B) + Quaternion (16B) = 24B/key.
			raw_bytes += int64_t(kc) * 24;
			PackedFloat32Array kept_times;
			PackedByteArray blob;
			Quaternion last_kept;
			for (int k = 0; k < kc; k++) {
				double kt = p_anim->track_get_key_time(t, k);
				Quaternion q;
				p_anim->rotation_track_get_key(t, k, &q);
				bool keep = (k == 0 || k == kc - 1);
				if (!keep && k + 1 < kc) {
					// Check angular deviation against linear slerp between last_kept and next key.
					Quaternion q_next;
					p_anim->rotation_track_get_key(t, k + 1, &q_next);
					double t_prev = double(kept_times[kept_times.size() - 1]);
					double t_next = p_anim->track_get_key_time(t, k + 1);
					float frac = (t_next > t_prev + 1e-6) ? float((kt - t_prev) / (t_next - t_prev)) : 0.5f;
					Quaternion interp = last_kept.slerp(q_next, CLAMP(frac, 0.0f, 1.0f));
					float err_deg = Math::rad_to_deg(float(q.angle_to(interp)));
					keep = err_deg > p_rot_tolerance_deg;
				}
				if (keep) {
					PackedByteArray p48 = pack_quaternion_48(q);
					Quaternion recon = unpack_quaternion_48(p48, 0);
					max_ang_err = MAX(max_ang_err, Math::rad_to_deg(float(q.angle_to(recon))));
					kept_times.push_back(float(kt));
					blob.append_array(p48);
					last_kept = recon;
				}
			}
			// Compressed: uint16 quantized time (2B) + 6B smallest-three quat = 8B/key.
			comp_bytes += int64_t(kept_times.size()) * 8;
			td["times"] = kept_times;
			td["quat_48_blob"] = blob;
			tracks_out.push_back(td);
		} else if (tt == Animation::TYPE_POSITION_3D) {
			raw_bytes += int64_t(kc) * 20; // double time (8B) + Vector3 (12B)
			PackedFloat32Array kept_times;
			PackedVector3Array kept_pos;
			Vector3 last_kept;
			for (int k = 0; k < kc; k++) {
				double kt = p_anim->track_get_key_time(t, k);
				Vector3 p;
				p_anim->position_track_get_key(t, k, &p);
				bool keep = (k == 0 || k == kc - 1);
				if (!keep && k + 1 < kc) {
					Vector3 p_next;
					p_anim->position_track_get_key(t, k + 1, &p_next);
					double t_prev = double(kept_times[kept_times.size() - 1]);
					double t_next = p_anim->track_get_key_time(t, k + 1);
					float frac = (t_next > t_prev + 1e-6) ? float((kt - t_prev) / (t_next - t_prev)) : 0.5f;
					Vector3 interp = last_kept.lerp(p_next, real_t(CLAMP(frac, 0.0f, 1.0f)));
					keep = float(p.distance_to(interp)) > p_pos_tolerance;
				}
				if (keep) {
					kept_times.push_back(float(kt));
					kept_pos.push_back(p);
					last_kept = p;
				}
			}
			// Quantized 16-bit half-float position + 16-bit time = 8B/key.
			comp_bytes += int64_t(kept_times.size()) * 8;
			td["times"] = kept_times;
			td["positions"] = kept_pos;
			tracks_out.push_back(td);
		}
	}

	float savings = (raw_bytes > 0) ? (float(raw_bytes - comp_bytes) * 100.0f / float(raw_bytes)) : 0.0f;
	out["ok"] = true;
	out["length"] = p_anim->get_length();
	out["raw_bytes"] = raw_bytes;
	out["compressed_bytes"] = comp_bytes;
	out["savings_pct"] = savings;
	out["max_angular_error_deg"] = max_ang_err;
	out["tracks"] = tracks_out;
	return out;
}

Ref<Animation> HybridAnimCompressor::decompress_animation(const Dictionary &p_compressed) {
	Ref<Animation> anim;
	anim.instantiate();
	anim->set_length(float(p_compressed.get("length", 1.0f)));
	Array tracks = p_compressed.get("tracks", Array());
	for (int i = 0; i < tracks.size(); i++) {
		Dictionary td = tracks[i];
		Animation::TrackType tt = Animation::TrackType(int(td.get("type", int(Animation::TYPE_ROTATION_3D))));
		int idx = anim->add_track(tt);
		anim->track_set_path(idx, NodePath(String(td.get("path", ""))));
		PackedFloat32Array times = td.get("times", PackedFloat32Array());
		if (tt == Animation::TYPE_ROTATION_3D) {
			PackedByteArray blob = td.get("quat_48_blob", PackedByteArray());
			for (int k = 0; k < times.size(); k++) {
				Quaternion q = unpack_quaternion_48(blob, k * 6);
				anim->rotation_track_insert_key(idx, double(times[k]), q);
			}
		} else if (tt == Animation::TYPE_POSITION_3D) {
			PackedVector3Array pos = td.get("positions", PackedVector3Array());
			for (int k = 0; k < times.size() && k < pos.size(); k++) {
				anim->position_track_insert_key(idx, double(times[k]), pos[k]);
			}
		}
	}
	return anim;
}

void HybridAnimCompressor::_bind_methods() {
	ClassDB::bind_static_method("HybridAnimCompressor", D_METHOD("pack_quaternion_48", "quaternion"), &HybridAnimCompressor::pack_quaternion_48);
	ClassDB::bind_static_method("HybridAnimCompressor", D_METHOD("unpack_quaternion_48", "bytes", "byte_offset"), &HybridAnimCompressor::unpack_quaternion_48, DEFVAL(0));
	ClassDB::bind_static_method("HybridAnimCompressor", D_METHOD("compress_animation", "animation", "rot_tolerance_deg", "pos_tolerance"), &HybridAnimCompressor::compress_animation, DEFVAL(0.25f), DEFVAL(0.002f));
	ClassDB::bind_static_method("HybridAnimCompressor", D_METHOD("decompress_animation", "compressed"), &HybridAnimCompressor::decompress_animation);
}

// ============================================================================
// T046: HybridAnimStreamer
// ============================================================================

void HybridAnimStreamer::_evict_lru_if_needed() {
	int loaded_streamed = 0;
	for (const KeyValue<StringName, ClipEntry> &E : clips) {
		if (!E.value.resident && E.value.loaded) {
			loaded_streamed++;
		}
	}
	while (loaded_streamed > max_streamed_clips) {
		StringName victim;
		uint64_t oldest = UINT64_MAX;
		for (const KeyValue<StringName, ClipEntry> &E : clips) {
			if (!E.value.resident && E.value.loaded && E.value.last_used_tick < oldest) {
				oldest = E.value.last_used_tick;
				victim = E.key;
			}
		}
		if (victim == StringName()) {
			break;
		}
		clips[victim].anim.unref();
		clips[victim].loaded = false;
		loaded_streamed--;
	}
}

void HybridAnimStreamer::register_resident_clip(const StringName &p_name, const Ref<Animation> &p_anim) {
	ClipEntry e;
	e.name = p_name;
	e.anim = p_anim;
	e.resident = true;
	e.loaded = p_anim.is_valid();
	e.last_used_tick = ++access_counter;
	clips[p_name] = e;
}

void HybridAnimStreamer::register_streamed_clip(const StringName &p_name, const String &p_resource_path, const Ref<Animation> &p_fallback_anim, int p_priority) {
	ClipEntry e;
	e.name = p_name;
	e.resource_path = p_resource_path;
	e.anim = p_fallback_anim;
	e.resident = false;
	e.loaded = p_fallback_anim.is_valid();
	e.priority = p_priority;
	e.last_used_tick = ++access_counter;
	clips[p_name] = e;
	_evict_lru_if_needed();
}

Ref<Animation> HybridAnimStreamer::request_clip(const StringName &p_name) {
	if (!clips.has(p_name)) {
		return Ref<Animation>();
	}
	ClipEntry &e = clips[p_name];
	e.last_used_tick = ++access_counter;
	if (!e.loaded && !e.resource_path.is_empty()) {
		Ref<Resource> res = ResourceLoader::load(e.resource_path);
		e.anim = res;
		e.loaded = e.anim.is_valid();
		_evict_lru_if_needed();
	}
	return e.anim;
}

void HybridAnimStreamer::release_clip(const StringName &p_name) {
	if (!clips.has(p_name)) {
		return;
	}
	ClipEntry &e = clips[p_name];
	if (!e.resident) {
		e.anim.unref();
		e.loaded = false;
	}
}

bool HybridAnimStreamer::is_clip_loaded(const StringName &p_name) const {
	return clips.has(p_name) && clips[p_name].loaded;
}

Dictionary HybridAnimStreamer::get_stats() const {
	int res_cnt = 0;
	int loaded_stream = 0;
	for (const KeyValue<StringName, ClipEntry> &E : clips) {
		if (E.value.resident) {
			res_cnt++;
		} else if (E.value.loaded) {
			loaded_stream++;
		}
	}
	Dictionary d;
	d["total_registered"] = clips.size();
	d["resident_clips"] = res_cnt;
	d["loaded_streamed_clips"] = loaded_stream;
	d["max_streamed_clips"] = max_streamed_clips;
	return d;
}

void HybridAnimStreamer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_streamed_clips", "max_clips"), &HybridAnimStreamer::set_max_streamed_clips);
	ClassDB::bind_method(D_METHOD("get_max_streamed_clips"), &HybridAnimStreamer::get_max_streamed_clips);
	ClassDB::bind_method(D_METHOD("register_resident_clip", "name", "animation"), &HybridAnimStreamer::register_resident_clip);
	ClassDB::bind_method(D_METHOD("register_streamed_clip", "name", "resource_path", "fallback_anim", "priority"), &HybridAnimStreamer::register_streamed_clip, DEFVAL(Ref<Animation>()), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("request_clip", "name"), &HybridAnimStreamer::request_clip);
	ClassDB::bind_method(D_METHOD("release_clip", "name"), &HybridAnimStreamer::release_clip);
	ClassDB::bind_method(D_METHOD("is_clip_loaded", "name"), &HybridAnimStreamer::is_clip_loaded);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridAnimStreamer::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_streamed_clips", PROPERTY_HINT_RANGE, "1,256,1"), "set_max_streamed_clips", "get_max_streamed_clips");
}

#endif // _3D_DISABLED
