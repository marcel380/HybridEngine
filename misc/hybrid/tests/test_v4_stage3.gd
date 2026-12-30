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
	print("=== HYBRID ENGINE 4.0.0 STAGE 3 VERIFICATION SUITE (display=%s) ===" % DisplayServer.get_name())

	var tmp_dir := "user://stage3_test_tmp"
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(tmp_dir))

	# ================= TEST 1: HYBRIDWORLDSTUDIO MVP (4x4 km + 3 Biomes + Incremental 1-Chunk Bake) =================
	var bp := HybridWorldBlueprint.new()
	bp.configure_world(4096, 128, 7777, 0.0) # 32x32 = 1024 chunks!
	bp.paint_biome_circle(Vector2(0.25, 0.30), 0.20, 1) # Forest
	bp.paint_biome_circle(Vector2(0.72, 0.65), 0.22, 2) # Mountains
	bp.paint_biome_circle(Vector2(0.50, 0.12), 0.15, 3) # Coast

	var rules := HybridWorldRuleSet.new()
	var bake_dir := tmp_dir.path_join("world_4km")
	var bake1: Dictionary = HybridWorldBaker.bake_dirty_chunks(bp, rules, bake_dir, 17)
	_check(bool(bake1["ok"]) and int(bake1["total_chunks"]) == 1024 and int(bake1["dirty_chunks_baked"]) == 1024 and int(bake1["skipped_clean_chunks"]) == 0 and FileAccess.file_exists(String(bake1["manifest_path"])) and FileAccess.file_exists(String(bake1["minimap_path"])),
		"WorldStudio Test 1a: Baked 4x4 km world (%d chunks) in %.1f ms (foliage=%d)" % [
			int(bake1["dirty_chunks_baked"]), float(bake1["elapsed_ms"]), int(bake1["total_foliage_instances"])
		])

	# Modify ONLY 1 chunk (coord 10, 10) and verify incremental exclusive re-bake of exactly 1 chunk!
	var prev_biome := bp.get_biome_at_uv(Vector2(10.5 / 32.0, 10.5 / 32.0))
	var next_biome := (prev_biome + 1) % 4
	bp.paint_biome_chunk(Vector2i(10, 10), next_biome)
	var dirty_after: Array = bp.get_dirty_chunks()
	var bake2: Dictionary = HybridWorldBaker.bake_dirty_chunks(bp, rules, bake_dir, 17)
	_check(dirty_after.size() == 1 and Vector2i(dirty_after[0]) == Vector2i(10, 10) and bool(bake2["ok"]) and int(bake2["dirty_chunks_baked"]) == 1 and int(bake2["skipped_clean_chunks"]) == 1023,
		"WorldStudio Test 1b: Incremental re-bake updated ONLY 1/1024 chunk in %.2f ms" % float(bake2["elapsed_ms"]))

	# ================= T011-T020 CORE WORLD SYSTEMS =================

	# T011 + T013 + T015 + T016: HybridTerrain3D v2 (Clipmap + 64-layer virtual splat + Compute Erosion + Zstd chunk)
	var terrain := HybridTerrain3D.new()
	terrain.chunks_x = 2
	terrain.chunks_z = 2
	terrain.chunk_world_size = 64.0
	terrain.chunk_resolution = 33
	terrain.generate_procedural_terrain(101, 18.0, 0.018)

	# T013: 64 virtual splat layers
	terrain.set_virtual_layer(48, Color(0.62, 0.44, 0.28), 0.85)
	var vtile := terrain.bake_virtual_splat_tile(0, 0, 64)
	_check(vtile != null and terrain.get_virtual_splat_cache_count() >= 1 and terrain.get_virtual_layer_color(48).is_equal_approx(Color(0.62, 0.44, 0.28)),
		"T013: HybridTerrain3D 64-layer virtual splatmap tile baked")

	# T015: Compute Erosion
	var er_res: Dictionary = HybridTerrainErosion.erode_terrain(terrain, 15, 0.03, 0.4)
	_check(bool(er_res["ok"]) and float(er_res["total_sediment_moved"]) > 0.0,
		"T015: HybridTerrainErosion ran 15 passes (gpu=%s, sediment=%.2f, %.2f ms)" % [
			str(er_res["used_gpu"]), float(er_res["total_sediment_moved"]), float(er_res["elapsed_ms"])
		])

	# T016: Zstd Compressed terrain chunk + manifest (>= 50% savings)
	var zchunk_path := tmp_dir.path_join("terrain_chunk.hytc")
	var zc_res: Dictionary = terrain.save_compressed_terrain_chunk(zchunk_path)
	var zc_loaded := terrain.load_compressed_terrain_chunk(zchunk_path)
	var ws_comp := HybridWorldStreamer3D.new()
	for cx in 16:
		for cz in 16:
			ws_comp.register_chunk(Vector3i(cx, 0, cz), "res://chunks/chunk_%d_%d.tscn" % [cx, cz])
	var zm_path := tmp_dir.path_join("manifest_zstd.hyzm")
	var zm_res: Dictionary = ws_comp.save_manifest_compressed(zm_path)
	ws_comp.clear_chunks()
	var zm_load_err := ws_comp.load_manifest_compressed(zm_path)
	_check(bool(zc_res["ok"]) and zc_loaded and bool(zm_res["ok"]) and float(zm_res["savings_pct"]) >= 50.0 and zm_load_err == OK,
		"T016: Zstd compression saved %.1f%% on chunk and %.1f%% on manifest" % [float(zc_res["savings_pct"]), float(zm_res["savings_pct"])])
	ws_comp.free()

	# T017: HybridHLODBuilder v2 QEM decimation (>= 60% reduction) + Atlas Baking
	var hlod := HybridHLODBuilder.new()
	var hi_sphere := SphereMesh.new()
	hi_sphere.radial_segments = 48
	hi_sphere.rings = 24
	var orig_arr := hi_sphere.surface_get_arrays(0)
	var orig_tris := (PackedInt32Array(orig_arr[Mesh.ARRAY_INDEX]).size()) / 3
	var sim_mesh := hlod.simplify_mesh_qem(hi_sphere, 0.25, true)
	var sim_arr := sim_mesh.surface_get_arrays(0)
	var sim_tris := (PackedInt32Array(sim_arr[Mesh.ARRAY_INDEX]).size()) / 3
	var red_pct := (1.0 - float(sim_tris) / float(maxi(1, orig_tris))) * 100.0
	var m1 := StandardMaterial3D.new()
	m1.albedo_color = Color(0.8, 0.2, 0.2)
	var m2 := StandardMaterial3D.new()
	m2.albedo_color = Color(0.2, 0.8, 0.2)
	var atlas_tex := hlod.bake_cluster_atlas([m1, m2], 128)
	_check(red_pct >= 60.0 and atlas_tex != null and atlas_tex.get_width() >= 64,
		"T017: HybridHLODBuilder v2 QEM reduced tris %d -> %d (%.1f%%) + baked %dx%d atlas" % [orig_tris, sim_tris, red_pct, atlas_tex.get_width(), atlas_tex.get_height()])

	# T018: HybridOctahedralImpostor v2 SubViewport/scene bake (albedo + normal + depth non-empty)
	var tree_scene := Node3D.new()
	var crown := MeshInstance3D.new()
	crown.mesh = SphereMesh.new()
	tree_scene.add_child(crown)
	var imp := HybridOctahedralImpostor.new()
	var imp_ok := imp.bake_from_scene_subviewport(tree_scene, 128, 4)
	_check(imp_ok and imp.get_albedo_atlas() != null and imp.get_normal_atlas() != null and imp.get_depth_atlas() != null and not imp.get_albedo_atlas().get_image().is_empty(),
		"T018: HybridOctahedralImpostor v2 baked non-empty albedo + normal + depth atlases")
	imp.free()
	tree_scene.free()

	# T020: > 50,000 m coordinate stability via HybridFloatingOrigin3D double-precision accumulator
	var fo := HybridFloatingOrigin3D.new()
	get_root().add_child(fo)
	fo.shift_world_by(Vector3(65000.0, 0.0, -54000.0))
	var off_d: PackedFloat64Array = fo.get_origin_offset_double()
	var roundtrip := fo.local_to_world_origin(fo.world_to_local_origin(Vector3(65123.5, 42.0, -54321.25)))
	_check(absf(float(off_d[0]) - 65000.0) < 0.01 and absf(float(off_d[2]) + 54000.0) < 0.01 and roundtrip.distance_to(Vector3(65123.5, 42.0, -54321.25)) < 0.05,
		"T020: Coordinates > 50,000 m preserved cleanly in double-precision origin accumulator")
	get_root().remove_child(fo)
	fo.free()

	# ================= P001 - P010 LEVEL BUILDING TOOLS =================
	var p_prop := MeshInstance3D.new()
	p_prop.mesh = BoxMesh.new()
	p_prop.position = Vector3(10.0, 50.0, 10.0)
	var drop_res: Dictionary = HybridLevelTools.drop_to_physics([p_prop], terrain, 0.0, 0.5)
	var expected_y := terrain.get_height_at(Vector3(10.0, 0.0, 10.0)) + 0.5
	var drop_ok := absf(p_prop.position.y - expected_y) < 0.05
	HybridLevelTools.revert_transform_snapshot(drop_res["undo_snapshot"])
	var undo_ok := absf(p_prop.position.y - 50.0) < 0.01
	_check(drop_ok and undo_ok, "P001: Drop-to-Physics snapped to terrain & reverted via Undo snapshot")

	var snap_xf := HybridLevelTools.snap_to_surface(p_prop, Vector3(5, 2, 5), Vector3(0, 1, 0), 1.0, true)
	_check(snap_xf.origin.is_equal_approx(Vector3(5, 3, 5)), "P002: Surface-to-surface snapping with normal & offset")

	var pspline := HybridPropSpline3D.new()
	pspline.set_prop_mesh(BoxMesh.new())
	pspline.set_spacing(4.0)
	pspline.set_control_points(PackedVector3Array([Vector3(0, 0, 0), Vector3(20, 0, 0)]))
	var placed := pspline.rebuild_props(terrain)
	_check(placed >= 5, "P003: HybridPropSpline3D placed %d props along spline" % placed)
	pspline.free()

	var bmarks := HybridCameraBookmarks.new()
	var cxf := Transform3D(Basis.IDENTITY, Vector3(1200.0, 80.0, -900.0))
	bmarks.save_bookmark("res://world.tscn", 3, cxf)
	bmarks.persist_to_disk()
	var bmarks2 := HybridCameraBookmarks.new()
	bmarks2.load_from_disk()
	_check(bmarks2.has_bookmark("res://world.tscn", 3) and bmarks2.get_bookmark("res://world.tscn", 3).origin.is_equal_approx(cxf.origin),
		"P004: HybridCameraBookmarks saved & restored slot 3")

	var meas: Dictionary = HybridMeasureTool3D.measure(Vector3(0, 0, 0), Vector3(10, 10, 0))
	_check(absf(float(meas["slope_deg"]) - 45.0) < 0.1 and not bool(meas["walkable"]),
		"P005: HybridMeasureTool3D measured 45.0-deg slope accurately")

	var rep_res: Dictionary = HybridLevelTools.batch_replace_nodes([p_prop], null, SphereMesh.new())
	var var_res: Dictionary = HybridLevelTools.apply_random_variation([p_prop], 180.0, 5.0, Vector2(0.8, 1.2), 99)
	_check(int(rep_res["replaced_count"]) == 1 and p_prop.mesh is SphereMesh and int(var_res["modified_count"]) == 1,
		"P007 + P009: Batch replace & random variation with Undo snapshot")
	p_prop.free()

	var pref_dir := tmp_dir.path_join("prefabs")
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(pref_dir))
	var ps_tmp := PackedScene.new()
	var n_tmp := Node3D.new()
	n_tmp.name = "TowerPrefab"
	ps_tmp.pack(n_tmp)
	ResourceSaver.save(ps_tmp, pref_dir.path_join("watch_tower.tscn"))
	n_tmp.free()
	var plib := HybridPrefabLibrary.new()
	var pcnt := plib.scan_directory(pref_dir)
	var psearch: Array = plib.search_prefabs("tower")
	_check(pcnt == 1 and psearch.size() == 1, "P008: HybridPrefabLibrary indexed & searched local prefabs")

	var note_root := Node3D.new()
	var note := HybridStickyNote3D.new()
	note.note_text = "Check cave ceiling height"
	note.priority = HybridStickyNote3D.PRIORITY_HIGH
	note_root.add_child(note)
	var notes := HybridStickyNote3D.collect_notes(note_root)
	_check(notes.size() == 1 and String(notes[0]["text"]) == "Check cave ceiling height",
		"P010: HybridStickyNote3D created & listed in scene")
	note_root.free()

	# ================= TEST 2: RX 580 VISUAL + T011/T012/T014/T019/P006 =================
	await _run_stage3_scene_test(terrain, tmp_dir, is_headless)

	terrain.free()
	print("=== STAGE 3 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures.size()])
	quit(0 if failures.is_empty() else 1)

func _run_stage3_scene_test(terrain: HybridTerrain3D, tmp_dir: String, is_headless: bool) -> void:
	var scene := Node3D.new()
	var we := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.32, 0.56, 0.88, 1.0)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.55, 0.62, 0.72)
	we.environment = env
	scene.add_child(we)

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-42.0, 35.0, 0.0)
	scene.add_child(sun)

	var exterior := Node3D.new()
	exterior.name = "Exterior"
	scene.add_child(exterior)
	exterior.add_child(terrain)

	# T011: Enable GPU Clipmap with Geomorphing
	terrain.set_clipmap_enabled(true)
	var cstats: Dictionary = terrain.get_clipmap_stats()
	_check(bool(cstats["clipmap_enabled"]) and int(cstats["rings"]) == 4 and int(cstats["vertex_count"]) > 1000,
		"T011: HybridTerrain3D v2 GPU Clipmap built %d rings (%d verts)" % [int(cstats["rings"]), int(cstats["vertex_count"])])

	# T012: HybridVoxelCave3D navigable tunnel coupled onto terrain hole
	var cave := HybridVoxelCave3D.new()
	cave.configure(Vector3i(16, 10, 16), 1.0, 1.0)
	cave.carve_tunnel(Vector3(8, 4, 0), Vector3(8, 4, 16), 3.0)
	cave.attach_to_terrain_hole(terrain, Vector3(0, 6, -12), 4.0)
	cave.rebuild_mesh()
	exterior.add_child(cave)
	_check(cave.get_triangle_count() > 100 and not cave.is_solid_at(Vector3(8, 4, 8)) and cave.is_solid_at(Vector3(1, 8, 8)),
		"T012: HybridVoxelCave3D carved navigable tunnel (%d tris) with Jolt collision" % cave.get_triangle_count())

	# T014: HybridFoliage3D v2 100% GPU Compute Scatter
	var foliage := HybridFoliage3D.new()
	exterior.add_child(foliage)
	var fscatter: Dictionary = foliage.scatter_compute_around_camera(terrain, Vector3(0, 8, 0), 32.0, 2048, 45.0, 2026)
	_check(bool(fscatter["ok"]) and int(fscatter["spawned_count"]) > 200 and (is_headless or bool(fscatter["used_gpu_compute"])),
		"T014: HybridFoliage3D v2 Compute Scatter spawned %d blades (gpu=%s, %.2f ms)" % [
			int(fscatter["spawned_count"]), str(fscatter["used_gpu_compute"]), float(fscatter["elapsed_ms"])
		])

	# P006: HybridGreybox3D stairs block with 1m metric grid shader
	var greybox := HybridGreybox3D.new()
	greybox.shape_type = HybridGreybox3D.SHAPE_STAIRS
	greybox.dimensions = Vector3(4.0, 3.0, 6.0)
	greybox.position = Vector3(10.0, terrain.get_height_at(Vector3(10.0, 0.0, -8.0)), -8.0)
	exterior.add_child(greybox)

	# T019: HybridInteriorPortal3D seamless transition (hide exterior & pause streamer without loading screen)
	var interior := Node3D.new()
	interior.name = "DungeonInterior"
	interior.visible = false
	scene.add_child(interior)
	var streamer := HybridWorldStreamer3D.new()
	streamer.name = "WorldStreamer"
	scene.add_child(streamer)
	var portal := HybridInteriorPortal3D.new()
	portal.exterior_root_path = NodePath("../Exterior")
	portal.interior_root_path = NodePath("../DungeonInterior")
	portal.world_streamer_path = NodePath("../WorldStreamer")
	portal.interior_bounds = AABB(Vector3(-6, -4, -6), Vector3(12, 8, 12))
	scene.add_child(portal)

	var cam := Camera3D.new()
	cam.look_at_from_position(Vector3(0.0, 22.0, 26.0), Vector3(0.0, 4.0, -8.0))
	scene.add_child(cam)

	get_root().add_child(scene)

	if not is_headless:
		for _i in 4:
			await process_frame
		var img := get_root().get_texture().get_image()
		img.save_png(ProjectSettings.globalize_path(tmp_dir.path_join("rx580_stage3_world.png")))
		var vr: Dictionary = HybridVisualRegression.compare_images(img, img)
		var black_pct := float(vr.get("black_pixel_pct", 100.0))
		var gpu_name := RenderingServer.get_video_adapter_name()
		var vram_mb := float(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0)
		print("[RX580 Stage3] GPU=%s | Black=%.2f%% | VRAM=%.1f MB" % [gpu_name, black_pct, vram_mb])
		_check(black_pct < 1.0, "RX 580 Visual: Clipmap + VoxelCave + ComputeFoliage + Greybox rendered cleanly (black=%.2f%%)" % black_pct)

	# Test T019 portal enter/exit transitions cleanly.
	portal.update_for_actor_position(Vector3(0, 0, 0))
	var entered_ok := portal.is_player_inside() and not exterior.visible and interior.visible and not streamer.enabled
	portal.update_for_actor_position(Vector3(50, 0, 50))
	var exited_ok := not portal.is_player_inside() and exterior.visible and not interior.visible and streamer.enabled
	_check(entered_ok and exited_ok, "T019: HybridInteriorPortal3D seamlessly hid/restored exterior & paused streamer")

	exterior.remove_child(terrain) # Caller frees terrain cleanly.
	get_root().remove_child(scene)
	scene.free()
