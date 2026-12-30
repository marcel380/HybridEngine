/**************************************************************************/
/*  hybrid_retarget_preset.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_retarget_preset.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"
#include "scene/3d/skeleton_3d.h"

namespace hybrid_retarget_detail {

static String normalize_bone_key(const String &p_name) {
	String s = p_name.to_lower();
	s = s.replace("mixamorig:", "").replace("mixamorig_", "").replace("j_bip_c_", "").replace("j_bip_l_", "left").replace("j_bip_r_", "right");
	s = s.replace("_", "").replace("-", "").replace(".", "").replace(" ", "");
	return s;
}

static String map_to_godot_humanoid(const String &p_norm) {
	if (p_norm == "hips" || p_norm == "pelvis" || p_norm == "root") { return "Hips"; }
	if (p_norm == "spine" || p_norm == "spine01") { return "Spine"; }
	if (p_norm == "spine1" || p_norm == "chest" || p_norm == "spine02") { return "Chest"; }
	if (p_norm == "spine2" || p_norm == "upperchest" || p_norm == "spine03") { return "UpperChest"; }
	if (p_norm == "neck" || p_norm == "neck01") { return "Neck"; }
	if (p_norm == "head") { return "Head"; }
	if (p_norm == "leftshoulder" || p_norm == "claviclel") { return "LeftShoulder"; }
	if (p_norm == "leftarm" || p_norm == "leftupperarm" || p_norm == "upperarml") { return "LeftUpperArm"; }
	if (p_norm == "leftforearm" || p_norm == "leftlowerarm" || p_norm == "lowerarml") { return "LeftLowerArm"; }
	if (p_norm == "lefthand" || p_norm == "handl") { return "LeftHand"; }
	if (p_norm == "rightshoulder" || p_norm == "clavicler") { return "RightShoulder"; }
	if (p_norm == "rightarm" || p_norm == "rightupperarm" || p_norm == "upperarmr") { return "RightUpperArm"; }
	if (p_norm == "rightforearm" || p_norm == "rightlowerarm" || p_norm == "lowerarmr") { return "RightLowerArm"; }
	if (p_norm == "righthand" || p_norm == "handr") { return "RightHand"; }
	if (p_norm == "leftupleg" || p_norm == "leftupperleg" || p_norm == "thighl") { return "LeftUpperLeg"; }
	if (p_norm == "leftleg" || p_norm == "leftlowerleg" || p_norm == "calfl") { return "LeftLowerLeg"; }
	if (p_norm == "leftfoot" || p_norm == "footl") { return "LeftFoot"; }
	if (p_norm == "lefttoebase" || p_norm == "lefttoes") { return "LeftToes"; }
	if (p_norm == "rightupleg" || p_norm == "rightupperleg" || p_norm == "thighr") { return "RightUpperLeg"; }
	if (p_norm == "rightleg" || p_norm == "rightlowerleg" || p_norm == "calfr") { return "RightLowerLeg"; }
	if (p_norm == "rightfoot" || p_norm == "footr") { return "RightFoot"; }
	if (p_norm == "righttoebase" || p_norm == "righttoes") { return "RightToes"; }
	return String();
}

} // namespace hybrid_retarget_detail

HybridRetargetPreset::SourceRigType HybridRetargetPreset::detect_rig_type(Skeleton3D *p_skeleton) {
	ERR_FAIL_NULL_V(p_skeleton, RIG_GENERIC_HUMANOID);
	int n = p_skeleton->get_bone_count();
	for (int i = 0; i < n; i++) {
		String bn = p_skeleton->get_bone_name(i).to_lower();
		if (bn.contains("mixamorig")) {
			return RIG_MIXAMO;
		}
		if (bn.contains("j_bip_")) {
			return RIG_VRM;
		}
		if (bn == "pelvis" || bn.contains("thigh_l")) {
			return RIG_UNREAL_MANNEQUIN;
		}
	}
	return RIG_GENERIC_HUMANOID;
}

Dictionary HybridRetargetPreset::build_humanoid_bone_map(Skeleton3D *p_skeleton, int p_rig_type) {
	Dictionary bone_map;
	ERR_FAIL_NULL_V(p_skeleton, bone_map);
	(void)p_rig_type;
	int n = p_skeleton->get_bone_count();
	for (int i = 0; i < n; i++) {
		String raw = p_skeleton->get_bone_name(i);
		String std_name = hybrid_retarget_detail::map_to_godot_humanoid(hybrid_retarget_detail::normalize_bone_key(raw));
		if (!std_name.is_empty() && !bone_map.has(std_name)) {
			bone_map[std_name] = raw;
		}
	}
	return bone_map;
}

int HybridRetargetPreset::apply_standard_names(Skeleton3D *p_skeleton, int p_rig_type) {
	ERR_FAIL_NULL_V(p_skeleton, 0);
	Dictionary bmap = build_humanoid_bone_map(p_skeleton, p_rig_type);
	int renamed = 0;
	Array keys = bmap.keys();
	for (int i = 0; i < keys.size(); i++) {
		String target_name = keys[i];
		String source_name = bmap[target_name];
		int idx = p_skeleton->find_bone(source_name);
		if (idx >= 0 && source_name != target_name && p_skeleton->find_bone(target_name) < 0) {
			p_skeleton->set_bone_name(idx, target_name);
			renamed++;
		}
	}
	return renamed;
}

void HybridRetargetPreset::_bind_methods() {
	ClassDB::bind_static_method("HybridRetargetPreset", D_METHOD("detect_rig_type", "skeleton"), &HybridRetargetPreset::detect_rig_type);
	ClassDB::bind_static_method("HybridRetargetPreset", D_METHOD("build_humanoid_bone_map", "skeleton", "rig_type"), &HybridRetargetPreset::build_humanoid_bone_map, DEFVAL(int(RIG_AUTO)));
	ClassDB::bind_static_method("HybridRetargetPreset", D_METHOD("apply_standard_names", "skeleton", "rig_type"), &HybridRetargetPreset::apply_standard_names, DEFVAL(int(RIG_AUTO)));

	BIND_ENUM_CONSTANT(RIG_AUTO);
	BIND_ENUM_CONSTANT(RIG_MIXAMO);
	BIND_ENUM_CONSTANT(RIG_VRM);
	BIND_ENUM_CONSTANT(RIG_UNREAL_MANNEQUIN);
	BIND_ENUM_CONSTANT(RIG_GENERIC_HUMANOID);
}

#endif // _3D_DISABLED
