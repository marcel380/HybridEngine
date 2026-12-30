/**************************************************************************/
/*  hybrid_gpu_pipeline.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_gpu_pipeline.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/main/viewport.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/resources/multimesh.h"
#endif

#include <cmath>

// ======================== HybridPSOCacheManager (T006) ========================

static constexpr uint32_t HYPS_MAGIC = 0x53505948u; // "HYPS"
static constexpr uint32_t HYPS_VERSION = 1u;

HybridPSOCacheManager::HybridPSOCacheManager() {
	if (!singleton) {
		singleton = this;
	}
}

HybridPSOCacheManager::~HybridPSOCacheManager() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

String HybridPSOCacheManager::_compute_driver_fingerprint() {
	String adapter = "Headless";
	String vendor = "Generic";
	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		String a = rs->get_video_adapter_name();
		String v = rs->get_video_adapter_vendor();
		if (!a.is_empty()) {
			adapter = a;
		}
		if (!v.is_empty()) {
			vendor = v;
		}
	}
	return vformat("Hybrid4.0|%s|%s", vendor, adapter);
}

void HybridPSOCacheManager::record_shader_descriptor(const StringName &p_key, const String &p_shader_hash, const Dictionary &p_pipeline_state) {
	ERR_FAIL_COND(p_key == StringName());
	DescriptorEntry e;
	e.key = p_key;
	e.shader_hash = p_shader_hash;
	e.pipeline_state = p_pipeline_state.duplicate(true);
	descriptors[p_key] = e;
}

Error HybridPSOCacheManager::save_cache(const String &p_override_path) const {
	String target = p_override_path.is_empty() ? cache_path : p_override_path;
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(target) : target;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	Array items;
	for (const KeyValue<StringName, DescriptorEntry> &kv : descriptors) {
		Dictionary d;
		d["key"] = String(kv.value.key);
		d["shader_hash"] = kv.value.shader_hash;
		d["state"] = kv.value.pipeline_state;
		items.push_back(d);
	}

	Dictionary payload;
	payload["driver_fingerprint"] = _compute_driver_fingerprint();
	payload["timestamp"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	payload["descriptors"] = items;

	CharString utf8 = JSON::stringify(payload).utf8();
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);

	f->store_32(HYPS_MAGIC);
	f->store_32(HYPS_VERSION);
	f->store_32(uint32_t(utf8.length()));
	if (utf8.length() > 0) {
		f->store_buffer(reinterpret_cast<const uint8_t *>(utf8.get_data()), uint64_t(utf8.length()));
	}
	f->flush();
	return OK;
}

Dictionary HybridPSOCacheManager::load_cache(const String &p_override_path) {
	Dictionary out;
	out["ok"] = false;
	out["loaded_count"] = 0;
	out["driver_matched"] = false;

	String target = p_override_path.is_empty() ? cache_path : p_override_path;
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(target) : target;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null() || f->get_length() < 12) {
		out["error"] = "PSO cache missing or too small.";
		return out;
	}

	uint32_t magic = f->get_32();
	uint32_t ver = f->get_32();
	uint32_t len = f->get_32();
	if (magic != HYPS_MAGIC || ver != HYPS_VERSION || len == 0 || f->get_length() < 12 + len) {
		out["error"] = "PSO cache header invalid.";
		return out;
	}

	PackedByteArray buf = f->get_buffer(int64_t(len));
	String json_str = String::utf8(reinterpret_cast<const char *>(buf.ptr()), buf.size());
	Variant parsed = JSON::parse_string(json_str);
	if (parsed.get_type() != Variant::DICTIONARY) {
		out["error"] = "PSO cache JSON corrupted.";
		return out;
	}

	Dictionary payload = parsed;
	String cached_fp = String(payload.get("driver_fingerprint", ""));
	String cur_fp = _compute_driver_fingerprint();
	last_load_driver_matched = (cached_fp == cur_fp);

	if (!last_load_driver_matched) {
		out["error"] = "Driver/GPU fingerprint changed; cache invalidated.";
		out["cached_driver"] = cached_fp;
		out["current_driver"] = cur_fp;
		return out;
	}

	descriptors.clear();
	Array items = payload.get("descriptors", Array());
	int loaded = 0;
	for (int i = 0; i < items.size(); i++) {
		if (items[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary d = items[i];
		StringName key(String(d.get("key", "")));
		if (key == StringName()) {
			continue;
		}
		DescriptorEntry e;
		e.key = key;
		e.shader_hash = String(d.get("shader_hash", ""));
		e.pipeline_state = d.get("state", Dictionary());
		descriptors[key] = e;
		loaded++;
	}

	out["ok"] = true;
	out["driver_matched"] = true;
	out["loaded_count"] = loaded;
	out["driver_fingerprint"] = cur_fp;
	return out;
}

void HybridPSOCacheManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_cache_path", "path"), &HybridPSOCacheManager::set_cache_path);
	ClassDB::bind_method(D_METHOD("get_cache_path"), &HybridPSOCacheManager::get_cache_path);
	ClassDB::bind_method(D_METHOD("record_shader_descriptor", "key", "shader_hash", "pipeline_state"), &HybridPSOCacheManager::record_shader_descriptor, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("has_descriptor", "key"), &HybridPSOCacheManager::has_descriptor);
	ClassDB::bind_method(D_METHOD("get_descriptor_count"), &HybridPSOCacheManager::get_descriptor_count);
	ClassDB::bind_method(D_METHOD("clear_descriptors"), &HybridPSOCacheManager::clear_descriptors);
	ClassDB::bind_method(D_METHOD("save_cache", "override_path"), &HybridPSOCacheManager::save_cache, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("load_cache", "override_path"), &HybridPSOCacheManager::load_cache, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("get_driver_fingerprint"), &HybridPSOCacheManager::get_driver_fingerprint);
}

// ======================== HybridDRSController (T007) ========================

void HybridDRSController::set_target_fps(float p_fps) {
	target_fps = CLAMP(p_fps, 24.0f, 240.0f);
}

void HybridDRSController::set_scale_range(float p_min_scale, float p_max_scale) {
	min_scale = CLAMP(p_min_scale, 0.35f, 1.0f);
	max_scale = CLAMP(p_max_scale, min_scale, 1.0f);
	current_scale = CLAMP(current_scale, min_scale, max_scale);
	_apply_scale_to_viewport();
}

void HybridDRSController::_apply_scale_to_viewport() {
	if (is_inside_tree()) {
		if (Viewport *vp = get_viewport()) {
			vp->set_scaling_3d_scale(current_scale);
		}
	}
}

float HybridDRSController::feed_gpu_frame_ms(float p_gpu_ms) {
	float sample = CLAMP(p_gpu_ms, 0.5f, 250.0f);
	history_ms[history_cursor] = sample;
	history_cursor = (history_cursor + 1) % window_size;
	if (history_filled < window_size) {
		history_filled++;
	}

	double sum = 0.0;
	for (int i = 0; i < history_filled; i++) {
		sum += double(history_ms[i]);
	}
	avg_gpu_ms = float(sum / double(MAX(1, history_filled)));

	if (!enabled) {
		return current_scale;
	}

	float budget_ms = 1000.0f / MAX(1.0f, target_fps);
	float prev = current_scale;
	if (avg_gpu_ms > budget_ms) {
		float overload = CLAMP((avg_gpu_ms - budget_ms) / budget_ms, 0.2f, 2.0f);
		current_scale = MAX(min_scale, current_scale - step_down * overload);
	} else if (avg_gpu_ms < budget_ms - headroom_ms) {
		current_scale = MIN(max_scale, current_scale + step_up);
	}

	if (!Math::is_equal_approx(prev, current_scale)) {
		adjustment_count++;
		_apply_scale_to_viewport();
		emit_signal(SNAME("scale_changed"), current_scale, avg_gpu_ms);
	}
	return current_scale;
}

void HybridDRSController::reset_scale() {
	current_scale = max_scale;
	history_cursor = 0;
	history_filled = 0;
	avg_gpu_ms = 0.0f;
	_apply_scale_to_viewport();
}

Dictionary HybridDRSController::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["target_fps"] = target_fps;
	d["budget_ms"] = 1000.0f / MAX(1.0f, target_fps);
	d["avg_gpu_ms"] = avg_gpu_ms;
	d["current_scale"] = current_scale;
	d["min_scale"] = min_scale;
	d["max_scale"] = max_scale;
	d["adjustments"] = adjustment_count;
	return d;
}

void HybridDRSController::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled) {
				feed_gpu_frame_ms(float(get_process_delta_time() * 1000.0));
			}
		} break;
	}
}

void HybridDRSController::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridDRSController::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridDRSController::is_enabled);
	ClassDB::bind_method(D_METHOD("set_target_fps", "fps"), &HybridDRSController::set_target_fps);
	ClassDB::bind_method(D_METHOD("get_target_fps"), &HybridDRSController::get_target_fps);
	ClassDB::bind_method(D_METHOD("set_scale_range", "min_scale", "max_scale"), &HybridDRSController::set_scale_range);
	ClassDB::bind_method(D_METHOD("get_min_scale"), &HybridDRSController::get_min_scale);
	ClassDB::bind_method(D_METHOD("get_max_scale"), &HybridDRSController::get_max_scale);
	ClassDB::bind_method(D_METHOD("get_current_scale"), &HybridDRSController::get_current_scale);
	ClassDB::bind_method(D_METHOD("feed_gpu_frame_ms", "gpu_ms"), &HybridDRSController::feed_gpu_frame_ms);
	ClassDB::bind_method(D_METHOD("reset_scale"), &HybridDRSController::reset_scale);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridDRSController::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "target_fps", PROPERTY_HINT_RANGE, "24.0,240.0,1.0"), "set_target_fps", "get_target_fps");
	ADD_SIGNAL(MethodInfo("scale_changed", PropertyInfo(Variant::FLOAT, "new_scale"), PropertyInfo(Variant::FLOAT, "avg_gpu_ms")));
}

// ======================== HybridCrowdSkinning (T009) ========================

#ifndef _3D_DISABLED

Ref<Shader> HybridCrowdSkinning::shared_vat_shader;

static const char *HYBRID_CROWD_VAT_SHADER_CODE = R"GODOT(
shader_type spatial;
render_mode cull_back, diffuse_lambert, specular_schlick_ggx;

uniform sampler2D vat_positions : filter_linear, repeat_enable;
uniform float vat_frame_count = 16.0;
uniform float vat_vertex_count = 64.0;
uniform float global_time = 0.0;
uniform vec4 base_albedo : source_color = vec4(0.76, 0.80, 0.88, 1.0);

void vertex() {
	float phase = INSTANCE_CUSTOM.x;
	float speed = max(0.1, INSTANCE_CUSTOM.y);
	float frame_v = fract(phase + global_time * speed);
	float v_u = (float(VERTEX_ID) + 0.5) / max(1.0, vat_vertex_count);
	vec3 vat_offset = textureLod(vat_positions, vec2(v_u, frame_v), 0.0).xyz;
	VERTEX += vat_offset;
}

void fragment() {
	ALBEDO = base_albedo.rgb;
	ROUGHNESS = 0.55;
}
)GODOT";

void HybridCrowdSkinning::_ensure_vat_shader() {
	if (shared_vat_shader.is_null()) {
		shared_vat_shader.instantiate();
		shared_vat_shader->set_code(String::utf8(HYBRID_CROWD_VAT_SHADER_CODE));
	}
}

void HybridCrowdSkinning::cleanup_shared_shader() {
	shared_vat_shader.unref();
}

Ref<ImageTexture> HybridCrowdSkinning::bake_vat_from_mesh(const Ref<Mesh> &p_base_mesh, int p_frame_count, float p_amplitude) {
	ERR_FAIL_COND_V(p_base_mesh.is_null() || p_base_mesh->get_surface_count() == 0, Ref<ImageTexture>());
	Array surf = p_base_mesh->surface_get_arrays(0);
	PackedVector3Array verts = surf.size() > Mesh::ARRAY_VERTEX ? PackedVector3Array(surf[Mesh::ARRAY_VERTEX]) : PackedVector3Array();
	int vcount = CLAMP(verts.size(), 1, 4096);
	int fcount = CLAMP(p_frame_count, 4, 128);

	Ref<Image> img = Image::create_empty(vcount, fcount, false, Image::FORMAT_RGBAF);
	for (int f = 0; f < fcount; f++) {
		float t = (float(f) / float(fcount)) * Math::TAU;
		for (int v = 0; v < vcount; v++) {
			const Vector3 &p = verts[v % verts.size()];
			float h_factor = CLAMP(float(p.y) + 0.5f, 0.0f, 2.0f);
			float dx = std::sin(t + float(p.y) * 2.5f) * p_amplitude * 0.5f * h_factor;
			float dy = std::abs(std::sin(t)) * p_amplitude * 0.35f;
			float dz = std::cos(t + float(p.x) * 2.0f) * p_amplitude * 0.4f * h_factor;
			img->set_pixel(v, f, Color(dx, dy, dz, 1.0f));
		}
	}

	vat_frame_count = fcount;
	vat_vertex_count = vcount;
	vat_texture = ImageTexture::create_from_image(img);

	_ensure_vat_shader();
	if (vat_material.is_null()) {
		vat_material.instantiate();
	}
	vat_material->set_shader(shared_vat_shader);
	vat_material->set_shader_parameter(SNAME("vat_positions"), vat_texture);
	vat_material->set_shader_parameter(SNAME("vat_frame_count"), float(vat_frame_count));
	vat_material->set_shader_parameter(SNAME("vat_vertex_count"), float(vat_vertex_count));
	return vat_texture;
}

Dictionary HybridCrowdSkinning::setup_crowd(int p_instance_count, const Ref<Mesh> &p_base_mesh, float p_area_radius) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_base_mesh.is_null(), out);

	if (vat_texture.is_null()) {
		bake_vat_from_mesh(p_base_mesh, vat_frame_count);
	}

	int count = CLAMP(p_instance_count, 1, 10000);
	crowd_count = count;
	agent_positions.resize(uint32_t(count));
	agent_phases.resize(uint32_t(count));
	agent_speeds.resize(uint32_t(count));

	Ref<MultiMesh> mm;
	mm.instantiate();
	mm->set_transform_format(MultiMesh::TRANSFORM_3D);
	mm->set_use_custom_data(true);
	mm->set_mesh(p_base_mesh);
	mm->set_instance_count(count);

	float radius = MAX(2.0f, p_area_radius);
	uint64_t rng = 0x9E3779B97F4A7C15ULL;
	auto next_f = [&]() -> float {
		rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
		return float((rng >> 33) & 0x7FFFFFFFu) / float(0x7FFFFFFFu);
	};

	for (int i = 0; i < count; i++) {
		float ang = next_f() * Math::TAU;
		float dist = std::sqrt(next_f()) * radius;
		Vector3 pos(std::cos(ang) * dist, 0.0f, std::sin(ang) * dist);
		agent_positions[uint32_t(i)] = pos;
		agent_phases[uint32_t(i)] = next_f();
		agent_speeds[uint32_t(i)] = 0.7f + next_f() * 0.8f;

		Basis b(Vector3(0, 1, 0), next_f() * Math::TAU);
		mm->set_instance_transform(i, Transform3D(b, pos));
		mm->set_instance_custom_data(i, Color(agent_phases[uint32_t(i)], agent_speeds[uint32_t(i)], 0.0f, 1.0f));
	}

	if (!crowd_mmi) {
		crowd_mmi = memnew(MultiMeshInstance3D);
		crowd_mmi->set_name("_HybridCrowdVAT");
		add_child(crowd_mmi);
	}
	crowd_mmi->set_multimesh(mm);
	if (vat_material.is_valid()) {
		crowd_mmi->set_material_override(vat_material);
	}

	out["ok"] = true;
	out["instance_count"] = crowd_count;
	out["vat_width"] = vat_vertex_count;
	out["vat_height"] = vat_frame_count;
	out["draw_calls_expected"] = 1;
	return out;
}

int HybridCrowdSkinning::step_crowd(float p_delta) {
	sim_time += MAX(0.0f, p_delta);
	if (vat_material.is_valid()) {
		vat_material->set_shader_parameter(SNAME("global_time"), sim_time);
	}
	return crowd_count;
}

Dictionary HybridCrowdSkinning::get_stats() const {
	Dictionary d;
	d["crowd_count"] = crowd_count;
	d["vat_frame_count"] = vat_frame_count;
	d["vat_vertex_count"] = vat_vertex_count;
	d["sim_time"] = sim_time;
	d["draw_calls"] = crowd_count > 0 ? 1 : 0;
	return d;
}

void HybridCrowdSkinning::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (crowd_count > 0) {
				step_crowd(float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridCrowdSkinning::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bake_vat_from_mesh", "base_mesh", "frame_count", "amplitude"), &HybridCrowdSkinning::bake_vat_from_mesh, DEFVAL(16), DEFVAL(0.14f));
	ClassDB::bind_method(D_METHOD("setup_crowd", "instance_count", "base_mesh", "area_radius"), &HybridCrowdSkinning::setup_crowd, DEFVAL(25.0f));
	ClassDB::bind_method(D_METHOD("step_crowd", "delta"), &HybridCrowdSkinning::step_crowd);
	ClassDB::bind_method(D_METHOD("get_vat_texture"), &HybridCrowdSkinning::get_vat_texture);
	ClassDB::bind_method(D_METHOD("get_vat_material"), &HybridCrowdSkinning::get_vat_material);
	ClassDB::bind_method(D_METHOD("get_crowd_count"), &HybridCrowdSkinning::get_crowd_count);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridCrowdSkinning::get_stats);
}
#endif // _3D_DISABLED

// ======================== HybridDeviceRecovery (T010) ========================

HybridDeviceRecovery::HybridDeviceRecovery() {
	if (!singleton) {
		singleton = this;
	}
}

HybridDeviceRecovery::~HybridDeviceRecovery() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridDeviceRecovery::mark_render_pass(const String &p_pass_name, const String &p_shader_name) {
	last_render_pass = p_pass_name;
	if (!p_shader_name.is_empty()) {
		last_shader_name = p_shader_name;
	}
}

String HybridDeviceRecovery::report_device_lost(const String &p_reason, const Dictionary &p_context) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_file) : recovery_file;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	Dictionary doc;
	doc["type"] = "vulkan_device_lost";
	doc["timestamp"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	doc["reason"] = p_reason;
	doc["last_render_pass"] = last_render_pass;
	doc["last_shader"] = last_shader_name;
	doc["gpu"] = RenderingServer::get_singleton() ? RenderingServer::get_singleton()->get_video_adapter_name() : String("Unknown");
	doc["context"] = p_context;

	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), String());
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	emit_signal(SNAME("device_lost_recorded"), abs, p_reason);
	return abs;
}

bool HybridDeviceRecovery::has_pending_recovery() const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_file) : recovery_file;
	return FileAccess::exists(abs);
}

Dictionary HybridDeviceRecovery::read_recovery_record() const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_file) : recovery_file;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return Dictionary();
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	return parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
}

Dictionary HybridDeviceRecovery::apply_safe_recovery_profile() {
	Dictionary rec = read_recovery_record();
	// Apply safe RX 580 fallback profile: disable SDFGI + MSAA4x, set FSR2 Balanced, 2K shadows.
	if (ProjectSettings *ps = ProjectSettings::get_singleton()) {
		ps->set_setting("rendering/anti_aliasing/quality/msaa_3d", 0);
		ps->set_setting("rendering/anti_aliasing/quality/use_taa", false);
		if (ps->has_setting("hybrid_engine/graphics/ray_tracing_gi")) {
			ps->set_setting("hybrid_engine/graphics/ray_tracing_gi", 0);
		}
		if (ps->has_setting("hybrid_engine/graphics/shadow_quality")) {
			ps->set_setting("hybrid_engine/graphics/shadow_quality", 0);
		}
		if (ps->has_setting("hybrid_engine/graphics/upscaling_mode")) {
			ps->set_setting("hybrid_engine/graphics/upscaling_mode", 2);
		}
	}
	safe_mode_active = true;
	clear_recovery_marker();

	Dictionary out;
	out["recovered"] = true;
	out["safe_mode_active"] = true;
	out["previous_record"] = rec;
	emit_signal(SNAME("safe_recovery_applied"), out);
	return out;
}

void HybridDeviceRecovery::clear_recovery_marker() {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_file) : recovery_file;
	if (FileAccess::exists(abs)) {
		DirAccess::remove_absolute(abs);
	}
}

void HybridDeviceRecovery::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_recovery_file", "path"), &HybridDeviceRecovery::set_recovery_file);
	ClassDB::bind_method(D_METHOD("get_recovery_file"), &HybridDeviceRecovery::get_recovery_file);
	ClassDB::bind_method(D_METHOD("mark_render_pass", "pass_name", "shader_name"), &HybridDeviceRecovery::mark_render_pass, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("get_last_render_pass"), &HybridDeviceRecovery::get_last_render_pass);
	ClassDB::bind_method(D_METHOD("get_last_shader_name"), &HybridDeviceRecovery::get_last_shader_name);
	ClassDB::bind_method(D_METHOD("report_device_lost", "reason", "context"), &HybridDeviceRecovery::report_device_lost, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("has_pending_recovery"), &HybridDeviceRecovery::has_pending_recovery);
	ClassDB::bind_method(D_METHOD("read_recovery_record"), &HybridDeviceRecovery::read_recovery_record);
	ClassDB::bind_method(D_METHOD("apply_safe_recovery_profile"), &HybridDeviceRecovery::apply_safe_recovery_profile);
	ClassDB::bind_method(D_METHOD("clear_recovery_marker"), &HybridDeviceRecovery::clear_recovery_marker);
	ClassDB::bind_method(D_METHOD("is_safe_mode_active"), &HybridDeviceRecovery::is_safe_mode_active);

	ADD_SIGNAL(MethodInfo("device_lost_recorded", PropertyInfo(Variant::STRING, "path"), PropertyInfo(Variant::STRING, "reason")));
	ADD_SIGNAL(MethodInfo("safe_recovery_applied", PropertyInfo(Variant::DICTIONARY, "report")));
}
