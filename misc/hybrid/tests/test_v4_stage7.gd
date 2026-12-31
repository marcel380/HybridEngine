extends SceneTree

# HYBRIDENGINE 4.0.0 — STAGE 7 AUTOMATED VERIFICATION SUITE (T041-T050 + P086-P090)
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

func _initialize() -> void:
	call_deferred("_run_all")

func _build_humanoid_skeleton(leg_scale: float, shoulder_scale: float) -> Skeleton3D:
	var skel := Skeleton3D.new()
	var i_hips: int = skel.add_bone("Hips")
	skel.set_bone_rest(i_hips, Transform3D(Basis.IDENTITY, Vector3(0.0, 1.0 * leg_scale, 0.0)))

	var i_spine: int = skel.add_bone("Spine")
	skel.set_bone_parent(i_spine, i_hips)
	skel.set_bone_rest(i_spine, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.25 * leg_scale, 0.0)))

	var i_head: int = skel.add_bone("Head")
	skel.set_bone_parent(i_head, i_spine)
	skel.set_bone_rest(i_head, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.35 * leg_scale, 0.0)))

	var i_lu: int = skel.add_bone("LeftUpperLeg")
	skel.set_bone_parent(i_lu, i_hips)
	skel.set_bone_rest(i_lu, Transform3D(Basis.IDENTITY, Vector3(-0.12 * shoulder_scale, -0.05, 0.0)))

	var i_ll: int = skel.add_bone("LeftLowerLeg")
	skel.set_bone_parent(i_ll, i_lu)
	skel.set_bone_rest(i_ll, Transform3D(Basis.IDENTITY, Vector3(0.0, -0.45 * leg_scale, 0.0)))

	var i_lf: int = skel.add_bone("LeftFoot")
	skel.set_bone_parent(i_lf, i_ll)
	skel.set_bone_rest(i_lf, Transform3D(Basis.IDENTITY, Vector3(0.0, -0.45 * leg_scale, 0.0)))

	var i_lua: int = skel.add_bone("LeftUpperArm")
	skel.set_bone_parent(i_lua, i_spine)
	skel.set_bone_rest(i_lua, Transform3D(Basis.IDENTITY, Vector3(-0.22 * shoulder_scale, 0.2, 0.0)))

	var i_lla: int = skel.add_bone("LeftLowerArm")
	skel.set_bone_parent(i_lla, i_lua)
	skel.set_bone_rest(i_lla, Transform3D(Basis.IDENTITY, Vector3(-0.28 * shoulder_scale, 0.0, 0.0)))

	var i_lh: int = skel.add_bone("LeftHand")
	skel.set_bone_parent(i_lh, i_lla)
	skel.set_bone_rest(i_lh, Transform3D(Basis.IDENTITY, Vector3(-0.25 * shoulder_scale, 0.0, 0.0)))

	var i_rua: int = skel.add_bone("RightUpperArm")
	skel.set_bone_parent(i_rua, i_spine)
	skel.set_bone_rest(i_rua, Transform3D(Basis.IDENTITY, Vector3(0.22 * shoulder_scale, 0.2, 0.0)))

	skel.reset_bone_poses()
	return skel

func _make_sine_pcm(freq_hz: float, duration_sec: float, sample_rate: float) -> PackedFloat32Array:
	var n: int = int(duration_sec * sample_rate)
	var out := PackedFloat32Array()
	out.resize(n)
	for i in range(n):
		out[i] = sin(TAU * freq_hz * float(i) / sample_rate) * 0.45
	return out

func _run_all() -> void:
	print("=== HYBRIDENGINE 4.0.0 STAGE 7 ANIMATION & DEVEX SUITE (Display: %s) ===" % DisplayServer.get_name())
	var out_dir: String = "user://stage7_test_tmp"
	DirAccess.make_dir_recursive_absolute(out_dir)

	var test_root := Node3D.new()
	test_root.name = "Stage7Root"
	root.add_child(test_root)

	# -------------------------------------------------------------------------
	# 1. T041: KD-Tree Motion Matching (2,000 poses < 0.2ms + Inertialization continuity)
	# -------------------------------------------------------------------------
	var mm := HybridMotionMatcher.new()
	mm.use_kdtree = true
	mm.inertialization_duration = 0.20
	for i in range(2000):
		var speed: float = float(i % 40) * 0.25
		var ang: float = float(i / 40) * (TAU / 50.0)
		var dir := Vector3(sin(ang), 0.0, -cos(ang))
		var vel: Vector3 = dir * speed
		var clip: StringName = &"run" if speed > 3.5 else (&"walk" if speed > 0.5 else &"idle")
		mm.add_pose_sample(clip, float(i) * 0.016, vel, vel * 0.3, vel * 0.6, dir)
	mm.build_kdtree()

	# Warm query & timed query
	var q1: Dictionary = mm.query_best_pose(Vector3(0.0, 0.0, -1.5), Vector3(0.0, 0.0, -0.45), Vector3(0.0, 0.0, -0.9), Vector3(0.0, 0.0, -1.0), 0.016)
	var v_before_trans: Vector3 = mm.get_inertialized_velocity()
	var q2: Dictionary = mm.query_best_pose(Vector3(0.0, 0.0, -7.5), Vector3(0.0, 0.0, -2.25), Vector3(0.0, 0.0, -4.5), Vector3(0.0, 0.0, -1.0), 0.016)
	var v_immediately_after: Vector3 = mm.get_inertialized_velocity()
	# Step inertialization smoothly toward target velocity
	for _k in range(15):
		mm.query_best_pose(Vector3(0.0, 0.0, -7.5), Vector3(0.0, 0.0, -2.25), Vector3(0.0, 0.0, -4.5), Vector3(0.0, 0.0, -1.0), 0.016)
	var v_settled: Vector3 = mm.get_inertialized_velocity()

	var q_usec: float = float(q2.get("query_usec", 9999.0))
	var jump_delta: float = v_immediately_after.distance_to(v_before_trans)
	_check(
		bool(q2.get("found", false)) and String(q2.get("clip_name", "")) == "run"
		and q_usec < 200.0 and jump_delta < 2.0 and v_settled.length() > 6.0,
		"T041 HybridMotionMatcher v2 KD-Tree (2,000 poses) + Inertialization",
		"query=%.1f us (<200us), visited=%d/2000, jump=%.2f->settled=%.2f m/s" % [
			q_usec, int(q2.get("nodes_visited", 0)), jump_delta, v_settled.length()
		]
	)

	# -------------------------------------------------------------------------
	# 2. T042: HybridFullBodyIK3D v2 Anatomical Constraints
	# -------------------------------------------------------------------------
	var skel_ik := _build_humanoid_skeleton(1.0, 1.0)
	test_root.add_child(skel_ik)
	var ik := HybridFullBodyIK3D.new()
	ik.anatomical_limits_enabled = true
	ik.set_knee_limits_deg(5.0, 130.0)
	ik.set_elbow_limits_deg(8.0, 135.0)
	ik.set_look_at_limits(55.0, 35.0)
	skel_ik.add_child(ik)
	# Request extreme hand target right on top of shoulder (would over-bend elbow without limits!)
	ik.set_left_hand_ik(true, Vector3(-0.22, 1.45, 0.0))
	ik.set_look_at(true, Vector3(10.0, 10.0, -0.5))
	ik.solve_ik(0.016)
	var elbow_deg: float = ik.get_last_elbow_angles_deg().x
	var look_ang: Vector2 = ik.get_last_look_angles_deg()
	_check(
		elbow_deg >= 7.9 and elbow_deg <= 135.1
		and absf(look_ang.x) <= 55.1 and absf(look_ang.y) <= 35.1
		and absf(ik.clamp_joint_angle_deg("knee", 170.0) - 130.0) < 0.01,
		"T042 HybridFullBodyIK3D v2 Anatomical Hinge & Neck Limits",
		"elbow=%.1f deg (<=135), look=(%.1f, %.1f) deg" % [elbow_deg, look_ang.x, look_ang.y]
	)

	# -------------------------------------------------------------------------
	# 3. T043: HybridRuntimeRetargeter (Different Proportions)
	# -------------------------------------------------------------------------
	var tall_skel := _build_humanoid_skeleton(1.4, 1.25)
	test_root.add_child(tall_skel)
	var retargeter := HybridRuntimeRetargeter.new()
	test_root.add_child(retargeter)
	var cal: Dictionary = retargeter.calibrate_proportions(skel_ik, tall_skel)
	skel_ik.set_bone_pose_rotation(skel_ik.find_bone("Spine"), Quaternion(Vector3.UP, deg_to_rad(30.0)))
	skel_ik.set_bone_pose_position(skel_ik.find_bone("Hips"), Vector3(0.0, 1.1, 0.0))
	var transferred: int = retargeter.retarget_pose_now(skel_ik, tall_skel)
	var dst_hips_y: float = tall_skel.get_bone_pose_position(tall_skel.find_bone("Hips")).y
	_check(
		bool(cal.get("ok", false)) and transferred >= 8
		and absf(retargeter.get_leg_height_ratio() - 1.4) < 0.02
		and absf(dst_hips_y - 1.54) < 0.05,
		"T043 HybridRuntimeRetargeter Live Proportions Retargeting",
		"mapped=%d, leg_ratio=%.2f, dst_hips_y=%.2f m" % [transferred, retargeter.get_leg_height_ratio(), dst_hips_y]
	)

	# -------------------------------------------------------------------------
	# 4. T044: HybridPoseCorrective3D
	# -------------------------------------------------------------------------
	var corr := HybridPoseCorrective3D.new()
	test_root.add_child(corr)
	corr.add_corrective_rule("LeftUpperArm", &"shoulder_lift_fix", Vector3.FORWARD, 20.0, 100.0, 1.0)
	skel_ik.set_bone_pose_rotation(skel_ik.find_bone("LeftUpperArm"), Quaternion(Vector3.FORWARD, deg_to_rad(85.0)))
	var cw: Dictionary = corr.evaluate_correctives(skel_ik, null)
	_check(
		float(cw.get("shoulder_lift_fix", 0.0)) > 0.75,
		"T044 HybridPoseCorrective3D Pose-Driven Corrective Weight",
		"shoulder_lift_fix=%.2f at 85 deg" % float(cw.get("shoulder_lift_fix", 0.0))
	)

	# -------------------------------------------------------------------------
	# 5. T045: HybridAnimCompressor (Smallest-Three 48-bit Quat, >=50% savings, <0.5 deg error)
	# -------------------------------------------------------------------------
	var anim := Animation.new()
	anim.length = 2.0
	var rt: int = anim.add_track(Animation.TYPE_ROTATION_3D)
	anim.track_set_path(rt, NodePath("Skeleton:Spine"))
	var pt: int = anim.add_track(Animation.TYPE_POSITION_3D)
	anim.track_set_path(pt, NodePath("Skeleton:Hips"))
	for k in range(61):
		var tm: float = float(k) / 30.0
		var q := Quaternion(Vector3(0.3, 1.0, 0.2).normalized(), sin(tm * 2.0) * 1.1)
		anim.rotation_track_insert_key(rt, tm, q)
		anim.position_track_insert_key(pt, tm, Vector3(0.0, 1.0 + 0.05 * sin(tm * 3.0), tm * 0.5))
	var comp: Dictionary = HybridAnimCompressor.compress_animation(anim, 0.25, 0.002)
	var decomp: Animation = HybridAnimCompressor.decompress_animation(comp)
	var savings_pct: float = float(comp.get("savings_pct", 0.0))
	var max_err_deg: float = float(comp.get("max_angular_error_deg", 99.0))
	_check(
		bool(comp.get("ok", false)) and savings_pct >= 50.0 and max_err_deg < 0.5
		and decomp != null and decomp.get_track_count() == 2,
		"T045 HybridAnimCompressor Smallest-Three 48-bit Quantization",
		"raw=%dB -> comp=%dB (savings=%.1f%%), max_err=%.4f deg" % [
			int(comp["raw_bytes"]), int(comp["compressed_bytes"]), savings_pct, max_err_deg
		]
	)

	# -------------------------------------------------------------------------
	# 6. T046: HybridAnimStreamer (Resident + LRU Eviction)
	# -------------------------------------------------------------------------
	var streamer := HybridAnimStreamer.new()
	streamer.max_streamed_clips = 2
	test_root.add_child(streamer)
	var idle_a := Animation.new()
	streamer.register_resident_clip(&"idle", idle_a)
	var c1_path: String = out_dir.path_join("cine1.tres")
	var c2_path: String = out_dir.path_join("cine2.tres")
	var c3_path: String = out_dir.path_join("cine3.tres")
	ResourceSaver.save(anim, c1_path)
	ResourceSaver.save(anim, c2_path)
	ResourceSaver.save(anim, c3_path)
	streamer.register_streamed_clip(&"cine1", c1_path)
	streamer.register_streamed_clip(&"cine2", c2_path)
	streamer.register_streamed_clip(&"cine3", c3_path)
	streamer.request_clip(&"cine1")
	streamer.request_clip(&"cine2")
	streamer.request_clip(&"cine3") # Should evict cine1 (LRU) while keeping idle resident!
	_check(
		streamer.is_clip_loaded(&"idle") and not streamer.is_clip_loaded(&"cine1")
		and streamer.is_clip_loaded(&"cine2") and streamer.is_clip_loaded(&"cine3"),
		"T046 HybridAnimStreamer Resident Locomotion + LRU Eviction",
		str(streamer.get_stats())
	)

	# -------------------------------------------------------------------------
	# 7. T047 + T048: Phonetic Lip-Sync (Formants + ZCR) + Saccadic Eyes & Reflex Blink
	# -------------------------------------------------------------------------
	var facial := HybridFacialController3D.new()
	facial.auto_blink_enabled = false
	facial.lip_sync_enabled = false
	test_root.add_child(facial)

	var pcm_low: PackedFloat32Array = _make_sine_pcm(320.0, 0.05, 44100.0)   # Low F1 vowel -> strong 'ou'
	var pcm_high: PackedFloat32Array = _make_sine_pcm(3600.0, 0.05, 44100.0) # High ZCR fricative -> strong 'st'
	var v_low: Dictionary = facial.analyze_pcm_frame(pcm_low, 44100.0)
	var v_high: Dictionary = facial.analyze_pcm_frame(pcm_high, 44100.0)
	var baked_track: Array = facial.bake_viseme_track(pcm_low, 44100.0, 30.0)

	# T048: Micro-saccades + rapid head turn reflex blink!
	facial.set_gaze_target(true, Vector3(2.0, 0.5, -4.0))
	facial.step_facial(0.8)
	var eye_ang: Vector2 = facial.get_eye_angles_deg()
	facial.update_head_rotation(Vector3(0.0, 0.0, 0.0), 0.016)
	facial.update_head_rotation(Vector3(0.0, 25.0, 0.0), 0.016) # >1500 deg/s rapid head turn -> reflex blink!
	_check(
		float(v_low.get("ou", 0.0)) > float(v_low.get("st", 0.0)) + 0.1
		and float(v_high.get("st", 0.0)) > float(v_high.get("ou", 0.0))
		and baked_track.size() >= 1
		and facial.is_blinking() and facial.get_reflex_blink_count() >= 1
		and eye_ang.length() > 0.1,
		"T047+T048 Phonetic Lip-Sync (Formants/ZCR/Bake) + Saccades & Reflex Blink",
		"low_ou=%.2f, high_st=%.2f, eye=%s deg, reflex_blinks=%d" % [
			float(v_low["ou"]), float(v_high["st"]), str(eye_ang), facial.get_reflex_blink_count()
		]
	)

	# -------------------------------------------------------------------------
	# 8. T049: Full VRM 1.0 Support (VRMC_springBone sphere/capsule/plane + VRMC_node_constraint + firstPerson + expressions)
	# -------------------------------------------------------------------------
	var vrm1_json: Dictionary = {
		"nodes": [
			{"name": "Head"},
			{"name": "Hair01"},
			{"name": "Hair02"},
			{"name": "RollTarget", "extensions": {"VRMC_node_constraint": {"constraint": {"roll": {"source": 0, "rollAxis": "Z", "weight": 0.5}}}}},
			{"name": "AimTarget", "extensions": {"VRMC_node_constraint": {"constraint": {"aim": {"source": 0, "aimAxis": "PositiveZ", "weight": 1.0}}}}},
		],
		"extensions": {
			"VRMC_vrm": {
				"specVersion": "1.0",
				"firstPerson": {"meshAnnotations": [{"node": 0, "type": "thirdPersonOnly"}]},
				"expressions": {"preset": {"happy": {"isBinary": false}, "blink": {"isBinary": true}, "aa": {"isBinary": false}}}
			},
			"VRMC_springBone": {
				"specVersion": "1.0",
				"colliders": [
					{"node": 0, "shape": {"sphere": {"offset": [0, 0, 0], "radius": 0.12}}},
					{"node": 0, "shape": {"capsule": {"offset": [0, 0, 0], "tail": [0, 0.2, 0], "radius": 0.1}}},
					{"node": 0, "shape": {"plane": {"offset": [0, 0, 0], "normal": [0, 1, 0]}}},
				],
				"springs": [
					{"name": "HairSpring", "joints": [{"node": 1}, {"node": 2}], "stiffness": 1.2, "dragForce": 0.4}
				]
			}
		}
	}
	var vrm_meta: Dictionary = HybridVRMImporter.parse_vrm_json(vrm1_json)
	var vrm_root := Node3D.new()
	test_root.add_child(vrm_root)
	var vrm_rep: Dictionary = HybridVRMImporter.apply_vrm_pipeline(vrm_root, vrm_meta)
	var con_q: Quaternion = HybridVRMImporter.evaluate_node_constraint(
		vrm_meta["node_constraints"][1],
		Transform3D(Basis.IDENTITY, Vector3(0.0, 0.0, 5.0)),
		Transform3D(Basis.IDENTITY, Vector3.ZERO)
	)
	_check(
		bool(vrm_meta.get("ok", false)) and String(vrm_meta.get("vrm_version", "")) == "1.0"
		and int(vrm_rep.get("spring_colliders_parsed", 0)) == 3
		and int(vrm_rep.get("node_constraints_parsed", 0)) == 2
		and int(vrm_rep.get("first_person_annotations", 0)) == 1
		and int(vrm_rep.get("vrm1_expressions_count", 0)) == 3
		and con_q.is_normalized(),
		"T049 HybridVRMImporter v2 Full VRM 1.0 (SpringBone 3 Shapes + NodeConstraint + FirstPerson + Expressions)",
		"colliders=3(sphere/capsule/plane), constraints=2(roll/aim), exprs=3"
	)

	# -------------------------------------------------------------------------
	# 9. T050: HybridCutsceneDirector v2 Catmull-Rom Spline Camera + Rule of Thirds + Handoff
	# -------------------------------------------------------------------------
	var cut := HybridCutsceneDirector.new()
	test_root.add_child(cut)
	cut.add_camera_spline_point(0.0, Vector3(0.0, 2.0, 10.0), Vector3(0.0, 1.0, 0.0), 65.0)
	cut.add_camera_spline_point(1.0, Vector3(4.0, 3.0, 6.0), Vector3(0.0, 1.2, 0.0), 55.0)
	cut.add_camera_spline_point(2.0, Vector3(6.0, 2.5, 2.0), Vector3(0.0, 1.0, -2.0), 50.0)
	cut.set_rule_of_thirds_offset(Vector2(0.15, 0.0))
	cut.set_look_ahead_seconds(0.2)
	var sp_mid: Dictionary = cut.sample_camera_spline(1.0)
	var sp_pos: Vector3 = sp_mid.get("position", Vector3.ZERO)
	_check(
		bool(sp_mid.get("valid", false)) and sp_pos.distance_to(Vector3(4.0, 3.0, 6.0)) < 0.05
		and absf(float(sp_mid.get("fov", 0.0)) - 55.0) < 0.1,
		"T050 HybridCutsceneDirector v2 Catmull-Rom Spline Camera + Rule of Thirds",
		"mid_pos=%s, fov=%.1f" % [str(sp_pos), float(sp_mid["fov"])]
	)

	# -------------------------------------------------------------------------
	# 10. P086-P090: Sandbox, Multilingual Tooltips, Game Wiki, UI A11y Audit, Guided Tours
	# -------------------------------------------------------------------------
	var sb_res: Dictionary = HybridSandboxLauncher.create_temp_sandbox_project("Sky", out_dir.path_join("sandboxes"))
	_check(
		bool(sb_res.get("ok", false)) and FileAccess.file_exists(String(sb_res["project_godot"])) and FileAccess.file_exists(String(sb_res["main_scene"])),
		"P086 HybridSandboxLauncher Disposable Temp Project",
		String(sb_res.get("project_dir", ""))
	)

	var tt_es: Dictionary = HybridMultilingualTooltips.get_tooltip("HybridWater3D", "water_mode", "es")
	var tt_en: Dictionary = HybridMultilingualTooltips.get_tooltip("HybridWater3D", "water_mode", "en")
	var tt_fr: Dictionary = HybridMultilingualTooltips.get_tooltip("HybridWater3D", "water_mode", "fr")
	_check(
		bool(tt_es.get("found", false)) and String(tt_es["cost_label"]) == "Medio"
		and String(tt_en["cost_label"]) == "Medium" and String(tt_fr["cost_label"]) == "Moyen",
		"P087 HybridMultilingualTooltips (ES/EN/FR + Cost Impact)",
		String(tt_es["formatted"])
	)

	var wiki_path: String = out_dir.path_join("GAME_WIKI.md")
	var wiki_res: Dictionary = HybridGameWikiExporter.export_wiki_markdown(
		ProjectSettings.globalize_path("res://"),
		wiki_path,
		{"project_name": "Hybrid Demo RPG", "quests": ["Q01: Cross the Dam"], "abilities": ["A01: Tempest Slash"]}
	)
	var wiki_txt: String = FileAccess.get_file_as_string(wiki_path) if FileAccess.file_exists(wiki_path) else ""
	_check(
		bool(wiki_res.get("ok", false)) and wiki_txt.contains("# Hybrid Demo RPG") and wiki_txt.contains("Q01: Cross the Dam") and wiki_txt.contains("A01: Tempest Slash"),
		"P088 HybridGameWikiExporter Valid Markdown Wiki",
		"bytes=%d" % int(wiki_res.get("bytes_written", 0))
	)

	# P089 UI Accessibility Audit: intentionally inject low-contrast text, tiny 10px font, and FOCUS_NONE button!
	var ui_root := ColorRect.new()
	ui_root.color = Color(0.15, 0.15, 0.17)
	var bad_lbl := Label.new()
	bad_lbl.name = "LowContrastLabel"
	bad_lbl.add_theme_color_override("font_color", Color(0.22, 0.22, 0.24)) # Very low contrast!
	bad_lbl.add_theme_font_size_override("font_size", 10) # < 14px!
	ui_root.add_child(bad_lbl)
	var bad_btn := Button.new()
	bad_btn.name = "UnfocusableBtn"
	bad_btn.focus_mode = Control.FOCUS_NONE
	ui_root.add_child(bad_btn)
	var a11y: Dictionary = HybridUIAccessibilityAudit.audit_ui_tree(ui_root)
	var found_contrast: bool = false
	var found_font: bool = false
	var found_focus: bool = false
	for iss in a11y.get("issues", []):
		var code: String = String(iss.get("code", ""))
		if code == "LOW_WCAG_CONTRAST":
			found_contrast = true
		elif code == "SMALL_FONT_SIZE":
			found_font = true
		elif code == "NO_FOCUS_NAVIGATION":
			found_focus = true
	ui_root.free()
	_check(
		not bool(a11y.get("accessible", true)) and found_contrast and found_font and found_focus,
		"P089 HybridUIAccessibilityAudit (WCAG Contrast + Font <14px + Focus)",
		"issues=%d (contrast=%s, font=%s, focus=%s)" % [int(a11y["issue_count"]), str(found_contrast), str(found_font), str(found_focus)]
	)

	var tour_prefs: String = out_dir.path_join("tours.cfg")
	HybridGuidedTour.reset_all_tours(tour_prefs)
	var show_before: bool = HybridGuidedTour.should_show_tour("HybridWorldStudio", tour_prefs)
	HybridGuidedTour.dismiss_tour("HybridWorldStudio", true, tour_prefs)
	var show_after: bool = HybridGuidedTour.should_show_tour("HybridWorldStudio", tour_prefs)
	_check(
		HybridGuidedTour.get_available_tours().size() == 3 and show_before and not show_after,
		"P090 HybridGuidedTour Optional Dismissible 2-Minute Tours",
		"before=%s -> after_dismiss=%s" % [str(show_before), str(show_after)]
	)

	test_root.queue_free()
	await process_frame
	await process_frame

	print("=== STAGE 7 SUMMARY: %d passed, %d failure(s) ===" % [passed, failed])
	quit(0 if failed == 0 else 1)
