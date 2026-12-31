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
	print("=== HYBRID ENGINE 4.0.0 STAGE 4 VERIFICATION SUITE (display=%s) ===" % DisplayServer.get_name())

	var tmp_dir := "user://stage4_test_tmp"
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(tmp_dir))

	# ================= TEST 1: HYBRIDWORLDSTUDIO FULL (STAMPS, RIVERS, ROADS, SETTLEMENTS, PROTECTED MANUAL DELTA) =================
	var bp := HybridWorldBlueprint.new()
	bp.configure_world(4096, 128, 9001, 0.0)
	bp.paint_biome_circle(Vector2(0.30, 0.35), 0.22, 1) # Forest
	bp.paint_biome_circle(Vector2(0.70, 0.60), 0.20, 2) # Mountains
	bp.paint_biome_circle(Vector2(0.50, 0.15), 0.14, 3) # Coast
	bp.erosion_enabled = true
	bp.erosion_iterations = 6

	var rules := HybridWorldRuleSet.new()

	# Baseline height at (0, 0) BEFORE placing Volcan stamp.
	var base_h_origin := HybridWorldBaker.sample_world_height(bp, rules, 0.0, 0.0)

	# Add 2 non-destructive terrain stamps: Volcan at (0, 0) + Meseta at (180, -120).
	var volcano := HybridTerrainStamp.create_preset("Volcan", Vector2(0.0, 0.0), 80.0, 38.0)
	var meseta := HybridTerrainStamp.create_preset("Meseta", Vector2(180.0, -120.0), 90.0, 24.0)
	bp.add_terrain_stamp(volcano)
	bp.add_terrain_stamp(meseta)
	var h_with_volcano := HybridWorldBaker.sample_world_height(bp, rules, 0.0, 0.0)

	# Add 1 River with steep waterfall drop (> 30 deg) + calm lake at end.
	var river_pts := PackedVector3Array([
		Vector3(-45.0, 18.0, -35.0),
		Vector3(-25.0, 17.0, -20.0),
		Vector3(-18.0, 4.0, -12.0), # Steep drop -> auto waterfall!
		Vector3(-10.0, 3.0, 22.0),
	])
	bp.add_river_spline(&"crystal_river", river_pts, 8.0, 2.5, 28.0, true, 16.0)
	var wfalls := bp.detect_waterfalls()

	# Add 1 Road with strict foliage exclusion.
	var road_pts := PackedVector3Array([
		Vector3(-55.0, 8.0, 18.0),
		Vector3(0.0, 8.0, 18.0),
		Vector3(55.0, 8.0, 18.0),
	])
	bp.add_road_spline(&"kings_road", road_pts, 8.0, 4.0, true)

	# Add 1 Settlement Stamp (Village) auto-connected to the nearest road!
	var village := HybridSettlementStamp.new()
	village.settlement_name = "Aldea Sol"
	village.settlement_type = HybridSettlementStamp.SETTLEMENT_VILLAGE
	village.world_position_xz = Vector2(26.0, -16.0)
	village.terrace_radius = 20.0
	village.talus_width = 10.0
	village.target_elevation = 8.0
	village.auto_connect_road = true
	village.building_count = 5
	bp.add_settlement_stamp(village)

	# Add Layer 6 Protected Manual Sculpt Edit at (400, 400).
	var h_manual_before := HybridWorldBaker.sample_world_height(bp, rules, 400.0, 400.0)
	bp.get_manual_delta().add_sculpt_delta(Vector2(400.0, 400.0), 15.0, 12.5)
	bp.get_manual_delta().add_manual_prop(&"hero_statue", "res://props/statue.tscn", Transform3D.IDENTITY)
	var h_manual_after := HybridWorldBaker.sample_world_height(bp, rules, 400.0, 400.0)

	# Bake 4x4 km world!
	var bake_dir := tmp_dir.path_join("world_stage4_4km")
	var bake1: Dictionary = HybridWorldBaker.bake_dirty_chunks(bp, rules, bake_dir, 17)

	# Move Volcan stamp away from (0, 0) -> (600, 600): original terrain at (0,0) must restore cleanly AND manual edit at (400,400) must stay intact!
	volcano.world_position_xz = Vector2(600.0, 600.0)
	var h_origin_restored := HybridWorldBaker.sample_world_height(bp, rules, 0.0, 0.0)
	var h_manual_preserved := HybridWorldBaker.sample_world_height(bp, rules, 400.0, 400.0)
	var dirty_after_move: Array = bp.get_dirty_chunks()
	var bake2: Dictionary = HybridWorldBaker.bake_dirty_chunks(bp, rules, bake_dir, 17)

	_check(HybridTerrainStamp.get_preset_names().size() == 8 and h_with_volcano > base_h_origin + 10.0 and absf(h_origin_restored - base_h_origin) < 0.05,
		"WorldStudio Test 1a: 8 stamp presets + moving Volcan restored original terrain (%.2f -> %.2f -> %.2f)" % [base_h_origin, h_with_volcano, h_origin_restored])
	_check(wfalls.size() >= 1 and bp.get_road_count() == 2 and bp.is_point_on_road(Vector2(0.0, 18.0)) and not bp.is_point_on_road(Vector2(0.0, 45.0)),
		"WorldStudio Test 1b: Auto-waterfall detected (%d), settlement linked road (roads=%d), road exclusion mask active" % [wfalls.size(), bp.get_road_count()])
	_check(absf(h_manual_after - (h_manual_before + 12.5)) < 0.05 and absf(h_manual_preserved - h_manual_after) < 0.05 and bp.get_manual_delta().get_manual_prop_count() == 1,
		"WorldStudio Test 1c: Layer 6 Manual Delta protected across stamp move & rebuild")
	_check(bool(bake1["ok"]) and bool(bake2["ok"]) and dirty_after_move.size() > 0 and dirty_after_move.size() < 64 and int(bake2["dirty_chunks_baked"]) == dirty_after_move.size(),
		"WorldStudio Test 1d: 4x4 km baked (%d chunks in %.1f ms), stamp move re-baked ONLY %d dirty chunks in %.1f ms" % [
			int(bake1["dirty_chunks_baked"]), float(bake1["elapsed_ms"]), int(bake2["dirty_chunks_baked"]), float(bake2["elapsed_ms"])
		])

	# P063: Team Chunk Lock Manager
	var locks := HybridChunkLockManager.new()
	var lock_path := tmp_dir.path_join(".hybrid_chunk_locks.json")
	var l1 := locks.lock_chunk(Vector2i(12, 8), "Marcel", "Sculpting village")
	var l2_conflict := locks.lock_chunk(Vector2i(12, 8), "Alex", "Conflict test")
	locks.save_locks(lock_path)
	var locks2 := HybridChunkLockManager.new()
	locks2.load_locks(lock_path)
	_check(l1 and not l2_conflict and locks2.get_lock_owner(Vector2i(12, 8)) == "Marcel",
		"P063: HybridChunkLockManager enforces team locks & persists .hybrid_chunk_locks.json")

	# ================= TEST 2: VISUAL RX 580 (River + Waterfall + Calm Lake + Village + Road + 0 Trees on Road) =================
	await _run_world_visual_test(bp, rules, tmp_dir, is_headless)

	# ================= TEST 3: DEVEX (P011-P020 & P061-P070) =================
	# P011: 1-Click Node Conversion
	var conv_parent := Node3D.new()
	var src_mesh := MeshInstance3D.new()
	src_mesh.name = "Crate"
	src_mesh.mesh = BoxMesh.new()
	src_mesh.position = Vector3(3, 1, 2)
	conv_parent.add_child(src_mesh)
	var conv_node := HybridEditorProductivity.convert_node_to_hybrid(src_mesh, "HybridDestructible3D")
	_check(conv_node != null and conv_node.get_class() == "HybridDestructible3D" and (conv_node as Node3D).position.is_equal_approx(Vector3(3, 1, 2)),
		"P011: 1-click converted MeshInstance3D to HybridDestructible3D preserving transform & mesh")
	conv_parent.free()

	# P012 + P013 + P061 + P064 + P065 + P066 + P067 + P070: Synthetic project directory tests
	var mini_proj := tmp_dir.path_join("devex_proj")
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(mini_proj))
	var f_pg := FileAccess.open(mini_proj.path_join("project.godot"), FileAccess.WRITE)
	f_pg.store_string("config_version=5\n[application]\nconfig/name=\"DevEx\"\nconfig/icon=\"res://icon.png\"\n[display]\nwindow/size/viewport_width=1280\nwindow/size/viewport_height=720\n")
	f_pg.close()
	var f_icon := FileAccess.open(mini_proj.path_join("icon.png"), FileAccess.WRITE)
	f_icon.store_string("FAKE_PNG_DATA_UNIQUE_01")
	f_icon.close()
	var f_gd := FileAccess.open(mini_proj.path_join("main.gd"), FileAccess.WRITE)
	f_gd.store_string("extends Node\nvar icon = \"res://icon.png\"\nvar msg = tr(\"UI_PLAY_START\")\nvar sword = \"ITEM_OLD_SWORD\"\n")
	f_gd.close()
	var f_dup := FileAccess.open(mini_proj.path_join("orphan_copy.png"), FileAccess.WRITE)
	f_dup.store_string("FAKE_PNG_DATA_UNIQUE_01") # Exact duplicate + unreferenced orphan!
	f_dup.close()
	var f_quest := FileAccess.open(mini_proj.path_join("quests.json"), FileAccess.WRITE)
	f_quest.store_string("{\"title\": \"Save the Village\"}\n")
	f_quest.close()

	var usages := HybridEditorProductivity.find_usages(mini_proj, "ITEM_OLD_SWORD")
	var ren_dry: Dictionary = HybridEditorProductivity.safe_global_rename(mini_proj, "ITEM_OLD_SWORD", "ITEM_NEW_BLADE", true)
	var ren_real: Dictionary = HybridEditorProductivity.safe_global_rename(mini_proj, "ITEM_OLD_SWORD", "ITEM_NEW_BLADE", false)
	var usages_after := HybridEditorProductivity.find_usages(mini_proj, "ITEM_NEW_BLADE")
	_check(usages.size() == 1 and int(ren_dry["replacement_count"]) == 1 and bool(ren_real["ok"]) and usages_after.size() == 1,
		"P012 + P013: Global Find Usages & Safe Global Rename (dry-run + apply)")

	# P014: HybridNodePresetStore
	var sky_node := HybridSkyWeather3D.new()
	sky_node.set(&"time_of_day", 17.5)
	var pdir := tmp_dir.path_join("presets")
	var psave := HybridNodePresetStore.save_node_preset(sky_node, "SunsetPreset", pdir)
	sky_node.set(&"time_of_day", 6.0)
	var pload := HybridNodePresetStore.load_node_preset(sky_node, "SunsetPreset", pdir)
	_check(psave == OK and pload and absf(float(sky_node.get(&"time_of_day")) - 17.5) < 0.01,
		"P014: HybridNodePresetStore saved & restored HybridSkyWeather3D preset")
	sky_node.free()

	# P015 + P016 + P017 + P018 + P019 + P020
	var empty_portal := HybridInteriorPortal3D.new()
	var pwarns := HybridEditorProductivity.validate_hybrid_node(empty_portal)
	empty_portal.free()
	var ra := StandardMaterial3D.new()
	ra.roughness = 0.2
	var rb := StandardMaterial3D.new()
	rb.roughness = 0.9
	var diffs := HybridEditorProductivity.diff_resources(ra, rb)
	HybridEditorProductivity.copy_resource_property(ra, rb, &"roughness")
	var bedit := HybridEditorProductivity.batch_edit_resources([ra, rb], {"metallic": 0.5})
	var tpls := HybridEditorProductivity.install_script_templates(tmp_dir.path_join("script_templates"))
	HybridEditorProductivity.push_recent_command("Play Here")
	HybridEditorProductivity.pin_favorite("res://main.tscn")
	_check(pwarns.size() >= 1 and diffs.size() >= 1 and absf(rb.roughness - 0.2) < 0.01 and bedit == 2 and tpls.size() == 4 and HybridEditorProductivity.get_last_command() == "Play Here" and HybridEditorProductivity.get_favorites().has("res://main.tscn"),
		"P015-P020: Inspector warnings, resource diff/copy, batch edit, 4 script templates, recent history & favorites")

	# P061 + P067 + P070: HybridProjectCleaner (orphan + SHA-256 duplicate + .hybrid_trash/ restore + broken links + disk map)
	var clean_scan: Dictionary = HybridProjectCleaner.scan_project(mini_proj)
	var moved_res: Dictionary = HybridProjectCleaner.move_to_trash(mini_proj, PackedStringArray(["orphan_copy.png"]))
	var restored_ok := HybridProjectCleaner.restore_from_trash(mini_proj, "orphan_copy.png")
	var links_res: Dictionary = HybridProjectCleaner.validate_broken_links(mini_proj)
	var disk_res: Dictionary = HybridProjectCleaner.analyze_disk_usage(mini_proj)
	_check(int(clean_scan["orphan_count"]) >= 1 and int(clean_scan["duplicate_group_count"]) >= 1 and int(moved_res["moved_count"]) == 1 and restored_ok and bool(links_res["ok"]) and int(disk_res["total_bytes"]) > 0,
		"P061 + P067 + P070: HybridProjectCleaner detected orphans/SHA-256 duplicates, trashed/restored safely, validated links & disk usage")

	# P064: HybridPackageIO (.hybridpkg round-trip)
	var pkg_path := tmp_dir.path_join("starter_pack.hybridpkg")
	var exp_res: Dictionary = HybridPackageIO.export_package(pkg_path, PackedStringArray(["main.gd", "icon.png"]), mini_proj, {"author": "HybridStudio"})
	var imp_dir := tmp_dir.path_join("imported_pkg")
	var imp_res: Dictionary = HybridPackageIO.import_package(pkg_path, imp_dir)
	_check(bool(exp_res["ok"]) and bool(imp_res["ok"]) and int(imp_res["extracted_count"]) == 2 and FileAccess.file_exists(imp_dir.path_join("main.gd")),
		"P064: HybridPackageIO exported & re-imported .hybridpkg (%d files)" % int(imp_res["extracted_count"]))

	# P065: HybridDoctor Pre-Release Checklist
	var pre_rel: Dictionary = HybridDoctor.audit_pre_release(mini_proj)
	_check(bool(pre_rel["ready_for_release"]) and int(pre_rel["failed_count"]) == 0,
		"P065: HybridDoctor Pre-Release Checklist passed cleanly")

	# P066: HybridTranslationSync CSV round-trip
	var csv_path := tmp_dir.path_join("translations.csv")
	var t_exp: Dictionary = HybridTranslationSync.export_translations_csv(mini_proj, csv_path, PackedStringArray(["en", "es", "fr"]))
	var t_imp: Dictionary = HybridTranslationSync.import_translations_csv(csv_path)
	_check(bool(t_exp["ok"]) and int(t_exp["key_count"]) >= 2 and bool(t_imp["ok"]) and int(t_imp["row_count"]) >= 2,
		"P066: HybridTranslationSync exported & re-imported %d localization keys" % int(t_imp["row_count"]))

	# P062 + P069: HybridSimpleGit status + auto changelog on actual Godot repo
	var git_st: Dictionary = HybridSimpleGit.get_status("C:/HYBRID-ENGINE-DEV/Source/Godot")
	var chlog: Dictionary = HybridSimpleGit.generate_changelog("C:/HYBRID-ENGINE-DEV/Source/Godot", tmp_dir.path_join("CHANGELOG_AUTO.md"), 5)
	_check(bool(git_st["ok"]) and bool(chlog["ok"]) and int(chlog["line_count"]) >= 3,
		"P062 + P069: HybridSimpleGit status & CHANGELOG_AUTO.md generated (%d commits)" % int(chlog["line_count"]))

	# P068: HybridPromoCapture (hides HUD cleanly & writes PNG)
	var fake_hud := CanvasLayer.new()
	var promo_res: Dictionary = HybridPromoCapture.capture_promo_png(get_root(), tmp_dir.path_join("promo_2k.png"), Vector2i(640, 360), [fake_hud])
	_check(bool(promo_res["ok"]) and fake_hud.visible and FileAccess.file_exists(String(promo_res["path"])),
		"P068: HybridPromoCapture hid/restored HUD and wrote clean promo PNG")
	fake_hud.free()

	print("=== STAGE 4 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures.size()])
	quit(0 if failures.is_empty() else 1)

func _run_world_visual_test(bp: HybridWorldBlueprint, rules: HybridWorldRuleSet, tmp_dir: String, is_headless: bool) -> void:
	var preview := HybridWorldBaker.build_world_preview_scene(bp, rules, Vector2(0.0, 0.0), 128.0)
	var foliage_on_roads := int(preview.get_meta(&"foliage_on_roads", -1))
	var foliage_placed := int(preview.get_meta(&"foliage_placed", 0))
	_check(preview != null and foliage_placed > 100 and foliage_on_roads == 0,
		"WorldStudio Preview: Built terrain + river + waterfall + lake + road + village (%d foliage, 0 on road)" % foliage_placed)

	var we := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.36, 0.62, 0.92, 1.0)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.58, 0.64, 0.74)
	we.environment = env
	preview.add_child(we)

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-40.0, 35.0, 0.0)
	preview.add_child(sun)

	var cam := Camera3D.new()
	cam.look_at_from_position(Vector3(0.0, 42.0, 58.0), Vector3(0.0, 6.0, -4.0))
	preview.add_child(cam)

	get_root().add_child(preview)
	if not is_headless:
		for _i in 4:
			await process_frame
		var img := get_root().get_texture().get_image()
		img.save_png(ProjectSettings.globalize_path(tmp_dir.path_join("rx580_stage4_worldstudio.png")))
		var vr: Dictionary = HybridVisualRegression.compare_images(img, img)
		var black_pct := float(vr.get("black_pixel_pct", 100.0))
		var sat_pct := float(vr.get("saturated_pixel_pct", 100.0))
		var gpu_name := RenderingServer.get_video_adapter_name()
		var vram_mb := float(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0)
		print("[RX580 Stage4] GPU=%s | Black=%.2f%% | SaturatedWhite=%.2f%% | VRAM=%.1f MB" % [gpu_name, black_pct, sat_pct, vram_mb])
		_check(black_pct < 1.0 and sat_pct < 5.0,
			"RX 580 Visual: River + Waterfall + Calm Lake + Road + Village rendered cleanly (black=%.2f%%, white=%.2f%%)" % [black_pct, sat_pct])

	get_root().remove_child(preview)
	preview.free()
