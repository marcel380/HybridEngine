/**************************************************************************/
/*  hybrid_memory_budget.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/variant/dictionary.h"

class HybridMemoryBudget : public Object {
	GDCLASS(HybridMemoryBudget, Object);

private:
	static inline HybridMemoryBudget *singleton = nullptr;

	double vram_warning_mb = 6144.0;
	double vram_critical_mb = 7000.0;
	double min_free_ram_mb = 1536.0;
	bool monitor_enabled = true;
	double poll_accum = 0.0;
	bool tree_connected = false;

	void _ensure_connected();
	void _on_process_frame();

protected:
	static void _bind_methods();

public:
	static HybridMemoryBudget *get_singleton() { return singleton; }

	void _on_deferred_init();
	void _disconnect_signals();

	void set_vram_warning_mb(double p_mb);
	double get_vram_warning_mb() const { return vram_warning_mb; }

	void set_vram_critical_mb(double p_mb);
	double get_vram_critical_mb() const { return vram_critical_mb; }

	void set_min_free_ram_mb(double p_mb);
	double get_min_free_ram_mb() const { return min_free_ram_mb; }

	void set_monitor_enabled(bool p_enable);
	bool is_monitor_enabled() const { return monitor_enabled; }

	Dictionary check_now();
	Dictionary get_memory_report() const;

	HybridMemoryBudget();
	~HybridMemoryBudget();
};
