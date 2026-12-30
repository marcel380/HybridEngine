/**************************************************************************/
/*  hybrid_save_system.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/object/object.h"
#include "core/variant/dictionary.h"

// #59: Universal Multi-Slot Save System with Atomic Write (temp -> flush -> rename), SHA-256 integrity, versioning, thumbnails & async WorkerThreadPool support.
class HybridSaveSystem : public Object {
	GDCLASS(HybridSaveSystem, Object);

private:
	static inline HybridSaveSystem *singleton = nullptr;
	String save_directory = "user://hybrid_saves";
	int schema_version = 1;

	String _slot_path(const String &p_slot_id) const;
	String _thumb_path(const String &p_slot_id) const;
	static Error _atomic_write_text(const String &p_final_path, const String &p_content);

protected:
	static void _bind_methods();

public:
	static HybridSaveSystem *get_singleton() { return singleton; }

	void set_save_directory(const String &p_dir) { save_directory = p_dir; }
	String get_save_directory() const { return save_directory; }

	void set_schema_version(int p_ver) { schema_version = MAX(1, p_ver); }
	int get_schema_version() const { return schema_version; }

	Error save_slot(const String &p_slot_id, const Dictionary &p_payload, const Dictionary &p_metadata = Dictionary(), const Ref<Image> &p_thumbnail = Ref<Image>());
	int64_t save_slot_async(const String &p_slot_id, const Dictionary &p_payload, const Dictionary &p_metadata = Dictionary());
	Dictionary load_slot(const String &p_slot_id) const;
	Dictionary get_slot_metadata(const String &p_slot_id) const;
	PackedStringArray list_slots() const;
	bool slot_exists(const String &p_slot_id) const;
	Error delete_slot(const String &p_slot_id);

	HybridSaveSystem();
	~HybridSaveSystem();
};
