/**************************************************************************/
/*  hybrid_onboarding_tools.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_onboarding_tools.h"
#include "hybrid_learning_tools.h"

#include "core/io/config_file.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/gui/base_button.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/control.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/panel.h"
#include "scene/gui/rich_text_label.h"
#include "scene/gui/slider.h"
#include "scene/resources/packed_scene.h"

// ============================================================================
// P086: HybridSandboxLauncher
// ============================================================================

Dictionary HybridSandboxLauncher::create_temp_sandbox_project(const String &p_topic, const String &p_base_dir) {
	Dictionary out;
	out["ok"] = false;
	String topic = p_topic.is_empty() ? String("Water") : p_topic;
	uint64_t stamp = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 1ULL;

	String base = p_base_dir.is_empty() ? String("user://hybrid_sandboxes") : p_base_dir;
	String proj_dir = base.path_join(vformat("sandbox_%s_%d", topic.to_lower(), int64_t(stamp % 1000000ULL)));
	Error mk = DirAccess::make_dir_recursive_absolute(proj_dir);
	if (mk != OK) {
		return out;
	}

	String scene_path = proj_dir.path_join("main_sandbox.tscn");
	String saved = HybridSampleLauncher::save_sample_scene(topic, scene_path);
	if (saved.is_empty()) {
		return out;
	}

	String pgodot = proj_dir.path_join("project.godot");
	Ref<FileAccess> pf = FileAccess::open(pgodot, FileAccess::WRITE);
	if (pf.is_null()) {
		return out;
	}
	pf->store_string("config_version=5\n\n[application]\nconfig/name=\"Hybrid Sandbox — " + topic + "\"\nrun/main_scene=\"res://main_sandbox.tscn\"\n\n[rendering]\nrenderer/rendering_method=\"forward_plus\"\n");
	pf->close();

	Ref<FileAccess> rf = FileAccess::open(proj_dir.path_join("README_SANDBOX.md"), FileAccess::WRITE);
	if (rf.is_valid()) {
		rf->store_string("# Hybrid Engine 4.0 Temporary Sandbox (" + topic + ")\n\nDisposable experiment project created without modifying your main workspace.\n");
		rf->close();
	}

	out["ok"] = true;
	out["topic"] = topic;
	out["project_dir"] = proj_dir;
	out["project_godot"] = pgodot;
	out["main_scene"] = scene_path;
	return out;
}

void HybridSandboxLauncher::_bind_methods() {
	ClassDB::bind_static_method("HybridSandboxLauncher", D_METHOD("create_temp_sandbox_project", "topic", "base_dir"), &HybridSandboxLauncher::create_temp_sandbox_project, DEFVAL("Water"), DEFVAL(String()));
}

// ============================================================================
// P087: HybridMultilingualTooltips (ES / EN / FR + Cost Impact Tag)
// ============================================================================

namespace hybrid_tooltip_db {

struct Entry {
	const char *key;
	const char *cost_level; // "low", "medium", "high"
	const char *es;
	const char *en;
	const char *fr;
};

static const Entry ENTRIES[] = {
	{ "HybridWater3D.water_mode", "medium",
			"Elige entre Lago/Río C-infinito (0% espuma artificial) u Océano FFT JONSWAP con olas espectrales.",
			"Choose between C-infinity Calm Lake/River (0% artificial foam) or JONSWAP FFT Ocean swells.",
			"Choisissez entre Lac/Rivière C-infini (0% écume artificielle) ou Océan FFT JONSWAP." },
	{ "HybridWater3D.mesh_subdivisions", "medium",
			"Subdivisiones de la malla del agua. Usa 64-96 en RX 580 para mantener 60 FPS fluidos.",
			"Water plane subdivisions. Keep at 64-96 on RX 580 to sustain smooth 60 FPS.",
			"Subdivisions du maillage d'eau. Utilisez 64-96 sur RX 580 pour garder 60 FPS." },
	{ "HybridSkyWeather3D.volumetric_clouds_enabled", "medium",
			"Activa cúmulos 3D raymarched + cirros altos con proyección de sombras sobre el terreno.",
			"Enables 3D raymarched cumulus + high cirrus layer with projected terrain cloud shadows.",
			"Active les cumulus 3D volumétriques + cirrus hauts avec ombres projetées." },
	{ "HybridSkyWeather3D.hillaire_atmosphere_enabled", "low",
			"Usa LUTs físicas Hillaire 2020 (Rayleigh/Mie/Ozono) para amaneceres y atardeceres precisos (<0.3 ms).",
			"Uses physical Hillaire 2020 LUTs (Rayleigh/Mie/Ozone) for accurate sunrises and sunsets (<0.3 ms).",
			"Utilise les LUTs physiques Hillaire 2020 pour des levers/couchers réalistes (<0,3 ms)." },
	{ "HybridSoftwareDDGI.probes_per_frame", "medium",
			"Número de sondas GI difusas actualizadas por frame en software (sin requerir HW-RT).",
			"Number of diffuse GI probes updated per frame in software (zero HW-RT required).",
			"Nombre de sondes GI diffuses mises à jour par image en logiciel (sans HW-RT)." },
	{ "HybridFoliage3D.density", "high",
			"Densidad de vegetación por bloque. Combina con culling Hi-Z e impostores para mundos extensos.",
			"Vegetation blade density per patch. Pair with Hi-Z culling and impostors for open worlds.",
			"Densité de végétation par parcelle. Associez au culling Hi-Z pour mondes ouverts." },
	{ "HybridDestructible3D.fragment_count", "high",
			"Cantidad de fragmentos Voronoi convexos generados al fracturar. Limita a 8-16 por objeto.",
			"Number of convex Voronoi shards spawned on fracture. Keep at 8-16 per destructible.",
			"Nombre d'éclats Voronoi convexes générés. Gardez 8-16 par objet destructible." },
	{ "HybridMotionMatcher.use_kdtree", "low",
			"Acelera la búsqueda de poses sobre miles de muestras mediante un árbol KD C++ en microsegundos.",
			"Accelerates pose search across thousands of samples via a C++ KD-Tree in microseconds.",
			"Accélère la recherche de poses sur des milliers d'échantillons via un KD-Tree C++." },
	{ "HybridToonMaterial.outline_width", "low",
			"Grosor del trazo anime invertido; aumenta ligeramente el coste de vértices.",
			"Inverted-hull anime outline thickness; adds minimal vertex pass cost.",
			"Épaisseur du contour anime ; coût sommet très faible." },
};

static String cost_label_for_lang(const String &p_cost, const String &p_lang) {
	if (p_lang == "en") {
		return (p_cost == "high") ? "High" : ((p_cost == "medium") ? "Medium" : "Low");
	}
	if (p_lang == "fr") {
		return (p_cost == "high") ? "Élevé" : ((p_cost == "medium") ? "Moyen" : "Faible");
	}
	return (p_cost == "high") ? "Alto" : ((p_cost == "medium") ? "Medio" : "Bajo");
}

} // namespace hybrid_tooltip_db

Dictionary HybridMultilingualTooltips::get_tooltip(const String &p_class_name, const String &p_property_name, const String &p_lang) {
	String key = p_class_name + "." + p_property_name;
	String lang = p_lang.strip_edges().to_lower();
	if (lang != "en" && lang != "fr") {
		lang = "es";
	}
	Dictionary d;
	d["key"] = key;
	d["lang"] = lang;
	d["found"] = false;

	const int n = int(sizeof(hybrid_tooltip_db::ENTRIES) / sizeof(hybrid_tooltip_db::ENTRIES[0]));
	for (int i = 0; i < n; i++) {
		const auto &e = hybrid_tooltip_db::ENTRIES[i];
		if (key == e.key) {
			String desc = (lang == "en") ? String::utf8(e.en) : ((lang == "fr") ? String::utf8(e.fr) : String::utf8(e.es));
			String clabel = hybrid_tooltip_db::cost_label_for_lang(e.cost_level, lang);
			String cost_prefix = (lang == "en") ? "Cost" : ((lang == "fr") ? "Coût" : "Coste");
			d["found"] = true;
			d["description"] = desc;
			d["cost_level"] = String(e.cost_level);
			d["cost_label"] = clabel;
			d["formatted"] = vformat("[%s: %s] %s", cost_prefix, clabel, desc);
			return d;
		}
	}
	d["description"] = String();
	d["cost_level"] = "low";
	d["cost_label"] = hybrid_tooltip_db::cost_label_for_lang("low", lang);
	d["formatted"] = String();
	return d;
}

PackedStringArray HybridMultilingualTooltips::get_documented_keys() {
	PackedStringArray out;
	const int n = int(sizeof(hybrid_tooltip_db::ENTRIES) / sizeof(hybrid_tooltip_db::ENTRIES[0]));
	for (int i = 0; i < n; i++) {
		out.push_back(String(hybrid_tooltip_db::ENTRIES[i].key));
	}
	return out;
}

void HybridMultilingualTooltips::_bind_methods() {
	ClassDB::bind_static_method("HybridMultilingualTooltips", D_METHOD("get_tooltip", "class_name", "property_name", "lang"), &HybridMultilingualTooltips::get_tooltip, DEFVAL("es"));
	ClassDB::bind_static_method("HybridMultilingualTooltips", D_METHOD("get_documented_keys"), &HybridMultilingualTooltips::get_documented_keys);
}

// ============================================================================
// P088: HybridGameWikiExporter
// ============================================================================

Dictionary HybridGameWikiExporter::export_wiki_markdown(const String &p_project_dir, const String &p_output_md_path, const Dictionary &p_extra_context) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_output_md_path.is_empty(), out);

	bool has_explicit_name = p_extra_context.has("project_name");
	String project_name = String(p_extra_context.get("project_name", "Hybrid Engine Game"));
	PackedStringArray input_actions;
	PackedStringArray csv_tables;
	int quests_documented = 0;
	int abilities_documented = 0;

	if (!p_project_dir.is_empty()) {
		String pfile = p_project_dir.path_join("project.godot");
		Ref<ConfigFile> cf;
		cf.instantiate();
		if (cf->load(pfile) == OK) {
			if (!has_explicit_name) {
				project_name = String(cf->get_value("application", "config/name", project_name));
			}
			if (cf->has_section("input")) {
				Vector<String> keys = cf->get_section_keys("input");
				for (int i = 0; i < keys.size(); i++) {
					input_actions.push_back(keys[i]);
				}
			}
		}
		// Scan root & data folders for .csv data tables.
		Ref<DirAccess> da = DirAccess::open(p_project_dir);
		if (da.is_valid()) {
			da->list_dir_begin();
			String fn = da->get_next();
			while (!fn.is_empty()) {
				if (!da->current_is_dir() && fn.to_lower().ends_with(".csv")) {
					csv_tables.push_back(fn);
				}
				fn = da->get_next();
			}
			da->list_dir_end();
		}
	}

	String md = "# " + project_name + " — Auto-Generated Game Wiki\n\n";
	md += "## Controls & Input Actions\n";
	if (input_actions.is_empty()) {
		md += "- Default AZERTY/QWERTY physical_keycode movement (`move_forward`, `move_back`, `move_left`, `move_right`).\n";
	} else {
		for (int i = 0; i < input_actions.size(); i++) {
			md += "- `" + input_actions[i] + "`\n";
		}
	}

	md += "\n## Data Tables (`HybridDataTable`)\n";
	Array extra_tables = p_extra_context.get("data_tables", Array());
	for (int i = 0; i < csv_tables.size(); i++) {
		md += "- `" + csv_tables[i] + "`\n";
	}
	for (int i = 0; i < extra_tables.size(); i++) {
		md += "- `" + String(extra_tables[i]) + "`\n";
	}
	if (csv_tables.is_empty() && extra_tables.is_empty()) {
		md += "- No CSV tables detected yet.\n";
	}

	md += "\n## Quests (`HybridQuestManager`)\n";
	Array quests = p_extra_context.get("quests", Array());
	for (int i = 0; i < quests.size(); i++) {
		md += "- " + String(quests[i]) + "\n";
		quests_documented++;
	}
	if (quests.is_empty()) {
		md += "- No quests registered in context.\n";
	}

	md += "\n## Abilities (`HybridAbilitySystem`)\n";
	Array abilities = p_extra_context.get("abilities", Array());
	for (int i = 0; i < abilities.size(); i++) {
		md += "- " + String(abilities[i]) + "\n";
		abilities_documented++;
	}
	if (abilities.is_empty()) {
		md += "- No abilities registered in context.\n";
	}

	DirAccess::make_dir_recursive_absolute(p_output_md_path.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(p_output_md_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), out);
	f->store_string(md);
	f->close();

	out["ok"] = true;
	out["output_path"] = p_output_md_path;
	out["input_actions"] = input_actions.size();
	out["csv_tables"] = csv_tables.size() + extra_tables.size();
	out["quests"] = quests_documented;
	out["abilities"] = abilities_documented;
	out["bytes_written"] = md.utf8().length();
	return out;
}

void HybridGameWikiExporter::_bind_methods() {
	ClassDB::bind_static_method("HybridGameWikiExporter", D_METHOD("export_wiki_markdown", "project_dir", "output_md_path", "extra_context"), &HybridGameWikiExporter::export_wiki_markdown, DEFVAL(Dictionary()));
}

// ============================================================================
// P089: HybridUIAccessibilityAudit (WCAG 2.1 Contrast, Font >= 14px, Focus)
// ============================================================================

float HybridUIAccessibilityAudit::_relative_luminance(const Color &p_c) {
	auto lin = [](float p_ch) -> float {
		float v = CLAMP(p_ch, 0.0f, 1.0f);
		return (v <= 0.03928f) ? (v / 12.92f) : Math::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	return 0.2126f * lin(p_c.r) + 0.7152f * lin(p_c.g) + 0.0722f * lin(p_c.b);
}

float HybridUIAccessibilityAudit::compute_wcag_contrast(const Color &p_fg, const Color &p_bg) {
	float l1 = _relative_luminance(p_fg);
	float l2 = _relative_luminance(p_bg);
	if (l1 < l2) {
		SWAP(l1, l2);
	}
	return (l1 + 0.05f) / (l2 + 0.05f);
}

void HybridUIAccessibilityAudit::_audit_control_recursive(Node *p_node, const Color &p_inherited_bg, Array &r_issues, int &r_controls_checked) {
	if (!p_node) {
		return;
	}
	Color cur_bg = p_inherited_bg;
	if (ColorRect *cr = Object::cast_to<ColorRect>(p_node)) {
		cur_bg = cr->get_color();
	}

	if (Control *ctrl = Object::cast_to<Control>(p_node)) {
		r_controls_checked++;
		String node_name = String(ctrl->get_name());

		// 1. Check font size >= 14px on text controls.
		if (Object::cast_to<Label>(ctrl) || Object::cast_to<BaseButton>(ctrl) || Object::cast_to<LineEdit>(ctrl) || Object::cast_to<RichTextLabel>(ctrl)) {
			if (ctrl->has_theme_font_size_override(SNAME("font_size"))) {
				int fsz = ctrl->get_theme_font_size(SNAME("font_size"));
				if (fsz < 14) {
					Dictionary iss;
					iss["code"] = "SMALL_FONT_SIZE";
					iss["node"] = node_name;
					iss["font_size"] = fsz;
					iss["message"] = vformat("Control '%s' uses font_size=%d px (< 14 px minimum).", node_name, fsz);
					r_issues.push_back(iss);
				}
			}

			// 2. Check WCAG 2.1 contrast ratio >= 4.5 for normal text.
			if (ctrl->has_theme_color_override(SNAME("font_color"))) {
				Color fg = ctrl->get_theme_color(SNAME("font_color"));
				float ratio = compute_wcag_contrast(fg, cur_bg);
				if (ratio < 4.5f) {
					Dictionary iss;
					iss["code"] = "LOW_WCAG_CONTRAST";
					iss["node"] = node_name;
					iss["contrast_ratio"] = ratio;
					iss["message"] = vformat("Control '%s' has low WCAG contrast %.2f:1 (< 4.5:1 AA).", node_name, ratio);
					r_issues.push_back(iss);
				}
			}
		}

		// 3. Check keyboard/gamepad focusability on interactive widgets.
		if (Object::cast_to<BaseButton>(ctrl) || Object::cast_to<Slider>(ctrl) || Object::cast_to<LineEdit>(ctrl)) {
			if (ctrl->get_focus_mode() == Control::FOCUS_NONE) {
				Dictionary iss;
				iss["code"] = "NO_FOCUS_NAVIGATION";
				iss["node"] = node_name;
				iss["message"] = vformat("Interactive control '%s' has FOCUS_NONE (unreachable with gamepad/keyboard).", node_name);
				r_issues.push_back(iss);
			}
		}
	}

	for (int i = 0; i < p_node->get_child_count(); i++) {
		_audit_control_recursive(p_node->get_child(i), cur_bg, r_issues, r_controls_checked);
	}
}

Dictionary HybridUIAccessibilityAudit::audit_ui_tree(Node *p_root, const Color &p_default_bg) {
	Array issues;
	int checked = 0;
	_audit_control_recursive(p_root, p_default_bg, issues, checked);
	Dictionary d;
	d["accessible"] = issues.is_empty();
	d["controls_checked"] = checked;
	d["issue_count"] = issues.size();
	d["issues"] = issues;
	return d;
}

Dictionary HybridUIAccessibilityAudit::audit_ui_scene(const String &p_tscn_path, const Color &p_default_bg) {
	Dictionary out;
	out["accessible"] = false;
	Ref<PackedScene> ps = ResourceLoader::load(p_tscn_path);
	if (ps.is_null()) {
		out["error"] = "Failed to load UI scene: " + p_tscn_path;
		return out;
	}
	Node *inst = ps->instantiate();
	if (!inst) {
		out["error"] = "Failed to instantiate UI scene: " + p_tscn_path;
		return out;
	}
	out = audit_ui_tree(inst, p_default_bg);
	out["scene_path"] = p_tscn_path;
	memdelete(inst);
	return out;
}

void HybridUIAccessibilityAudit::_bind_methods() {
	ClassDB::bind_static_method("HybridUIAccessibilityAudit", D_METHOD("compute_wcag_contrast", "fg", "bg"), &HybridUIAccessibilityAudit::compute_wcag_contrast);
	ClassDB::bind_static_method("HybridUIAccessibilityAudit", D_METHOD("audit_ui_tree", "root", "default_bg"), &HybridUIAccessibilityAudit::audit_ui_tree, DEFVAL(Color(0.12f, 0.12f, 0.14f)));
	ClassDB::bind_static_method("HybridUIAccessibilityAudit", D_METHOD("audit_ui_scene", "tscn_path", "default_bg"), &HybridUIAccessibilityAudit::audit_ui_scene, DEFVAL(Color(0.12f, 0.12f, 0.14f)));
}

// ============================================================================
// P090: HybridGuidedTour
// ============================================================================

PackedStringArray HybridGuidedTour::get_available_tours() {
	return PackedStringArray({ "HybridWorldStudio", "HybridDialogueGraph", "HybridDoctor" });
}

Dictionary HybridGuidedTour::get_tour(const String &p_topic) {
	Dictionary d;
	PackedStringArray steps;
	if (p_topic == "HybridWorldStudio") {
		d["title"] = "2-Minute Tour: HybridWorldStudio";
		steps.push_back("1. Create a HybridWorldBlueprint (2x2 to 16x16 km) and paint 2D macro-biomes.");
		steps.push_back("2. Drop non-destructive Terrain Stamps, Rivers, Roads, and Settlements.");
		steps.push_back("3. Click Build/Update Dirty Chunks — your manual Layer 6 edits are always protected.");
	} else if (p_topic == "HybridDialogueGraph") {
		d["title"] = "2-Minute Tour: HybridDialogueGraph";
		steps.push_back("1. Add Dialogue, Choice, Condition, and Event nodes to your conversation graph.");
		steps.push_back("2. Link choices to HybridQuestManager flags and export strings via HybridTranslationSync.");
		steps.push_back("3. Preview live timing with HybridFacialController3D phonetic lip-sync.");
	} else if (p_topic == "HybridDoctor") {
		d["title"] = "2-Minute Tour: HybridDoctor";
		steps.push_back("1. Run Project Health Audit to catch RX 580 hazards (like MSAA 4x + SDFGI) and VRAM hogs.");
		steps.push_back("2. Use 1-click texture optimizations (2K, BC7, Mipmaps) and Pre-Release Checklist.");
		steps.push_back("3. Compare your measured frame times against HybridGPUBudgetGuide profiles.");
	} else {
		d["found"] = false;
		return d;
	}
	d["found"] = true;
	d["topic"] = p_topic;
	d["duration_minutes"] = 2;
	d["steps"] = steps;
	return d;
}

bool HybridGuidedTour::should_show_tour(const String &p_topic, const String &p_prefs_path) {
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(p_prefs_path) != OK) {
		return true;
	}
	return !bool(cf->get_value("dismissed", p_topic, false));
}

Error HybridGuidedTour::dismiss_tour(const String &p_topic, bool p_dont_show_again, const String &p_prefs_path) {
	Ref<ConfigFile> cf;
	cf.instantiate();
	cf->load(p_prefs_path);
	cf->set_value("dismissed", p_topic, p_dont_show_again);
	DirAccess::make_dir_recursive_absolute(p_prefs_path.get_base_dir());
	return cf->save(p_prefs_path);
}

Error HybridGuidedTour::reset_all_tours(const String &p_prefs_path) {
	Ref<ConfigFile> cf;
	cf.instantiate();
	DirAccess::make_dir_recursive_absolute(p_prefs_path.get_base_dir());
	return cf->save(p_prefs_path);
}

void HybridGuidedTour::_bind_methods() {
	ClassDB::bind_static_method("HybridGuidedTour", D_METHOD("get_available_tours"), &HybridGuidedTour::get_available_tours);
	ClassDB::bind_static_method("HybridGuidedTour", D_METHOD("get_tour", "topic"), &HybridGuidedTour::get_tour);
	ClassDB::bind_static_method("HybridGuidedTour", D_METHOD("should_show_tour", "topic", "prefs_path"), &HybridGuidedTour::should_show_tour, DEFVAL("user://hybrid_tours_prefs.cfg"));
	ClassDB::bind_static_method("HybridGuidedTour", D_METHOD("dismiss_tour", "topic", "dont_show_again", "prefs_path"), &HybridGuidedTour::dismiss_tour, DEFVAL(true), DEFVAL("user://hybrid_tours_prefs.cfg"));
	ClassDB::bind_static_method("HybridGuidedTour", D_METHOD("reset_all_tours", "prefs_path"), &HybridGuidedTour::reset_all_tours, DEFVAL("user://hybrid_tours_prefs.cfg"));
}
