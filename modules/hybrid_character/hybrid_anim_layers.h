/**************************************************************************/
/*  hybrid_anim_layers.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

class AnimationPlayer;
class AnimationTree;

class HybridAnimLayers : public Node {
	GDCLASS(HybridAnimLayers, Node);

private:
	struct LayerConfig {
		StringName name;
		float weight = 0.0f;
		PackedStringArray bone_mask;
		bool additive = false;
		StringName active_clip;
	};

	NodePath animation_tree_path;
	NodePath animation_player_path;
	HashMap<StringName, LayerConfig> layers;

	AnimationTree *_resolve_tree() const;
	AnimationPlayer *_resolve_player() const;

protected:
	static void _bind_methods();

public:
	void set_animation_tree_path(const NodePath &p_path) { animation_tree_path = p_path; }
	NodePath get_animation_tree_path() const { return animation_tree_path; }

	void set_animation_player_path(const NodePath &p_path) { animation_player_path = p_path; }
	NodePath get_animation_player_path() const { return animation_player_path; }

	void setup_default_layers();
	void define_layer(const StringName &p_layer_name, const PackedStringArray &p_bone_mask, bool p_additive = false, float p_initial_weight = 0.0f);
	void set_layer_weight(const StringName &p_layer_name, float p_weight);
	float get_layer_weight(const StringName &p_layer_name) const;
	void play_on_layer(const StringName &p_layer_name, const StringName &p_clip_name, float p_weight = 1.0f);
	Dictionary get_layers_summary() const;

	HybridAnimLayers();
};

#endif // _3D_DISABLED
