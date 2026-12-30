/**************************************************************************/
/*  hybrid_async_pack_reader.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_async_pack_reader.h"

#include "hybrid_profile_macros.h"

#include "core/config/project_settings.h"
#include "core/io/compression.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/time.h"

static constexpr uint32_t HYBP_MAGIC = 0x50425948u; // "HYBP"
static constexpr uint32_t HYBP_VERSION = 1u;

HybridAsyncPackReader::HybridAsyncPackReader() {
	if (!singleton) {
		singleton = this;
	}
}

HybridAsyncPackReader::~HybridAsyncPackReader() {
	Vector<RequestState *> to_delete;
	{
		MutexLock lock(mutex);
		for (const KeyValue<int64_t, RequestState *> &kv : requests) {
			to_delete.push_back(kv.value);
		}
		requests.clear();
	}
	WorkerThreadPool *wtp = WorkerThreadPool::get_singleton();
	for (int i = 0; i < to_delete.size(); i++) {
		if (wtp && to_delete[i]->worker_task_id != WorkerThreadPool::INVALID_TASK_ID) {
			wtp->wait_for_task_completion(to_delete[i]->worker_task_id);
		}
		memdelete(to_delete[i]);
	}
	if (singleton == this) {
		singleton = nullptr;
	}
}

Error HybridAsyncPackReader::write_block_pack(const String &p_path, const PackedByteArray &p_data, int p_block_size, bool p_use_zstd) {
	HYBRID_ZONE_SCOPED("HybridAsyncPackReader::write_block_pack");
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);

	int block_size = CLAMP(p_block_size, 4096, 4 * 1024 * 1024);
	int64_t total_size = p_data.size();
	uint32_t block_count = total_size > 0 ? uint32_t((total_size + block_size - 1) / block_size) : 0u;
	Compression::Mode mode = p_use_zstd ? Compression::MODE_ZSTD : Compression::MODE_DEFLATE;

	// Header: magic (4), version (4), codec (4), block_size (4), total_size (8), block_count (4).
	f->store_32(HYBP_MAGIC);
	f->store_32(HYBP_VERSION);
	f->store_32(uint32_t(mode));
	f->store_32(uint32_t(block_size));
	f->store_64(uint64_t(total_size));
	f->store_32(block_count);

	const uint8_t *src = p_data.ptr();
	Vector<uint8_t> comp_buf;

	for (uint32_t b = 0; b < block_count; b++) {
		int64_t offset = int64_t(b) * int64_t(block_size);
		int64_t raw_len = MIN(int64_t(block_size), total_size - offset);

		Compression::Mode actual_mode = mode;
		int64_t max_dst = Compression::get_max_compressed_buffer_size(raw_len, actual_mode);
		comp_buf.resize(int(max_dst));
		int64_t comp_len = Compression::compress(comp_buf.ptrw(), src + offset, raw_len, actual_mode);

		// Clean fallback to DEFLATE if Zstd fails for any reason.
		if (comp_len <= 0 && actual_mode == Compression::MODE_ZSTD) {
			actual_mode = Compression::MODE_DEFLATE;
			max_dst = Compression::get_max_compressed_buffer_size(raw_len, actual_mode);
			comp_buf.resize(int(max_dst));
			comp_len = Compression::compress(comp_buf.ptrw(), src + offset, raw_len, actual_mode);
		}
		ERR_FAIL_COND_V(comp_len <= 0, ERR_BUG);

		f->store_32(uint32_t(actual_mode));
		f->store_32(uint32_t(raw_len));
		f->store_32(uint32_t(comp_len));
		f->store_buffer(comp_buf.ptr(), uint64_t(comp_len));
	}
	f->flush();
	return OK;
}

Error HybridAsyncPackReader::_read_and_decompress_sync(const String &p_path, PackedByteArray &r_out, String &r_codec) {
	HYBRID_ZONE_SCOPED("HybridAsyncPackReader::_read_and_decompress_sync");
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}

	uint64_t file_len = f->get_length();
	if (file_len < 28) {
		r_out = f->get_buffer(int64_t(file_len));
		r_codec = "raw";
		return OK;
	}

	uint32_t magic = f->get_32();
	if (magic != HYBP_MAGIC) {
		f->seek(0);
		r_out = f->get_buffer(int64_t(file_len));
		r_codec = "raw";
		return OK;
	}

	uint32_t version = f->get_32();
	if (version != HYBP_VERSION) {
		return ERR_FILE_UNRECOGNIZED;
	}
	uint32_t header_mode = f->get_32();
	(void)f->get_32(); // block_size
	uint64_t total_size = f->get_64();
	uint32_t block_count = f->get_32();

	r_codec = (header_mode == uint32_t(Compression::MODE_ZSTD)) ? "zstd" : "deflate";
	r_out.resize(int(total_size));
	uint8_t *dst = r_out.ptrw();
	uint64_t write_pos = 0;

	Vector<uint8_t> comp_buf;
	for (uint32_t b = 0; b < block_count; b++) {
		uint32_t blk_mode = f->get_32();
		uint32_t raw_len = f->get_32();
		uint32_t comp_len = f->get_32();
		if (write_pos + raw_len > total_size) {
			return ERR_FILE_CORRUPT;
		}
		comp_buf.resize(int(comp_len));
		uint64_t got = f->get_buffer(comp_buf.ptrw(), comp_len);
		if (got != comp_len) {
			return ERR_FILE_CORRUPT;
		}
		int64_t dec = Compression::decompress(dst + write_pos, int64_t(raw_len), comp_buf.ptr(), int64_t(comp_len), Compression::Mode(blk_mode));
		if (dec != int64_t(raw_len)) {
			return ERR_FILE_CORRUPT;
		}
		write_pos += raw_len;
	}

	return (write_pos == total_size) ? OK : ERR_FILE_CORRUPT;
}

PackedByteArray HybridAsyncPackReader::read_block_pack_sync(const String &p_path) {
	PackedByteArray out;
	String codec;
	Error err = _read_and_decompress_sync(p_path, out, codec);
	if (err != OK) {
		return PackedByteArray();
	}
	return out;
}

void HybridAsyncPackReader::_worker_read_entry(void *p_userdata) {
	RequestState *st = static_cast<RequestState *>(p_userdata);
	if (!st) {
		return;
	}
	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;
	st->status = _read_and_decompress_sync(st->path, st->data, st->compression_used);
	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	st->read_usec = int64_t((t1 >= t0) ? (t1 - t0) : 0);
	st->completed = true;
}

int64_t HybridAsyncPackReader::request_read(const String &p_path, int p_priority, const Callable &p_callback) {
	RequestState *st = memnew(RequestState);
	st->path = p_path;
	st->priority = Priority(CLAMP(p_priority, int(PRIORITY_LOW), int(PRIORITY_HIGH)));
	st->callback = p_callback;

	int64_t req_id = 0;
	{
		MutexLock lock(mutex);
		req_id = next_request_id++;
		st->id = req_id;
		requests[req_id] = st;
	}

	WorkerThreadPool *wtp = WorkerThreadPool::get_singleton();
	if (wtp) {
		bool high_prio = (st->priority >= PRIORITY_HIGH);
		st->worker_task_id = wtp->add_native_task(&HybridAsyncPackReader::_worker_read_entry, st, high_prio, "HybridAsyncPackRead");
	} else {
		_worker_read_entry(st);
	}
	return req_id;
}

bool HybridAsyncPackReader::is_request_completed(int64_t p_request_id) const {
	MutexLock lock(mutex);
	const RequestState *const *ptr = requests.getptr(p_request_id);
	return ptr && (*ptr)->completed;
}

Error HybridAsyncPackReader::wait_request(int64_t p_request_id) {
	WorkerThreadPool::TaskID tid = WorkerThreadPool::INVALID_TASK_ID;
	{
		MutexLock lock(mutex);
		RequestState **ptr = requests.getptr(p_request_id);
		if (!ptr) {
			return ERR_DOES_NOT_EXIST;
		}
		tid = (*ptr)->worker_task_id;
		(*ptr)->worker_task_id = WorkerThreadPool::INVALID_TASK_ID;
	}
	if (tid != WorkerThreadPool::INVALID_TASK_ID && WorkerThreadPool::get_singleton()) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(tid);
	}
	return OK;
}

Dictionary HybridAsyncPackReader::get_result(int64_t p_request_id, bool p_consume) {
	wait_request(p_request_id);
	Dictionary out;
	RequestState *to_delete = nullptr;
	{
		MutexLock lock(mutex);
		RequestState **ptr = requests.getptr(p_request_id);
		if (!ptr) {
			out["ok"] = false;
			out["error"] = int(ERR_DOES_NOT_EXIST);
			return out;
		}
		RequestState *st = *ptr;
		out["ok"] = (st->status == OK);
		out["error"] = int(st->status);
		out["path"] = st->path;
		out["codec"] = st->compression_used;
		out["read_usec"] = st->read_usec;
		out["size"] = st->data.size();
		out["data"] = st->data;
		if (p_consume) {
			to_delete = st;
			requests.erase(p_request_id);
		}
	}
	if (to_delete) {
		memdelete(to_delete);
	}
	return out;
}

int HybridAsyncPackReader::poll_completed() {
	Vector<RequestState *> ready;
	{
		MutexLock lock(mutex);
		for (const KeyValue<int64_t, RequestState *> &kv : requests) {
			if (kv.value->completed && !kv.value->callback_dispatched) {
				kv.value->callback_dispatched = true;
				ready.push_back(kv.value);
			}
		}
	}
	int dispatched = 0;
	for (int i = 0; i < ready.size(); i++) {
		RequestState *st = ready[i];
		Dictionary res;
		res["id"] = st->id;
		res["ok"] = (st->status == OK);
		res["error"] = int(st->status);
		res["path"] = st->path;
		res["codec"] = st->compression_used;
		res["read_usec"] = st->read_usec;
		res["data"] = st->data;
		if (st->callback.is_valid()) {
			st->callback.call(res);
		}
		emit_signal(SNAME("read_completed"), st->id, res);
		dispatched++;
	}
	return dispatched;
}

int HybridAsyncPackReader::get_pending_count() const {
	MutexLock lock(mutex);
	int pending = 0;
	for (const KeyValue<int64_t, RequestState *> &kv : requests) {
		if (!kv.value->completed) {
			pending++;
		}
	}
	return pending;
}

void HybridAsyncPackReader::_bind_methods() {
	ClassDB::bind_static_method("HybridAsyncPackReader", D_METHOD("write_block_pack", "path", "data", "block_size", "use_zstd"), &HybridAsyncPackReader::write_block_pack, DEFVAL(65536), DEFVAL(true));
	ClassDB::bind_static_method("HybridAsyncPackReader", D_METHOD("read_block_pack_sync", "path"), &HybridAsyncPackReader::read_block_pack_sync);
	ClassDB::bind_method(D_METHOD("request_read", "path", "priority", "callback"), &HybridAsyncPackReader::request_read, DEFVAL(int(PRIORITY_NORMAL)), DEFVAL(Callable()));
	ClassDB::bind_method(D_METHOD("is_request_completed", "request_id"), &HybridAsyncPackReader::is_request_completed);
	ClassDB::bind_method(D_METHOD("wait_request", "request_id"), &HybridAsyncPackReader::wait_request);
	ClassDB::bind_method(D_METHOD("get_result", "request_id", "consume"), &HybridAsyncPackReader::get_result, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("poll_completed"), &HybridAsyncPackReader::poll_completed);
	ClassDB::bind_method(D_METHOD("get_pending_count"), &HybridAsyncPackReader::get_pending_count);

	BIND_ENUM_CONSTANT(PRIORITY_LOW);
	BIND_ENUM_CONSTANT(PRIORITY_NORMAL);
	BIND_ENUM_CONSTANT(PRIORITY_HIGH);

	ADD_SIGNAL(MethodInfo("read_completed", PropertyInfo(Variant::INT, "request_id"), PropertyInfo(Variant::DICTIONARY, "result")));
}
