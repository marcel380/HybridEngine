/**************************************************************************/
/*  hybrid_shader_prewarmer.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_shader_prewarmer.h"

#ifndef _3D_DISABLED

#include "core/io/dir_access.h"
#include "core/io/resource_loader.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/primitive_meshes.h"

HybridShaderPrewarmer::HybridShaderPrewarmer() {
}

HybridShaderPrewarmer::~HybridShaderPrewarmer() {
	queue.clear();
	queued_ids.clear();
}

void HybridShaderPrewarmer::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_PROCESS: {
			if (active) {
				step_prewarm_now(materials_per_frame);
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			stop_prewarm();
		} break;
	}
}

void HybridShaderPrewarmer::_ensure_staging_rig() {
	if (prewarm_viewport || !is_inside_tree()) {
		return;
	}
	prewarm_viewport = memnew(SubViewport);
	prewarm_viewport->set_name("_HybridPrewarmVP");
	prewarm_viewport->set_size(Size2i(64, 64));
	prewarm_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
	prewarm_viewport->set_use_own_world_3d(true);
	add_child(prewarm_viewport);

	prewarm_camera = memnew(Camera3D);
	prewarm_camera->set_position(Vector3(0, 0, 3.0f));
	prewarm_viewport->add_child(prewarm_camera);
	prewarm_camera->make_current();

	Ref<QuadMesh> qm;
	qm.instantiate();
	qm->set_size(Vector2(0.5f, 0.5f));
	quad_mesh = qm;

	staging_meshes.clear();
	for (int i = 0; i < materials_per_frame; i++) {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(quad_mesh);
		mi->set_position(Vector3((float(i) - float(materials_per_frame - 1) * 0.5f) * 0.6f, 0.0f, 0.0f));
		prewarm_viewport->add_child(mi);
		staging_meshes.push_back(mi);
	}
}

void HybridShaderPrewarmer::_cleanup_staging_rig() {
	staging_meshes.clear();
	if (prewarm_viewport) {
		prewarm_viewport->queue_free();
		prewarm_viewport = nullptr;
		prewarm_camera = nullptr;
	}
}

void HybridShaderPrewarmer::set_materials_per_frame(int p_count) {
	materials_per_frame = CLAMP(p_count, 1, 32);
}

void HybridShaderPrewarmer::add_material(const Ref<Material> &p_material) {
	if (p_material.is_null()) {
		return;
	}
	ObjectID id = p_material->get_instance_id();
	if (queued_ids.has(id)) {
		return;
	}
	queued_ids.insert(id);
	queue.push_back(p_material);
}

void HybridShaderPrewarmer::add_shader(const Ref<Shader> &p_shader) {
	if (p_shader.is_null()) {
		return;
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(p_shader);
	add_material(mat);
}

void HybridShaderPrewarmer::_collect_recursive(Node *p_node) {
	if (!p_node) {
		return;
	}
	if (GeometryInstance3D *gi = Object::cast_to<GeometryInstance3D>(p_node)) {
		if (gi->get_material_override().is_valid()) {
			add_material(gi->get_material_override());
		}
		if (gi->get_material_overlay().is_valid()) {
			add_material(gi->get_material_overlay());
		}
	}
	if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(p_node)) {
		Ref<Mesh> mesh = mi->get_mesh();
		if (mesh.is_valid()) {
			int surf_count = mesh->get_surface_count();
			for (int s = 0; s < surf_count; s++) {
				Ref<Material> m = mi->get_active_material(s);
				if (m.is_valid()) {
					add_material(m);
				}
			}
		}
	} else if (MultiMeshInstance3D *mmi = Object::cast_to<MultiMeshInstance3D>(p_node)) {
		Ref<MultiMesh> mm = mmi->get_multimesh();
		if (mm.is_valid() && mm->get_mesh().is_valid()) {
			Ref<Mesh> mesh = mm->get_mesh();
			for (int s = 0; s < mesh->get_surface_count(); s++) {
				if (mesh->surface_get_material(s).is_valid()) {
					add_material(mesh->surface_get_material(s));
				}
			}
		}
	}

	int count = p_node->get_child_count();
	for (int i = 0; i < count; i++) {
		_collect_recursive(p_node->get_child(i));
	}
}

int HybridShaderPrewarmer::collect_from_node(Node *p_root) {
	ERR_FAIL_NULL_V(p_root, 0);
	int before = queue.size();
	_collect_recursive(p_root);
	return queue.size() - before;
}

int HybridShaderPrewarmer::collect_from_directory(const String &p_dir_path, bool p_recursive) {
	Ref<DirAccess> dir = DirAccess::open(p_dir_path);
	if (dir.is_null()) {
		return 0;
	}
	int added = 0;
	dir->list_dir_begin();
	String name = dir->get_next();
	while (!name.is_empty()) {
		if (name != "." && name != "..") {
			String full = p_dir_path.path_join(name);
			if (dir->current_is_dir()) {
				if (p_recursive) {
					added += collect_from_directory(full, true);
				}
			} else {
				String ext = name.get_extension().to_lower();
				if (ext == "tres" || ext == "res" || ext == "material") {
					Ref<Resource> res = ResourceLoader::load(full);
					if (Ref<Material> mat = res; mat.is_valid()) {
						int prev = queue.size();
						add_material(mat);
						added += (queue.size() - prev);
					}
				} else if (ext == "gdshader") {
					Ref<Shader> sh = ResourceLoader::load(full);
					if (sh.is_valid()) {
						int prev = queue.size();
						add_shader(sh);
						added += (queue.size() - prev);
					}
				}
			}
		}
		name = dir->get_next();
	}
	dir->list_dir_end();
	return added;
}

void HybridShaderPrewarmer::clear_queue() {
	stop_prewarm();
	queue.clear();
	queued_ids.clear();
	cursor = 0;
}

void HybridShaderPrewarmer::start_prewarm() {
	cursor = 0;
	start_us = OS::get_singleton()->get_ticks_usec();
	last_elapsed_ms = 0.0f;

	if (queue.is_empty()) {
		active = false;
		emit_signal(SNAME("prewarm_completed"), 0, 0.0f);
		return;
	}

	_ensure_staging_rig();
	active = true;
	set_process(true);
}

void HybridShaderPrewarmer::stop_prewarm() {
	active = false;
	set_process(false);
	_cleanup_staging_rig();
}

int HybridShaderPrewarmer::step_prewarm_now(int p_count) {
	if (queue.is_empty()) {
		active = false;
		return 0;
	}
	_ensure_staging_rig();

	int batch = (p_count > 0) ? p_count : materials_per_frame;
	int processed = 0;

	for (int i = 0; i < batch && cursor < queue.size(); i++) {
		Ref<Material> mat = queue[cursor++];
		if (mat.is_valid()) {
			// Touch shader RID and bind onto offscreen viewport quad to trigger Vulkan/D3D12 PSO compilation.
			RID rid = mat->get_rid();
			(void)rid;
			if (i < staging_meshes.size() && staging_meshes[i]) {
				staging_meshes[i]->set_surface_override_material(0, mat);
				staging_meshes[i]->set_visible(true);
			}
		}
		processed++;
	}

	for (int i = processed; i < staging_meshes.size(); i++) {
		if (staging_meshes[i]) {
			staging_meshes[i]->set_visible(false);
		}
	}

	if (prewarm_viewport) {
		prewarm_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
	}

	emit_signal(SNAME("prewarm_progress"), get_progress(), cursor, queue.size());

	if (cursor >= queue.size()) {
		last_elapsed_ms = float(double(OS::get_singleton()->get_ticks_usec() - start_us) / 1000.0);
		int total = queue.size();
		stop_prewarm();
		emit_signal(SNAME("prewarm_completed"), total, last_elapsed_ms);
	}

	return processed;
}

float HybridShaderPrewarmer::get_progress() const {
	if (queue.is_empty()) {
		return 1.0f;
	}
	return CLAMP(float(cursor) / float(queue.size()), 0.0f, 1.0f);
}

void HybridShaderPrewarmer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_materials_per_frame", "count"), &HybridShaderPrewarmer::set_materials_per_frame);
	ClassDB::bind_method(D_METHOD("get_materials_per_frame"), &HybridShaderPrewarmer::get_materials_per_frame);

	ClassDB::bind_method(D_METHOD("add_material", "material"), &HybridShaderPrewarmer::add_material);
	ClassDB::bind_method(D_METHOD("add_shader", "shader"), &HybridShaderPrewarmer::add_shader);
	ClassDB::bind_method(D_METHOD("collect_from_node", "root"), &HybridShaderPrewarmer::collect_from_node);
	ClassDB::bind_method(D_METHOD("collect_from_directory", "dir_path", "recursive"), &HybridShaderPrewarmer::collect_from_directory, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("clear_queue"), &HybridShaderPrewarmer::clear_queue);

	ClassDB::bind_method(D_METHOD("start_prewarm"), &HybridShaderPrewarmer::start_prewarm);
	ClassDB::bind_method(D_METHOD("stop_prewarm"), &HybridShaderPrewarmer::stop_prewarm);
	ClassDB::bind_method(D_METHOD("step_prewarm_now", "count"), &HybridShaderPrewarmer::step_prewarm_now, DEFVAL(-1));

	ClassDB::bind_method(D_METHOD("is_prewarming"), &HybridShaderPrewarmer::is_prewarming);
	ClassDB::bind_method(D_METHOD("get_progress"), &HybridShaderPrewarmer::get_progress);
	ClassDB::bind_method(D_METHOD("get_total_count"), &HybridShaderPrewarmer::get_total_count);
	ClassDB::bind_method(D_METHOD("get_compiled_count"), &HybridShaderPrewarmer::get_compiled_count);
	ClassDB::bind_method(D_METHOD("get_last_elapsed_ms"), &HybridShaderPrewarmer::get_last_elapsed_ms);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "materials_per_frame", PROPERTY_HINT_RANGE, "1,32,1"), "set_materials_per_frame", "get_materials_per_frame");

	ADD_SIGNAL(MethodInfo("prewarm_progress", PropertyInfo(Variant::FLOAT, "progress"), PropertyInfo(Variant::INT, "compiled"), PropertyInfo(Variant::INT, "total")));
	ADD_SIGNAL(MethodInfo("prewarm_completed", PropertyInfo(Variant::INT, "total_compiled"), PropertyInfo(Variant::FLOAT, "elapsed_ms")));
}

#endif // _3D_DISABLED
