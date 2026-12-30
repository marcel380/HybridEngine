/**************************************************************************/
/*  hybrid_ai_extras.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"

class ColorRect;
class Label;

// #55: Off-Mesh Navigation Link for Jump, Climb, Door & Swim transitions.
class HybridNavLink3D : public Node3D {
	GDCLASS(HybridNavLink3D, Node3D);

public:
	enum LinkType {
		LINK_JUMP = 0,
		LINK_CLIMB = 1,
		LINK_DOOR = 2,
		LINK_SWIM = 3,
	};

private:
	LinkType link_type = LINK_JUMP;
	Vector3 start_offset = Vector3(0, 0, -1.5f);
	Vector3 end_offset = Vector3(0, 0, 1.5f);
	bool bidirectional = true;
	float traversal_cost = 1.25f;
	bool enabled = true;

protected:
	static void _bind_methods();

public:
	void set_link_type(LinkType p_type) { link_type = p_type; }
	LinkType get_link_type() const { return link_type; }

	void set_start_offset(const Vector3 &p_v) { start_offset = p_v; }
	Vector3 get_start_offset() const { return start_offset; }

	void set_end_offset(const Vector3 &p_v) { end_offset = p_v; }
	Vector3 get_end_offset() const { return end_offset; }

	void set_bidirectional(bool p_b) { bidirectional = p_b; }
	bool is_bidirectional() const { return bidirectional; }

	void set_traversal_cost(float p_c) { traversal_cost = MAX(0.1f, p_c); }
	float get_traversal_cost() const { return traversal_cost; }

	void set_enabled(bool p_e) { enabled = p_e; }
	bool is_enabled() const { return enabled; }

	Vector3 get_world_start() const;
	Vector3 get_world_end() const;
	float get_link_length() const { return float(start_offset.distance_to(end_offset)); }
	bool can_traverse(uint32_t p_agent_capabilities_mask) const;

	HybridNavLink3D() = default;
};

VARIANT_ENUM_CAST(HybridNavLink3D::LinkType);
#endif // _3D_DISABLED

// #56: Curve-scored Utility AI for Party Companions (heal low HP, dodge AoE, elemental combos).
class HybridUtilityAI : public Node {
	GDCLASS(HybridUtilityAI, Node);

public:
	enum CurveType {
		CURVE_LINEAR = 0,
		CURVE_QUADRATIC = 1,
		CURVE_LOGISTIC = 2,
		CURVE_STEP = 3,
	};

private:
	struct Consideration {
		StringName input_key;
		CurveType curve = CURVE_LINEAR;
		float min_val = 0.0f;
		float max_val = 1.0f;
		bool invert = false;
		float weight = 1.0f;
	};

	struct UtilityAction {
		StringName name;
		float base_priority = 1.0f;
		LocalVector<Consideration> considerations;
	};

	LocalVector<UtilityAction> actions;
	StringName last_chosen_action;

	static float _eval_curve(float p_norm, CurveType p_curve);

protected:
	static void _bind_methods();

public:
	void clear_actions();
	void add_action(const StringName &p_name, float p_base_priority = 1.0f);
	void add_consideration(const StringName &p_action_name, const StringName &p_input_key, int p_curve_type = CURVE_LINEAR, float p_min_val = 0.0f, float p_max_val = 1.0f, bool p_invert = false, float p_weight = 1.0f);
	Dictionary evaluate_best_action(const Dictionary &p_context);
	StringName get_last_chosen_action() const { return last_chosen_action; }

	HybridUtilityAI() = default;
};

VARIANT_ENUM_CAST(HybridUtilityAI::CurveType);

// #57: Live AI Debugger HUD overlay (active BT nodes, sensory alert states, crowd & squad tokens).
class HybridAIDebugger : public CanvasLayer {
	GDCLASS(HybridAIDebugger, CanvasLayer);

private:
	bool overlay_visible = false;
	ColorRect *panel = nullptr;
	Label *label = nullptr;
	double refresh_accum = 0.0;

	void _ensure_ui();
	void _scan_ai(Node *p_root, int &r_bts, int &r_senses_alert, int &r_crowd_agents, int &r_squad_tokens, String &r_sample_bt) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_overlay_visible(bool p_vis);
	bool is_overlay_visible() const { return overlay_visible; }
	void toggle();
	Dictionary collect_snapshot();

	HybridAIDebugger();
};
