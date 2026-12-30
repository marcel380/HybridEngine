/**************************************************************************/
/*  hybrid_art_tools.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/canvas_layer.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
class DirectionalLight3D;
class MeshInstance3D;
class WorldEnvironment;
#endif

class ColorRect;
class InputEvent;
class Label;
class Node;

// P021: Batch PBR StandardMaterial3D <-> HybridToonMaterial converter preserving albedo, normals, roughness, and transparency.
class HybridMaterialBatchConverter : public RefCounted {
	GDCLASS(HybridMaterialBatchConverter, RefCounted);

protected:
	static void _bind_methods();

public:
	static Ref<Material> convert_standard_to_toon(const Ref<StandardMaterial3D> &p_src);
	static Ref<StandardMaterial3D> convert_toon_to_standard(const Ref<Material> &p_src);
	static Dictionary convert_directory(const String &p_dir_path, bool p_to_toon = true, bool p_recursive = true);

	HybridMaterialBatchConverter() = default;
};

#ifndef _3D_DISABLED
// P022: Facial SDF Shadow Map Generator & 360-Degree Light Calibration Helper.
class HybridFaceSDFHelper : public Node3D {
	GDCLASS(HybridFaceSDFHelper, Node3D);

private:
	DirectionalLight3D *preview_light = nullptr;
	Ref<Material> target_toon_material;
	Ref<ImageTexture> generated_sdf_map;
	float light_angle_deg = 0.0f;
	float light_elevation_deg = -18.0f;
	bool auto_rotate = false;
	float rotate_speed_deg = 45.0f;

	void _ensure_light();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	Ref<ImageTexture> generate_sdf_face_map(int p_size = 256, float p_nose_bridge = 0.32f, float p_cheek_softness = 0.25f);
	void bind_toon_material(const Ref<Material> &p_mat);
	void set_light_angle_deg(float p_angle_deg);
	float get_light_angle_deg() const { return light_angle_deg; }
	void set_auto_rotate(bool p_enable) { auto_rotate = p_enable; }
	bool is_auto_rotate() const { return auto_rotate; }
	Dictionary validate_360_sweep(int p_steps = 12);

	HybridFaceSDFHelper() = default;
};

// P023: Quick Character Import Tester (Idle / Walk / Run preview + Wind force on HybridSpringBone3D).
class HybridCharacterImportTester : public Node3D {
	GDCLASS(HybridCharacterImportTester, Node3D);

public:
	enum PreviewMotion {
		MOTION_IDLE = 0,
		MOTION_WALK = 1,
		MOTION_RUN = 2,
	};

private:
	Node3D *character_root = nullptr;
	PreviewMotion motion = MOTION_IDLE;
	Vector3 wind_vector = Vector3(2.5f, 0.0f, 0.5f);
	float elapsed_sec = 0.0f;
	int driven_spring_bones = 0;

	void _apply_wind_recursive(Node *p_node);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_character(Node *p_character);
	void set_preview_motion(int p_motion);
	int get_preview_motion() const { return int(motion); }
	void set_wind_vector(const Vector3 &p_wind);
	Vector3 get_wind_vector() const { return wind_vector; }
	Dictionary step_preview(float p_delta);
	Dictionary get_preview_state() const;

	HybridCharacterImportTester() = default;
};

VARIANT_ENUM_CAST(HybridCharacterImportTester::PreviewMotion);
#endif // _3D_DISABLED

// P024: Draggable A/B Split-Screen Viewport Comparator (Toon vs PBR, FSR On vs Off, Post-FX On vs Off).
class HybridViewportSplitCompare : public CanvasLayer {
	GDCLASS(HybridViewportSplitCompare, CanvasLayer);

private:
	static Ref<Shader> shared_split_shader;

	Ref<Texture2D> texture_a;
	Ref<Texture2D> texture_b;
	String label_a_text = "A: HybridToon";
	String label_b_text = "B: PBR";
	float split_position = 0.5f;
	bool dragging = false;

	ColorRect *display_rect = nullptr;
	Ref<ShaderMaterial> split_material;
	Label *label_a = nullptr;
	Label *label_b = nullptr;

	static void _ensure_shader();
	void _ensure_ui();
	void _sync_material();

protected:
	void _notification(int p_what);
	void input(const Ref<InputEvent> &p_event);
	static void _bind_methods();

public:
	void set_texture_a(const Ref<Texture2D> &p_tex);
	Ref<Texture2D> get_texture_a() const { return texture_a; }

	void set_texture_b(const Ref<Texture2D> &p_tex);
	Ref<Texture2D> get_texture_b() const { return texture_b; }

	void set_labels(const String &p_left, const String &p_right);
	void set_split_position(float p_norm_x);
	float get_split_position() const { return split_position; }

	static void cleanup_shared_shader();

	HybridViewportSplitCompare();
};

#ifndef _3D_DISABLED
// P025: 1-Click Curated Atmosphere Palettes (8 presets) with Undo/Redo snapshot support.
class HybridAtmospherePresets : public RefCounted {
	GDCLASS(HybridAtmospherePresets, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_preset_names();
	static Dictionary get_preset_data(const String &p_preset_name);
	static Dictionary apply_preset(const String &p_preset_name, WorldEnvironment *p_world_env, DirectionalLight3D *p_sun = nullptr);
	static bool revert_snapshot(const Dictionary &p_snapshot, WorldEnvironment *p_world_env, DirectionalLight3D *p_sun = nullptr);

	HybridAtmospherePresets() = default;
};

// P027: 3D Viewport Diagnostic View Modes (Texel Density, Overdraw, Climbable Slopes, Biome Map).
class HybridViewportDiagnostics : public RefCounted {
	GDCLASS(HybridViewportDiagnostics, RefCounted);

public:
	enum DiagnosticMode {
		MODE_NONE = 0,
		MODE_TEXEL_DENSITY = 1,
		MODE_OVERDRAW = 2,
		MODE_CLIMBABLE_SLOPES = 3,
		MODE_BIOME_MAP = 4,
	};

private:
	static Ref<Shader> diag_shaders[5];
	static void _ensure_shader(int p_mode);

protected:
	static void _bind_methods();

public:
	static Ref<ShaderMaterial> get_diagnostic_material(int p_mode);
	static int apply_mode_to_scene(Node *p_root, int p_mode);
	static int restore_scene_materials(Node *p_root);
	static void cleanup_shared_shaders();

	HybridViewportDiagnostics() = default;
};

VARIANT_ENUM_CAST(HybridViewportDiagnostics::DiagnosticMode);

// P028: Smart Collision Assistant analyzing meshes and generating Box/Capsule/Convex/VHACD with vertex-saving stats.
class HybridSmartCollisionAssistant : public RefCounted {
	GDCLASS(HybridSmartCollisionAssistant, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary analyze_mesh(MeshInstance3D *p_mesh_instance);
	static Node *generate_collision(MeshInstance3D *p_mesh_instance, const String &p_override_type = String());

	HybridSmartCollisionAssistant() = default;
};

// P029: Scene-Lit Material Previewer using the active scene's DirectionalLight3D & WorldEnvironment instead of a neutral sphere.
class HybridSceneMaterialPreviewer : public Node3D {
	GDCLASS(HybridSceneMaterialPreviewer, Node3D);

private:
	MeshInstance3D *preview_mesh = nullptr;
	DirectionalLight3D *cloned_sun = nullptr;
	WorldEnvironment *cloned_world_env = nullptr;

	void _ensure_rig();

protected:
	static void _bind_methods();

public:
	Dictionary sync_from_scene(Node *p_scene_root);
	void set_preview_material(const Ref<Material> &p_material);
	Ref<Material> get_preview_material() const;

	HybridSceneMaterialPreviewer() = default;
};
#endif // _3D_DISABLED

// P030: Safe Ordered Bake Assistant (LightmapGI -> ReflectionProbes -> HLOD) monitoring Windows free RAM & VRAM.
class HybridBakeAssistant : public RefCounted {
	GDCLASS(HybridBakeAssistant, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary check_memory_headroom(double p_min_free_ram_mb = 1536.0, double p_max_vram_mb = 6144.0);
	static Dictionary plan_bake_pipeline(Node *p_scene_root);
	static Dictionary execute_safe_bake(Node *p_scene_root, double p_min_free_ram_mb = 1536.0, double p_max_vram_mb = 6144.0);

	HybridBakeAssistant() = default;
};
