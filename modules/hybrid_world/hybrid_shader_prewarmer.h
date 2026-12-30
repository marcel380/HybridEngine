/**************************************************************************/
/*  hybrid_shader_prewarmer.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_set.h"
#include "core/variant/typed_array.h"
#include "scene/main/node.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class Camera3D;
class MeshInstance3D;
class SubViewport;

class HybridShaderPrewarmer : public Node {
	GDCLASS(HybridShaderPrewarmer, Node);

private:
	Vector<Ref<Material>> queue;
	HashSet<ObjectID> queued_ids;
	int cursor = 0;
	int materials_per_frame = 4;
	bool active = false;
	uint64_t start_us = 0;
	float last_elapsed_ms = 0.0f;

	SubViewport *prewarm_viewport = nullptr;
	Camera3D *prewarm_camera = nullptr;
	Vector<MeshInstance3D *> staging_meshes;
	Ref<Mesh> quad_mesh;

	void _ensure_staging_rig();
	void _cleanup_staging_rig();
	void _collect_recursive(Node *p_node);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_materials_per_frame(int p_count);
	int get_materials_per_frame() const { return materials_per_frame; }

	void add_material(const Ref<Material> &p_material);
	void add_shader(const Ref<Shader> &p_shader);
	int collect_from_node(Node *p_root);
	int collect_from_directory(const String &p_dir_path, bool p_recursive = true);
	void clear_queue();

	void start_prewarm();
	void stop_prewarm();
	int step_prewarm_now(int p_count = -1);

	bool is_prewarming() const { return active; }
	float get_progress() const;
	int get_total_count() const { return queue.size(); }
	int get_compiled_count() const { return cursor; }
	float get_last_elapsed_ms() const { return last_elapsed_ms; }

	HybridShaderPrewarmer();
	~HybridShaderPrewarmer();
};

#endif // _3D_DISABLED
