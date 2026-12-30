/**************************************************************************/
/*  hybrid_decal_pool_3d.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_decal_pool_3d.h"

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/decal.h"

void HybridDecalPool3D::_ensure_pool() {
	if (!is_inside_tree() || int(pool.size()) == max_decals) {
		return;
	}
	for (uint32_t i = 0; i < pool.size(); i++) {
		if (pool[i].node) {
			pool[i].node->queue_free();
		}
	}
	pool.clear();
	pool.resize(uint32_t(max_decals));
	for (int i = 0; i < max_decals; i++) {
		Decal *d = memnew(Decal);
		d->set_name(vformat("_PooledDecal_%d", i));
		d->set_visible(false);
		add_child(d);
		pool[uint32_t(i)].node = d;
		pool[uint32_t(i)].active = false;
	}
	cursor = 0;
}

Ref<ImageTexture> HybridDecalPool3D::_get_preset_texture(DecalPreset p_preset) {
	int idx = CLAMP(int(p_preset), 0, 3);
	if (preset_textures[idx].is_valid()) {
		return preset_textures[idx];
	}
	const int sz = 64;
	Ref<Image> img = Image::create_empty(sz, sz, false, Image::FORMAT_RGBA8);
	for (int y = 0; y < sz; y++) {
		float v = (float(y) / float(sz - 1)) * 2.0f - 1.0f;
		for (int x = 0; x < sz; x++) {
			float u = (float(x) / float(sz - 1)) * 2.0f - 1.0f;
			Color col(0, 0, 0, 0);
			if (idx == PRESET_FOOTPRINT) {
				float sole = Vector2(u * 1.8f, (v + 0.18f) * 1.15f).length();
				float heel = Vector2(u * 2.1f, (v - 0.52f) * 2.2f).length();
				float a = MAX(1.0f - Math::smoothstep(0.55f, 0.78f, sole), 1.0f - Math::smoothstep(0.45f, 0.72f, heel));
				col = Color(0.18f, 0.15f, 0.12f, CLAMP(a * 0.75f, 0.0f, 1.0f));
			} else if (idx == PRESET_SLASH) {
				float diag = Math::abs(u * 0.7f - v * 0.7f);
				float len = Math::abs(u * 0.7f + v * 0.7f);
				float a = (1.0f - Math::smoothstep(0.03f, 0.14f, diag)) * (1.0f - Math::smoothstep(0.65f, 0.95f, len));
				col = Color(0.10f, 0.08f, 0.09f, CLAMP(a * 0.92f, 0.0f, 1.0f));
			} else if (idx == PRESET_CRACK) {
				float r = Vector2(u, v).length();
				float ang = Math::atan2(v, u);
				float spokes = Math::abs(Math::sin(ang * 5.0f + r * 3.0f));
				float a = (1.0f - Math::smoothstep(0.05f, 0.22f, spokes)) * (1.0f - Math::smoothstep(0.3f, 0.95f, r));
				col = Color(0.12f, 0.11f, 0.10f, CLAMP(a * 0.85f, 0.0f, 1.0f));
			} else {
				float r = Vector2(u, v).length() + 0.12f * Math::sin(u * 5.0f) * Math::cos(v * 5.0f);
				float a = 1.0f - Math::smoothstep(0.45f, 0.88f, r);
				col = Color(0.12f, 0.22f, 0.28f, CLAMP(a * 0.65f, 0.0f, 1.0f));
			}
			img->set_pixel(x, y, col);
		}
	}
	preset_textures[idx] = ImageTexture::create_from_image(img);
	return preset_textures[idx];
}

void HybridDecalPool3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_pool();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			step_decals(float(get_process_delta_time()));
		} break;
	}
}

Decal *HybridDecalPool3D::spawn_decal(const Vector3 &p_world_pos, const Vector3 &p_surface_normal, const Vector3 &p_size, const Ref<Texture2D> &p_albedo, const Color &p_tint, float p_lifetime, int p_preset) {
	_ensure_pool();
	if (pool.is_empty()) {
		return nullptr;
	}

	int slot_idx = cursor;
	cursor = (cursor + 1) % int(pool.size());
	DecalSlot &slot = pool[uint32_t(slot_idx)];
	if (!slot.node) {
		return nullptr;
	}

	Ref<Texture2D> tex = p_albedo.is_valid() ? p_albedo : Ref<Texture2D>(_get_preset_texture(DecalPreset(p_preset)));
	slot.node->set_texture(Decal::TEXTURE_ALBEDO, tex);
	slot.node->set_size(p_size);
	slot.node->set_modulate(p_tint);
	slot.base_tint = p_tint;
	slot.age = 0.0f;
	slot.lifetime = (p_lifetime > 0.0f) ? p_lifetime : default_lifetime;
	slot.active = true;

	// Align decal -Y projection axis with surface normal.
	Vector3 up = p_surface_normal.length_squared() > real_t(1e-5) ? p_surface_normal.normalized() : Vector3(0, 1, 0);
	Vector3 ref_fwd = (Math::abs(up.y) > real_t(0.95)) ? Vector3(0, 0, -1) : Vector3(0, 1, 0);
	Vector3 right = ref_fwd.cross(up).normalized();
	Vector3 fwd = up.cross(right).normalized();
	Transform3D xf(Basis(right, up, fwd), p_world_pos);
	slot.node->set_global_transform(xf);
	slot.node->set_visible(true);
	return slot.node;
}

void HybridDecalPool3D::step_decals(float p_delta) {
	for (uint32_t i = 0; i < pool.size(); i++) {
		DecalSlot &s = pool[i];
		if (!s.active || !s.node) {
			continue;
		}
		s.age += p_delta;
		if (s.age >= s.lifetime) {
			s.active = false;
			s.node->set_visible(false);
		} else if (fade_duration > 0.01f && s.age > s.lifetime - fade_duration) {
			float rem = CLAMP((s.lifetime - s.age) / fade_duration, 0.0f, 1.0f);
			Color c = s.base_tint;
			c.a *= rem;
			s.node->set_modulate(c);
		}
	}
}

void HybridDecalPool3D::clear_all() {
	for (uint32_t i = 0; i < pool.size(); i++) {
		pool[i].active = false;
		if (pool[i].node) {
			pool[i].node->set_visible(false);
		}
	}
}

int HybridDecalPool3D::get_active_count() const {
	int count = 0;
	for (uint32_t i = 0; i < pool.size(); i++) {
		if (pool[i].active) {
			count++;
		}
	}
	return count;
}

void HybridDecalPool3D::set_max_decals(int p_max) {
	int v = CLAMP(p_max, 4, 512);
	if (v == max_decals) {
		return;
	}
	max_decals = v;
	if (is_inside_tree()) {
		_ensure_pool();
	}
}
void HybridDecalPool3D::set_default_lifetime(float p_sec) { default_lifetime = MAX(0.5f, p_sec); }
void HybridDecalPool3D::set_fade_duration(float p_sec) { fade_duration = MAX(0.0f, p_sec); }

void HybridDecalPool3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_decals", "max_decals"), &HybridDecalPool3D::set_max_decals);
	ClassDB::bind_method(D_METHOD("get_max_decals"), &HybridDecalPool3D::get_max_decals);
	ClassDB::bind_method(D_METHOD("set_default_lifetime", "seconds"), &HybridDecalPool3D::set_default_lifetime);
	ClassDB::bind_method(D_METHOD("get_default_lifetime"), &HybridDecalPool3D::get_default_lifetime);
	ClassDB::bind_method(D_METHOD("set_fade_duration", "seconds"), &HybridDecalPool3D::set_fade_duration);
	ClassDB::bind_method(D_METHOD("get_fade_duration"), &HybridDecalPool3D::get_fade_duration);

	ClassDB::bind_method(D_METHOD("spawn_decal", "world_pos", "surface_normal", "size", "albedo", "tint", "lifetime", "preset"), &HybridDecalPool3D::spawn_decal, DEFVAL(Vector3(0, 1, 0)), DEFVAL(Vector3(1.2f, 0.5f, 1.2f)), DEFVAL(Ref<Texture2D>()), DEFVAL(Color(1, 1, 1, 1)), DEFVAL(-1.0f), DEFVAL(int(PRESET_FOOTPRINT)));
	ClassDB::bind_method(D_METHOD("step_decals", "delta"), &HybridDecalPool3D::step_decals);
	ClassDB::bind_method(D_METHOD("clear_all"), &HybridDecalPool3D::clear_all);
	ClassDB::bind_method(D_METHOD("get_active_count"), &HybridDecalPool3D::get_active_count);
	ClassDB::bind_method(D_METHOD("get_pool_size"), &HybridDecalPool3D::get_pool_size);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_decals", PROPERTY_HINT_RANGE, "4,512,4"), "set_max_decals", "get_max_decals");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "default_lifetime", PROPERTY_HINT_RANGE, "0.5,120.0,0.5,suffix:s"), "set_default_lifetime", "get_default_lifetime");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fade_duration", PROPERTY_HINT_RANGE, "0.0,10.0,0.1,suffix:s"), "set_fade_duration", "get_fade_duration");

	BIND_ENUM_CONSTANT(PRESET_FOOTPRINT);
	BIND_ENUM_CONSTANT(PRESET_SLASH);
	BIND_ENUM_CONSTANT(PRESET_CRACK);
	BIND_ENUM_CONSTANT(PRESET_PUDDLE);
}

#endif // _3D_DISABLED
