#include "clip_store.hpp"
#include "clip_schema.hpp"
#include "clip_layout.hpp"
#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace retas::studio::media::clip_detail {
namespace {
constexpr std::pair<std::string_view, std::string_view> external_fields[]{{"Offscreen", "BlockData"},
                                                                          {"VectorObjectList", "VectorData"},
                                                                          {"Track", "TrackActionMixer"},
                                                                          {"Track", "TrackActionMixer2"},
                                                                          {"CanvasItemBinary", "ItemBinaryData"}};

// Older CSP documents use a cleanup queue for detached external chunks.
// Keep these declarations for CSP, without executing document-provided SQL.
bool resource_trigger(const Query& row) {
    const auto table = row.text("tbl_name");
    const auto name = row.text("name");
    for (auto [owner, field] : external_fields) {
        if (owner != table)
            continue;
        const auto column = std::string(field);
        const auto suffix = "Of" + column + "On" + table;
        const bool update = name == "ExternalUpdate" + suffix;
        if (!update && name != "ExternalDelete" + suffix)
            continue;
        const auto event = update ? " UPDATE OF " + column : " DELETE";
        return row.text("sql") == "CREATE TRIGGER " + name + event + " ON " + table +
                                      " BEGIN INSERT INTO RemovedExternal(ExternalID) VALUES(OLD." + column + "); END";
    }
    return false;
}

std::string hex_string(std::span<const std::uint8_t> bytes, const char* alphabet) {
    std::string result;
    result.reserve(bytes.size() * 2);
    for (auto c : bytes) {
        result.push_back(alphabet[c >> 4]);
        result.push_back(alphabet[c & 15]);
    }
    return result;
}
void patch_size(Writer& output, std::size_t at, std::uint64_t value) {
    for (int i = 0; i < 8; ++i)
        output.data.at(at + i) = std::uint8_t(value >> (56 - i * 8));
}
}  // namespace

Bytes make_uuid() {
    Bytes bytes(16);
    sqlite3_randomness(16, bytes.data());
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    return bytes;
}
std::string layer_uuid(std::span<const std::uint8_t> bytes) {
    auto result = hex_string(bytes, "0123456789abcdef");
    for (auto at : {22, 18, 14, 10})
        result.insert(at, 1, '-');
    return result;
}
void ClipStore::ok(int result) {
    if (result != SQLITE_OK)
        throw std::runtime_error("clip.writeFailed");
}
void ClipStore::bind(sqlite3_stmt* stmt, int i, std::string_view value) {
    if (value.size() > INT_MAX)
        throw std::length_error("clip.writeFailed");
    ok(sqlite3_bind_text(stmt, i, value.empty() ? "" : value.data(), static_cast<int>(value.size()), SQLITE_STATIC));
}
void ClipStore::bind(sqlite3_stmt* stmt, int i, std::span<const std::uint8_t> value) {
    if (value.size() > INT_MAX)
        throw std::length_error("clip.writeFailed");
    ok(sqlite3_bind_blob(stmt, i, value.data(), static_cast<int>(value.size()), SQLITE_STATIC));
}
void ClipStore::run(const std::string& sql) {
    ok(sqlite3_exec(database_.get(), sql.c_str(), nullptr, nullptr, nullptr));
}
sqlite3_stmt* ClipStore::statement(std::string_view target, std::size_t values) {
    auto found = statements_.find(target);
    if (found == statements_.end()) {
        std::string sql(target);
        if (values) {
            sql = "INSERT INTO " + sql + " VALUES(?";
            for (std::size_t n = 1; n < values; ++n)
                sql += ",?";
            sql += ")";
        }
        sqlite3_stmt* raw{};
        const auto rc = sqlite3_prepare_v2(database_.get(), sql.c_str(), -1, &raw, nullptr);
        Statement stmt(raw, sqlite3_finalize);
        ok(rc);
        found = statements_.emplace(target, std::move(stmt)).first;
    }
    return found->second.get();
}
bool ClipStore::indexed(std::string_view name) const {
    return name != "Project" && (media_ || name != "CanvasItem");
}
bool ClipStore::enabled(std::string_view name) const {
    return media_ || (name != "CanvasItemBinary" && name != "LayerObject");
}
ClipStore::ClipStore(bool media) : media_(media) {
    sqlite3* raw{};
    const auto rc =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    database_.reset(raw);
    ok(rc);
    run("BEGIN;"
        "CREATE TABLE ExternalTableAndColumnName(TableName TEXT,ColumnName TEXT);"
        "CREATE TABLE RemovedExternal(ExternalID BLOB);"
        "CREATE TABLE ExternalChunk(ExternalID BLOB,Offset INTEGER);"
        "CREATE TABLE ElemScheme(_PW_ID INTEGER PRIMARY KEY AUTOINCREMENT,"
        "TableName TEXT,ElemType INTEGER,MaxIndex INTEGER);"
        "CREATE TABLE ParamScheme(_PW_ID INTEGER PRIMARY KEY AUTOINCREMENT,"
        "TableName TEXT,LabelName TEXT,DataType INTEGER,"
        "Flag INTEGER,OwnerType INTEGER,LockType INTEGER,LockSpecified INTEGER,AlternativeLockType INTEGER,"
        "AlternativeLockSpecified INTEGER,LinkTable TEXT);");
    row("ExternalTableAndColumnName", "Offscreen", "BlockData");
    row("ExternalTableAndColumnName", "VectorObjectList", "VectorData");
    row("ExternalTableAndColumnName", "Track", "TrackActionMixer");
    row("ExternalTableAndColumnName", "Track", "TrackActionMixer2");
    if (media_)
        row("ExternalTableAndColumnName", "CanvasItemBinary", "ItemBinaryData");
    constexpr const char* types[] = {"", " INTEGER", " REAL", " TEXT", " BLOB"};
    for (const auto& table : tables) {
        const std::string name = table.name;
        if (!enabled(name))
            continue;
        auto create = "CREATE TABLE " + name + "(_PW_ID INTEGER PRIMARY KEY AUTOINCREMENT";
        if (indexed(name))
            create += ",MainId INTEGER";
        auto column = [&](const Field& field) {
            create += ",";
            create += field.name;
            create += types[field.type];
            // Some legacy canvas defaults have a SQL column but no version
            // descriptor. Declaring them as extensions locks the canvas in CSP.
            if (!field.versioned)
                return;
            row("ParamScheme(TableName,LabelName,DataType,Flag,OwnerType,LockType,LockSpecified,LinkTable)", name,
                field.name, field.wire_type(), field.flags, field.owner, field.lock, field.scope, field.link);
        };
        for (const auto& field : table.fields)
            column(field);
        if (media_ && name == "CanvasItem")
            for (const auto& field : mediaItemFields)
                column(field);
        if (media_ && name == "Layer")
            for (const auto& field : mediaLayerFields)
                column(field);
        run(create + ")");
        if (indexed(name))
            run("CREATE INDEX idx" + name + " ON " + name + "(MainId)");
    }

    out_.raw(ascii("CSFCHUNK"));
    out_.u64(0);
    out_.u64(24);
    out_.raw(ascii("CHNKHead"));
    out_.u64(40);
    out_.u64(256);
    out_.u64(0);
    out_.u64(16);
    out_.raw(make_uuid());
}
// Native saves operate on a private in-memory copy of the document's
// tables. Do not execute statements supplied by the file or let a trigger
// turn a layer change into an update to another part of the document.
ClipStore::ClipStore(std::span<const std::uint8_t> source, const Chunks& file) : original_(source) {
    if (source.size() < 96 || std::memcmp(source.data() + 24, "CHNKHead", 8) ||
        Reader(source.subspan(32)).u64() != 40 || Reader(source.subspan(8)).u64() != source.size())
        throw std::invalid_argument("clip.saveCopy");
    sqlite3* raw{};
    auto rc =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    database_.reset(raw);
    ok(rc);
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    ok(sqlite3_db_config(raw, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr));
#endif
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    ok(sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr));
#endif
    auto size = file.sql.size();
    auto* owned = static_cast<unsigned char*>(sqlite3_malloc64(size));
    if (!owned)
        throw std::bad_alloc();
    std::copy(file.sql.begin(), file.sql.end(), owned);
    ok(sqlite3_deserialize(raw, "main", owned, size, size,
                           SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE));
    int triggers_enabled = 1;
    const bool triggers_disabled =
        sqlite3_db_config(raw, SQLITE_DBCONFIG_ENABLE_TRIGGER, 0, &triggers_enabled) == SQLITE_OK && !triggers_enabled;
    ok(sqlite3_set_authorizer(
        raw,
        [](void* instance, int action, const char* target, const char* column, const char* schema, const char* origin) {
            if (origin)
                return SQLITE_DENY;
            if (action == SQLITE_SELECT || action == SQLITE_TRANSACTION)
                return SQLITE_OK;
            if (static_cast<ClipStore*>(instance)->schema_change_) {
                // The compact, empty CanvasItem placeholder contains only
                // INTEGER PRIMARY KEY. SQLite reports a table-read with an
                // empty column and no database name for that existence check.
                if (action == SQLITE_READ && !schema && target && std::string_view(target) == "CanvasItem" && column &&
                    !*column)
                    return SQLITE_OK;
                if (action == SQLITE_ALTER_TABLE || action == SQLITE_CREATE_TABLE || action == SQLITE_CREATE_INDEX ||
                    action == SQLITE_REINDEX)
                    return SQLITE_OK;
                if (target && std::string_view(target) == "sqlite_master" &&
                    (action == SQLITE_UPDATE || action == SQLITE_INSERT))
                    return SQLITE_OK;
                if (action == SQLITE_FUNCTION && column) {
                    const std::string_view name = column;
                    if (name == "printf" || name == "substr" || name == "length")
                        return SQLITE_OK;
                }
            }
            if (!target || !schema || std::string_view(schema) != "main")
                return SQLITE_DENY;
            const std::string_view name = target;
            if (action == SQLITE_READ && (name == "sqlite_master" || name == "BrushPatternImage"))
                return SQLITE_OK;
            if (action != SQLITE_READ && action != SQLITE_UPDATE && action != SQLITE_INSERT && action != SQLITE_DELETE)
                return SQLITE_DENY;
            if (name == "ExternalChunk" || name == "ElemScheme" || name == "ParamScheme" ||
                name == "ExternalTableAndColumnName")
                return SQLITE_OK;
            for (auto& t : tables)
                if (name == t.name)
                    return SQLITE_OK;
            return SQLITE_DENY;
        },
        this));
    Query schema_rows(raw, "SELECT name,type,tbl_name,sql FROM sqlite_master");
    while (schema_rows.step()) {
        auto kind = schema_rows.text("type");
        if (kind == "trigger" && triggers_disabled && resource_trigger(schema_rows))
            continue;
        if (kind == "table")
            known_tables_.insert(schema_rows.text("name"));
        if ((kind != "table" && kind != "index") ||
            (kind == "table" && !schema_rows.text("sql").starts_with("CREATE TABLE ")))
            throw CopyRequired();
    }
    run("BEGIN");
    // Most saves replace only a handful of chunks. Reserve space for the
    // native archive once rather than reallocating and copying embedded media.
    const auto pad = std::min<std::size_t>(source.size() / 16, 4u << 20);
    if (source.size() <= out_.data.max_size() - pad)
        out_.data.reserve(source.size() + pad);
    out_.raw(source.first(80));
}
// CSP omits unused tables and optional columns until the first matching
// object is created. Use only our own fixed column definitions.
void ClipStore::ensure(std::string_view name, std::initializer_list<std::string_view> columns) {
    if (!editing() || (known_tables_.contains(name) && columns.size() == 0))
        return;
    auto table = std::ranges::find_if(tables, [&](const auto& t) { return name == t.name; });
    if (table == std::end(tables) || (name == "Project" && !known_tables_.contains(name)))
        throw std::logic_error("clip.invalidDocument");
    const auto owner = std::string(table->name);
    constexpr const char* types[] = {"", " INTEGER", " REAL", " TEXT", " BLOB"};
    struct Guard {
        bool& active;
        ~Guard() { active = false; }
    } guard{schema_change_};
    schema_change_ = true;
    auto declare = [&](const Field& field) {
        if (!field.versioned)
            return;
        Query field_list(db(), "SELECT TableName,LabelName FROM ParamScheme");
        while (field_list.step())
            if (field_list.text("TableName") == owner && field_list.text("LabelName") == field.name)
                return;
        row("ParamScheme(TableName,LabelName,DataType,Flag,OwnerType,LockType,LockSpecified,LinkTable)", owner,
            field.name, field.wire_type(), field.flags, field.owner, field.lock, field.scope, field.link);
    };
    if (!known_tables_.contains(owner)) {
        auto create = "CREATE TABLE " + owner + "(_PW_ID INTEGER PRIMARY KEY AUTOINCREMENT,MainId INTEGER";
        for (const auto& field : table->fields) {
            create += "," + std::string(field.name) + types[field.type];
            declare(field);
        }
        run(create + ")");
        run("CREATE INDEX idx" + owner + " ON " + owner + "(MainId)");
        known_tables_.insert(owner);
        // A document without footage can omit both the data table and
        // its element descriptor. Register only a table we just created.
        bool registered = false;
        Query elements(db(), "SELECT TableName FROM ElemScheme");
        while (elements.step())
            registered |= elements.text("TableName") == owner;
        if (!registered)
            row("ElemScheme(TableName,ElemType,MaxIndex)", owner, table->kind, 0);
    }
    auto link = [&](std::string_view field) {
        Query links(db(), "SELECT TableName,ColumnName FROM ExternalTableAndColumnName");
        while (links.step())
            if (links.text("TableName") == owner && links.text("ColumnName") == field)
                return;
        row("ExternalTableAndColumnName", owner, field);
    };
    if (owner == "CanvasItemBinary")
        link("ItemBinaryData");
    if (owner == "Track") {
        link("TrackActionMixer");
        link("TrackActionMixer2");
    }
    if (owner == "CanvasItem") {
        Query item(db(), "SELECT * FROM CanvasItem LIMIT 1");
        if (item.index("MainId") < 0) {
            if (item.step())
                throw std::invalid_argument("clip.saveCopy");
            run("ALTER TABLE CanvasItem ADD COLUMN MainId INTEGER");
        }
    }
    for (auto field_name : columns) {
        auto find = [&](std::span<const Field> fields) -> const Field* {
            for (const auto& f : fields)
                if (field_name == f.name)
                    return &f;
            return nullptr;
        };
        auto field = find(table->fields);
        if (!field && name == "Layer")
            field = find(mediaLayerFields);
        if (!field && name == "CanvasItem")
            field = find(mediaItemFields);
        if (!field)
            throw std::logic_error("clip.invalidDocument");
        Query check(db(), ("SELECT * FROM " + owner + " LIMIT 0").c_str());
        if (check.index(field_name) < 0) {
            run("ALTER TABLE " + owner + " ADD COLUMN " + field->name + types[field->type]);
            declare(*field);
        }
    }
}
Id ClipStore::allocate(std::string_view name) {
    auto [it, fresh] = allocated_.try_emplace(std::string(name), 0);
    auto& last = it->second;
    if (fresh) {
        auto table = std::ranges::find_if(tables, [&](auto& row) { return name == row.name; });
        if (table == std::end(tables))
            throw std::logic_error("clip.invalidDocument");
        ensure(name);
        const std::string prefix = "SELECT MainId FROM " + it->first;
        Query q(db(), (prefix + " ORDER BY MainId DESC LIMIT 1").c_str());
        if (q.step())
            last = q.integer("MainId");
        Query records(db(), "SELECT TableName,MaxIndex FROM ElemScheme");
        bool seen = false;
        while (records.step())
            if (records.text("TableName") == name) {
                if (seen)
                    throw std::invalid_argument("clip.saveCopy");
                seen = true;
                last = std::max(last, records.integer("MaxIndex"));
            }
        if (!seen && editing())
            throw std::invalid_argument("clip.saveCopy");
    }
    if (last < 0 || last >= INT_MAX)
        throw std::invalid_argument("clip.saveCopy");
    return ++last;
}
void ClipStore::replace_external(std::string_view key, std::span<const std::uint8_t> bytes) {
    if (key.size() != 40 || !key.starts_with("extrnlid") || !replaced_.emplace(key).second)
        throw std::invalid_argument("clip.saveCopy");
    if (change("DELETE FROM ExternalChunk WHERE CAST(ExternalID AS TEXT)=?", key) > 1)
        throw std::invalid_argument("clip.saveCopy");
    if (bytes.empty())
        return;
    row("ExternalChunk", key, out_.data.size());
    out_.raw(ascii("CHNKExta"));
    out_.u64(16 + key.size() + bytes.size());
    out_.u64(key.size());
    out_.raw(ascii(key));
    out_.u64(bytes.size());
    out_.raw(bytes);
}
void ClipStore::retain_chunks() {
    // Locate original table rows by their original offsets. A write can
    // replace an existing resource, or populate an empty CSP cache for
    // the first time. Extra chunks without a table row are still retained.
    std::map<std::size_t, std::pair<Id, std::string>> offsets;
    // Indexed external data belongs to native CSP fields. Keep unknown
    // schemas intact rather than guessing the lifetime of their resources.
    std::set<std::string, std::less<>> used;
    bool complete = has_table("ExternalTableAndColumnName");
    if (complete) {
        Query links(db(), "SELECT TableName,ColumnName FROM ExternalTableAndColumnName");
        while (links.step()) {
            const auto table = links.text("TableName"), field = links.text("ColumnName");
            if (!has_table(table))
                continue;
            complete &=
                std::ranges::any_of(external_fields, [&](auto r) { return r.first == table && r.second == field; });
        }
        for (auto [table, field] : external_fields) {
            if (!complete || !has_table(table))
                continue;
            Query columns(db(), ("SELECT * FROM " + std::string(table) + " LIMIT 0").c_str());
            if (columns.index(field) < 0)
                continue;
            Query ids(db(), ("SELECT " + std::string(field) + " FROM " + std::string(table)).c_str());
            while (ids.step()) {
                auto key = ids.text(field);
                if (key.size() == 40 && key.starts_with("extrnlid"))
                    used.insert(std::move(key));
            }
        }
    }
    {
        Query rows(db(), "SELECT rowid AS OriginalRow,ExternalID,Offset FROM ExternalChunk");
        while (rows.step()) {
            const auto name = rows.text("ExternalID");
            const auto pos = rows.integer("Offset");
            if (replaced_.contains(name))
                continue;
            if (pos < 80 || std::uint64_t(pos) >= original_.size() ||
                !offsets.emplace(pos, std::pair{rows.integer("OriginalRow"), name}).second)
                throw std::invalid_argument("clip.saveCopy");
        }
    }
    Reader in(original_);
    in.take(80);
    bool sql = false, foot = false;
    while (in.remaining()) {
        const auto pos = in.offset();
        auto type = in.take(8);
        auto size = in.u64();
        if (size > in.remaining())
            throw std::invalid_argument("clip.saveCopy");
        auto payload = in.take(std::size_t(size));
        auto tag = std::string_view(reinterpret_cast<const char*>(type.data()), type.size());
        if (tag == "CHNKSQLi") {
            if (sql)
                throw std::invalid_argument("clip.saveCopy");
            sql = true;
            continue;
        }
        if (tag == "CHNKFoot") {
            if (in.remaining() || size)
                throw std::invalid_argument("clip.saveCopy");
            foot = true;
            continue;
        }
        auto row = offsets.extract(pos);
        if (tag == "CHNKExta") {
            Reader p(payload);
            const auto n = p.u64();
            if (n > p.remaining())
                throw std::invalid_argument("clip.saveCopy");
            const auto id = p.take(std::size_t(n));
            const std::string_view name(reinterpret_cast<const char*>(id.data()), id.size());
            if (replaced_.contains(name))
                continue;
            if (row && row.mapped().second != name)
                throw std::invalid_argument("clip.saveCopy");
            if (row && complete && name.size() == 40 && name.starts_with("extrnlid") && !used.contains(name)) {
                change("DELETE FROM ExternalChunk WHERE rowid=?", row.mapped().first);
                continue;
            }
        }
        if (row && pos != out_.data.size() &&
            change("UPDATE ExternalChunk SET Offset=? WHERE rowid=?", out_.data.size(), row.mapped().first) != 1)
            throw std::invalid_argument("clip.saveCopy");
        out_.raw(original_.subspan(pos, in.offset() - pos));
    }
    if (!sql || !foot || !offsets.empty())
        throw std::invalid_argument("clip.saveCopy");
}

Bytes ClipStore::external(std::span<const std::uint8_t> bytes) {
    const auto name = "extrnlid" + hex_string(make_uuid(), "0123456789ABCDEF");
    auto key = ascii(name);
    if (!original_.empty()) {
        if (!bytes.empty())
            replace_external(name, bytes);
        return key;
    }
    // CSP regenerates lower-resolution caches with an id but no stored chunk.
    if (!bytes.empty()) {
        row("ExternalChunk", name, out_.data.size());
        out_.raw(ascii("CHNKExta"));
        out_.u64(16 + key.size() + bytes.size());
        out_.u64(key.size());
        out_.raw(key);
        out_.u64(bytes.size());
        out_.raw(bytes);
    }
    return key;
}
Bytes ClipStore::finish() {
    if (!original_.empty())
        retain_chunks();
    if (original_.empty())
        for (const auto& table : tables) {
            const std::string name = table.name;
            if (!enabled(name))
                continue;
            std::string last = indexed(name) ? "COALESCE(MAX(MainId),0)" : "COUNT(*)";
            run("INSERT INTO ElemScheme(TableName,ElemType,MaxIndex) SELECT '" + name + "'," +
                std::to_string(table.kind) + "," + last + " FROM " + name);
        }
    for (auto& [name, last] : allocated_)
        if (change("UPDATE ElemScheme SET MaxIndex=? WHERE TableName=?", last, name) != 1)
            throw std::runtime_error("clip.writeFailed");
    statements_.clear();
    run("COMMIT");
    sqlite3_int64 size{};
    std::unique_ptr<unsigned char, decltype(&sqlite3_free)> data(sqlite3_serialize(database_.get(), "main", &size, 0),
                                                                 sqlite3_free);
    if (!data || size < 100)
        throw std::runtime_error("clip.writeFailed");
    patch_size(out_, 48, out_.data.size());
    out_.raw(ascii("CHNKSQLi"));
    out_.u64(size);
    out_.raw({data.get(), std::size_t(size)});
    out_.raw(ascii("CHNKFoot"));
    out_.u64(0);
    patch_size(out_, 8, out_.data.size());
    return std::move(out_.data);
}
}  // namespace retas::studio::media::clip_detail
