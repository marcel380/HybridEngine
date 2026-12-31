extends SceneTree

# HYBRIDENGINE 4.0.0 — STAGE 5 AUTOMATED VERIFICATION SUITE (T021-T030 + P081-P085)
# Runs both in --headless and live Vulkan Forward+ on AMD Radeon RX 580 2048SP.

var passed: int = 0
var failed: int = 0

func _check(cond: bool, label: String, detail: String = "") -> void:
	if cond:
		passed += 1
		print("[PASS] %s%s" % [label, (" — " + detail) if detail != "" else ""])
	else:
		failed += 1
		printerr("[FAIL] %s%s" % [label, (" — " + detail) if detail != "" else ""])

func _is_headless() -> bool:
	return DisplayServer.get_name().to_lower().contains("headless")

func _analyze_image_pixels(img: Image) -> Dictionary:
	var w: int = img.get_width()
	var h: int = img.get_height()
	var total: int = max(1, w * h)
	var black_px: int = 0
	var sat_white_px: int = 0
	var sum_lum: float = 0.0
	for y in range(0, h, 2):
		for x in range(0, w, 2):
			var c: Color = img.get_pixel(x, y)
			var lum: float = c.r * 0.299 + c.g * 0.587 + c.b * 0.114
			sum_lum += lum
			if c.r < 0.004 and c.g < 0.004 and c.b < 0.004:
				black_px += 1
			if c.r > 0.97 and c.g > 0.97 and c.b > 0.97:
				sat_white_px += 1
	var sampled: int = max(1, ((w + 1) / 2) * ((h + 1) / 2))
	return {
		"black_pct": float(black_px) * 100.0 / float(sampled),
		"white_pct": float(sat_white_px) * 100.0 / float(sampled),
		"avg_lum": sum_lum / float(sampled),
	}

func _wait_frames(n: int) -> void:
	for _i in range(n):
		await process_frame

func _initialize() -> void:
	call_deferred("_run_all")

func _run_all() -> void:
	print("=== HYBRIDENGINE 4.0.0 STAGE 5 TEST SUITE (Display: %s) ===" % DisplayServer.get_name())
	var out_dir: String = "user://stage5_test_tmp"
	DirAccess.make_dir_recursive_absolute(out_dir)

	var test_root := Node3D.new()
	test_root.name = "Stage5TestRoot"
	root.add_child(test_root)

	var cam := Camera3D.new()
	cam.position = Vector3(0.0, 4.5, 13.0)
	test_root.add_child(cam)
	cam.make_current()
	cam.look_at(Vector3(0.0, 1.0, 0.0), Vector3.UP)

	# -------------------------------------------------------------------------
	# 1. T021 + T022: Physical Hillaire 2020 Sky LUTs + Multilayer Clouds + Cloud Shadows
	# -------------------------------------------------------------------------
	var sky := HybridSkyWeather3D.new()
	sky.name = "TestHillaireSky"
	sky.hillaire_atmosphere_enabled = true
	sky.volumetric_clouds_enabled = true
	sky.cloud_shadows_enabled = true
	sky.cirrus_coverage = 0.35
	sky.time_of_day = 10.5
	test_root.add_child(sky)
	sky.step_weather_now(0.016)
	var sky_stats: Dictionary = sky.get_atmosphere_stats()
	var trans_lut: ImageTexture = sky.get_transmittance_lut()
	var ms_lut: ImageTexture = sky.get_multiscatter_lut()
	var shadow_tex: ImageTexture = sky.get_cloud_shadow_texture()
	var ap_noon: Color = sky.evaluate_aerial_perspective(2500.0, 0.75)
	var ap_sunset: Color = sky.evaluate_aerial_perspective(2500.0, 0.05)
	_check(
		bool(sky_stats.get("hillaire_enabled", false))
		and trans_lut != null and trans_lut.get_width() == 64
		and ms_lut != null and ms_lut.get_width() == 32
		and shadow_tex != null and shadow_tex.get_width() == 64
		and ap_sunset.r > ap_sunset.b and ap_noon.b >= ap_noon.r,
		"T021+T022 Hillaire 2020 LUTs + Multilayer Clouds + Shadow Map",
		"update=%.3f ms, lut_bake=%.2f ms" % [float(sky_stats.get("last_atmosphere_update_ms", 0.0)), float(sky_stats.get("last_lut_bake_ms", 0.0))]
	)

	# -------------------------------------------------------------------------
	# 2. T023 + T024: Weather Occlusion (Roof/Bridge 1.0 under, 0.0 outside) + Surface FX
	# -------------------------------------------------------------------------
	var occ_scene := Node3D.new()
	occ_scene.name = "WeatherOcclusionTestScene"
	test_root.add_child(occ_scene)

	var ground := MeshInstance3D.new()
	var gplane := PlaneMesh.new()
	gplane.size = Vector2(48.0, 48.0)
	var gmat := StandardMaterial3D.new()
	gmat.albedo_color = Color(0.24, 0.34, 0.22)
	gplane.material = gmat
	ground.mesh = gplane
	ground.position = Vector3(0.0, 0.0, 0.0)
	occ_scene.add_child(ground)

	# Roof / bridge structure covering X in [-6, 6], Z in [-5, 5] at Y = 4.0
	var roof_mesh := MeshInstance3D.new()
	var rbox := BoxMesh.new()
	rbox.size = Vector3(12.0, 0.5, 10.0)
	var rmat := StandardMaterial3D.new()
	rmat.albedo_color = Color(0.55, 0.32, 0.24)
	rbox.material = rmat
	roof_mesh.mesh = rbox
	roof_mesh.position = Vector3(0.0, 4.0, 0.0)
	occ_scene.add_child(roof_mesh)

	# Pillars for clear visual framing
	for px in [-5.4, 5.4]:
		for pz in [-4.4, 4.4]:
			var pil := MeshInstance3D.new()
			var pbox := BoxMesh.new()
			pbox.size = Vector3(0.45, 4.0, 0.45)
			pbox.material = rmat
			pil.mesh = pbox
			pil.position = Vector3(px, 2.0, pz)
			occ_scene.add_child(pil)

	var occ := HybridWeatherOcclusion.new()
	occ.coverage_size = 48.0
	occ.map_resolution = 64
	occ.auto_follow_camera = false
	occ_scene.add_child(occ)
	occ.update_occlusion_map(Vector3.ZERO)

	var occ_under: float = occ.get_occlusion_at(Vector3(0.0, 1.0, 0.0))
	var occ_outside: float = occ.get_occlusion_at(Vector3(12.0, 1.0, 0.0))
	var occ_above_roof: float = occ.get_occlusion_at(Vector3(0.0, 5.2, 0.0))
	_check(
		absf(occ_under - 1.0) < 0.001 and absf(occ_outside - 0.0) < 0.001 and absf(occ_above_roof - 0.0) < 0.001
		and occ.is_point_sheltered(Vector3(0.0, 1.0, 0.0)) and not occ.is_point_sheltered(Vector3(12.0, 1.0, 0.0)),
		"T023 HybridWeatherOcclusion Roof/Bridge Mask",
		"under=%.1f, outside=%.1f, above=%.1f, update=%.3f ms" % [occ_under, occ_outside, occ_above_roof, float(occ.get_stats().get("last_update_ms", 0.0))]
	)

	# Visual rain curtains using occluded precipitation shader (0% rain under roof!)
	var precip_sh := Shader.new()
	precip_sh.code = HybridWeatherOcclusion.get_occluded_precipitation_shader_code()
	var precip_mat := ShaderMaterial.new()
	precip_mat.shader = precip_sh
	precip_mat.set_shader_parameter("u_weather_occlusion_map", occ.get_height_map_texture())
	precip_mat.set_shader_parameter("u_weather_occ_center_size", Vector4(0.0, 0.0, 48.0, 80.0))
	precip_mat.set_shader_parameter("u_precip_color", Color(0.75, 0.88, 1.0, 0.45))

	for rx in range(-12, 13, 2):
		var drop := MeshInstance3D.new()
		drop.set_meta("hybrid_ignore_weather_occlusion", true)
		var qm := BoxMesh.new()
		qm.size = Vector3(0.12, 6.0, 0.12)
		drop.mesh = qm
		drop.set_surface_override_material(0, precip_mat)
		drop.position = Vector3(float(rx), 3.0, 0.0)
		occ_scene.add_child(drop)

	sky.set_weather(HybridSkyWeather3D.WEATHER_RAIN)
	sky.step_weather_now(0.05)

	if not _is_headless():
		cam.position = Vector3(0.0, 3.2, 16.5)
		cam.look_at(Vector3(0.0, 2.0, 0.0), Vector3.UP)
		await _wait_frames(4)
		var occ_img: Image = root.get_viewport().get_texture().get_image()
		var occ_png: String = out_dir.path_join("rx580_stage5_weather_occlusion.png")
		occ_img.save_png(occ_png)
		var occ_px: Dictionary = _analyze_image_pixels(occ_img)
		_check(
			float(occ_px["black_pct"]) < 1.0,
			"T023 Visual RX 580 Rain + Roof Occlusion Render",
			"Black=%.2f%%, White=%.2f%%, Saved=%s" % [float(occ_px["black_pct"]), float(occ_px["white_pct"]), ProjectSettings.globalize_path(occ_png)]
		)

	# T024 Surface Weather FX (persistent snow ruts + unsheltered rain puddle ripples)
	var surf_fx := HybridSurfaceWeatherFX.new()
	surf_fx.resolution = 64
	surf_fx.area_size = 32.0
	surf_fx.auto_follow_camera = false
	occ_scene.add_child(surf_fx)
	surf_fx.recenter(Vector3.ZERO)
	surf_fx.stamp_trail_segment(Vector3(-4.0, 0.0, 2.0), Vector3(4.0, 0.0, 2.0), 0.7, 0.9)
	surf_fx.spawn_puddle_ripple(Vector3(10.0, 0.0, 0.0), 1.0, 1.5)
	surf_fx.step_fx(0.15, 0.9, 0.0, occ)
	var s_trail: Dictionary = surf_fx.sample_surface_fx_at(Vector3(0.0, 0.0, 2.0))
	var s_under: Dictionary = surf_fx.sample_surface_fx_at(Vector3(0.0, 0.0, 0.0))
	var s_out: Dictionary = surf_fx.sample_surface_fx_at(Vector3(10.0, 0.0, 0.0))
	# Verify recenter preserves overlapping footprints
	surf_fx.recenter(Vector3(2.0, 0.0, 0.0))
	var s_after_shift: Dictionary = surf_fx.sample_surface_fx_at(Vector3(0.0, 0.0, 2.0))
	_check(
		float(s_trail.get("snow_depth", 0.0)) > 0.5
		and float(s_after_shift.get("snow_depth", 0.0)) > 0.5
		and float(s_under.get("puddle_wetness", 1.0)) == 0.0
		and float(s_out.get("puddle_wetness", 0.0)) > 0.0
		and surf_fx.get_surface_fx_texture() != null,
		"T024 HybridSurfaceWeatherFX Snow Trails + Occluded Puddles",
		"trail=%.2f->%.2f, wet_under=%.2f, wet_out=%.2f" % [
			float(s_trail["snow_depth"]), float(s_after_shift["snow_depth"]),
			float(s_under["puddle_wetness"]), float(s_out["puddle_wetness"])
		]
	)
	occ_scene.queue_free()
	await _wait_frames(2)

	# -------------------------------------------------------------------------
	# 3. T025 + T026 + T027: HybridWater3D v3 (Calm Lake + Ocean FFT + Shore SDF + Underwater)
	# -------------------------------------------------------------------------
	sky.set_weather(HybridSkyWeather3D.WEATHER_CLEAR)
	sky.time_of_day = 11.5
	sky.step_weather_now(0.016)

	var water_scene := Node3D.new()
	water_scene.name = "WaterV3TestScene"
	test_root.add_child(water_scene)

	# Lakebed below water so refraction + caustics have rich submerged geometry
	var seabed := MeshInstance3D.new()
	var sb_mesh := PlaneMesh.new()
	sb_mesh.size = Vector2(96.0, 96.0)
	var sb_mat := StandardMaterial3D.new()
	sb_mat.albedo_color = Color(0.32, 0.28, 0.20)
	sb_mesh.material = sb_mat
	seabed.mesh = sb_mesh
	seabed.position = Vector3(0.0, -3.2, 0.0)
	water_scene.add_child(seabed)

	# Wooden boat + colliding boxes on calm lake (MUST have 0% artificial white foam on collision!)
	var boat := MeshInstance3D.new()
	var boat_m := BoxMesh.new()
	boat_m.size = Vector3(2.2, 0.9, 4.4)
	var boat_mat := StandardMaterial3D.new()
	boat_mat.albedo_color = Color(0.45, 0.26, 0.14)
	boat_m.material = boat_mat
	boat.mesh = boat_m
	boat.position = Vector3(-2.5, 0.05, 0.0)
	water_scene.add_child(boat)

	var crate := MeshInstance3D.new()
	var crate_m := BoxMesh.new()
	crate_m.size = Vector3(1.5, 1.5, 1.5)
	var crate_mat := StandardMaterial3D.new()
	crate_mat.albedo_color = Color(0.55, 0.42, 0.22)
	crate_m.material = crate_mat
	crate.mesh = crate_m
	crate.position = Vector3(3.0, -0.1, -1.2)
	water_scene.add_child(crate)

	var water := HybridWater3D.new()
	water.water_size = Vector2(80.0, 80.0)
	water.mesh_subdivisions = 64
	water.apply_weather_preset(HybridWater3D.PRESET_CALM_LAKE)
	water_scene.add_child(water)
	water.add_ripple(Vector3(-2.5, 0.0, 0.0), 0.25, 1.3)
	water.add_ripple(Vector3(3.0, 0.0, -1.2), 0.25, 1.2)

	_check(
		water.water_mode == HybridWater3D.WATER_MODE_CALM_LAKE_RIVER and water.foam_intensity == 0.0,
		"T025 Calm Lake Default Integrity (0% Artificial Collision Foam)",
		"mode=%d, foam=%.2f" % [water.water_mode, water.foam_intensity]
	)

	if not _is_headless():
		cam.position = Vector3(0.0, 4.2, 11.5)
		cam.look_at(Vector3(0.0, -0.2, 0.0), Vector3.UP)
		await _wait_frames(4)
		var calm_img: Image = root.get_viewport().get_texture().get_image()
		var calm_png: String = out_dir.path_join("rx580_stage5_water_calm.png")
		calm_img.save_png(calm_png)
		var calm_px: Dictionary = _analyze_image_pixels(calm_img)
		_check(
			float(calm_px["black_pct"]) == 0.0 and float(calm_px["white_pct"]) < 0.2,
			"T025a Visual RX 580 Calm Lake + Boat/Boxes (0% White Collision / 0% Black)",
			"Black=%.2f%%, SatWhite=%.2f%%, Saved=%s" % [float(calm_px["black_pct"]), float(calm_px["white_pct"]), ProjectSettings.globalize_path(calm_png)]
		)

	# T026 HybridShoreSDF + T025 Ocean FFT JONSWAP Mode
	var shore := HybridShoreSDF.new()
	shore.bake_procedural_coast(Vector2(80.0, 80.0), Vector2(-40.0, -40.0), 16.0, 64)
	var sd_water: float = shore.get_signed_distance_at(Vector3(-12.0, 0.0, 0.0))
	var sd_land: float = shore.get_signed_distance_at(Vector3(28.0, 0.0, 0.0))
	var atten_beach: float = shore.get_wave_attenuation_at(Vector3(14.5, 0.0, 0.0), 18.0)
	var atten_open: float = shore.get_wave_attenuation_at(Vector3(-15.0, 0.0, 0.0), 18.0)
	var wet_shore: float = shore.get_wet_sand_factor_at(Vector3(17.0, 0.0, 0.0), 4.0)
	_check(
		shore.is_baked() and sd_water < -10.0 and sd_land > 5.0 and atten_beach < 0.35 and atten_open > 0.95 and wet_shore > 0.4,
		"T026 HybridShoreSDF Distance + Wave Damping + Wet Sand",
		"sd_water=%.1fm, sd_land=%.1fm, atten_beach=%.2f, atten_open=%.2f, bake=%.2f ms" % [
			sd_water, sd_land, atten_beach, atten_open, float(shore.get_stats().get("last_bake_ms", 0.0))
		]
	)

	# Add sandy beach slope on +X side for visual Ocean FFT + Shore SDF render
	var beach := MeshInstance3D.new()
	var beach_m := BoxMesh.new()
	beach_m.size = Vector3(24.0, 1.4, 80.0)
	var beach_mat := StandardMaterial3D.new()
	beach_mat.albedo_color = Color(0.68, 0.58, 0.40)
	beach_m.material = beach_mat
	beach.mesh = beach_m
	beach.position = Vector3(24.0, -0.3, 0.0)
	beach.rotation_degrees = Vector3(0.0, 0.0, 6.0)
	water_scene.add_child(beach)

	water.shore_sdf = shore
	water.wind_speed = 15.0
	water.wave_height = 0.95
	water.wave_choppiness = 0.85
	water.water_mode = HybridWater3D.WATER_MODE_OCEAN_FFT
	water.step_ocean_fft_now(1.25)
	var fft_stats: Dictionary = water.get_ocean_fft_stats()
	var h_open_a: float = water.get_water_height_at(Vector3(-12.0, 0.0, -4.0))
	var h_open_b: float = water.get_water_height_at(Vector3(-4.0, 0.0, 7.0))
	_check(
		water.get_ocean_displacement_texture() != null
		and int(fft_stats.get("water_mode", 0)) == HybridWater3D.WATER_MODE_OCEAN_FFT
		and (float(fft_stats.get("max_wave_y", 0.0)) - float(fft_stats.get("min_wave_y", 0.0))) > 0.05
		and absf(h_open_a - h_open_b) > 0.001,
		"T025b HybridWater3D v3 Ocean FFT (JONSWAP) Synthesis",
		"range=[%.2f..%.2f]m, max_jac=%.2f, fft_step=%.3f ms" % [
			float(fft_stats.get("min_wave_y", 0.0)), float(fft_stats.get("max_wave_y", 0.0)),
			float(fft_stats.get("max_jacobian_fold", 0.0)), float(fft_stats.get("last_fft_step_ms", 0.0))
		]
	)

	if not _is_headless():
		cam.position = Vector3(-10.0, 5.5, 18.0)
		cam.look_at(Vector3(6.0, 0.0, 0.0), Vector3.UP)
		await _wait_frames(4)
		var fft_img: Image = root.get_viewport().get_texture().get_image()
		var fft_png: String = out_dir.path_join("rx580_stage5_water_ocean_fft.png")
		fft_img.save_png(fft_png)
		var fft_px: Dictionary = _analyze_image_pixels(fft_img)
		_check(
			float(fft_px["black_pct"]) == 0.0,
			"T025b+T026 Visual RX 580 Ocean FFT + Shore SDF Render",
			"Black=%.2f%%, White=%.2f%%, Saved=%s" % [float(fft_px["black_pct"]), float(fft_px["white_pct"]), ProjectSettings.globalize_path(fft_png)]
		)

	# T027 Underwater Projected Caustics & Volumetric God Rays
	water.underwater_caustics_strength = 0.72
	water.underwater_god_rays_strength = 0.68
	water.sun_direction = sky.get_sun_direction()
	cam.position = Vector3(0.0, -1.6, 5.0)
	cam.look_at(Vector3(0.0, -1.2, -6.0), Vector3.UP)
	water.force_update_underwater_state()
	_check(
		water.is_camera_underwater(),
		"T027 Underwater Immersion Detection (is_camera_underwater == true)",
		"cam_y=%.2f, caustics=%.2f, god_rays=%.2f" % [cam.position.y, water.underwater_caustics_strength, water.underwater_god_rays_strength]
	)
	if not _is_headless():
		await _wait_frames(4)
		var uw_img: Image = root.get_viewport().get_texture().get_image()
		var uw_png: String = out_dir.path_join("rx580_stage5_water_underwater.png")
		uw_img.save_png(uw_png)
		var uw_px: Dictionary = _analyze_image_pixels(uw_img)
		_check(
			float(uw_px["black_pct"]) == 0.0 and float(uw_px["avg_lum"]) > 0.05,
			"T027 Visual RX 580 Underwater Caustics + God Rays Render",
			"Black=%.2f%%, AvgLum=%.3f, Saved=%s" % [float(uw_px["black_pct"]), float(uw_px["avg_lum"]), ProjectSettings.globalize_path(uw_png)]
		)

	water_scene.queue_free()
	await _wait_frames(2)

	# -------------------------------------------------------------------------
	# 4. T028 + T029 + T030: Software DDGI + Hybrid Reflections + Froxel Fog
	# -------------------------------------------------------------------------
	var ddgi := HybridSoftwareDDGI.new()
	ddgi.probe_counts = Vector3i(6, 3, 6)
	ddgi.volume_size = Vector3(48.0, 12.0, 48.0)
	ddgi.probes_per_frame = 27
	ddgi.rays_per_probe = 16
	test_root.add_child(ddgi)
	sky.time_of_day = 12.0
	sky.step_weather_now(0.016)
	ddgi.rebuild_all_probes()
	var day_irr: Color = ddgi.sample_irradiance(Vector3(0.0, 2.0, 0.0), Vector3.UP)
	var ddgi_step_stats: Dictionary = ddgi.get_stats()
	ddgi.step_update(27)
	var staggered_ms: float = float(ddgi.get_stats().get("last_update_ms", 0.0))

	sky.time_of_day = 2.0
	sky.step_weather_now(0.016)
	ddgi.rebuild_all_probes()
	var night_irr: Color = ddgi.sample_irradiance(Vector3(0.0, 2.0, 0.0), Vector3.UP)
	_check(
		not bool(ddgi_step_stats.get("hardware_rt_used", true))
		and bool(ddgi_step_stats.get("chebyshev_visibility", false))
		and ddgi.get_irradiance_atlas() != null and ddgi.get_visibility_atlas() != null
		and day_irr.get_luminance() > night_irr.get_luminance(),
		"T028 HybridSoftwareDDGI (Zero HW-RT + Chebyshev + Day/Night Reactive)",
		"day_lum=%.3f > night_lum=%.3f, staggered_27probes=%.3f ms" % [day_irr.get_luminance(), night_irr.get_luminance(), staggered_ms]
	)

	var refl := HybridReflectionBlender.new()
	refl.edge_fade_margin = 0.20
	refl.planar_reflection_enabled = true
	refl.planar_plane_y = 0.0
	test_root.add_child(refl)
	var w_center: Dictionary = refl.evaluate_blend_weights(Vector2(0.5, 0.5), 0.1, Vector3(0.0, 4.0, 0.0))
	var w_edge: Dictionary = refl.evaluate_blend_weights(Vector2(0.01, 0.5), 0.1, Vector3(0.0, 4.0, 0.0))
	var w_planar: Dictionary = refl.evaluate_blend_weights(Vector2(0.5, 0.5), 0.05, Vector3(0.0, 0.05, 0.0))
	var sum_w: float = float(w_edge["ssr_weight"]) + float(w_edge["planar_weight"]) + float(w_edge["probe_weight"]) + float(w_edge["sky_weight"])
	_check(
		float(w_center["ssr_weight"]) > 0.7 and float(w_edge["ssr_weight"]) < 0.05
		and float(w_planar["planar_weight"]) > 0.8 and absf(sum_w - 1.0) < 0.01
		and HybridReflectionBlender.get_blend_shader_snippet().contains("hybrid_blend_reflection"),
		"T029 HybridReflectionBlender Smooth Edge Fade + Planar/Probe Fallback",
		"center_ssr=%.2f, edge_ssr=%.3f, planar=%.2f" % [float(w_center["ssr_weight"]), float(w_edge["ssr_weight"]), float(w_planar["planar_weight"])]
	)

	var lod_mgr := HybridLightLODManager.new()
	test_root.add_child(lod_mgr)
	var local_lights: Array = []
	for i in range(14):
		var ol := OmniLight3D.new()
		ol.position = Vector3(float(i) * 4.5, 2.0, 0.0)
		lod_mgr.add_child(ol)
		local_lights.append(ol)
	var froxel := HybridFroxelFogController.new()
	froxel.max_volumetric_lights = 6
	froxel.froxel_far_clip = 80.0
	test_root.add_child(froxel)
	froxel.light_lod_manager_path = froxel.get_path_to(lod_mgr)
	var fstats: Dictionary = froxel.update_froxel_lights(Vector3.ZERO)
	_check(
		int(fstats.get("froxel_lights_active", 0)) == 6
		and bool(fstats.get("within_budget", false))
		and local_lights[0].light_volumetric_fog_energy > 0.0
		and local_lights[13].light_volumetric_fog_energy == 0.0,
		"T030 HybridFroxelFogController Local Light Budget Integration",
		"active=%d/%d, est_gpu=%.2f ms" % [int(fstats["froxel_lights_active"]), 14, float(fstats["estimated_gpu_ms"])]
	)

	# -------------------------------------------------------------------------
	# 5. P081-P085: Sample Launcher, F1 Recipes, Bottleneck Explainer, GPU Guide, Shader Cookbook
	# -------------------------------------------------------------------------
	var topics: PackedStringArray = HybridSampleLauncher.get_supported_topics()
	var mapped_sky: String = HybridSampleLauncher.get_sample_topic_for_class("HybridSkyWeather3D")
	var mapped_water: String = HybridSampleLauncher.get_sample_topic_for_class("HybridWater3D")
	var saved_sample: String = HybridSampleLauncher.save_sample_scene("Sky", out_dir.path_join("sample_sky.tscn"))
	_check(
		topics.size() == 8 and mapped_sky == "Sky" and mapped_water == "Water" and FileAccess.file_exists(saved_sample),
		"P081 HybridSampleLauncher 8 Topics + 1-Click Scene Export",
		"topics=%d, saved=%s" % [topics.size(), saved_sample]
	)

	var recipes: PackedStringArray = HybridCookbookRecipes.get_recipe_names()
	var r_ocean: Dictionary = HybridCookbookRecipes.get_recipe("fft_ocean_with_boat")
	var r_weather: Dictionary = HybridCookbookRecipes.get_recipe("weather_with_roofs")
	_check(
		recipes.size() == 4 and bool(r_ocean.get("found", false)) and bool(r_weather.get("found", false))
		and PackedStringArray(r_ocean["steps"]).size() >= 4,
		"P082 HybridCookbookRecipes Practical F1 Workflows",
		"recipes=%s" % [", ".join(recipes)]
	)

	var prof := HybridProfilerOverlay.new()
	prof.overlay_visible = false
	root.add_child(prof)
	if Engine.has_singleton("HybridBudgetTracker"):
		var bt = Engine.get_singleton("HybridBudgetTracker")
		bt.set_budget_ms("water", 1.6)
		bt.record_sample_ms("water", 3.4)
		bt.record_sample_ms("render", 5.0)
	var exp_dict: Dictionary = prof.explain_bottleneck()
	_check(
		String(exp_dict.get("dominant_subsystem", "")) == "water"
		and bool(exp_dict.get("over_budget", false))
		and PackedStringArray(exp_dict.get("recommended_actions", PackedStringArray())).size() >= 1,
		"P083 HybridProfilerOverlay Human-Language Bottleneck Explainer",
		String(exp_dict.get("diagnosis_human", ""))
	)
	if Engine.has_singleton("HybridBudgetTracker"):
		Engine.get_singleton("HybridBudgetTracker").record_sample_ms("water", 0.5)
	prof.queue_free()

	var g_rx580: Dictionary = HybridDoctor.get_gpu_budget_guide("RX_580_8GB")
	var g_deck: Dictionary = HybridGPUBudgetGuide.get_profile("STEAM_DECK_800P")
	var g_rtx: Dictionary = HybridGPUBudgetGuide.get_profile("RTX_3060_PLUS")
	var eval_ok: Dictionary = HybridGPUBudgetGuide.evaluate_frame_against_profile("RX_580_8GB", {"avg_frame_ms": 14.2, "vram_mb": 3200.0, "draw_calls": 950})
	var eval_bad: Dictionary = HybridGPUBudgetGuide.evaluate_frame_against_profile("RX_580_8GB", {"avg_frame_ms": 24.0, "vram_mb": 6500.0, "draw_calls": 2400})
	_check(
		float(g_rx580.get("vram_budget_mb", 0.0)) <= 5632.0 and bool(g_rx580.get("forbid_msaa4x_plus_sdfgi", false))
		and int(g_deck.get("target_fps", 0)) == 40 and int(g_rtx.get("target_fps", 0)) == 60
		and bool(eval_ok.get("within_budget", false)) and not bool(eval_bad.get("within_budget", true)),
		"P084 HybridGPUBudgetGuide (RX 580 / Steam Deck / RTX 3060+)",
		"detected=%s, bad_violations=%d" % [HybridGPUBudgetGuide.detect_recommended_profile(), PackedStringArray(eval_bad["violations"]).size()]
	)

	# P085 HybridShaderCookbook: compile & render all 6 shaders on RX 580!
	var sh_names: PackedStringArray = HybridShaderCookbook.get_shader_names()
	var cookbook_scene := Node3D.new()
	test_root.add_child(cookbook_scene)
	var all_mats_ok: bool = (sh_names.size() == 6)
	for idx in range(sh_names.size()):
		var sname: String = sh_names[idx]
		var mat: ShaderMaterial = HybridShaderCookbook.create_shader_material(sname)
		if mat == null or mat.shader == null:
			all_mats_ok = false
			continue
		var sp := MeshInstance3D.new()
		var sm := SphereMesh.new()
		sm.radius = 0.85
		sm.height = 1.7
		sp.mesh = sm
		sp.set_surface_override_material(0, mat)
		sp.position = Vector3((float(idx) - 2.5) * 2.2, 1.0, 0.0)
		cookbook_scene.add_child(sp)
	var saved_sh_path: String = out_dir.path_join("lava.gdshader")
	var sh_err: Error = HybridShaderCookbook.save_shader_to_file("lava", saved_sh_path)
	_check(
		all_mats_ok and sh_err == OK and FileAccess.file_exists(saved_sh_path),
		"P085 HybridShaderCookbook (6 Shaders + Export)",
		"shaders=%s" % [", ".join(sh_names)]
	)

	if not _is_headless():
		sky.time_of_day = 10.5
		sky.step_weather_now(0.016)
		cam.position = Vector3(0.0, 1.8, 9.5)
		cam.look_at(Vector3(0.0, 1.0, 0.0), Vector3.UP)
		await _wait_frames(4)
		var cb_img: Image = root.get_viewport().get_texture().get_image()
		var cb_png: String = out_dir.path_join("rx580_stage5_cookbook_shaders.png")
		cb_img.save_png(cb_png)
		var cb_px: Dictionary = _analyze_image_pixels(cb_img)
		_check(
			float(cb_px["black_pct"]) == 0.0,
			"P085 Visual RX 580 Shader Cookbook (6/6 Shaders Clean GLSL)",
			"Black=%.2f%%, Saved=%s" % [float(cb_px["black_pct"]), ProjectSettings.globalize_path(cb_png)]
		)

	test_root.queue_free()
	await _wait_frames(2)

	print("=== STAGE 5 SUMMARY: %d passed, %d failure(s) ===" % [passed, failed])
	quit(0 if failed == 0 else 1)
