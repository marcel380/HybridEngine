/**************************************************************************/
/*  hybrid_decal_pool_3d.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/image_texture.h"

class Decal;

class HybridDecalPool3D : public Node3D {
	GDCLASS(HybridDecalPool3D, Node3D);

public:
	enum DecalPreset {
		PRESET_FOOTPRINT = 0,
		PRESET_SLASH = 1,
		PRESET_CRACK = 2,
		PRESET_PUDDLE = 3,
	};

private:
	struct DecalSlot {
		Decal *node = nullptr;
		Color base_tint = Color(1, 1, 1, 1);
		float age = 0.0f;
		float lifetime = 12.0f;
		bool active = false;
	};

	int max_decals = 64;
	float default_lifetime = 12.0f;
	float fade_duration = 2.0f;
	int cursor = 0;

	LocalVector<DecalSlot> pool;
	Ref<ImageTexture> preset_textures[4];

	void _ensure_pool();
	Ref<ImageTexture> _get_preset_texture(DecalPreset p_preset);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_max_decals(int p_max);
	int get_max_decals() const { return max_decals; }

	void set_default_lifetime(float p_sec);
	float get_default_lifetime() const { return default_lifetime; }

	void set_fade_duration(float p_sec);
	float get_fade_duration() const { return fade_duration; }

	Decal *spawn_decal(const Vector3 &p_world_pos, const Vector3 &p_surface_normal = Vector3(0, 1, 0), const Vector3 &p_size = Vector3(1.2f, 0.5f, 1.2f), const Ref<Texture2D> &p_albedo = Ref<Texture2D>(), const Color &p_tint = Color(1, 1, 1, 1), float p_lifetime = -1.0f, int p_preset = PRESET_FOOTPRINT);
	void step_decals(float p_delta);
	void clear_all();
	int get_active_count() const;
	int get_pool_size() const { return int(pool.size()); }

	HybridDecalPool3D() = default;
};

VARIANT_ENUM_CAST(HybridDecalPool3D::DecalPreset);

#endif // _3D_DISABLED
