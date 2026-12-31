/**************************************************************************/
/*  hybrid_vrm_importer.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class Node;

class HybridVRMImporter : public RefCounted {
	GDCLASS(HybridVRMImporter, RefCounted);

protected:
	static void _bind_methods();

public:
	// Parses raw VRM (GLB) header & JSON chunk (supports VRM 0.x "VRM" and VRM 1.0 "VRMC_vrm", "VRMC_springBone", "VRMC_node_constraint").
	static Dictionary parse_vrm_json(const Dictionary &p_gltf_json);
	static Dictionary parse_vrm_metadata(const String &p_vrm_path);
	// Converts MToon materials to HybridToonMaterial, maps VRM 1.0 expressions/firstPerson/nodeConstraints, and spawns HybridSpringBone3D chains with sphere/capsule/plane colliders.
	static Dictionary apply_vrm_pipeline(Node *p_character_root, const Dictionary &p_vrm_metadata);
	static Quaternion evaluate_node_constraint(const Dictionary &p_constraint, const Transform3D &p_source_xf, const Transform3D &p_target_xf);
	static Node *import_vrm_scene(const String &p_vrm_path);

	HybridVRMImporter() = default;
};

#endif // _3D_DISABLED
