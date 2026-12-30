/**************************************************************************/
/*  hybrid_hlod_builder.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_hlod_builder.h"

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/surface_tool.h"

void HybridHLODBuilder::_collect_cluster_meshes(Node *p_node, Vector<MeshInstance3D *> &r_meshes) {
	if (!p_node) {
		return;
	}
	if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(p_node)) {
		if (mi->get_mesh().is_valid()) {
			r_meshes.push_back(mi);
		}
	}
	int count = p_node->get_child_count();
	for (int i = 0; i < count; i++) {
		_collect_cluster_meshes(p_node->get_child(i), r_meshes);
	}
}

Ref<ArrayMesh> HybridHLODBuilder::simplify_mesh(const Ref<Mesh> &p_mesh, float p_target_ratio, float p_max_error) {
	ERR_FAIL_COND_V(p_mesh.is_null(), Ref<ArrayMesh>());

	Ref<ArrayMesh> result;
	result.instantiate();
	float ratio = CLAMP(p_target_ratio, 0.05f, 1.0f);
	float err_thresh = CLAMP(p_max_error, 0.001f, 1.0f);

	int surf_count = p_mesh->get_surface_count();
	for (int s = 0; s < surf_count; s++) {
		if (p_mesh->surface_get_primitive_type(s) != Mesh::PRIMITIVE_TRIANGLES) {
			continue;
		}
		Ref<SurfaceTool> st;
		st.instantiate();
		st->create_from(p_mesh, s);
		st->index();

		Array arrays = st->commit_to_arrays();
		if (arrays.size() == Mesh::ARRAY_MAX && arrays[Mesh::ARRAY_INDEX].get_type() == Variant::PACKED_INT32_ARRAY && arrays[Mesh::ARRAY_VERTEX].get_type() == Variant::PACKED_VECTOR3_ARRAY) {
			PackedVector3Array verts = arrays[Mesh::ARRAY_VERTEX];
			PackedInt32Array orig_indices = arrays[Mesh::ARRAY_INDEX];
			int target_idx = MAX(12, int(float(orig_indices.size()) * ratio));
			target_idx = (target_idx / 3) * 3;
			if (target_idx < orig_indices.size() && SurfaceTool::simplify_func != nullptr && verts.size() > 0) {
				Vector<float> pos_f32;
				pos_f32.resize(verts.size() * 3);
				for (int v = 0; v < verts.size(); v++) {
					pos_f32.write[v * 3 + 0] = float(verts[v].x);
					pos_f32.write[v * 3 + 1] = float(verts[v].y);
					pos_f32.write[v * 3 + 2] = float(verts[v].z);
				}
				Vector<unsigned int> src_idx;
				src_idx.resize(orig_indices.size());
				for (int k = 0; k < orig_indices.size(); k++) {
					src_idx.write[k] = (unsigned int)orig_indices[k];
				}
				Vector<unsigned int> dst_idx;
				dst_idx.resize(orig_indices.size());
				float out_err = 0.0f;
				size_t new_count = SurfaceTool::simplify_func(
						dst_idx.ptrw(), src_idx.ptr(), size_t(src_idx.size()),
						pos_f32.ptr(), size_t(verts.size()), sizeof(float) * 3,
						size_t(target_idx), err_thresh, 0, &out_err);
				if (new_count >= 3) {
					PackedInt32Array new_idx;
					new_idx.resize(int(new_count));
					for (size_t k = 0; k < new_count; k++) {
						new_idx.set(int(k), int(dst_idx[int(k)]));
					}
					arrays[Mesh::ARRAY_INDEX] = new_idx;
				}
			}
			result->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			int new_s = result->get_surface_count() - 1;
			if (p_mesh->surface_get_material(s).is_valid()) {
				result->surface_set_material(new_s, p_mesh->surface_get_material(s));
			}
		}
	}
	return result;
}

MeshInstance3D *HybridHLODBuilder::build_hlod_proxy(Node3D *p_cluster_root, float p_target_ratio, float p_visibility_begin, float p_visibility_end, bool p_configure_source_ranges) {
	ERR_FAIL_NULL_V(p_cluster_root, nullptr);

	Vector<MeshInstance3D *> sources;
	_collect_cluster_meshes(p_cluster_root, sources);
	if (sources.is_empty()) {
		return nullptr;
	}

	Transform3D root_inv = p_cluster_root->is_inside_tree() ? p_cluster_root->get_global_transform().affine_inverse() : Transform3D();
	Ref<SurfaceTool> merged_st;
	merged_st.instantiate();
	merged_st->begin(Mesh::PRIMITIVE_TRIANGLES);

	Ref<Material> first_material;
	int merged_surfaces = 0;

	for (int i = 0; i < sources.size(); i++) {
		MeshInstance3D *mi = sources[i];
		Ref<Mesh> mesh = mi->get_mesh();
		Transform3D rel_xf = p_cluster_root->is_inside_tree() ? (root_inv * mi->get_global_transform()) : mi->get_transform();

		for (int s = 0; s < mesh->get_surface_count(); s++) {
			if (mesh->surface_get_primitive_type(s) != Mesh::PRIMITIVE_TRIANGLES) {
				continue;
			}
			if (first_material.is_null()) {
				first_material = mi->get_active_material(s);
			}
			merged_st->append_from(mesh, s, rel_xf);
			merged_surfaces++;
		}

		if (p_configure_source_ranges) {
			mi->set_visibility_range_end(p_visibility_begin);
			mi->set_visibility_range_end_margin(MIN(15.0f, p_visibility_begin * 0.1f));
		}
	}

	if (merged_surfaces == 0) {
		return nullptr;
	}

	merged_st->index();
	merged_st->generate_normals();
	Ref<ArrayMesh> merged = merged_st->commit();
	Ref<ArrayMesh> proxy_mesh = simplify_mesh(merged, p_target_ratio, 0.08f);

	MeshInstance3D *proxy = memnew(MeshInstance3D);
	proxy->set_name("_HybridHLOD_Proxy");
	proxy->set_mesh(proxy_mesh);
	if (first_material.is_valid()) {
		proxy->set_material_override(first_material);
	}
	proxy->set_visibility_range_begin(p_visibility_begin);
	proxy->set_visibility_range_begin_margin(MIN(15.0f, p_visibility_begin * 0.1f));
	proxy->set_visibility_range_end(p_visibility_end);
	p_cluster_root->add_child(proxy);
	return proxy;
}

Ref<ArrayMesh> HybridHLODBuilder::simplify_mesh_qem(const Ref<Mesh> &p_mesh, float p_target_ratio, bool p_preserve_chunk_borders) {
	ERR_FAIL_COND_V(p_mesh.is_null(), Ref<ArrayMesh>());
	// Use QEM meshoptimizer with LockBorder option (1) and permissive error ceiling so target_ratio is met reliably.
	Ref<ArrayMesh> result;
	result.instantiate();
	float ratio = CLAMP(p_target_ratio, 0.05f, 1.0f);
	unsigned int opts = p_preserve_chunk_borders ? 1u : 0u; // meshopt_SimplifyLockBorder = 1

	for (int s = 0; s < p_mesh->get_surface_count(); s++) {
		if (p_mesh->surface_get_primitive_type(s) != Mesh::PRIMITIVE_TRIANGLES) {
			continue;
		}
		Ref<SurfaceTool> st;
		st.instantiate();
		st->create_from(p_mesh, s);
		st->index();

		Array arrays = st->commit_to_arrays();
		if (arrays.size() == Mesh::ARRAY_MAX && arrays[Mesh::ARRAY_INDEX].get_type() == Variant::PACKED_INT32_ARRAY && arrays[Mesh::ARRAY_VERTEX].get_type() == Variant::PACKED_VECTOR3_ARRAY) {
			PackedVector3Array verts = arrays[Mesh::ARRAY_VERTEX];
			PackedInt32Array orig_indices = arrays[Mesh::ARRAY_INDEX];
			int target_idx = MAX(12, int(float(orig_indices.size()) * ratio));
			target_idx = (target_idx / 3) * 3;
			if (target_idx < orig_indices.size() && SurfaceTool::simplify_func != nullptr && !verts.is_empty()) {
				Vector<float> pos_f32;
				pos_f32.resize(verts.size() * 3);
				for (int v = 0; v < verts.size(); v++) {
					pos_f32.write[v * 3 + 0] = float(verts[v].x);
					pos_f32.write[v * 3 + 1] = float(verts[v].y);
					pos_f32.write[v * 3 + 2] = float(verts[v].z);
				}
				Vector<unsigned int> src_idx;
				src_idx.resize(orig_indices.size());
				for (int k = 0; k < orig_indices.size(); k++) {
					src_idx.write[k] = (unsigned int)orig_indices[k];
				}
				Vector<unsigned int> dst_idx;
				dst_idx.resize(orig_indices.size());
				float out_err = 0.0f;
				size_t new_count = SurfaceTool::simplify_func(
						dst_idx.ptrw(), src_idx.ptr(), size_t(src_idx.size()),
						pos_f32.ptr(), size_t(verts.size()), sizeof(float) * 3,
						size_t(target_idx), 1.0f, opts, &out_err);
				// Retry without border lock if a closed mesh couldn't reach target ratio under strict lock.
				if (new_count > size_t(float(orig_indices.size()) * (ratio + 0.15f)) && opts != 0u) {
					new_count = SurfaceTool::simplify_func(
							dst_idx.ptrw(), src_idx.ptr(), size_t(src_idx.size()),
							pos_f32.ptr(), size_t(verts.size()), sizeof(float) * 3,
							size_t(target_idx), 1.0f, 0u, &out_err);
				}
				if (new_count >= 3) {
					PackedInt32Array new_idx;
					new_idx.resize(int(new_count));
					for (size_t k = 0; k < new_count; k++) {
						new_idx.set(int(k), int(dst_idx[int(k)]));
					}
					arrays[Mesh::ARRAY_INDEX] = new_idx;
				}
			}
			result->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			if (p_mesh->surface_get_material(s).is_valid()) {
				result->surface_set_material(result->get_surface_count() - 1, p_mesh->surface_get_material(s));
			}
		}
	}
	return result;
}

Ref<ImageTexture> HybridHLODBuilder::bake_cluster_atlas(const Array &p_materials, int p_atlas_size) {
	int sz = CLAMP(p_atlas_size, 64, 2048);
	int count = MAX(1, p_materials.size());
	int grid = int(Math::ceil(Math::sqrt(double(count))));
	int cell = MAX(8, sz / grid);
	int final_sz = cell * grid;

	Ref<Image> atlas = Image::create_empty(final_sz, final_sz, false, Image::FORMAT_RGBA8);
	atlas->fill(Color(0.5f, 0.5f, 0.5f, 1.0f));

	for (int i = 0; i < p_materials.size(); i++) {
		int gx = i % grid;
		int gy = i / grid;
		Color tint(0.6f, 0.6f, 0.6f, 1.0f);
		Ref<Image> src_img;
		if (Object *obj = p_materials[i].get_validated_object()) {
			if (StandardMaterial3D *sm = Object::cast_to<StandardMaterial3D>(obj)) {
				tint = sm->get_albedo();
				Ref<Texture2D> t = sm->get_texture(StandardMaterial3D::TEXTURE_ALBEDO);
				if (t.is_valid()) {
					src_img = t->get_image();
				}
			} else {
				Variant c = obj->get(SNAME("albedo_color"));
				if (c.get_type() == Variant::COLOR) {
					tint = Color(c);
				}
			}
		}
		if (src_img.is_valid() && !src_img->is_empty()) {
			Ref<Image> resized = src_img->duplicate();
			if (resized->is_compressed()) {
				resized->decompress();
			}
			resized->convert(Image::FORMAT_RGBA8);
			resized->resize(cell, cell, Image::INTERPOLATE_BILINEAR);
			atlas->blit_rect(resized, Rect2i(0, 0, cell, cell), Vector2i(gx * cell, gy * cell));
		} else {
			atlas->fill_rect(Rect2i(gx * cell, gy * cell, cell, cell), tint);
		}
	}
	atlas->generate_mipmaps();
	return ImageTexture::create_from_image(atlas);
}

void HybridHLODBuilder::_bind_methods() {
	ClassDB::bind_method(D_METHOD("simplify_mesh", "mesh", "target_ratio", "max_error"), &HybridHLODBuilder::simplify_mesh, DEFVAL(0.25f), DEFVAL(0.05f));
	ClassDB::bind_method(D_METHOD("simplify_mesh_qem", "mesh", "target_ratio", "preserve_chunk_borders"), &HybridHLODBuilder::simplify_mesh_qem, DEFVAL(0.25f), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("bake_cluster_atlas", "materials", "atlas_size"), &HybridHLODBuilder::bake_cluster_atlas, DEFVAL(256));
	ClassDB::bind_method(D_METHOD("build_hlod_proxy", "cluster_root", "target_ratio", "visibility_begin", "visibility_end", "configure_source_ranges"), &HybridHLODBuilder::build_hlod_proxy, DEFVAL(0.2f), DEFVAL(200.0f), DEFVAL(2000.0f), DEFVAL(true));
}

#endif // _3D_DISABLED
