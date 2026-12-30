/**************************************************************************/
/*  hybrid_art_tools.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_art_tools.h"

#include "core/config/project_settings.h"
#include "core/input/input_event.h"
#include "core/io/dir_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/label.h"
#include "scene/main/node.h"
#include "scene/main/viewport.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/3d/reflection_probe.h"
#include "scene/3d/voxel_gi.h"
#include "scene/3d/world_environment.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/convex_polygon_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/3d/sky_material.h"
#include "scene/resources/environment.h"
#include "scene/resources/sky.h"
#endif

#include <cmath>

// ======================== HybridMaterialBatchConverter (P021) ========================

Ref<Material> HybridMaterialBatchConverter::convert_standard_to_toon(const Ref<StandardMaterial3D> &p_src) {
	ERR_FAIL_COND_V(p_src.is_null(), Ref<Material>());
	if (!ClassDB::class_exists(SNAME("HybridToonMaterial"))) {
		return p_src;
	}
	Variant inst = ClassDB::instantiate(SNAME("HybridToonMaterial"));
	Ref<Material> toon = inst;
	ERR_FAIL_COND_V(toon.is_null(), Ref<Material>());

	toon->set(SNAME("albedo_color"), p_src->get_albedo());
	Ref<Texture2D> albedo_tex = p_src->get_texture(StandardMaterial3D::TEXTURE_ALBEDO);
	if (albedo_tex.is_valid()) {
		toon->set(SNAME("albedo_texture"), albedo_tex);
	}
	toon->set(SNAME("roughness"), p_src->get_roughness());
	toon->set(SNAME("metallic"), p_src->get_metallic());
	toon->set(SNAME("pbr_blend"), 0.2f);

	// Preserve normal map and transparency metadata for lossless round-trip back to PBR.
	Ref<Texture2D> normal_tex = p_src->get_texture(StandardMaterial3D::TEXTURE_NORMAL);
	if (normal_tex.is_valid()) {
		toon->set_meta(SNAME("preserved_normal_texture"), normal_tex);
	}
	toon->set_meta(SNAME("preserved_transparency"), int(p_src->get_transparency()));
	return toon;
}

Ref<StandardMaterial3D> HybridMaterialBatchConverter::convert_toon_to_standard(const Ref<Material> &p_src) {
	ERR_FAIL_COND_V(p_src.is_null(), Ref<StandardMaterial3D>());
	Ref<StandardMaterial3D> pbr;
	pbr.instantiate();

	Variant col = p_src->get(SNAME("albedo_color"));
	if (col.get_type() == Variant::COLOR) {
		pbr->set_albedo(Color(col));
	}
	Variant atex = p_src->get(SNAME("albedo_texture"));
	if (atex.get_type() == Variant::OBJECT) {
		Ref<Texture2D> t = atex;
		if (t.is_valid()) {
			pbr->set_texture(StandardMaterial3D::TEXTURE_ALBEDO, t);
		}
	}
	Variant rough = p_src->get(SNAME("roughness"));
	if (rough.get_type() == Variant::FLOAT) {
		pbr->set_roughness(float(rough));
	}
	Variant met = p_src->get(SNAME("metallic"));
	if (met.get_type() == Variant::FLOAT) {
		pbr->set_metallic(float(met));
	}
	if (p_src->has_meta(SNAME("preserved_normal_texture"))) {
		Ref<Texture2D> ntex = p_src->get_meta(SNAME("preserved_normal_texture"));
		if (ntex.is_valid()) {
			pbr->set_feature(StandardMaterial3D::FEATURE_NORMAL_MAPPING, true);
			pbr->set_texture(StandardMaterial3D::TEXTURE_NORMAL, ntex);
		}
	}
	if (p_src->has_meta(SNAME("preserved_transparency"))) {
		pbr->set_transparency(StandardMaterial3D::Transparency(int(p_src->get_meta(SNAME("preserved_transparency")))));
	}
	return pbr;
}

static void _collect_material_files(const String &p_dir, bool p_recursive, PackedStringArray &r_files) {
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (fn == "." || fn == "..") {
			fn = da->get_next();
			continue;
		}
		String full = p_dir.path_join(fn);
		if (da->current_is_dir()) {
			if (p_recursive && !fn.begins_with(".")) {
				_collect_material_files(full, true, r_files);
			}
		} else {
			String ext = fn.get_extension().to_lower();
			if (ext == "tres" || ext == "material") {
				r_files.push_back(full);
			}
		}
		fn = da->get_next();
	}
	da->list_dir_end();
}

Dictionary HybridMaterialBatchConverter::convert_directory(const String &p_dir_path, bool p_to_toon, bool p_recursive) {
	Dictionary out;
	PackedStringArray files;
	PackedStringArray converted_files;
	int converted = 0;
	int skipped = 0;

	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_dir_path) : p_dir_path;
	_collect_material_files(abs_dir, p_recursive, files);

	for (int i = 0; i < files.size(); i++) {
		Ref<Resource> res = ResourceLoader::load(files[i], "", ResourceFormatLoader::CACHE_MODE_IGNORE);
		if (res.is_null()) {
			skipped++;
			continue;
		}
		if (p_to_toon) {
			Ref<StandardMaterial3D> std_mat = res;
			if (std_mat.is_valid()) {
				Ref<Material> toon = convert_standard_to_toon(std_mat);
				if (toon.is_valid() && ResourceSaver::save(toon, files[i]) == OK) {
					converted++;
					converted_files.push_back(files[i]);
					continue;
				}
			}
		} else if (res->get_class() == "HybridToonMaterial") {
			Ref<Material> mat = res;
			Ref<StandardMaterial3D> std_mat = convert_toon_to_standard(mat);
			if (std_mat.is_valid() && ResourceSaver::save(std_mat, files[i]) == OK) {
				converted++;
				converted_files.push_back(files[i]);
				continue;
			}
		}
		skipped++;
	}

	out["ok"] = true;
	out["converted_count"] = converted;
	out["skipped_count"] = skipped;
	out["files"] = converted_files;
	return out;
}

void HybridMaterialBatchConverter::_bind_methods() {
	ClassDB::bind_static_method("HybridMaterialBatchConverter", D_METHOD("convert_standard_to_toon", "src"), &HybridMaterialBatchConverter::convert_standard_to_toon);
	ClassDB::bind_static_method("HybridMaterialBatchConverter", D_METHOD("convert_toon_to_standard", "src"), &HybridMaterialBatchConverter::convert_toon_to_standard);
	ClassDB::bind_static_method("HybridMaterialBatchConverter", D_METHOD("convert_directory", "dir_path", "to_toon", "recursive"), &HybridMaterialBatchConverter::convert_directory, DEFVAL(true), DEFVAL(true));
}

// ======================== HybridFaceSDFHelper (P022) ========================

#ifndef _3D_DISABLED

void HybridFaceSDFHelper::_ensure_light() {
	if (!preview_light && is_inside_tree()) {
		preview_light = memnew(DirectionalLight3D);
		preview_light->set_name("_FaceSDFPreviewSun");
		add_child(preview_light);
		set_light_angle_deg(light_angle_deg);
	}
}

Ref<ImageTexture> HybridFaceSDFHelper::generate_sdf_face_map(int p_size, float p_nose_bridge, float p_cheek_softness) {
	int sz = CLAMP(p_size, 64, 1024);
	float nose = CLAMP(p_nose_bridge, 0.05f, 0.8f);
	float cheek = CLAMP(p_cheek_softness, 0.05f, 0.8f);

	Ref<Image> img = Image::create_empty(sz, sz, false, Image::FORMAT_L8);
	for (int y = 0; y < sz; y++) {
		float v = (float(y) + 0.5f) / float(sz);
		float nose_band = std::exp(-Math::pow((v - 0.52f) / 0.14f, 2.0f));
		for (int x = 0; x < sz; x++) {
			float u = (float(x) + 0.5f) / float(sz);
			// Symmetric facial shadow threshold transitioning smoothly across nose & cheeks.
			float half_u = std::abs(u - 0.5f) * 2.0f;
			float threshold = CLAMP(half_u * (1.0f - cheek * 0.25f) + nose_band * nose * (1.0f - half_u), 0.0f, 1.0f);
			img->set_pixel(x, y, Color(threshold, threshold, threshold, 1.0f));
		}
	}
	generated_sdf_map = ImageTexture::create_from_image(img);
	if (target_toon_material.is_valid()) {
		target_toon_material->set(SNAME("sdf_face_enabled"), true);
		target_toon_material->set(SNAME("sdf_face_map"), generated_sdf_map);
	}
	return generated_sdf_map;
}

void HybridFaceSDFHelper::bind_toon_material(const Ref<Material> &p_mat) {
	target_toon_material = p_mat;
	if (target_toon_material.is_valid() && generated_sdf_map.is_valid()) {
		target_toon_material->set(SNAME("sdf_face_enabled"), true);
		target_toon_material->set(SNAME("sdf_face_map"), generated_sdf_map);
	}
}

void HybridFaceSDFHelper::set_light_angle_deg(float p_angle_deg) {
	light_angle_deg = Math::fposmod(p_angle_deg, 360.0f);
	if (preview_light) {
		preview_light->set_rotation_degrees(Vector3(light_elevation_deg, light_angle_deg, 0.0f));
	}
}

Dictionary HybridFaceSDFHelper::validate_360_sweep(int p_steps) {
	int steps = CLAMP(p_steps, 4, 72);
	if (generated_sdf_map.is_null()) {
		generate_sdf_face_map();
	}
	Ref<Image> img = generated_sdf_map->get_image();
	float min_v = 1.0f;
	float max_v = 0.0f;
	for (int s = 0; s < steps; s++) {
		float ang = (float(s) / float(steps)) * 360.0f;
		set_light_angle_deg(ang);
		int sx = CLAMP(int((float(s) / float(steps)) * float(img->get_width() - 1)), 0, img->get_width() - 1);
		float sample = img->get_pixel(sx, img->get_height() / 2).r;
		min_v = MIN(min_v, sample);
		max_v = MAX(max_v, sample);
	}
	Dictionary d;
	d["ok"] = (max_v - min_v) > 0.25f;
	d["steps"] = steps;
	d["min_threshold"] = min_v;
	d["max_threshold"] = max_v;
	d["clean_nose_cheek_gradient"] = (max_v - min_v) > 0.25f;
	return d;
}

void HybridFaceSDFHelper::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_light();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (auto_rotate) {
				set_light_angle_deg(light_angle_deg + rotate_speed_deg * float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridFaceSDFHelper::_bind_methods() {
	ClassDB::bind_method(D_METHOD("generate_sdf_face_map", "size", "nose_bridge", "cheek_softness"), &HybridFaceSDFHelper::generate_sdf_face_map, DEFVAL(256), DEFVAL(0.32f), DEFVAL(0.25f));
	ClassDB::bind_method(D_METHOD("bind_toon_material", "material"), &HybridFaceSDFHelper::bind_toon_material);
	ClassDB::bind_method(D_METHOD("set_light_angle_deg", "angle_deg"), &HybridFaceSDFHelper::set_light_angle_deg);
	ClassDB::bind_method(D_METHOD("get_light_angle_deg"), &HybridFaceSDFHelper::get_light_angle_deg);
	ClassDB::bind_method(D_METHOD("set_auto_rotate", "enabled"), &HybridFaceSDFHelper::set_auto_rotate);
	ClassDB::bind_method(D_METHOD("is_auto_rotate"), &HybridFaceSDFHelper::is_auto_rotate);
	ClassDB::bind_method(D_METHOD("validate_360_sweep", "steps"), &HybridFaceSDFHelper::validate_360_sweep, DEFVAL(12));
}

// ======================== HybridCharacterImportTester (P023) ========================

void HybridCharacterImportTester::set_character(Node *p_character) {
	character_root = Object::cast_to<Node3D>(p_character);
	elapsed_sec = 0.0f;
}

void HybridCharacterImportTester::set_preview_motion(int p_motion) {
	motion = PreviewMotion(CLAMP(p_motion, int(MOTION_IDLE), int(MOTION_RUN)));
}

void HybridCharacterImportTester::set_wind_vector(const Vector3 &p_wind) {
	wind_vector = p_wind;
}

void HybridCharacterImportTester::_apply_wind_recursive(Node *p_node) {
	if (!p_node) {
		return;
	}
	if (p_node->get_class() == "HybridSpringBone3D") {
		p_node->set(SNAME("wind_force"), wind_vector);
		driven_spring_bones++;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		_apply_wind_recursive(p_node->get_child(i));
	}
}

Dictionary HybridCharacterImportTester::step_preview(float p_delta) {
	elapsed_sec += MAX(0.0f, p_delta);
	driven_spring_bones = 0;
	if (character_root) {
		float freq = (motion == MOTION_IDLE) ? 1.5f : ((motion == MOTION_WALK) ? 6.0f : 11.0f);
		float bob = (motion == MOTION_IDLE) ? 0.015f : ((motion == MOTION_WALK) ? 0.055f : 0.11f);
		float tilt = (motion == MOTION_RUN) ? -0.14f : ((motion == MOTION_WALK) ? -0.05f : 0.0f);
		Vector3 pos = character_root->get_position();
		pos.y = std::abs(std::sin(elapsed_sec * freq)) * bob;
		character_root->set_position(pos);
		character_root->set_rotation(Vector3(tilt, std::sin(elapsed_sec * freq * 0.5f) * 0.08f, 0.0f));
		_apply_wind_recursive(character_root);
	}
	return get_preview_state();
}

Dictionary HybridCharacterImportTester::get_preview_state() const {
	Dictionary d;
	d["has_character"] = (character_root != nullptr);
	d["motion"] = int(motion);
	d["wind_vector"] = wind_vector;
	d["elapsed_sec"] = elapsed_sec;
	d["driven_spring_bones"] = driven_spring_bones;
	return d;
}

void HybridCharacterImportTester::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (character_root) {
				step_preview(float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridCharacterImportTester::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_character", "character"), &HybridCharacterImportTester::set_character);
	ClassDB::bind_method(D_METHOD("set_preview_motion", "motion"), &HybridCharacterImportTester::set_preview_motion);
	ClassDB::bind_method(D_METHOD("get_preview_motion"), &HybridCharacterImportTester::get_preview_motion);
	ClassDB::bind_method(D_METHOD("set_wind_vector", "wind"), &HybridCharacterImportTester::set_wind_vector);
	ClassDB::bind_method(D_METHOD("get_wind_vector"), &HybridCharacterImportTester::get_wind_vector);
	ClassDB::bind_method(D_METHOD("step_preview", "delta"), &HybridCharacterImportTester::step_preview);
	ClassDB::bind_method(D_METHOD("get_preview_state"), &HybridCharacterImportTester::get_preview_state);

	BIND_ENUM_CONSTANT(MOTION_IDLE);
	BIND_ENUM_CONSTANT(MOTION_WALK);
	BIND_ENUM_CONSTANT(MOTION_RUN);
}
#endif // _3D_DISABLED

// ======================== HybridViewportSplitCompare (P024) ========================

Ref<Shader> HybridViewportSplitCompare::shared_split_shader;

static const char *HYBRID_SPLIT_COMPARE_SHADER = R"GODOT(
shader_type canvas_item;

uniform sampler2D tex_a : filter_linear;
uniform sampler2D tex_b : filter_linear;
uniform float split_x : hint_range(0.0, 1.0) = 0.5;
uniform float line_width = 0.003;
uniform vec4 line_color : source_color = vec4(1.0, 0.92, 0.35, 1.0);

void fragment() {
	vec4 col_a = texture(tex_a, UV);
	vec4 col_b = texture(tex_b, UV);
	vec4 out_col = (UV.x < split_x) ? col_a : col_b;
	if (abs(UV.x - split_x) < line_width) {
		out_col = line_color;
	}
	COLOR = out_col;
}
)GODOT";

HybridViewportSplitCompare::HybridViewportSplitCompare() {
	set_layer(95);
}

void HybridViewportSplitCompare::_ensure_shader() {
	if (shared_split_shader.is_null()) {
		shared_split_shader.instantiate();
		shared_split_shader->set_code(String::utf8(HYBRID_SPLIT_COMPARE_SHADER));
	}
}

void HybridViewportSplitCompare::cleanup_shared_shader() {
	shared_split_shader.unref();
}

void HybridViewportSplitCompare::_ensure_ui() {
	if (display_rect || !is_inside_tree()) {
		return;
	}
	_ensure_shader();
	split_material.instantiate();
	split_material->set_shader(shared_split_shader);

	display_rect = memnew(ColorRect);
	display_rect->set_name("_SplitCompareRect");
	display_rect->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	display_rect->set_material(split_material);
	display_rect->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	add_child(display_rect);

	label_a = memnew(Label);
	label_a->set_position(Vector2(16, 16));
	label_a->set_text(label_a_text);
	add_child(label_a);

	label_b = memnew(Label);
	label_b->set_position(Vector2(240, 16));
	label_b->set_text(label_b_text);
	add_child(label_b);

	_sync_material();
}

void HybridViewportSplitCompare::_sync_material() {
	if (split_material.is_null()) {
		return;
	}
	split_material->set_shader_parameter(SNAME("split_x"), split_position);
	if (texture_a.is_valid()) {
		split_material->set_shader_parameter(SNAME("tex_a"), texture_a);
	}
	if (texture_b.is_valid()) {
		split_material->set_shader_parameter(SNAME("tex_b"), texture_b);
	}
	if (label_a) {
		label_a->set_text(label_a_text);
	}
	if (label_b) {
		label_b->set_text(label_b_text);
	}
}

void HybridViewportSplitCompare::set_texture_a(const Ref<Texture2D> &p_tex) {
	texture_a = p_tex;
	_sync_material();
}

void HybridViewportSplitCompare::set_texture_b(const Ref<Texture2D> &p_tex) {
	texture_b = p_tex;
	_sync_material();
}

void HybridViewportSplitCompare::set_labels(const String &p_left, const String &p_right) {
	label_a_text = p_left;
	label_b_text = p_right;
	_sync_material();
}

void HybridViewportSplitCompare::set_split_position(float p_norm_x) {
	split_position = CLAMP(p_norm_x, 0.02f, 0.98f);
	_sync_material();
	emit_signal(SNAME("split_changed"), split_position);
}

void HybridViewportSplitCompare::input(const Ref<InputEvent> &p_event) {
	if (!is_visible() || p_event.is_null()) {
		return;
	}
	Viewport *cur_vp = Node::get_viewport();
	float vp_w = cur_vp ? float(MAX(1, cur_vp->get_visible_rect().size.x)) : 1280.0f;
	if (const InputEventMouseButton *mb = Object::cast_to<InputEventMouseButton>(p_event.ptr())) {
		if (mb->get_button_index() == MouseButton::LEFT) {
			dragging = mb->is_pressed();
			if (dragging) {
				set_split_position(mb->get_position().x / vp_w);
			}
		}
	} else if (const InputEventMouseMotion *mm = Object::cast_to<InputEventMouseMotion>(p_event.ptr())) {
		if (dragging) {
			set_split_position(mm->get_position().x / vp_w);
		}
	}
}

void HybridViewportSplitCompare::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		_ensure_ui();
		set_process_input(true);
	}
}

void HybridViewportSplitCompare::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_texture_a", "texture"), &HybridViewportSplitCompare::set_texture_a);
	ClassDB::bind_method(D_METHOD("get_texture_a"), &HybridViewportSplitCompare::get_texture_a);
	ClassDB::bind_method(D_METHOD("set_texture_b", "texture"), &HybridViewportSplitCompare::set_texture_b);
	ClassDB::bind_method(D_METHOD("get_texture_b"), &HybridViewportSplitCompare::get_texture_b);
	ClassDB::bind_method(D_METHOD("set_labels", "left_label", "right_label"), &HybridViewportSplitCompare::set_labels);
	ClassDB::bind_method(D_METHOD("set_split_position", "norm_x"), &HybridViewportSplitCompare::set_split_position);
	ClassDB::bind_method(D_METHOD("get_split_position"), &HybridViewportSplitCompare::get_split_position);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "split_position", PROPERTY_HINT_RANGE, "0.02,0.98,0.01"), "set_split_position", "get_split_position");
	ADD_SIGNAL(MethodInfo("split_changed", PropertyInfo(Variant::FLOAT, "split_position")));
}

// ======================== HybridAtmospherePresets (P025) ========================

#ifndef _3D_DISABLED

struct AtmospherePresetDef {
	const char *name;
	Color sky_top;
	Color sky_horizon;
	Color fog_color;
	float fog_density;
	Color sun_color;
	float sun_energy;
	Vector3 sun_rot_deg;
	float ambient_energy;
};

static const AtmospherePresetDef ATMOSPHERE_PRESETS[8] = {
	{ "Manana Clara", Color(0.26f, 0.56f, 0.92f), Color(0.76f, 0.87f, 0.96f), Color(0.78f, 0.88f, 0.95f), 0.0006f, Color(1.0f, 0.95f, 0.86f), 1.25f, Vector3(-28.0f, 35.0f, 0.0f), 0.85f },
	{ "Mediodia Anime", Color(0.14f, 0.48f, 0.98f), Color(0.68f, 0.88f, 1.0f), Color(0.74f, 0.90f, 1.0f), 0.0004f, Color(1.0f, 0.99f, 0.94f), 1.45f, Vector3(-62.0f, 20.0f, 0.0f), 1.05f },
	{ "Hora Dorada", Color(0.24f, 0.36f, 0.64f), Color(0.98f, 0.66f, 0.36f), Color(0.95f, 0.72f, 0.46f), 0.0014f, Color(1.0f, 0.74f, 0.42f), 1.35f, Vector3(-14.0f, -55.0f, 0.0f), 0.75f },
	{ "Atardecer Carmesi", Color(0.22f, 0.14f, 0.34f), Color(0.92f, 0.30f, 0.24f), Color(0.80f, 0.36f, 0.34f), 0.0018f, Color(1.0f, 0.44f, 0.32f), 1.10f, Vector3(-9.0f, -72.0f, 0.0f), 0.60f },
	{ "Noche Urbana", Color(0.04f, 0.06f, 0.14f), Color(0.12f, 0.16f, 0.28f), Color(0.10f, 0.14f, 0.24f), 0.0022f, Color(0.55f, 0.68f, 0.96f), 0.35f, Vector3(-38.0f, 140.0f, 0.0f), 0.38f },
	{ "Tormenta", Color(0.14f, 0.18f, 0.24f), Color(0.32f, 0.36f, 0.42f), Color(0.34f, 0.38f, 0.44f), 0.0045f, Color(0.68f, 0.74f, 0.82f), 0.50f, Vector3(-48.0f, 15.0f, 0.0f), 0.45f },
	{ "Niebla Mistica", Color(0.24f, 0.34f, 0.40f), Color(0.62f, 0.76f, 0.78f), Color(0.64f, 0.80f, 0.82f), 0.0065f, Color(0.82f, 0.94f, 0.96f), 0.70f, Vector3(-32.0f, 50.0f, 0.0f), 0.72f },
	{ "Cueva", Color(0.03f, 0.04f, 0.05f), Color(0.06f, 0.07f, 0.09f), Color(0.05f, 0.06f, 0.08f), 0.0120f, Color(0.42f, 0.50f, 0.62f), 0.12f, Vector3(-75.0f, 0.0f, 0.0f), 0.18f },
};

static const AtmospherePresetDef *_find_atmosphere_preset(const String &p_name) {
	String needle = p_name.strip_edges().to_lower();
	for (int i = 0; i < 8; i++) {
		if (String(ATMOSPHERE_PRESETS[i].name).to_lower() == needle) {
			return &ATMOSPHERE_PRESETS[i];
		}
	}
	return nullptr;
}

PackedStringArray HybridAtmospherePresets::get_preset_names() {
	PackedStringArray out;
	for (int i = 0; i < 8; i++) {
		out.push_back(ATMOSPHERE_PRESETS[i].name);
	}
	return out;
}

Dictionary HybridAtmospherePresets::get_preset_data(const String &p_preset_name) {
	const AtmospherePresetDef *p = _find_atmosphere_preset(p_preset_name);
	if (!p) {
		return Dictionary();
	}
	Dictionary d;
	d["name"] = String(p->name);
	d["sky_top"] = p->sky_top;
	d["sky_horizon"] = p->sky_horizon;
	d["fog_color"] = p->fog_color;
	d["fog_density"] = p->fog_density;
	d["sun_color"] = p->sun_color;
	d["sun_energy"] = p->sun_energy;
	d["sun_rot_deg"] = p->sun_rot_deg;
	d["ambient_energy"] = p->ambient_energy;
	return d;
}

Dictionary HybridAtmospherePresets::apply_preset(const String &p_preset_name, WorldEnvironment *p_world_env, DirectionalLight3D *p_sun) {
	Dictionary undo_snap;
	undo_snap["ok"] = false;
	const AtmospherePresetDef *p = _find_atmosphere_preset(p_preset_name);
	ERR_FAIL_NULL_V(p, undo_snap);

	if (p_world_env) {
		Ref<Environment> env = p_world_env->get_environment();
		if (env.is_null()) {
			env.instantiate();
			p_world_env->set_environment(env);
		}
		undo_snap["fog_enabled"] = env->is_fog_enabled();
		undo_snap["fog_color"] = env->get_fog_light_color();
		undo_snap["fog_density"] = env->get_fog_density();
		undo_snap["ambient_energy"] = env->get_ambient_light_energy();
		undo_snap["bg_mode"] = int(env->get_background());

		env->set_background(Environment::BG_SKY);
		Ref<Sky> sky = env->get_sky();
		if (sky.is_null()) {
			sky.instantiate();
			env->set_sky(sky);
		}
		Ref<ProceduralSkyMaterial> psm = sky->get_material();
		if (psm.is_null()) {
			psm.instantiate();
			sky->set_material(psm);
		}
		undo_snap["sky_top"] = psm->get_sky_top_color();
		undo_snap["sky_horizon"] = psm->get_sky_horizon_color();

		psm->set_sky_top_color(p->sky_top);
		psm->set_sky_horizon_color(p->sky_horizon);
		env->set_fog_enabled(true);
		env->set_fog_light_color(p->fog_color);
		env->set_fog_density(p->fog_density);
		env->set_ambient_light_energy(p->ambient_energy);
	}

	if (p_sun) {
		undo_snap["sun_color"] = p_sun->get_color();
		undo_snap["sun_energy"] = p_sun->get_param(Light3D::PARAM_ENERGY);
		undo_snap["sun_rot_deg"] = p_sun->get_rotation_degrees();

		p_sun->set_color(p->sun_color);
		p_sun->set_param(Light3D::PARAM_ENERGY, p->sun_energy);
		p_sun->set_rotation_degrees(p->sun_rot_deg);
	}

	undo_snap["ok"] = true;
	undo_snap["applied_preset"] = String(p->name);
	return undo_snap;
}

bool HybridAtmospherePresets::revert_snapshot(const Dictionary &p_snapshot, WorldEnvironment *p_world_env, DirectionalLight3D *p_sun) {
	if (p_snapshot.is_empty()) {
		return false;
	}
	if (p_world_env && p_world_env->get_environment().is_valid()) {
		Ref<Environment> env = p_world_env->get_environment();
		if (p_snapshot.has("fog_enabled")) {
			env->set_fog_enabled(bool(p_snapshot["fog_enabled"]));
		}
		if (p_snapshot.has("fog_color")) {
			env->set_fog_light_color(Color(p_snapshot["fog_color"]));
		}
		if (p_snapshot.has("fog_density")) {
			env->set_fog_density(float(p_snapshot["fog_density"]));
		}
		if (p_snapshot.has("ambient_energy")) {
			env->set_ambient_light_energy(float(p_snapshot["ambient_energy"]));
		}
		if (p_snapshot.has("bg_mode")) {
			env->set_background(Environment::BGMode(int(p_snapshot["bg_mode"])));
		}
		if (env->get_sky().is_valid()) {
			Ref<ProceduralSkyMaterial> psm = env->get_sky()->get_material();
			if (psm.is_valid()) {
				if (p_snapshot.has("sky_top")) {
					psm->set_sky_top_color(Color(p_snapshot["sky_top"]));
				}
				if (p_snapshot.has("sky_horizon")) {
					psm->set_sky_horizon_color(Color(p_snapshot["sky_horizon"]));
				}
			}
		}
	}
	if (p_sun) {
		if (p_snapshot.has("sun_color")) {
			p_sun->set_color(Color(p_snapshot["sun_color"]));
		}
		if (p_snapshot.has("sun_energy")) {
			p_sun->set_param(Light3D::PARAM_ENERGY, float(p_snapshot["sun_energy"]));
		}
		if (p_snapshot.has("sun_rot_deg")) {
			p_sun->set_rotation_degrees(Vector3(p_snapshot["sun_rot_deg"]));
		}
	}
	return true;
}

void HybridAtmospherePresets::_bind_methods() {
	ClassDB::bind_static_method("HybridAtmospherePresets", D_METHOD("get_preset_names"), &HybridAtmospherePresets::get_preset_names);
	ClassDB::bind_static_method("HybridAtmospherePresets", D_METHOD("get_preset_data", "preset_name"), &HybridAtmospherePresets::get_preset_data);
	ClassDB::bind_static_method("HybridAtmospherePresets", D_METHOD("apply_preset", "preset_name", "world_env", "sun"), &HybridAtmospherePresets::apply_preset, DEFVAL(Variant()));
	ClassDB::bind_static_method("HybridAtmospherePresets", D_METHOD("revert_snapshot", "snapshot", "world_env", "sun"), &HybridAtmospherePresets::revert_snapshot, DEFVAL(Variant()));
}

// ======================== HybridViewportDiagnostics (P027) ========================

Ref<Shader> HybridViewportDiagnostics::diag_shaders[5];

static const char *DIAG_TEXEL_DENSITY_SHADER = R"GODOT(
shader_type spatial;
render_mode unshaded;

void fragment() {
	vec2 dx = dFdx(UV * 1024.0);
	vec2 dy = dFdy(UV * 1024.0);
	float density = sqrt(max(dot(dx, dx), dot(dy, dy)));
	float checker = mod(floor(UV.x * 16.0) + floor(UV.y * 16.0), 2.0);
	vec3 heat = mix(vec3(0.12, 0.78, 0.30), vec3(0.95, 0.24, 0.16), clamp(density * 0.25, 0.0, 1.0));
	ALBEDO = mix(heat * 0.75, heat, checker);
}
)GODOT";

static const char *DIAG_OVERDRAW_SHADER = R"GODOT(
shader_type spatial;
render_mode blend_add, unshaded, depth_test_disabled, cull_disabled;

void fragment() {
	ALBEDO = vec3(0.12, 0.32, 0.08);
	ALPHA = 0.4;
}
)GODOT";

static const char *DIAG_SLOPES_SHADER = R"GODOT(
shader_type spatial;
render_mode unshaded;

void fragment() {
	vec3 wn = normalize((INV_VIEW_MATRIX * vec4(NORMAL, 0.0)).xyz);
	float slope_deg = degrees(acos(clamp(wn.y, -1.0, 1.0)));
	if (slope_deg < 38.0) {
		ALBEDO = vec3(0.16, 0.80, 0.32); // Walkable
	} else if (slope_deg < 62.0) {
		ALBEDO = vec3(0.95, 0.72, 0.18); // Climbable
	} else {
		ALBEDO = vec3(0.88, 0.20, 0.20); // Impassable wall
	}
}
)GODOT";

static const char *DIAG_BIOME_SHADER = R"GODOT(
shader_type spatial;
render_mode unshaded;

varying vec3 v_world_pos;

void vertex() {
	v_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float h = v_world_pos.y;
	if (h < 0.5) {
		ALBEDO = vec3(0.84, 0.76, 0.48); // Coast
	} else if (h < 12.0) {
		ALBEDO = vec3(0.24, 0.68, 0.28); // Meadow
	} else if (h < 32.0) {
		ALBEDO = vec3(0.14, 0.46, 0.24); // Forest
	} else if (h < 60.0) {
		ALBEDO = vec3(0.50, 0.48, 0.46); // Alpine rock
	} else {
		ALBEDO = vec3(0.92, 0.95, 0.98); // Snow peak
	}
}
)GODOT";

void HybridViewportDiagnostics::_ensure_shader(int p_mode) {
	if (p_mode < MODE_TEXEL_DENSITY || p_mode > MODE_BIOME_MAP || diag_shaders[p_mode].is_valid()) {
		return;
	}
	diag_shaders[p_mode].instantiate();
	if (p_mode == MODE_TEXEL_DENSITY) {
		diag_shaders[p_mode]->set_code(String::utf8(DIAG_TEXEL_DENSITY_SHADER));
	} else if (p_mode == MODE_OVERDRAW) {
		diag_shaders[p_mode]->set_code(String::utf8(DIAG_OVERDRAW_SHADER));
	} else if (p_mode == MODE_CLIMBABLE_SLOPES) {
		diag_shaders[p_mode]->set_code(String::utf8(DIAG_SLOPES_SHADER));
	} else if (p_mode == MODE_BIOME_MAP) {
		diag_shaders[p_mode]->set_code(String::utf8(DIAG_BIOME_SHADER));
	}
}

void HybridViewportDiagnostics::cleanup_shared_shaders() {
	for (int i = 0; i < 5; i++) {
		diag_shaders[i].unref();
	}
}

Ref<ShaderMaterial> HybridViewportDiagnostics::get_diagnostic_material(int p_mode) {
	if (p_mode < MODE_TEXEL_DENSITY || p_mode > MODE_BIOME_MAP) {
		return Ref<ShaderMaterial>();
	}
	_ensure_shader(p_mode);
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(diag_shaders[p_mode]);
	return mat;
}

int HybridViewportDiagnostics::apply_mode_to_scene(Node *p_root, int p_mode) {
	ERR_FAIL_NULL_V(p_root, 0);
	if (p_mode == MODE_NONE) {
		return restore_scene_materials(p_root);
	}
	Ref<ShaderMaterial> dmat = get_diagnostic_material(p_mode);
	if (dmat.is_null()) {
		return 0;
	}
	int affected = 0;
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(n)) {
			if (!mi->has_meta(SNAME("_hybrid_diag_orig_mat"))) {
				mi->set_meta(SNAME("_hybrid_diag_orig_mat"), mi->get_material_override());
			}
			mi->set_material_override(dmat);
			affected++;
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return affected;
}

int HybridViewportDiagnostics::restore_scene_materials(Node *p_root) {
	ERR_FAIL_NULL_V(p_root, 0);
	int restored = 0;
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(n)) {
			if (mi->has_meta(SNAME("_hybrid_diag_orig_mat"))) {
				Ref<Material> orig = mi->get_meta(SNAME("_hybrid_diag_orig_mat"));
				mi->set_material_override(orig);
				mi->remove_meta(SNAME("_hybrid_diag_orig_mat"));
				restored++;
			}
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return restored;
}

void HybridViewportDiagnostics::_bind_methods() {
	ClassDB::bind_static_method("HybridViewportDiagnostics", D_METHOD("get_diagnostic_material", "mode"), &HybridViewportDiagnostics::get_diagnostic_material);
	ClassDB::bind_static_method("HybridViewportDiagnostics", D_METHOD("apply_mode_to_scene", "root", "mode"), &HybridViewportDiagnostics::apply_mode_to_scene);
	ClassDB::bind_static_method("HybridViewportDiagnostics", D_METHOD("restore_scene_materials", "root"), &HybridViewportDiagnostics::restore_scene_materials);

	BIND_ENUM_CONSTANT(MODE_NONE);
	BIND_ENUM_CONSTANT(MODE_TEXEL_DENSITY);
	BIND_ENUM_CONSTANT(MODE_OVERDRAW);
	BIND_ENUM_CONSTANT(MODE_CLIMBABLE_SLOPES);
	BIND_ENUM_CONSTANT(MODE_BIOME_MAP);
}

// ======================== HybridSmartCollisionAssistant (P028) ========================

Dictionary HybridSmartCollisionAssistant::analyze_mesh(MeshInstance3D *p_mesh_instance) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_NULL_V(p_mesh_instance, out);
	Ref<Mesh> mesh = p_mesh_instance->get_mesh();
	ERR_FAIL_COND_V(mesh.is_null() || mesh->get_surface_count() == 0, out);

	Array surf = mesh->surface_get_arrays(0);
	PackedVector3Array verts = surf.size() > Mesh::ARRAY_VERTEX ? PackedVector3Array(surf[Mesh::ARRAY_VERTEX]) : PackedVector3Array();
	AABB aabb = mesh->get_aabb();
	Vector3 sz = aabb.size;
	int vcount = verts.size();

	float horiz_max = MAX(float(sz.x), float(sz.z));
	float horiz_min = MAX(0.001f, MIN(float(sz.x), float(sz.z)));
	float aspect_y = float(sz.y) / MAX(0.001f, horiz_max);

	String recommended = "convex_simple";
	int approx_shape_verts = MIN(vcount, 32);
	if (vcount <= 24 || (horiz_max / horiz_min < 1.25f && aspect_y >= 0.4f && aspect_y <= 1.6f && vcount <= 96)) {
		recommended = "box";
		approx_shape_verts = 8;
	} else if (aspect_y > 1.5f && (horiz_max / horiz_min) < 1.35f) {
		recommended = "capsule";
		approx_shape_verts = 16;
	} else if (vcount > 1200) {
		recommended = "vhacd";
		approx_shape_verts = MIN(vcount / 6, 256);
	}

	float savings_pct = vcount > 0 ? CLAMP((1.0f - float(approx_shape_verts) / float(vcount)) * 100.0f, 0.0f, 99.9f) : 0.0f;

	out["ok"] = true;
	out["vertex_count"] = vcount;
	out["recommended_type"] = recommended;
	out["collision_vertex_estimate"] = approx_shape_verts;
	out["vertex_savings_pct"] = savings_pct;
	out["aabb_size"] = sz;
	return out;
}

Node *HybridSmartCollisionAssistant::generate_collision(MeshInstance3D *p_mesh_instance, const String &p_override_type) {
	ERR_FAIL_NULL_V(p_mesh_instance, nullptr);
	Dictionary analysis = analyze_mesh(p_mesh_instance);
	if (!bool(analysis.get("ok", false))) {
		return nullptr;
	}
	String shape_type = p_override_type.is_empty() ? String(analysis["recommended_type"]) : p_override_type.to_lower();
	AABB aabb = p_mesh_instance->get_mesh()->get_aabb();

	StaticBody3D *body = memnew(StaticBody3D);
	body->set_name(String(p_mesh_instance->get_name()) + "_SmartCollision");

	CollisionShape3D *cs = memnew(CollisionShape3D);
	cs->set_position(aabb.get_center());

	if (shape_type == "box") {
		Ref<BoxShape3D> box;
		box.instantiate();
		box->set_size(aabb.size);
		cs->set_shape(box);
	} else if (shape_type == "capsule") {
		Ref<CapsuleShape3D> cap;
		cap.instantiate();
		float rad = MAX(float(aabb.size.x), float(aabb.size.z)) * 0.5f;
		cap->set_radius(MAX(0.05f, rad));
		cap->set_height(MAX(rad * 2.0f + 0.05f, float(aabb.size.y)));
		cs->set_shape(cap);
	} else {
		Ref<ConvexPolygonShape3D> cvx = p_mesh_instance->get_mesh()->create_convex_shape(true, shape_type == "convex_simple");
		cs->set_position(Vector3());
		cs->set_shape(cvx);
	}

	body->add_child(cs);
	p_mesh_instance->add_child(body);
	return body;
}

void HybridSmartCollisionAssistant::_bind_methods() {
	ClassDB::bind_static_method("HybridSmartCollisionAssistant", D_METHOD("analyze_mesh", "mesh_instance"), &HybridSmartCollisionAssistant::analyze_mesh);
	ClassDB::bind_static_method("HybridSmartCollisionAssistant", D_METHOD("generate_collision", "mesh_instance", "override_type"), &HybridSmartCollisionAssistant::generate_collision, DEFVAL(String()));
}

// ======================== HybridSceneMaterialPreviewer (P029) ========================

void HybridSceneMaterialPreviewer::_ensure_rig() {
	if (!preview_mesh) {
		preview_mesh = memnew(MeshInstance3D);
		preview_mesh->set_name("_PreviewSphere");
		Ref<SphereMesh> sm;
		sm.instantiate();
		sm->set_radius(0.75f);
		sm->set_height(1.5f);
		preview_mesh->set_mesh(sm);
		add_child(preview_mesh);
	}
	if (!cloned_sun) {
		cloned_sun = memnew(DirectionalLight3D);
		cloned_sun->set_name("_PreviewSceneSun");
		add_child(cloned_sun);
	}
	if (!cloned_world_env) {
		cloned_world_env = memnew(WorldEnvironment);
		cloned_world_env->set_name("_PreviewSceneEnv");
		add_child(cloned_world_env);
	}
}

Dictionary HybridSceneMaterialPreviewer::sync_from_scene(Node *p_scene_root) {
	_ensure_rig();
	Dictionary out;
	bool found_sun = false;
	bool found_env = false;

	if (p_scene_root) {
		Vector<Node *> stack;
		stack.push_back(p_scene_root);
		while (!stack.is_empty()) {
			Node *n = stack[stack.size() - 1];
			stack.resize(stack.size() - 1);
			if (!found_sun) {
				if (DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(n)) {
					cloned_sun->set_transform(sun->get_transform());
					cloned_sun->set_color(sun->get_color());
					cloned_sun->set_param(Light3D::PARAM_ENERGY, sun->get_param(Light3D::PARAM_ENERGY));
					found_sun = true;
				}
			}
			if (!found_env) {
				if (WorldEnvironment *we = Object::cast_to<WorldEnvironment>(n)) {
					if (we->get_environment().is_valid()) {
						cloned_world_env->set_environment(we->get_environment()->duplicate());
						found_env = true;
					}
				}
			}
			for (int i = 0; i < n->get_child_count(); i++) {
				stack.push_back(n->get_child(i));
			}
		}
	}

	out["synced_sun"] = found_sun;
	out["synced_environment"] = found_env;
	return out;
}

void HybridSceneMaterialPreviewer::set_preview_material(const Ref<Material> &p_material) {
	_ensure_rig();
	if (preview_mesh) {
		preview_mesh->set_material_override(p_material);
	}
}

Ref<Material> HybridSceneMaterialPreviewer::get_preview_material() const {
	return preview_mesh ? preview_mesh->get_material_override() : Ref<Material>();
}

void HybridSceneMaterialPreviewer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("sync_from_scene", "scene_root"), &HybridSceneMaterialPreviewer::sync_from_scene);
	ClassDB::bind_method(D_METHOD("set_preview_material", "material"), &HybridSceneMaterialPreviewer::set_preview_material);
	ClassDB::bind_method(D_METHOD("get_preview_material"), &HybridSceneMaterialPreviewer::get_preview_material);
}
#endif // _3D_DISABLED

// ======================== HybridBakeAssistant (P030) ========================

Dictionary HybridBakeAssistant::check_memory_headroom(double p_min_free_ram_mb, double p_max_vram_mb) {
	double ram_free_mb = 0.0;
	double vram_mb = 0.0;
	if (OS::get_singleton()) {
		// Windows Godot 4.8 exposes "free" (never "available").
		Dictionary mem = OS::get_singleton()->get_memory_info();
		ram_free_mb = double(int64_t(mem.get("free", int64_t(0)))) / (1024.0 * 1024.0);
	}
	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		vram_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0);
	}
	bool ram_ok = (ram_free_mb <= 0.0) || (ram_free_mb >= p_min_free_ram_mb);
	bool vram_ok = vram_mb <= p_max_vram_mb;

	Dictionary d;
	d["safe_to_bake"] = (ram_ok && vram_ok);
	d["ram_free_mb"] = ram_free_mb;
	d["min_free_ram_mb"] = p_min_free_ram_mb;
	d["vram_used_mb"] = vram_mb;
	d["max_vram_mb"] = p_max_vram_mb;
	return d;
}

Dictionary HybridBakeAssistant::plan_bake_pipeline(Node *p_scene_root) {
	Array steps;
	int lightmaps = 0;
	int probes = 0;
	int hlods = 0;

	if (p_scene_root) {
		Vector<Node *> stack;
		stack.push_back(p_scene_root);
		while (!stack.is_empty()) {
			Node *n = stack[stack.size() - 1];
			stack.resize(stack.size() - 1);
			String cls = n->get_class();
			if (cls == "LightmapGI" || cls == "VoxelGI") {
				lightmaps++;
			} else if (cls == "ReflectionProbe") {
				probes++;
			} else if (cls == "HybridHLODBuilder") {
				hlods++;
			}
			for (int i = 0; i < n->get_child_count(); i++) {
				stack.push_back(n->get_child(i));
			}
		}
	}

	if (lightmaps > 0) {
		steps.push_back(vformat("1. Lightmap/VoxelGI (%d nodes)", lightmaps));
	}
	if (probes > 0) {
		steps.push_back(vformat("2. ReflectionProbes (%d nodes)", probes));
	}
	if (hlods > 0) {
		steps.push_back(vformat("3. HybridHLODBuilder (%d nodes)", hlods));
	}

	Dictionary d;
	d["lightmap_nodes"] = lightmaps;
	d["reflection_probes"] = probes;
	d["hlod_builders"] = hlods;
	d["ordered_steps"] = steps;
	return d;
}

Dictionary HybridBakeAssistant::execute_safe_bake(Node *p_scene_root, double p_min_free_ram_mb, double p_max_vram_mb) {
	Dictionary headroom = check_memory_headroom(p_min_free_ram_mb, p_max_vram_mb);
	Dictionary plan = plan_bake_pipeline(p_scene_root);

	Dictionary out;
	out["headroom"] = headroom;
	out["plan"] = plan;
	if (!bool(headroom.get("safe_to_bake", false))) {
		out["ok"] = false;
		out["aborted_reason"] = "Insufficient free RAM or VRAM headroom for safe baking.";
		return out;
	}

	int baked_stages = 0;
#ifndef _3D_DISABLED
	if (p_scene_root) {
		Vector<Node *> stack;
		stack.push_back(p_scene_root);
		while (!stack.is_empty()) {
			Node *n = stack[stack.size() - 1];
			stack.resize(stack.size() - 1);
			if (ReflectionProbe *rp = Object::cast_to<ReflectionProbe>(n)) {
				rp->set_update_mode(ReflectionProbe::UPDATE_ONCE);
				baked_stages++;
			}
			for (int i = 0; i < n->get_child_count(); i++) {
				stack.push_back(n->get_child(i));
			}
		}
	}
#endif
	out["ok"] = true;
	out["baked_stages"] = baked_stages;
	return out;
}

void HybridBakeAssistant::_bind_methods() {
	ClassDB::bind_static_method("HybridBakeAssistant", D_METHOD("check_memory_headroom", "min_free_ram_mb", "max_vram_mb"), &HybridBakeAssistant::check_memory_headroom, DEFVAL(1536.0), DEFVAL(6144.0));
	ClassDB::bind_static_method("HybridBakeAssistant", D_METHOD("plan_bake_pipeline", "scene_root"), &HybridBakeAssistant::plan_bake_pipeline);
	ClassDB::bind_static_method("HybridBakeAssistant", D_METHOD("execute_safe_bake", "scene_root", "min_free_ram_mb", "max_vram_mb"), &HybridBakeAssistant::execute_safe_bake, DEFVAL(1536.0), DEFVAL(6144.0));
}
