/**************************************************************************/
/*  hybrid_gpu_culler.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_gpu_culler.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/resources/multimesh.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#include <cstring>

static const char *HYBRID_CULL_COMPUTE_GLSL = R"GLSL(
#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0, std430) readonly buffer InstanceSpheres {
	vec4 spheres[];
};

layout(set = 0, binding = 1, std430) readonly buffer CullParams {
	vec4 planes[6];
	mat4 view_proj;
	vec4 cam_pos_max_dist; // xyz = cam_pos, w = max_dist
	uvec4 dims; // x = count, y = hiz_w, z = hiz_h, w = use_hiz
};

layout(set = 0, binding = 2, std430) readonly buffer HiZBuffer {
	float hiz_depths[];
};

layout(set = 0, binding = 3, std430) writeonly buffer VisibilityOut {
	uint visible_flags[];
};

void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= dims.x) {
		return;
	}
	vec4 sp = spheres[idx];
	vec3 center = sp.xyz;
	float radius = sp.w;

	// Distance cull.
	vec3 delta = center - cam_pos_max_dist.xyz;
	float max_d = cam_pos_max_dist.w + radius;
	if (dot(delta, delta) > max_d * max_d) {
		visible_flags[idx] = 0u;
		return;
	}

	// Frustum 6-plane sphere test (Godot planes point outward -> positive distance means outside).
	for (int p = 0; p < 6; p++) {
		float dist = dot(planes[p].xyz, center) - planes[p].w;
		if (dist > radius) {
			visible_flags[idx] = 0u;
			return;
		}
	}

	// Optional Hi-Z conservative occlusion test.
	if (dims.w != 0u && dims.y > 0u && dims.z > 0u) {
		vec4 clip = view_proj * vec4(center, 1.0);
		if (clip.w > 0.001) {
			vec3 ndc = clip.xyz / clip.w;
			vec2 uv = ndc.xy * 0.5 + 0.5;
			if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
				uint px = min(dims.y - 1u, uint(uv.x * float(dims.y)));
				uint py = min(dims.z - 1u, uint(uv.y * float(dims.z)));
				float occluder_z = hiz_depths[py * dims.y + px];
				// Standard depth [0..1] where smaller is closer; conservatively bias by radius/clip.w.
				float obj_z = clamp(ndc.z * 0.5 + 0.5 - (radius / max(clip.w, 0.1)), 0.0, 1.0);
				if (obj_z > occluder_z + 0.002) {
					visible_flags[idx] = 0u;
					return;
				}
			}
		}
	}

	visible_flags[idx] = 1u;
}
)GLSL";

struct GPUCullParamsBlock {
	float planes[6][4];
	float view_proj[16];
	float cam_pos_max_dist[4];
	uint32_t dims[4];
};

HybridGPUCuller::~HybridGPUCuller() {
	_cleanup_rd();
}

void HybridGPUCuller::_cleanup_rd() {
	if (local_rd) {
		if (compute_pipeline.is_valid()) {
			local_rd->free_rid(compute_pipeline);
			compute_pipeline = RID();
		}
		if (compute_shader.is_valid()) {
			local_rd->free_rid(compute_shader);
			compute_shader = RID();
		}
		memdelete(local_rd);
		local_rd = nullptr;
	}
	gpu_compute_available = false;
}

void HybridGPUCuller::_ensure_rd_pipeline() {
	if (rd_init_attempted) {
		return;
	}
	rd_init_attempted = true;
	if (!RenderingServer::get_singleton()) {
		return;
	}
	local_rd = RenderingServer::get_singleton()->create_local_rendering_device();
	if (!local_rd) {
		return;
	}

	String err_str;
	Vector<uint8_t> spirv = local_rd->shader_compile_spirv_from_source(
			RenderingDevice::SHADER_STAGE_COMPUTE,
			String::utf8(HYBRID_CULL_COMPUTE_GLSL),
			RenderingDevice::SHADER_LANGUAGE_GLSL,
			&err_str,
			true);
	if (spirv.is_empty() || !err_str.is_empty()) {
		WARN_PRINT("HybridGPUCuller compute shader compile failed, using CPU fallback: " + err_str);
		_cleanup_rd();
		return;
	}

	RenderingDevice::ShaderStageSPIRVData stage;
	stage.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
	stage.spirv = spirv;
	Vector<RenderingDevice::ShaderStageSPIRVData> stages;
	stages.push_back(stage);

	compute_shader = local_rd->shader_create_from_spirv(stages, "HybridGPUCuller");
	if (!compute_shader.is_valid()) {
		_cleanup_rd();
		return;
	}
	compute_pipeline = local_rd->compute_pipeline_create(compute_shader);
	if (!compute_pipeline.is_valid()) {
		_cleanup_rd();
		return;
	}
	gpu_compute_available = true;
}

void HybridGPUCuller::set_instances(const PackedVector3Array &p_centers, const PackedFloat32Array &p_radii) {
	int count = MIN(p_centers.size(), p_radii.size());
	instance_spheres.resize(uint32_t(count));
	for (int i = 0; i < count; i++) {
		const Vector3 &c = p_centers[i];
		instance_spheres[uint32_t(i)] = Vector4(float(c.x), float(c.y), float(c.z), MAX(0.05f, p_radii[i]));
	}
}

void HybridGPUCuller::clear_instances() {
	instance_spheres.clear();
}

bool HybridGPUCuller::build_hiz_pyramid_from_array(const PackedFloat32Array &p_depths, int p_width, int p_height) {
	hiz_pyramid.clear();
	ERR_FAIL_COND_V(p_width <= 0 || p_height <= 0 || p_depths.size() < p_width * p_height, false);

	HiZMip mip0;
	mip0.width = p_width;
	mip0.height = p_height;
	mip0.depths.resize(uint32_t(p_width * p_height));
	for (int i = 0; i < p_width * p_height; i++) {
		mip0.depths[uint32_t(i)] = CLAMP(p_depths[i], 0.0f, 1.0f);
	}
	hiz_pyramid.push_back(mip0);

	// Downsample conservatively with max() per 2x2 block down to 1x1.
	int cur_w = p_width;
	int cur_h = p_height;
	while (cur_w > 1 || cur_h > 1) {
		const HiZMip &prev = hiz_pyramid[hiz_pyramid.size() - 1];
		int nw = MAX(1, cur_w / 2);
		int nh = MAX(1, cur_h / 2);
		HiZMip next;
		next.width = nw;
		next.height = nh;
		next.depths.resize(uint32_t(nw * nh));
		for (int y = 0; y < nh; y++) {
			int sy0 = MIN(prev.height - 1, y * 2);
			int sy1 = MIN(prev.height - 1, y * 2 + 1);
			for (int x = 0; x < nw; x++) {
				int sx0 = MIN(prev.width - 1, x * 2);
				int sx1 = MIN(prev.width - 1, x * 2 + 1);
				float d00 = prev.depths[uint32_t(sy0 * prev.width + sx0)];
				float d10 = prev.depths[uint32_t(sy0 * prev.width + sx1)];
				float d01 = prev.depths[uint32_t(sy1 * prev.width + sx0)];
				float d11 = prev.depths[uint32_t(sy1 * prev.width + sx1)];
				next.depths[uint32_t(y * nw + x)] = MAX(MAX(d00, d10), MAX(d01, d11));
			}
		}
		hiz_pyramid.push_back(next);
		cur_w = nw;
		cur_h = nh;
	}
	return true;
}

bool HybridGPUCuller::build_hiz_pyramid(const Ref<Image> &p_depth_image) {
	ERR_FAIL_COND_V(p_depth_image.is_null() || p_depth_image->is_empty(), false);
	int w = p_depth_image->get_width();
	int h = p_depth_image->get_height();
	PackedFloat32Array arr;
	arr.resize(w * h);
	float *dst = arr.ptrw();
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			dst[y * w + x] = p_depth_image->get_pixel(x, y).r;
		}
	}
	return build_hiz_pyramid_from_array(arr, w, h);
}

bool HybridGPUCuller::_is_occluded_hiz_cpu(const Vector3 &p_center, float p_radius, const Projection &p_vp) const {
	if (hiz_pyramid.is_empty()) {
		return false;
	}
	const HiZMip &mip = hiz_pyramid[0];
	Plane clip = p_vp.xform4(Plane(p_center.x, p_center.y, p_center.z, 1.0));
	if (clip.d <= real_t(0.001)) {
		return false;
	}
	float inv_w = float(1.0 / clip.d);
	float ndc_x = float(clip.normal.x) * inv_w;
	float ndc_y = float(clip.normal.y) * inv_w;
	float ndc_z = float(clip.normal.z) * inv_w;
	float u = ndc_x * 0.5f + 0.5f;
	float v = ndc_y * 0.5f + 0.5f;
	if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
		return false;
	}
	int px = CLAMP(int(u * float(mip.width)), 0, mip.width - 1);
	int py = CLAMP(int(v * float(mip.height)), 0, mip.height - 1);
	float occluder_z = mip.depths[uint32_t(py * mip.width + px)];
	float obj_z = CLAMP(ndc_z * 0.5f + 0.5f - (p_radius / MAX(float(clip.d), 0.1f)), 0.0f, 1.0f);
	return obj_z > occluder_z + 0.002f;
}

bool HybridGPUCuller::_run_gpu_cull(const Vector<Plane> &p_planes, const Projection &p_vp, float p_max_dist, const Vector3 &p_cam_pos, PackedInt32Array &r_visible) {
	if (!gpu_compute_available || !local_rd || instance_spheres.is_empty()) {
		return false;
	}

	uint32_t count = instance_spheres.size();
	uint32_t sphere_bytes = count * sizeof(float) * 4;
	Vector<uint8_t> sp_data;
	sp_data.resize(int(sphere_bytes));
	float *sp_ptr = reinterpret_cast<float *>(sp_data.ptrw());
	for (uint32_t i = 0; i < count; i++) {
		sp_ptr[i * 4 + 0] = instance_spheres[i].x;
		sp_ptr[i * 4 + 1] = instance_spheres[i].y;
		sp_ptr[i * 4 + 2] = instance_spheres[i].z;
		sp_ptr[i * 4 + 3] = instance_spheres[i].w;
	}

	GPUCullParamsBlock params = {};
	for (int p = 0; p < 6 && p < p_planes.size(); p++) {
		params.planes[p][0] = float(p_planes[p].normal.x);
		params.planes[p][1] = float(p_planes[p].normal.y);
		params.planes[p][2] = float(p_planes[p].normal.z);
		params.planes[p][3] = float(p_planes[p].d);
	}
	for (int col = 0; col < 4; col++) {
		for (int row = 0; row < 4; row++) {
			params.view_proj[col * 4 + row] = float(p_vp.columns[col][row]);
		}
	}
	params.cam_pos_max_dist[0] = float(p_cam_pos.x);
	params.cam_pos_max_dist[1] = float(p_cam_pos.y);
	params.cam_pos_max_dist[2] = float(p_cam_pos.z);
	params.cam_pos_max_dist[3] = p_max_dist;
	params.dims[0] = count;
	params.dims[1] = hiz_pyramid.is_empty() ? 1u : uint32_t(hiz_pyramid[0].width);
	params.dims[2] = hiz_pyramid.is_empty() ? 1u : uint32_t(hiz_pyramid[0].height);
	params.dims[3] = hiz_pyramid.is_empty() ? 0u : 1u;

	Vector<uint8_t> param_bytes;
	param_bytes.resize(int(sizeof(GPUCullParamsBlock)));
	memcpy(param_bytes.ptrw(), &params, sizeof(GPUCullParamsBlock));

	Vector<uint8_t> hiz_bytes;
	if (!hiz_pyramid.is_empty()) {
		uint32_t nb = hiz_pyramid[0].depths.size() * sizeof(float);
		hiz_bytes.resize(int(nb));
		memcpy(hiz_bytes.ptrw(), hiz_pyramid[0].depths.ptr(), nb);
	} else {
		hiz_bytes.resize(sizeof(float));
		float one = 1.0f;
		memcpy(hiz_bytes.ptrw(), &one, sizeof(float));
	}

	uint32_t out_bytes = count * sizeof(uint32_t);
	RID buf_spheres = local_rd->storage_buffer_create(sphere_bytes, sp_data);
	RID buf_params = local_rd->storage_buffer_create(uint32_t(param_bytes.size()), param_bytes);
	RID buf_hiz = local_rd->storage_buffer_create(uint32_t(hiz_bytes.size()), hiz_bytes);
	RID buf_out = local_rd->storage_buffer_create(out_bytes);

	Vector<RenderingDevice::Uniform> uniforms;
	auto add_ssbo = [&](uint32_t p_binding, RID p_buf) {
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
		u.binding = p_binding;
		u.append_id(p_buf);
		uniforms.push_back(u);
	};
	add_ssbo(0, buf_spheres);
	add_ssbo(1, buf_params);
	add_ssbo(2, buf_hiz);
	add_ssbo(3, buf_out);

	RID uset = local_rd->uniform_set_create(uniforms, compute_shader, 0);
	uint32_t groups_x = (count + 63u) / 64u;

	RenderingDevice::ComputeListID clist = local_rd->compute_list_begin();
	local_rd->compute_list_bind_compute_pipeline(clist, compute_pipeline);
	local_rd->compute_list_bind_uniform_set(clist, uset, 0);
	local_rd->compute_list_dispatch(clist, groups_x, 1, 1);
	local_rd->compute_list_end();

	local_rd->submit();
	local_rd->sync();

	Vector<uint8_t> out_data = local_rd->buffer_get_data(buf_out);

	local_rd->free_rid(uset);
	local_rd->free_rid(buf_out);
	local_rd->free_rid(buf_hiz);
	local_rd->free_rid(buf_params);
	local_rd->free_rid(buf_spheres);

	if (uint32_t(out_data.size()) < out_bytes) {
		return false;
	}
	const uint32_t *flags = reinterpret_cast<const uint32_t *>(out_data.ptr());
	for (uint32_t i = 0; i < count; i++) {
		if (flags[i] != 0u) {
			r_visible.push_back(int(i));
		}
	}
	return true;
}

void HybridGPUCuller::_run_cpu_cull(const Vector<Plane> &p_planes, const Projection &p_vp, float p_max_dist, const Vector3 &p_cam_pos, PackedInt32Array &r_visible) {
	uint32_t count = instance_spheres.size();
	for (uint32_t i = 0; i < count; i++) {
		const Vector4 &sp = instance_spheres[i];
		Vector3 c(sp.x, sp.y, sp.z);
		float r = sp.w;
		float max_d = p_max_dist + r;
		if (float(c.distance_squared_to(p_cam_pos)) > max_d * max_d) {
			continue;
		}
		bool outside = false;
		for (int p = 0; p < p_planes.size(); p++) {
			if (p_planes[p].distance_to(c) > real_t(r)) {
				outside = true;
				break;
			}
		}
		if (outside) {
			continue;
		}
		if (_is_occluded_hiz_cpu(c, r, p_vp)) {
			continue;
		}
		r_visible.push_back(int(i));
	}
}

Dictionary HybridGPUCuller::cull_with_matrices(const Transform3D &p_camera_transform, const Projection &p_projection, float p_max_distance) {
	_ensure_rd_pipeline();

	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;

	Projection view_proj = p_projection * Projection(p_camera_transform.affine_inverse());
	Vector<Plane> planes = view_proj.get_projection_planes(Transform3D());
	PackedInt32Array visible;

	bool used_gpu = false;
	if (!instance_spheres.is_empty()) {
		if (gpu_compute_available) {
			used_gpu = _run_gpu_cull(planes, view_proj, p_max_distance, p_camera_transform.origin, visible);
		}
		if (!used_gpu) {
			_run_cpu_cull(planes, view_proj, p_max_distance, p_camera_transform.origin, visible);
		}
	}

	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	last_elapsed_usec = int64_t((t1 >= t0) ? (t1 - t0) : 0);
	last_total = int(instance_spheres.size());
	last_visible = visible.size();
	last_culled = MAX(0, last_total - last_visible);
	last_used_gpu = used_gpu;

	Dictionary out = get_stats();
	out["visible_indices"] = visible;
	return out;
}

Dictionary HybridGPUCuller::cull_frustum_and_hiz(Camera3D *p_camera, float p_max_distance) {
	ERR_FAIL_NULL_V(p_camera, Dictionary());
	Transform3D xf = p_camera->is_inside_tree() ? p_camera->get_global_transform() : p_camera->get_transform();
	Projection proj = p_camera->get_camera_projection();
	return cull_with_matrices(xf, proj, p_max_distance);
}

int HybridGPUCuller::apply_to_multimesh(MultiMeshInstance3D *p_mmi, const TypedArray<Transform3D> &p_all_transforms, const PackedInt32Array &p_visible_indices) const {
	ERR_FAIL_NULL_V(p_mmi, 0);
	Ref<MultiMesh> mm = p_mmi->get_multimesh();
	ERR_FAIL_COND_V(mm.is_null(), 0);
	int vis_count = p_visible_indices.size();
	if (mm->get_instance_count() < vis_count) {
		mm->set_instance_count(vis_count);
	}
	int written = 0;
	for (int i = 0; i < vis_count; i++) {
		int src_idx = p_visible_indices[i];
		if (src_idx >= 0 && src_idx < p_all_transforms.size()) {
			mm->set_instance_transform(written++, Transform3D(p_all_transforms[src_idx]));
		}
	}
	mm->set_visible_instance_count(written);
	return written;
}

Dictionary HybridGPUCuller::get_stats() const {
	Dictionary d;
	d["total_instances"] = last_total;
	d["visible_count"] = last_visible;
	d["culled_count"] = last_culled;
	d["cull_ratio_pct"] = last_total > 0 ? (double(last_culled) / double(last_total)) * 100.0 : 0.0;
	d["elapsed_usec"] = last_elapsed_usec;
	d["elapsed_ms"] = double(last_elapsed_usec) / 1000.0;
	d["gpu_compute_used"] = last_used_gpu;
	d["gpu_compute_available"] = gpu_compute_available;
	d["hiz_mips"] = int(hiz_pyramid.size());
	return d;
}

void HybridGPUCuller::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_instances", "centers", "radii"), &HybridGPUCuller::set_instances);
	ClassDB::bind_method(D_METHOD("clear_instances"), &HybridGPUCuller::clear_instances);
	ClassDB::bind_method(D_METHOD("get_instance_count"), &HybridGPUCuller::get_instance_count);
	ClassDB::bind_method(D_METHOD("build_hiz_pyramid", "depth_image"), &HybridGPUCuller::build_hiz_pyramid);
	ClassDB::bind_method(D_METHOD("build_hiz_pyramid_from_array", "depths", "width", "height"), &HybridGPUCuller::build_hiz_pyramid_from_array);
	ClassDB::bind_method(D_METHOD("get_hiz_mip_count"), &HybridGPUCuller::get_hiz_mip_count);
	ClassDB::bind_method(D_METHOD("clear_hiz_pyramid"), &HybridGPUCuller::clear_hiz_pyramid);
	ClassDB::bind_method(D_METHOD("cull_with_matrices", "camera_transform", "projection", "max_distance"), &HybridGPUCuller::cull_with_matrices, DEFVAL(500.0f));
	ClassDB::bind_method(D_METHOD("cull_frustum_and_hiz", "camera", "max_distance"), &HybridGPUCuller::cull_frustum_and_hiz, DEFVAL(500.0f));
	ClassDB::bind_method(D_METHOD("apply_to_multimesh", "multimesh_instance", "all_transforms", "visible_indices"), &HybridGPUCuller::apply_to_multimesh);
	ClassDB::bind_method(D_METHOD("is_gpu_compute_active"), &HybridGPUCuller::is_gpu_compute_active);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridGPUCuller::get_stats);
}

#endif // _3D_DISABLED
