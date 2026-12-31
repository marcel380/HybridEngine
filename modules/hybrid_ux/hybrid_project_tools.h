/**************************************************************************/
/*  hybrid_project_tools.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class Viewport;

// P061 (Orphan/Duplicate Cleaner + .hybrid_trash/), P067 (Broken Links Validator), P070 (Disk Weight Breakdown).
class HybridProjectCleaner : public RefCounted {
	GDCLASS(HybridProjectCleaner, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary scan_project(const String &p_project_dir);
	static Dictionary move_to_trash(const String &p_project_dir, const PackedStringArray &p_rel_files);
	static bool restore_from_trash(const String &p_project_dir, const String &p_rel_file);
	static Dictionary validate_broken_links(const String &p_project_dir);
	static Dictionary analyze_disk_usage(const String &p_project_dir, int p_top_n = 20);

	HybridProjectCleaner() = default;
};

// P062 (Visual Simple Git Panel) + P069 (Auto CHANGELOG_AUTO.md Generator).
class HybridSimpleGit : public RefCounted {
	GDCLASS(HybridSimpleGit, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary get_status(const String &p_repo_dir);
	static Dictionary create_snapshot_commit(const String &p_repo_dir, const String &p_message);
	static bool revert_file(const String &p_repo_dir, const String &p_rel_path);
	static Dictionary generate_changelog(const String &p_repo_dir, const String &p_output_md_path, int p_max_commits = 30);

	HybridSimpleGit() = default;
};

// P064: Portable .hybridpkg (ZIP + manifest.json) exporter/importer for reusable scene/script packs.
class HybridPackageIO : public RefCounted {
	GDCLASS(HybridPackageIO, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary export_package(const String &p_output_pkg_path, const PackedStringArray &p_rel_files, const String &p_base_dir, const Dictionary &p_metadata = Dictionary());
	static Dictionary import_package(const String &p_pkg_path, const String &p_target_dir);

	HybridPackageIO() = default;
};

// P066: Unified UTF-8 CSV Translation Exporter/Importer (UI + HybridDataTable + HybridDialogueGraph + HybridQuestManager).
class HybridTranslationSync : public RefCounted {
	GDCLASS(HybridTranslationSync, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary export_translations_csv(const String &p_project_dir, const String &p_csv_path, const PackedStringArray &p_locales = PackedStringArray());
	static Dictionary import_translations_csv(const String &p_csv_path);

	HybridTranslationSync() = default;
};

// P068: Promotional 2K/4K Screenshot Studio hiding HUD cleanly during capture.
class HybridPromoCapture : public RefCounted {
	GDCLASS(HybridPromoCapture, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary capture_promo_png(Viewport *p_viewport, const String &p_output_path, const Vector2i &p_target_size = Vector2i(2560, 1440), const Array &p_hud_nodes_to_hide = Array());

	HybridPromoCapture() = default;
};
