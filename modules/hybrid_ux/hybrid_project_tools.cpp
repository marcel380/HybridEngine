/**************************************************************************/
/*  hybrid_project_tools.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_project_tools.h"

#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/io/zip_io.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "scene/main/canvas_item.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/viewport.h"
#include "scene/resources/texture.h"
#include "servers/display/display_server.h"

#include <algorithm>
#include <vector>

// ======================== Shared Project Scanning Helpers ========================

static void _collect_project_files(const String &p_base, const String &p_cur, PackedStringArray &r_rel_files) {
	Ref<DirAccess> da = DirAccess::open(p_cur);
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
		String full = p_cur.path_join(fn);
		if (da->current_is_dir()) {
			if (!fn.begins_with(".")) {
				_collect_project_files(p_base, full, r_rel_files);
			}
		} else {
			String rel = full.trim_prefix(p_base).trim_prefix("/").trim_prefix("\\").replace("\\", "/");
			r_rel_files.push_back(rel);
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

static String _sha256_file_hex(const String &p_abs_path) {
	Ref<FileAccess> f = FileAccess::open(p_abs_path, FileAccess::READ);
	if (f.is_null()) {
		return String();
	}
	PackedByteArray data = f->get_buffer(int64_t(f->get_length()));
	uint8_t digest[32] = {};
	CryptoCore::sha256(data.ptr(), data.size(), digest);
	return String::hex_encode_buffer(digest, 32);
}

// ======================== HybridProjectCleaner (P061, P067, P070) ========================

Dictionary HybridProjectCleaner::scan_project(const String &p_project_dir) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	PackedStringArray rel_files;
	_collect_project_files(abs_dir, abs_dir, rel_files);

	// 1. Collect all referenced res:// paths from text files.
	HashSet<String> referenced;
	referenced.insert("project.godot");
	HashMap<String, PackedStringArray> hash_groups;

	for (int i = 0; i < rel_files.size(); i++) {
		const String &rel = rel_files[i];
		String full = abs_dir.path_join(rel);
		String ext = rel.get_extension().to_lower();

		if (ext != "import" && ext != "uid" && rel != "project.godot") {
			String h = _sha256_file_hex(full);
			if (!h.is_empty()) {
				hash_groups[h].push_back(rel);
			}
		}

		if (ext == "tscn" || ext == "tres" || ext == "gd" || ext == "godot" || ext == "json") {
			Ref<FileAccess> f = FileAccess::open(full, FileAccess::READ);
			if (f.is_valid()) {
				String txt = f->get_as_text();
				int pos = 0;
				while ((pos = txt.find("res://", pos)) >= 0) {
					int end = pos + 6;
					while (end < txt.length() && txt[end] != '"' && txt[end] != '\'' && txt[end] != ')' && txt[end] != ' ' && txt[end] != '\n' && txt[end] != '\r') {
						end++;
					}
					String ref_rel = txt.substr(pos + 6, end - (pos + 6));
					if (!ref_rel.is_empty()) {
						referenced.insert(ref_rel);
					}
					pos = end;
				}
			}
		}
	}

	PackedStringArray orphans;
	for (int i = 0; i < rel_files.size(); i++) {
		const String &rel = rel_files[i];
		String ext = rel.get_extension().to_lower();
		if (rel == "project.godot" || ext == "import" || ext == "uid") {
			continue;
		}
		if (!referenced.has(rel)) {
			orphans.push_back(rel);
		}
	}

	Array duplicates;
	for (const KeyValue<String, PackedStringArray> &kv : hash_groups) {
		if (kv.value.size() > 1) {
			Dictionary d;
			d["sha256"] = kv.key;
			d["files"] = kv.value;
			duplicates.push_back(d);
		}
	}

	Dictionary out;
	out["total_files"] = rel_files.size();
	out["orphans"] = orphans;
	out["orphan_count"] = orphans.size();
	out["duplicates"] = duplicates;
	out["duplicate_group_count"] = duplicates.size();
	return out;
}

Dictionary HybridProjectCleaner::move_to_trash(const String &p_project_dir, const PackedStringArray &p_rel_files) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	String trash_root = abs_dir.path_join(".hybrid_trash");
	DirAccess::make_dir_recursive_absolute(trash_root);

	PackedStringArray moved;
	for (int i = 0; i < p_rel_files.size(); i++) {
		String rel = p_rel_files[i].replace("\\", "/").trim_prefix("/");
		String src = abs_dir.path_join(rel);
		String dst = trash_root.path_join(rel);
		if (!FileAccess::exists(src)) {
			continue;
		}
		DirAccess::make_dir_recursive_absolute(dst.get_base_dir());
		if (DirAccess::rename_absolute(src, dst) == OK) {
			moved.push_back(rel);
		}
	}

	Dictionary out;
	out["ok"] = !moved.is_empty();
	out["moved_count"] = moved.size();
	out["moved_files"] = moved;
	out["trash_dir"] = trash_root;
	return out;
}

bool HybridProjectCleaner::restore_from_trash(const String &p_project_dir, const String &p_rel_file) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	String rel = p_rel_file.replace("\\", "/").trim_prefix("/");
	String src = abs_dir.path_join(".hybrid_trash").path_join(rel);
	String dst = abs_dir.path_join(rel);
	if (!FileAccess::exists(src)) {
		return false;
	}
	DirAccess::make_dir_recursive_absolute(dst.get_base_dir());
	return DirAccess::rename_absolute(src, dst) == OK;
}

Dictionary HybridProjectCleaner::validate_broken_links(const String &p_project_dir) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	PackedStringArray rel_files;
	_collect_project_files(abs_dir, abs_dir, rel_files);

	Array broken;
	int checked_refs = 0;
	for (int i = 0; i < rel_files.size(); i++) {
		const String &rel = rel_files[i];
		String ext = rel.get_extension().to_lower();
		if (ext != "tscn" && ext != "tres" && ext != "gd" && ext != "godot") {
			continue;
		}
		Ref<FileAccess> f = FileAccess::open(abs_dir.path_join(rel), FileAccess::READ);
		if (f.is_null()) {
			continue;
		}
		String txt = f->get_as_text();
		int pos = 0;
		while ((pos = txt.find("res://", pos)) >= 0) {
			int end = pos + 6;
			while (end < txt.length() && txt[end] != '"' && txt[end] != '\'' && txt[end] != ')' && txt[end] != ' ' && txt[end] != '\n' && txt[end] != '\r') {
				end++;
			}
			String ref_rel = txt.substr(pos + 6, end - (pos + 6));
			pos = end;
			if (ref_rel.is_empty() || ref_rel.contains("{") || ref_rel.contains("%")) {
				continue;
			}
			checked_refs++;
			if (!FileAccess::exists(abs_dir.path_join(ref_rel))) {
				Dictionary b;
				b["source_file"] = rel;
				b["missing_ref"] = "res://" + ref_rel;
				broken.push_back(b);
			}
		}
	}

	Dictionary out;
	out["ok"] = broken.is_empty();
	out["checked_refs"] = checked_refs;
	out["broken_count"] = broken.size();
	out["broken_links"] = broken;
	return out;
}

Dictionary HybridProjectCleaner::analyze_disk_usage(const String &p_project_dir, int p_top_n) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	PackedStringArray rel_files;
	_collect_project_files(abs_dir, abs_dir, rel_files);

	struct FileSizeRow {
		String path;
		String category;
		int64_t bytes = 0;
	};
	std::vector<FileSizeRow> rows;
	HashMap<String, int64_t> cat_totals;
	int64_t grand_total = 0;

	for (int i = 0; i < rel_files.size(); i++) {
		Ref<FileAccess> f = FileAccess::open(abs_dir.path_join(rel_files[i]), FileAccess::READ);
		if (f.is_null()) {
			continue;
		}
		int64_t sz = int64_t(f->get_length());
		String ext = rel_files[i].get_extension().to_lower();
		String cat = "Other";
		if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "tga" || ext == "dds" || ext == "svg") {
			cat = "Textures";
		} else if (ext == "wav" || ext == "ogg" || ext == "mp3" || ext == "flac") {
			cat = "Audio";
		} else if (ext == "glb" || ext == "gltf" || ext == "fbx" || ext == "obj" || ext == "vrm") {
			cat = "Models3D";
		} else if (ext == "tscn" || ext == "scn") {
			cat = "Scenes";
		}
		cat_totals[cat] = (cat_totals.has(cat) ? cat_totals[cat] : int64_t(0)) + sz;
		grand_total += sz;
		rows.push_back({ rel_files[i], cat, sz });
	}

	std::sort(rows.begin(), rows.end(), [](const FileSizeRow &a, const FileSizeRow &b) {
		return a.bytes > b.bytes;
	});

	Dictionary cats;
	for (const KeyValue<String, int64_t> &kv : cat_totals) {
		cats[kv.key] = kv.value;
	}
	Array heaviest;
	int limit = MIN(int(rows.size()), CLAMP(p_top_n, 1, 100));
	for (int i = 0; i < limit; i++) {
		Dictionary r;
		r["path"] = rows[size_t(i)].path;
		r["category"] = rows[size_t(i)].category;
		r["bytes"] = rows[size_t(i)].bytes;
		heaviest.push_back(r);
	}

	Dictionary out;
	out["total_bytes"] = grand_total;
	out["categories"] = cats;
	out["heaviest_files"] = heaviest;
	return out;
}

void HybridProjectCleaner::_bind_methods() {
	ClassDB::bind_static_method("HybridProjectCleaner", D_METHOD("scan_project", "project_dir"), &HybridProjectCleaner::scan_project);
	ClassDB::bind_static_method("HybridProjectCleaner", D_METHOD("move_to_trash", "project_dir", "rel_files"), &HybridProjectCleaner::move_to_trash);
	ClassDB::bind_static_method("HybridProjectCleaner", D_METHOD("restore_from_trash", "project_dir", "rel_file"), &HybridProjectCleaner::restore_from_trash);
	ClassDB::bind_static_method("HybridProjectCleaner", D_METHOD("validate_broken_links", "project_dir"), &HybridProjectCleaner::validate_broken_links);
	ClassDB::bind_static_method("HybridProjectCleaner", D_METHOD("analyze_disk_usage", "project_dir", "top_n"), &HybridProjectCleaner::analyze_disk_usage, DEFVAL(20));
}

// ======================== HybridSimpleGit (P062, P069) ========================

static int _run_git(const String &p_repo_dir, const List<String> &p_args, String &r_out) {
	if (!OS::get_singleton()) {
		return -1;
	}
	List<String> full;
	full.push_back("-C");
	full.push_back(p_repo_dir);
	for (const String &a : p_args) {
		full.push_back(a);
	}
	int exit_code = -1;
	OS::get_singleton()->execute("git", full, &r_out, &exit_code, true);
	return exit_code;
}

Dictionary HybridSimpleGit::get_status(const String &p_repo_dir) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_repo_dir) : p_repo_dir;
	String output;
	List<String> args;
	args.push_back("status");
	args.push_back("--porcelain");
	int ec = _run_git(abs, args, output);

	PackedStringArray modified;
	Vector<String> lines = output.split("\n", false);
	for (int i = 0; i < lines.size(); i++) {
		String l = lines[i].strip_edges(false, true);
		if (!l.is_empty()) {
			modified.push_back(l);
		}
	}
	Dictionary out;
	out["ok"] = (ec == 0);
	out["modified_files"] = modified;
	out["modified_count"] = modified.size();
	return out;
}

Dictionary HybridSimpleGit::create_snapshot_commit(const String &p_repo_dir, const String &p_message) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_repo_dir) : p_repo_dir;
	String out_add, out_commit;
	List<String> a1;
	a1.push_back("add");
	a1.push_back("-A");
	int ec1 = _run_git(abs, a1, out_add);

	List<String> a2;
	a2.push_back("commit");
	a2.push_back("-m");
	a2.push_back(p_message.is_empty() ? String("Hybrid Snapshot") : p_message);
	int ec2 = (ec1 == 0) ? _run_git(abs, a2, out_commit) : ec1;

	Dictionary d;
	d["ok"] = (ec2 == 0);
	d["output"] = out_commit;
	return d;
}

bool HybridSimpleGit::revert_file(const String &p_repo_dir, const String &p_rel_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_repo_dir) : p_repo_dir;
	String out;
	List<String> args;
	args.push_back("checkout");
	args.push_back("--");
	args.push_back(p_rel_path);
	return _run_git(abs, args, out) == 0;
}

Dictionary HybridSimpleGit::generate_changelog(const String &p_repo_dir, const String &p_output_md_path, int p_max_commits) {
	String abs_repo = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_repo_dir) : p_repo_dir;
	String abs_out = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_output_md_path) : p_output_md_path;

	String log_out;
	List<String> args;
	args.push_back("log");
	args.push_back(vformat("-n%d", CLAMP(p_max_commits, 1, 200)));
	args.push_back("--pretty=format:- `%h` (%ad) %s");
	args.push_back("--date=short");
	int ec = _run_git(abs_repo, args, log_out);

	String md = "# Changelog (Auto-Generated by Hybrid Engine 4.0)\n\n" + log_out + "\n";
	DirAccess::make_dir_recursive_absolute(abs_out.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(abs_out, FileAccess::WRITE);
	bool wrote = false;
	if (f.is_valid()) {
		f->store_string(md);
		f->flush();
		wrote = true;
	}

	Dictionary d;
	d["ok"] = (ec == 0 && wrote);
	d["path"] = abs_out;
	d["line_count"] = log_out.split("\n", false).size();
	return d;
}

void HybridSimpleGit::_bind_methods() {
	ClassDB::bind_static_method("HybridSimpleGit", D_METHOD("get_status", "repo_dir"), &HybridSimpleGit::get_status);
	ClassDB::bind_static_method("HybridSimpleGit", D_METHOD("create_snapshot_commit", "repo_dir", "message"), &HybridSimpleGit::create_snapshot_commit);
	ClassDB::bind_static_method("HybridSimpleGit", D_METHOD("revert_file", "repo_dir", "rel_path"), &HybridSimpleGit::revert_file);
	ClassDB::bind_static_method("HybridSimpleGit", D_METHOD("generate_changelog", "repo_dir", "output_md_path", "max_commits"), &HybridSimpleGit::generate_changelog, DEFVAL(30));
}

// ======================== HybridPackageIO (P064 .hybridpkg) ========================

static bool _pkg_write_zip_entry(zipFile p_zf, const String &p_name, const uint8_t *p_data, uint32_t p_size) {
	zip_fileinfo zi = {};
	CharString name_u = p_name.utf8();
	if (zipOpenNewFileInZip(p_zf, name_u.get_data(), &zi, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK) {
		return false;
	}
	bool ok = true;
	if (p_size > 0 && zipWriteInFileInZip(p_zf, p_data, p_size) < 0) {
		ok = false;
	}
	if (zipCloseFileInZip(p_zf) != ZIP_OK) {
		ok = false;
	}
	return ok;
}

Dictionary HybridPackageIO::export_package(const String &p_output_pkg_path, const PackedStringArray &p_rel_files, const String &p_base_dir, const Dictionary &p_metadata) {
	Dictionary out;
	out["ok"] = false;
	String abs_pkg = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_output_pkg_path) : p_output_pkg_path;
	String abs_base = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_base_dir) : p_base_dir;
	DirAccess::make_dir_recursive_absolute(abs_pkg.get_base_dir());

	Ref<FileAccess> fa;
	zlib_filefunc_def io = zipio_create_io(&fa);
	zipFile zf = zipOpen2(abs_pkg.utf8().get_data(), APPEND_STATUS_CREATE, nullptr, &io);
	ERR_FAIL_NULL_V(zf, out);

	PackedStringArray packaged;
	for (int i = 0; i < p_rel_files.size(); i++) {
		String rel = p_rel_files[i].replace("\\", "/").trim_prefix("/");
		String full = abs_base.path_join(rel);
		Ref<FileAccess> rf = FileAccess::open(full, FileAccess::READ);
		if (rf.is_null()) {
			continue;
		}
		PackedByteArray bytes = rf->get_buffer(int64_t(rf->get_length()));
		if (_pkg_write_zip_entry(zf, "files/" + rel, bytes.ptr(), uint32_t(bytes.size()))) {
			packaged.push_back(rel);
		}
	}

	Dictionary manifest;
	manifest["format"] = "hybridpkg_v1";
	manifest["files"] = packaged;
	manifest["metadata"] = p_metadata;
	CharString m_utf8 = JSON::stringify(manifest, "\t").utf8();
	_pkg_write_zip_entry(zf, "manifest.json", reinterpret_cast<const uint8_t *>(m_utf8.get_data()), uint32_t(m_utf8.length()));
	int close_err = zipClose(zf, nullptr);

	out["ok"] = (close_err == ZIP_OK && !packaged.is_empty());
	out["pkg_path"] = abs_pkg;
	out["file_count"] = packaged.size();
	out["files"] = packaged;
	return out;
}

Dictionary HybridPackageIO::import_package(const String &p_pkg_path, const String &p_target_dir) {
	Dictionary out;
	out["ok"] = false;
	String abs_pkg = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_pkg_path) : p_pkg_path;
	String abs_dst = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_target_dir) : p_target_dir;
	DirAccess::make_dir_recursive_absolute(abs_dst);

	Ref<FileAccess> fa;
	zlib_filefunc_def io = zipio_create_io(&fa);
	unzFile uf = unzOpen2(abs_pkg.utf8().get_data(), &io);
	ERR_FAIL_NULL_V(uf, out);

	PackedStringArray extracted;
	Dictionary manifest;

	int ret = unzGoToFirstFile(uf);
	while (ret == UNZ_OK) {
		unz_file_info64 fi = {};
		String fname;
		if (godot_unzip_get_current_file_info(uf, fi, fname) == UNZ_OK) {
			if (unzOpenCurrentFile(uf) == UNZ_OK) {
				Vector<uint8_t> buf;
				buf.resize(int(fi.uncompressed_size));
				if (fi.uncompressed_size > 0) {
					unzReadCurrentFile(uf, buf.ptrw(), uint32_t(fi.uncompressed_size));
				}
				unzCloseCurrentFile(uf);

				if (fname == "manifest.json") {
					String txt = String::utf8(reinterpret_cast<const char *>(buf.ptr()), buf.size());
					Variant parsed = JSON::parse_string(txt);
					if (parsed.get_type() == Variant::DICTIONARY) {
						manifest = parsed;
					}
				} else if (fname.begins_with("files/")) {
					String rel = fname.trim_prefix("files/");
					String dst_file = abs_dst.path_join(rel);
					DirAccess::make_dir_recursive_absolute(dst_file.get_base_dir());
					Ref<FileAccess> wf = FileAccess::open(dst_file, FileAccess::WRITE);
					if (wf.is_valid()) {
						if (!buf.is_empty()) {
							wf->store_buffer(buf.ptr(), uint64_t(buf.size()));
						}
						wf->flush();
						extracted.push_back(rel);
					}
				}
			}
		}
		ret = unzGoToNextFile(uf);
	}
	unzClose(uf);

	out["ok"] = !extracted.is_empty();
	out["extracted_count"] = extracted.size();
	out["extracted_files"] = extracted;
	out["manifest"] = manifest;
	return out;
}

void HybridPackageIO::_bind_methods() {
	ClassDB::bind_static_method("HybridPackageIO", D_METHOD("export_package", "output_pkg_path", "rel_files", "base_dir", "metadata"), &HybridPackageIO::export_package, DEFVAL(Dictionary()));
	ClassDB::bind_static_method("HybridPackageIO", D_METHOD("import_package", "pkg_path", "target_dir"), &HybridPackageIO::import_package);
}

// ======================== HybridTranslationSync (P066) ========================

static String _csv_escape(const String &p_s) {
	if (p_s.contains(",") || p_s.contains("\"") || p_s.contains("\n")) {
		return "\"" + p_s.replace("\"", "\"\"") + "\"";
	}
	return p_s;
}

Dictionary HybridTranslationSync::export_translations_csv(const String &p_project_dir, const String &p_csv_path, const PackedStringArray &p_locales) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_project_dir) : p_project_dir;
	String abs_csv = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_csv_path) : p_csv_path;

	PackedStringArray locales = p_locales.is_empty() ? PackedStringArray({ "en", "es", "fr" }) : p_locales;
	PackedStringArray rel_files;
	_collect_project_files(abs_dir, abs_dir, rel_files);

	HashMap<String, String> keys_map;
	for (int i = 0; i < rel_files.size(); i++) {
		String ext = rel_files[i].get_extension().to_lower();
		if (ext != "tscn" && ext != "gd" && ext != "json") {
			continue;
		}
		Ref<FileAccess> f = FileAccess::open(abs_dir.path_join(rel_files[i]), FileAccess::READ);
		if (f.is_null()) {
			continue;
		}
		String txt = f->get_as_text();
		// Extract tr("KEY") and text = "..." entries cleanly.
		int pos = 0;
		while ((pos = txt.find("tr(\"", pos)) >= 0) {
			int start = pos + 4;
			int end = txt.find("\"", start);
			if (end > start) {
				String k = txt.substr(start, end - start);
				keys_map[k] = k;
				pos = end + 1;
			} else {
				break;
			}
		}
		pos = 0;
		while ((pos = txt.find("\"title\": \"", pos)) >= 0) {
			int start = pos + 10;
			int end = txt.find("\"", start);
			if (end > start) {
				String val = txt.substr(start, end - start);
				keys_map["QUEST_" + itos(keys_map.size())] = val;
				pos = end + 1;
			} else {
				break;
			}
		}
	}

	String csv = "keys";
	for (int l = 0; l < locales.size(); l++) {
		csv += "," + locales[l];
	}
	csv += "\n";

	for (const KeyValue<String, String> &kv : keys_map) {
		csv += _csv_escape(kv.key);
		for (int l = 0; l < locales.size(); l++) {
			csv += "," + _csv_escape(l == 0 ? kv.value : String());
		}
		csv += "\n";
	}

	DirAccess::make_dir_recursive_absolute(abs_csv.get_base_dir());
	Ref<FileAccess> wf = FileAccess::open(abs_csv, FileAccess::WRITE);
	bool ok = false;
	if (wf.is_valid()) {
		wf->store_string(csv);
		wf->flush();
		ok = true;
	}

	Dictionary out;
	out["ok"] = ok;
	out["csv_path"] = abs_csv;
	out["key_count"] = keys_map.size();
	out["locales"] = locales;
	return out;
}

Dictionary HybridTranslationSync::import_translations_csv(const String &p_csv_path) {
	String abs_csv = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_csv_path) : p_csv_path;
	Dictionary out;
	out["ok"] = false;
	Ref<FileAccess> f = FileAccess::open(abs_csv, FileAccess::READ);
	if (f.is_null()) {
		return out;
	}

	Vector<String> header = f->get_csv_line();
	if (header.size() < 2) {
		return out;
	}
	Dictionary by_locale;
	for (int c = 1; c < header.size(); c++) {
		by_locale[header[c]] = Dictionary();
	}

	int row_count = 0;
	while (!f->eof_reached()) {
		Vector<String> row = f->get_csv_line();
		if (row.is_empty() || row[0].strip_edges().is_empty()) {
			continue;
		}
		String key = row[0];
		for (int c = 1; c < header.size() && c < row.size(); c++) {
			Dictionary loc_dict = by_locale[header[c]];
			loc_dict[key] = row[c];
			by_locale[header[c]] = loc_dict;
		}
		row_count++;
	}

	out["ok"] = true;
	out["row_count"] = row_count;
	out["translations"] = by_locale;
	return out;
}

void HybridTranslationSync::_bind_methods() {
	ClassDB::bind_static_method("HybridTranslationSync", D_METHOD("export_translations_csv", "project_dir", "csv_path", "locales"), &HybridTranslationSync::export_translations_csv, DEFVAL(PackedStringArray()));
	ClassDB::bind_static_method("HybridTranslationSync", D_METHOD("import_translations_csv", "csv_path"), &HybridTranslationSync::import_translations_csv);
}

// ======================== HybridPromoCapture (P068) ========================

Dictionary HybridPromoCapture::capture_promo_png(Viewport *p_viewport, const String &p_output_path, const Vector2i &p_target_size, const Array &p_hud_nodes_to_hide) {
	Dictionary out;
	out["ok"] = false;
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_output_path) : p_output_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	// Temporarily hide requested HUD nodes.
	Vector<Node *> hidden_nodes;
	for (int i = 0; i < p_hud_nodes_to_hide.size(); i++) {
		Node *n = Object::cast_to<Node>(p_hud_nodes_to_hide[i].get_validated_object());
		if (!n) {
			continue;
		}
		if (CanvasLayer *cl = Object::cast_to<CanvasLayer>(n)) {
			if (cl->is_visible()) {
				cl->set_visible(false);
				hidden_nodes.push_back(cl);
			}
		} else if (CanvasItem *ci = Object::cast_to<CanvasItem>(n)) {
			if (ci->is_visible()) {
				ci->set_visible(false);
				hidden_nodes.push_back(ci);
			}
		}
	}

	Ref<Image> img;
	bool is_headless = DisplayServer::get_singleton() && DisplayServer::get_singleton()->get_name() == "headless";
	if (p_viewport && !is_headless) {
		Ref<ViewportTexture> vtex = p_viewport->get_texture();
		if (vtex.is_valid()) {
			img = vtex->get_image();
		}
	}
	if (img.is_null() || img->is_empty()) {
		img = Image::create_empty(64, 36, false, Image::FORMAT_RGBA8);
		img->fill(Color(0.24f, 0.42f, 0.68f, 1.0f));
	}
	int tw = CLAMP(p_target_size.x, 64, 3840);
	int th = CLAMP(p_target_size.y, 64, 2160);
	if (img->get_width() != tw || img->get_height() != th) {
		img->resize(tw, th, Image::INTERPOLATE_LANCZOS);
	}
	Error err = img->save_png(abs);

	// Restore HUD visibility.
	for (int i = 0; i < hidden_nodes.size(); i++) {
		if (CanvasLayer *cl = Object::cast_to<CanvasLayer>(hidden_nodes[i])) {
			cl->set_visible(true);
		} else if (CanvasItem *ci = Object::cast_to<CanvasItem>(hidden_nodes[i])) {
			ci->set_visible(true);
		}
	}

	out["ok"] = (err == OK);
	out["path"] = abs;
	out["size"] = Vector2i(tw, th);
	out["hud_hidden_count"] = hidden_nodes.size();
	return out;
}

void HybridPromoCapture::_bind_methods() {
	ClassDB::bind_static_method("HybridPromoCapture", D_METHOD("capture_promo_png", "viewport", "output_path", "target_size", "hud_nodes_to_hide"), &HybridPromoCapture::capture_promo_png, DEFVAL(Vector2i(2560, 1440)), DEFVAL(Array()));
}
