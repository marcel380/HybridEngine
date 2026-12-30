/**************************************************************************/
/*  hybrid_upscaler_backend.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class Viewport;

// T008: Extensible C++ Upscaling / Frame Generation backend interface (native FSR 2.2 built-in; XeSS/DLSS/FSR3 via GDExtension).
class HybridUpscalerBackend : public RefCounted {
	GDCLASS(HybridUpscalerBackend, RefCounted);

private:
	StringName backend_id = StringName("fsr2");
	String display_name = "AMD FSR 2.2 (Native)";
	bool supports_frame_generation = false;
	bool hardware_supported = true;
	float min_scale = 0.33f;
	float max_scale = 1.0f;
	Dictionary quality_scales;

protected:
	static void _bind_methods();

public:
	void set_backend_id(const StringName &p_id) { backend_id = p_id; }
	StringName get_backend_id() const { return backend_id; }

	void set_display_name(const String &p_name) { display_name = p_name; }
	String get_display_name() const { return display_name; }

	void set_supports_frame_generation(bool p_supported) { supports_frame_generation = p_supported; }
	bool get_supports_frame_generation() const { return supports_frame_generation; }

	void set_hardware_supported(bool p_supported) { hardware_supported = p_supported; }
	bool is_hardware_supported() const { return hardware_supported; }

	void set_scale_bounds(float p_min, float p_max);
	float get_min_scale() const { return min_scale; }
	float get_max_scale() const { return max_scale; }

	void set_quality_scale(const StringName &p_quality_preset, float p_scale);
	float get_quality_scale(const StringName &p_quality_preset) const;

	virtual Dictionary apply_to_viewport(Viewport *p_viewport, const StringName &p_quality_preset, float p_sharpness = 0.25f) const;
	Dictionary get_descriptor() const;

	static Ref<HybridUpscalerBackend> create_native_fsr2_backend();

	HybridUpscalerBackend();
};
