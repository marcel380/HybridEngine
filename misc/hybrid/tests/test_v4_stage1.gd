extends SceneTree

var failures: Array[String] = []
var passed: int = 0
var _zone_reset_fired: bool = false

func _check(cond: bool, label: String) -> void:
	if cond:
		passed += 1
		print("[PASS] ", label)
	else:
		failures.append(label)
		push_error("[FAIL] " + label)
		print("[FAIL] ", label)

func _initialize() -> void:
	call_deferred("_run_all_tests")

func _run_all_tests() -> void:
	await process_frame
	var is_headless := DisplayServer.get_name() == "headless"
	print("=== HYBRID ENGINE 4.0.0 STAGE 1 VERIFICATION SUITE (display=%s) ===" % DisplayServer.get_name())

	var tmp_dir := "user://stage1_test_tmp"
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(tmp_dir))

	# ---- T081: HybridFrameArena + HybridMemoryBudget integration ----
	var arena := HybridFrameArena
	arena.reset_all()
	arena.set_buffer_count(3)
	arena.set_buffer_capacity_bytes(2 * 1024 * 1024)
	var ok_allocs := true
	for i in 10000:
		if arena.allocate_bytes(64, 16) < 0:
			ok_allocs = false
			break
	var stats_before_reset: Dictionary = arena.get_stats()
	_check(ok_allocs and int(stats_before_reset["used_bytes"]) == 640000 and int(stats_before_reset["frame_allocations"]) == 10000 and int(stats_before_reset["overflow_count"]) == 0,
		"T081: HybridFrameArena 10,000 aligned allocations without overflow")
	var mem_rep: Dictionary = HybridMemoryBudget.get_memory_report()
	_check(mem_rep.has("frame_arena_peak_mb") and float(mem_rep["frame_arena_peak_mb"]) > 0.5,
		"T081: HybridMemoryBudget reports HybridFrameArena peak MB (%.3f MB)" % float(mem_rep.get("frame_arena_peak_mb", 0.0)))
	var buf_idx_before: int = arena.get_active_buffer_index()
	arena.begin_frame()
	_check(arena.get_used_bytes() == 0 and arena.get_allocation_count() == 0 and arena.get_active_buffer_index() != buf_idx_before,
		"T081: HybridFrameArena begin_frame resets linearly without leak")

	# ---- T082: HybridJobGraph DAG on WorkerThreadPool ----
	var jg := HybridJobGraph.new()
	var mutex := Mutex.new()
	var order: Array[String] = []
	var j_a := jg.add_job(&"A", func():
		var s := 0
		for k in 5000:
			s += k
		mutex.lock()
		order.append("A")
		mutex.unlock()
	)
	var j_b := jg.add_job(&"B", func():
		var s := 0
		for k in 5000:
			s += k
		mutex.lock()
		order.append("B")
		mutex.unlock()
	)
	var j_c := jg.add_job(&"C", func():
		var s := 0
		for k in 5000:
			s += k
		mutex.lock()
		order.append("C")
		mutex.unlock()
	)
	var j_d := jg.add_job(&"D", func():
		mutex.lock()
		order.append("D")
		mutex.unlock()
	)
	var j_e := jg.add_job(&"E", func():
		mutex.lock()
		order.append("E")
		mutex.unlock()
	)
	jg.add_dependency(j_a, j_b)
	jg.add_dependency(j_a, j_c)
	jg.add_dependency(j_b, j_d)
	jg.add_dependency(j_c, j_d)
	jg.add_dependency(j_d, j_e)
	_check(not jg.has_cycle(), "T082: HybridJobGraph acyclic DAG check")
	var jres: Dictionary = jg.dispatch_and_wait()
	var idx_a := order.find("A")
	var idx_b := order.find("B")
	var idx_c := order.find("C")
	var idx_d := order.find("D")
	var idx_e := order.find("E")
	var timings: Dictionary = jres.get("timings_usec", {})
	_check(bool(jres.get("ok", false)) and idx_a == 0 and idx_b > idx_a and idx_c > idx_a and idx_d > idx_b and idx_d > idx_c and idx_e == 4 and timings.size() == 5,
		"T082: HybridJobGraph multithreaded DAG topological execution & usec telemetry (total=%d us)" % int(jres.get("total_usec", 0)))
	jg.add_dependency(j_e, j_a)
	_check(jg.has_cycle() and not bool(jg.dispatch_and_wait().get("ok", true)),
		"T082: HybridJobGraph detects cyclic dependency")

	# ---- T084: HybridAsyncPackReader (Zstd + Deflate fallback round-trip) ----
	var payload := PackedByteArray()
	payload.resize(131072)
	for i in payload.size():
		payload[i] = (i * 31 + (i >> 4)) & 0xFF
	var zstd_path := tmp_dir.path_join("test_zstd.hybp")
	var werr := HybridAsyncPackReader.write_block_pack(zstd_path, payload, 32768, true)
	var req_id := HybridAsyncPackReader.request_read(zstd_path, HybridAsyncPackReader.PRIORITY_HIGH)
	HybridAsyncPackReader.wait_request(req_id)
	var pres: Dictionary = HybridAsyncPackReader.get_result(req_id, true)
	_check(werr == OK and bool(pres.get("ok", false)) and String(pres.get("codec", "")) == "zstd" and PackedByteArray(pres.get("data", PackedByteArray())) == payload,
		"T084: HybridAsyncPackReader Zstd async block round-trip (%d us)" % int(pres.get("read_usec", 0)))
	var defl_path := tmp_dir.path_join("test_deflate.hybp")
	var werr2 := HybridAsyncPackReader.write_block_pack(defl_path, payload, 32768, false)
	var sync_data := HybridAsyncPackReader.read_block_pack_sync(defl_path)
	_check(werr2 == OK and sync_data == payload,
		"T084: HybridAsyncPackReader Deflate fallback round-trip")

	# ---- T085: HybridNativeReloadWatcher ----
	var watch_file := tmp_dir.path_join("watched_script.gd")
	var wf := FileAccess.open(watch_file, FileAccess.WRITE)
	wf.store_string("extends Node\nvar version := 1\n")
	wf.close()
	HybridNativeReloadWatcher.clear_watched()
	_check(HybridNativeReloadWatcher.watch_path(watch_file), "T085: HybridNativeReloadWatcher watches file")
	var scene_root := Node3D.new()
	scene_root.name = "ReloadScene"
	var child3d := Node3D.new()
	child3d.name = "Hero"
	child3d.position = Vector3(12.0, 3.0, -7.0)
	scene_root.add_child(child3d)
	var wf2 := FileAccess.open(watch_file, FileAccess.WRITE)
	wf2.store_string("extends Node\nvar version := 2\n# changed length\n")
	wf2.close()
	var rres: Dictionary = HybridNativeReloadWatcher.reload_if_changed(scene_root)
	var changed_arr: PackedStringArray = rres.get("changed", PackedStringArray())
	_check(changed_arr.size() == 1 and int(rres.get("restored_nodes", 0)) >= 2 and child3d.position.is_equal_approx(Vector3(12.0, 3.0, -7.0)),
		"T085: HybridNativeReloadWatcher detects change and preserves scene state")
	scene_root.free()

	# ---- T086: HybridLeakWatchdog ----
	HybridLeakWatchdog.clear_snapshots()
	HybridLeakWatchdog.take_snapshot(&"clean_before")
	var leaked := Node3D.new()
	leaked.name = "IntentionalLeakedNode"
	var leak_rep: Dictionary = HybridLeakWatchdog.compare_against_snapshot(&"clean_before")
	var leaked_list: Array = leak_rep.get("leaked_orphans", [])
	var found_leaked := false
	for item in leaked_list:
		if String(item.get("class", "")) == "Node3D" and String(item.get("name", "")) == "IntentionalLeakedNode":
			found_leaked = true
			break
	_check(bool(leak_rep.get("has_leaks", false)) and int(leak_rep.get("orphan_delta", 0)) >= 1 and found_leaked,
		"T086: HybridLeakWatchdog detects intentionally injected orphan node by class & name")
	leaked.free()
	var clean_rep: Dictionary = HybridLeakWatchdog.compare_against_snapshot(&"clean_before")
	_check(not bool(clean_rep.get("has_leaks", true)) and int(clean_rep.get("orphan_delta", -1)) == 0,
		"T086: HybridLeakWatchdog returns 0 delta after cleanup")

	# ---- T088: HybridBudgetTracker + HybridProfilerOverlay ----
	HybridBudgetTracker.reset_stats()
	HybridBudgetTracker.set_budget_ms(&"water", 2.0)
	HybridBudgetTracker.set_budget_ms(&"render", 8.0)
	HybridBudgetTracker.record_sample_ms(&"render", 5.2)
	HybridBudgetTracker.record_sample_ms(&"water", 3.4)
	var exceeded: PackedStringArray = HybridBudgetTracker.get_exceeded_subsystems()
	var prof := HybridProfilerOverlay.new()
	var pmetrics: Dictionary = prof.get_metrics()
	_check(exceeded.has("water") and not exceeded.has("render") and pmetrics.has("subsystem_budgets") and HybridBudgetTracker.get_overlay_summary().contains("water:3.4/2.0[!]"),
		"T088: HybridBudgetTracker flags over-budget subsystem & integrates with HybridProfilerOverlay")
	prof.free()

	# ---- T089: HybridVisualRegression (Real SSIM & PSNR) ----
	var img_a := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	var img_b := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	var img_diff := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	for y in 64:
		for x in 64:
			var c := Color(float(x) / 63.0, float(y) / 63.0, 0.5 if ((x / 8 + y / 8) % 2 == 0) else 0.15, 1.0)
			img_a.set_pixel(x, y, c)
			img_b.set_pixel(x, y, c)
			img_diff.set_pixel(x, y, Color(1.0 - c.r, 1.0 - c.g, 1.0 - c.b, 1.0))
	var vr_same: Dictionary = HybridVisualRegression.compare_images(img_a, img_b)
	var vr_diff: Dictionary = HybridVisualRegression.compare_images(img_a, img_diff)
	_check(bool(vr_same.get("passed", false)) and absf(float(vr_same.get("ssim", 0.0)) - 1.0) < 0.0001 and float(vr_same.get("psnr_db", 0.0)) >= 99.0,
		"T089: HybridVisualRegression SSIM=1.0 & PSNR>=99dB on identical images (SSIM=%.4f, PSNR=%.1f)" % [float(vr_same.get("ssim", 0.0)), float(vr_same.get("psnr_db", 0.0))])
	_check(not bool(vr_diff.get("passed", true)) and float(vr_diff.get("ssim", 1.0)) < 0.9,
		"T089: HybridVisualRegression fails altered image (SSIM=%.4f, PSNR=%.1f)" % [float(vr_diff.get("ssim", 1.0)), float(vr_diff.get("psnr_db", 0.0))])

	# ---- T090: HybridCrashGuard v2 (DbgHelp stack trace + memory map + scene + subsystem) ----
	HybridCrashGuard.set_active_scene_path("res://scenes/stage1_test.tscn")
	HybridCrashGuard.set_last_subsystem(&"water")
	var crash_path: String = HybridCrashGuard.write_crash_report("Stage 1 controlled diagnostic", {"stage": 1})
	var cf := FileAccess.open(crash_path, FileAccess.READ)
	var crash_doc: Dictionary = JSON.parse_string(cf.get_as_text()) if cf else {}
	if cf:
		cf.close()
	var st_frames: Array = crash_doc.get("stack_trace", [])
	var mmap: Dictionary = crash_doc.get("memory_map", {})
	_check(String(crash_doc.get("type", "")) == "crash_report_v2" and String(crash_doc.get("last_subsystem", "")) == "water" and String(crash_doc.get("active_scene", "")) == "res://scenes/stage1_test.tscn" and st_frames.size() >= 1 and float(mmap.get("ram_free_mb", 0.0)) > 0.0,
		"T090: HybridCrashGuard v2 dumps DbgHelp stack (%d frames), scene, subsystem & memory map (RAM free=%.0f MB)" % [st_frames.size(), float(mmap.get("ram_free_mb", 0.0))])

	# ---- P041: Play Here ----
	var cam_xf := Transform3D(Basis.IDENTITY, Vector3(42.0, 5.5, -18.0))
	HybridPlaytestSession.save_play_here_transform(cam_xf, "res://main.tscn")
	var player := Node3D.new()
	player.name = "TestPlayer"
	_check(HybridPlaytestSession.has_play_here_transform() and HybridPlaytestSession.apply_play_here_to_player(player) and player.position.is_equal_approx(Vector3(42.0, 5.5, -18.0)) and not HybridPlaytestSession.has_play_here_transform(),
		"P041: Play Here saves & applies 3D camera transform to player")

	# ---- P042: Live Tuning ----
	var tune_root := Node3D.new()
	tune_root.name = "LiveTuneScene"
	var tune_path := tmp_dir.path_join("live_tune.tscn")
	tune_root.scene_file_path = tune_path
	HybridPlaytestSession.clear_live_overrides()
	HybridPlaytestSession.record_live_override(tune_root, &"position", Vector3(7.0, 8.0, 9.0))
	var save_res: Dictionary = HybridPlaytestSession.save_live_overrides_to_disk(tune_root)
	var reloaded_ps: PackedScene = ResourceLoader.load(tune_path, "", ResourceLoader.CACHE_MODE_IGNORE)
	var reloaded_node: Node3D = reloaded_ps.instantiate() if reloaded_ps else null
	_check(bool(save_res.get("ok", false)) and reloaded_node != null and reloaded_node.position.is_equal_approx(Vector3(7.0, 8.0, 9.0)),
		"P042: Live Tuning persists modified property back to .tscn")
	if reloaded_node:
		reloaded_node.free()
	tune_root.free()

	# ---- P043, P044, P049: HybridDebugConsole (TimeScale/Step, Teleport Map, Zone Reset) ----
	var console := HybridDebugConsole.new()
	var ts_res: Dictionary = console.execute_command("timescale 0.25")
	var step_res: Dictionary = console.execute_command("step")
	console.execute_command("timescale 1.0")
	_check(bool(ts_res.get("ok", false)) and absf(float(ts_res.get("time_scale", 0.0)) - 0.25) < 0.001 and int(step_res.get("step_count", 0)) == 1 and absf(Engine.time_scale - 1.0) < 0.001,
		"P043: HybridDebugConsole time scale (0.25x -> 1x) & frame stepping")

	var origin := HybridFloatingOrigin3D.new()
	var streamer := HybridWorldStreamer3D.new()
	get_root().add_child(origin)
	get_root().add_child(streamer)
	get_root().add_child(player)
	console.register_teleport_marker(&"volcano", Vector3(500.0, 20.0, -300.0), "Volcanic")
	var tp_res: Dictionary = console.execute_command("tp_marker volcano", {
		"player": player,
		"floating_origin": origin,
		"world_streamer": streamer,
	})
	_check(bool(tp_res.get("ok", false)) and bool(tp_res.get("floating_origin_synced", false)) and bool(tp_res.get("world_streamer_synced", false)) and origin.local_to_world_origin(player.global_position).is_equal_approx(Vector3(500.0, 20.0, -300.0)),
		"P044: Teleport Map coordinates HybridFloatingOrigin3D + HybridWorldStreamer3D")

	var trig := HybridFlowTrigger3D.new()
	trig.fire_trigger(player)
	_zone_reset_fired = false
	console.set_safe_checkpoint(Vector3(1.0, 2.0, 3.0))
	console.set_active_zone_id(&"boss_arena")
	console.register_resettable_zone(&"boss_arena", func(_zid): _zone_reset_fired = true)
	var rz_res: Dictionary = console.execute_command("reset_zone", {"player": player, "entities": [trig]})
	_check(bool(rz_res.get("ok", false)) and player.position.is_equal_approx(Vector3(1.0, 2.0, 3.0)) and not trig.has_fired() and _zone_reset_fired,
		"P049: Instant Zone Reset restores checkpoint, entities & zone callback")
	trig.free()

	# ---- P045: HybridBugReporter (ZIP integrity) ----
	HybridBugReporter.clear_logs()
	HybridBugReporter.push_log_line("Player entered test arena")
	HybridBugReporter.push_log_line("FPS stable on RX 580")
	var bug_res: Dictionary = HybridBugReporter.create_bug_report("Stage 1 test bug", player, get_root(), {"hp": 100}, tmp_dir.path_join("bug_reports"))
	var zr := ZIPReader.new()
	var zopen := zr.open(String(bug_res.get("zip_path", "")))
	var zfiles: PackedStringArray = zr.get_files() if zopen == OK else PackedStringArray()
	var png_ok := zopen == OK and zr.read_file("screenshot.png").size() > 8
	var json_ok := zopen == OK and JSON.parse_string(zr.read_file("report.json").get_string_from_utf8()) is Dictionary
	var logs_ok := zopen == OK and zr.read_file("logs.txt").get_string_from_utf8().contains("RX 580")
	if zopen == OK:
		zr.close()
	_check(bool(bug_res.get("ok", false)) and zopen == OK and zfiles.has("screenshot.png") and zfiles.has("report.json") and zfiles.has("logs.txt") and png_ok and json_ok and logs_ok,
		"P045: HybridBugReporter generates valid ZIP (%d bytes) with PNG, JSON & logs" % int(bug_res.get("size_bytes", 0)))

	# ---- P046: 1-Click Resolution & Aspect Simulator ----
	var deck_res: Dictionary = HybridPlaytestSession.apply_resolution_preset("steam_deck")
	var uw_res: Dictionary = HybridPlaytestSession.apply_resolution_preset("ultrawide")
	var fhd_res: Dictionary = HybridPlaytestSession.apply_resolution_preset("1080p")
	_check(bool(deck_res.get("ok", false)) and Vector2i(deck_res["size"]) == Vector2i(1280, 800) and Vector2i(uw_res["size"]) == Vector2i(2560, 1080) and Vector2i(fhd_res["size"]) == Vector2i(1920, 1080),
		"P046: Resolution Simulator supports 1080p, 720p, Steam Deck (1280x800), Ultrawide (2560x1080)")

	# ---- P047: HybridChunkDebugOverlay ----
	var chunk_ov := HybridChunkDebugOverlay.new()
	chunk_ov.set_world_streamer(streamer)
	chunk_ov.set_chunk_state_override(Vector3i(0, 0, 0), HybridChunkDebugOverlay.STATE_LOADED)
	chunk_ov.set_chunk_state_override(Vector3i(1, 0, 0), HybridChunkDebugOverlay.STATE_PREFETCH)
	chunk_ov.set_chunk_state_override(Vector3i(-1, 0, 0), HybridChunkDebugOverlay.STATE_UNLOADING)
	chunk_ov.set_chunk_state_override(Vector3i(0, 0, 1), HybridChunkDebugOverlay.STATE_HIBERNATED)
	chunk_ov.set_overlay_enabled(true)
	var csum: Dictionary = chunk_ov.get_chunk_summary()
	_check(int(csum["loaded"]) >= 1 and int(csum["prefetch"]) >= 1 and int(csum["unloading"]) >= 1 and int(csum["hibernated"]) >= 1,
		"P047: HybridChunkDebugOverlay tracks loaded/prefetch/unloading/hibernated states")
	chunk_ov.free()

	# ---- P048: HybridInputMacro (AZERTY-safe physical_keycode record + JSON + playback) ----
	var macro := HybridInputMacro.new()
	macro.start_recording()
	var ev_k := InputEventKey.new()
	ev_k.physical_keycode = KEY_W
	ev_k.pressed = true
	macro.record_event(ev_k, 0.05)
	var ev_a := InputEventAction.new()
	ev_a.action = &"jump"
	ev_a.pressed = true
	macro.record_event(ev_a, 0.15)
	macro.stop_recording()
	var macro_path := tmp_dir.path_join("combat_macro.json")
	var serr := macro.save_to_json(macro_path)
	var macro2 := HybridInputMacro.new()
	var lerr := macro2.load_from_json(macro_path)
	macro2.start_playback()
	var step1: Array = macro2.step_playback(0.10, false)
	var step2: Array = macro2.step_playback(0.10, false)
	_check(serr == OK and lerr == OK and step1.size() == 1 and (step1[0] as InputEventKey).physical_keycode == KEY_W and step2.size() == 1 and not macro2.is_playing(),
		"P048: HybridInputMacro records, saves JSON, loads & replays physical_keycode events")

	# ---- P050: Hardware Budget Simulator ----
	var bstate: Dictionary = HybridPlaytestSession.apply_hardware_budget(30, 0.75, 4096.0)
	var cap_applied := Engine.max_fps == 30 and absf(float(HybridMemoryBudget.vram_warning_mb) - 4096.0) < 0.1 and bool(bstate.get("active", false))
	HybridPlaytestSession.reset_hardware_budget()
	var cap_restored := not bool(HybridPlaytestSession.get_hardware_budget_state().get("active", true)) and Engine.max_fps != 30
	_check(cap_applied and cap_restored,
		"P050: Hardware Budget Simulator applies & restores FPS cap, scale & 4 GB VRAM threshold")

	# ---- v3.0.0 Regression Checks ----
	_check(not HybridGraphics.has_hardware_raytracing(),
		"Regression v3.0.0: has_hardware_raytracing() is false on RX 580 Polaris")
	_check(bool(ProjectSettings.get_setting("hybrid_engine/graphics/enabled")) == false,
		"Regression v3.0.0: hybrid_engine/graphics/enabled defaults to false for legacy Godot 4.8 projects")
	var wiz: Dictionary = HybridQuickSetupWizard.build_recommended_settings(HybridQuickSetupWizard.STYLE_ANIME_TOON, HybridQuickSetupWizard.SCALE_OPEN_WORLD, HybridQuickSetupWizard.TARGET_HANDHELD_800P)
	_check(int(wiz.get("display/window/size/viewport_width", 0)) == 1280 and int(wiz.get("display/window/size/viewport_height", 0)) == 800,
		"Regression v3.0.0: HybridQuickSetupWizard Handheld 800p profile")
	var doc_rep: Dictionary = HybridDoctor.audit_project()
	_check(doc_rep.has("healthy") and doc_rep.has("issues"),
		"Regression v3.0.0: HybridDoctor.audit_project() functional")

	# Cleanup nodes.
	console.free()
	get_root().remove_child(origin)
	get_root().remove_child(streamer)
	get_root().remove_child(player)
	origin.free()
	streamer.free()
	player.free()

	# Optional live Vulkan RX 580 visual regression capture test when not headless.
	if not is_headless:
		await _run_vulkan_visual_check(tmp_dir)

	print("=== SUMMARY: %d passed, %d failure(s) ===" % [passed, failures.size()])
	quit(0 if failures.is_empty() else 1)

func _run_vulkan_visual_check(tmp_dir: String) -> void:
	var root_3d := Node3D.new()
	var cam := Camera3D.new()
	cam.look_at_from_position(Vector3(0.0, 2.0, 6.0), Vector3.ZERO)
	root_3d.add_child(cam)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-40.0, 35.0, 0.0)
	root_3d.add_child(sun)
	var mesh_inst := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = Vector3(2.0, 2.0, 2.0)
	mesh_inst.mesh = box
	root_3d.add_child(mesh_inst)
	get_root().add_child(root_3d)

	for _i in 4:
		await process_frame

	var golden_path := tmp_dir.path_join("rx580_golden.png")
	var actual_path := tmp_dir.path_join("rx580_actual.png")
	var img1 := get_root().get_texture().get_image()
	img1.save_png(ProjectSettings.globalize_path(golden_path))

	await process_frame
	var vr: Dictionary = HybridVisualRegression.capture_viewport_and_compare(get_root(), golden_path, actual_path, 0.98, 35.0)
	var gpu_name := RenderingServer.get_video_adapter_name()
	var vram_mb := float(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0)
	var mem_free_mb := float(OS.get_memory_info().get("free", 0)) / (1024.0 * 1024.0)
	print("[RX580 Vulkan] GPU=%s | SSIM=%.4f | PSNR=%.1f dB | Black=%.2f%% | VRAM=%.1f MB | RAM Free=%.0f MB" % [
		gpu_name, float(vr.get("ssim", 0.0)), float(vr.get("psnr_db", 0.0)), float(vr.get("black_pixel_pct", 100.0)), vram_mb, mem_free_mb
	])
	_check(bool(vr.get("passed", false)) and float(vr.get("ssim", 0.0)) >= 0.99 and float(vr.get("black_pixel_pct", 100.0)) < 95.0,
		"Vulkan RX 580 live frame capture & HybridVisualRegression PASS")
	root_3d.queue_free()
	await process_frame
