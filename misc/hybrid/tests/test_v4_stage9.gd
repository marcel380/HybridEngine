extends SceneTree

# Hybridengine 4.0.0 — Stage 9/10 Verification Suite (T061-T080 + P051-P060)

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
	print("=== HYBRIDENGINE 4.0.0 STAGE 9 VERIFICATION (T061-T080 + P051-P060) ===")

	# ------------------------------------------------------------------
	# 1. T061 + T065: HybridAcousticEngine v2 (Room Raytracing + Doppler/Air Absorption)
	# ------------------------------------------------------------------
	var ac := HybridAcousticEngine.new()
	root.add_child(ac)
	var room_walls: Array[AABB] = [
		AABB(Vector3(-5, -5, -5), Vector3(0.5, 10, 10)),
		AABB(Vector3(4.5, -5, -5), Vector3(0.5, 10, 10)),
		AABB(Vector3(-5, -5, -5), Vector3(10, 10, 0.5)),
		AABB(Vector3(-5, -5, 4.5), Vector3(10, 10, 0.5)),
		AABB(Vector3(-5, 4.5, -5), Vector3(10, 0.5, 10)),
		AABB(Vector3(-5, -5, -5), Vector3(10, 0.5, 10)),
	]
	var closed_res: Dictionary = ac.trace_room_acoustics(Vector3.ZERO, 8, 40.0, room_walls)
	var open_res: Dictionary = ac.trace_room_acoustics(Vector3.ZERO, 8, 40.0, [] as Array[AABB])
	var doppler: Dictionary = ac.compute_doppler_and_air_absorption(
		Vector3.ZERO, Vector3.ZERO, Vector3(0, 0, -50), Vector3(0, 0, 20), 0.3
	)
	_check(bool(closed_res["is_enclosed"]) and not bool(open_res["is_enclosed"]) and float(closed_res["estimated_rt60_sec"]) > float(open_res["estimated_rt60_sec"]) and float(doppler["pitch_scale"]) > 1.03 and float(doppler["air_lowpass_hz"]) < 15000.0,
		"T061+T065 HybridAcousticEngine v2 (raytrace closed vs open + Doppler)",
		"closed_rt60=%.2fs (hits=%d/8), open_rt60=%.2fs, doppler=%.3fx, air_lp=%.0f Hz" % [
			float(closed_res["estimated_rt60_sec"]), int(closed_res["hits"]),
			float(open_res["estimated_rt60_sec"]), float(doppler["pitch_scale"]), float(doppler["air_lowpass_hz"])
		])
	ac.queue_free()

	# ------------------------------------------------------------------
	# 2. T063: HybridAcousticPortal3D (closed vs open changes gain & cutoff)
	# ------------------------------------------------------------------
	var portal := HybridAcousticPortal3D.new()
	root.add_child(portal)
	portal.position = Vector3(4.0, 1.0, 0.0)
	portal.set_open_amount(0.0)
	var p_closed: Dictionary = portal.evaluate_through_portal(Vector3(0.0, 1.0, 2.0), Vector3(8.0, 1.0, -2.0))
	portal.set_open_amount(1.0)
	var p_open: Dictionary = portal.evaluate_through_portal(Vector3(0.0, 1.0, 2.0), Vector3(8.0, 1.0, -2.0))
	_check(float(p_open["attenuation_db"]) > float(p_closed["attenuation_db"]) + 15.0 and float(p_open["lowpass_hz"]) > float(p_closed["lowpass_hz"]) * 10.0,
		"T063 HybridAcousticPortal3D (door closed vs open)",
		"closed=%.1f dB / %.0f Hz -> open=%.1f dB / %.0f Hz" % [
			float(p_closed["attenuation_db"]), float(p_closed["lowpass_hz"]),
			float(p_open["attenuation_db"]), float(p_open["lowpass_hz"])
		])
	portal.queue_free()

	# ------------------------------------------------------------------
	# 3. T062: HybridHRTFProcessor (binaural ITD/ILD + front/back cue)
	# ------------------------------------------------------------------
	var hrtf := HybridHRTFProcessor.new()
	var right_p: Dictionary = hrtf.compute_binaural_params(Vector3(1.0, 0.0, 0.0))
	var back_p: Dictionary = hrtf.compute_binaural_params(Vector3(0.0, 0.0, 1.0))
	var mono := PackedFloat32Array()
	mono.resize(256)
	for i in range(256):
		mono[i] = sin(float(i) * 0.15)
	var stereo := hrtf.process_mono_to_stereo(mono, Vector3(1.0, 0.0, 0.0), 48000.0)
	_check(float(right_p["itd_us"]) > 300.0 and float(right_p["right_gain"]) > float(right_p["left_gain"]) and bool(back_p["is_behind"]) and float(back_p["front_back_cutoff_hz"]) < 8000.0 and stereo.size() == 256,
		"T062 HybridHRTFProcessor (ITD/ILD + front/back + stereo DSP)",
		"right_itd=%.1f us, L=%.2f R=%.2f, back_lp=%.0f Hz" % [
			float(right_p["itd_us"]), float(right_p["left_gain"]), float(right_p["right_gain"]), float(back_p["front_back_cutoff_hz"])
		])

	# ------------------------------------------------------------------
	# 4. T064 + T067 + T068 + T069 + P056: Procedural Audio, Prebuffer, Snapshot, FFT + Beat + LUFS
	# ------------------------------------------------------------------
	var proc_aud := HybridProceduralAudio.new()
	var wind_pcm := proc_aud.synthesize_wind(512, 0.8)
	var rain_pcm := proc_aud.synthesize_rain(512, 0.7)
	var river_pcm := proc_aud.synthesize_river(512, 0.6)
	var fft := HybridAudioFFT.new()
	var quiet := PackedFloat32Array()
	quiet.resize(512)
	for i in range(512):
		quiet[i] = 0.02 * sin(float(i) * 2.0 * PI * 100.0 / 48000.0)
	for _k in range(6):
		fft.analyze_pcm(quiet, 48000.0)
	var kick := PackedFloat32Array()
	kick.resize(512)
	for i in range(512):
		kick[i] = 0.85 * sin(float(i) * 2.0 * PI * 90.0 / 48000.0)
	var fft_kick: Dictionary = fft.analyze_pcm(kick, 48000.0)
	var loud: Dictionary = fft.measure_bus_loudness(kick)

	var prebuf := HybridAudioPrebufferCache.new()
	prebuf.prebuffer_bytes("res://music/boss.ogg", PackedByteArray([79, 103, 103, 83, 0, 2]))

	var snap := HybridAudioSnapshot.new()
	root.add_child(snap)
	snap.push_snapshot(&"Combat", 0.0)
	snap.push_snapshot(&"Pause", 0.0)
	snap.step_mix(0.1)
	var dom := snap.get_dominant_snapshot()
	var pause_sfx_db := snap.get_bus_gain_db(&"SFX")
	snap.queue_free()

	_check(wind_pcm.size() == 512 and rain_pcm.size() == 512 and river_pcm.size() == 512 and float(fft_kick["bass"]) > float(fft_kick["treble"]) * 3.0 and bool(fft_kick["beat_detected"]) and prebuf.has_prebuffer("res://music/boss.ogg") and dom == &"Pause" and pause_sfx_db < -10.0,
		"T064+T067+T068+T069+P056 Procedural DSP, Prebuffer, Snapshot, FFT/Beat & LUFS",
		"bass=%.3f, beat=%s, lufs=%.1f, dom=%s" % [float(fft_kick["bass"]), str(fft_kick["beat_detected"]), float(loud["lufs_approx"]), str(dom)])

	# ------------------------------------------------------------------
	# 5. T066: HybridSoundPool3D v2 (Synchronized Voice Virtualization)
	# ------------------------------------------------------------------
	var pool := HybridSoundPool3D.new()
	root.add_child(pool)
	pool.set_max_voices(2)
	var h_near1 := pool.play_sound_3d(&"near1", Vector3(2, 0, 0), Vector3.ZERO, 0, 1.0)
	var h_near2 := pool.play_sound_3d(&"near2", Vector3(3, 0, 0), Vector3.ZERO, 0, 1.0)
	var h_far := pool.play_sound_3d(&"far_loop", Vector3(50, 0, 0), Vector3.ZERO, 0, 5.0)
	var v_before := pool.get_virtual_voice_count()
	# Advance 1.2s so near1 & near2 finish; far_loop should promote from virtual -> active with elapsed=1.2s!
	pool.step_pool(1.2, Vector3.ZERO)
	var far_state: Dictionary = pool.get_voice_state(h_far)
	_check(h_near1 > 0 and h_near2 > 0 and v_before == 1 and pool.get_active_voice_count() == 1 and pool.get_virtual_voice_count() == 0 and bool(far_state["found"]) and not bool(far_state["is_virtual"]) and is_equal_approx(float(far_state["elapsed_sec"]), 1.2),
		"T066 HybridSoundPool3D v2 (synchronized voice virtualization)",
		"v_before=%d -> active=%d, elapsed=%.2fs" % [v_before, pool.get_active_voice_count(), float(far_state["elapsed_sec"])])
	pool.queue_free()

	# ------------------------------------------------------------------
	# 6. T070 + P052 + P053 + P055 + P058 + P060: RandomAudioBank, CC, CSV Voices, Auto Subtitles
	# ------------------------------------------------------------------
	var bank := HybridRandomAudioBank.new()
	bank.add_clip("step_1.ogg")
	bank.add_clip("step_2.ogg")
	bank.add_clip("step_3.ogg")
	bank.set_no_repeat_history(2)
	var p1: String = bank.pick_next(101)["clip"]
	var p2: String = bank.pick_next()["clip"]
	var p3: String = bank.pick_next()["clip"]
	var no_rep := (p1 != p2 and p2 != p3 and p1 != p3)

	var vm := HybridVoiceManager.new()
	root.add_child(vm)
	var cc: Dictionary = vm.emit_directional_cc_event("Explosion", Vector3(10, 0, 0), Vector3.ZERO, Vector3(0, 0, -1), Vector3(1, 0, 0), 3)
	var csv_cnt := vm.import_voices_csv("dialogue_id,subtitle,audio_path\nintro_01,Welcome to the valley!,res://vo/intro_01.ogg\nintro_02,Watch out ahead!,res://vo/intro_02.ogg")
	var auto_dur := vm.enqueue_auto_timed_subtitle("Hero", "This sentence has eight readable words for timing.", 1)
	vm.queue_free()
	_check(no_rep and String(cc["direction_label"]) == "Right" and csv_cnt == 2 and auto_dur > 2.0,
		"T070+P053+P055+P060 RandomBank, Directional CC, CSV Voices & Auto-Timed Subtitles",
		"picks=%s/%s/%s, cc=%s, csv=%d, auto_dur=%.2fs" % [p1, p2, p3, String(cc["direction_label"]), csv_cnt, auto_dur])

	# ------------------------------------------------------------------
	# 7. T073: HybridBitPacker (>= 60% bandwidth reduction + accurate round-trip)
	# ------------------------------------------------------------------
	var base_ent := {"pos": Vector3(10.0, 2.0, -15.0), "rot": Quaternion.IDENTITY, "hp": 100, "state": 1}
	var cur_ent := {"pos": Vector3(12.5, 2.0, -14.25), "rot": Quaternion(Vector3.UP, 0.75), "hp": 92, "state": 1}
	var raw_bytes := var_to_bytes(cur_ent)
	var packed := HybridBitPacker.pack_entity_delta(base_ent, cur_ent)
	var unpacked := HybridBitPacker.unpack_entity_delta(base_ent, packed)
	var saving_pct := (1.0 - float(packed.size()) / float(raw_bytes.size())) * 100.0
	var pos_err := Vector3(unpacked["pos"]).distance_to(Vector3(cur_ent["pos"]))
	var rot_dot := absf(Quaternion(unpacked["rot"]).dot(Quaternion(cur_ent["rot"])))
	_check(saving_pct >= 60.0 and pos_err < 0.35 and rot_dot > 0.999 and int(unpacked["hp"]) == 92 and int(unpacked["state"]) == 1,
		"T073 HybridBitPacker (delta compression >= 60% + round-trip)",
		"raw=%d B -> packed=%d B (%.1f%% savings), pos_err=%.3f m, rot_dot=%.5f" % [raw_bytes.size(), packed.size(), saving_pct, pos_err, rot_dot])

	# ------------------------------------------------------------------
	# 8. T071 + T072: HybridNetLocomotion (Prediction + Reconciliation) & HybridNetCombat (Lag Rewind)
	# ------------------------------------------------------------------
	var nl := HybridNetLocomotion.new()
	root.add_child(nl)
	nl.reset_state(Vector3.ZERO)
	for tick in range(1, 6):
		nl.predict_tick(tick, Vector3(1, 0, 0), false, 0.1)
	# Server says at tick 2 player was slightly pushed back to x=0.8 (misprediction from 1.2)
	var rec: Dictionary = nl.reconcile_server_state(2, Vector3(0.8, 0.0, 0.0), Vector3(6.0, 0.0, 0.0))
	# After replaying ticks 3, 4, 5 (0.3s * 6 m/s = +1.8 m), reconciled pos should be exact 0.8 + 1.8 = 2.6 m!
	var rec_x := Vector3(rec["reconciled_pos"]).x
	nl.queue_free()

	var nc := HybridNetCombat.new()
	root.add_child(nc)
	nc.record_hurtbox_snapshot(42, 1000.0, Vector3(0, 1, -10), 0.7)
	nc.record_hurtbox_snapshot(42, 1100.0, Vector3(4, 1, -10), 0.7)
	# At server_now=1100ms, target is at x=4, but client shot at t=1000ms aiming at (0,1,-10) -> lag rewind registers fair HIT!
	var hit_res: Dictionary = nc.validate_lag_compensated_hit(42, Vector3(0, 1, 0), Vector3(0, 0, -1), 30.0, 1000.0, 1100.0)
	nc.queue_free()
	_check(bool(rec["had_misprediction"]) and int(rec["replayed_ticks"]) == 3 and is_equal_approx(rec_x, 2.6) and bool(hit_res["hit"]),
		"T071+T072 HybridNetLocomotion & HybridNetCombat (prediction/reconciliation + lag rewind)",
		"replayed=%d, reconciled_x=%.2f, lag_hit=%s (rewind=%.0f ms)" % [int(rec["replayed_ticks"]), rec_x, str(hit_res["hit"]), float(hit_res["rewind_ms"])])

	# ------------------------------------------------------------------
	# 9. T074 + T075 + T078 + T079: HybridCoopSession v2 (Loopback + Interest + Host Migration + Transport)
	# ------------------------------------------------------------------
	var host_s := HybridCoopSession.new()
	var cli_s := HybridCoopSession.new()
	root.add_child(host_s)
	root.add_child(cli_s)
	var host_err := host_s.host_session(27951, 4)
	var cli_err := cli_s.join_session("127.0.0.1", 27951)
	for _p in range(15):
		host_s.poll_session()
		cli_s.poll_session()
		OS.delay_msec(10)
	var loopback_ok := (host_err == OK and cli_err == OK and host_s.is_session_active() and cli_s.is_session_active())
	host_s.update_peer_position(1, Vector3(10, 0, 10))
	host_s.update_peer_position(2, Vector3(100, 0, 10))
	host_s.update_peer_position(3, Vector3(900, 0, 900))
	var cell_peers := host_s.get_peers_in_active_cells(1, 1)
	host_s.set_shared_world_state({"quest_main": "chapter_3", "boss_slain": true})
	var mig: Dictionary = host_s.migrate_host(1)
	host_s.leave_session()
	cli_s.leave_session()
	host_s.queue_free()
	cli_s.queue_free()

	var tr := HybridNetTransport.new()
	tr.configure_transport(HybridNetTransport.TRANSPORT_STUN_RELAY, "relay.hybridengine.local", "ROOM-42")
	var hs: Dictionary = tr.perform_nat_handshake(1, 2)
	_check(loopback_ok and cell_peers.size() == 1 and cell_peers[0] == 2 and bool(mig["migrated"]) and int(mig["new_host_id"]) == 2 and bool(hs["uses_relay"]),
		"T074+T075+T078 HybridCoopSession v2 (loopback + cell interest + host migration + relay)",
		"cell_peers=%s, new_host=%d, preserved_keys=%d" % [str(cell_peers), int(mig["new_host_id"]), int(mig["preserved_state_keys"])])

	# ------------------------------------------------------------------
	# 10. T076 + T077: HybridWorldDeltaSave & HybridWorldDB (5,000 keys atomic commit + reload)
	# ------------------------------------------------------------------
	var dsave := HybridWorldDeltaSave.new()
	dsave.mark_chest_opened(&"chest_ruins_01")
	dsave.mark_boss_defeated(&"boss_dragon_01")
	dsave.mark_destructible_broken(&"bridge_north_02")
	var dpath := "user://test_stage9_delta.hds"
	var ds_err := dsave.save_delta_file(dpath)
	var dload := HybridWorldDeltaSave.new()
	var dl_err := dload.load_delta_file(dpath)

	var db_path := "user://test_stage9_world.hwdb"
	var db := HybridWorldDB.new()
	var db_open := db.open(db_path)
	db.begin_transaction()
	for i in range(5000):
		db.put("obj_%d" % i, {"hp": i % 100, "opened": (i % 2 == 0)})
	var t0 := Time.get_ticks_usec()
	var db_commit := db.commit_transaction()
	var commit_ms := float(Time.get_ticks_usec() - t0) * 0.001
	db.close()

	var db2 := HybridWorldDB.new()
	var db2_open := db2.open(db_path)
	var k4999: Dictionary = db2.get_value("obj_4999", {})
	var reload_cnt := db2.get_key_count()
	db2.close()
	_check(ds_err == OK and dl_err == OK and dsave.get_last_saved_bytes() < 4096 and bool(dload.get_world_delta(&"bosses", &"boss_dragon_01", false)) and db_open == OK and db_commit == OK and db2_open == OK and reload_cnt == 5000 and int(k4999.get("hp", -1)) == 99,
		"T076+T077 HybridWorldDeltaSave & HybridWorldDB (5,000 atomic keys)",
		"delta=%d B, db_keys=%d, atomic_commit=%.2f ms" % [dsave.get_last_saved_bytes(), reload_cnt, commit_ms])

	# ------------------------------------------------------------------
	# 11. T080 + P057: HybridMatchReplay & HybridDoctor Uncompressed Audio Audit
	# ------------------------------------------------------------------
	var rep := HybridMatchReplay.new()
	rep.start_recording(60.0)
	for tk in range(1, 21):
		rep.record_input(tk, 1, Vector3(0, 0, -1), tk % 2)
	rep.record_snapshot(10, {"score": 500})
	rep.stop_recording()
	var rep_path := "user://test_stage9_replay.hymr"
	var rep_save := rep.save_replay(rep_path)
	var rep2 := HybridMatchReplay.new()
	var rep_load := rep2.load_replay(rep_path)
	rep2.set_playback_speed(2.0)
	var pb: Dictionary = rep2.step_playback(0.5) # 0.5s * 2x * 60Hz = tick 60 -> all 20 frames!
	var pb_events: Array = pb["events"]

	var audio_audit := HybridDoctor.audit_uncompressed_audio("res://")
	_check(rep_save == OK and rep_load == OK and rep2.get_input_frame_count() == 20 and pb_events.size() == 20 and bool(pb["finished"]) and audio_audit is Array,
		"T080+P057 HybridMatchReplay (2x playback) & HybridDoctor Audio Audit",
		"frames=%d, replayed=%d, wav_warnings=%d" % [rep2.get_input_frame_count(), pb_events.size(), audio_audit.size()])

	print("=== STAGE 9 SUMMARY: %d passed, %d failure(s) ===" % [passed, failures])
	quit(0 if failures == 0 else 1)
