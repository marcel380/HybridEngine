/**************************************************************************/
/*  hybrid_data_table.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"

// #58: Typed Data Table resource with O(1) ID lookup, hot-reload & CSV/JSON import/export.
class HybridDataTable : public Resource {
	GDCLASS(HybridDataTable, Resource);

private:
	PackedStringArray columns;
	HashMap<StringName, Dictionary> rows;
	Vector<StringName> row_order;
	String source_file_path;

	static PackedStringArray _parse_csv_line(const String &p_line);
	static String _escape_csv_cell(const String &p_val);
	static Variant _infer_typed_value(const String &p_cell);

protected:
	static void _bind_methods();

public:
	void clear();
	void set_columns(const PackedStringArray &p_cols) { columns = p_cols; }
	PackedStringArray get_columns() const { return columns; }

	void set_row(const StringName &p_id, const Dictionary &p_data);
	Dictionary get_row(const StringName &p_id) const;
	bool has_row(const StringName &p_id) const { return rows.has(p_id); }
	void remove_row(const StringName &p_id);
	PackedStringArray get_row_ids() const;
	int get_row_count() const { return rows.size(); }

	String export_csv_string() const;
	Error import_csv_string(const String &p_csv);
	Error save_csv_file(const String &p_path) const;
	Error load_csv_file(const String &p_path);

	String export_json_string() const;
	Error import_json_string(const String &p_json);
	Error save_json_file(const String &p_path) const;
	Error load_json_file(const String &p_path);

	Error reload_from_source();

	HybridDataTable() = default;
};
