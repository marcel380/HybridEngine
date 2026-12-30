/**************************************************************************/
/*  hybrid_auto_batcher.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class MeshInstance3D;
class Node;
class Node3D;

class HybridAutoBatcher : public RefCounted {
	GDCLASS(HybridAutoBatcher, RefCounted);

private:
	static void _collect_mesh_instances(Node *p_node, Vector<MeshInstance3D *> &r_meshes);

protected:
	static void _bind_methods();

public:
	Dictionary batch_static_meshes(Node3D *p_root, int p_min_instances = 3, bool p_preserve_collisions = true, bool p_remove_source_visuals = false);

	HybridAutoBatcher() = default;
};

#endif // _3D_DISABLED
