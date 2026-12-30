/**************************************************************************/
/*  hybrid_visual_regression.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class Viewport;

// T089: Deterministic Visual Regression Suite computing real SSIM, PSNR, and black/saturated pixel percentages.
class HybridVisualRegression : public RefCounted {
	GDCLASS(HybridVisualRegression, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary compare_images(
			const Ref<Image> &p_actual,
			const Ref<Image> &p_golden,
			float p_min_ssim = 0.95f,
			float p_min_psnr_db = 30.0f,
			float p_max_black_pct = 95.0f,
			float p_max_saturated_pct = 95.0f);

	static Dictionary compare_files(
			const String &p_actual_path,
			const String &p_golden_path,
			float p_min_ssim = 0.95f,
			float p_min_psnr_db = 30.0f,
			float p_max_black_pct = 95.0f,
			float p_max_saturated_pct = 95.0f);

	static Dictionary capture_viewport_and_compare(
			Viewport *p_viewport,
			const String &p_golden_path,
			const String &p_save_actual_path = String(),
			float p_min_ssim = 0.95f,
			float p_min_psnr_db = 30.0f);

	HybridVisualRegression() = default;
};
