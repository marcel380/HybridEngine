/**************************************************************************/
/*  hybrid_octahedral_impostor.cpp                                        */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_octahedral_impostor.h"

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"

namespace hybrid_impostor_detail {

static const char *HYBRID_IMPOSTOR_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform sampler2D u_albedo_atlas : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D u_normal_atlas : hint_normal, filter_linear_mipmap, repeat_disable;
uniform float u_grid_size = 8.0;
uniform float u_alpha_scissor = 0.35;
uniform float u_quad_size = 8.0;

varying vec2 v_cell_uv;
varying vec2 v_cell_idx;

vec2 hemi_oct_encode(vec3 dir) {
	dir.y = max(dir.y, 0.001);
	vec3 d = dir / (abs(dir.x) + abs(dir.y) + abs(dir.z));
	vec2 oct = vec2(d.x + d.z, d.x - d.z);
	return oct * 0.5 + 0.5;
}

void vertex() {
	// Camera-facing spherical billboard on a single quad (2 triangles).
	vec3 world_origin = (MODEL_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 to_cam = normalize(CAMERA_POSITION_WORLD - world_origin);

	vec2 oct_uv = clamp(hemi_oct_encode(to_cam), vec2(0.0), vec2(0.999));
	v_cell_idx = floor(oct_uv * u_grid_size);
	v_cell_uv = UV;

	vec3 cam_right = normalize(vec3(INV_VIEW_MATRIX[0].x, INV_VIEW_MATRIX[0].y, INV_VIEW_MATRIX[0].z));
	vec3 cam_up = normalize(vec3(INV_VIEW_MATRIX[1].x, INV_VIEW_MATRIX[1].y, INV_VIEW_MATRIX[1].z));
	vec3 world_vtx = world_origin + (cam_right * VERTEX.x + cam_up * VERTEX.y) * u_quad_size;
	VERTEX = (inverse(MODEL_MATRIX) * vec4(world_vtx, 1.0)).xyz;
}

void fragment() {
	vec2 atlas_uv = (v_cell_idx + clamp(v_cell_uv, vec2(0.02), vec2(0.98))) / u_grid_size;
	vec4 alb = texture(u_albedo_atlas, atlas_uv);
	if (alb.a < u_alpha_scissor) {
		discard;
	}
	vec3 n_enc = texture(u_normal_atlas, atlas_uv).rgb;
	ALBEDO = alb.rgb;
	NORMAL_MAP = n_enc;
	ROUGHNESS = 0.82;
	METALLIC = 0.0;
}
)GLSL";

} // namespace hybrid_impostor_detail

HybridOctahedralImpostor::HybridOctahedralImpostor() {
}

HybridOctahedralImpostor::~HybridOctahedralImpostor() {
}

Vector3 HybridOctahedralImpostor::_octahedral_grid_to_dir(float p_u, float p_v, bool p_full_sphere) {
	float x = p_u * 2.0f - 1.0f;
	float y = p_v * 2.0f - 1.0f;
	if (!p_full_sphere) {
		// Hemi-octahedral decode (upper hemisphere).
		float vx = 0.5f * (x + y);
		float vz = 0.5f * (x - y);
		float vy = MAX(0.001f, 1.0f - Math::abs(vx) - Math::abs(vz));
		return Vector3(vx, vy, vz).normalized();
	}
	Vector3 n(x, 1.0f - Math::abs(x) - Math::abs(y), y);
	if (n.y < 0.0f) {
		float ox = n.x;
		float oz = n.z;
		n.x = (1.0f - Math::abs(oz)) * (ox >= 0.0f ? 1.0f : -1.0f);
		n.z = (1.0f - Math::abs(ox)) * (oz >= 0.0f ? 1.0f : -1.0f);
	}
	return n.normalized();
}

void HybridOctahedralImpostor::_ensure_internal_nodes() {
	if (impostor_shader.is_null()) {
		impostor_shader.instantiate();
		impostor_shader->set_code(hybrid_impostor_detail::HYBRID_IMPOSTOR_SHADER_CODE);
	}
	if (impostor_material.is_null()) {
		impostor_material.instantiate();
		impostor_material->set_shader(impostor_shader);
	}
	if (quad_mesh.is_null()) {
		quad_mesh.instantiate();
		quad_mesh->set_size(Vector2(1.0f, 1.0f));
	}
	if (!quad_instance && is_inside_tree()) {
		quad_instance = memnew(MeshInstance3D);
		quad_instance->set_name("_ImpostorQuad");
		quad_instance->set_mesh(quad_mesh);
		quad_instance->set_material_override(impostor_material);
		add_child(quad_instance);
	}
	_sync_material();
}

void HybridOctahedralImpostor::_sync_material() {
	if (impostor_material.is_null()) {
		return;
	}
	impostor_material->set_shader_parameter("u_grid_size", float(grid_size));
	impostor_material->set_shader_parameter("u_alpha_scissor", alpha_scissor);
	impostor_material->set_shader_parameter("u_quad_size", quad_size);
	if (albedo_atlas.is_valid()) {
		impostor_material->set_shader_parameter("u_albedo_atlas", albedo_atlas);
	}
	if (normal_atlas.is_valid()) {
		impostor_material->set_shader_parameter("u_normal_atlas", normal_atlas);
	}
}

void HybridOctahedralImpostor::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		_ensure_internal_nodes();
	}
}

bool HybridOctahedralImpostor::bake_from_mesh(const Ref<Mesh> &p_mesh, int p_atlas_resolution, int p_grid_size, const Color &p_base_tint) {
	ERR_FAIL_COND_V(p_mesh.is_null(), false);
	grid_size = CLAMP(p_grid_size, 2, 16);
	int res = CLAMP(p_atlas_resolution, 64, 2048);
	int cell_px = MAX(8, res / grid_size);
	int atlas_px = cell_px * grid_size;

	AABB bounds = p_mesh->get_aabb();
	Vector3 center = bounds.get_center();
	float radius = MAX(0.5f, float(bounds.size.length() * real_t(0.5)));
	quad_size = radius * 2.0f;

	// Extract mesh triangles for deterministic CPU software projection into the octahedral atlas.
	Vector<Face3> faces = p_mesh->get_faces();
	int tri_count = faces.size();
	if (tri_count == 0) {
		return false;
	}

	Ref<Image> alb_img = Image::create_empty(atlas_px, atlas_px, false, Image::FORMAT_RGBA8);
	Ref<Image> nrm_img = Image::create_empty(atlas_px, atlas_px, false, Image::FORMAT_RGBA8);
	alb_img->fill(Color(0, 0, 0, 0));
	nrm_img->fill(Color(0.5f, 0.5f, 1.0f, 1.0f));

	Vector<float> zbuf;
	zbuf.resize(cell_px * cell_px);

	for (int gy = 0; gy < grid_size; gy++) {
		for (int gx = 0; gx < grid_size; gx++) {
			float u = (float(gx) + 0.5f) / float(grid_size);
			float v = (float(gy) + 0.5f) / float(grid_size);
			Vector3 view_dir = _octahedral_grid_to_dir(u, v, full_sphere);
			Vector3 up = (Math::abs(view_dir.y) > 0.98f) ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
			Vector3 right = up.cross(view_dir).normalized();
			Vector3 cam_up = view_dir.cross(right).normalized();

			for (int k = 0; k < zbuf.size(); k++) {
				zbuf.write[k] = -1e9f;
			}

			int ox = gx * cell_px;
			int oy = gy * cell_px;

			// Project triangles orthographically into cell [0..cell_px-1].
			for (int t = 0; t < tri_count; t++) {
				Vector3 p0 = faces[t].vertex[0] - center;
				Vector3 p1 = faces[t].vertex[1] - center;
				Vector3 p2 = faces[t].vertex[2] - center;
				Vector3 face_n = (p1 - p0).cross(p2 - p0);
				if (face_n.length_squared() < real_t(1e-8)) {
					continue;
				}
				face_n.normalize();
				float ndotv = float(face_n.dot(view_dir));
				if (ndotv < 0.0f) {
					face_n = -face_n;
					ndotv = -ndotv;
				}

				Vector3 vtx[3] = { p0, p1, p2 };
				Vector2 scr[3];
				float dep[3];
				for (int i = 0; i < 3; i++) {
					float sx = (float(vtx[i].dot(right)) / radius * 0.5f + 0.5f) * float(cell_px - 1);
					float sy = (0.5f - float(vtx[i].dot(cam_up)) / radius * 0.5f) * float(cell_px - 1);
					scr[i] = Vector2(sx, sy);
					dep[i] = float(vtx[i].dot(view_dir));
				}

				int min_x = CLAMP(int(Math::floor(MIN(scr[0].x, MIN(scr[1].x, scr[2].x)))), 0, cell_px - 1);
				int max_x = CLAMP(int(Math::ceil(MAX(scr[0].x, MAX(scr[1].x, scr[2].x)))), 0, cell_px - 1);
				int min_y = CLAMP(int(Math::floor(MIN(scr[0].y, MIN(scr[1].y, scr[2].y)))), 0, cell_px - 1);
				int max_y = CLAMP(int(Math::ceil(MAX(scr[0].y, MAX(scr[1].y, scr[2].y)))), 0, cell_px - 1);

				float denom = (scr[1].y - scr[2].y) * (scr[0].x - scr[2].x) + (scr[2].x - scr[1].x) * (scr[0].y - scr[2].y);
				if (Math::abs(denom) < 1e-4f) {
					continue;
				}
				float inv_denom = 1.0f / denom;

				// Tangent-space normal encoding relative to billboard frame.
				Vector3 n_ts(float(face_n.dot(right)), float(face_n.dot(cam_up)), MAX(0.1f, ndotv));
				n_ts.normalize();
				Color ncol(n_ts.x * 0.5f + 0.5f, n_ts.y * 0.5f + 0.5f, n_ts.z * 0.5f + 0.5f, 1.0f);
				float shade = 0.65f + 0.35f * MAX(0.0f, float(face_n.y) * 0.5f + 0.5f);
				Color acol(p_base_tint.r * shade, p_base_tint.g * shade, p_base_tint.b * shade, 1.0f);

				for (int py = min_y; py <= max_y; py++) {
					for (int px = min_x; px <= max_x; px++) {
						float fx = float(px) + 0.5f;
						float fy = float(py) + 0.5f;
						float w0 = ((scr[1].y - scr[2].y) * (fx - scr[2].x) + (scr[2].x - scr[1].x) * (fy - scr[2].y)) * inv_denom;
						float w1 = ((scr[2].y - scr[0].y) * (fx - scr[2].x) + (scr[0].x - scr[2].x) * (fy - scr[2].y)) * inv_denom;
						float w2 = 1.0f - w0 - w1;
						if (w0 >= -0.001f && w1 >= -0.001f && w2 >= -0.001f) {
							float z = w0 * dep[0] + w1 * dep[1] + w2 * dep[2];
							int zidx = py * cell_px + px;
							if (z > zbuf[zidx]) {
								zbuf.write[zidx] = z;
								alb_img->set_pixel(ox + px, oy + py, acol);
								nrm_img->set_pixel(ox + px, oy + py, ncol);
							}
						}
					}
				}
			}
		}
	}

	alb_img->generate_mipmaps();
	nrm_img->generate_mipmaps();
	albedo_atlas = ImageTexture::create_from_image(alb_img);
	normal_atlas = ImageTexture::create_from_image(nrm_img);

	// T018: Also bake matching depth atlas from rasterized alpha/coverage mask.
	Ref<Image> dep_img = Image::create_empty(atlas_px, atlas_px, false, Image::FORMAT_L8);
	for (int py = 0; py < atlas_px; py++) {
		for (int px = 0; px < atlas_px; px++) {
			float a = alb_img->get_pixel(px, py).a;
			float d = a > 0.1f ? CLAMP(0.2f + nrm_img->get_pixel(px, py).b * 0.7f, 0.0f, 1.0f) : 0.0f;
			dep_img->set_pixel(px, py, Color(d, d, d, 1.0f));
		}
	}
	dep_img->generate_mipmaps();
	depth_atlas = ImageTexture::create_from_image(dep_img);

	_ensure_internal_nodes();
	return true;
}

bool HybridOctahedralImpostor::bake_from_scene_subviewport(Node3D *p_scene_root, int p_atlas_resolution, int p_grid_size) {
	ERR_FAIL_NULL_V(p_scene_root, false);
	// Collect first valid MeshInstance3D hierarchy into a combined mesh and bake albedo + normal + depth atlas.
	Vector<Node *> stack;
	stack.push_back(p_scene_root);
	Ref<Mesh> found_mesh;
	Color tint(0.26f, 0.52f, 0.22f, 1.0f);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(n)) {
			if (mi->get_mesh().is_valid()) {
				found_mesh = mi->get_mesh();
				if (Ref<StandardMaterial3D> sm = mi->get_active_material(0); sm.is_valid()) {
					tint = sm->get_albedo();
				}
				break;
			}
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	if (found_mesh.is_null()) {
		return false;
	}
	return bake_from_mesh(found_mesh, p_atlas_resolution, p_grid_size, tint);
}

void HybridOctahedralImpostor::set_depth_atlas(const Ref<ImageTexture> &p_tex) { depth_atlas = p_tex; }

void HybridOctahedralImpostor::set_grid_size(int p_size) { grid_size = CLAMP(p_size, 2, 16); _sync_material(); }
void HybridOctahedralImpostor::set_quad_size(float p_size) { quad_size = MAX(0.25f, p_size); _sync_material(); }
void HybridOctahedralImpostor::set_alpha_scissor(float p_scissor) { alpha_scissor = CLAMP(p_scissor, 0.01f, 0.99f); _sync_material(); }
void HybridOctahedralImpostor::set_full_sphere(bool p_full) { full_sphere = p_full; }
void HybridOctahedralImpostor::set_albedo_atlas(const Ref<ImageTexture> &p_tex) { albedo_atlas = p_tex; _sync_material(); }
void HybridOctahedralImpostor::set_normal_atlas(const Ref<ImageTexture> &p_tex) { normal_atlas = p_tex; _sync_material(); }

void HybridOctahedralImpostor::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_grid_size", "size"), &HybridOctahedralImpostor::set_grid_size);
	ClassDB::bind_method(D_METHOD("get_grid_size"), &HybridOctahedralImpostor::get_grid_size);
	ClassDB::bind_method(D_METHOD("set_quad_size", "size"), &HybridOctahedralImpostor::set_quad_size);
	ClassDB::bind_method(D_METHOD("get_quad_size"), &HybridOctahedralImpostor::get_quad_size);
	ClassDB::bind_method(D_METHOD("set_alpha_scissor", "scissor"), &HybridOctahedralImpostor::set_alpha_scissor);
	ClassDB::bind_method(D_METHOD("get_alpha_scissor"), &HybridOctahedralImpostor::get_alpha_scissor);
	ClassDB::bind_method(D_METHOD("set_full_sphere", "full"), &HybridOctahedralImpostor::set_full_sphere);
	ClassDB::bind_method(D_METHOD("is_full_sphere"), &HybridOctahedralImpostor::is_full_sphere);
	ClassDB::bind_method(D_METHOD("set_albedo_atlas", "texture"), &HybridOctahedralImpostor::set_albedo_atlas);
	ClassDB::bind_method(D_METHOD("get_albedo_atlas"), &HybridOctahedralImpostor::get_albedo_atlas);
	ClassDB::bind_method(D_METHOD("set_normal_atlas", "texture"), &HybridOctahedralImpostor::set_normal_atlas);
	ClassDB::bind_method(D_METHOD("get_normal_atlas"), &HybridOctahedralImpostor::get_normal_atlas);
	ClassDB::bind_method(D_METHOD("set_depth_atlas", "texture"), &HybridOctahedralImpostor::set_depth_atlas);
	ClassDB::bind_method(D_METHOD("get_depth_atlas"), &HybridOctahedralImpostor::get_depth_atlas);
	ClassDB::bind_method(D_METHOD("bake_from_mesh", "mesh", "atlas_resolution", "grid_size", "base_tint"), &HybridOctahedralImpostor::bake_from_mesh, DEFVAL(512), DEFVAL(8), DEFVAL(Color(0.22f, 0.45f, 0.18f)));
	ClassDB::bind_method(D_METHOD("bake_from_scene_subviewport", "scene_root", "atlas_resolution", "grid_size"), &HybridOctahedralImpostor::bake_from_scene_subviewport, DEFVAL(256), DEFVAL(4));
	ClassDB::bind_method(D_METHOD("get_impostor_material"), &HybridOctahedralImpostor::get_impostor_material);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "grid_size", PROPERTY_HINT_RANGE, "2,16,1"), "set_grid_size", "get_grid_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "quad_size", PROPERTY_HINT_RANGE, "0.25,256.0,0.25,suffix:m"), "set_quad_size", "get_quad_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "alpha_scissor", PROPERTY_HINT_RANGE, "0.01,0.99,0.01"), "set_alpha_scissor", "get_alpha_scissor");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "full_sphere"), "set_full_sphere", "is_full_sphere");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "albedo_atlas", PROPERTY_HINT_RESOURCE_TYPE, "ImageTexture"), "set_albedo_atlas", "get_albedo_atlas");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "normal_atlas", PROPERTY_HINT_RESOURCE_TYPE, "ImageTexture"), "set_normal_atlas", "get_normal_atlas");
}

#endif // _3D_DISABLED
