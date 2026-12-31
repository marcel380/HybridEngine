/**************************************************************************/
/*  hybrid_profiler_overlay.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/variant/dictionary.h"
#include "scene/main/canvas_layer.h"

class ColorRect;
class Control;
class Label;

class HybridProfilerOverlay : public CanvasLayer {
	GDCLASS(HybridProfilerOverlay, CanvasLayer);

private:
	static constexpr int HISTORY_LEN = 120;

	bool overlay_visible = true;
	float sample_history_ms[HISTORY_LEN] = {};
	int history_cursor = 0;
	int history_filled = 0;
	double update_accum = 0.0;

	double current_fps = 0.0;
	double one_percent_low_fps = 0.0;
	double avg_frame_ms = 0.0;
	uint64_t last_draw_calls = 0;
	uint64_t last_primitives = 0;
	double last_vram_mb = 0.0;
	double last_tex_mb = 0.0;
	double last_ram_free_mb = 0.0;

	ColorRect *bg_panel = nullptr;
	Label *stats_label = nullptr;

	void _ensure_ui();
	void _refresh_metrics_text();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_overlay_visible(bool p_visible);
	bool is_overlay_visible() const { return overlay_visible; }
	void toggle();

	void record_frame_time_ms(float p_ms);
	Dictionary get_metrics() const;
	// P083: Human-language bottleneck explainer with 1-2 actionable tips.
	Dictionary explain_bottleneck() const;
	String get_human_diagnosis_text() const;

	HybridProfilerOverlay();
};
