/**************************************************************************/
/*  hybrid_onboarding_tools.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"

class Control;
class Node;

// P086: 1-Click Temporary Disposable Sandbox Project creator.
class HybridSandboxLauncher : public RefCounted {
	GDCLASS(HybridSandboxLauncher, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary create_temp_sandbox_project(const String &p_topic = "Water", const String &p_base_dir = String());

	HybridSandboxLauncher() = default;
};

// P087: Multilingual (ES/EN/FR) practical tooltips with estimated performance impact tag.
class HybridMultilingualTooltips : public RefCounted {
	GDCLASS(HybridMultilingualTooltips, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary get_tooltip(const String &p_class_name, const String &p_property_name, const String &p_lang = "es");
	static PackedStringArray get_documented_keys();

	HybridMultilingualTooltips() = default;
};

// P088: Automatic Game Wiki Markdown Exporter (DataTables, Quests, Abilities, Input Actions).
class HybridGameWikiExporter : public RefCounted {
	GDCLASS(HybridGameWikiExporter, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary export_wiki_markdown(const String &p_project_dir, const String &p_output_md_path, const Dictionary &p_extra_context = Dictionary());

	HybridGameWikiExporter() = default;
};

// P089: Fast UI Accessibility Auditor (WCAG 2.1 contrast, font size >= 14px, gamepad/keyboard focus).
class HybridUIAccessibilityAudit : public RefCounted {
	GDCLASS(HybridUIAccessibilityAudit, RefCounted);

private:
	static float _relative_luminance(const Color &p_c);
	static void _audit_control_recursive(Node *p_node, const Color &p_inherited_bg, Array &r_issues, int &r_controls_checked);

protected:
	static void _bind_methods();

public:
	static float compute_wcag_contrast(const Color &p_fg, const Color &p_bg);
	static Dictionary audit_ui_tree(Node *p_root, const Color &p_default_bg = Color(0.12f, 0.12f, 0.14f));
	static Dictionary audit_ui_scene(const String &p_tscn_path, const Color &p_default_bg = Color(0.12f, 0.12f, 0.14f));

	HybridUIAccessibilityAudit() = default;
};

// P090: Optional, dismissible 2-minute guided tours for HybridWorldStudio, HybridDialogueGraph, and HybridDoctor.
class HybridGuidedTour : public RefCounted {
	GDCLASS(HybridGuidedTour, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_available_tours();
	static Dictionary get_tour(const String &p_topic);
	static bool should_show_tour(const String &p_topic, const String &p_prefs_path = "user://hybrid_tours_prefs.cfg");
	static Error dismiss_tour(const String &p_topic, bool p_dont_show_again = true, const String &p_prefs_path = "user://hybrid_tours_prefs.cfg");
	static Error reset_all_tours(const String &p_prefs_path = "user://hybrid_tours_prefs.cfg");

	HybridGuidedTour() = default;
};
