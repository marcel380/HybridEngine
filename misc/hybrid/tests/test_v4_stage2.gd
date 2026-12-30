extends SceneTree

var failures: Array[String] = []
var passed: int = 0

func _check(cond: bool, label: String) -> void:
	if cond:
		passed += 1
		print("[PASS] ", label)
	else:
		failures.append(label)
		push_error("[FAIL] " + label)
		print("[FAIL] ", label)

func _initialize() -> void:
	call_deferred("_run_all")

func _run_all() -> void:
	await process_frame
	var is_headless := DisplayServer.get_name() == "headless"
	print("=== HYBRID ENGINE 4.0.0 STAGE 2 VERIFICATION SUITE (display=%s) ===" % DisplayServer.get_name())

	var tmp_dir := "user://stage2_test_tmp"
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(tmp_dir))

	# ================= TEST 1: GPU NEXT-GEN (T001 - T010) =================

	# T001: HybridGPUCuller (2,000 instances: half in front of camera, half behind + Hi-Z occluder wall)
	var culler := HybridGPUCuller.new()
	var centers := PackedVector3Array()
	var radii := PackedFloat32Array()
	centers.resize(2000)
	radii.resize(2000)
	for i in 1000:
		# In front of camera (-Z) within frustum.
		var fx := float((i % 25) - 12) * 1.4
		var fy := float(((i / 25) % 10) - 5) * 1.2
		var fz := -15.0 - float(i / 250) * 12.0
		centers[i] = Vector3(fx, fy, fz)
		radii[i] = 0.75
	for i in range(1000, 2000):
		# Behind camera (+Z) -> guaranteed frustum-culled.
		centers[i] = Vector3(0.0, 0.0, 30.0 + float(i - 1000) * 0.5)
		radii[i] = 0.75
	culler.set_instances(centers, radii)

	# Build a 32x32 Hi-Z pyramid with far depth 1.0 (unoccluded) first, then occluded band.
	var hiz_clear := PackedFloat32Array()
	hiz_clear.resize(32 * 32)
	hiz_clear.fill(1.0)
	culler.build_hiz_pyramid_from_array(hiz_clear, 32, 32)

	var cam_xf := Transform3D(Basis.IDENTITY, Vector3(0, 0, 0))
	var proj := Projection.create_perspective(70.0, 16.0 / 9.0, 0.1, 300.0, false)
	culler.cull_with_matrices(cam_xf, proj, 250.0) # Warm-up Vulkan compute pipeline.
	var cres_clear: Dictionary = culler.cull_with_matrices(cam_xf, proj, 250.0)
	var vis_clear := int(cres_clear["visible_count"])

	# Now put an opaque near-wall occluder in Hi-Z (depth = 0.2) -> should cull even more instances.
	var hiz_wall := PackedFloat32Array()
	hiz_wall.resize(32 * 32)
	hiz_wall.fill(0.2)
	culler.build_hiz_pyramid_from_array(hiz_wall, 32, 32)
	var cres_wall: Dictionary = culler.cull_with_matrices(cam_xf, proj, 250.0)
	var vis_wall := int(cres_wall["visible_count"])

	_check(int(cres_clear["total_instances"]) == 2000 and vis_clear > 0 and vis_clear <= 1000 and vis_wall < vis_clear and culler.get_hiz_mip_count() == 6,
		"T001: HybridGPUCuller Frustum+Hi-Z (total=2000, clear_vis=%d, wall_vis=%d, gpu=%s, time=%.3f ms)" % [
			vis_clear, vis_wall, str(cres_clear["gpu_compute_used"]), float(cres_clear["elapsed_ms"])
		])

	# T002: HybridMeshletBuilder + HybridMeshletInstance3D (> 10,000 triangles)
	var dense_sphere := SphereMesh.new()
	dense_sphere.radial_segments = 128
	dense_sphere.rings = 64 # ~16,128 triangles
	var mdata: Dictionary = HybridMeshletBuilder.build_meshlets(dense_sphere, 64)
	var tri_cnt := int(mdata.get("triangle_count", 0))
	var mlet_cnt := int(mdata.get("meshlet_count", 0))
	var lod_near: Dictionary = HybridMeshletBuilder.select_visible_meshlets(mdata, Vector3(0, 0, 2.5), 70.0, 1080.0, 1.5)
	var lod_far: Dictionary = HybridMeshletBuilder.select_visible_meshlets(mdata, Vector3(0, 0, 140.0), 70.0, 1080.0, 1.5)
	var m_inst := HybridMeshletInstance3D.new()
	m_inst.source_mesh = dense_sphere
	m_inst.update_lod_for_camera_pos(Vector3(0, 0, 2.5))
	var mstats: Dictionary = m_inst.get_meshlet_stats()
	_check(bool(mdata.get("ok", false)) and tri_cnt > 10000 and mlet_cnt >= 150 and int(lod_near["dominant_lod"]) < int(lod_far["dominant_lod"]) and int(mstats["meshlet_count"]) == mlet_cnt,
		"T002: HybridMeshletBuilder partitioned %d tris into %d meshlets (near LOD=%d, far LOD=%d)" % [
			tri_cnt, mlet_cnt, int(lod_near["dominant_lod"]), int(lod_far["dominant_lod"])
		])
	m_inst.free()

	# T003: HybridShadowPageCache (VSM static page cache)
	HybridShadowPageCache.configure(4, 256.0, 1.0)
	HybridShadowPageCache.update_sun_direction(Vector3(0.2, -0.9, 0.3))
	for _f in 4:
		HybridShadowPageCache.step_frame(4) # Bake all 16 pages.
	var vsm_steady: Dictionary = HybridShadowPageCache.step_frame(4)
	var inv_moved: int = HybridShadowPageCache.notify_object_moved(AABB(Vector3(0, 0, 0), Vector3(10, 10, 10)))
	var inv_sun_small: int = HybridShadowPageCache.update_sun_direction(Vector3(0.201, -0.9, 0.3))
	var inv_sun_big: int = HybridShadowPageCache.update_sun_direction(Vector3(-0.6, -0.7, 0.2))
	_check(int(vsm_steady["pages_reused"]) == 16 and inv_moved >= 1 and inv_moved < 16 and inv_sun_small == 0 and inv_sun_big == 16,
		"T003: HybridShadowPageCache steady hit=100%%, local move invalidated=%d/16, sun delta invalidated=%d" % [inv_moved, inv_sun_big])

	# T004: HybridVirtualTextureManager (strict VRAM budget <= 5.5 GB default; test eviction with 4 MB cap)
	var default_budget := HybridVirtualTextureManager.get_vram_budget_mb()
	HybridVirtualTextureManager.clear_cache()
	HybridVirtualTextureManager.set_vram_budget_mb(4.0) # 4 MiB tight budget to verify LRU eviction
	HybridVirtualTextureManager.register_texture(&"terrain_albedo", 4096, 4096, 12, 4, 256) # 256 KB/tile
	var vt_req1: Dictionary = HybridVirtualTextureManager.request_tiles(&"terrain_albedo", 0, 32) # 8 MB requested > 4 MB cap
	var vt_stats: Dictionary = HybridVirtualTextureManager.get_page_table_stats()
	HybridVirtualTextureManager.set_vram_budget_mb(default_budget)
	_check(default_budget <= 5632.0 and bool(vt_req1["within_budget"]) and float(vt_stats["resident_mb"]) <= 4.001 and int(vt_stats["total_evictions"]) > 0,
		"T004: HybridVirtualTextureManager default budget=%.0f MB, LRU evicted=%d tiles staying <= 4.0 MB (%.2f MB)" % [
			default_budget, int(vt_stats["total_evictions"]), float(vt_stats["resident_mb"])
		])

	# T005: HybridAsyncComputeScheduler
	var simple_glsl := """#version 450
layout(local_size_x = 16, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0, std430) buffer Data { float v[]; };
void main() { uint i = gl_GlobalInvocationID.x; if (i < 16u) v[i] = v[i] * 2.0 + 1.0; }
"""
	var fbuf := PackedFloat32Array([1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0, 16.0])
	HybridAsyncComputeScheduler.clear_queue()
	HybridAsyncComputeScheduler.enqueue_compute_pass(&"volumetric_cloud_pass", simple_glsl, fbuf.to_byte_array(), Vector3i(1, 1, 1))
	var ac_res: Dictionary = HybridAsyncComputeScheduler.execute_queued_passes()
	var ac_ok := (int(ac_res["gpu_executed"]) + int(ac_res["fallback_executed"])) == 1
	if not is_headless:
		var out_b: PackedByteArray = ac_res["passes"][0]["output_bytes"]
		var out_f := out_b.to_float32_array()
		ac_ok = ac_ok and int(ac_res["gpu_executed"]) == 1 and out_f.size() == 16 and absf(out_f[0] - 3.0) < 0.01 and absf(out_f[15] - 33.0) < 0.01
	_check(ac_ok, "T005: HybridAsyncComputeScheduler executed pass (gpu=%d, fallback=%d, %d us)" % [
		int(ac_res["gpu_executed"]), int(ac_res["fallback_executed"]), int(ac_res["total_usec"])
	])

	# T006: HybridPSOCacheManager (save & reload driver-versioned cache)
	var pso_path := tmp_dir.path_join("test_pso.hyps")
	HybridPSOCacheManager.clear_descriptors()
	HybridPSOCacheManager.record_shader_descriptor(&"hybrid_toon_v4", "sha256_toon_01", {"cull": "back", "depth": true})
	HybridPSOCacheManager.record_shader_descriptor(&"hybrid_water_v4", "sha256_water_02", {"blend": "alpha"})
	var serr := HybridPSOCacheManager.save_cache(pso_path)
	HybridPSOCacheManager.clear_descriptors()
	var lres: Dictionary = HybridPSOCacheManager.load_cache(pso_path)
	_check(serr == OK and bool(lres["ok"]) and bool(lres["driver_matched"]) and int(lres["loaded_count"]) == 2 and HybridPSOCacheManager.has_descriptor(&"hybrid_toon_v4"),
		"T006: HybridPSOCacheManager saved & reloaded %d PSO descriptors (%s)" % [int(lres["loaded_count"]), String(lres.get("driver_fingerprint", ""))])

	# T007: HybridDRSController (convergence under simulated load)
	var drs := HybridDRSController.new()
	drs.set_target_fps(60.0)
	drs.set_scale_range(0.55, 1.0)
	for _i in 25:
		drs.feed_gpu_frame_ms(26.0) # Heavy load -> must scale down cleanly >= 0.55
	var scale_heavy := drs.get_current_scale()
	for _i in 45:
		drs.feed_gpu_frame_ms(9.0) # Light load -> must recover back toward 1.0
	var scale_light := drs.get_current_scale()
	_check(scale_heavy < 0.75 and scale_heavy >= 0.55 and scale_light > scale_heavy + 0.15 and scale_light <= 1.0,
		"T007: HybridDRSController converged smoothly (heavy=%.2f -> light=%.2f)" % [scale_heavy, scale_light])
	drs.free()

	# T008: HybridUpscalerBackend extensible interface in HybridGraphics
	var backends_before: PackedStringArray = HybridGraphics.get_registered_upscaler_backends()
	var custom_xess := HybridUpscalerBackend.new()
	custom_xess.backend_id = &"xess_ext"
	custom_xess.display_name = "Intel XeSS (GDExtension Test)"
	custom_xess.supports_frame_generation = true
	HybridGraphics.register_upscaler_backend(custom_xess)
	var selected_ok := HybridGraphics.select_upscaler_backend(&"xess_ext")
	var got_b := HybridGraphics.get_upscaler_backend(&"xess_ext")
	HybridGraphics.unregister_upscaler_backend(&"xess_ext")
	_check(backends_before.has("fsr2") and selected_ok and got_b != null and got_b.supports_frame_generation and HybridGraphics.get_active_upscaler_backend_id() == &"fsr2",
		"T008: HybridUpscalerBackend native FSR2 + extensible GDExtension backend registration")

	# T009: HybridCrowdSkinning (100 GPU-animated VAT characters in 1 draw call)
	var crowd := HybridCrowdSkinning.new()
	var cap_mesh := CapsuleMesh.new()
	cap_mesh.radial_segments = 8
	cap_mesh.rings = 2
	var csetup: Dictionary = crowd.setup_crowd(100, cap_mesh, 20.0)
	crowd.step_crowd(0.016)
	var cstats: Dictionary = crowd.get_stats()
	_check(bool(csetup["ok"]) and int(cstats["crowd_count"]) == 100 and int(cstats["draw_calls"]) == 1 and crowd.get_vat_texture() != null,
		"T009: HybridCrowdSkinning VAT baked (%dx%d) & animated 100 agents in 1 draw call" % [int(cstats["vat_vertex_count"]), int(cstats["vat_frame_count"])])
	crowd.free()

	# T010: HybridDeviceRecovery
	HybridDeviceRecovery.set_recovery_file(tmp_dir.path_join("device_lost.json"))
	HybridDeviceRecovery.mark_render_pass("VolumetricCloudsPass", "clouds_raymarch.glsl")
	HybridDeviceRecovery.report_device_lost("VK_ERROR_DEVICE_LOST simulated")
	var pending := HybridDeviceRecovery.has_pending_recovery()
	var rec: Dictionary = HybridDeviceRecovery.read_recovery_record()
	var rec_applied: Dictionary = HybridDeviceRecovery.apply_safe_recovery_profile()
	_check(pending and String(rec.get("last_render_pass", "")) == "VolumetricCloudsPass" and bool(rec_applied.get("recovered", false)) and not HybridDeviceRecovery.has_pending_recovery(),
		"T010: HybridDeviceRecovery recorded Device Lost pass/shader & applied safe profile")

	# ================= ART TOOLS (P021 - P030) =================

	# P021: HybridMaterialBatchConverter (round-trip PBR <-> HybridToonMaterial)
	var mat_dir := tmp_dir.path_join("batch_mats")
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(mat_dir))
	var std_m := StandardMaterial3D.new()
	std_m.albedo_color = Color(0.85, 0.42, 0.30, 1.0)
	std_m.roughness = 0.35
	ResourceSaver.save(std_m, mat_dir.path_join("hero.tres"))
	var conv_to_toon: Dictionary = HybridMaterialBatchConverter.convert_directory(mat_dir, true, false)
	var loaded_toon := ResourceLoader.load(mat_dir.path_join("hero.tres"), "", ResourceLoader.CACHE_MODE_IGNORE)
	var conv_back_pbr: Dictionary = HybridMaterialBatchConverter.convert_directory(mat_dir, false, false)
	var loaded_pbr := ResourceLoader.load(mat_dir.path_join("hero.tres"), "", ResourceLoader.CACHE_MODE_IGNORE)
	_check(int(conv_to_toon["converted_count"]) == 1 and loaded_toon.get_class() == "HybridToonMaterial" and int(conv_back_pbr["converted_count"]) == 1 and loaded_pbr is StandardMaterial3D,
		"P021: HybridMaterialBatchConverter round-trip PBR <-> HybridToonMaterial")

	# P022: HybridFaceSDFHelper
	var sdf_helper := HybridFaceSDFHelper.new()
	var toon_face := HybridToonMaterial.new()
	sdf_helper.bind_toon_material(toon_face)
	var sdf_tex := sdf_helper.generate_sdf_face_map(128, 0.35, 0.25)
	var sweep: Dictionary = sdf_helper.validate_360_sweep(12)
	_check(sdf_tex != null and bool(sweep["ok"]) and toon_face.is_sdf_face_enabled(),
		"P022: HybridFaceSDFHelper generated SDF map & passed 360-deg calibration sweep")
	sdf_helper.free()

	# P023: HybridCharacterImportTester
	var char_tester := HybridCharacterImportTester.new()
	var dummy_char := Node3D.new()
	char_tester.set_character(dummy_char)
	char_tester.set_preview_motion(HybridCharacterImportTester.MOTION_RUN)
	char_tester.set_wind_vector(Vector3(4.0, 0.0, 1.0))
	var pstate: Dictionary = char_tester.step_preview(0.1)
	_check(bool(pstate["has_character"]) and int(pstate["motion"]) == HybridCharacterImportTester.MOTION_RUN and dummy_char.position.y > 0.0,
		"P023: HybridCharacterImportTester preview motion & wind vector active")
	dummy_char.free()
	char_tester.free()

	# P025: HybridAtmospherePresets (8 palettes + Undo/Redo revert)
	var pnames: PackedStringArray = HybridAtmospherePresets.get_preset_names()
	var we := WorldEnvironment.new()
	var sun := DirectionalLight3D.new()
	sun.light_energy = 1.0
	var snap: Dictionary = HybridAtmospherePresets.apply_preset("Hora Dorada", we, sun)
	var applied_energy := sun.light_energy
	var reverted := HybridAtmospherePresets.revert_snapshot(snap, we, sun)
	_check(pnames.size() == 8 and bool(snap["ok"]) and absf(applied_energy - 1.35) < 0.01 and reverted and absf(sun.light_energy - 1.0) < 0.01,
		"P025: HybridAtmospherePresets 8 palettes applied & reverted cleanly (Undo/Redo)")
	we.free()
	sun.free()

	# P026: HybridDoctor VRAM Texture Auditor + 1-click optimizer
	var tex_dir := tmp_dir.path_join("vram_audit")
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(tex_dir))
	var big_img := Image.create(512, 512, false, Image.FORMAT_RGBA8)
	big_img.fill(Color(0.3, 0.6, 0.9, 1.0))
	var tex_path := tex_dir.path_join("albedo_big.png")
	var abs_imp := ProjectSettings.globalize_path(tex_path) + ".import"
	if FileAccess.file_exists(abs_imp):
		DirAccess.remove_absolute(abs_imp)
	big_img.save_png(ProjectSettings.globalize_path(tex_path))
	var audit_rows: Array = HybridDoctor.audit_textures_vram(tex_dir)
	var opt_bc7: Dictionary = HybridDoctor.optimize_texture_import(tex_path, "force_bc7")
	var opt_2k: Dictionary = HybridDoctor.optimize_texture_import(tex_path, "downscale_2k")
	var opt_mip: Dictionary = HybridDoctor.optimize_texture_import(tex_path, "enable_mipmaps")
	var audit_after: Array = HybridDoctor.audit_textures_vram(tex_dir)
	_check(audit_rows.size() == 1 and bool(opt_bc7["ok"]) and bool(opt_2k["ok"]) and bool(opt_mip["ok"]) and float(audit_after[0]["vram_mb"]) < float(audit_rows[0]["vram_mb"]),
		"P026: HybridDoctor VRAM auditor & 1-click BC7/2K/Mipmap actions (%.2f MB -> %.2f MB)" % [
			float(audit_rows[0]["vram_mb"]), float(audit_after[0]["vram_mb"])
		])

	# P028: HybridSmartCollisionAssistant
	var mi_col := MeshInstance3D.new()
	mi_col.mesh = SphereMesh.new()
	var col_info: Dictionary = HybridSmartCollisionAssistant.analyze_mesh(mi_col)
	var col_body := HybridSmartCollisionAssistant.generate_collision(mi_col)
	_check(bool(col_info["ok"]) and float(col_info["vertex_savings_pct"]) > 50.0 and col_body != null and col_body is StaticBody3D,
		"P028: HybridSmartCollisionAssistant recommended '%s' (%.1f%% vertex savings)" % [
			String(col_info["recommended_type"]), float(col_info["vertex_savings_pct"])
		])
	mi_col.free()

	# P029: HybridSceneMaterialPreviewer
	var prev_scene := Node3D.new()
	var psun := DirectionalLight3D.new()
	psun.light_color = Color(1.0, 0.7, 0.4)
	psun.light_energy = 1.75
	prev_scene.add_child(psun)
	var pwe := WorldEnvironment.new()
	pwe.environment = Environment.new()
	prev_scene.add_child(pwe)
	var previewer := HybridSceneMaterialPreviewer.new()
	var sync_res: Dictionary = previewer.sync_from_scene(prev_scene)
	previewer.set_preview_material(toon_face)
	_check(bool(sync_res["synced_sun"]) and bool(sync_res["synced_environment"]) and previewer.get_preview_material() == toon_face,
		"P029: HybridSceneMaterialPreviewer synced sun & WorldEnvironment from active scene")
	previewer.free()
	prev_scene.free()

	# P030: HybridBakeAssistant
	var bake_scene := Node3D.new()
	bake_scene.add_child(ReflectionProbe.new())
	var bake_res: Dictionary = HybridBakeAssistant.execute_safe_bake(bake_scene, 512.0, 7500.0)
	_check(bool(bake_res["ok"]) and int(bake_res["baked_stages"]) == 1 and float(bake_res["headroom"]["ram_free_mb"]) > 0.0,
		"P030: HybridBakeAssistant verified RAM free=%.0f MB & ran ordered bake" % float(bake_res["headroom"]["ram_free_mb"]))
	bake_scene.free()

	# ================= TEST 2: VISUAL RX 580 (P024 Split Compare + P027 Diagnostics) =================
	if not is_headless:
		await _run_rx580_visual_tests(tmp_dir)
	else:
		# Verify material creation in headless too.
		var m_td := HybridViewportDiagnostics.get_diagnostic_material(HybridViewportDiagnostics.MODE_TEXEL_DENSITY)
		var m_sl := HybridViewportDiagnostics.get_diagnostic_material(HybridViewportDiagnostics.MODE_CLIMBABLE_SLOPES)
		_check(m_td != null and m_sl != null, "P027: HybridViewportDiagnostics shaders instantiated")

	# ================= TEST 3: NO-REGRESSION (HybridWater3D + RX 580 HW-RT honesty) =================
	var water_ok := ClassDB.class_exists(&"HybridWater3D")
	if water_ok:
		var w: Object = ClassDB.instantiate(&"HybridWater3D")
		water_ok = w != null
		if w:
			w.free()
	_check(water_ok and not HybridGraphics.has_hardware_raytracing(),
		"Regression: HybridWater3D intact & has_hardware_raytracing() == false on RX 580")

	print("=== STAGE 2 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures.size()])
	quit(0 if failures.is_empty() else 1)

func _run_rx580_visual_tests(tmp_dir: String) -> void:
	# Build lit 3D test scene with HybridToon vs PBR and test P024 Split Compare + P027 Diagnostics.
	var scene := Node3D.new()
	var we := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.28, 0.48, 0.78, 1.0)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.55, 0.60, 0.72)
	we.environment = env
	scene.add_child(we)

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-42.0, 35.0, 0.0)
	scene.add_child(sun)

	var cam := Camera3D.new()
	cam.look_at_from_position(Vector3(0.0, 2.2, 5.0), Vector3(0.0, 0.6, 0.0))
	scene.add_child(cam)

	var sphere_mi := MeshInstance3D.new()
	var sm := SphereMesh.new()
	sm.radius = 1.2
	sm.height = 2.4
	sphere_mi.mesh = sm
	sphere_mi.position = Vector3(0.0, 0.6, 0.0)
	scene.add_child(sphere_mi)

	var floor_mi := MeshInstance3D.new()
	var pm := PlaneMesh.new()
	pm.size = Vector2(18.0, 18.0)
	floor_mi.mesh = pm
	scene.add_child(floor_mi)

	get_root().add_child(scene)

	# 1. Capture Toon frame
	var toon_mat := HybridToonMaterial.new()
	toon_mat.albedo_color = Color(0.95, 0.55, 0.35, 1.0)
	sphere_mi.material_override = toon_mat
	for _i in 4:
		await process_frame
	var img_toon := get_root().get_texture().get_image()
	var tex_toon := ImageTexture.create_from_image(img_toon)

	# 2. Capture PBR frame
	var pbr_mat := StandardMaterial3D.new()
	pbr_mat.albedo_color = Color(0.35, 0.65, 0.92, 1.0)
	pbr_mat.roughness = 0.25
	sphere_mi.material_override = pbr_mat
	for _i in 4:
		await process_frame
	var img_pbr := get_root().get_texture().get_image()
	var tex_pbr := ImageTexture.create_from_image(img_pbr)

	# 3. Render P024 HybridViewportSplitCompare (Toon left vs PBR right)
	var split := HybridViewportSplitCompare.new()
	split.set_texture_a(tex_toon)
	split.set_texture_b(tex_pbr)
	split.set_labels("A: HybridToon", "B: PBR")
	split.set_split_position(0.5)
	get_root().add_child(split)
	for _i in 4:
		await process_frame
	var img_split := get_root().get_texture().get_image()
	img_split.save_png(ProjectSettings.globalize_path(tmp_dir.path_join("rx580_split_compare.png")))
	var vr_split: Dictionary = HybridVisualRegression.compare_images(img_split, img_split)
	var split_black := float(vr_split.get("black_pixel_pct", 100.0))
	_check(split_black < 1.0, "P024 RX 580 Visual: HybridViewportSplitCompare rendered cleanly (black=%.2f%%)" % split_black)
	get_root().remove_child(split)
	split.free()

	# 4. Render P027 Diagnostic Mode: Texel Density
	HybridViewportDiagnostics.apply_mode_to_scene(scene, HybridViewportDiagnostics.MODE_TEXEL_DENSITY)
	for _i in 4:
		await process_frame
	var img_td := get_root().get_texture().get_image()
	img_td.save_png(ProjectSettings.globalize_path(tmp_dir.path_join("rx580_diag_texel_density.png")))
	var vr_td: Dictionary = HybridVisualRegression.compare_images(img_td, img_td)
	var td_black := float(vr_td.get("black_pixel_pct", 100.0))
	_check(td_black < 1.0, "P027 RX 580 Visual: Texel Density diagnostic shader rendered cleanly (black=%.2f%%)" % td_black)

	# 5. Render P027 Diagnostic Mode: Climbable Slopes
	HybridViewportDiagnostics.apply_mode_to_scene(scene, HybridViewportDiagnostics.MODE_CLIMBABLE_SLOPES)
	for _i in 4:
		await process_frame
	var img_sl := get_root().get_texture().get_image()
	img_sl.save_png(ProjectSettings.globalize_path(tmp_dir.path_join("rx580_diag_slopes.png")))
	var vr_sl: Dictionary = HybridVisualRegression.compare_images(img_sl, img_sl)
	var sl_black := float(vr_sl.get("black_pixel_pct", 100.0))
	var restored := HybridViewportDiagnostics.restore_scene_materials(scene)
	_check(sl_black < 1.0 and restored >= 2, "P027 RX 580 Visual: Climbable Slopes shader rendered cleanly (black=%.2f%%, restored=%d)" % [sl_black, restored])

	# 6. Render T009 HybridCrowdSkinning 100 VAT agents live on RX 580 Vulkan
	var crowd_live := HybridCrowdSkinning.new()
	crowd_live.setup_crowd(100, CapsuleMesh.new(), 12.0)
	scene.add_child(crowd_live)
	for _i in 4:
		await process_frame
	var img_crowd := get_root().get_texture().get_image()
	var vr_crowd: Dictionary = HybridVisualRegression.compare_images(img_crowd, img_crowd)
	var gpu_name := RenderingServer.get_video_adapter_name()
	var vram_mb := float(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0)
	print("[RX580 Stage2] GPU=%s | SplitBlack=%.2f%% | TexelBlack=%.2f%% | SlopesBlack=%.2f%% | CrowdBlack=%.2f%% | VRAM=%.1f MB" % [
		gpu_name, split_black, td_black, sl_black, float(vr_crowd.get("black_pixel_pct", 100.0)), vram_mb
	])
	_check(float(vr_crowd.get("black_pixel_pct", 100.0)) < 1.0, "T009 RX 580 Visual: 100-agent VAT crowd rendered cleanly")

	get_root().remove_child(scene)
	scene.free()
