/**************************************************************************/
/*  hybrid_world_partitioner.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"

class Node;
class Node3D;

class HybridWorldPartitioner : public RefCounted {
	GDCLASS(HybridWorldPartitioner, RefCounted);

private:
	static void _assign_owner_recursive(Node *p_node, Node *p_owner);

protected:
	static void _bind_methods();

public:
	Dictionary partition_scene(Node3D *p_source_root, real_t p_chunk_size = 128.0, const String &p_output_dir = "res://world_chunks", const String &p_manifest_path = "", bool p_partition_y = false);

	HybridWorldPartitioner() = default;
};

#endif // _3D_DISABLED
