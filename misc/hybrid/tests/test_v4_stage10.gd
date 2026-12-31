extends SceneTree

# Hybridengine 4.0.0 — Stage 10/10 Final Verification Suite (T091-T100 + P091-P100)

var failures: int = 0
var passed: int = 0

func _check(cond: bool, label: String, detail: String = "") -> void:
	if cond:
		passed += 1
		print("[PASS] %s%s" % [label, (" — " + detail) if detail != "" else ""])
	else:
		failures += 1
		printerr("[FAIL] %s%s" % [label, (" — " + detail) if detail != "" else ""])

func _initialize() -> void:
	print("=== HYBRIDENGINE 4.0.0 STAGE 10 VERIFICATION (T091-T100 + P091-P100) ===")

	# ------------------------------------------------------------------
	# 1. T091 + T092 + T095 + T097 + T099 + T100: HybridAssetCooker
	# ------------------------------------------------------------------
	var cook_desk: Dictionary = HybridAssetCooker.cook_project_profile("res://", "desktop")
	var cook_mob: Dictionary = HybridAssetCooker.cook_project_profile("res://", "mobile")
	var tree_shake: Dictionary = HybridAssetCooker.analyze_used_hybrid_modules("res://")
	var parity: Dictionary = HybridAssetCooker.audit_shader_parity("C:/HYBRID-ENGINE-DEV/Source/Godot/modules/hybrid_water")
	var deck: Dictionary = HybridAssetCooker.validate_linux_steam_deck("res://")
	var tel: Dictionary = HybridAssetCooker.export_beta_telemetry("user://beta_telemetry_stage10.json", {"fps_avg": 60.0, "fps_1pct_low": 54.0})
	var compat_before: Dictionary = HybridAssetCooker.verify_godot48_compat("res://")
	var compat_after: Dictionary = HybridAssetCooker.verify_godot48_compat("res://")
	_check(String(cook_desk["texture_format"]) == "BC7_VRAM" and String(cook_mob["texture_format"]) == "ASTC_WebP" and bool(cook_desk["mipmaps_forced"]) and bool(parity["parity_ok"]) and int(parity["files_scanned"]) >= 1 and bool(deck["ready"]) and bool(tel["ok"]) and bool(compat_before["compatible"]) and String(compat_before["project_godot_sha256"]) == String(compat_after["project_godot_sha256"]),
		"T091+T092+T095+T097+T099+T100 HybridAssetCooker (Cook, TreeShake, ShaderParity, SteamDeck, Telemetry, 4.8 Compat)",
		"shaders=%d, disabled_mods=%d, sha256=%s" % [int(parity["files_scanned"]), (tree_shake["disabled_modules"] as PackedStringArray).size(), String(compat_before["project_godot_sha256"]).substr(0, 12)])

	# ------------------------------------------------------------------
	# 2. T093 + T098: HybridGamePatcher & HybridPackageIntegrity
	# ------------------------------------------------------------------
	var base_tmp := ProjectSettings.globalize_path("user://stage10_patch_test")
	var old_dir := base_tmp.path_join("v1")
	var new_dir := base_tmp.path_join("v2")
	var tgt_dir := base_tmp.path_join("target")
	DirAccess.make_dir_recursive_absolute(old_dir)
	DirAccess.make_dir_recursive_absolute(new_dir)
	DirAccess.make_dir_recursive_absolute(tgt_dir)

	var f1 := FileAccess.open(old_dir.path_join("game.dat"), FileAccess.WRITE)
	f1.store_string("version_1_payload")
	f1.close()
	var f1_old := FileAccess.open(old_dir.path_join("obsolete.txt"), FileAccess.WRITE)
	f1_old.store_string("delete_me")
	f1_old.close()
	var f1_t := FileAccess.open(tgt_dir.path_join("game.dat"), FileAccess.WRITE)
	f1_t.store_string("version_1_payload")
	f1_t.close()
	var f1_t2 := FileAccess.open(tgt_dir.path_join("obsolete.txt"), FileAccess.WRITE)
	f1_t2.store_string("delete_me")
	f1_t2.close()

	var f2 := FileAccess.open(new_dir.path_join("game.dat"), FileAccess.WRITE)
	f2.store_string("version_2_patched_payload_ok")
	f2.close()

	var patch_zip := base_tmp.path_join("update.patch.zip")
	var p_create: Dictionary = HybridGamePatcher.create_differential_patch(old_dir, new_dir, patch_zip)
	var p_apply: Dictionary = HybridGamePatcher.apply_differential_patch(tgt_dir, patch_zip)
	var updated_txt := FileAccess.get_file_as_string(tgt_dir.path_join("game.dat"))
	var deleted_gone := not FileAccess.file_exists(tgt_dir.path_join("obsolete.txt"))

	var man_path := tgt_dir.path_join("integrity.json")
	var man_gen: Dictionary = HybridPackageIntegrity.generate_manifest(tgt_dir, PackedStringArray(["game.dat"]), man_path, "external_sig_hook")
	var man_ver: Dictionary = HybridPackageIntegrity.verify_manifest(man_path, tgt_dir)
	_check(bool(p_create["ok"]) and bool(p_apply["ok"]) and bool(p_apply["verified_sha256"]) and updated_txt == "version_2_patched_payload_ok" and deleted_gone and bool(man_gen["ok"]) and bool(man_ver["valid"]),
		"T093+T098 HybridGamePatcher & HybridPackageIntegrity (SHA-256 verified)",
		"changed=%d, removed=%d, verified=%s" % [int(p_create["changed_count"]), int(p_apply["removed_files"]), str(man_ver["valid"])])

	# ------------------------------------------------------------------
	# 3. T094: HybridModManager — Real external .pck creation + priority loading + sandbox check
	# ------------------------------------------------------------------
	var mods_dir := ProjectSettings.globalize_path("user://stage10_mods")
	var mod_ok_dir := mods_dir.path_join("sample_mod")
	var mod_bad_dir := mods_dir.path_join("bad_mod")
	DirAccess.make_dir_recursive_absolute(mod_ok_dir)
	DirAccess.make_dir_recursive_absolute(mod_bad_dir)

	var mod_asset_src := base_tmp.path_join("mod_hello.txt")
	var fm := FileAccess.open(mod_asset_src, FileAccess.WRITE)
	fm.store_string("HELLO_FROM_HYBRID_MOD_PCK_4_0_0")
	fm.close()

	var pck_out := mod_ok_dir.path_join("sample_mod.pck")
	var packer := PCKPacker.new()
	var pck_start := packer.pck_start(pck_out)
	packer.add_file("res://hybrid_mod_injected/hello.txt", mod_asset_src)
	packer.flush(false)

	var mf_ok := FileAccess.open(mod_ok_dir.path_join("mod.json"), FileAccess.WRITE)
	mf_ok.store_string(JSON.stringify({"id": "sample_mod", "name": "Sample Mod", "version": "1.0.0", "priority": 10, "pck_file": "sample_mod.pck"}))
	mf_ok.close()

	var mf_bad := FileAccess.open(mod_bad_dir.path_join("mod.json"), FileAccess.WRITE)
	mf_bad.store_string(JSON.stringify({"id": "evil_mod", "name": "Evil Escape", "version": "1.0.0", "priority": 5, "pck_file": "../../outside.pck"}))
	mf_bad.close()

	var mod_mgr := HybridModManager.new()
	root.add_child(mod_mgr)
	var load_res: Dictionary = mod_mgr.load_all_mods(mods_dir)
	var injected_ok := FileAccess.file_exists("res://hybrid_mod_injected/hello.txt") and FileAccess.get_file_as_string("res://hybrid_mod_injected/hello.txt") == "HELLO_FROM_HYBRID_MOD_PCK_4_0_0"
	_check(pck_start == OK and int(load_res["loaded"]) == 1 and int(load_res["rejected"]) == 1 and mod_mgr.is_mod_loaded("sample_mod") and not mod_mgr.is_mod_loaded("evil_mod") and injected_ok,
		"T094 HybridModManager (real .pck mount + path sandbox rejection)",
		"loaded=%d, rejected=%d, injected_read=%s" % [int(load_res["loaded"]), int(load_res["rejected"]), str(injected_ok)])
	mod_mgr.queue_free()

	# ------------------------------------------------------------------
	# 4. T096: HybridAccessibility (Colorblind Daltonization + UI Scale)
	# ------------------------------------------------------------------
	var acc := HybridAccessibility.new()
	root.add_child(acc)
	acc.set_colorblind_mode(HybridAccessibility.MODE_DEUTERANOPIA)
	acc.set_colorblind_intensity(0.85)
	acc.set_global_ui_scale(1.25)
	var acc_state: Dictionary = acc.get_accessibility_state()
	acc.set_global_ui_scale(1.0)
	_check(int(acc_state["colorblind_mode"]) == HybridAccessibility.MODE_DEUTERANOPIA and bool(acc_state["overlay_ready"]) and is_equal_approx(float(acc_state["global_ui_scale"]), 1.25),
		"T096 HybridAccessibility (Deuteranopia shader + UI scale)",
		"overlay=%s, scale=%.2f" % [str(acc_state["overlay_ready"]), float(acc_state["global_ui_scale"])])
	acc.queue_free()

	# ------------------------------------------------------------------
	# 5. P091 + P092: HybridInputManager v2 (AZERTY/QWERTY physical_keycode) & HybridControlsScreen
	# ------------------------------------------------------------------
	HybridInputManager.set_active_device(HybridInputManager.DEVICE_KEYBOARD_MOUSE)
	HybridInputManager.set_keyboard_layout(HybridInputManager.LAYOUT_AZERTY)
	var az_map: Dictionary = HybridInputManager.setup_international_movement_actions()
	var az_fwd: String = HybridInputManager.get_action_display_key(&"move_forward")
	var az_left: String = HybridInputManager.get_action_display_key(&"move_left")
	var az_s1: String = HybridInputManager.get_action_display_key(&"slot_1")
	var ctrl_ui := HybridControlsScreen.new()
	root.add_child(ctrl_ui)
	var az_rows := ctrl_ui.rebuild_controls_view(HybridInputManager.LAYOUT_AZERTY, HybridInputManager.DEVICE_KEYBOARD_MOUSE)
	var qw_rows := ctrl_ui.rebuild_controls_view(HybridInputManager.LAYOUT_QWERTY, HybridInputManager.DEVICE_KEYBOARD_MOUSE)
	_check(az_map.size() == 8 and az_fwd == "Z" and az_left == "Q" and az_s1.begins_with("&") and az_rows.size() == 8 and String(qw_rows[0]["key"]) == "W" and InputMap.has_action(&"move_forward"),
		"P091+P092 HybridInputManager v2 (AZERTY/QWERTY physical_keycode) & HybridControlsScreen",
		"AZERTY=%s/%s/%s, QWERTY=%s" % [az_fwd, az_left, az_s1, String(qw_rows[0]["key"])])
	ctrl_ui.queue_free()

	# ------------------------------------------------------------------
	# 6. P093-P100: Portable ZIP, Loading Screen, Credits, SmokeBot, Demo, Store Audit, Pre-Export, SafeBoot
	# ------------------------------------------------------------------
	var port_zip := base_tmp.path_join("portable_build.zip")
	var port_res: Dictionary = HybridReleaseTools.package_portable_build(tgt_dir, port_zip, "game.dat")
	var load_ctrl := HybridReleaseTools.create_loading_screen_control(PackedStringArray(["Tip 1"]), "Highlands")
	var cred_ctrl := HybridReleaseTools.create_credits_control("Director: Marcel\nEngine: Hybridengine 4.0.0")
	var demo_res: Dictionary = HybridReleaseTools.export_public_demo_manifest("res://", PackedStringArray(["res://main.tscn"]), base_tmp.path_join("demo.json"))
	var store_res: Dictionary = HybridReleaseTools.audit_store_readiness("res://", "steam")
	var opt_res: Dictionary = HybridReleaseTools.run_pre_export_optimizer("res://")

	var bot := HybridSmokeBot.new()
	root.add_child(bot)
	bot.reset_bot(PackedVector3Array([Vector3(5, 0, 0), Vector3(10, 0, 0)]))
	bot.step_bot(Vector3(5, 0, 0))
	bot.step_bot(Vector3(10, 0, 0))
	var bot_rep: Dictionary = bot.get_report()
	bot.queue_free()

	var lock_p := "user://stage10_boot.lock"
	HybridSafeBoot.mark_boot_start(lock_p)
	var crashed_detected := HybridSafeBoot.did_previous_boot_crash(lock_p)
	var safe_prof: Dictionary = HybridSafeBoot.get_safe_boot_profile()
	HybridSafeBoot.mark_boot_success(lock_p)
	var cleared_after := not HybridSafeBoot.did_previous_boot_crash(lock_p)

	load_ctrl.free()
	cred_ctrl.free()
	_check(bool(port_res["ok"]) and bool(demo_res["ok"]) and bool(store_res["store_ready"]) and int(opt_res["free_ram_mb"]) > 0 and bool(bot_rep["passed"]) and int(bot_rep["waypoints_reached"]) == 2 and crashed_detected and cleared_after and bool(safe_prof["safe_mode"]),
		"P093-P100 Portable ZIP, Loading/Credits UI, SmokeBot, Demo, Store, Pre-Export & SafeBoot",
		"free_ram=%d MB, bot_wp=%d/2, safe_res=%s" % [int(opt_res["free_ram_mb"]), int(bot_rep["waypoints_reached"]), str(safe_prof["resolution"])])

	print("=== STAGE 10 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures])
	quit(0 if failures == 0 else 1)
