#pragma once
#include "clip_source.hpp"
#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace retas::studio::media::clip_detail {
Bytes make_uuid();
std::string layer_uuid(std::span<const std::uint8_t>);

class ClipStore {
    Db database_{nullptr, sqlite3_close};
    using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;
    std::map<std::string, Statement, std::less<>> statements_;
    Writer out_;
    bool media_{}, schema_change_{};
    std::set<std::string, std::less<>> known_tables_;
    std::span<const std::uint8_t> original_;
    std::set<std::string, std::less<>> replaced_;
    std::map<std::string, Id, std::less<>> allocated_;
    void retain_chunks();
    bool indexed(std::string_view) const;
    bool enabled(std::string_view) const;
    void run(const std::string&);
    static void ok(int result);
    static void bind(sqlite3_stmt* s, int i, std::integral auto x) { ok(sqlite3_bind_int64(s, i, sqlite3_int64(x))); }
    static void bind(sqlite3_stmt* s, int i, double x) { ok(sqlite3_bind_double(s, i, x)); }
    static void bind(sqlite3_stmt*, int, std::string_view);
    static void bind(sqlite3_stmt*, int, std::span<const std::uint8_t>);
    sqlite3_stmt* statement(std::string_view, std::size_t);

public:
    explicit ClipStore(bool media = false);
    ClipStore(std::span<const std::uint8_t> original, const Chunks&);
    sqlite3* db() const { return database_.get(); }
    bool editing() const { return !original_.empty(); }
    bool has_table(std::string_view name) const { return known_tables_.contains(name); }
    void ensure(std::string_view table, std::initializer_list<std::string_view> columns = {});
    Id allocate(std::string_view table);
    void replace_external(std::string_view key, std::span<const std::uint8_t> bytes);
    // SQL identifiers are fixed by the caller. File content only reaches
    // bound values. All inputs are consumed before row() returns.
    template <class... T> void row(std::string_view target, const T&... values) {
        execute(statement(target, sizeof...(values)), values...);
    }
    template <class... T> int change(std::string_view sql, const T&... values) {
        execute(statement(sql, 0), values...);
        return sqlite3_changes(db());
    }
    Bytes external(std::span<const std::uint8_t> bytes = {});
    Bytes finish();

private:
    template <class... T> void execute(sqlite3_stmt* stmt, const T&... values) {
        struct Reset {
            sqlite3_stmt* stmt;
            ~Reset() {
                sqlite3_reset(stmt);
                sqlite3_clear_bindings(stmt);
            }
        } reset{stmt};
        int i = 0;
        (bind(stmt, ++i, values), ...);
        if (sqlite3_step(stmt) != SQLITE_DONE)
            throw std::runtime_error("clip.writeFailed");
    }
};
}  // namespace retas::studio::media::clip_detail
