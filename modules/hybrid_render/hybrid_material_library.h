/**************************************************************************/
/*  hybrid_material_library.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

class HybridMaterialLibrary : public RefCounted {
	GDCLASS(HybridMaterialLibrary, RefCounted);

private:
	static Ref<Shader> hair_shader;
	static Ref<Shader> skin_shader;
	static Ref<Shader> eye_shader;
	static Ref<Shader> crystal_shader;

protected:
	static void _bind_methods();

public:
	static Ref<ShaderMaterial> create_anisotropic_hair(const Color &p_base_color = Color(0.18f, 0.24f, 0.48f), const Color &p_primary_highlight = Color(0.65f, 0.78f, 1.0f), const Color &p_secondary_highlight = Color(0.40f, 0.52f, 0.85f), float p_shift_primary = 0.14f, float p_shift_secondary = -0.18f, bool p_anime_angel_ring = true);
	static Ref<ShaderMaterial> create_sss_skin(const Color &p_skin_color = Color(0.95f, 0.80f, 0.70f), const Color &p_subsurface_color = Color(0.88f, 0.34f, 0.24f), float p_sss_strength = 0.55f, float p_roughness = 0.42f);
	static Ref<ShaderMaterial> create_parallax_eye(const Color &p_iris_color = Color(0.14f, 0.52f, 0.82f), const Color &p_pupil_color = Color(0.03f, 0.04f, 0.08f), float p_iris_depth = 0.06f, float p_cornea_gloss = 0.92f);
	static Ref<ShaderMaterial> create_crystal_hologram(const Color &p_tint = Color(0.28f, 0.86f, 1.0f, 0.75f), float p_fresnel_power = 3.2f, float p_scanline_density = 42.0f, float p_refraction_strength = 0.045f, bool p_hologram_mode = false);

	static void cleanup_shared_shaders();

	HybridMaterialLibrary() = default;
};

#endif // _3D_DISABLED
