/**************************************************************************/
/*  hybrid_visual_regression.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_visual_regression.h"

#include "hybrid_profile_macros.h"

#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/main/viewport.h"
#include "scene/resources/texture.h"

#include <cmath>

Dictionary HybridVisualRegression::compare_images(
		const Ref<Image> &p_actual,
		const Ref<Image> &p_golden,
		float p_min_ssim,
		float p_min_psnr_db,
		float p_max_black_pct,
		float p_max_saturated_pct) {
	HYBRID_ZONE_SCOPED("HybridVisualRegression::compare_images");
	Dictionary out;
	out["passed"] = false;

	if (p_actual.is_null() || p_golden.is_null() || p_actual->is_empty() || p_golden->is_empty()) {
		out["error"] = "One or both images are null/empty.";
		return out;
	}

	Ref<Image> img_a = p_actual->duplicate();
	Ref<Image> img_b = p_golden->duplicate();
	if (img_a->is_compressed()) {
		img_a->decompress();
	}
	if (img_b->is_compressed()) {
		img_b->decompress();
	}
	if (img_a->get_size() != img_b->get_size()) {
		out["error"] = vformat("Dimension mismatch: actual %dx%d vs golden %dx%d",
				img_a->get_width(), img_a->get_height(), img_b->get_width(), img_b->get_height());
		return out;
	}
	if (img_a->get_format() != Image::FORMAT_RGBA8) {
		img_a->convert(Image::FORMAT_RGBA8);
	}
	if (img_b->get_format() != Image::FORMAT_RGBA8) {
		img_b->convert(Image::FORMAT_RGBA8);
	}

	const int w = img_a->get_width();
	const int h = img_a->get_height();
	const int64_t pixel_count = int64_t(w) * int64_t(h);
	const uint8_t *pa = img_a->get_data().ptr();
	const uint8_t *pb = img_b->get_data().ptr();

	// Compute RGB MSE, MAE, black/saturated pixel counts, and luminance array [0..255].
	Vector<double> lum_a;
	Vector<double> lum_b;
	lum_a.resize(int(pixel_count));
	lum_b.resize(int(pixel_count));
	double *la = lum_a.ptrw();
	double *lb = lum_b.ptrw();

	double sq_err_sum = 0.0;
	double abs_err_sum = 0.0;
	int64_t black_pixels = 0;
	int64_t saturated_pixels = 0;

	for (int64_t i = 0; i < pixel_count; i++) {
		int64_t idx = i * 4;
		double ar = double(pa[idx + 0]);
		double ag = double(pa[idx + 1]);
		double ab = double(pa[idx + 2]);

		double br = double(pb[idx + 0]);
		double bg = double(pb[idx + 1]);
		double bb = double(pb[idx + 2]);

		double dr = ar - br;
		double dg = ag - bg;
		double db = ab - bb;
		sq_err_sum += (dr * dr + dg * dg + db * db);
		abs_err_sum += (std::abs(dr) + std::abs(dg) + std::abs(db));

		double ya = 0.299 * ar + 0.587 * ag + 0.114 * ab;
		double yb = 0.299 * br + 0.587 * bg + 0.114 * bb;
		la[i] = ya;
		lb[i] = yb;

		if (ya < 2.55) {
			black_pixels++;
		}
		if (ar >= 253.0 && ag >= 253.0 && ab >= 253.0) {
			saturated_pixels++;
		}
	}

	double mse = sq_err_sum / double(pixel_count * 3);
	double rmse = std::sqrt(mse);
	double mae = abs_err_sum / double(pixel_count * 3);
	double psnr_db = (mse <= 1e-12) ? 100.0 : (10.0 * std::log10((255.0 * 255.0) / mse));

	// Windowed SSIM over 8x8 blocks (Wang et al. constants C1=(0.01*255)^2, C2=(0.03*255)^2).
	constexpr double C1 = 6.5025;
	constexpr double C2 = 58.5225;
	constexpr int WIN = 8;

	double ssim_sum = 0.0;
	int64_t win_count = 0;

	for (int y = 0; y < h; y += WIN) {
		int y_end = MIN(y + WIN, h);
		for (int x = 0; x < w; x += WIN) {
			int x_end = MIN(x + WIN, w);
			int n = (y_end - y) * (x_end - x);
			if (n <= 0) {
				continue;
			}
			double mean_a = 0.0;
			double mean_b = 0.0;
			for (int yy = y; yy < y_end; yy++) {
				int row = yy * w;
				for (int xx = x; xx < x_end; xx++) {
					mean_a += la[row + xx];
					mean_b += lb[row + xx];
				}
			}
			mean_a /= double(n);
			mean_b /= double(n);

			double var_a = 0.0;
			double var_b = 0.0;
			double cov_ab = 0.0;
			for (int yy = y; yy < y_end; yy++) {
				int row = yy * w;
				for (int xx = x; xx < x_end; xx++) {
					double da = la[row + xx] - mean_a;
					double db = lb[row + xx] - mean_b;
					var_a += da * da;
					var_b += db * db;
					cov_ab += da * db;
				}
			}
			double denom_n = double(MAX(1, n - 1));
			var_a /= denom_n;
			var_b /= denom_n;
			cov_ab /= denom_n;

			double num = (2.0 * mean_a * mean_b + C1) * (2.0 * cov_ab + C2);
			double den = (mean_a * mean_a + mean_b * mean_b + C1) * (var_a + var_b + C2);
			ssim_sum += (den > 0.0) ? (num / den) : 1.0;
			win_count++;
		}
	}

	double ssim = win_count > 0 ? CLAMP(ssim_sum / double(win_count), -1.0, 1.0) : 0.0;
	double black_pct = (double(black_pixels) / double(pixel_count)) * 100.0;
	double saturated_pct = (double(saturated_pixels) / double(pixel_count)) * 100.0;

	bool passed = (ssim >= double(p_min_ssim)) &&
			(psnr_db >= double(p_min_psnr_db)) &&
			(black_pct <= double(p_max_black_pct)) &&
			(saturated_pct <= double(p_max_saturated_pct));

	out["passed"] = passed;
	out["status"] = passed ? "PASS" : "FAIL";
	out["ssim"] = ssim;
	out["psnr_db"] = psnr_db;
	out["mse"] = mse;
	out["rmse"] = rmse;
	out["mae"] = mae;
	out["black_pixel_pct"] = black_pct;
	out["saturated_pixel_pct"] = saturated_pct;
	out["width"] = w;
	out["height"] = h;
	return out;
}

Dictionary HybridVisualRegression::compare_files(
		const String &p_actual_path,
		const String &p_golden_path,
		float p_min_ssim,
		float p_min_psnr_db,
		float p_max_black_pct,
		float p_max_saturated_pct) {
	String abs_a = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_actual_path) : p_actual_path;
	String abs_b = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_golden_path) : p_golden_path;

	Ref<Image> img_a = Image::load_from_file(abs_a);
	Ref<Image> img_b = Image::load_from_file(abs_b);
	return compare_images(img_a, img_b, p_min_ssim, p_min_psnr_db, p_max_black_pct, p_max_saturated_pct);
}

Dictionary HybridVisualRegression::capture_viewport_and_compare(
		Viewport *p_viewport,
		const String &p_golden_path,
		const String &p_save_actual_path,
		float p_min_ssim,
		float p_min_psnr_db) {
	Dictionary out;
	out["passed"] = false;
	ERR_FAIL_NULL_V(p_viewport, out);

	Ref<ViewportTexture> vtex = p_viewport->get_texture();
	if (vtex.is_null()) {
		out["error"] = "Viewport texture unavailable.";
		return out;
	}
	Ref<Image> actual = vtex->get_image();
	if (actual.is_null() || actual->is_empty()) {
		out["error"] = "Viewport image capture returned empty image.";
		return out;
	}
	if (!p_save_actual_path.is_empty()) {
		String abs_save = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_save_actual_path) : p_save_actual_path;
		actual->save_png(abs_save);
	}
	String abs_golden = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_golden_path) : p_golden_path;
	Ref<Image> golden = Image::load_from_file(abs_golden);
	return compare_images(actual, golden, p_min_ssim, p_min_psnr_db);
}

void HybridVisualRegression::_bind_methods() {
	ClassDB::bind_static_method("HybridVisualRegression", D_METHOD("compare_images", "actual", "golden", "min_ssim", "min_psnr_db", "max_black_pct", "max_saturated_pct"), &HybridVisualRegression::compare_images, DEFVAL(0.95f), DEFVAL(30.0f), DEFVAL(95.0f), DEFVAL(95.0f));
	ClassDB::bind_static_method("HybridVisualRegression", D_METHOD("compare_files", "actual_path", "golden_path", "min_ssim", "min_psnr_db", "max_black_pct", "max_saturated_pct"), &HybridVisualRegression::compare_files, DEFVAL(0.95f), DEFVAL(30.0f), DEFVAL(95.0f), DEFVAL(95.0f));
	ClassDB::bind_static_method("HybridVisualRegression", D_METHOD("capture_viewport_and_compare", "viewport", "golden_path", "save_actual_path", "min_ssim", "min_psnr_db"), &HybridVisualRegression::capture_viewport_and_compare, DEFVAL(String()), DEFVAL(0.95f), DEFVAL(30.0f));
}
