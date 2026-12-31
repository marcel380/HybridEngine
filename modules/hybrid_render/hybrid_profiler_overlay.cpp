/**************************************************************************/
/*  hybrid_profiler_overlay.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_profiler_overlay.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/label.h"
#include "servers/rendering/rendering_server.h"

#include <algorithm>
#include <vector>

HybridProfilerOverlay::HybridProfilerOverlay() {
	set_layer(100);
}

void HybridProfilerOverlay::_ensure_ui() {
	if (bg_panel || !is_inside_tree()) {
		return;
	}
	bg_panel = memnew(ColorRect);
	bg_panel->set_name("_HybridProfilerPanel");
	bg_panel->set_position(Vector2(12, 12));
	bg_panel->set_size(Vector2(540, 174));
	bg_panel->set_color(Color(0.04f, 0.06f, 0.09f, 0.82f));
	bg_panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	add_child(bg_panel);

	stats_label = memnew(Label);
	stats_label->set_name("_HybridProfilerLabel");
	stats_label->set_position(Vector2(12, 8));
	stats_label->set_size(Vector2(516, 158));
	stats_label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	stats_label->set_text("Hybrid Engine 4.0 Profiler initializing...");
	bg_panel->add_child(stats_label);
	bg_panel->set_visible(overlay_visible);
}

void HybridProfilerOverlay::record_frame_time_ms(float p_ms) {
	float clamped = CLAMP(p_ms, 0.1f, 500.0f);
	sample_history_ms[history_cursor] = clamped;
	history_cursor = (history_cursor + 1) % HISTORY_LEN;
	if (history_filled < HISTORY_LEN) {
		history_filled++;
	}

	double sum = 0.0;
	std::vector<float> sorted;
	sorted.reserve(size_t(history_filled));
	for (int i = 0; i < history_filled; i++) {
		sum += double(sample_history_ms[i]);
		sorted.push_back(sample_history_ms[i]);
	}
	avg_frame_ms = sum / double(MAX(1, history_filled));
	current_fps = (avg_frame_ms > 0.01) ? (1000.0 / avg_frame_ms) : 0.0;

	std::sort(sorted.begin(), sorted.end());
	int p99_idx = CLAMP(int(float(sorted.size()) * 0.99f), 0, int(sorted.size()) - 1);
	double p99_ms = double(sorted[size_t(p99_idx)]);
	one_percent_low_fps = (p99_ms > 0.01) ? (1000.0 / p99_ms) : 0.0;
}

void HybridProfilerOverlay::_refresh_metrics_text() {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs) {
		last_draw_calls = rs->get_rendering_info(RSE::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME);
		last_primitives = rs->get_rendering_info(RSE::RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME);
		last_vram_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0);
		last_tex_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_TEXTURE_MEM_USED)) / (1024.0 * 1024.0);
	}
	if (OS::get_singleton()) {
		Dictionary mem = OS::get_singleton()->get_memory_info();
		int64_t free_bytes = int64_t(mem.get("free", int64_t(0)));
		last_ram_free_mb = double(free_bytes) / (1024.0 * 1024.0);
	}

	if (stats_label && overlay_visible) {
		String gpu = rs ? rs->get_video_adapter_name() : String("GPU");
		// Compact ASCII sparkline of last 24 frame times.
		String spark;
		int bars = MIN(24, history_filled);
		for (int i = bars - 1; i >= 0; i--) {
			int idx = (history_cursor - 1 - i + HISTORY_LEN) % HISTORY_LEN;
			float ms = sample_history_ms[idx];
			spark += (ms < 12.0f) ? "_" : ((ms < 17.5f) ? "-" : ((ms < 28.0f) ? "=" : "#"));
		}
		// T088: Query HybridBudgetTracker for subsystem budget status and alert highlighting.
		String budget_line;
		bool any_over_budget = false;
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridBudgetTracker")) {
			if (Object *tracker = Engine::get_singleton()->get_singleton_object("HybridBudgetTracker")) {
				budget_line = "\n" + String(tracker->call(SNAME("get_overlay_summary")));
				PackedStringArray exceeded = tracker->call(SNAME("get_exceeded_subsystems"));
				any_over_budget = !exceeded.is_empty();
			}
		}
		if (bg_panel) {
			bg_panel->set_color(any_over_budget ? Color(0.24f, 0.05f, 0.05f, 0.88f) : Color(0.04f, 0.06f, 0.09f, 0.82f));
			bg_panel->set_size(any_over_budget ? Vector2(560, 214) : Vector2(540, 174));
		}
		if (stats_label) {
			stats_label->set_size(any_over_budget ? Vector2(536, 198) : Vector2(516, 158));
		}
		String diag_line = any_over_budget ? ("\n" + get_human_diagnosis_text()) : String();

		String txt = vformat(
				"HYBRID 4.0 PROFILER | %s\nFPS: %.1f  (1%% Low: %.1f)  Frame: %.2f ms\nDraw Calls: %d  |  Primitives: %d\nVRAM: %.1f MB (Tex: %.1f MB)  |  RAM Free: %.0f MB\nFrame Graph: [%s]%s%s",
				gpu, current_fps, one_percent_low_fps, avg_frame_ms,
				int64_t(last_draw_calls), int64_t(last_primitives),
				last_vram_mb, last_tex_mb, last_ram_free_mb, spark, budget_line, diag_line);
		stats_label->set_text(txt);
	}
}

void HybridProfilerOverlay::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_ui();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			double dt = get_process_delta_time();
			record_frame_time_ms(float(dt * 1000.0));
			update_accum += dt;
			if (update_accum >= 0.2) {
				update_accum = 0.0;
				_refresh_metrics_text();
			}
		} break;
	}
}

void HybridProfilerOverlay::set_overlay_visible(bool p_visible) {
	overlay_visible = p_visible;
	if (bg_panel) {
		bg_panel->set_visible(p_visible);
	}
}

void HybridProfilerOverlay::toggle() {
	set_overlay_visible(!overlay_visible);
}

Dictionary HybridProfilerOverlay::get_metrics() const {
	Dictionary d;
	d["fps"] = current_fps;
	d["one_percent_low_fps"] = one_percent_low_fps;
	d["avg_frame_ms"] = avg_frame_ms;
	d["draw_calls"] = int64_t(last_draw_calls);
	d["primitives"] = int64_t(last_primitives);
	d["vram_mb"] = last_vram_mb;
	d["texture_mem_mb"] = last_tex_mb;
	d["ram_free_mb"] = last_ram_free_mb;
	if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridBudgetTracker")) {
		if (Object *tracker = Engine::get_singleton()->get_singleton_object("HybridBudgetTracker")) {
			d["subsystem_budgets"] = tracker->call(SNAME("get_report"));
		}
	}
	return d;
}

Dictionary HybridProfilerOverlay::explain_bottleneck() const {
	Dictionary out;
	String dominant = "render";
	double dominant_ms = avg_frame_ms;
	double dominant_budget = 16.6;
	double max_ratio = 0.0;
	bool over_budget = false;

	if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridBudgetTracker")) {
		if (Object *tracker = Engine::get_singleton()->get_singleton_object("HybridBudgetTracker")) {
			Dictionary report = tracker->call(SNAME("get_report"));
			Dictionary subs = report.has("subsystems") ? Dictionary(report["subsystems"]) : report;
			Array keys = subs.keys();
			for (int i = 0; i < keys.size(); i++) {
				if (subs[keys[i]].get_type() != Variant::DICTIONARY) {
					continue;
				}
				String sub = String(keys[i]);
				Dictionary row = subs[keys[i]];
				double cur_ms = double(row.get("last_ms", 0.0));
				double bud_ms = MAX(0.05, double(row.get("budget_ms", 16.6)));
				double ratio = cur_ms / bud_ms;
				if (ratio > max_ratio) {
					max_ratio = ratio;
					dominant = sub;
					dominant_ms = cur_ms;
					dominant_budget = bud_ms;
					over_budget = cur_ms > bud_ms;
				}
			}
		}
	}

	PackedStringArray actions;
	if (dominant == "render") {
		actions.push_back("Enable HybridDRSController with FSR 2.2 Quality or lower shadow distance in HybridLightLODManager.");
		actions.push_back("Verify MSAA 4x is not combined with SDFGI and check HybridGPUCuller visibility filtering.");
	} else if (dominant == "water") {
		actions.push_back("Lower HybridWater3D mesh_subdivisions to 64-96 or disable Ocean FFT on small inland lakes.");
		actions.push_back("Reduce reflection_steps in HybridReflectionBlender and keep foam disabled on calm rivers.");
	} else if (dominant == "world") {
		actions.push_back("Enable HybridHLODBuilder + HybridOctahedralImpostor on distant chunks and raise HybridFoliage3D cull distance.");
		actions.push_back("Bake static terrain chunks with Zstd compression via HybridWorldBaker.");
	} else if (dominant == "physics") {
		actions.push_back("Use HybridSmartCollisionAssistant to replace complex trimeshes with box/capsule/convex shapes.");
		actions.push_back("Reduce active RigidBody3D sleep thresholds or throttle distant AI physics via HybridTickScheduler.");
	} else if (dominant == "ai") {
		actions.push_back("Stagger distant NPC perception ticks with HybridTickScheduler and move crowd animation to HybridCrowdSkinning.");
		actions.push_back("Cap active pathfinding queries per frame in HybridNavStreamer3D.");
	} else if (dominant == "audio") {
		actions.push_back("Lower max simultaneous voices and audio raycast update rate in HybridAmbientSoundscape.");
		actions.push_back("Stream long ambient tracks from disk instead of keeping uncompressed WAV buffers resident.");
	} else {
		actions.push_back("Inspect subsystem timings in HybridBudgetTracker and reduce per-frame work in the top pass.");
	}

	String severity = over_budget ? ((max_ratio >= 1.5) ? "CRITICAL" : "WARNING") : "OK";
	String human_text;
	if (over_budget) {
		human_text = vformat("Bottleneck: '%s' takes %.2f ms (budget %.2f ms, %.0f%%). Tip: %s",
				dominant, dominant_ms, dominant_budget, max_ratio * 100.0, actions[0]);
	} else {
		human_text = vformat("Frame healthy (%.2f ms avg). Top pass: '%s' (%.2f / %.2f ms).",
				avg_frame_ms, dominant, dominant_ms, dominant_budget);
	}

	out["dominant_subsystem"] = dominant;
	out["dominant_ms"] = dominant_ms;
	out["budget_ms"] = dominant_budget;
	out["ratio"] = max_ratio;
	out["severity"] = severity;
	out["over_budget"] = over_budget;
	out["diagnosis_human"] = human_text;
	out["recommended_actions"] = actions;
	return out;
}

String HybridProfilerOverlay::get_human_diagnosis_text() const {
	return String(explain_bottleneck().get("diagnosis_human", String()));
}

void HybridProfilerOverlay::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_overlay_visible", "visible"), &HybridProfilerOverlay::set_overlay_visible);
	ClassDB::bind_method(D_METHOD("is_overlay_visible"), &HybridProfilerOverlay::is_overlay_visible);
	ClassDB::bind_method(D_METHOD("toggle"), &HybridProfilerOverlay::toggle);
	ClassDB::bind_method(D_METHOD("record_frame_time_ms", "ms"), &HybridProfilerOverlay::record_frame_time_ms);
	ClassDB::bind_method(D_METHOD("get_metrics"), &HybridProfilerOverlay::get_metrics);
	ClassDB::bind_method(D_METHOD("explain_bottleneck"), &HybridProfilerOverlay::explain_bottleneck);
	ClassDB::bind_method(D_METHOD("get_human_diagnosis_text"), &HybridProfilerOverlay::get_human_diagnosis_text);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "overlay_visible"), "set_overlay_visible", "is_overlay_visible");
}
