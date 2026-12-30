/**************************************************************************/
/*  hybrid_gpu_culler.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/math/projection.h"
#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"

class Camera3D;
class MultiMeshInstance3D;
class RenderingDevice;

// T001: GPU-Driven Frustum & Hi-Z Occlusion Culler running on Vulkan 1.3 Compute Shaders (RX 580 Polaris safe) with CPU fallback.
class HybridGPUCuller : public RefCounted {
	GDCLASS(HybridGPUCuller, RefCounted);

private:
	struct HiZMip {
		int width = 0;
		int height = 0;
		LocalVector<float> depths;
	};

	LocalVector<Vector4> instance_spheres; // xyz = center, w = radius
	LocalVector<HiZMip> hiz_pyramid;

	RenderingDevice *local_rd = nullptr;
	RID compute_shader;
	RID compute_pipeline;
	bool rd_init_attempted = false;
	bool gpu_compute_available = false;

	// Last run telemetry.
	int last_total = 0;
	int last_visible = 0;
	int last_culled = 0;
	int64_t last_elapsed_usec = 0;
	bool last_used_gpu = false;

	void _ensure_rd_pipeline();
	void _cleanup_rd();
	bool _run_gpu_cull(const Vector<Plane> &p_planes, const Projection &p_vp, float p_max_dist, const Vector3 &p_cam_pos, PackedInt32Array &r_visible);
	void _run_cpu_cull(const Vector<Plane> &p_planes, const Projection &p_vp, float p_max_dist, const Vector3 &p_cam_pos, PackedInt32Array &r_visible);
	bool _is_occluded_hiz_cpu(const Vector3 &p_center, float p_radius, const Projection &p_vp) const;

protected:
	static void _bind_methods();

public:
	void set_instances(const PackedVector3Array &p_centers, const PackedFloat32Array &p_radii);
	void clear_instances();
	int get_instance_count() const { return int(instance_spheres.size()); }

	bool build_hiz_pyramid(const Ref<Image> &p_depth_image);
	bool build_hiz_pyramid_from_array(const PackedFloat32Array &p_depths, int p_width, int p_height);
	int get_hiz_mip_count() const { return int(hiz_pyramid.size()); }
	void clear_hiz_pyramid() { hiz_pyramid.clear(); }

	Dictionary cull_with_matrices(const Transform3D &p_camera_transform, const Projection &p_projection, float p_max_distance = 500.0f);
	Dictionary cull_frustum_and_hiz(Camera3D *p_camera, float p_max_distance = 500.0f);
	int apply_to_multimesh(MultiMeshInstance3D *p_mmi, const TypedArray<Transform3D> &p_all_transforms, const PackedInt32Array &p_visible_indices) const;

	bool is_gpu_compute_active() const { return gpu_compute_available; }
	Dictionary get_stats() const;

	HybridGPUCuller() = default;
	~HybridGPUCuller();
};

#endif // _3D_DISABLED
