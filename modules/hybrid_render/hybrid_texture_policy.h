/**************************************************************************/
/*  hybrid_texture_policy.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class HybridTexturePolicy : public RefCounted {
	GDCLASS(HybridTexturePolicy, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary get_recommended_import_preset(bool p_mobile_astc = false, int p_size_limit = 2048);
	static Error apply_policy_to_import_file(const String &p_import_path, bool p_mobile_astc = false, int p_size_limit = 2048);
	static Dictionary audit_directory(const String &p_dir_path, bool p_recursive = true, bool p_auto_fix = false, bool p_mobile_astc = false);

	HybridTexturePolicy() = default;
};
