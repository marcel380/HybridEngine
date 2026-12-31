/**************************************************************************/
/*  hybrid_sky_weather_3d.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_sky_weather_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "hybrid_weather_fx.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/gpu_particles_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/particle_process_material.h"
#include "servers/rendering/rendering_server.h"

namespace hybrid_sky_detail {

static const char *HYBRID_SKY_VOLUMETRIC_SHADER = R"GLSL(
shader_type sky;
render_mode use_half_res_pass;

uniform vec3 u_sun_dir = vec3(0.3, 0.75, -0.58);
uniform vec3 u_sun_color : source_color = vec3(1.0, 0.94, 0.84);
uniform float u_sun_energy = 1.6;
uniform vec3 u_moon_dir = vec3(-0.3, -0.75, 0.58);
uniform float u_moon_phase = 0.65;
uniform float u_star_intensity = 0.0;

uniform float u_volumetric_clouds_enabled = 1.0;
uniform float u_cloud_coverage = 0.42;
uniform float u_cloud_density = 0.72;
uniform float u_cloud_alt_min = 1200.0;
uniform float u_cloud_alt_max = 2600.0;
uniform vec2 u_cloud_wind_offset = vec2(0.0);
uniform float u_temporal_jitter = 0.0;
uniform float u_haze = 0.25;

// T021 + T022: Hillaire 2020 Physical Atmosphere LUTs & High-Altitude Cirrus Layer.
uniform float u_hillaire_enabled = 1.0;
uniform sampler2D u_transmittance_lut : filter_linear, repeat_disable;
uniform sampler2D u_multiscatter_lut : filter_linear, repeat_disable;
uniform float u_cirrus_coverage = 0.28;
uniform float u_cirrus_altitude = 8500.0;

float hash31(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float noise3d(vec3 p) {
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(
		mix(
			mix(hash31(i + vec3(0.0, 0.0, 0.0)), hash31(i + vec3(1.0, 0.0, 0.0)), f.x),
			mix(hash31(i + vec3(0.0, 1.0, 0.0)), hash31(i + vec3(1.0, 1.0, 0.0)), f.x),
			f.y
		),
		mix(
			mix(hash31(i + vec3(0.0, 0.0, 1.0)), hash31(i + vec3(1.0, 0.0, 1.0)), f.x),
			mix(hash31(i + vec3(0.0, 1.0, 1.0)), hash31(i + vec3(1.0, 1.0, 1.0)), f.x),
			f.y
		),
		f.z
	);
}

float cloud_fbm(vec3 p) {
	float v = 0.0;
	v += 0.54 * noise3d(p);
	v += 0.28 * noise3d(p * 2.07 + vec3(11.3, 5.1, 7.4));
	v += 0.18 * noise3d(p * 4.21 - vec3(4.2, 9.8, 3.6));
	return v;
}

float sample_cloud_density(vec3 pos, float h_norm) {
	// Cumulus vertical height gradient: flat base, billowy dome top.
	float h_grad = smoothstep(0.0, 0.22, h_norm) * smoothstep(1.0, 0.62, h_norm);
	if (h_grad <= 0.001) {
		return 0.0;
	}
	vec3 sp = vec3((pos.xz + u_cloud_wind_offset) * 0.00042, pos.y * 0.00085);
	float base_n = cloud_fbm(sp);
	float thresh = mix(0.76, 0.30, clamp(u_cloud_coverage, 0.0, 1.0));
	float d = clamp((base_n * h_grad - thresh) / max(1.0 - thresh, 0.05), 0.0, 1.0);
	return d * u_cloud_density;
}

float hg_phase(float cos_theta, float g) {
	float g2 = g * g;
	float denom = max(0.001, 1.0 + g2 - 2.0 * g * cos_theta);
	return (1.0 - g2) / (4.0 * 3.14159265 * pow(denom, 1.5));
}

void sky() {
	vec3 rd = normalize(EYEDIR);
	vec3 sun_d = normalize(u_sun_dir);
	vec3 moon_d = normalize(u_moon_dir);

	float sun_elev = sun_d.y;
	float day_t = smoothstep(-0.12, 0.22, sun_elev);
	float sunset_t = smoothstep(-0.16, 0.06, sun_elev) * (1.0 - smoothstep(0.06, 0.34, sun_elev));

	// Physically inspired Rayleigh + sunset + night gradient.
	vec3 zenith_day = vec3(0.11, 0.32, 0.72);
	vec3 horizon_day = vec3(0.62, 0.78, 0.94);
	vec3 zenith_sunset = vec3(0.14, 0.16, 0.36);
	vec3 horizon_sunset = vec3(0.95, 0.44, 0.18);
	vec3 zenith_night = vec3(0.010, 0.016, 0.038);
	vec3 horizon_night = vec3(0.025, 0.042, 0.075);

	vec3 zenith = mix(zenith_night, zenith_day, day_t);
	zenith = mix(zenith, zenith_sunset, sunset_t * 0.75);
	vec3 horizon = mix(horizon_night, horizon_day, day_t);
	horizon = mix(horizon, horizon_sunset, sunset_t * 0.85);

	float up_t = pow(clamp(rd.y, 0.0, 1.0), 0.55);
	vec3 sky_col = mix(horizon, zenith, up_t);

	// T021: Physically Based Hillaire 2020 Atmosphere LUT modulation (Rayleigh + Mie + Ozone + Multi-Scattering).
	if (u_hillaire_enabled > 0.5 && rd.y >= -0.05) {
		float view_mu = clamp((rd.y + 0.25) / 1.25, 0.0, 1.0);
		float sun_mu = clamp((sun_elev + 0.25) / 1.25, 0.0, 1.0);
		vec3 trans_view = texture(u_transmittance_lut, vec2(view_mu, 0.04)).rgb;
		vec3 trans_sun = texture(u_transmittance_lut, vec2(sun_mu, 0.04)).rgb;
		vec3 ms_col = texture(u_multiscatter_lut, vec2(sun_mu, 0.08)).rgb;

		float cos_s = dot(rd, sun_d);
		float rayleigh_phase = 0.0596831 * (1.0 + cos_s * cos_s);
		float mie_phase = hg_phase(cos_s, 0.78);
		vec3 beta_r = vec3(0.005802, 0.013558, 0.033100) * 95.0;
		vec3 beta_m = vec3(0.003996) * 58.0;

		float opt_path = 1.0 / (max(rd.y, 0.025) + 0.12);
		vec3 scatter_in = (beta_r * rayleigh_phase + beta_m * mie_phase * 0.35) * trans_sun * (1.0 - exp(-opt_path * 0.22));
		vec3 hillaire_sky = (scatter_in * 3.4 + ms_col * 0.95) * (0.25 + 0.75 * trans_view) * max(0.05, day_t * 1.15);
		// Blend seamlessly with night sky when sun is below horizon.
		sky_col = mix(sky_col, max(hillaire_sky, sky_col * 0.28), smoothstep(-0.08, 0.18, sun_elev));
	}

	// Ground hemisphere reflection fallback.
	if (rd.y < 0.0) {
		vec3 ground_col = mix(vec3(0.03, 0.035, 0.04), vec3(0.16, 0.17, 0.15), day_t);
		sky_col = mix(horizon * 0.85, ground_col, smoothstep(0.0, -0.25, rd.y));
	}

	// Atmospheric haze modulation from weather/fog.
	vec3 haze_col = mix(vec3(0.04, 0.05, 0.07), vec3(0.68, 0.73, 0.79), day_t);
	sky_col = mix(sky_col, haze_col, clamp(u_haze * (1.0 - up_t * 0.65), 0.0, 0.88));

	// Sun disc + Mie scattering glow.
	float sun_dot = max(dot(rd, sun_d), 0.0);
	float mie = pow(sun_dot, 12.0) * 0.32 + pow(sun_dot, 96.0) * 0.65;
	float sun_disc = smoothstep(0.99935, 0.99982, sun_dot);
	float sun_vis = smoothstep(-0.04, 0.08, sun_elev) * max(0.15, 1.0 - u_haze * 0.85);
	sky_col += u_sun_color * (mie * 0.8 + sun_disc * 6.0) * u_sun_energy * sun_vis;

	// Moon disc with phase shadowing + stars at night.
	if (u_star_intensity > 0.01 && rd.y > 0.0) {
		float moon_dot = dot(rd, moon_d);
		if (moon_dot > 0.9985) {
			vec3 m_right = normalize(cross(vec3(0.0, 1.0, 0.0), moon_d + vec3(0.001, 0.0, 0.0)));
			float phase_x = dot(rd - moon_d, m_right) / 0.052;
			float phase_mask = smoothstep(-0.4, 0.4, phase_x + (u_moon_phase * 2.0 - 1.0));
			float disc = smoothstep(0.9986, 0.9991, moon_dot);
			sky_col += vec3(0.75, 0.82, 0.95) * disc * (0.18 + 0.82 * phase_mask) * u_star_intensity;
		}
		// Procedural crisp starfield.
		vec3 star_cell = floor(rd * 260.0);
		float s_rnd = hash31(star_cell);
		if (s_rnd > 0.9965) {
			float twinkle = 0.65 + 0.35 * sin(TIME * 2.5 + s_rnd * 120.0);
			sky_col += vec3(0.85, 0.90, 1.0) * ((s_rnd - 0.9965) / 0.0035) * twinkle * u_star_intensity * smoothstep(0.05, 0.35, rd.y);
		}
	}

	// T022: High-altitude wispy Cirrus layer above the Cumulus deck.
	if (u_volumetric_clouds_enabled > 0.5 && u_cirrus_coverage > 0.02 && rd.y > 0.04) {
		float t_cirrus = min(u_cirrus_altitude / max(rd.y, 0.05), 48000.0);
		vec2 cpos = (POSITION.xz + rd.xz * t_cirrus + u_cloud_wind_offset * 1.45) * 0.00018;
		float c1 = cloud_fbm(vec3(cpos.x, 1.3, cpos.y));
		float c2 = cloud_fbm(vec3(cpos.x * 2.4 + 3.1, 2.7, cpos.y * 1.8 - 1.9));
		float cirrus_mask = smoothstep(1.0 - u_cirrus_coverage * 0.75, 0.92, c1 * 0.65 + c2 * 0.35);
		cirrus_mask *= smoothstep(0.04, 0.22, rd.y) * 0.42;
		vec3 cirrus_col = mix(vec3(0.08, 0.10, 0.16), u_sun_color * (0.85 + 0.35 * sunset_t) + vec3(0.22, 0.26, 0.34), day_t);
		sky_col = mix(sky_col, cirrus_col, clamp(cirrus_mask, 0.0, 0.65));
	}

	// 3D Raymarched Volumetric Clouds (bounded step count for 1080p60 on RX 580).
	if (u_volumetric_clouds_enabled > 0.5 && u_cloud_coverage > 0.02 && rd.y > 0.018) {
		float inv_y = 1.0 / max(rd.y, 0.04);
		float t_min = min(u_cloud_alt_min * inv_y, 26000.0);
		float t_max = min(u_cloud_alt_max * inv_y, 34000.0);

		if (t_max > t_min + 10.0) {
			int steps = AT_CUBEMAP_PASS ? 8 : 22;
			float dt = (t_max - t_min) / float(steps);
			// Lightweight temporal + spatial jitter to smooth raymarching strata.
			float jitter = fract(hash31(floor(rd * 4096.0)) + u_temporal_jitter);
			float t = t_min + dt * jitter;

			float transmittance = 1.0;
			vec3 scattered = vec3(0.0);
			vec3 light_dir = (day_t > 0.15) ? sun_d : moon_d;
			vec3 light_col = (day_t > 0.15)
					? (u_sun_color * (1.25 + 0.45 * day_t) * max(0.35, 1.0 - u_haze * 0.55))
					: vec3(0.14, 0.18, 0.28);
			vec3 amb_cloud = mix(vec3(0.03, 0.04, 0.07), mix(horizon, zenith, 0.45) * 0.85, day_t);

			float cos_th = dot(rd, light_dir);
			float phase = mix(hg_phase(cos_th, -0.25), hg_phase(cos_th, 0.62), 0.72) * 3.6 + 0.35;

			for (int i = 0; i < 22; i++) {
				if (i >= steps || transmittance < 0.03) {
					break;
				}
				vec3 pos = vec3(POSITION.x, 0.0, POSITION.z) + rd * t;
				float h_norm = clamp((pos.y - u_cloud_alt_min) / max(1.0, u_cloud_alt_max - u_cloud_alt_min), 0.0, 1.0);
				float dens = sample_cloud_density(pos, h_norm);
				if (dens > 0.004) {
					// 2-step sun-march for realistic self-shadowing & silver lining.
					float light_od = 0.0;
					for (int j = 1; j <= 2; j++) {
						vec3 lpos = pos + light_dir * (float(j) * 240.0);
						float lh = clamp((lpos.y - u_cloud_alt_min) / max(1.0, u_cloud_alt_max - u_cloud_alt_min), 0.0, 1.0);
						light_od += sample_cloud_density(lpos, lh) * 0.9;
					}
					float beer = exp(-light_od * 1.85);
					float powder = 1.0 - exp(-dens * 3.2);
					float lit = beer * (0.45 + 0.55 * powder);

					vec3 c_col = amb_cloud * (0.55 + 0.45 * h_norm) + light_col * lit * phase;
					float step_ext = dens * dt * 0.00145;
					float step_trans = exp(-step_ext);
					scattered += transmittance * c_col * (1.0 - step_trans);
					transmittance *= step_trans;
				}
				t += dt;
			}

			// Smooth horizon aerial blend so distant clouds dissolve naturally.
			float horizon_fade = smoothstep(0.018, 0.14, rd.y);
			vec3 cloud_final = mix(sky_col, scattered + sky_col * transmittance, horizon_fade);
			sky_col = cloud_final;
		}
	}

	COLOR = max(sky_col, vec3(0.0));
}
)GLSL";

static float hash21_sky(float x, float z) {
	float n = Math::sin(x * 127.1f + z * 311.7f) * 43758.5453f;
	return n - Math::floor(n);
}

static float noise2d_sky(float x, float z) {
	float ix = Math::floor(x);
	float iz = Math::floor(z);
	float fx = x - ix;
	float fz = z - iz;
	float ux = fx * fx * (3.0f - 2.0f * fx);
	float uz = fz * fz * (3.0f - 2.0f * fz);
	return Math::lerp(
			Math::lerp(hash21_sky(ix, iz), hash21_sky(ix + 1.0f, iz), ux),
			Math::lerp(hash21_sky(ix, iz + 1.0f), hash21_sky(ix + 1.0f, iz + 1.0f), ux),
			uz);
}

} // namespace hybrid_sky_detail

HybridSkyWeather3D::HybridSkyWeather3D() {
	from_profile = _get_profile_for_weather(WEATHER_CLEAR);
	to_profile = from_profile;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/world/volumetric_clouds_enabled")) {
		bool ps_clouds = bool(ProjectSettings::get_singleton()->get_setting("hybrid_engine/world/volumetric_clouds_enabled", false));
		if (ps_clouds) {
			volumetric_clouds_enabled = true;
		}
	}
}

HybridSkyWeather3D::~HybridSkyWeather3D() {
}

HybridSkyWeather3D::WeatherProfile HybridSkyWeather3D::_get_profile_for_weather(WeatherState p_state) {
	WeatherProfile p;
	switch (p_state) {
		case WEATHER_CLEAR:
			p.cloud_coverage = 0.28f;
			p.cloud_density = 0.62f;
			p.rain = 0.0f;
			p.snow = 0.0f;
			p.fog_density = 0.0008f;
			p.height_fog = 0.015f;
			p.wind = 0.55f;
			p.sun_atten = 1.0f;
			break;
		case WEATHER_CLOUDY:
			p.cloud_coverage = 0.68f;
			p.cloud_density = 0.85f;
			p.rain = 0.0f;
			p.snow = 0.0f;
			p.fog_density = 0.0020f;
			p.height_fog = 0.035f;
			p.wind = 0.95f;
			p.sun_atten = 0.62f;
			break;
		case WEATHER_RAIN:
			p.cloud_coverage = 0.84f;
			p.cloud_density = 0.95f;
			p.rain = 0.78f;
			p.snow = 0.0f;
			p.fog_density = 0.0042f;
			p.height_fog = 0.06f;
			p.wind = 1.55f;
			p.sun_atten = 0.36f;
			break;
		case WEATHER_STORM:
			p.cloud_coverage = 0.96f;
			p.cloud_density = 1.15f;
			p.rain = 1.0f;
			p.snow = 0.0f;
			p.fog_density = 0.0065f;
			p.height_fog = 0.09f;
			p.wind = 2.65f;
			p.sun_atten = 0.22f;
			break;
		case WEATHER_SNOW:
			p.cloud_coverage = 0.78f;
			p.cloud_density = 0.88f;
			p.rain = 0.0f;
			p.snow = 0.85f;
			p.fog_density = 0.0048f;
			p.height_fog = 0.07f;
			p.wind = 1.15f;
			p.sun_atten = 0.45f;
			break;
		case WEATHER_DENSE_FOG:
			p.cloud_coverage = 0.62f;
			p.cloud_density = 0.75f;
			p.rain = 0.0f;
			p.snow = 0.0f;
			p.fog_density = 0.016f;
			p.height_fog = 0.24f;
			p.wind = 0.35f;
			p.sun_atten = 0.38f;
			break;
	}
	return p;
}

void HybridSkyWeather3D::_ensure_global_shader_params() {
	if (global_params_registered) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		return;
	}
	static bool s_globals_added = false;
	if (!s_globals_added) {
		ProjectSettings *ps = ProjectSettings::get_singleton();
		auto ensure_param = [&](const StringName &p_name, RSE::GlobalShaderParameterType p_type, const Variant &p_val) {
			if (!ps || !ps->has_setting(String("shader_globals/") + String(p_name))) {
				rs->global_shader_parameter_add(p_name, p_type, p_val);
			}
		};
		ensure_param(SNAME("hybrid_wetness"), RSE::GLOBAL_VAR_TYPE_FLOAT, 0.0f);
		ensure_param(SNAME("hybrid_snow_amount"), RSE::GLOBAL_VAR_TYPE_FLOAT, 0.0f);
		ensure_param(SNAME("hybrid_wind_dir"), RSE::GLOBAL_VAR_TYPE_VEC2, wind_direction);
		ensure_param(SNAME("hybrid_wind_strength"), RSE::GLOBAL_VAR_TYPE_FLOAT, wind_strength);
		ensure_param(SNAME("hybrid_cloud_coverage"), RSE::GLOBAL_VAR_TYPE_FLOAT, cloud_coverage);
		ensure_param(SNAME("hybrid_cloud_shadow_offset"), RSE::GLOBAL_VAR_TYPE_VEC2, Vector2());
		ensure_param(SNAME("hybrid_cloud_shadow_scale"), RSE::GLOBAL_VAR_TYPE_FLOAT, cloud_shadow_scale);
		s_globals_added = true;
	}
	global_params_registered = true;
}

void HybridSkyWeather3D::_rebuild_hillaire_luts() {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;

	// Hillaire 2020 physical constants (planet radius 6360 km, atmosphere 100 km).
	constexpr float Rp = 6360.0f;
	constexpr float Ra = 6460.0f;
	const Vector3 beta_r = Vector3(5.802e-3f, 13.558e-3f, 33.1e-3f) * rayleigh_scale;
	const float beta_m_ext = 4.44e-3f * mie_scale;
	const float beta_m_sca = 3.996e-3f * mie_scale;
	const Vector3 beta_o = Vector3(0.650e-3f, 1.881e-3f, 0.085e-3f) * ozone_scale;

	auto sample_transmittance = [&](float p_alt_km, float p_mu) -> Vector3 {
		float r = Rp + CLAMP(p_alt_km, 0.0f, 99.5f);
		float disc = r * r * (p_mu * p_mu - 1.0f) + Ra * Ra;
		float dist = MAX(0.1f, -r * p_mu + Math::sqrt(MAX(0.0f, disc)));
		constexpr int STEPS = 16;
		float ds = dist / float(STEPS);
		Vector3 od;
		for (int s = 0; s < STEPS; s++) {
			float t = (float(s) + 0.5f) * ds;
			float sr = Math::sqrt(r * r + t * t + 2.0f * r * t * p_mu);
			float h = MAX(0.0f, sr - Rp);
			float hr = Math::exp(-h / 8.0f);
			float hm = Math::exp(-h / 1.2f);
			float ho = MAX(0.0f, 1.0f - Math::abs(h - 25.0f) / 15.0f);
			od += (beta_r * hr + Vector3(beta_m_ext, beta_m_ext, beta_m_ext) * hm + beta_o * ho) * ds;
		}
		return Vector3(Math::exp(-od.x), Math::exp(-od.y), Math::exp(-od.z));
	};

	// 1. Transmittance LUT (64 x 32 RGBAF).
	Ref<Image> trans_img = Image::create_empty(64, 32, false, Image::FORMAT_RGBAF);
	for (int y = 0; y < 32; y++) {
		float alt_km = (float(y) / 31.0f) * 95.0f;
		for (int x = 0; x < 64; x++) {
			float u = float(x) / 63.0f;
			float mu = -0.25f + u * 1.25f;
			Vector3 tr = sample_transmittance(alt_km, mu);
			trans_img->set_pixel(x, y, Color(tr.x, tr.y, tr.z, 1.0f));
		}
	}
	if (transmittance_lut.is_null()) {
		transmittance_lut = ImageTexture::create_from_image(trans_img);
	} else {
		transmittance_lut->set_image(trans_img);
	}

	// 2. Isotropic Multi-Scattering LUT (32 x 32 RGBAF, Hillaire eq. 5-10).
	Ref<Image> ms_img = Image::create_empty(32, 32, false, Image::FORMAT_RGBAF);
	for (int y = 0; y < 32; y++) {
		float alt_km = (float(y) / 31.0f) * 90.0f;
		float hr = Math::exp(-alt_km / 8.0f);
		float hm = Math::exp(-alt_km / 1.2f);
		Vector3 sca = beta_r * hr + Vector3(beta_m_sca, beta_m_sca, beta_m_sca) * hm;
		for (int x = 0; x < 32; x++) {
			float u = float(x) / 31.0f;
			float mu = -0.25f + u * 1.25f;
			Vector3 tr_sun = sample_transmittance(alt_km, mu);
			// Second-order isotropic transfer factor f_ms.
			Vector3 f_ms = Vector3(
					CLAMP(sca.x * 16.0f, 0.0f, 0.85f),
					CLAMP(sca.y * 16.0f, 0.0f, 0.85f),
					CLAMP(sca.z * 16.0f, 0.0f, 0.85f));
			Vector3 L2 = Vector3(
					tr_sun.x * sca.x * 38.0f / MAX(0.15f, 1.0f - f_ms.x),
					tr_sun.y * sca.y * 38.0f / MAX(0.15f, 1.0f - f_ms.y),
					tr_sun.z * sca.z * 38.0f / MAX(0.15f, 1.0f - f_ms.z));
			ms_img->set_pixel(x, y, Color(CLAMP(L2.x, 0.0f, 4.0f), CLAMP(L2.y, 0.0f, 4.0f), CLAMP(L2.z, 0.0f, 4.0f), 1.0f));
		}
	}
	if (multiscatter_lut.is_null()) {
		multiscatter_lut = ImageTexture::create_from_image(ms_img);
	} else {
		multiscatter_lut->set_image(ms_img);
	}

	luts_dirty = false;
	if (Time::get_singleton()) {
		last_lut_bake_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

void HybridSkyWeather3D::_update_cloud_shadow_texture() {
	constexpr int RES = 64;
	if (cloud_shadow_image.is_null()) {
		cloud_shadow_image = Image::create_empty(RES, RES, false, Image::FORMAT_RGBA8);
		cloud_shadow_texture = ImageTexture::create_from_image(cloud_shadow_image);
	}
	const Vector3 sun_d = get_sun_direction();
	const float sun_y = MAX(0.15f, float(sun_d.y));
	const Vector2 sun_proj = Vector2(float(sun_d.x), float(sun_d.z)) * (cloud_altitude_min / sun_y);

	for (int z = 0; z < RES; z++) {
		const float wz = (float(z) / float(RES) - 0.5f) * 2048.0f;
		for (int x = 0; x < RES; x++) {
			const float wx = (float(x) / float(RES) - 0.5f) * 2048.0f;
			float trans = 1.0f;
			if (volumetric_clouds_enabled && cloud_shadows_enabled && cloud_coverage > 0.05f) {
				Vector2 p = Vector2(wx, wz) + sun_proj + cloud_wind_offset;
				float n = hybrid_sky_detail::noise2d_sky(p.x * cloud_shadow_scale, p.y * cloud_shadow_scale);
				float occ = CLAMP((n - (1.0f - cloud_coverage)) * 2.2f, 0.0f, 0.70f);
				float cirrus_occ = cirrus_coverage * 0.12f * hybrid_sky_detail::noise2d_sky(p.x * 0.00018f, p.y * 0.00018f);
				trans = CLAMP(1.0f - occ - cirrus_occ, 0.25f, 1.0f);
			}
			cloud_shadow_image->set_pixel(x, z, Color(trans, trans, trans, 1.0f));
		}
	}
	cloud_shadow_texture->update(cloud_shadow_image);
}

void HybridSkyWeather3D::_ensure_internal_nodes() {
	if (sky_shader.is_null()) {
		sky_shader.instantiate();
		sky_shader->set_code(hybrid_sky_detail::HYBRID_SKY_VOLUMETRIC_SHADER);
	}
	if (sky_material.is_null()) {
		sky_material.instantiate();
		sky_material->set_shader(sky_shader);
	}
	if (sky_resource.is_null()) {
		sky_resource.instantiate();
		sky_resource->set_material(sky_material);
		sky_resource->set_process_mode(Sky::PROCESS_MODE_REALTIME);
	}
	if (env_resource.is_null()) {
		env_resource.instantiate();
		env_resource->set_background(Environment::BG_SKY);
		env_resource->set_sky(sky_resource);
		env_resource->set_ambient_source(Environment::AMBIENT_SOURCE_SKY);
		env_resource->set_ambient_light_sky_contribution(0.85f);
		env_resource->set_reflection_source(Environment::REFLECTION_SOURCE_SKY);
		env_resource->set_tonemapper(Environment::TONE_MAPPER_FILMIC);
		env_resource->set_fog_enabled(true);
		env_resource->set_fog_aerial_perspective(0.42f);
		env_resource->set_fog_height(8.0f);
		env_resource->set_fog_height_density(height_fog_density);
	}

	if (is_inside_tree()) {
		if (!world_env_node) {
			world_env_node = memnew(WorldEnvironment);
			world_env_node->set_name("_HybridSkyWorldEnv");
			world_env_node->set_environment(env_resource);
			add_child(world_env_node);
		}
		if (!sun_light) {
			sun_light = memnew(DirectionalLight3D);
			sun_light->set_name("_HybridSunLight");
			sun_light->set_shadow(true);
			add_child(sun_light);
		}
		if (!moon_light) {
			moon_light = memnew(DirectionalLight3D);
			moon_light->set_name("_HybridMoonLight");
			moon_light->set_shadow(false);
			moon_light->set_color(Color(0.55f, 0.68f, 0.92f));
			add_child(moon_light);
		}
		if (!precip_particles) {
			precip_particles = memnew(GPUParticles3D);
			precip_particles->set_name("_HybridPrecipitation");
			precip_particles->set_amount(1200);
			precip_particles->set_lifetime(1.4);
			precip_particles->set_emitting(false);
			precip_particles->set_visibility_aabb(AABB(Vector3(-40, -30, -40), Vector3(80, 60, 80)));

			precip_process_mat.instantiate();
			precip_process_mat->set_emission_shape(ParticleProcessMaterial::EMISSION_SHAPE_BOX);
			precip_process_mat->set_emission_box_extents(Vector3(24.0f, 1.0f, 24.0f));
			precip_process_mat->set_direction(Vector3(0.0f, -1.0f, 0.0f));
			precip_process_mat->set_gravity(Vector3(0.0f, -18.0f, 0.0f));
			precip_process_mat->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 12.0f);
			precip_process_mat->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 18.0f);
			precip_particles->set_process_material(precip_process_mat);

			Ref<BoxMesh> drop_mesh;
			drop_mesh.instantiate();
			drop_mesh->set_size(Vector3(0.025f, 0.45f, 0.025f));
			precip_draw_mat.instantiate();
			precip_draw_mat->set_albedo(Color(0.76f, 0.85f, 0.95f, 0.55f));
			precip_draw_mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
			precip_draw_mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
			drop_mesh->set_material(precip_draw_mat);
			precip_particles->set_draw_pass_mesh(0, drop_mesh);

			add_child(precip_particles);
		}
	}
	_ensure_global_shader_params();
	if (luts_dirty || transmittance_lut.is_null()) {
		_rebuild_hillaire_luts();
	}
	if (cloud_shadow_texture.is_null()) {
		_update_cloud_shadow_texture();
	}
}

void HybridSkyWeather3D::_apply_profile_immediate(const WeatherProfile &p_p) {
	cloud_coverage = p_p.cloud_coverage;
	cloud_density = p_p.cloud_density;
	rain_intensity = p_p.rain;
	snow_intensity = p_p.snow;
	fog_density = p_p.fog_density;
	height_fog_density = p_p.height_fog;
	wind_strength = p_p.wind;
	current_sun_atten = p_p.sun_atten;
}

Vector3 HybridSkyWeather3D::get_sun_direction() const {
	// 6:00 = sunrise east (+X), 12:00 = zenith, 18:00 = sunset west (-X).
	float day_angle = ((time_of_day - 6.0f) / 24.0f) * float(Math::TAU);
	float lat_rad = Math::deg_to_rad(CLAMP(latitude_deg, -80.0f, 80.0f));
	float elev = Math::sin(day_angle);
	float horiz = Math::cos(day_angle);
	Vector3 dir(horiz, elev * Math::cos(lat_rad * 0.45f), -Math::sin(lat_rad * 0.45f) * 0.55f - 0.15f);
	return dir.normalized();
}

Vector3 HybridSkyWeather3D::get_moon_direction() const {
	return -get_sun_direction();
}

float HybridSkyWeather3D::get_cloud_shadow_at(const Vector3 &p_world_pos) const {
	if (!volumetric_clouds_enabled || !cloud_shadows_enabled || cloud_coverage <= 0.05f) {
		return 1.0f;
	}
	Vector3 sun_d = get_sun_direction();
	float sun_y = MAX(0.15f, float(sun_d.y));
	Vector2 proj = Vector2(float(p_world_pos.x), float(p_world_pos.z)) +
			Vector2(float(sun_d.x), float(sun_d.z)) * (cloud_altitude_min / sun_y) + cloud_wind_offset;
	float n = hybrid_sky_detail::noise2d_sky(proj.x * 0.00042f, proj.y * 0.00042f);
	float occ = CLAMP((n - (1.0f - cloud_coverage)) * 2.2f, 0.0f, 0.65f);
	return 1.0f - occ;
}

void HybridSkyWeather3D::_sync_global_shader_params() {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs || !global_params_registered) {
		return;
	}
	rs->global_shader_parameter_set(SNAME("hybrid_wetness"), wetness);
	rs->global_shader_parameter_set(SNAME("hybrid_snow_amount"), snow_accumulation);
	rs->global_shader_parameter_set(SNAME("hybrid_wind_dir"), wind_direction);
	rs->global_shader_parameter_set(SNAME("hybrid_wind_strength"), wind_strength);
	rs->global_shader_parameter_set(SNAME("hybrid_cloud_coverage"), cloud_coverage);
	rs->global_shader_parameter_set(SNAME("hybrid_cloud_shadow_offset"), cloud_wind_offset);
	rs->global_shader_parameter_set(SNAME("hybrid_cloud_shadow_scale"), cloud_shadow_scale);
}

void HybridSkyWeather3D::_sync_precipitation() {
	if (!precip_particles || precip_process_mat.is_null()) {
		return;
	}
	float active_precip = MAX(rain_intensity, snow_intensity);
	bool should_emit = active_precip > 0.05f;
	precip_particles->set_emitting(should_emit);
	if (!should_emit) {
		return;
	}

	// Keep precipitation box centered above active camera.
	if (is_inside_tree() && get_viewport()) {
		if (Camera3D *cam = get_viewport()->get_camera_3d()) {
			Vector3 cp = cam->get_global_position();
			precip_particles->set_global_position(cp + Vector3(0.0f, 18.0f, 0.0f));
		}
	}

	bool is_snow = snow_intensity > rain_intensity;
	precip_particles->set_amount_ratio(CLAMP(active_precip, 0.1f, 1.0f));
	Vector3 wind3(wind_direction.x * wind_strength * 3.5f, is_snow ? -2.8f : -22.0f, wind_direction.y * wind_strength * 3.5f);
	precip_process_mat->set_gravity(wind3);
	if (precip_draw_mat.is_valid()) {
		precip_draw_mat->set_albedo(is_snow ? Color(0.94f, 0.96f, 1.0f, 0.85f) : Color(0.75f, 0.84f, 0.95f, 0.45f));
	}
}

void HybridSkyWeather3D::_update_atmosphere(double p_delta) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	weather_time += p_delta;
	frame_counter++;
	if (luts_dirty || transmittance_lut.is_null()) {
		_rebuild_hillaire_luts();
	}

	if (auto_advance_time && day_duration_seconds > 1.0f) {
		time_of_day = Math::fposmod(time_of_day + float(p_delta) * (24.0f / day_duration_seconds), 24.0f);
	}

	// Smooth weather transition interpolation.
	if (weather_transition_elapsed < weather_transition_duration) {
		weather_transition_elapsed = MIN(weather_transition_duration, weather_transition_elapsed + float(p_delta));
		float t = (weather_transition_duration > 0.001f) ? (weather_transition_elapsed / weather_transition_duration) : 1.0f;
		t = t * t * (3.0f - 2.0f * t);
		cloud_coverage = Math::lerp(from_profile.cloud_coverage, to_profile.cloud_coverage, t);
		cloud_density = Math::lerp(from_profile.cloud_density, to_profile.cloud_density, t);
		rain_intensity = Math::lerp(from_profile.rain, to_profile.rain, t);
		snow_intensity = Math::lerp(from_profile.snow, to_profile.snow, t);
		fog_density = Math::lerp(from_profile.fog_density, to_profile.fog_density, t);
		height_fog_density = Math::lerp(from_profile.height_fog, to_profile.height_fog, t);
		wind_strength = Math::lerp(from_profile.wind, to_profile.wind, t);
		current_sun_atten = Math::lerp(from_profile.sun_atten, to_profile.sun_atten, t);
		if (t >= 1.0f) {
			current_weather = target_weather;
		}
	}

	// Accumulate / dry global wetness & snow smoothly over time.
	if (rain_intensity > 0.05f) {
		wetness = MIN(1.0f, wetness + float(p_delta) * 0.08f * rain_intensity);
		snow_accumulation = MAX(0.0f, snow_accumulation - float(p_delta) * 0.05f);
	} else {
		wetness = MAX(0.0f, wetness - float(p_delta) * 0.025f);
	}
	if (snow_intensity > 0.05f) {
		snow_accumulation = MIN(1.0f, snow_accumulation + float(p_delta) * 0.06f * snow_intensity);
	} else if (rain_intensity <= 0.05f) {
		snow_accumulation = MAX(0.0f, snow_accumulation - float(p_delta) * 0.015f);
	}

	cloud_wind_offset += wind_direction * (wind_strength * 28.0f * float(p_delta));

	Vector3 sun_dir = get_sun_direction();
	Vector3 moon_dir = get_moon_direction();
	float sun_elev = float(sun_dir.y);
	float day_t = CLAMP((sun_elev + 0.08f) / 0.32f, 0.0f, 1.0f);
	float sunset_t = CLAMP(1.0f - Math::abs(sun_elev - 0.06f) / 0.22f, 0.0f, 1.0f);

	Color sun_col = Color(1.0f, 0.96f, 0.90f).lerp(Color(1.0f, 0.56f, 0.28f), sunset_t * 0.85f);
	float cloud_shadow_mod = 1.0f;
	if (is_inside_tree() && get_viewport() && get_viewport()->get_camera_3d()) {
		cloud_shadow_mod = get_cloud_shadow_at(get_viewport()->get_camera_3d()->get_global_position());
	}
	float sun_energy = MAX(0.0f, day_t * 1.45f * current_sun_atten * Math::lerp(1.0f, cloud_shadow_mod, 0.55f));
	float moon_energy = MAX(0.0f, (1.0f - day_t) * (0.12f + 0.24f * moon_phase) * current_sun_atten);
	float star_intensity = CLAMP((0.06f - sun_elev) * 4.5f, 0.0f, 1.0f) * (1.0f - cloud_coverage * 0.75f);

	if (sun_light) {
		sun_light->set_visible(sun_energy > 0.01f);
		sun_light->set_color(sun_col);
		sun_light->set_param(Light3D::PARAM_ENERGY, sun_energy);
		Vector3 target_pos = -sun_dir;
		Vector3 up = (Math::abs(target_pos.y) > 0.98f) ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		sun_light->look_at_from_position(Vector3(), target_pos, up);
	}
	if (moon_light) {
		moon_light->set_visible(moon_energy > 0.01f);
		moon_light->set_param(Light3D::PARAM_ENERGY, moon_energy);
		Vector3 target_pos = -moon_dir;
		Vector3 up = (Math::abs(target_pos.y) > 0.98f) ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		moon_light->look_at_from_position(Vector3(), target_pos, up);
	}

	if (sky_material.is_valid()) {
		sky_material->set_shader_parameter("u_sun_dir", sun_dir);
		sky_material->set_shader_parameter("u_sun_color", sun_col);
		sky_material->set_shader_parameter("u_sun_energy", MAX(0.1f, sun_energy));
		sky_material->set_shader_parameter("u_moon_dir", moon_dir);
		sky_material->set_shader_parameter("u_moon_phase", moon_phase);
		sky_material->set_shader_parameter("u_star_intensity", star_intensity);
		sky_material->set_shader_parameter("u_volumetric_clouds_enabled", volumetric_clouds_enabled ? 1.0f : 0.0f);
		sky_material->set_shader_parameter("u_cloud_coverage", cloud_coverage);
		sky_material->set_shader_parameter("u_cloud_density", cloud_density);
		sky_material->set_shader_parameter("u_cloud_alt_min", cloud_altitude_min);
		sky_material->set_shader_parameter("u_cloud_alt_max", cloud_altitude_max);
		sky_material->set_shader_parameter("u_cloud_wind_offset", cloud_wind_offset);
		// Golden-ratio temporal jitter for smooth volumetric raymarching.
		float jitter = cloud_temporal_reprojection ? Math::fposmod(float(frame_counter) * 0.61803398875f, 1.0f) : 0.0f;
		sky_material->set_shader_parameter("u_temporal_jitter", jitter);
		float haze = CLAMP(fog_density * 42.0f + rain_intensity * 0.35f + snow_intensity * 0.30f, 0.05f, 0.90f);
		sky_material->set_shader_parameter("u_haze", haze);
		sky_material->set_shader_parameter("u_hillaire_enabled", hillaire_atmosphere_enabled ? 1.0f : 0.0f);
		if (transmittance_lut.is_valid()) {
			sky_material->set_shader_parameter("u_transmittance_lut", transmittance_lut);
		}
		if (multiscatter_lut.is_valid()) {
			sky_material->set_shader_parameter("u_multiscatter_lut", multiscatter_lut);
		}
		sky_material->set_shader_parameter("u_cirrus_coverage", cirrus_coverage);
		sky_material->set_shader_parameter("u_cirrus_altitude", cirrus_altitude);
	}

	cloud_shadow_frame_div++;
	if (cloud_shadow_texture.is_null() || (cloud_shadow_frame_div % 4 == 0) || p_delta == 0.0) {
		_update_cloud_shadow_texture();
	}

	if (env_resource.is_valid()) {
		Color fog_col = Color(0.05f, 0.07f, 0.11f).lerp(Color(0.68f, 0.77f, 0.87f), day_t);
		fog_col = fog_col.lerp(Color(0.92f, 0.56f, 0.38f), sunset_t * 0.45f);
		env_resource->set_fog_light_color(fog_col);
		env_resource->set_fog_density(fog_density);
		env_resource->set_fog_height_density(height_fog_density);
	}

	_sync_global_shader_params();
	_sync_precipitation();

	// Propagate live wetness/snow/wind to sibling HybridTerrain3D & HybridFoliage3D nodes if present.
	if (auto_sync_scene_world && is_inside_tree() && get_parent()) {
		Node *p = get_parent();
		int c = p->get_child_count();
		for (int i = 0; i < c; i++) {
			Node *child = p->get_child(i);
			if (child == this) {
				continue;
			}
			if (child->is_class("HybridTerrain3D")) {
				child->call(SNAME("set_wetness"), wetness);
				child->call(SNAME("set_snow_amount"), snow_accumulation);
			} else if (child->is_class("HybridFoliage3D")) {
				child->call(SNAME("set_wind_direction"), wind_direction);
				child->call(SNAME("set_wind_strength"), wind_strength);
				child->call(SNAME("set_wetness"), wetness);
				child->call(SNAME("set_snow_amount"), snow_accumulation);
			}
		}
	}

	if (Time::get_singleton()) {
		last_atmosphere_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

void HybridSkyWeather3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_internal_nodes();
			_update_atmosphere(0.0);
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			_update_atmosphere(get_process_delta_time());
		} break;
	}
}

void HybridSkyWeather3D::set_time_of_day(float p_hours) {
	time_of_day = Math::fposmod(p_hours, 24.0f);
	if (is_inside_tree()) {
		_update_atmosphere(0.0);
	}
}

void HybridSkyWeather3D::set_day_duration_seconds(float p_seconds) { day_duration_seconds = MAX(10.0f, p_seconds); }
void HybridSkyWeather3D::set_auto_advance_time(bool p_auto) { auto_advance_time = p_auto; }
void HybridSkyWeather3D::set_latitude_deg(float p_deg) { latitude_deg = CLAMP(p_deg, -80.0f, 80.0f); }
void HybridSkyWeather3D::set_moon_phase(float p_phase) { moon_phase = CLAMP(p_phase, 0.0f, 1.0f); }

void HybridSkyWeather3D::set_weather(WeatherState p_state) {
	current_weather = p_state;
	target_weather = p_state;
	WeatherProfile prof = _get_profile_for_weather(p_state);
	from_profile = prof;
	to_profile = prof;
	weather_transition_elapsed = weather_transition_duration;
	_apply_profile_immediate(prof);
	if (p_state == WEATHER_RAIN || p_state == WEATHER_STORM) {
		wetness = MAX(wetness, 0.65f);
	} else if (p_state == WEATHER_SNOW) {
		snow_accumulation = MAX(snow_accumulation, 0.55f);
	}
	if (is_inside_tree()) {
		_update_atmosphere(0.0);
	}
}

void HybridSkyWeather3D::transition_to_weather(int p_state, float p_duration_seconds) {
	WeatherState st = WeatherState(CLAMP(p_state, int(WEATHER_CLEAR), int(WEATHER_DENSE_FOG)));
	target_weather = st;
	from_profile.cloud_coverage = cloud_coverage;
	from_profile.cloud_density = cloud_density;
	from_profile.rain = rain_intensity;
	from_profile.snow = snow_intensity;
	from_profile.fog_density = fog_density;
	from_profile.height_fog = height_fog_density;
	from_profile.wind = wind_strength;
	from_profile.sun_atten = current_sun_atten;
	to_profile = _get_profile_for_weather(st);
	weather_transition_duration = MAX(0.01f, p_duration_seconds);
	weather_transition_elapsed = 0.0f;
}

void HybridSkyWeather3D::set_volumetric_clouds_enabled(bool p_enabled) { volumetric_clouds_enabled = p_enabled; }
void HybridSkyWeather3D::set_cloud_temporal_reprojection(bool p_enabled) { cloud_temporal_reprojection = p_enabled; }
void HybridSkyWeather3D::set_cloud_shadows_enabled(bool p_enabled) { cloud_shadows_enabled = p_enabled; }
void HybridSkyWeather3D::set_cloud_coverage(float p_coverage) { cloud_coverage = CLAMP(p_coverage, 0.0f, 1.0f); }
void HybridSkyWeather3D::set_cloud_density(float p_density) { cloud_density = CLAMP(p_density, 0.0f, 2.0f); }
void HybridSkyWeather3D::set_wind_direction(const Vector2 &p_dir) { wind_direction = p_dir.length_squared() > 1e-6f ? p_dir.normalized() : Vector2(1, 0); }
void HybridSkyWeather3D::set_wind_strength(float p_strength) { wind_strength = CLAMP(p_strength, 0.0f, 5.0f); }
void HybridSkyWeather3D::set_wetness(float p_wetness) { wetness = CLAMP(p_wetness, 0.0f, 1.0f); }
void HybridSkyWeather3D::set_snow_accumulation(float p_snow) { snow_accumulation = CLAMP(p_snow, 0.0f, 1.0f); }
void HybridSkyWeather3D::set_auto_sync_scene_world(bool p_sync) { auto_sync_scene_world = p_sync; }

void HybridSkyWeather3D::set_hillaire_atmosphere_enabled(bool p_enabled) { hillaire_atmosphere_enabled = p_enabled; }
void HybridSkyWeather3D::set_rayleigh_scale(float p_scale) {
	rayleigh_scale = CLAMP(p_scale, 0.1f, 4.0f);
	luts_dirty = true;
}
void HybridSkyWeather3D::set_mie_scale(float p_scale) {
	mie_scale = CLAMP(p_scale, 0.1f, 4.0f);
	luts_dirty = true;
}
void HybridSkyWeather3D::set_ozone_scale(float p_scale) {
	ozone_scale = CLAMP(p_scale, 0.0f, 4.0f);
	luts_dirty = true;
}
void HybridSkyWeather3D::set_cirrus_coverage(float p_coverage) { cirrus_coverage = CLAMP(p_coverage, 0.0f, 1.0f); }
void HybridSkyWeather3D::set_cirrus_altitude(float p_altitude) { cirrus_altitude = CLAMP(p_altitude, 3500.0f, 14000.0f); }
void HybridSkyWeather3D::set_weather_occlusion_path(const NodePath &p_path) { weather_occlusion_path = p_path; }

void HybridSkyWeather3D::rebuild_atmosphere_luts() {
	_rebuild_hillaire_luts();
	_update_cloud_shadow_texture();
}

Color HybridSkyWeather3D::evaluate_aerial_perspective(float p_distance_m, float p_sun_elevation) const {
	float dist_km = MAX(0.0f, p_distance_m * 0.001f);
	float day_t = CLAMP((p_sun_elevation + 0.08f) / 0.30f, 0.0f, 1.0f);
	float sunset_t = CLAMP(1.0f - Math::abs(p_sun_elevation - 0.06f) / 0.22f, 0.0f, 1.0f);
	float ext_r = Math::exp(-dist_km * 0.045f * rayleigh_scale);
	float ext_g = Math::exp(-dist_km * 0.075f * rayleigh_scale);
	float ext_b = Math::exp(-dist_km * 0.135f * rayleigh_scale);
	Color inscatter = Color(0.56f, 0.74f, 0.96f).lerp(Color(0.95f, 0.54f, 0.28f), sunset_t * 0.7f) * (0.12f + 0.88f * day_t);
	float alpha = CLAMP(1.0f - (ext_r + ext_g + ext_b) / 3.0f, 0.0f, 0.95f);
	return Color(inscatter.r, inscatter.g, inscatter.b, alpha);
}

Dictionary HybridSkyWeather3D::get_atmosphere_stats() const {
	Dictionary d;
	d["hillaire_enabled"] = hillaire_atmosphere_enabled;
	d["transmittance_lut_ready"] = transmittance_lut.is_valid();
	d["multiscatter_lut_ready"] = multiscatter_lut.is_valid();
	d["cloud_shadow_texture_ready"] = cloud_shadow_texture.is_valid();
	d["last_atmosphere_update_ms"] = last_atmosphere_update_ms;
	d["last_lut_bake_ms"] = last_lut_bake_ms;
	d["cirrus_coverage"] = cirrus_coverage;
	d["cloud_coverage"] = cloud_coverage;
	return d;
}

void HybridSkyWeather3D::step_weather_now(double p_delta) {
	_ensure_internal_nodes();
	_update_atmosphere(p_delta);
}

void HybridSkyWeather3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_time_of_day", "hours"), &HybridSkyWeather3D::set_time_of_day);
	ClassDB::bind_method(D_METHOD("get_time_of_day"), &HybridSkyWeather3D::get_time_of_day);
	ClassDB::bind_method(D_METHOD("set_day_duration_seconds", "seconds"), &HybridSkyWeather3D::set_day_duration_seconds);
	ClassDB::bind_method(D_METHOD("get_day_duration_seconds"), &HybridSkyWeather3D::get_day_duration_seconds);
	ClassDB::bind_method(D_METHOD("set_auto_advance_time", "auto_advance"), &HybridSkyWeather3D::set_auto_advance_time);
	ClassDB::bind_method(D_METHOD("is_auto_advancing_time"), &HybridSkyWeather3D::is_auto_advancing_time);
	ClassDB::bind_method(D_METHOD("set_latitude_deg", "degrees"), &HybridSkyWeather3D::set_latitude_deg);
	ClassDB::bind_method(D_METHOD("get_latitude_deg"), &HybridSkyWeather3D::get_latitude_deg);
	ClassDB::bind_method(D_METHOD("set_moon_phase", "phase"), &HybridSkyWeather3D::set_moon_phase);
	ClassDB::bind_method(D_METHOD("get_moon_phase"), &HybridSkyWeather3D::get_moon_phase);
	ClassDB::bind_method(D_METHOD("set_weather", "weather"), &HybridSkyWeather3D::set_weather);
	ClassDB::bind_method(D_METHOD("get_weather"), &HybridSkyWeather3D::get_weather);
	ClassDB::bind_method(D_METHOD("transition_to_weather", "weather", "duration_seconds"), &HybridSkyWeather3D::transition_to_weather, DEFVAL(5.0f));
	ClassDB::bind_method(D_METHOD("set_volumetric_clouds_enabled", "enabled"), &HybridSkyWeather3D::set_volumetric_clouds_enabled);
	ClassDB::bind_method(D_METHOD("is_volumetric_clouds_enabled"), &HybridSkyWeather3D::is_volumetric_clouds_enabled);
	ClassDB::bind_method(D_METHOD("set_cloud_temporal_reprojection", "enabled"), &HybridSkyWeather3D::set_cloud_temporal_reprojection);
	ClassDB::bind_method(D_METHOD("is_cloud_temporal_reprojection"), &HybridSkyWeather3D::is_cloud_temporal_reprojection);
	ClassDB::bind_method(D_METHOD("set_cloud_shadows_enabled", "enabled"), &HybridSkyWeather3D::set_cloud_shadows_enabled);
	ClassDB::bind_method(D_METHOD("is_cloud_shadows_enabled"), &HybridSkyWeather3D::is_cloud_shadows_enabled);
	ClassDB::bind_method(D_METHOD("set_cloud_coverage", "coverage"), &HybridSkyWeather3D::set_cloud_coverage);
	ClassDB::bind_method(D_METHOD("get_cloud_coverage"), &HybridSkyWeather3D::get_cloud_coverage);
	ClassDB::bind_method(D_METHOD("set_cloud_density", "density"), &HybridSkyWeather3D::set_cloud_density);
	ClassDB::bind_method(D_METHOD("get_cloud_density"), &HybridSkyWeather3D::get_cloud_density);
	ClassDB::bind_method(D_METHOD("set_wind_direction", "direction"), &HybridSkyWeather3D::set_wind_direction);
	ClassDB::bind_method(D_METHOD("get_wind_direction"), &HybridSkyWeather3D::get_wind_direction);
	ClassDB::bind_method(D_METHOD("set_wind_strength", "strength"), &HybridSkyWeather3D::set_wind_strength);
	ClassDB::bind_method(D_METHOD("get_wind_strength"), &HybridSkyWeather3D::get_wind_strength);
	ClassDB::bind_method(D_METHOD("set_wetness", "wetness"), &HybridSkyWeather3D::set_wetness);
	ClassDB::bind_method(D_METHOD("get_wetness"), &HybridSkyWeather3D::get_wetness);
	ClassDB::bind_method(D_METHOD("set_snow_accumulation", "snow"), &HybridSkyWeather3D::set_snow_accumulation);
	ClassDB::bind_method(D_METHOD("get_snow_accumulation"), &HybridSkyWeather3D::get_snow_accumulation);
	ClassDB::bind_method(D_METHOD("set_auto_sync_scene_world", "sync"), &HybridSkyWeather3D::set_auto_sync_scene_world);
	ClassDB::bind_method(D_METHOD("is_auto_sync_scene_world"), &HybridSkyWeather3D::is_auto_sync_scene_world);
	ClassDB::bind_method(D_METHOD("set_hillaire_atmosphere_enabled", "enabled"), &HybridSkyWeather3D::set_hillaire_atmosphere_enabled);
	ClassDB::bind_method(D_METHOD("is_hillaire_atmosphere_enabled"), &HybridSkyWeather3D::is_hillaire_atmosphere_enabled);
	ClassDB::bind_method(D_METHOD("set_rayleigh_scale", "scale"), &HybridSkyWeather3D::set_rayleigh_scale);
	ClassDB::bind_method(D_METHOD("get_rayleigh_scale"), &HybridSkyWeather3D::get_rayleigh_scale);
	ClassDB::bind_method(D_METHOD("set_mie_scale", "scale"), &HybridSkyWeather3D::set_mie_scale);
	ClassDB::bind_method(D_METHOD("get_mie_scale"), &HybridSkyWeather3D::get_mie_scale);
	ClassDB::bind_method(D_METHOD("set_ozone_scale", "scale"), &HybridSkyWeather3D::set_ozone_scale);
	ClassDB::bind_method(D_METHOD("get_ozone_scale"), &HybridSkyWeather3D::get_ozone_scale);
	ClassDB::bind_method(D_METHOD("set_cirrus_coverage", "coverage"), &HybridSkyWeather3D::set_cirrus_coverage);
	ClassDB::bind_method(D_METHOD("get_cirrus_coverage"), &HybridSkyWeather3D::get_cirrus_coverage);
	ClassDB::bind_method(D_METHOD("set_cirrus_altitude", "altitude"), &HybridSkyWeather3D::set_cirrus_altitude);
	ClassDB::bind_method(D_METHOD("get_cirrus_altitude"), &HybridSkyWeather3D::get_cirrus_altitude);
	ClassDB::bind_method(D_METHOD("set_weather_occlusion_path", "path"), &HybridSkyWeather3D::set_weather_occlusion_path);
	ClassDB::bind_method(D_METHOD("get_weather_occlusion_path"), &HybridSkyWeather3D::get_weather_occlusion_path);
	ClassDB::bind_method(D_METHOD("get_transmittance_lut"), &HybridSkyWeather3D::get_transmittance_lut);
	ClassDB::bind_method(D_METHOD("get_multiscatter_lut"), &HybridSkyWeather3D::get_multiscatter_lut);
	ClassDB::bind_method(D_METHOD("get_cloud_shadow_texture"), &HybridSkyWeather3D::get_cloud_shadow_texture);
	ClassDB::bind_method(D_METHOD("evaluate_aerial_perspective", "distance_m", "sun_elevation"), &HybridSkyWeather3D::evaluate_aerial_perspective);
	ClassDB::bind_method(D_METHOD("get_atmosphere_stats"), &HybridSkyWeather3D::get_atmosphere_stats);
	ClassDB::bind_method(D_METHOD("rebuild_atmosphere_luts"), &HybridSkyWeather3D::rebuild_atmosphere_luts);

	ClassDB::bind_method(D_METHOD("get_sun_direction"), &HybridSkyWeather3D::get_sun_direction);
	ClassDB::bind_method(D_METHOD("get_moon_direction"), &HybridSkyWeather3D::get_moon_direction);
	ClassDB::bind_method(D_METHOD("get_cloud_shadow_at", "world_pos"), &HybridSkyWeather3D::get_cloud_shadow_at);
	ClassDB::bind_method(D_METHOD("get_environment"), &HybridSkyWeather3D::get_environment);
	ClassDB::bind_method(D_METHOD("get_sky_material"), &HybridSkyWeather3D::get_sky_material);
	ClassDB::bind_method(D_METHOD("step_weather_now", "delta"), &HybridSkyWeather3D::step_weather_now, DEFVAL(0.016));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "time_of_day", PROPERTY_HINT_RANGE, "0.0,24.0,0.05,suffix:h"), "set_time_of_day", "get_time_of_day");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "day_duration_seconds", PROPERTY_HINT_RANGE, "10.0,86400.0,10.0,suffix:s"), "set_day_duration_seconds", "get_day_duration_seconds");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_advance_time"), "set_auto_advance_time", "is_auto_advancing_time");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "latitude_deg", PROPERTY_HINT_RANGE, "-80.0,80.0,1.0,suffix:deg"), "set_latitude_deg", "get_latitude_deg");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_phase", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_moon_phase", "get_moon_phase");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "weather", PROPERTY_HINT_ENUM, "Clear,Cloudy,Rain,Storm,Snow,Dense Fog"), "set_weather", "get_weather");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "volumetric_clouds_enabled"), "set_volumetric_clouds_enabled", "is_volumetric_clouds_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cloud_temporal_reprojection"), "set_cloud_temporal_reprojection", "is_cloud_temporal_reprojection");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cloud_shadows_enabled"), "set_cloud_shadows_enabled", "is_cloud_shadows_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_coverage", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_cloud_coverage", "get_cloud_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_density", PROPERTY_HINT_RANGE, "0.0,2.0,0.01"), "set_cloud_density", "get_cloud_density");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "wind_direction"), "set_wind_direction", "get_wind_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_strength", PROPERTY_HINT_RANGE, "0.0,5.0,0.05"), "set_wind_strength", "get_wind_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wetness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_wetness", "get_wetness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_accumulation", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_snow_accumulation", "get_snow_accumulation");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_sync_scene_world"), "set_auto_sync_scene_world", "is_auto_sync_scene_world");
	ADD_GROUP("Physical Atmosphere (Hillaire 2020)", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hillaire_atmosphere_enabled"), "set_hillaire_atmosphere_enabled", "is_hillaire_atmosphere_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rayleigh_scale", PROPERTY_HINT_RANGE, "0.1,4.0,0.05"), "set_rayleigh_scale", "get_rayleigh_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mie_scale", PROPERTY_HINT_RANGE, "0.1,4.0,0.05"), "set_mie_scale", "get_mie_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ozone_scale", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_ozone_scale", "get_ozone_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cirrus_coverage", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_cirrus_coverage", "get_cirrus_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cirrus_altitude", PROPERTY_HINT_RANGE, "3500.0,14000.0,100.0,suffix:m"), "set_cirrus_altitude", "get_cirrus_altitude");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "weather_occlusion_path"), "set_weather_occlusion_path", "get_weather_occlusion_path");

	BIND_ENUM_CONSTANT(WEATHER_CLEAR);
	BIND_ENUM_CONSTANT(WEATHER_CLOUDY);
	BIND_ENUM_CONSTANT(WEATHER_RAIN);
	BIND_ENUM_CONSTANT(WEATHER_STORM);
	BIND_ENUM_CONSTANT(WEATHER_SNOW);
	BIND_ENUM_CONSTANT(WEATHER_DENSE_FOG);
}

#endif // _3D_DISABLED
