/**************************************************************************/
/*  hybrid_upscaler_backend.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_upscaler_backend.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/main/viewport.h"

HybridUpscalerBackend::HybridUpscalerBackend() {
	quality_scales[StringName("native")] = 1.0f;
	quality_scales[StringName("quality")] = 0.67f;
	quality_scales[StringName("balanced")] = 0.59f;
	quality_scales[StringName("performance")] = 0.50f;
	quality_scales[StringName("ultra_performance")] = 0.33f;
}

void HybridUpscalerBackend::set_scale_bounds(float p_min, float p_max) {
	min_scale = CLAMP(p_min, 0.25f, 1.0f);
	max_scale = CLAMP(p_max, min_scale, 1.0f);
}

void HybridUpscalerBackend::set_quality_scale(const StringName &p_quality_preset, float p_scale) {
	quality_scales[p_quality_preset] = CLAMP(p_scale, min_scale, max_scale);
}

float HybridUpscalerBackend::get_quality_scale(const StringName &p_quality_preset) const {
	if (quality_scales.has(p_quality_preset)) {
		return float(quality_scales[p_quality_preset]);
	}
	return 1.0f;
}

Dictionary HybridUpscalerBackend::apply_to_viewport(Viewport *p_viewport, const StringName &p_quality_preset, float p_sharpness) const {
	float sc = CLAMP(get_quality_scale(p_quality_preset), min_scale, max_scale);
	if (p_viewport) {
		p_viewport->set_scaling_3d_mode(sc < 0.999f ? Viewport::SCALING_3D_MODE_FSR2 : Viewport::SCALING_3D_MODE_BILINEAR);
		p_viewport->set_scaling_3d_scale(sc);
		p_viewport->set_fsr_sharpness(CLAMP(p_sharpness, 0.0f, 2.0f));
	}
	Dictionary out;
	out["backend_id"] = String(backend_id);
	out["display_name"] = display_name;
	out["quality"] = String(p_quality_preset);
	out["scale"] = sc;
	out["frame_generation"] = supports_frame_generation;
	out["applied"] = (p_viewport != nullptr);
	return out;
}

Dictionary HybridUpscalerBackend::get_descriptor() const {
	Dictionary d;
	d["backend_id"] = String(backend_id);
	d["display_name"] = display_name;
	d["supports_frame_generation"] = supports_frame_generation;
	d["hardware_supported"] = hardware_supported;
	d["min_scale"] = min_scale;
	d["max_scale"] = max_scale;
	d["quality_scales"] = quality_scales.duplicate(true);
	return d;
}

Ref<HybridUpscalerBackend> HybridUpscalerBackend::create_native_fsr2_backend() {
	Ref<HybridUpscalerBackend> b;
	b.instantiate();
	b->set_backend_id(SNAME("fsr2"));
	b->set_display_name("AMD FSR 2.2 (Native)");
	b->set_supports_frame_generation(false);
	b->set_hardware_supported(true);
	return b;
}

void HybridUpscalerBackend::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_backend_id", "id"), &HybridUpscalerBackend::set_backend_id);
	ClassDB::bind_method(D_METHOD("get_backend_id"), &HybridUpscalerBackend::get_backend_id);
	ClassDB::bind_method(D_METHOD("set_display_name", "name"), &HybridUpscalerBackend::set_display_name);
	ClassDB::bind_method(D_METHOD("get_display_name"), &HybridUpscalerBackend::get_display_name);
	ClassDB::bind_method(D_METHOD("set_supports_frame_generation", "supported"), &HybridUpscalerBackend::set_supports_frame_generation);
	ClassDB::bind_method(D_METHOD("get_supports_frame_generation"), &HybridUpscalerBackend::get_supports_frame_generation);
	ClassDB::bind_method(D_METHOD("set_hardware_supported", "supported"), &HybridUpscalerBackend::set_hardware_supported);
	ClassDB::bind_method(D_METHOD("is_hardware_supported"), &HybridUpscalerBackend::is_hardware_supported);
	ClassDB::bind_method(D_METHOD("set_scale_bounds", "min_scale", "max_scale"), &HybridUpscalerBackend::set_scale_bounds);
	ClassDB::bind_method(D_METHOD("get_min_scale"), &HybridUpscalerBackend::get_min_scale);
	ClassDB::bind_method(D_METHOD("get_max_scale"), &HybridUpscalerBackend::get_max_scale);
	ClassDB::bind_method(D_METHOD("set_quality_scale", "preset", "scale"), &HybridUpscalerBackend::set_quality_scale);
	ClassDB::bind_method(D_METHOD("get_quality_scale", "preset"), &HybridUpscalerBackend::get_quality_scale);
	ClassDB::bind_method(D_METHOD("apply_to_viewport", "viewport", "quality_preset", "sharpness"), &HybridUpscalerBackend::apply_to_viewport, DEFVAL(0.25f));
	ClassDB::bind_method(D_METHOD("get_descriptor"), &HybridUpscalerBackend::get_descriptor);
	ClassDB::bind_static_method("HybridUpscalerBackend", D_METHOD("create_native_fsr2_backend"), &HybridUpscalerBackend::create_native_fsr2_backend);

	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "backend_id"), "set_backend_id", "get_backend_id");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "display_name"), "set_display_name", "get_display_name");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "supports_frame_generation"), "set_supports_frame_generation", "get_supports_frame_generation");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hardware_supported"), "set_hardware_supported", "is_hardware_supported");
}
