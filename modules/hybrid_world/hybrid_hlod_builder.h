/**************************************************************************/
/*  hybrid_hlod_builder.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "scene/resources/image_texture.h"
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
	// T017: QEM mesh decimation preserving chunk borders + combined cluster albedo atlas baking.
	Ref<ArrayMesh> simplify_mesh_qem(const Ref<Mesh> &p_mesh, float p_target_ratio = 0.25f, bool p_preserve_chunk_borders = true);
	Ref<ImageTexture> bake_cluster_atlas(const Array &p_materials, int p_atlas_size = 256);
	MeshInstance3D *build_hlod_proxy(Node3D *p_cluster_root, float p_target_ratio = 0.2f, float p_visibility_begin = 200.0f, float p_visibility_end = 2000.0f, bool p_configure_source_ranges = true);

	HybridHLODBuilder() = default;
};

#endif // _3D_DISABLED
