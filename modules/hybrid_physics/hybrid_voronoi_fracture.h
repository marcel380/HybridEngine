/**************************************************************************/
/*  hybrid_voronoi_fracture.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/templates/vector.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "scene/resources/mesh.h"

// T031: Real 3D Half-Space Clipping Voronoi Fracturer with triangulated interior faces,
// planar interior UVs, exact volume/center-of-mass calculation, and structural support graph.
class HybridVoronoiFracturer : public RefCounted {
	GDCLASS(HybridVoronoiFracturer, RefCounted);

public:
	struct PolyFace {
		Vector<Vector3> verts;
		Vector3 normal;
		bool is_interior = false;
		int neighbor_cell = -1;
	};

	struct ConvexCell {
		Vector<PolyFace> faces;
		Vector3 center_of_mass;
		float volume = 0.0f;
		bool grounded = false;
		Vector<int> neighbors;
	};

private:
	static ConvexCell _make_box_cell(const Vector3 &p_min, const Vector3 &p_max);
	static void _clip_cell_by_plane(ConvexCell &r_cell, const Vector3 &p_point, const Vector3 &p_normal, int p_neighbor_idx);
	static void _compute_mass_properties(ConvexCell &r_cell);
	static Ref<ArrayMesh> _build_cell_mesh(const ConvexCell &p_cell, const Vector3 &p_extents, int &r_interior_faces);

protected:
	static void _bind_methods();

public:
	static Array fracture_box(const Vector3 &p_extents, int p_cell_count = 16, int p_seed = 42, float p_ground_band = 0.08f);
	static Array fracture_mesh(const Ref<Mesh> &p_mesh, int p_cell_count = 16, int p_seed = 42, float p_ground_band = 0.08f);
	// Given structural support graph (Array of cell dicts) and broken cell indices, returns indices of unsupported cells that must collapse.
	static PackedInt32Array evaluate_unsupported_cells(const Array &p_cells, const PackedInt32Array &p_broken_indices);

	HybridVoronoiFracturer() = default;
};

#endif // _3D_DISABLED
