/**************************************************************************/
/*  hybrid_data_table.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_data_table.h"

#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"

void HybridDataTable::clear() {
	rows.clear();
	row_order.clear();
	columns.clear();
}

void HybridDataTable::set_row(const StringName &p_id, const Dictionary &p_data) {
	ERR_FAIL_COND(p_id == StringName());
	if (!rows.has(p_id)) {
		row_order.push_back(p_id);
	}
	Dictionary copy = p_data.duplicate(true);
	copy["id"] = String(p_id);
	rows[p_id] = copy;

	// Auto-register any new columns seen in the row.
	Array ks = copy.keys();
	for (int i = 0; i < ks.size(); i++) {
		String k = String(ks[i]);
		if (k != "id" && !columns.has(k)) {
			columns.push_back(k);
		}
	}
}

Dictionary HybridDataTable::get_row(const StringName &p_id) const {
	return rows.has(p_id) ? rows[p_id] : Dictionary();
}

void HybridDataTable::remove_row(const StringName &p_id) {
	if (rows.erase(p_id)) {
		row_order.erase(p_id);
	}
}

PackedStringArray HybridDataTable::get_row_ids() const {
	PackedStringArray out;
	out.resize(row_order.size());
	for (int i = 0; i < row_order.size(); i++) {
		out.set(i, String(row_order[i]));
	}
	return out;
}

PackedStringArray HybridDataTable::_parse_csv_line(const String &p_line) {
	PackedStringArray out;
	String cur;
	bool in_quotes = false;
	for (int i = 0; i < p_line.length(); i++) {
		char32_t c = p_line[i];
		if (c == '"') {
			if (in_quotes && i + 1 < p_line.length() && p_line[i + 1] == '"') {
				cur += '"';
				i++;
			} else {
				in_quotes = !in_quotes;
			}
		} else if (c == ',' && !in_quotes) {
			out.push_back(cur);
			cur = String();
		} else if (c != '\r') {
			cur += c;
		}
	}
	out.push_back(cur);
	return out;
}

String HybridDataTable::_escape_csv_cell(const String &p_val) {
	if (p_val.contains_char(',') || p_val.contains_char('"') || p_val.contains_char('\n')) {
		return "\"" + p_val.replace("\"", "\"\"") + "\"";
	}
	return p_val;
}

Variant HybridDataTable::_infer_typed_value(const String &p_cell) {
	String trimmed = p_cell.strip_edges();
	if (trimmed == "true") {
		return true;
	}
	if (trimmed == "false") {
		return false;
	}
	if (trimmed.is_valid_int()) {
		return trimmed.to_int();
	}
	if (trimmed.is_valid_float()) {
		return trimmed.to_float();
	}
	return p_cell;
}

String HybridDataTable::export_csv_string() const {
	String out = "id";
	for (int i = 0; i < columns.size(); i++) {
		out += "," + _escape_csv_cell(columns[i]);
	}
	out += "\n";
	for (int r = 0; r < row_order.size(); r++) {
		const StringName &id = row_order[r];
		const Dictionary &row = rows[id];
		out += _escape_csv_cell(String(id));
		for (int c = 0; c < columns.size(); c++) {
			Variant v = row.get(columns[c], "");
			out += "," + _escape_csv_cell(String(v));
		}
		out += "\n";
	}
	return out;
}

Error HybridDataTable::import_csv_string(const String &p_csv) {
	clear();
	Vector<String> lines = p_csv.split("\n", false);
	if (lines.is_empty()) {
		return ERR_INVALID_DATA;
	}
	PackedStringArray header = _parse_csv_line(lines[0]);
	if (header.is_empty()) {
		return ERR_INVALID_DATA;
	}
	for (int c = 1; c < header.size(); c++) {
		columns.push_back(header[c].strip_edges());
	}
	for (int r = 1; r < lines.size(); r++) {
		String ln = lines[r].strip_edges();
		if (ln.is_empty()) {
			continue;
		}
		PackedStringArray cells = _parse_csv_line(ln);
		if (cells.is_empty()) {
			continue;
		}
		StringName id(cells[0].strip_edges());
		Dictionary d;
		for (int c = 1; c < header.size() && c < cells.size(); c++) {
			d[header[c].strip_edges()] = _infer_typed_value(cells[c]);
		}
		set_row(id, d);
	}
	return OK;
}

Error HybridDataTable::save_csv_file(const String &p_path) const {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(export_csv_string());
	return OK;
}

Error HybridDataTable::load_csv_file(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null(), ERR_FILE_NOT_FOUND);
	source_file_path = p_path;
	return import_csv_string(f->get_as_text());
}

String HybridDataTable::export_json_string() const {
	Dictionary root;
	Array arr;
	for (int r = 0; r < row_order.size(); r++) {
		arr.push_back(rows[row_order[r]]);
	}
	root["columns"] = columns;
	root["rows"] = arr;
	return JSON::stringify(root, "\t");
}

Error HybridDataTable::import_json_string(const String &p_json) {
	Variant parsed = JSON::parse_string(p_json);
	ERR_FAIL_COND_V(parsed.get_type() != Variant::DICTIONARY, ERR_INVALID_DATA);
	clear();
	Dictionary root = parsed;
	Array arr = root.get("rows", Array());
	for (int i = 0; i < arr.size(); i++) {
		if (arr[i].get_type() == Variant::DICTIONARY) {
			Dictionary row = arr[i];
			String id_s = String(row.get("id", vformat("row_%d", i)));
			set_row(StringName(id_s), row);
		}
	}
	return OK;
}

Error HybridDataTable::save_json_file(const String &p_path) const {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(export_json_string());
	return OK;
}

Error HybridDataTable::load_json_file(const String &p_path) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null(), ERR_FILE_NOT_FOUND);
	source_file_path = p_path;
	return import_json_string(f->get_as_text());
}

Error HybridDataTable::reload_from_source() {
	if (source_file_path.is_empty()) {
		return ERR_UNCONFIGURED;
	}
	if (source_file_path.to_lower().ends_with(".json")) {
		return load_json_file(source_file_path);
	}
	return load_csv_file(source_file_path);
}

void HybridDataTable::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridDataTable::clear);
	ClassDB::bind_method(D_METHOD("set_columns", "columns"), &HybridDataTable::set_columns);
	ClassDB::bind_method(D_METHOD("get_columns"), &HybridDataTable::get_columns);
	ClassDB::bind_method(D_METHOD("set_row", "id", "data"), &HybridDataTable::set_row);
	ClassDB::bind_method(D_METHOD("get_row", "id"), &HybridDataTable::get_row);
	ClassDB::bind_method(D_METHOD("has_row", "id"), &HybridDataTable::has_row);
	ClassDB::bind_method(D_METHOD("remove_row", "id"), &HybridDataTable::remove_row);
	ClassDB::bind_method(D_METHOD("get_row_ids"), &HybridDataTable::get_row_ids);
	ClassDB::bind_method(D_METHOD("get_row_count"), &HybridDataTable::get_row_count);
	ClassDB::bind_method(D_METHOD("export_csv_string"), &HybridDataTable::export_csv_string);
	ClassDB::bind_method(D_METHOD("import_csv_string", "csv"), &HybridDataTable::import_csv_string);
	ClassDB::bind_method(D_METHOD("save_csv_file", "path"), &HybridDataTable::save_csv_file);
	ClassDB::bind_method(D_METHOD("load_csv_file", "path"), &HybridDataTable::load_csv_file);
	ClassDB::bind_method(D_METHOD("export_json_string"), &HybridDataTable::export_json_string);
	ClassDB::bind_method(D_METHOD("import_json_string", "json"), &HybridDataTable::import_json_string);
	ClassDB::bind_method(D_METHOD("save_json_file", "path"), &HybridDataTable::save_json_file);
	ClassDB::bind_method(D_METHOD("load_json_file", "path"), &HybridDataTable::load_json_file);
	ClassDB::bind_method(D_METHOD("reload_from_source"), &HybridDataTable::reload_from_source);
}
