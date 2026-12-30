/**************************************************************************/
/*  hybrid_save_system.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_save_system.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/time.h"

HybridSaveSystem::HybridSaveSystem() {
	if (!singleton) {
		singleton = this;
	}
}

HybridSaveSystem::~HybridSaveSystem() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

String HybridSaveSystem::_slot_path(const String &p_slot_id) const {
	String safe = p_slot_id.validate_filename();
	return save_directory.path_join(safe + ".hsave");
}

String HybridSaveSystem::_thumb_path(const String &p_slot_id) const {
	String safe = p_slot_id.validate_filename();
	return save_directory.path_join(safe + ".png");
}

Error HybridSaveSystem::_atomic_write_text(const String &p_final_path, const String &p_content) {
	String abs_path = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_final_path) : p_final_path;
	String dir = abs_path.get_base_dir();
	if (!DirAccess::dir_exists_absolute(dir)) {
		Error derr = DirAccess::make_dir_recursive_absolute(dir);
		ERR_FAIL_COND_V(derr != OK, derr);
	}
	String tmp_path = abs_path + ".tmp";
	{
		Ref<FileAccess> f = FileAccess::open(tmp_path, FileAccess::WRITE);
		ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
		f->store_string(p_content);
		f->flush();
	}
	Ref<DirAccess> da = DirAccess::open(dir);
	ERR_FAIL_COND_V(da.is_null(), ERR_CANT_OPEN);
	if (FileAccess::exists(abs_path)) {
		da->remove(abs_path.get_file());
	}
	return da->rename(tmp_path.get_file(), abs_path.get_file());
}

Error HybridSaveSystem::save_slot(const String &p_slot_id, const Dictionary &p_payload, const Dictionary &p_metadata, const Ref<Image> &p_thumbnail) {
	ERR_FAIL_COND_V(p_slot_id.is_empty(), ERR_INVALID_PARAMETER);

	// Canonicalize through JSON parse/stringify so int->float JSON round-trip hashes identically on load.
	Variant canonical_payload = JSON::parse_string(JSON::stringify(p_payload, "", true));
	String sha256 = JSON::stringify(canonical_payload, "", true).sha256_text();

	Dictionary meta = p_metadata.duplicate(true);
	meta["slot_id"] = p_slot_id;
	meta["schema_version"] = schema_version;
	meta["saved_unix_time"] = Time::get_singleton() ? Time::get_singleton()->get_unix_time_from_system() : 0.0;

	Dictionary envelope;
	envelope["schema_version"] = schema_version;
	envelope["checksum_sha256"] = sha256;
	envelope["metadata"] = meta;
	envelope["payload"] = p_payload;

	Error err = _atomic_write_text(_slot_path(p_slot_id), JSON::stringify(envelope, "\t"));
	if (err == OK && p_thumbnail.is_valid() && !p_thumbnail->is_empty()) {
		p_thumbnail->save_png(_thumb_path(p_slot_id));
	}
	if (err == OK) {
		call_deferred(SNAME("emit_signal"), SNAME("save_completed"), p_slot_id, true);
	}
	return err;
}

namespace hybrid_save_detail {
struct AsyncSaveJob {
	HybridSaveSystem *sys = nullptr;
	String slot_id;
	Dictionary payload;
	Dictionary metadata;
};

static void run_async_save(void *p_userdata) {
	AsyncSaveJob *job = static_cast<AsyncSaveJob *>(p_userdata);
	if (job && job->sys) {
		job->sys->save_slot(job->slot_id, job->payload, job->metadata);
	}
	memdelete(job);
}
} // namespace hybrid_save_detail

int64_t HybridSaveSystem::save_slot_async(const String &p_slot_id, const Dictionary &p_payload, const Dictionary &p_metadata) {
	hybrid_save_detail::AsyncSaveJob *job = memnew(hybrid_save_detail::AsyncSaveJob);
	job->sys = this;
	job->slot_id = p_slot_id;
	job->payload = p_payload.duplicate(true);
	job->metadata = p_metadata.duplicate(true);
	return int64_t(WorkerThreadPool::get_singleton()->add_native_task(&hybrid_save_detail::run_async_save, job, false, "HybridSaveAsync"));
}

Dictionary HybridSaveSystem::load_slot(const String &p_slot_id) const {
	Dictionary out;
	out["ok"] = false;
	String path = _slot_path(p_slot_id);
	if (!FileAccess::exists(path)) {
		out["error"] = "not_found";
		return out;
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		out["error"] = "cannot_open";
		return out;
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		out["error"] = "corrupt_json";
		return out;
	}
	Dictionary env = parsed;
	Dictionary payload = env.get("payload", Dictionary());
	String expected_hash = String(env.get("checksum_sha256", ""));
	String actual_hash = JSON::stringify(payload, "", true).sha256_text();
	if (!expected_hash.is_empty() && expected_hash != actual_hash) {
		out["error"] = "checksum_mismatch";
		return out;
	}

	out["ok"] = true;
	out["schema_version"] = int(env.get("schema_version", 1));
	out["metadata"] = env.get("metadata", Dictionary());
	out["payload"] = payload;
	out["checksum_verified"] = true;
	return out;
}

Dictionary HybridSaveSystem::get_slot_metadata(const String &p_slot_id) const {
	Dictionary loaded = load_slot(p_slot_id);
	return bool(loaded.get("ok", false)) ? Dictionary(loaded["metadata"]) : Dictionary();
}

PackedStringArray HybridSaveSystem::list_slots() const {
	PackedStringArray out;
	Ref<DirAccess> da = DirAccess::open(save_directory);
	if (da.is_null()) {
		return out;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (!da->current_is_dir() && fn.ends_with(".hsave")) {
			out.push_back(fn.get_basename());
		}
		fn = da->get_next();
	}
	da->list_dir_end();
	return out;
}

bool HybridSaveSystem::slot_exists(const String &p_slot_id) const {
	return FileAccess::exists(_slot_path(p_slot_id));
}

Error HybridSaveSystem::delete_slot(const String &p_slot_id) {
	String path = _slot_path(p_slot_id);
	Ref<DirAccess> da = DirAccess::open(save_directory);
	ERR_FAIL_COND_V(da.is_null(), ERR_CANT_OPEN);
	Error err = OK;
	if (FileAccess::exists(path)) {
		err = da->remove(path.get_file());
	}
	String tpath = _thumb_path(p_slot_id);
	if (FileAccess::exists(tpath)) {
		da->remove(tpath.get_file());
	}
	return err;
}

void HybridSaveSystem::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_save_directory", "dir"), &HybridSaveSystem::set_save_directory);
	ClassDB::bind_method(D_METHOD("get_save_directory"), &HybridSaveSystem::get_save_directory);
	ClassDB::bind_method(D_METHOD("set_schema_version", "version"), &HybridSaveSystem::set_schema_version);
	ClassDB::bind_method(D_METHOD("get_schema_version"), &HybridSaveSystem::get_schema_version);
	ClassDB::bind_method(D_METHOD("save_slot", "slot_id", "payload", "metadata", "thumbnail"), &HybridSaveSystem::save_slot, DEFVAL(Dictionary()), DEFVAL(Ref<Image>()));
	ClassDB::bind_method(D_METHOD("save_slot_async", "slot_id", "payload", "metadata"), &HybridSaveSystem::save_slot_async, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("load_slot", "slot_id"), &HybridSaveSystem::load_slot);
	ClassDB::bind_method(D_METHOD("get_slot_metadata", "slot_id"), &HybridSaveSystem::get_slot_metadata);
	ClassDB::bind_method(D_METHOD("list_slots"), &HybridSaveSystem::list_slots);
	ClassDB::bind_method(D_METHOD("slot_exists", "slot_id"), &HybridSaveSystem::slot_exists);
	ClassDB::bind_method(D_METHOD("delete_slot", "slot_id"), &HybridSaveSystem::delete_slot);

	ADD_SIGNAL(MethodInfo("save_completed", PropertyInfo(Variant::STRING, "slot_id"), PropertyInfo(Variant::BOOL, "success")));
}
