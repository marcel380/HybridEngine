/**************************************************************************/
/*  hybrid_devex_tools.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"

class Node;

// P014: Saveable/Loadable Property Preset Store for any Hybrid* node (water, sky, camera, toon, combat).
class HybridNodePresetStore : public RefCounted {
	GDCLASS(HybridNodePresetStore, RefCounted);

protected:
	static void _bind_methods();

public:
	static Error save_node_preset(Node *p_node, const String &p_preset_name, const String &p_dir = "user://hybrid_presets");
	static bool load_node_preset(Node *p_node, const String &p_preset_name, const String &p_dir = "user://hybrid_presets");
	static PackedStringArray list_presets(const String &p_class_name, const String &p_dir = "user://hybrid_presets");

	HybridNodePresetStore() = default;
};

// P011 (1-Click Node Conversion), P012 (Global Find Usages), P013 (Safe Global Rename),
// P015 (Inspector Validation Warnings), P016 (Resource Diff/Copy), P017 (Batch Edit .tres),
// P018 (Hybrid* Script Templates), P019 (Recent Palette History), P020 (Quick Favorites).
class HybridEditorProductivity : public RefCounted {
	GDCLASS(HybridEditorProductivity, RefCounted);

private:
	static inline Vector<String> recent_commands;
	static inline Vector<String> pinned_favorites;

protected:
	static void _bind_methods();

public:
	// P011
	static Node *convert_node_to_hybrid(Node *p_src_node, const String &p_target_class);
	// P012
	static Array find_usages(const String &p_project_dir, const String &p_needle);
	// P013
	static Dictionary safe_global_rename(const String &p_project_dir, const String &p_old_ref, const String &p_new_ref, bool p_dry_run = true);
	// P015
	static PackedStringArray validate_hybrid_node(Node *p_node);
	// P016
	static Array diff_resources(const Ref<Resource> &p_res_a, const Ref<Resource> &p_res_b);
	static bool copy_resource_property(const Ref<Resource> &p_src, const Ref<Resource> &p_dst, const StringName &p_property);
	// P017
	static int batch_edit_resources(const Array &p_resources, const Dictionary &p_property_values);
	// P018
	static PackedStringArray install_script_templates(const String &p_target_dir = "res://script_templates/Node");
	// P019
	static void push_recent_command(const String &p_command);
	static PackedStringArray get_recent_commands();
	static String get_last_command();
	// P020
	static void pin_favorite(const String &p_path);
	static void unpin_favorite(const String &p_path);
	static PackedStringArray get_favorites();

	HybridEditorProductivity() = default;
};
