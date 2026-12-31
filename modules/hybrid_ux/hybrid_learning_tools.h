/**************************************************************************/
/*  hybrid_learning_tools.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "scene/resources/material.h"

class Node;

// P081: 1-Click "Open Example Scene" resolver & launcher for Hybrid* nodes in Inspector.
class HybridSampleLauncher : public RefCounted {
	GDCLASS(HybridSampleLauncher, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_supported_topics();
	static String get_sample_topic_for_class(const String &p_class_name);
	static Node *create_sample_for_class(const String &p_class_name);
	static String save_sample_scene(const String &p_topic, const String &p_save_path = String());

	HybridSampleLauncher() = default;
};

// P082: Practical step-by-step workflow recipes integrated with F1 XML help.
class HybridCookbookRecipes : public RefCounted {
	GDCLASS(HybridCookbookRecipes, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_recipe_names();
	static Dictionary get_recipe(const String &p_recipe_name);

	HybridCookbookRecipes() = default;
};

// P084: Calibrated GPU target budgets (RX 580 8GB, Steam Deck 800p, RTX 3060+).
class HybridGPUBudgetGuide : public RefCounted {
	GDCLASS(HybridGPUBudgetGuide, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_profile_names();
	static Dictionary get_profile(const String &p_profile_name);
	static String detect_recommended_profile();
	static Dictionary evaluate_frame_against_profile(const String &p_profile_name, const Dictionary &p_measured_metrics);

	HybridGPUBudgetGuide() = default;
};

// P085: Ready-to-use commented .gdshader cookbook library (1-click material or file export).
class HybridShaderCookbook : public RefCounted {
	GDCLASS(HybridShaderCookbook, RefCounted);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_shader_names();
	static String get_shader_description(const String &p_name);
	static String get_shader_code(const String &p_name);
	static Ref<ShaderMaterial> create_shader_material(const String &p_name);
	static Error save_shader_to_file(const String &p_name, const String &p_path);

	HybridShaderCookbook() = default;
};
