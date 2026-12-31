extends SceneTree

# HYBRIDENGINE 4.0.0 — STAGE 6 AUTOMATED VERIFICATION SUITE (T031-T040)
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

func _wait_frames(n: int) -> void:
	for _i in range(n):
		await process_frame

func _wait_physics_frames(n: int) -> void:
	for _i in range(n):
		await physics_frame

func _analyze_black_pct(img: Image) -> float:
	var w: int = img.get_width()
	var h: int = img.get_height()
	var black: int = 0
	var sampled: int = 0
	for y in range(0, h, 2):
		for x in range(0, w, 2):
			sampled += 1
			var c: Color = img.get_pixel(x, y)
			if c.r < 0.004 and c.g < 0.004 and c.b < 0.004:
				black += 1
	return float(black) * 100.0 / float(max(1, sampled))

func _initialize() -> void:
	call_deferred("_run_all")

func _run_all() -> void:
	print("=== HYBRIDENGINE 4.0.0 STAGE 6 PHYSICS SUITE (Display: %s) ===" % DisplayServer.get_name())
	var out_dir: String = "user://stage6_test_tmp"
	DirAccess.make_dir_recursive_absolute(out_dir)

	var test_root := Node3D.new()
	test_root.name = "Stage6Root"
	root.add_child(test_root)

	var cam := Camera3D.new()
	cam.position = Vector3(0.0, 9.0, 16.0)
	test_root.add_child(cam)
	cam.make_current()
	cam.look_at(Vector3(0.0, 1.0, 0.0), Vector3.UP)

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-45.0, 35.0, 0.0)
	test_root.add_child(sun)

	var we := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.45, 0.65, 0.88)
	we.environment = env
	test_root.add_child(we)

	# -------------------------------------------------------------------------
	# 1. T031: Real C++ Voronoi Fracture (16 shards, positive volume, 0 NaN, support graph)
	# -------------------------------------------------------------------------
	var t0: int = Time.get_ticks_usec()
	var cells: Array = HybridVoronoiFracturer.fracture_box(Vector3(2.0, 2.0, 2.0), 16, 1337, 0.12)
	var voronoi_ms: float = float(Time.get_ticks_usec() - t0) / 1000.0

	var all_valid: bool = (cells.size() == 16)
	var total_vol: float = 0.0
	var grounded_ids := PackedInt32Array()
	var total_interior_faces: int = 0
	for c in cells:
		var d: Dictionary = c
		var vol: float = float(d.get("volume", 0.0))
		var com: Vector3 = d.get("center_of_mass", Vector3.ZERO)
		var mesh: ArrayMesh = d.get("mesh", null)
		total_interior_faces += int(d.get("interior_face_count", 0))
		if vol <= 0.0 or not is_finite(vol) or not com.is_finite() or mesh == null or mesh.get_surface_count() == 0:
			all_valid = false
		total_vol += vol
		if bool(d.get("grounded", false)):
			grounded_ids.append(int(d.get("cell_index", 0)))

	# Structural support graph: breaking all grounded cells leaves upper cells unsupported!
	var unsupported: PackedInt32Array = HybridVoronoiFracturer.evaluate_unsupported_cells(cells, grounded_ids)
	_check(
		all_valid and absf(total_vol - 8.0) < 0.25 and total_interior_faces >= 16 and grounded_ids.size() > 0 and unsupported.size() > 0,
		"T031 HybridVoronoiFracturer 16 Shards + Exact Volume + Support Graph",
		"shards=%d, vol=%.3f/8.000m3, interior_faces=%d, grounded=%d, unsupported_after_break=%d, time=%.2f ms" % [
			cells.size(), total_vol, total_interior_faces, grounded_ids.size(), unsupported.size(), voronoi_ms
		]
	)

	var dest := HybridDestructible3D.new()
	dest.object_extents = Vector3(2.0, 2.0, 2.0)
	dest.fragment_count = 16
	dest.use_voronoi_fracture = true
	dest.support_graph_enabled = true
	dest.position = Vector3(-5.0, 1.5, 0.0)
	test_root.add_child(dest)
	var frac_ok: bool = dest.fracture(Vector3(-5.0, 2.0, 0.0))
	_check(
		frac_ok and dest.is_fractured() and HybridDestructible3D.get_global_active_fragment_count() >= 4,
		"T031b HybridDestructible3D v2 Live Voronoi Spawn",
		"active_fragments=%d" % HybridDestructible3D.get_global_active_fragment_count()
	)

	# -------------------------------------------------------------------------
	# 2. T032: Localized 2.5D Shallow Water Fluids (slope propagation + mass conservation)
	# -------------------------------------------------------------------------
	var sw := HybridShallowWater3D.new()
	sw.auto_simulate = false
	sw.configure_grid(40, 40, Vector2(20.0, 20.0))
	sw.set_sloped_bed(-0.18, 0.0, 2.0)
	sw.position = Vector3(4.0, 0.0, 0.0)
	test_root.add_child(sw)
	sw.add_fluid_volume(Vector3(-2.0, 0.0, 0.0), 3.2, 1.4)

	var vol_init: float = sw.get_total_volume()
	var com_init: Vector2 = sw.get_fluid_center_of_mass_xz()
	for _s in range(45):
		sw.step_fluid(0.02)
	var vol_final: float = sw.get_total_volume()
	var com_final: Vector2 = sw.get_fluid_center_of_mass_xz()
	var sw_stats: Dictionary = sw.get_stats()
	var mass_err_pct: float = absf(vol_final - vol_init) * 100.0 / maxf(0.001, vol_init)
	_check(
		sw.has_finite_state() and vol_init > 5.0 and mass_err_pct < 1.0 and (com_final.x - com_init.x) > 1.0,
		"T032 HybridShallowWater3D Downslope Flow + Mass Conservation",
		"vol=%.2f->%.2f m3 (err=%.3f%%), com_x=%.2f->%.2f m, step=%.3f ms" % [
			vol_init, vol_final, mass_err_pct, com_init.x, com_final.x, float(sw_stats.get("last_step_ms", 0.0))
		]
	)

	if not _is_headless():
		await _wait_frames(4)
		var img: Image = root.get_viewport().get_texture().get_image()
		var png: String = out_dir.path_join("rx580_stage6_voronoi_shallow_water.png")
		img.save_png(png)
		var bpct: float = _analyze_black_pct(img)
		_check(
			bpct == 0.0,
			"T031+T032 Visual RX 580 Voronoi Shards + 2.5D Shallow Water Render",
			"Black=%.2f%%, Saved=%s" % [bpct, ProjectSettings.globalize_path(png)]
		)

	HybridDestructible3D.cleanup_all_fragments()
	dest.queue_free()
	sw.queue_free()

	# -------------------------------------------------------------------------
	# 3. T033: Bidirectional Collision in HybridRope3D & HybridCloth3D
	# -------------------------------------------------------------------------
	var rope := HybridRope3D.new()
	rope.segment_count = 10
	rope.rope_length = 6.0
	rope.position = Vector3(0.0, 5.0, 0.0)
	test_root.add_child(rope)

	var crate := RigidBody3D.new()
	crate.mass = 8.0
	crate.position = Vector3(3.0, 2.2, 0.0)
	test_root.add_child(crate)
	rope.attach_body_to_node(5, crate, 0.2)
	var mid_y_before: float = rope.get_node_position(5).y
	for _r in range(10):
		rope.step_rope(0.016)
	var mid_y_after: float = rope.get_node_position(5).y
	var rope_imp: Vector3 = rope.get_last_reaction_impulse()

	var cloth := HybridCloth3D.new()
	cloth.position = Vector3(0.0, 5.0, 4.0)
	test_root.add_child(cloth)
	var ball := RigidBody3D.new()
	ball.mass = 2.0
	ball.position = Vector3(1.0, 4.2, 4.0)
	test_root.add_child(ball)
	cloth.register_dynamic_collider(ball, 0.85)
	cloth.step_cloth(0.016)
	var cloth_imp: Vector3 = cloth.get_last_reaction_impulse()

	_check(
		rope.has_finite_state() and mid_y_after < mid_y_before and rope_imp.y > 0.1
		and cloth.has_finite_state() and cloth_imp.length() > 0.001,
		"T033 Bidirectional Collision Reaction in HybridRope3D & HybridCloth3D",
		"rope_sag=%.3f->%.3f, rope_imp_y=%.2f, cloth_imp=%.3f" % [mid_y_before, mid_y_after, rope_imp.y, cloth_imp.length()]
	)
	rope.queue_free()
	crate.queue_free()
	cloth.queue_free()
	ball.queue_free()

	# -------------------------------------------------------------------------
	# 4. T034: HybridSpringBoneManager SoA SIMD / Multithreaded (50 chains = 400 joints)
	# -------------------------------------------------------------------------
	var sb_mgr := HybridSpringBoneManager.new()
	sb_mgr.multithreaded = true
	test_root.add_child(sb_mgr)
	for i in range(50):
		sb_mgr.add_synthetic_chain(8, Vector3(float(i) * 0.5, 2.0, 0.0), 0.18, Vector3(4.5, 0.0, 1.2))
	var sum_ms: float = 0.0
	for _f in range(20):
		sb_mgr.step_all_chains(0.016)
		sum_ms += float(sb_mgr.get_stats().get("last_step_ms", 0.0))
	var avg_sb_ms: float = sum_ms / 20.0
	var sb_stats: Dictionary = sb_mgr.get_stats()
	_check(
		int(sb_stats.get("chain_count", 0)) == 50 and int(sb_stats.get("total_joints", 0)) == 400
		and sb_mgr.has_all_finite_states() and avg_sb_ms < 5.0,
		"T034 HybridSpringBoneManager 50 Chains (400 Joints) Multithreaded SoA",
		"avg_step=%.3f ms on Xeon, finite=true" % avg_sb_ms
	)
	sb_mgr.queue_free()

	# -------------------------------------------------------------------------
	# 5. T035: Pacejka Magic Formula Tires & Surface Friction (Asphalt vs Ice braking!)
	# -------------------------------------------------------------------------
	var make_road := func(x_pos: float, surf_name: String) -> StaticBody3D:
		var sb := StaticBody3D.new()
		sb.name = "Road_" + surf_name
		sb.set_meta("hybrid_surface_type", surf_name)
		var cs := CollisionShape3D.new()
		var bs := BoxShape3D.new()
		bs.size = Vector3(12.0, 1.0, 120.0)
		cs.shape = bs
		sb.add_child(cs)
		sb.position = Vector3(x_pos, -0.5, 0.0)
		test_root.add_child(sb)
		return sb

	var road_asphalt: StaticBody3D = make_road.call(-20.0, "asphalt")
	var road_ice: StaticBody3D = make_road.call(20.0, "ice")

	var make_car := func(x_pos: float) -> HybridVehicle3D:
		var car := HybridVehicle3D.new()
		car.pacejka_enabled = true
		var cs := CollisionShape3D.new()
		var bs := BoxShape3D.new()
		bs.size = Vector3(1.8, 0.6, 3.4)
		cs.shape = bs
		car.add_child(cs)
		car.position = Vector3(x_pos, 0.72, 20.0)
		car.linear_velocity = Vector3(0.0, 0.0, -20.0)
		car.set_brake(1.0)
		test_root.add_child(car)
		return car

	var car_asphalt: HybridVehicle3D = make_car.call(-20.0)
	var car_ice: HybridVehicle3D = make_car.call(20.0)
	await _wait_physics_frames(25)

	var spd_asphalt: float = car_asphalt.get_speed_kmh()
	var spd_ice: float = car_ice.get_speed_kmh()
	var f_asphalt: float = car_asphalt.evaluate_pacejka_force(0.20, 2500.0, HybridVehicle3D.get_friction_for_surface("asphalt"))
	var f_ice: float = car_ice.evaluate_pacejka_force(0.20, 2500.0, HybridVehicle3D.get_friction_for_surface("ice"))
	_check(
		car_asphalt.get_current_surface() == "asphalt" and car_ice.get_current_surface() == "ice"
		and spd_asphalt < spd_ice - 5.0 and f_asphalt > f_ice * 5.0,
		"T035 HybridVehicle3D v2 Pacejka Tires & Asphalt vs Ice Braking",
		"asphalt=%.1f km/h (mu=%.2f), ice=%.1f km/h (mu=%.2f), F_asph=%.0fN vs F_ice=%.0fN" % [
			spd_asphalt, car_asphalt.get_surface_friction(), spd_ice, car_ice.get_surface_friction(), f_asphalt, f_ice
		]
	)
	car_asphalt.queue_free()
	car_ice.queue_free()
	road_asphalt.queue_free()
	road_ice.queue_free()

	# -------------------------------------------------------------------------
	# 6. T036: HybridAsyncCollisionBuilder (off-thread HeightMap + ConcavePolygon)
	# -------------------------------------------------------------------------
	var acb := HybridAsyncCollisionBuilder.new()
	var hm_img := Image.create(64, 64, false, Image.FORMAT_RF)
	hm_img.fill(Color(0.5, 0.0, 0.0, 1.0))
	var hm_cs := CollisionShape3D.new()
	test_root.add_child(hm_cs)
	var req_hm: int = acb.build_heightmap_async(hm_img, 10.0, 0.0, hm_cs)

	var bm := BoxMesh.new()
	var cc_cs := CollisionShape3D.new()
	test_root.add_child(cc_cs)
	var req_cc: int = acb.build_concave_async(bm, cc_cs)

	var sh_hm: Shape3D = acb.wait_for_shape(req_hm)
	var sh_cc: Shape3D = acb.wait_for_shape(req_cc)
	_check(
		sh_hm is HeightMapShape3D and sh_cc is ConcavePolygonShape3D
		and hm_cs.shape == sh_hm and cc_cs.shape == sh_cc,
		"T036 HybridAsyncCollisionBuilder Off-Thread HeightMap + Concave",
		"completed=%d, last_worker=%.3f ms" % [int(acb.get_stats()["total_completed"]), float(acb.get_stats()["last_build_ms"])]
	)
	hm_cs.queue_free()
	cc_cs.queue_free()

	# -------------------------------------------------------------------------
	# 7. T037: HybridPhysicsIslandManager (hibernation + exact velocity restore)
	# -------------------------------------------------------------------------
	var islands := HybridPhysicsIslandManager.new()
	islands.cell_size = 64.0
	islands.active_radius_cells = 1
	test_root.add_child(islands)

	var near_rb := RigidBody3D.new()
	near_rb.position = Vector3(5.0, 2.0, 0.0)
	test_root.add_child(near_rb)

	var far_rb := RigidBody3D.new()
	far_rb.position = Vector3(320.0, 2.0, 0.0)
	far_rb.linear_velocity = Vector3(12.0, 0.0, -4.0)
	test_root.add_child(far_rb)

	islands.register_body(near_rb)
	islands.register_body(far_rb)
	islands.update_active_origin(Vector3.ZERO)
	var hib_far_ok: bool = islands.is_body_hibernated(far_rb) and not islands.is_body_hibernated(near_rb) and far_rb.freeze
	islands.update_active_origin(Vector3(320.0, 2.0, 0.0))
	var wake_far_ok: bool = not islands.is_body_hibernated(far_rb) and not far_rb.freeze and far_rb.linear_velocity.distance_to(Vector3(12.0, 0.0, -4.0)) < 0.01
	_check(
		hib_far_ok and wake_far_ok,
		"T037 HybridPhysicsIslandManager Spatial Hibernation & Velocity Restore",
		"hibernated_far=%s, woken_restored_vel=%s" % [str(hib_far_ok), str(wake_far_ok)]
	)
	near_rb.queue_free()
	far_rb.queue_free()
	islands.queue_free()

	# -------------------------------------------------------------------------
	# 8. T038: Continuous Swept Capsule Combat (0.05m ultra-thin hurtbox, 0% tunneling!)
	# -------------------------------------------------------------------------
	var hurtbox := HybridHurtbox3D.new()
	var hb_cs := CollisionShape3D.new()
	var hb_box := BoxShape3D.new()
	hb_box.size = Vector3(0.05, 1.8, 0.6) # Razor-thin 0.05m hurtbox!
	hb_cs.shape = hb_box
	hurtbox.add_child(hb_cs)
	hurtbox.position = Vector3(0.0, 1.0, 0.0)
	test_root.add_child(hurtbox)

	var sword := HybridHitbox3D.new()
	sword.damage = 42.0
	sword.swept_detection_enabled = true
	sword.sweep_radius = 0.06
	sword.position = Vector3(-5.0, 1.0, 0.0)
	test_root.add_child(sword)
	sword.begin_swing(1, 42.0)

	# 10-meter ultra-fast 1-frame swing crossing the 0.05m hurtbox completely!
	var hits_swept: int = HybridCombatKit.swept_capsule_hit_check(sword, Vector3(-5.0, 1.0, 0.0), Vector3(5.0, 1.0, 0.0), 0.06)
	sword.end_swing()
	_check(
		hits_swept == 1 and hurtbox.get_total_hits_received() == 1 and absf(hurtbox.get_last_damage_taken() - 42.0) < 0.01,
		"T038 Continuous Swept Capsule Combat (0.05m Hurtbox, 10m 1-Frame Swing)",
		"swept_hits=%d, total_received=%d, dmg=%.1f" % [hits_swept, hurtbox.get_total_hits_received(), hurtbox.get_last_damage_taken()]
	)
	sword.queue_free()
	hurtbox.queue_free()

	# -------------------------------------------------------------------------
	# 9. T039: HybridAdaptivePhysicsStepper
	# -------------------------------------------------------------------------
	var stepper := HybridAdaptivePhysicsStepper.new()
	stepper.base_substeps = 1
	stepper.boost_substeps = 4
	stepper.energy_threshold = 40.0
	test_root.add_child(stepper)
	var base_s: int = stepper.get_current_substeps()
	stepper.notify_high_energy_contact(125.0)
	var boost_s: int = stepper.get_current_substeps()
	stepper.step_adaptive(1.0)
	var settled_s: int = stepper.get_current_substeps()
	_check(
		base_s == 1 and boost_s == 4 and settled_s == 1,
		"T039 HybridAdaptivePhysicsStepper High-Energy Boost & Cooldown",
		"substeps: %d -> %d -> %d" % [base_s, boost_s, settled_s]
	)
	stepper.queue_free()

	# -------------------------------------------------------------------------
	# 10. T040: HybridPhysicsRecorder (Record + JSON Save/Load + Deterministic Playback)
	# -------------------------------------------------------------------------
	var rec_body := RigidBody3D.new()
	rec_body.freeze = true
	rec_body.position = Vector3(1.0, 2.0, 3.0)
	test_root.add_child(rec_body)

	var rec := HybridPhysicsRecorder.new()
	test_root.add_child(rec)
	rec.track_body(rec_body)
	rec.start_recording()
	for f in range(10):
		rec_body.position = Vector3(1.0 + float(f) * 0.5, 2.0, 3.0)
		rec_body.linear_velocity = Vector3(30.0, 0.0, 0.0)
		rec.record_step(0.016, Vector3(10.0, 0.0, 0.0))
	rec.stop_recording()

	var rec_path: String = out_dir.path_join("physics_capture.json")
	var err_save: Error = rec.save_recording_json(rec_path)
	rec_body.position = Vector3(99.0, 99.0, 99.0)
	var err_load: Error = rec.load_recording_json(rec_path)
	rec.start_playback()
	var pos_init_restored: Vector3 = rec_body.position
	rec.seek_frame(9)
	var pos_f9_restored: Vector3 = rec_body.position
	_check(
		err_save == OK and err_load == OK and rec.get_recorded_frame_count() == 10
		and pos_init_restored.distance_to(Vector3(1.0, 2.0, 3.0)) < 0.01
		and pos_f9_restored.distance_to(Vector3(5.5, 2.0, 3.0)) < 0.01,
		"T040 HybridPhysicsRecorder Capture, JSON Round-Trip & Deterministic Replay",
		"frames=%d, init=%s, frame9=%s" % [rec.get_recorded_frame_count(), str(pos_init_restored), str(pos_f9_restored)]
	)
	rec.queue_free()
	rec_body.queue_free()

	test_root.queue_free()
	await _wait_frames(2)

	print("=== STAGE 6 SUMMARY: %d passed, %d failure(s) ===" % [passed, failed])
	quit(0 if failed == 0 else 1)
