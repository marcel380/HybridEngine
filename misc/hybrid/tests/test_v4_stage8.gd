extends SceneTree

# Hybridengine 4.0.0 — Stage 8/10 Verification Suite (T051-T060 + P031-P040)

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
	print("=== HYBRIDENGINE 4.0.0 STAGE 8 VERIFICATION (T051-T060 + P031-P040) ===")

	# ------------------------------------------------------------------
	# 1. T056: HybridCrowdManager v2 — 500 agents multithreaded spatial-hash RVO2
	# ------------------------------------------------------------------
	var crowd := HybridCrowdManager.new()
	root.add_child(crowd)
	crowd.set_multithreaded(true)
	for i in range(500):
		var col := i % 25
		var row := int(i / 25)
		var pos := Vector3(float(col) * 2.0, 0.0, float(row) * 2.0)
		var goal := Vector3(float(24 - col) * 2.0, 0.0, float(19 - row) * 2.0)
		var aid := crowd.register_agent(pos, 0.45, 3.2)
		crowd.set_agent_goal(aid, goal)

	var crowd_ms_sum := 0.0
	var steps := 10
	for _s in range(steps):
		crowd.step_crowd(0.016)
		crowd_ms_sum += crowd.get_last_step_ms()
	var crowd_avg_ms := crowd_ms_sum / float(steps)
	var overlaps := crowd.get_overlap_count()
	_check(crowd.get_agent_count() == 500 and crowd.has_finite_state() and overlaps == 0 and crowd_avg_ms < 5.0,
		"T056 HybridCrowdManager v2 (500 agents MT)",
		"avg=%.3f ms/frame, overlaps=%d, finite=%s" % [crowd_avg_ms, overlaps, str(crowd.has_finite_state())])
	crowd.queue_free()

	# ------------------------------------------------------------------
	# 2. T052: HybridOffscreenNPCSim — 500 NPCs + radius materialization
	# ------------------------------------------------------------------
	var offsim := HybridOffscreenNPCSim.new()
	root.add_child(offsim)
	offsim.populate_town(500, Vector3.ZERO, 150.0)
	offsim.set_materialization_radii(45.0, 55.0)
	var sim_near: Dictionary = offsim.update_simulation(0.5, Vector3.ZERO, 10.0, false)
	var mat_near: int = int(sim_near["materialized_count"])
	var sim_far: Dictionary = offsim.update_simulation(0.5, Vector3(600.0, 0.0, 600.0), 10.0, false)
	var mat_far: int = int(sim_far["materialized_count"])
	_check(offsim.get_npc_count() == 500 and mat_near > 10 and mat_near < 500 and mat_far == 0,
		"T052 HybridOffscreenNPCSim (500 NPCs)",
		"near_mat=%d, far_mat=%d, step=%.3f ms" % [mat_near, mat_far, float(sim_near["update_ms"])])
	offsim.queue_free()

	# ------------------------------------------------------------------
	# 3. T054: HybridSmartObject3D — Concurrent atomic slot reservation
	# ------------------------------------------------------------------
	var bench := HybridSmartObject3D.new()
	root.add_child(bench)
	bench.configure_slots(4, &"Sit", 1.5)
	var threads: Array = []
	var results: Array = []
	results.resize(16)
	for t_idx in range(16):
		var th := Thread.new()
		threads.append(th)
		var npc_id := 100 + t_idx
		th.start(func():
			return bench.try_reserve(npc_id)
		)
	var winners := {}
	var dup_slot := false
	for t_idx in range(16):
		var slot: int = threads[t_idx].wait_to_finish()
		if slot >= 0:
			if winners.has(slot):
				dup_slot = true
			winners[slot] = 100 + t_idx
	var avail_full := bench.get_available_slot_count()
	bench.release_all()
	var avail_after := bench.get_available_slot_count()
	_check(winners.size() == 4 and not dup_slot and avail_full == 0 and avail_after == 4,
		"T054 HybridSmartObject3D (16 concurrent threads -> 4 atomic slots)",
		"winners=%d, dup=%s, avail_full=%d, avail_after=%d" % [winners.size(), str(dup_slot), avail_full, avail_after])
	bench.queue_free()

	# ------------------------------------------------------------------
	# 4. T053: HybridEQS — Chooses tactical cover behind wall
	# ------------------------------------------------------------------
	var eqs := HybridEQS.new()
	var threat_pos := Vector3(0.0, 0.0, 0.0)
	var wall := AABB(Vector3(5.0, 0.0, -2.5), Vector3(1.0, 3.0, 5.0))
	var obstacles: Array[AABB] = [wall]
	var candidates := eqs.generate_ring_points(Vector3(5.5, 0.0, 0.0), 2.0, 6.0, 2, 16)
	var cover_pts := eqs.generate_cover_points(threat_pos, obstacles, 1.5)
	for p in cover_pts:
		candidates.append(p)
	var eqs_res: Dictionary = eqs.evaluate_points(candidates, Vector3(6.5, 0.0, 3.0), threat_pos, {
		"optimal_distance": 8.0,
		"cover_weight": 5.0,
		"distance_weight": 1.0,
	}, obstacles)
	var best_pt: Vector3 = eqs_res["best_point"]
	_check(bool(eqs_res["best_has_cover"]) and best_pt.x > 6.0,
		"T053 HybridEQS (cover behind wall)",
		"best=%s, cover=%s, query=%.3f ms" % [str(best_pt), str(eqs_res["best_has_cover"]), float(eqs_res["query_ms"])])

	# ------------------------------------------------------------------
	# 5. T057: HybridGOAPPlanner — Optimal 4-step tactical plan + BT blackboard
	# ------------------------------------------------------------------
	var goap := HybridGOAPPlanner.new()
	goap.add_action(&"FindAmmo", {"has_ammo": false}, {"has_ammo": true}, 1.0)
	goap.add_action(&"ReloadWeapon", {"has_ammo": true, "weapon_loaded": false}, {"weapon_loaded": true}, 1.0)
	goap.add_action(&"MoveToVantage", {"weapon_loaded": true, "in_range": false}, {"in_range": true}, 1.5)
	goap.add_action(&"EliminateTarget", {"weapon_loaded": true, "in_range": true}, {"target_eliminated": true}, 1.0)
	goap.add_action(&"RecklessCharge", {"has_ammo": false}, {"target_eliminated": true}, 25.0)
	var plan: Dictionary = goap.plan(
		{"has_ammo": false, "weapon_loaded": false, "in_range": false, "target_eliminated": false},
		{"target_eliminated": true}
	)
	var plan_actions: PackedStringArray = plan["actions"]
	var bt := HybridBehaviorTree.new()
	root.add_child(bt)
	var bb_ok := goap.apply_plan_to_bt(bt, plan, &"goap_plan")
	_check(bool(plan["found"]) and plan_actions.size() == 4 and float(plan["total_cost"]) < 5.0 and bb_ok,
		"T057 HybridGOAPPlanner (4-step optimal plan)",
		"actions=%s, cost=%.1f, plan=%.3f ms" % [str(plan_actions), float(plan["total_cost"]), float(plan["plan_ms"])])
	bt.queue_free()

	# ------------------------------------------------------------------
	# 6. T055: HybridHPAStar — 4+ km route in < 1 ms
	# ------------------------------------------------------------------
	var hpa := HybridHPAStar.new()
	var blocked_mtns: Array[AABB] = [AABB(Vector3(1536.0, -50.0, 1024.0), Vector3(512.0, 200.0, 1536.0))]
	var build_info: Dictionary = hpa.build_grid_regions(4096.0, 256.0, blocked_mtns)
	var route: Dictionary = hpa.find_path(Vector3(80.0, 0.0, 80.0), Vector3(3980.0, 0.0, 3980.0))
	_check(bool(route["found"]) and float(route["distance_m"]) >= 4000.0 and float(route["query_ms"]) < 1.0,
		"T055 HybridHPAStar (4+ km macro path)",
		"dist=%.1f m, query=%.3f ms, portals=%d, expanded=%d" % [float(route["distance_m"]), float(route["query_ms"]), int(build_info["portal_count"]), int(route["nodes_expanded"])])

	# ------------------------------------------------------------------
	# 7. T051: HybridNavTileCache3D — Dynamic obstacle + destructible fracture rebuild
	# ------------------------------------------------------------------
	var nav_cache := HybridNavTileCache3D.new()
	root.add_child(nav_cache)
	nav_cache.configure_grid(8.0, 8, 8, 8, Vector3.ZERO)
	var open_before := nav_cache.is_point_walkable(Vector3(12.0, 0.0, 12.0))
	var obs_id := nav_cache.add_obstacle(AABB(Vector3(10.0, 0.0, 10.0), Vector3(4.0, 3.0, 4.0)))
	nav_cache.wait_all_tiles()
	var blocked_mid := not nav_cache.is_point_walkable(Vector3(12.0, 0.0, 12.0))
	var dummy_wall := Node3D.new()
	root.add_child(dummy_wall)
	dummy_wall.position = Vector3(12.0, 0.0, 12.0)
	var cleared_cnt := nav_cache.on_destructible_fractured(dummy_wall)
	nav_cache.wait_all_tiles()
	var open_after := nav_cache.is_point_walkable(Vector3(12.0, 0.0, 12.0))
	_check(open_before and blocked_mid and cleared_cnt == 1 and open_after and nav_cache.get_rebuilt_tile_count() > 0,
		"T051 HybridNavTileCache3D (dynamic tile rebuild)",
		"obs_id=%d, cleared=%d, rebuilt_tiles=%d, last=%.3f ms" % [obs_id, cleared_cnt, nav_cache.get_rebuilt_tile_count(), nav_cache.get_last_rebuild_ms()])
	dummy_wall.queue_free()
	nav_cache.queue_free()

	# ------------------------------------------------------------------
	# 8. T058: HybridFactionBlackboard + T059: HybridAISense3D v2 + T060: ReplayTimeline
	# ------------------------------------------------------------------
	var fbb := HybridFactionBlackboard.new()
	root.add_child(fbb)
	fbb.report_threat(&"CityGuard", Vector3(0.0, 0.0, 0.0), Vector3(12.0, 0.0, 5.0), &"bandit_1", 40.0, 0.95)
	var near_intel := fbb.query_faction_intel(&"CityGuard", Vector3(20.0, 0.0, 0.0))
	var far_intel := fbb.query_faction_intel(&"CityGuard", Vector3(90.0, 0.0, 0.0))
	fbb.set_reputation(&"CityGuard", &"player", 25.0)
	fbb.modify_reputation(&"CityGuard", &"player", -40.0)
	_check(near_intel.size() == 1 and far_intel.size() == 0 and is_equal_approx(fbb.get_reputation(&"CityGuard", &"player"), -15.0),
		"T058 HybridFactionBlackboard",
		"near=%d, far=%d, rep=%.1f" % [near_intel.size(), far_intel.size(), fbb.get_reputation(&"CityGuard", &"player")])
	fbb.queue_free()

	var sense := HybridAISense3D.new()
	root.add_child(sense)
	sense.set_environment_modifiers(1.0, 0.0, 0.0)
	var day_view := sense.get_effective_view_distance()
	var dry_hear := sense.get_effective_hearing_radius()
	sense.set_environment_modifiers(0.1, 0.9, 1.0)
	var storm_view := sense.get_effective_view_distance()
	var rain_hear := sense.get_effective_hearing_radius()
	sense.position = Vector3(3.0, 0.0, 3.0)
	sense.record_track_point(Vector3(2.0, 0.0, 2.0), &"player", 10.0)
	sense.record_track_point(Vector3(4.0, 0.0, 4.0), &"player", 20.0)
	var freshest: Dictionary = sense.find_freshest_track(12.0)
	sense.step_tracks(30.0)
	var after_decay: Dictionary = sense.find_freshest_track(12.0)
	_check(storm_view < day_view * 0.5 and rain_hear < dry_hear * 0.6 and bool(freshest.get("found", false)) and not bool(after_decay.get("found", false)),
		"T059 HybridAISense3D v2 (light/fog/rain + tracks)",
		"view %.1f->%.1f m, hear %.1f->%.1f m" % [day_view, storm_view, dry_hear, rain_hear])
	sense.queue_free()

	var timeline := HybridAIReplayTimeline.new()
	root.add_child(timeline)
	timeline.set_capacity(32)
	timeline.record_decision(&"Guard_1", &"GOAP", "ReloadWeapon", 0.92, {"ammo": 0})
	timeline.record_decision(&"Guard_2", &"EQS", "TakeCover", 4.75, {"wall": true})
	var g1_log := timeline.get_recent_decisions(&"Guard_1", 10)
	var json_str := timeline.export_timeline_json()
	_check(g1_log.size() == 1 and json_str.contains("ReloadWeapon") and json_str.contains("TakeCover"),
		"T060 HybridAIReplayTimeline",
		"entries=%d, json_len=%d" % [timeline.get_entry_count(), json_str.length()])
	timeline.queue_free()

	# ------------------------------------------------------------------
	# 9. P036: HybridLootTable — 10,000-roll statistical simulation
	# ------------------------------------------------------------------
	var loot := HybridLootTable.new()
	loot.add_entry(&"Herb", 70.0, 1, 3)
	loot.add_entry(&"Ruby", 25.0, 1, 1)
	loot.add_entry(&"DragonBlade", 5.0, 1, 1)
	var sim_loot: Dictionary = loot.simulate_rolls(10000, 4242)
	var loot_items: Dictionary = sim_loot["items"]
	var total_drops := int(loot_items[&"Herb"]["drops"]) + int(loot_items[&"Ruby"]["drops"]) + int(loot_items[&"DragonBlade"]["drops"])
	_check(total_drops == 10000 and bool(sim_loot["within_tolerance"]),
		"P036 HybridLootTable (10,000 rolls)",
		"max_err=%.3f%%, Herb=%.2f%%, Ruby=%.2f%%, Blade=%.2f%%" % [
			float(sim_loot["max_error_pct"]),
			float(loot_items[&"Herb"]["observed_pct"]),
			float(loot_items[&"Ruby"]["observed_pct"]),
			float(loot_items[&"DragonBlade"]["observed_pct"])
		])

	# ------------------------------------------------------------------
	# 10. P031: HybridDataTable round-trip + P039: HybridShopInventory buy/sell/craft
	# ------------------------------------------------------------------
	var dt := HybridDataTable.new()
	dt.set_columns(PackedStringArray(["id", "buy_price", "sell_price", "daily_stock", "category"]))
	dt.set_row(&"iron_ore", {"id": "iron_ore", "buy_price": 20, "sell_price": 10, "daily_stock": 15, "category": "Material"})
	dt.set_row(&"wood_plank", {"id": "wood_plank", "buy_price": 10, "sell_price": 5, "daily_stock": 20, "category": "Material"})
	var csv_str := dt.export_csv_string()
	var dt2 := HybridDataTable.new()
	var csv_err := dt2.import_csv_string(csv_str)
	var json_tbl := dt2.export_json_string()
	var dt3 := HybridDataTable.new()
	var json_err := dt3.import_json_string(json_tbl)
	_check(csv_err == OK and json_err == OK and dt3.get_row_count() == 2 and int(dt3.get_row(&"iron_ore")["buy_price"]) == 20,
		"P031 HybridDataTable CSV/JSON round-trip",
		"rows=%d" % dt3.get_row_count())

	var inv := HybridInventory.new()
	var shop := HybridShopInventory.new()
	root.add_child(inv)
	root.add_child(shop)
	var imported_cnt := shop.import_from_data_table(dt3)
	var buy_ore: Dictionary = shop.buy_item(&"iron_ore", 2, 100, inv)
	var buy_wood: Dictionary = shop.buy_item(&"wood_plank", 1, int(buy_ore["remaining_gold"]), inv)
	shop.register_craft_recipe(&"iron_sword", {"iron_ore": 2, "wood_plank": 1}, &"iron_sword", 1, 15)
	var craft_res: Dictionary = shop.craft_item(&"iron_sword", int(buy_wood["remaining_gold"]), inv)
	shop.add_shop_item(&"iron_sword", 120, 60, 2, &"Weapon")
	var sell_res: Dictionary = shop.sell_item(&"iron_sword", 1, inv)
	shop.reset_daily_stock()
	_check(imported_cnt == 2 and bool(buy_ore["success"]) and bool(buy_wood["success"]) and bool(craft_res["success"]) and bool(sell_res["success"]) and int(sell_res["gold_earned"]) == 60 and shop.get_stock(&"iron_ore") == 15,
		"P039 HybridShopInventory (buy/craft/sell/restock)",
		"gold_after_craft=%d, sell_earned=%d, ore_restocked=%d" % [int(craft_res["remaining_gold"]), int(sell_res["gold_earned"]), shop.get_stock(&"iron_ore")])

	# ------------------------------------------------------------------
	# 11. P037: HybridEnemyWizard + P040: HybridLiveGameInspector
	# ------------------------------------------------------------------
	var wiz := HybridEnemyWizard.new()
	var wiz_res: Dictionary = wiz.create_enemy_scene("ShadowKnight", 240.0, 35.0, loot, "user://test_shadow_knight.tscn")
	var enemy_ok := false
	if bool(wiz_res["success"]):
		var ps: PackedScene = wiz_res["packed_scene"]
		var inst := ps.instantiate()
		if inst:
			var attrs := inst.get_node_or_null("Attributes")
			enemy_ok = attrs != null and is_equal_approx(attrs.get_value(&"hp"), 240.0) and inst.has_meta("hybrid_loot_table")
			inst.free()
	_check(bool(wiz_res["success"]) and enemy_ok and int(wiz_res["node_count"]) >= 6,
		"P037 HybridEnemyWizard (.tscn generation)",
		"nodes=%d, classes=%s" % [int(wiz_res["node_count"]), str(wiz_res["child_classes"])])

	var inspector := HybridLiveGameInspector.new()
	var test_attrs := HybridAttributeSet.new()
	test_attrs.define_attribute(&"hp", 100.0, 0.0, 500.0)
	root.add_child(inspector)
	root.add_child(test_attrs)
	var snap: Dictionary = inspector.inspect_world(root)
	var edit_attr_ok := inspector.set_live_attribute(test_attrs, &"hp", 333.0)
	var grant_ok := inspector.grant_live_item(inv, &"potion", 5)
	_check(int(snap["node_count"]) > 0 and (snap["inventories"] as Array).size() >= 1 and edit_attr_ok and is_equal_approx(test_attrs.get_value(&"hp"), 333.0) and grant_ok and inv.get_item_count(&"potion") == 5,
		"P040 HybridLiveGameInspector",
		"nodes=%d, hp=%.1f, potions=%d" % [int(snap["node_count"]), test_attrs.get_value(&"hp"), inv.get_item_count(&"potion")])

	inv.queue_free()
	shop.queue_free()
	inspector.queue_free()
	test_attrs.queue_free()

	print("=== STAGE 8 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures])
	quit(0 if failures == 0 else 1)
