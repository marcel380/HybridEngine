/**************************************************************************/
/*  hybrid_floating_origin_3d.h                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_set.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"

class HybridFloatingOrigin3D : public Node3D {
	GDCLASS(HybridFloatingOrigin3D, Node3D);

private:
	bool enabled = true;
	real_t shift_threshold = 2048.0;
	bool shift_y_axis = false;
	bool auto_discover_world_roots = true;
	real_t snap_to_grid = 0.0;
	NodePath target_path;

	// Double-precision accumulated world origin offset (precision-safe > 10km x 10km even in 32-bit real_t builds).
	double accum_offset_x = 0.0;
	double accum_offset_y = 0.0;
	double accum_offset_z = 0.0;
	int64_t shift_count = 0;

	HashSet<ObjectID> registered_nodes;

	Node3D *_resolve_target() const;
	void _collect_shift_roots(Node3D *p_target, Vector<Node3D *> &r_roots) const;
	void _shift_subtree_aux(Node *p_node, const Vector3 &p_delta) const;
	void _perform_shift(const Vector3 &p_delta, Node3D *p_target);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_shift_threshold(real_t p_threshold);
	real_t get_shift_threshold() const { return shift_threshold; }

	void set_shift_y_axis(bool p_shift_y);
	bool is_shift_y_axis() const { return shift_y_axis; }

	void set_auto_discover_world_roots(bool p_auto);
	bool is_auto_discover_world_roots() const { return auto_discover_world_roots; }

	void set_snap_to_grid(real_t p_grid);
	real_t get_snap_to_grid() const { return snap_to_grid; }

	void set_target_path(const NodePath &p_path);
	NodePath get_target_path() const { return target_path; }

	void register_node(Node3D *p_node);
	void unregister_node(Node3D *p_node);
	void clear_registered_nodes();
	TypedArray<Node3D> get_registered_nodes() const;

	bool check_and_recenter();
	void force_recenter();
	void shift_world_by(const Vector3 &p_delta);

	Vector3 get_origin_offset() const;
	PackedFloat64Array get_origin_offset_double() const;
	Vector3 local_to_world_origin(const Vector3 &p_local_pos) const;
	Vector3 world_to_local_origin(const Vector3 &p_world_pos) const;
	int64_t get_shift_count() const { return shift_count; }
	void reset_origin_offset();

	static bool is_double_precision_build();

	HybridFloatingOrigin3D();
	~HybridFloatingOrigin3D();
};

#endif // _3D_DISABLED
