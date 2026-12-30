/**************************************************************************/
/*  hybrid_squad_director.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "scene/main/node.h"

// #52: Tactical squad coordinator enforcing max simultaneous attack tokens & flank ring positions.
class HybridSquadDirector : public Node {
	GDCLASS(HybridSquadDirector, Node);

private:
	int max_attack_tokens = 2;
	float token_timeout_sec = 4.0f;
	HashMap<int, float> active_tokens; // agent_id -> remaining seconds
	Vector<int> squad_members;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_max_attack_tokens(int p_max) { max_attack_tokens = CLAMP(p_max, 1, 16); }
	int get_max_attack_tokens() const { return max_attack_tokens; }

	void set_token_timeout_sec(float p_sec) { token_timeout_sec = MAX(0.5f, p_sec); }
	float get_token_timeout_sec() const { return token_timeout_sec; }

	void register_member(int p_agent_id);
	void unregister_member(int p_agent_id);
	bool request_attack_token(int p_agent_id, float p_duration_sec = -1.0f);
	void release_attack_token(int p_agent_id);
	bool has_attack_token(int p_agent_id) const { return active_tokens.has(p_agent_id); }
	int get_active_token_count() const { return active_tokens.size(); }
	void step_tokens(float p_delta);

	Vector3 compute_flank_position(int p_agent_id, const Vector3 &p_target_pos, float p_ring_radius = 4.5f) const;

	HybridSquadDirector() = default;
};
