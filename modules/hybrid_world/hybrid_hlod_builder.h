/**************************************************************************/
/*  hybrid_hlod_builder.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "scene/resources/mesh.h"

class MeshInstance3D;
class Node;
class Node3D;

class HybridHLODBuilder : public RefCounted {
	GDCLASS(HybridHLODBuilder, RefCounted);

private:
	static void _collect_cluster_meshes(Node *p_node, Vector<MeshInstance3D *> &r_meshes);

protected:
	static void _bind_methods();

public:
	Ref<ArrayMesh> simplify_mesh(const Ref<Mesh> &p_mesh, float p_target_ratio = 0.25f, float p_max_error = 0.05f);
	MeshInstance3D *build_hlod_proxy(Node3D *p_cluster_root, float p_target_ratio = 0.2f, float p_visibility_begin = 200.0f, float p_visibility_end = 2000.0f, bool p_configure_source_ranges = true);

	HybridHLODBuilder() = default;
};

#endif // _3D_DISABLED
