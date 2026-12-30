/**************************************************************************/
/*  hybrid_memory_budget.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_memory_budget.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/main/scene_tree.h"
#include "servers/rendering/rendering_server.h"

HybridMemoryBudget::HybridMemoryBudget() {
	singleton = this;
}

HybridMemoryBudget::~HybridMemoryBudget() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridMemoryBudget::_on_deferred_init() {
	_ensure_connected();
}

void HybridMemoryBudget::_ensure_connected() {
	if (tree_connected || !SceneTree::get_singleton()) {
		return;
	}
	SceneTree::get_singleton()->connect(SNAME("process_frame"), callable_mp(this, &HybridMemoryBudget::_on_process_frame));
	tree_connected = true;
}

void HybridMemoryBudget::_disconnect_signals() {
	if (tree_connected && SceneTree::get_singleton()) {
		Callable cb = callable_mp(this, &HybridMemoryBudget::_on_process_frame);
		if (SceneTree::get_singleton()->is_connected(SNAME("process_frame"), cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("process_frame"), cb);
		}
		tree_connected = false;
	}
}

void HybridMemoryBudget::_on_process_frame() {
	if (!monitor_enabled) {
		return;
	}
	poll_accum += 0.016;
	if (poll_accum >= 1.0) {
		poll_accum = 0.0;
		check_now();
	}
}

Dictionary HybridMemoryBudget::get_memory_report() const {
	Dictionary report;
	double vram_mb = 0.0;
	double tex_mb = 0.0;
	double buf_mb = 0.0;
	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		vram_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0);
		tex_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_TEXTURE_MEM_USED)) / (1024.0 * 1024.0);
		buf_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_BUFFER_MEM_USED)) / (1024.0 * 1024.0);
	}

	double ram_physical_mb = 0.0;
	double ram_free_mb = 0.0;
	if (OS::get_singleton()) {
		// On Windows Godot 4.8, OS::get_memory_info() exposes "physical" and "free" (never "available").
		Dictionary mem = OS::get_singleton()->get_memory_info();
		ram_physical_mb = double(int64_t(mem.get("physical", int64_t(0)))) / (1024.0 * 1024.0);
		ram_free_mb = double(int64_t(mem.get("free", int64_t(0)))) / (1024.0 * 1024.0);
	}

	report["vram_used_mb"] = vram_mb;
	report["texture_mem_mb"] = tex_mb;
	report["buffer_mem_mb"] = buf_mb;
	report["vram_warning_mb"] = vram_warning_mb;
	report["vram_critical_mb"] = vram_critical_mb;
	report["ram_physical_mb"] = ram_physical_mb;
	report["ram_free_mb"] = ram_free_mb;
	report["min_free_ram_mb"] = min_free_ram_mb;
	report["vram_over_warning"] = vram_mb >= vram_warning_mb;
	report["vram_over_critical"] = vram_mb >= vram_critical_mb;
	report["ram_low"] = (ram_physical_mb > 0.0 && ram_free_mb < min_free_ram_mb);

	// T081: Expose HybridFrameArena telemetry when HybridCore module is active.
	if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridFrameArena")) {
		if (Object *arena = Engine::get_singleton()->get_singleton_object("HybridFrameArena")) {
			Dictionary astats = arena->call(SNAME("get_stats"));
			report["frame_arena_used_mb"] = double(int64_t(astats.get("used_bytes", int64_t(0)))) / (1024.0 * 1024.0);
			report["frame_arena_peak_mb"] = double(int64_t(astats.get("peak_used_bytes", int64_t(0)))) / (1024.0 * 1024.0);
			report["frame_arena_capacity_mb"] = double(int64_t(astats.get("capacity_bytes", int64_t(0)))) / (1024.0 * 1024.0);
			report["frame_arena_allocs"] = int64_t(astats.get("frame_allocations", int64_t(0)));
		}
	}
	return report;
}

Dictionary HybridMemoryBudget::check_now() {
	Dictionary report = get_memory_report();
	if (bool(report["vram_over_warning"])) {
		emit_signal(SNAME("vram_budget_exceeded"), double(report["vram_used_mb"]), vram_warning_mb);
	}
	if (bool(report["ram_low"])) {
		emit_signal(SNAME("ram_low_warning"), double(report["ram_free_mb"]), min_free_ram_mb);
	}
	return report;
}

void HybridMemoryBudget::set_vram_warning_mb(double p_mb) { vram_warning_mb = MAX(256.0, p_mb); }
void HybridMemoryBudget::set_vram_critical_mb(double p_mb) { vram_critical_mb = MAX(vram_warning_mb, p_mb); }
void HybridMemoryBudget::set_min_free_ram_mb(double p_mb) { min_free_ram_mb = MAX(128.0, p_mb); }
void HybridMemoryBudget::set_monitor_enabled(bool p_enable) { monitor_enabled = p_enable; }

void HybridMemoryBudget::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_vram_warning_mb", "mb"), &HybridMemoryBudget::set_vram_warning_mb);
	ClassDB::bind_method(D_METHOD("get_vram_warning_mb"), &HybridMemoryBudget::get_vram_warning_mb);
	ClassDB::bind_method(D_METHOD("set_vram_critical_mb", "mb"), &HybridMemoryBudget::set_vram_critical_mb);
	ClassDB::bind_method(D_METHOD("get_vram_critical_mb"), &HybridMemoryBudget::get_vram_critical_mb);
	ClassDB::bind_method(D_METHOD("set_min_free_ram_mb", "mb"), &HybridMemoryBudget::set_min_free_ram_mb);
	ClassDB::bind_method(D_METHOD("get_min_free_ram_mb"), &HybridMemoryBudget::get_min_free_ram_mb);
	ClassDB::bind_method(D_METHOD("set_monitor_enabled", "enabled"), &HybridMemoryBudget::set_monitor_enabled);
	ClassDB::bind_method(D_METHOD("is_monitor_enabled"), &HybridMemoryBudget::is_monitor_enabled);
	ClassDB::bind_method(D_METHOD("check_now"), &HybridMemoryBudget::check_now);
	ClassDB::bind_method(D_METHOD("get_memory_report"), &HybridMemoryBudget::get_memory_report);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "vram_warning_mb", PROPERTY_HINT_RANGE, "256.0,32768.0,256.0,suffix:MB"), "set_vram_warning_mb", "get_vram_warning_mb");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "vram_critical_mb", PROPERTY_HINT_RANGE, "512.0,32768.0,256.0,suffix:MB"), "set_vram_critical_mb", "get_vram_critical_mb");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_free_ram_mb", PROPERTY_HINT_RANGE, "128.0,16384.0,128.0,suffix:MB"), "set_min_free_ram_mb", "get_min_free_ram_mb");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "monitor_enabled"), "set_monitor_enabled", "is_monitor_enabled");

	ADD_SIGNAL(MethodInfo("vram_budget_exceeded", PropertyInfo(Variant::FLOAT, "used_mb"), PropertyInfo(Variant::FLOAT, "limit_mb")));
	ADD_SIGNAL(MethodInfo("ram_low_warning", PropertyInfo(Variant::FLOAT, "free_mb"), PropertyInfo(Variant::FLOAT, "min_mb")));
}
