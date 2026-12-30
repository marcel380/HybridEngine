/**************************************************************************/
/*  hybrid_waterfall_3d.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class MeshInstance3D;

class HybridWaterfall3D : public Node3D {
	GDCLASS(HybridWaterfall3D, Node3D);

private:
	static Ref<Shader> waterfall_shader;

	float width = 6.0f;
	float height = 14.0f;
	float curve_bulge = 1.6f;
	float fall_speed = 4.2f;
	Color water_color = Color(0.08f, 0.36f, 0.44f, 0.88f);
	Color plunge_foam_color = Color(0.84f, 0.93f, 0.98f, 1.0f);
	float plunge_foam_height = 0.24f; // Localized strictly at bottom plunge impact (0..1 UV).

	MeshInstance3D *curtain_mesh_instance = nullptr;
	Ref<ArrayMesh> curtain_mesh;
	Ref<ShaderMaterial> waterfall_material;

	void _rebuild_mesh();
	void _sync_material();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_width(float p_w);
	float get_width() const { return width; }

	void set_height(float p_h);
	float get_height() const { return height; }

	void set_curve_bulge(float p_bulge);
	float get_curve_bulge() const { return curve_bulge; }

	void set_fall_speed(float p_speed);
	float get_fall_speed() const { return fall_speed; }

	void set_water_color(const Color &p_col);
	Color get_water_color() const { return water_color; }

	void set_plunge_foam_color(const Color &p_col);
	Color get_plunge_foam_color() const { return plunge_foam_color; }

	void set_plunge_foam_height(float p_h);
	float get_plunge_foam_height() const { return plunge_foam_height; }

	static void cleanup_shared_shader();

	HybridWaterfall3D() = default;
};

#endif // _3D_DISABLED
