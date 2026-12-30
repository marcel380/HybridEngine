/**************************************************************************/
/*  hybrid_anim_layers.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_anim_layers.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"
#include "scene/animation/animation_player.h"
#include "scene/animation/animation_tree.h"

HybridAnimLayers::HybridAnimLayers() {
	setup_default_layers();
}

AnimationTree *HybridAnimLayers::_resolve_tree() const {
	if (!animation_tree_path.is_empty() && is_inside_tree()) {
		return Object::cast_to<AnimationTree>(get_node_or_null(animation_tree_path));
	}
	return nullptr;
}

AnimationPlayer *HybridAnimLayers::_resolve_player() const {
	if (!animation_player_path.is_empty() && is_inside_tree()) {
		return Object::cast_to<AnimationPlayer>(get_node_or_null(animation_player_path));
	}
	return nullptr;
}

void HybridAnimLayers::setup_default_layers() {
	layers.clear();
	PackedStringArray full_mask;
	PackedStringArray upper_mask;
	upper_mask.push_back("Spine");
	upper_mask.push_back("Chest");
	upper_mask.push_back("UpperChest");
	upper_mask.push_back("Neck");
	upper_mask.push_back("Head");
	upper_mask.push_back("LeftUpperArm");
	upper_mask.push_back("LeftLowerArm");
	upper_mask.push_back("LeftHand");
	upper_mask.push_back("RightUpperArm");
	upper_mask.push_back("RightLowerArm");
	upper_mask.push_back("RightHand");

	PackedStringArray face_mask;
	face_mask.push_back("Head");

	define_layer(SNAME("BaseLocomotion"), full_mask, false, 1.0f);
	define_layer(SNAME("UpperBodyAction"), upper_mask, false, 0.0f);
	define_layer(SNAME("AdditiveHit"), upper_mask, true, 0.0f);
	define_layer(SNAME("Facial"), face_mask, false, 1.0f);
}

void HybridAnimLayers::define_layer(const StringName &p_layer_name, const PackedStringArray &p_bone_mask, bool p_additive, float p_initial_weight) {
	LayerConfig cfg;
	cfg.name = p_layer_name;
	cfg.bone_mask = p_bone_mask;
	cfg.additive = p_additive;
	cfg.weight = CLAMP(p_initial_weight, 0.0f, 1.0f);
	layers[p_layer_name] = cfg;
}

void HybridAnimLayers::set_layer_weight(const StringName &p_layer_name, float p_weight) {
	ERR_FAIL_COND(!layers.has(p_layer_name));
	float w = CLAMP(p_weight, 0.0f, 1.0f);
	layers[p_layer_name].weight = w;

	if (AnimationTree *tree = _resolve_tree()) {
		String param = layers[p_layer_name].additive
				? vformat("parameters/%s/add_amount", String(p_layer_name))
				: vformat("parameters/%s/blend_amount", String(p_layer_name));
		tree->set(param, w);
	}
}

float HybridAnimLayers::get_layer_weight(const StringName &p_layer_name) const {
	return layers.has(p_layer_name) ? layers[p_layer_name].weight : 0.0f;
}

void HybridAnimLayers::play_on_layer(const StringName &p_layer_name, const StringName &p_clip_name, float p_weight) {
	ERR_FAIL_COND(!layers.has(p_layer_name));
	layers[p_layer_name].active_clip = p_clip_name;
	set_layer_weight(p_layer_name, p_weight);
	if (AnimationPlayer *ap = _resolve_player()) {
		if (ap->has_animation(p_clip_name)) {
			ap->play(p_clip_name);
		}
	}
}

Dictionary HybridAnimLayers::get_layers_summary() const {
	Dictionary out;
	for (const KeyValue<StringName, LayerConfig> &E : layers) {
		Dictionary ld;
		ld["weight"] = E.value.weight;
		ld["additive"] = E.value.additive;
		ld["bone_mask_count"] = E.value.bone_mask.size();
		ld["active_clip"] = E.value.active_clip;
		out[String(E.key)] = ld;
	}
	return out;
}

void HybridAnimLayers::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_animation_tree_path", "path"), &HybridAnimLayers::set_animation_tree_path);
	ClassDB::bind_method(D_METHOD("get_animation_tree_path"), &HybridAnimLayers::get_animation_tree_path);
	ClassDB::bind_method(D_METHOD("set_animation_player_path", "path"), &HybridAnimLayers::set_animation_player_path);
	ClassDB::bind_method(D_METHOD("get_animation_player_path"), &HybridAnimLayers::get_animation_player_path);
	ClassDB::bind_method(D_METHOD("setup_default_layers"), &HybridAnimLayers::setup_default_layers);
	ClassDB::bind_method(D_METHOD("define_layer", "layer_name", "bone_mask", "additive", "initial_weight"), &HybridAnimLayers::define_layer, DEFVAL(false), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("set_layer_weight", "layer_name", "weight"), &HybridAnimLayers::set_layer_weight);
	ClassDB::bind_method(D_METHOD("get_layer_weight", "layer_name"), &HybridAnimLayers::get_layer_weight);
	ClassDB::bind_method(D_METHOD("play_on_layer", "layer_name", "clip_name", "weight"), &HybridAnimLayers::play_on_layer, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_layers_summary"), &HybridAnimLayers::get_layers_summary);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "animation_tree_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationTree"), "set_animation_tree_path", "get_animation_tree_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "animation_player_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationPlayer"), "set_animation_player_path", "get_animation_player_path");
}

#endif // _3D_DISABLED
