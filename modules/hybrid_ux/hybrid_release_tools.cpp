/**************************************************************************/
/*  hybrid_release_tools.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_release_tools.h"

#include "hybrid_wizard_doctor.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/crypto/hashing_context.h"
#include "core/io/config_file.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/gui/box_container.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/label.h"
#include "scene/gui/progress_bar.h"
#include "scene/gui/scroll_container.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"

#include <algorithm>
#include <vector>

static String _resolve_abs_path(const String &p_path) {
	if (p_path.is_empty()) {
		return p_path;
	}
	return ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
}

static void _collect_rel_files_recursive(const String &p_base, const String &p_rel_prefix, Vector<String> &r_out) {
	const String cur = p_rel_prefix.is_empty() ? p_base : p_base.path_join(p_rel_prefix);
	Ref<DirAccess> da = DirAccess::open(cur);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (fn == "." || fn == "..") {
			fn = da->get_next();
			continue;
		}
		String rel = p_rel_prefix.is_empty() ? fn : (p_rel_prefix + "/" + fn);
		if (da->current_is_dir()) {
			if (!fn.begins_with(".")) {
				_collect_rel_files_recursive(p_base, rel, r_out);
			}
		} else {
			r_out.push_back(rel);
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

// ============================================================================
// T098: HybridPackageIntegrity (helper used across patcher & manifest)
// ============================================================================

String HybridPackageIntegrity::compute_file_sha256(const String &p_file_path) {
	Ref<FileAccess> fa = FileAccess::open(p_file_path, FileAccess::READ);
	if (fa.is_null()) {
		return String();
	}
	Ref<HashingContext> hc;
	hc.instantiate();
	hc->start(HashingContext::HASH_SHA256);
	while (!fa->eof_reached()) {
		PackedByteArray chunk = fa->get_buffer(65536);
		if (!chunk.is_empty()) {
			hc->update(chunk);
		}
	}
	PackedByteArray dig = hc->finish();
	return String::hex_encode_buffer(dig.ptr(), dig.size()).to_lower();
}

Dictionary HybridPackageIntegrity::generate_manifest(const String &p_base_dir, const PackedStringArray &p_relative_files, const String &p_manifest_path, const String &p_signature_hook) {
	const String abs_base = _resolve_abs_path(p_base_dir);
	Dictionary entries;
	int hashed = 0;
	for (int i = 0; i < p_relative_files.size(); i++) {
		const String rel = p_relative_files[i].replace("\\", "/");
		const String full = abs_base.path_join(rel);
		const String h = compute_file_sha256(full);
		if (!h.is_empty()) {
			Ref<FileAccess> fa = FileAccess::open(full, FileAccess::READ);
			Dictionary e;
			e["sha256"] = h;
			e["size_bytes"] = fa.is_valid() ? int64_t(fa->get_length()) : int64_t(0);
			entries[rel] = e;
			hashed++;
		}
	}

	Dictionary manifest;
	manifest["schema_version"] = 1;
	manifest["generated_unix"] = int64_t(Time::get_singleton()->get_unix_time_from_system());
	manifest["signature_hook"] = p_signature_hook;
	manifest["files"] = entries;

	bool ok = false;
	if (!p_manifest_path.is_empty()) {
		Ref<FileAccess> wf = FileAccess::open(p_manifest_path, FileAccess::WRITE);
		if (wf.is_valid()) {
			wf->store_string(JSON::stringify(manifest, "  ") + "\n");
			ok = true;
		}
	}
	Dictionary res;
	res["ok"] = ok;
	res["file_count"] = hashed;
	res["manifest_path"] = p_manifest_path;
	res["manifest"] = manifest;
	return res;
}

Dictionary HybridPackageIntegrity::verify_manifest(const String &p_manifest_path, const String &p_base_dir) {
	Dictionary res;
	res["valid"] = false;
	res["checked_count"] = 0;
	PackedStringArray tampered;
	PackedStringArray missing;

	Ref<FileAccess> rf = FileAccess::open(p_manifest_path, FileAccess::READ);
	if (rf.is_null()) {
		res["error"] = "Manifest not found";
		return res;
	}
	Variant parsed = JSON::parse_string(rf->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		res["error"] = "Invalid manifest JSON";
		return res;
	}
	Dictionary manifest = parsed;
	Dictionary files = manifest.get("files", Dictionary());
	const String abs_base = p_base_dir.is_empty() ? _resolve_abs_path(p_manifest_path).get_base_dir() : _resolve_abs_path(p_base_dir);

	Array ks = files.keys();
	int checked = 0;
	for (int i = 0; i < ks.size(); i++) {
		const String rel = String(ks[i]);
		Dictionary e = files[ks[i]];
		const String expected = String(e.get("sha256", "")).to_lower();
		const String full = abs_base.path_join(rel);
		if (!FileAccess::exists(full)) {
			missing.push_back(rel);
			continue;
		}
		const String actual = compute_file_sha256(full);
		checked++;
		if (actual != expected) {
			tampered.push_back(rel);
		}
	}

	res["valid"] = tampered.is_empty() && missing.is_empty() && checked == ks.size();
	res["checked_count"] = checked;
	res["tampered_files"] = tampered;
	res["missing_files"] = missing;
	return res;
}

void HybridPackageIntegrity::_bind_methods() {
	ClassDB::bind_static_method("HybridPackageIntegrity", D_METHOD("compute_file_sha256", "file_path"), &HybridPackageIntegrity::compute_file_sha256);
	ClassDB::bind_static_method("HybridPackageIntegrity", D_METHOD("generate_manifest", "base_dir", "relative_files", "manifest_path", "signature_hook"), &HybridPackageIntegrity::generate_manifest, DEFVAL(String()));
	ClassDB::bind_static_method("HybridPackageIntegrity", D_METHOD("verify_manifest", "manifest_path", "base_dir"), &HybridPackageIntegrity::verify_manifest, DEFVAL(String()));
}

// ============================================================================
// T091, T092, T095, T097, T099, T100: HybridAssetCooker
// ============================================================================

Dictionary HybridAssetCooker::cook_project_profile(const String &p_project_dir, const String &p_platform_profile) {
	const String prof = p_platform_profile.strip_edges().to_lower();
	const bool is_mobile_web = (prof == "mobile" || prof == "web" || prof == "android" || prof == "ios");
	const String tex_fmt = is_mobile_web ? "ASTC_WebP" : "BC7_VRAM";
	const int max_dim = is_mobile_web ? 1024 : 2048;

	const String abs_dir = _resolve_abs_path(p_project_dir);
	Vector<String> rels;
	_collect_rel_files_recursive(abs_dir, "", rels);

	Array cooked;
	for (int i = 0; i < rels.size(); i++) {
		const String ext = rels[i].get_extension().to_lower();
		if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "tga") {
			Dictionary item;
			item["source"] = rels[i];
			item["target_format"] = tex_fmt;
			item["max_size"] = max_dim;
			item["mipmaps"] = true;
			item["source_preserved"] = true;
			cooked.push_back(item);
		}
	}

	Dictionary out;
	out["platform"] = prof.is_empty() ? String("desktop") : prof;
	out["texture_format"] = tex_fmt;
	out["max_texture_size"] = max_dim;
	out["mipmaps_forced"] = true;
	out["asset_count"] = cooked.size();
	out["cooked_entries"] = cooked;
	return out;
}

Dictionary HybridAssetCooker::analyze_used_hybrid_modules(const String &p_project_dir) {
	const String abs_dir = _resolve_abs_path(p_project_dir);
	Vector<String> rels;
	_collect_rel_files_recursive(abs_dir, "", rels);

	struct ModHint {
		const char *module_name;
		const char *tokens[6];
	};
	const ModHint table[10] = {
		{ "hybrid_core", { "HybridFrameArena", "HybridJobGraph", "HybridBudgetTracker", "HybridVisualRegression", "HybridLeakWatchdog", nullptr } },
		{ "hybrid_render", { "HybridGPUCuller", "HybridMeshlet", "HybridDRSController", "HybridSoftwareDDGI", "HybridCrowdSkinning", nullptr } },
		{ "hybrid_world", { "HybridTerrain3D", "HybridWorldStreamer3D", "HybridFoliage3D", "HybridSkyWeather3D", "HybridVoxelCave3D", nullptr } },
		{ "hybrid_world_studio", { "HybridWorldBlueprint", "HybridWorldBaker", "HybridWorldRuleSet", "HybridTerrainStamp", nullptr, nullptr } },
		{ "hybrid_water", { "HybridWater3D", "HybridSplineRiver3D", "HybridWaterfall3D", "HybridShoreSDF", nullptr, nullptr } },
		{ "hybrid_physics", { "HybridVoronoiFracturer", "HybridDestructible3D", "HybridShallowWater3D", "HybridVehicle3D", "HybridCloth3D", nullptr } },
		{ "hybrid_character", { "HybridMotionMatcher", "HybridFullBodyIK3D", "HybridSpringBone3D", "HybridFacialController3D", "HybridVRMImporter", nullptr } },
		{ "hybrid_ai", { "HybridCrowdManager", "HybridBehaviorTree", "HybridEQS", "HybridGOAPPlanner", "HybridHPAStar", nullptr } },
		{ "hybrid_gameplay", { "HybridDataTable", "HybridDialogueGraph", "HybridQuestManager", "HybridInventory", "HybridCoopSession", nullptr } },
		{ "hybrid_audio", { "HybridAcousticEngine", "HybridMusicDirector", "HybridHRTFProcessor", "HybridAudioFFT", "HybridSoundPool3D", nullptr } },
	};

	bool used[10] = { false, false, false, false, false, false, false, false, false, false };
	PackedStringArray found_classes;

	for (int i = 0; i < rels.size(); i++) {
		const String ext = rels[i].get_extension().to_lower();
		if (ext != "gd" && ext != "tscn" && ext != "tres" && ext != "cs") {
			continue;
		}
		Ref<FileAccess> fa = FileAccess::open(abs_dir.path_join(rels[i]), FileAccess::READ);
		if (fa.is_null()) {
			continue;
		}
		const String txt = fa->get_as_text();
		for (int m = 0; m < 10; m++) {
			for (int t = 0; t < 6 && table[m].tokens[t] != nullptr; t++) {
				if (txt.contains(table[m].tokens[t])) {
					used[m] = true;
					String tok = table[m].tokens[t];
					if (!found_classes.has(tok)) {
						found_classes.push_back(tok);
					}
				}
			}
		}
	}

	PackedStringArray enabled_mods;
	PackedStringArray disabled_mods;
	PackedStringArray scons_flags;
	for (int m = 0; m < 10; m++) {
		if (used[m]) {
			enabled_mods.push_back(table[m].module_name);
		} else {
			disabled_mods.push_back(table[m].module_name);
			scons_flags.push_back(vformat("module_%s_enabled=no", table[m].module_name));
		}
	}

	Dictionary out;
	out["used_classes"] = found_classes;
	out["enabled_modules"] = enabled_mods;
	out["disabled_modules"] = disabled_mods;
	out["scons_disable_flags"] = scons_flags;
	return out;
}

Dictionary HybridAssetCooker::audit_shader_parity(const String &p_root_dir) {
	const String abs_dir = _resolve_abs_path(p_root_dir);
	Vector<String> rels;
	_collect_rel_files_recursive(abs_dir, "", rels);

	int scanned = 0;
	PackedStringArray errors;
	PackedStringArray warnings;

	for (int i = 0; i < rels.size(); i++) {
		const String ext = rels[i].get_extension().to_lower();
		if (ext != "gdshader" && ext != "glsl" && ext != "cpp") {
			continue;
		}
		const String low = rels[i].to_lower();
		if (ext == "cpp" && !low.contains("shader") && !low.contains("water") && !low.contains("sky") && !low.contains("terrain") && !low.contains("toon")) {
			continue;
		}
		Ref<FileAccess> fa = FileAccess::open(abs_dir.path_join(rels[i]), FileAccess::READ);
		if (fa.is_null()) {
			continue;
		}
		const String txt = fa->get_as_text();
		if (ext == "gdshader") {
			scanned++;
			if (!txt.contains("shader_type")) {
				errors.push_back(rels[i] + ": missing shader_type declaration");
			}
			if (txt.contains("gl_FragCoord") || txt.contains("gl_Position")) {
				errors.push_back(rels[i] + ": raw GLSL built-in incompatible with Godot Vulkan/D3D12 translator");
			}
		} else if (txt.contains("shader_type ")) {
			scanned++;
			if (txt.contains("gl_FragCoord")) {
				errors.push_back(rels[i] + ": embedded shader uses raw gl_FragCoord");
			}
		}
	}

	Dictionary out;
	out["files_scanned"] = scanned;
	out["vulkan_1_3_ready"] = errors.is_empty();
	out["d3d12_ready"] = errors.is_empty();
	out["parity_ok"] = errors.is_empty();
	out["errors"] = errors;
	out["warnings"] = warnings;
	return out;
}

Dictionary HybridAssetCooker::validate_linux_steam_deck(const String &p_project_dir) {
	const String abs_dir = _resolve_abs_path(p_project_dir);
	Vector<String> rels;
	_collect_rel_files_recursive(abs_dir, "", rels);

	HashMap<String, String> lower_to_exact;
	for (int i = 0; i < rels.size(); i++) {
		lower_to_exact[rels[i].to_lower()] = rels[i];
	}

	PackedStringArray issues;
	PackedStringArray warnings;
	int checked_refs = 0;

	for (int i = 0; i < rels.size(); i++) {
		const String ext = rels[i].get_extension().to_lower();
		if (ext != "gd" && ext != "tscn" && ext != "tres") {
			continue;
		}
		Ref<FileAccess> fa = FileAccess::open(abs_dir.path_join(rels[i]), FileAccess::READ);
		if (fa.is_null()) {
			continue;
		}
		const String txt = fa->get_as_text();
		int pos = 0;
		while ((pos = txt.find("res://", pos)) >= 0) {
			int end = pos + 6;
			while (end < txt.length() && txt[end] != '"' && txt[end] != '\'' && txt[end] != ')' && txt[end] != '\n' && txt[end] != '\r' && txt[end] != ' ') {
				end++;
			}
			const String rel_ref = txt.substr(pos + 6, end - (pos + 6));
			pos = end;
			if (rel_ref.is_empty()) {
				continue;
			}
			checked_refs++;
			const String *exact = lower_to_exact.getptr(rel_ref.to_lower());
			if (exact && *exact != rel_ref) {
				issues.push_back(vformat("%s: case mismatch 'res://%s' vs actual 'res://%s'", rels[i], rel_ref, *exact));
			}
		}
	}

	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(abs_dir.path_join("project.godot")) == OK) {
		const int w = int(cf->get_value("display", "window/size/viewport_width", 1152));
		const int h = int(cf->get_value("display", "window/size/viewport_height", 648));
		if (w < 1280 || h < 720) {
			warnings.push_back(vformat("Viewport %dx%d is below Steam Deck 1280x800 recommendation", w, h));
		}
	}

	Dictionary out;
	out["ready"] = issues.is_empty();
	out["checked_refs"] = checked_refs;
	out["issues"] = issues;
	out["warnings"] = warnings;
	return out;
}

Dictionary HybridAssetCooker::export_beta_telemetry(const String &p_output_path, const Dictionary &p_metrics) {
	Dictionary report;
	report["opt_in_local_only"] = true;
	report["network_transmitted"] = false;
	report["timestamp_unix"] = int64_t(Time::get_singleton()->get_unix_time_from_system());
	report["os_name"] = OS::get_singleton() ? OS::get_singleton()->get_name() : String("Unknown");
	report["gpu_adapter"] = RenderingServer::get_singleton() ? RenderingServer::get_singleton()->get_video_adapter_name() : String("Headless");
	report["metrics"] = p_metrics.duplicate(true);
	if (OS::get_singleton()) {
		Dictionary mem = OS::get_singleton()->get_memory_info();
		report["free_ram_bytes"] = mem.get("free", int64_t(0));
	}

	bool ok = false;
	if (!p_output_path.is_empty()) {
		Ref<FileAccess> fa = FileAccess::open(p_output_path, FileAccess::WRITE);
		if (fa.is_valid()) {
			fa->store_string(JSON::stringify(report, "  ") + "\n");
			ok = true;
		}
	}
	Dictionary out;
	out["ok"] = ok;
	out["path"] = p_output_path;
	out["report"] = report;
	return out;
}

Dictionary HybridAssetCooker::verify_godot48_compat(const String &p_project_dir) {
	const String abs_dir = _resolve_abs_path(p_project_dir);
	const String pfile = abs_dir.path_join("project.godot");
	const String sha = HybridPackageIntegrity::compute_file_sha256(pfile);

	bool graphics_default_false = true;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/graphics/enabled")) {
		// Check whether project.godot explicitly overrode it; clean 4.8 project should not contain hybrid_engine overrides.
		Ref<FileAccess> fa = FileAccess::open(pfile, FileAccess::READ);
		if (fa.is_valid() && fa->get_as_text().contains("hybrid_engine/graphics/enabled=true")) {
			graphics_default_false = false;
		}
	}
	Dictionary out;
	out["project_exists"] = !sha.is_empty();
	out["project_godot_sha256"] = sha;
	out["graphics_disabled_by_default"] = graphics_default_false;
	out["compatible"] = !sha.is_empty() && graphics_default_false;
	return out;
}

void HybridAssetCooker::_bind_methods() {
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("cook_project_profile", "project_dir", "platform_profile"), &HybridAssetCooker::cook_project_profile, DEFVAL(String("desktop")));
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("analyze_used_hybrid_modules", "project_dir"), &HybridAssetCooker::analyze_used_hybrid_modules);
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("audit_shader_parity", "root_dir"), &HybridAssetCooker::audit_shader_parity);
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("validate_linux_steam_deck", "project_dir"), &HybridAssetCooker::validate_linux_steam_deck);
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("export_beta_telemetry", "output_path", "metrics"), &HybridAssetCooker::export_beta_telemetry, DEFVAL(Dictionary()));
	ClassDB::bind_static_method("HybridAssetCooker", D_METHOD("verify_godot48_compat", "project_dir"), &HybridAssetCooker::verify_godot48_compat);
}

// ============================================================================
// T093: HybridGamePatcher
// ============================================================================

Dictionary HybridGamePatcher::create_differential_patch(const String &p_old_dir, const String &p_new_dir, const String &p_output_patch_zip) {
	Dictionary out;
	out["ok"] = false;
	if (!ClassDB::class_exists(SNAME("ZIPPacker"))) {
		out["error"] = "ZIPPacker unavailable";
		return out;
	}

	const String abs_old = _resolve_abs_path(p_old_dir);
	const String abs_new = _resolve_abs_path(p_new_dir);
	Vector<String> old_files;
	Vector<String> new_files;
	_collect_rel_files_recursive(abs_old, "", old_files);
	_collect_rel_files_recursive(abs_new, "", new_files);

	HashMap<String, String> old_hashes;
	for (int i = 0; i < old_files.size(); i++) {
		old_hashes[old_files[i]] = HybridPackageIntegrity::compute_file_sha256(abs_old.path_join(old_files[i]));
	}

	Dictionary changed_hashes;
	PackedStringArray deleted_files;
	HashMap<String, bool> seen_new;

	Variant zp_var = ClassDB::instantiate(SNAME("ZIPPacker"));
	Ref<RefCounted> zp = zp_var;
	if (zp.is_null() || Error(int(zp->call(SNAME("open"), p_output_patch_zip, 0))) != OK) {
		out["error"] = "Failed to open output patch zip";
		return out;
	}

	for (int i = 0; i < new_files.size(); i++) {
		const String rel = new_files[i];
		seen_new[rel] = true;
		const String full = abs_new.path_join(rel);
		const String h = HybridPackageIntegrity::compute_file_sha256(full);
		if (!old_hashes.has(rel) || old_hashes[rel] != h) {
			changed_hashes[rel] = h;
			PackedByteArray bytes = FileAccess::get_file_as_bytes(full);
			zp->call(SNAME("start_file"), rel);
			zp->call(SNAME("write_file"), bytes);
			zp->call(SNAME("close_file"));
		}
	}
	for (int i = 0; i < old_files.size(); i++) {
		if (!seen_new.has(old_files[i])) {
			deleted_files.push_back(old_files[i]);
		}
	}

	Dictionary manifest;
	manifest["changed_files"] = changed_hashes;
	manifest["deleted_files"] = deleted_files;
	PackedByteArray man_bytes = (JSON::stringify(manifest, "  ") + "\n").to_utf8_buffer();
	zp->call(SNAME("start_file"), "patch_manifest.json");
	zp->call(SNAME("write_file"), man_bytes);
	zp->call(SNAME("close_file"));
	zp->call(SNAME("close"));

	out["ok"] = true;
	out["changed_count"] = changed_hashes.size();
	out["deleted_count"] = deleted_files.size();
	out["patch_zip"] = p_output_patch_zip;
	out["patch_sha256"] = HybridPackageIntegrity::compute_file_sha256(p_output_patch_zip);
	return out;
}

Dictionary HybridGamePatcher::apply_differential_patch(const String &p_target_dir, const String &p_patch_zip) {
	Dictionary out;
	out["ok"] = false;
	if (!ClassDB::class_exists(SNAME("ZIPReader"))) {
		out["error"] = "ZIPReader unavailable";
		return out;
	}
	Variant zr_var = ClassDB::instantiate(SNAME("ZIPReader"));
	Ref<RefCounted> zr = zr_var;
	if (zr.is_null() || Error(int(zr->call(SNAME("open"), p_patch_zip))) != OK) {
		out["error"] = "Failed to open patch zip";
		return out;
	}

	PackedByteArray man_bytes = zr->call(SNAME("read_file"), "patch_manifest.json", true);
	Variant parsed = JSON::parse_string(String::utf8(reinterpret_cast<const char *>(man_bytes.ptr()), man_bytes.size()));
	if (parsed.get_type() != Variant::DICTIONARY) {
		zr->call(SNAME("close"));
		out["error"] = "Corrupt patch_manifest.json";
		return out;
	}

	const String abs_target = _resolve_abs_path(p_target_dir);
	Dictionary manifest = parsed;
	Dictionary changed = manifest.get("changed_files", Dictionary());
	PackedStringArray deleted = manifest.get("deleted_files", PackedStringArray());

	int applied = 0;
	bool sha_ok = true;
	Array ks = changed.keys();
	for (int i = 0; i < ks.size(); i++) {
		const String rel = String(ks[i]);
		if (rel.contains("..") || rel.begins_with("/") || rel.contains(":")) {
			sha_ok = false;
			continue;
		}
		PackedByteArray payload = zr->call(SNAME("read_file"), rel, true);
		const String dst = abs_target.path_join(rel);
		DirAccess::make_dir_recursive_absolute(dst.get_base_dir());
		Ref<FileAccess> wf = FileAccess::open(dst, FileAccess::WRITE);
		if (wf.is_valid()) {
			wf->store_buffer(payload);
			wf->flush();
		}
		const String actual_h = HybridPackageIntegrity::compute_file_sha256(dst);
		if (actual_h != String(changed[ks[i]]).to_lower()) {
			sha_ok = false;
		}
		applied++;
	}

	int removed = 0;
	for (int i = 0; i < deleted.size(); i++) {
		const String rel = deleted[i];
		if (!rel.contains("..") && !rel.begins_with("/") && !rel.contains(":")) {
			const String dst = abs_target.path_join(rel);
			if (FileAccess::exists(dst)) {
				DirAccess::remove_absolute(dst);
				removed++;
			}
		}
	}

	zr->call(SNAME("close"));
	out["ok"] = sha_ok;
	out["verified_sha256"] = sha_ok;
	out["applied_files"] = applied;
	out["removed_files"] = removed;
	return out;
}

void HybridGamePatcher::_bind_methods() {
	ClassDB::bind_static_method("HybridGamePatcher", D_METHOD("create_differential_patch", "old_dir", "new_dir", "output_patch_zip"), &HybridGamePatcher::create_differential_patch);
	ClassDB::bind_static_method("HybridGamePatcher", D_METHOD("apply_differential_patch", "target_dir", "patch_zip"), &HybridGamePatcher::apply_differential_patch);
}

// ============================================================================
// T094: HybridModManager
// ============================================================================

bool HybridModManager::_is_safe_relative_path(const String &p_rel) {
	if (p_rel.is_empty() || p_rel.begins_with("/") || p_rel.begins_with("\\") || p_rel.contains(":") || p_rel.contains("..")) {
		return false;
	}
	return true;
}

Array HybridModManager::scan_mods(const String &p_mods_dir) const {
	const String abs_dir = _resolve_abs_path(p_mods_dir);
	struct ModEntry {
		int priority = 100;
		Dictionary info;
	};
	std::vector<ModEntry> found;

	Ref<DirAccess> da = DirAccess::open(abs_dir);
	if (da.is_valid()) {
		da->list_dir_begin();
		String fn = da->get_next();
		while (!fn.is_empty()) {
			if (fn != "." && fn != ".." && da->current_is_dir()) {
				const String mpath = abs_dir.path_join(fn).path_join("mod.json");
				if (FileAccess::exists(mpath)) {
					Ref<FileAccess> fa = FileAccess::open(mpath, FileAccess::READ);
					Variant parsed = fa.is_valid() ? JSON::parse_string(fa->get_as_text()) : Variant();
					if (parsed.get_type() == Variant::DICTIONARY) {
						Dictionary d = parsed;
						const String pck_rel = String(d.get("pck_file", ""));
						const bool sandbox_ok = _is_safe_relative_path(pck_rel);
						d["manifest_path"] = mpath;
						d["mod_dir"] = abs_dir.path_join(fn);
						d["sandbox_valid"] = sandbox_ok;
						ModEntry me;
						me.priority = int(d.get("priority", 100));
						me.info = d;
						found.push_back(me);
					}
				}
			}
			fn = da->get_next();
		}
		da->list_dir_end();
	}

	std::sort(found.begin(), found.end(), [](const ModEntry &a, const ModEntry &b) {
		return a.priority < b.priority;
	});

	Array out;
	for (size_t i = 0; i < found.size(); i++) {
		out.push_back(found[i].info);
	}
	return out;
}

Dictionary HybridModManager::load_mod_from_manifest(const String &p_manifest_path) {
	Dictionary res;
	res["loaded"] = false;
	const String abs_man = _resolve_abs_path(p_manifest_path);
	Ref<FileAccess> fa = FileAccess::open(abs_man, FileAccess::READ);
	if (fa.is_null()) {
		res["error"] = "mod.json not found";
		return res;
	}
	Variant parsed = JSON::parse_string(fa->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		res["error"] = "Invalid mod.json";
		return res;
	}
	Dictionary d = parsed;
	const String mod_id = String(d.get("id", ""));
	const String pck_rel = String(d.get("pck_file", ""));
	if (mod_id.is_empty() || !_is_safe_relative_path(pck_rel)) {
		res["error"] = "Mod failed path sandbox or missing id";
		return res;
	}
	const String pck_abs = abs_man.get_base_dir().path_join(pck_rel);
	if (!FileAccess::exists(pck_abs)) {
		res["error"] = "Mod .pck file missing: " + pck_rel;
		return res;
	}

	const bool ok = ProjectSettings::get_singleton() && bool(ProjectSettings::get_singleton()->call(SNAME("load_resource_pack"), pck_abs, true, 0));
	res["loaded"] = ok;
	res["id"] = mod_id;
	res["name"] = String(d.get("name", mod_id));
	res["version"] = String(d.get("version", "1.0.0"));
	res["priority"] = int(d.get("priority", 100));
	res["pck_path"] = pck_abs;
	if (ok) {
		loaded_mods.push_back(res);
	} else {
		res["error"] = "load_resource_pack returned false";
	}
	return res;
}

Dictionary HybridModManager::load_all_mods(const String &p_mods_dir) {
	Array scanned = scan_mods(p_mods_dir);
	int loaded_cnt = 0;
	int rejected_cnt = 0;
	Array results;
	for (int i = 0; i < scanned.size(); i++) {
		Dictionary m = scanned[i];
		Dictionary r = load_mod_from_manifest(String(m.get("manifest_path", "")));
		results.push_back(r);
		if (bool(r.get("loaded", false))) {
			loaded_cnt++;
		} else {
			rejected_cnt++;
		}
	}
	Dictionary out;
	out["scanned"] = scanned.size();
	out["loaded"] = loaded_cnt;
	out["rejected"] = rejected_cnt;
	out["results"] = results;
	return out;
}

bool HybridModManager::is_mod_loaded(const String &p_mod_id) const {
	for (int i = 0; i < loaded_mods.size(); i++) {
		Dictionary d = loaded_mods[i];
		if (String(d.get("id", "")) == p_mod_id) {
			return true;
		}
	}
	return false;
}

void HybridModManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_engine_version", "ver"), &HybridModManager::set_engine_version);
	ClassDB::bind_method(D_METHOD("get_engine_version"), &HybridModManager::get_engine_version);
	ClassDB::bind_method(D_METHOD("scan_mods", "mods_dir"), &HybridModManager::scan_mods, DEFVAL(String("user://mods")));
	ClassDB::bind_method(D_METHOD("load_mod_from_manifest", "manifest_path"), &HybridModManager::load_mod_from_manifest);
	ClassDB::bind_method(D_METHOD("load_all_mods", "mods_dir"), &HybridModManager::load_all_mods, DEFVAL(String("user://mods")));
	ClassDB::bind_method(D_METHOD("get_loaded_mods"), &HybridModManager::get_loaded_mods);
	ClassDB::bind_method(D_METHOD("is_mod_loaded", "mod_id"), &HybridModManager::is_mod_loaded);
	ClassDB::bind_method(D_METHOD("clear_loaded_mods"), &HybridModManager::clear_loaded_mods);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "engine_version"), "set_engine_version", "get_engine_version");
}

// ============================================================================
// T096: HybridAccessibility
// ============================================================================

Ref<Shader> HybridAccessibility::shared_cb_shader;

void HybridAccessibility::cleanup_shared_shader() {
	shared_cb_shader.unref();
}

HybridAccessibility::HybridAccessibility() {
	set_layer(120);
}

void HybridAccessibility::_ensure_overlay() {
	if (overlay_rect) {
		return;
	}
	if (shared_cb_shader.is_null()) {
		shared_cb_shader.instantiate();
		shared_cb_shader->set_code(R"(
shader_type canvas_item;
uniform sampler2D screen_tex : hint_screen_texture, filter_linear_mipmap;
uniform int cb_mode = 0;
uniform float cb_intensity = 1.0;

void fragment() {
	vec4 src = texture(screen_tex, SCREEN_UV);
	vec3 c = src.rgb;
	vec3 adj = c;
	if (cb_mode == 1) { // Protanopia Daltonization
		adj = vec3(0.567 * c.r + 0.433 * c.g, 0.558 * c.r + 0.442 * c.g, 0.242 * c.g + 0.758 * c.b);
	} else if (cb_mode == 2) { // Deuteranopia Daltonization
		adj = vec3(0.625 * c.r + 0.375 * c.g, 0.700 * c.r + 0.300 * c.g, 0.300 * c.g + 0.700 * c.b);
	} else if (cb_mode == 3) { // Tritanopia Daltonization
		adj = vec3(0.950 * c.r + 0.050 * c.g, 0.433 * c.g + 0.567 * c.b, 0.475 * c.g + 0.525 * c.b);
	}
	COLOR = vec4(mix(c, adj, clamp(cb_intensity, 0.0, 1.0)), 1.0);
}
)");
	}
	cb_material.instantiate();
	cb_material->set_shader(shared_cb_shader);

	overlay_rect = memnew(ColorRect);
	overlay_rect->set_anchors_preset(Control::PRESET_FULL_RECT);
	overlay_rect->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	overlay_rect->set_material(cb_material);
	overlay_rect->set_visible(colorblind_mode != MODE_NONE);
	add_child(overlay_rect);
	_update_shader_params();
}

void HybridAccessibility::_update_shader_params() {
	if (cb_material.is_valid()) {
		cb_material->set_shader_parameter("cb_mode", int(colorblind_mode));
		cb_material->set_shader_parameter("cb_intensity", colorblind_intensity);
	}
	if (overlay_rect) {
		overlay_rect->set_visible(colorblind_mode != MODE_NONE && colorblind_intensity > 0.001f);
	}
}

void HybridAccessibility::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		_ensure_overlay();
	}
}

void HybridAccessibility::set_colorblind_mode(ColorblindMode p_mode) {
	colorblind_mode = p_mode;
	_ensure_overlay();
	_update_shader_params();
}

void HybridAccessibility::set_colorblind_intensity(float p_intensity) {
	colorblind_intensity = CLAMP(p_intensity, 0.0f, 1.0f);
	_update_shader_params();
}

void HybridAccessibility::set_global_ui_scale(float p_scale) {
	global_ui_scale = CLAMP(p_scale, 0.75f, 2.5f);
	if (is_inside_tree()) {
		if (SceneTree *st = get_tree()) {
			if (Window *root = st->get_root()) {
				root->set_content_scale_factor(global_ui_scale);
			}
		}
	}
}

bool HybridAccessibility::speak_tts(const String &p_text, bool p_interrupt) const {
	DisplayServer *ds = DisplayServer::get_singleton();
	if (!ds || p_text.strip_edges().is_empty()) {
		return false;
	}
	PackedStringArray voices = ds->tts_get_voices_for_language("en");
	if (voices.is_empty()) {
		return false;
	}
	ds->tts_speak(p_text, voices[0], 50, 1.0f, 1.0f, 0, p_interrupt);
	return true;
}

Dictionary HybridAccessibility::get_accessibility_state() const {
	Dictionary d;
	d["colorblind_mode"] = int(colorblind_mode);
	d["colorblind_intensity"] = colorblind_intensity;
	d["global_ui_scale"] = global_ui_scale;
	d["overlay_ready"] = overlay_rect != nullptr;
	return d;
}

void HybridAccessibility::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_colorblind_mode", "mode"), &HybridAccessibility::set_colorblind_mode);
	ClassDB::bind_method(D_METHOD("get_colorblind_mode"), &HybridAccessibility::get_colorblind_mode);
	ClassDB::bind_method(D_METHOD("set_colorblind_intensity", "intensity"), &HybridAccessibility::set_colorblind_intensity);
	ClassDB::bind_method(D_METHOD("get_colorblind_intensity"), &HybridAccessibility::get_colorblind_intensity);
	ClassDB::bind_method(D_METHOD("set_global_ui_scale", "scale"), &HybridAccessibility::set_global_ui_scale);
	ClassDB::bind_method(D_METHOD("get_global_ui_scale"), &HybridAccessibility::get_global_ui_scale);
	ClassDB::bind_method(D_METHOD("speak_tts", "text", "interrupt"), &HybridAccessibility::speak_tts, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("get_accessibility_state"), &HybridAccessibility::get_accessibility_state);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "colorblind_mode", PROPERTY_HINT_ENUM, "None,Protanopia,Deuteranopia,Tritanopia"), "set_colorblind_mode", "get_colorblind_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "colorblind_intensity", PROPERTY_HINT_RANGE, "0.0,1.0,0.05"), "set_colorblind_intensity", "get_colorblind_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "global_ui_scale", PROPERTY_HINT_RANGE, "0.75,2.5,0.05"), "set_global_ui_scale", "get_global_ui_scale");

	BIND_ENUM_CONSTANT(MODE_NONE);
	BIND_ENUM_CONSTANT(MODE_PROTANOPIA);
	BIND_ENUM_CONSTANT(MODE_DEUTERANOPIA);
	BIND_ENUM_CONSTANT(MODE_TRITANOPIA);
}

// ============================================================================
// P092: HybridControlsScreen
// ============================================================================

HybridControlsScreen::HybridControlsScreen() {
	list_box = memnew(VBoxContainer);
	list_box->set_anchors_preset(Control::PRESET_FULL_RECT);
	add_child(list_box);
}

Array HybridControlsScreen::rebuild_controls_view(int p_layout_override, int p_device_override) {
	for (int i = list_box->get_child_count() - 1; i >= 0; i--) {
		Node *ch = list_box->get_child(i);
		list_box->remove_child(ch);
		memdelete(ch);
	}

	Object *im = Engine::get_singleton()->get_singleton_object("HybridInputManager");
	if (im && p_layout_override >= 0 && im->has_method(SNAME("set_keyboard_layout"))) {
		im->call(SNAME("set_keyboard_layout"), p_layout_override);
	}
	if (im && p_device_override >= 0 && im->has_method(SNAME("set_active_device"))) {
		im->call(SNAME("set_active_device"), p_device_override);
	}

	const char *actions[8] = { "move_forward", "move_back", "move_left", "move_right", "slot_1", "slot_2", "slot_3", "slot_4" };
	Array rows;
	for (int i = 0; i < 8; i++) {
		String key_label = actions[i];
		if (im && im->has_method(SNAME("get_action_display_key"))) {
			key_label = String(im->call(SNAME("get_action_display_key"), StringName(actions[i])));
		}
		Label *lbl = memnew(Label);
		lbl->set_text(vformat("%s : [%s]", actions[i], key_label));
		list_box->add_child(lbl);

		Dictionary row;
		row["action"] = actions[i];
		row["key"] = key_label;
		rows.push_back(row);
	}
	return rows;
}

void HybridControlsScreen::_bind_methods() {
	ClassDB::bind_method(D_METHOD("rebuild_controls_view", "layout_override", "device_override"), &HybridControlsScreen::rebuild_controls_view, DEFVAL(-1), DEFVAL(-1));
}

// ============================================================================
// P096: HybridSmokeBot
// ============================================================================

void HybridSmokeBot::reset_bot(const PackedVector3Array &p_waypoints) {
	waypoints = p_waypoints;
	current_waypoint = 0;
	stuck_ticks = 0;
	has_last_pos = false;
	void_falls = 0;
	stuck_events = 0;
	waypoints_reached = 0;
	recorded_errors.clear();
}

Dictionary HybridSmokeBot::step_bot(const Vector3 &p_agent_pos, real_t p_reach_radius) {
	if (p_agent_pos.y < void_y_threshold) {
		void_falls++;
	}
	if (has_last_pos) {
		if (p_agent_pos.distance_to(last_pos) < stuck_distance_epsilon) {
			stuck_ticks++;
			if (stuck_ticks == stuck_ticks_threshold) {
				stuck_events++;
			}
		} else {
			stuck_ticks = 0;
		}
	}
	last_pos = p_agent_pos;
	has_last_pos = true;

	Vector3 steer_dir;
	if (current_waypoint < waypoints.size()) {
		const Vector3 tgt = waypoints[current_waypoint];
		const real_t d = p_agent_pos.distance_to(tgt);
		if (d <= p_reach_radius) {
			waypoints_reached++;
			current_waypoint++;
		} else {
			steer_dir = (tgt - p_agent_pos) / MAX(real_t(1e-4), d);
		}
	}

	Dictionary out;
	out["steer_direction"] = steer_dir;
	out["current_waypoint"] = current_waypoint;
	out["finished"] = current_waypoint >= waypoints.size();
	out["void_falls"] = void_falls;
	out["stuck_events"] = stuck_events;
	return out;
}

Dictionary HybridSmokeBot::get_report() const {
	Dictionary out;
	out["waypoints_total"] = waypoints.size();
	out["waypoints_reached"] = waypoints_reached;
	out["void_falls"] = void_falls;
	out["stuck_events"] = stuck_events;
	out["errors"] = recorded_errors;
	out["passed"] = (void_falls == 0 && stuck_events == 0 && recorded_errors.is_empty());
	return out;
}

void HybridSmokeBot::_bind_methods() {
	ClassDB::bind_method(D_METHOD("reset_bot", "waypoints"), &HybridSmokeBot::reset_bot, DEFVAL(PackedVector3Array()));
	ClassDB::bind_method(D_METHOD("set_void_y_threshold", "y"), &HybridSmokeBot::set_void_y_threshold);
	ClassDB::bind_method(D_METHOD("step_bot", "agent_pos", "reach_radius"), &HybridSmokeBot::step_bot, DEFVAL(1.5));
	ClassDB::bind_method(D_METHOD("report_script_error", "err"), &HybridSmokeBot::report_script_error);
	ClassDB::bind_method(D_METHOD("get_report"), &HybridSmokeBot::get_report);
}

// ============================================================================
// P100: HybridSafeBoot
// ============================================================================

bool HybridSafeBoot::mark_boot_start(const String &p_sentinel_path) {
	Ref<FileAccess> fa = FileAccess::open(p_sentinel_path, FileAccess::WRITE);
	if (fa.is_null()) {
		return false;
	}
	fa->store_string("BOOTING\n");
	return true;
}

bool HybridSafeBoot::mark_boot_success(const String &p_sentinel_path) {
	const String abs = _resolve_abs_path(p_sentinel_path);
	if (!FileAccess::exists(abs)) {
		return true;
	}
	return DirAccess::remove_absolute(abs) == OK;
}

bool HybridSafeBoot::did_previous_boot_crash(const String &p_sentinel_path) {
	return FileAccess::exists(_resolve_abs_path(p_sentinel_path));
}

Dictionary HybridSafeBoot::get_safe_boot_profile() {
	Dictionary p;
	p["safe_mode"] = true;
	p["resolution"] = Vector2i(1280, 720);
	p["scaling_3d_mode"] = 2; // FSR 2.2
	p["scaling_3d_scale"] = 0.77f;
	p["shadow_quality"] = "medium";
	p["msaa_3d"] = 0;
	p["sdfgi_enabled"] = false;
	return p;
}

void HybridSafeBoot::_bind_methods() {
	ClassDB::bind_static_method("HybridSafeBoot", D_METHOD("mark_boot_start", "sentinel_path"), &HybridSafeBoot::mark_boot_start, DEFVAL(String("user://.hybrid_boot.lock")));
	ClassDB::bind_static_method("HybridSafeBoot", D_METHOD("mark_boot_success", "sentinel_path"), &HybridSafeBoot::mark_boot_success, DEFVAL(String("user://.hybrid_boot.lock")));
	ClassDB::bind_static_method("HybridSafeBoot", D_METHOD("did_previous_boot_crash", "sentinel_path"), &HybridSafeBoot::did_previous_boot_crash, DEFVAL(String("user://.hybrid_boot.lock")));
	ClassDB::bind_static_method("HybridSafeBoot", D_METHOD("get_safe_boot_profile"), &HybridSafeBoot::get_safe_boot_profile);
}

// ============================================================================
// P093, P094, P095, P097, P098, P099: HybridReleaseTools
// ============================================================================

Dictionary HybridReleaseTools::package_portable_build(const String &p_build_dir, const String &p_out_zip, const String &p_required_exe) {
	Dictionary out;
	out["ok"] = false;
	if (!ClassDB::class_exists(SNAME("ZIPPacker"))) {
		out["error"] = "ZIPPacker unavailable";
		return out;
	}
	const String abs_dir = _resolve_abs_path(p_build_dir);
	Vector<String> rels;
	_collect_rel_files_recursive(abs_dir, "", rels);
	bool found_exe = p_required_exe.is_empty();

	Variant zp_var = ClassDB::instantiate(SNAME("ZIPPacker"));
	Ref<RefCounted> zp = zp_var;
	if (zp.is_null() || Error(int(zp->call(SNAME("open"), p_out_zip, 0))) != OK) {
		out["error"] = "Could not create portable ZIP";
		return out;
	}
	for (int i = 0; i < rels.size(); i++) {
		if (!p_required_exe.is_empty() && (rels[i] == p_required_exe || rels[i].ends_with("/" + p_required_exe))) {
			found_exe = true;
		}
		PackedByteArray bytes = FileAccess::get_file_as_bytes(abs_dir.path_join(rels[i]));
		zp->call(SNAME("start_file"), rels[i]);
		zp->call(SNAME("write_file"), bytes);
		zp->call(SNAME("close_file"));
	}
	zp->call(SNAME("close"));

	out["ok"] = found_exe && !rels.is_empty();
	out["file_count"] = rels.size();
	out["zip_path"] = p_out_zip;
	out["sha256"] = HybridPackageIntegrity::compute_file_sha256(p_out_zip);
	return out;
}

Control *HybridReleaseTools::create_loading_screen_control(const PackedStringArray &p_tips, const String &p_biome_name) {
	VBoxContainer *root = memnew(VBoxContainer);
	root->set_name("HybridSmartLoadingScreen");
	root->set_anchors_preset(Control::PRESET_FULL_RECT);

	Label *title = memnew(Label);
	title->set_name("BiomeTitle");
	title->set_text("Loading: " + p_biome_name);
	root->add_child(title);

	ProgressBar *bar = memnew(ProgressBar);
	bar->set_name("AsyncProgress");
	bar->set_min(0.0);
	bar->set_max(100.0);
	bar->set_value(0.0);
	root->add_child(bar);

	Label *tip = memnew(Label);
	tip->set_name("TipLabel");
	tip->set_text(p_tips.is_empty() ? String("Tip: Press Ctrl+K in the editor for quick commands.") : p_tips[0]);
	root->add_child(tip);
	return root;
}

Array HybridReleaseTools::parse_credits_text(const String &p_text) {
	Array out;
	String trimmed = p_text.strip_edges();
	if (trimmed.begins_with("[") || trimmed.begins_with("{")) {
		Variant parsed = JSON::parse_string(trimmed);
		if (parsed.get_type() == Variant::ARRAY) {
			return parsed;
		}
	}
	PackedStringArray lines = trimmed.split("\n", false);
	for (int i = 0; i < lines.size(); i++) {
		String ln = lines[i].strip_edges();
		if (ln.is_empty() || ln.begins_with("#")) {
			continue;
		}
		Dictionary entry;
		int sep = ln.find(":");
		if (sep > 0) {
			entry["role"] = ln.substr(0, sep).strip_edges();
			entry["name"] = ln.substr(sep + 1).strip_edges();
		} else {
			entry["role"] = "Credit";
			entry["name"] = ln;
		}
		out.push_back(entry);
	}
	return out;
}

Control *HybridReleaseTools::create_credits_control(const String &p_credits_text_or_path) {
	String content = p_credits_text_or_path;
	if (FileAccess::exists(p_credits_text_or_path)) {
		Ref<FileAccess> fa = FileAccess::open(p_credits_text_or_path, FileAccess::READ);
		if (fa.is_valid()) {
			content = fa->get_as_text();
		}
	}
	ScrollContainer *sc = memnew(ScrollContainer);
	sc->set_name("HybridCreditsScroll");
	sc->set_anchors_preset(Control::PRESET_FULL_RECT);
	VBoxContainer *vb = memnew(VBoxContainer);
	sc->add_child(vb);
	Array entries = parse_credits_text(content);
	for (int i = 0; i < entries.size(); i++) {
		Dictionary e = entries[i];
		Label *lbl = memnew(Label);
		lbl->set_text(vformat("%s — %s", String(e.get("role", "")), String(e.get("name", ""))));
		vb->add_child(lbl);
	}
	return sc;
}

Dictionary HybridReleaseTools::export_public_demo_manifest(const String &p_project_dir, const PackedStringArray &p_allowed_scenes, const String &p_out_manifest_path) {
	Dictionary manifest;
	manifest["demo_mode"] = true;
	manifest["project_dir"] = p_project_dir;
	manifest["allowed_scenes"] = p_allowed_scenes;
	manifest["scene_count"] = p_allowed_scenes.size();
	bool ok = false;
	if (!p_out_manifest_path.is_empty()) {
		Ref<FileAccess> fa = FileAccess::open(p_out_manifest_path, FileAccess::WRITE);
		if (fa.is_valid()) {
			fa->store_string(JSON::stringify(manifest, "  ") + "\n");
			ok = true;
		}
	}
	manifest["ok"] = ok;
	return manifest;
}

Dictionary HybridReleaseTools::audit_store_readiness(const String &p_project_dir, const String &p_store) {
	Dictionary pre = HybridDoctor::audit_pre_release(p_project_dir);
	const bool has_platform = Engine::get_singleton()->has_singleton("HybridPlatformServices");
	const bool has_save = Engine::get_singleton()->has_singleton("HybridSaveSystem");
	const bool has_input = Engine::get_singleton()->has_singleton("HybridInputManager");
	Dictionary out;
	out["store"] = p_store;
	out["platform_services_ready"] = has_platform;
	out["save_system_ready"] = has_save;
	out["controller_ready"] = has_input;
	out["pre_release_audit"] = pre;
	out["store_ready"] = has_platform && has_save && has_input;
	return out;
}

Dictionary HybridReleaseTools::run_pre_export_optimizer(const String &p_project_dir) {
	Dictionary doctor = HybridDoctor::audit_project(p_project_dir);
	Array vram = HybridDoctor::audit_textures_vram(p_project_dir);
	Array wavs = HybridDoctor::audit_uncompressed_audio(p_project_dir);
	int64_t free_ram_mb = 0;
	if (OS::get_singleton()) {
		Dictionary mem = OS::get_singleton()->get_memory_info();
		free_ram_mb = int64_t(mem.get("free", int64_t(0))) / (1024 * 1024);
	}
	Dictionary out;
	out["doctor_healthy"] = bool(doctor.get("healthy", true));
	out["texture_count"] = vram.size();
	out["heavy_wav_count"] = wavs.size();
	out["free_ram_mb"] = free_ram_mb;
	out["ready_to_export"] = bool(doctor.get("healthy", true)) && wavs.is_empty();
	return out;
}

void HybridReleaseTools::_bind_methods() {
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("package_portable_build", "build_dir", "out_zip", "required_exe"), &HybridReleaseTools::package_portable_build, DEFVAL(String()));
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("create_loading_screen_control", "tips", "biome_name"), &HybridReleaseTools::create_loading_screen_control, DEFVAL(PackedStringArray()), DEFVAL(String("Overworld")));
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("parse_credits_text", "text"), &HybridReleaseTools::parse_credits_text);
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("create_credits_control", "credits_text_or_path"), &HybridReleaseTools::create_credits_control);
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("export_public_demo_manifest", "project_dir", "allowed_scenes", "out_manifest_path"), &HybridReleaseTools::export_public_demo_manifest);
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("audit_store_readiness", "project_dir", "store"), &HybridReleaseTools::audit_store_readiness, DEFVAL(String("steam")));
	ClassDB::bind_static_method("HybridReleaseTools", D_METHOD("run_pre_export_optimizer", "project_dir"), &HybridReleaseTools::run_pre_export_optimizer);
}
