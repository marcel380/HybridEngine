/**************************************************************************/
/*  hybrid_texture_policy.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_texture_policy.h"

#include "core/io/config_file.h"
#include "core/io/dir_access.h"
#include "core/object/class_db.h"

Dictionary HybridTexturePolicy::get_recommended_import_preset(bool p_mobile_astc, int p_size_limit) {
	Dictionary d;
	// Godot CompressedTexture2D import keys: compress/mode=2 -> VRAM Compressed (BC7 on desktop, ASTC on mobile).
	d["compress/mode"] = 2;
	d["compress/high_quality"] = true; // Enables BC7 / high-quality ASTC.
	d["compress/hdr_compression"] = 1;
	d["mipmaps/generate"] = true;
	d["mipmaps/limit"] = -1;
	d["process/size_limit"] = MAX(256, p_size_limit);
	d["target_format"] = p_mobile_astc ? "ASTC (Mobile)" : "BC7 / BPTC (Desktop RX 580+)";
	return d;
}

Error HybridTexturePolicy::apply_policy_to_import_file(const String &p_import_path, bool p_mobile_astc, int p_size_limit) {
	Ref<ConfigFile> cfg;
	cfg.instantiate();
	Error err = cfg->load(p_import_path);
	ERR_FAIL_COND_V(err != OK, err);

	if (String(cfg->get_value("remap", "importer", "")) != "texture") {
		return ERR_SKIP;
	}

	Dictionary preset = get_recommended_import_preset(p_mobile_astc, p_size_limit);
	cfg->set_value("params", "compress/mode", preset["compress/mode"]);
	cfg->set_value("params", "compress/high_quality", preset["compress/high_quality"]);
	cfg->set_value("params", "mipmaps/generate", preset["mipmaps/generate"]);
	cfg->set_value("params", "process/size_limit", preset["process/size_limit"]);
	return cfg->save(p_import_path);
}

namespace hybrid_texpolicy_detail {

static void scan_dir_recursive(const String &p_dir, bool p_recursive, bool p_auto_fix, bool p_mobile_astc, int &r_scanned, int &r_non_compliant, int &r_fixed, PackedStringArray &r_issues) {
	Ref<DirAccess> dir = DirAccess::open(p_dir);
	if (dir.is_null()) {
		return;
	}
	dir->list_dir_begin();
	String name = dir->get_next();
	while (!name.is_empty()) {
		if (name != "." && name != "..") {
			String full = p_dir.path_join(name);
			if (dir->current_is_dir()) {
				if (p_recursive && !name.begins_with(".")) {
					scan_dir_recursive(full, true, p_auto_fix, p_mobile_astc, r_scanned, r_non_compliant, r_fixed, r_issues);
				}
			} else if (name.ends_with(".import")) {
				Ref<ConfigFile> cfg;
				cfg.instantiate();
				if (cfg->load(full) == OK && String(cfg->get_value("remap", "importer", "")) == "texture") {
					r_scanned++;
					int mode = int(cfg->get_value("params", "compress/mode", 0));
					bool mips = bool(cfg->get_value("params", "mipmaps/generate", false));
					if (mode != 2 || !mips) {
						r_non_compliant++;
						r_issues.push_back(full);
						if (p_auto_fix) {
							if (HybridTexturePolicy::apply_policy_to_import_file(full, p_mobile_astc) == OK) {
								r_fixed++;
							}
						}
					}
				}
			}
		}
		name = dir->get_next();
	}
	dir->list_dir_end();
}

} // namespace hybrid_texpolicy_detail

Dictionary HybridTexturePolicy::audit_directory(const String &p_dir_path, bool p_recursive, bool p_auto_fix, bool p_mobile_astc) {
	int scanned = 0;
	int non_compliant = 0;
	int fixed = 0;
	PackedStringArray issues;

	hybrid_texpolicy_detail::scan_dir_recursive(p_dir_path, p_recursive, p_auto_fix, p_mobile_astc, scanned, non_compliant, fixed, issues);

	Dictionary out;
	out["textures_scanned"] = scanned;
	out["non_compliant"] = non_compliant;
	out["fixed"] = fixed;
	out["issues"] = issues;
	out["policy_format"] = p_mobile_astc ? "ASTC" : "BC7";
	return out;
}

void HybridTexturePolicy::_bind_methods() {
	ClassDB::bind_static_method("HybridTexturePolicy", D_METHOD("get_recommended_import_preset", "mobile_astc", "size_limit"), &HybridTexturePolicy::get_recommended_import_preset, DEFVAL(false), DEFVAL(2048));
	ClassDB::bind_static_method("HybridTexturePolicy", D_METHOD("apply_policy_to_import_file", "import_path", "mobile_astc", "size_limit"), &HybridTexturePolicy::apply_policy_to_import_file, DEFVAL(false), DEFVAL(2048));
	ClassDB::bind_static_method("HybridTexturePolicy", D_METHOD("audit_directory", "dir_path", "recursive", "auto_fix", "mobile_astc"), &HybridTexturePolicy::audit_directory, DEFVAL(true), DEFVAL(false), DEFVAL(false));
}
