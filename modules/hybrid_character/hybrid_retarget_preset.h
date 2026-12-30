/**************************************************************************/
/*  hybrid_retarget_preset.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"

class Skeleton3D;

class HybridRetargetPreset : public RefCounted {
	GDCLASS(HybridRetargetPreset, RefCounted);

public:
	enum SourceRigType {
		RIG_AUTO = 0,
		RIG_MIXAMO = 1,
		RIG_VRM = 2,
		RIG_UNREAL_MANNEQUIN = 3,
		RIG_GENERIC_HUMANOID = 4,
	};

protected:
	static void _bind_methods();

public:
	static SourceRigType detect_rig_type(Skeleton3D *p_skeleton);
	static Dictionary build_humanoid_bone_map(Skeleton3D *p_skeleton, int p_rig_type = RIG_AUTO);
	static int apply_standard_names(Skeleton3D *p_skeleton, int p_rig_type = RIG_AUTO);

	HybridRetargetPreset() = default;
};

VARIANT_ENUM_CAST(HybridRetargetPreset::SourceRigType);

#endif // _3D_DISABLED
