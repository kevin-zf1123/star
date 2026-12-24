#include "recording_store.hpp"
#include "../paths.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/studio/production.hpp"
#include <memory>
#include <string>
#include <vector>
#include <fstream>
#include <utility>
#include <cstdio>
#if defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <algorithm>
#include <deque>
#include <limits>
#include <map>
#include <stdexcept>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif

namespace retas::studio::recording {
namespace {
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("record.io");
}
class Db {
    struct Close {
        void operator()(sqlite3* db) const { sqlite3_close(db); }
    };
    std::unique_ptr<sqlite3, Close> db_;

public:
    explicit Db(const fs::path& file, bool reader = false) {
        sqlite3* raw = nullptr;
        auto rc = sqlite3_open_v2(utf8(file).c_str(), &raw,
                                  reader ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        db_.reset(raw);
        check(rc == SQLITE_OK);
        sqlite3_busy_timeout(raw, 2500);
    }
    sqlite3* get() const { return db_.get(); }
    void run(const char* sql) { check(sqlite3_exec(get(), sql, nullptr, nullptr, nullptr) == SQLITE_OK); }
};
class Transaction {
    Db& db;
    bool open{true};

public:
    explicit Transaction(Db& connection) : db(connection) { db.run("BEGIN IMMEDIATE"); }
    ~Transaction() {
        if (open)
            sqlite3_exec(db.get(), "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        db.run("COMMIT");
        open = false;
    }
};
struct Statement {
    sqlite3_stmt* q{};
    void bind(int i, std::int64_t n) { check(sqlite3_bind_int64(q, i, n) == SQLITE_OK); }
    void bind(int i, std::string_view text) {
        check(text.size() <= INT_MAX &&
              sqlite3_bind_text(q, i, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    void bind(int i, const Bytes& b) {
        check(b.size() <= INT_MAX && sqlite3_bind_blob(q, i, b.empty() ? static_cast<const void*>("") : b.data(),
                                                       static_cast<int>(b.size()), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    template <class... Args> Statement(Db& db, const char* sql, const Args&... args) {
        check(sqlite3_prepare_v2(db.get(), sql, -1, &q, nullptr) == SQLITE_OK);
        try {
            int i = 0;
            (bind(++i, args), ...);
        } catch (...) {
            sqlite3_finalize(q);
            throw;
        }
    }
    Statement(const Statement&) = delete;
    ~Statement() { sqlite3_finalize(q); }
    bool read() {
        auto rc = sqlite3_step(q);
        check(rc == SQLITE_ROW || rc == SQLITE_DONE);
        return rc == SQLITE_ROW;
    }
    void run() { check(!read()); }
    std::int64_t number(int i) const { return sqlite3_column_int64(q, i); }
    std::string text(int i) const {
        auto* data = sqlite3_column_text(q, i);
        check(data != nullptr);
        return std::string(reinterpret_cast<const char*>(data), sqlite3_column_bytes(q, i));
    }
    Bytes blob(int i) const {
        const int n = sqlite3_column_bytes(q, i);
        if (!n)
            return {};
        auto* p = static_cast<const std::uint8_t*>(sqlite3_column_blob(q, i));
        check(n > 0 && p);
        return {p, p + n};
    }
};
using Sample = media::RecordedSample;
using Index = std::int64_t;
Index modified(const fs::path& file) {
    return fs::last_write_time(file).time_since_epoch().count();
}
struct Segment {
    Index id{};
    fs::path file;
    Index extent{}, stamp{}, count{};
    unsigned w{}, h{};
    Bytes config;
    bool matches() const {
        std::error_code ec;
        return fs::is_regular_file(fs::symlink_status(file, ec)) &&
               fs::file_size(file, ec) == static_cast<std::uint64_t>(extent) && !ec &&
               fs::last_write_time(file, ec).time_since_epoch().count() == stamp && !ec;
    }
};
// A queued export owns the exact files in its snapshot even if an undo
// replaces a segment or the artist clears the recording before export ends.
struct Lease {
    Segment segment;
    bool retired{};
    ~Lease() {
        if (retired && segment.matches()) {
            std::error_code ec;
            fs::remove(segment.file, ec);
        }
    }
};
using Files = std::map<Index, std::shared_ptr<Lease>>;
Segment segment(const Statement& row) {
    check(row.number(5) > 0 && row.number(5) <= 65535 && row.number(6) > 0 && row.number(6) <= 65535 &&
          row.number(2) > 0 && row.number(4) > 0 && row.number(4) <= UINT32_MAX);
    return {row.number(0), path_of(row.text(1)),    row.number(2),           row.number(3),
            row.number(4), unsigned(row.number(5)), unsigned(row.number(6)), row.blob(7)};
}
std::optional<Segment> last_segment(Db& db, Cut cut) {
    Statement q(db, "SELECT id,path,extent,stamp,n,w,h,config FROM segments WHERE cut=? ORDER BY id DESC LIMIT 1", cut);
    if (!q.read())
        return {};
    return segment(q);
}
struct Reader {
    std::ifstream file;
    Index id{};
    Sample read(const Segment& part, Index offset, Index bytes, bool key) {
        check(offset > 0 && bytes > 0 && bytes <= 512 * 1024 * 1024 && offset <= part.extent - bytes);
        if (part.id != id || !file.is_open()) {
            file = std::ifstream(part.file, std::ios::binary);
            id = part.id;
        }
        check(static_cast<bool>(file.seekg(offset)));
        Sample data{part.w, part.h, key, part.config, Bytes(std::size_t(bytes))};
        check(static_cast<bool>(file.read(reinterpret_cast<char*>(data.data.data()), bytes)));
        return data;
    }
};
struct Snapshot {
    Db db;
    Cut cut;
    Files files;
    std::map<Index, Segment> index;
    media::MovieSpec spec;
    bool direct{true};
    Snapshot(const fs::path& path, Cut id) : db(path, true), cut(id) {
        db.run("BEGIN");
        spec.fps = media::recording_rate;
    }
    void add(const std::shared_ptr<Lease>& file, const Segment& part) {
        index.emplace(part.id, part);
        if (!spec.count) {
            spec.width = static_cast<int>(part.w);
            spec.height = static_cast<int>(part.h);
        }
        direct &=
            !part.config.empty() && static_cast<int>(part.w) == spec.width && static_cast<int>(part.h) == spec.height;
        spec.width = std::max(spec.width, static_cast<int>(part.w));
        spec.height = std::max(spec.height, static_cast<int>(part.h));
        spec.count += part.count;
        files.emplace(part.id, file);
    }
    void write(const fs::path& path, std::stop_token stop, std::atomic_size_t& progress, std::atomic_size_t& total) {
        total = spec.count;
        Statement frames(db, "SELECT part,pos,len,parent,id FROM frames WHERE cut=? ORDER BY id", cut);
        Index prev{};
        Reader reader;
        media::export_recording(
            path, spec, direct,
            [&] {
                check(frames.read() && (!frames.number(3) || (prev && frames.number(3) == prev)));
                prev = frames.number(4);
                const auto& part = index.at(frames.number(0));
                auto packet = reader.read(part, frames.number(1), frames.number(2), !frames.number(3));
                ++progress;
                return packet;
            },
            stop);
    }
};
struct Destination {
    fs::path preferred, fallback;
};
Destination destination(Db& db, const fs::path& root, Cut cut) {
    Statement q(db, "SELECT name FROM cuts WHERE id=?", cut);
    check(q.read());
    const auto key = q.text(0);
    Destination out{{}, root / "Local" / std::to_string(cut)};
    if (key.starts_with("file:")) {
        const auto project = path_of(key.substr(5));
        if (project.is_absolute() && project.has_filename() && project.filename() != ".." && project.filename() != ".")
            out.preferred = project.parent_path() / path_of("作画记录") / project.filename();
    }
    return out;
}
fs::path segment_name(Index part, unsigned w, unsigned h, bool hevc) {
    auto number = std::to_string(part);
    if (number.size() < 6)
        number.insert(0, 6 - number.size(), '0');
    return path_of(number + "-" + std::to_string(w) + "x" + std::to_string(h) + "-" +
                   Production::new_id().substr(0, 12) + (hevc ? ".mp4" : ".mov"));
}
void make_folder(const fs::path& path) {
    if (!fs::is_directory(fs::symlink_status(path))) {
        if (fs::exists(fs::symlink_status(path)) || !fs::create_directory(path))
            throw std::runtime_error("record.io");
    }
}
bool prepare_folder(const fs::path& dir) {
    if (dir.empty())
        return false;
    try {
        make_folder(dir.parent_path());
        make_folder(dir);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
// The database is an edit index only. The frame bytes live once, in the
// playable movie. Publish the appended prefix before committing its offsets.
class Output {
    std::ofstream out;
    Segment part;
    Index previous_extent{}, previous_stamp{};
    bool committed{};

public:
    explicit Output(Segment segment)
        : part(std::move(segment)), previous_extent(part.extent), previous_stamp(part.stamp) {
        check(part.matches());
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(part.file, std::ios::binary | std::ios::app);
    }
#ifdef __APPLE__
    // Each sample ends its own fragment. APFS can share the stable prefix
    // with an export in progress while a new suffix is prepared privately.
    static std::unique_ptr<Output> prefix(const Segment& source, Index count, Index extent) {
        check(count > 0 && count < source.count && extent > 0 && extent < source.extent);
        auto copy = source;
        const auto file =
            source.file.parent_path() / segment_name(source.id, source.w, source.h, !source.config.empty());
        if (::clonefile(source.file.c_str(), file.c_str(), CLONE_NOFOLLOW))
            return {};
        try {
            check(source.matches() && fs::is_regular_file(fs::symlink_status(file)));
            fs::resize_file(file, extent);
            copy.file = file;
            copy.count = count;
            copy.extent = extent;
            copy.stamp = modified(file);
            auto out = std::make_unique<Output>(std::move(copy));
            out->previous_extent = 0;
            return out;
        } catch (...) {
            std::error_code ec;
            fs::remove(file, ec);
            throw;
        }
    }
#endif
    Output(const Destination& dirs, Index number, const Sample& first, bool local = false) {
        const auto header = media::recording_header(first);
        auto create = [&](const fs::path& dir) {
            if (!prepare_folder(dir))
                return false;
            auto path = dir / segment_name(number, first.width, first.height, first.hevc());
            try {
                storage_detail::write_new_checked(path, header, {});
            } catch (const std::exception&) {
                return false;
            }
            part = {number, path,        Index(header.size()), modified(path),
                    0,      first.width, first.height,         first.configuration};
            return true;
        };
        check((!local && create(dirs.preferred)) || create(dirs.fallback));
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(part.file, std::ios::binary | std::ios::app);
    }
    ~Output() {
        if (committed)
            return;
        out.exceptions(std::ios::goodbit);
        out.close();
        std::error_code ec;
        // Restore only a completed append that still belongs to us. A file
        // edited or replaced by another application must never be truncated.
        if (!part.matches())
            return;
        if (previous_extent) {
            if (part.extent == previous_extent)
                return;
            fs::resize_file(part.file, previous_extent, ec);
            if (!ec)
                fs::last_write_time(part.file, fs::file_time_type{fs::file_time_type::duration(previous_stamp)}, ec);
        } else {
            fs::remove(part.file, ec);
        }
    }
    Index append(const Sample& packet) {
        check(packet.width == part.w && packet.height == part.h && packet.configuration == part.config &&
              part.count < UINT32_MAX);
        const auto header = media::recording_fragment(packet, static_cast<std::uint32_t>(part.count));
        out.write(reinterpret_cast<const char*>(header.data()), std::streamsize(header.size()));
        const auto start = part.extent + Index(header.size());
        out.write(reinterpret_cast<const char*>(packet.data.data()), std::streamsize(packet.data.size()));
        part.extent = start + Index(packet.data.size());
        ++part.count;
        return start;
    }
    const Segment& finish() {
        out.close();
        check(static_cast<std::uint64_t>(part.extent) == fs::file_size(part.file));
        part.stamp = modified(part.file);
        return part;
    }
    void commit() { committed = true; }
};
void update_segment(Db& db, Cut cut, const Segment& part) {
    Statement(db, "UPDATE segments SET path=?,extent=?,stamp=?,n=? WHERE id=? AND cut=?",
              std::string_view(utf8(part.file)), part.extent, part.stamp, part.count, part.id, cut)
        .run();
}
}  // namespace

struct Store::Impl {
    fs::path path;
    Db db;
    struct Cached {
        Index seq{};
        Step event;
        std::weak_ptr<const spiderui::Image> image;
    };
    std::deque<Cached> recent;
    std::map<fs::path, std::weak_ptr<Lease>> leases;
    std::unique_ptr<media::RecordingEncoder> encoder;
    Cut current{};
    Index last{};
    unsigned width{}, height{};
    explicit Impl(const fs::path& file) : path(file), db(file) {
        db.run("PRAGMA auto_vacuum=FULL; PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;"
               "CREATE TABLE IF NOT EXISTS cuts(id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE,"
               "enabled INTEGER NOT NULL DEFAULT 0, keep INTEGER NOT NULL DEFAULT 1);"
               "CREATE TABLE IF NOT EXISTS segments(id INTEGER PRIMARY KEY AUTOINCREMENT,"
               "cut INTEGER NOT NULL REFERENCES cuts(id),"
               "path TEXT NOT NULL,extent INTEGER NOT NULL,stamp INTEGER NOT NULL,n INTEGER NOT NULL,"
               "w INTEGER NOT NULL,h INTEGER NOT NULL,config BLOB NOT NULL);"
               "CREATE TABLE IF NOT EXISTS frames(id INTEGER PRIMARY KEY AUTOINCREMENT,"
               "cut INTEGER NOT NULL REFERENCES cuts(id),"
               "owner TEXT NOT NULL,rev INTEGER NOT NULL,gen INTEGER NOT NULL,parent INTEGER NOT NULL,"
               "live INTEGER NOT NULL DEFAULT 1,part INTEGER NOT NULL REFERENCES segments(id),"
               "pos INTEGER NOT NULL,len INTEGER NOT NULL);"
               "CREATE INDEX IF NOT EXISTS playback ON frames(cut,id);"
               "CREATE INDEX IF NOT EXISTS parts ON segments(cut,id);"
               "CREATE INDEX IF NOT EXISTS packets ON frames(part,id);"
               "CREATE INDEX IF NOT EXISTS history ON frames(cut,owner,live,rev);");
    }
    void release() {
        encoder.reset();
        last = current = 0;
    }
    std::shared_ptr<Lease> lease(const Segment& part) {
        auto& weak = leases[part.file];
        auto token = weak.lock();
        if (!token) {
            token = std::make_shared<Lease>();
            token->segment = part;
            weak = token;
        }
        return token;
    }
    void retire(const Segment& part) {
        auto token = lease(part);
        token->segment = part;
        token->retired = true;
        leases.erase(part.file);
    }
    std::vector<Segment> parts(Cut cut) {
        Statement rows(db, "SELECT id,path,extent,stamp,n,w,h,config FROM segments WHERE cut=? ORDER BY id", cut);
        std::vector<Segment> result;
        while (rows.read())
            result.push_back(segment(rows));
        return result;
    }
    // Reconstruct only an orphaned dependency chain. The preview lookup is
    // version-specific, including after undo followed by a new branch.
    spiderui::Picture recover(const Segment& part, Index id, std::string_view owner, Index generation) {
        for (const auto& cached : recent)
            if (cached.seq == id && cached.event.owner == owner &&
                cached.event.key.generation == static_cast<std::uint64_t>(generation))
                if (auto image = cached.image.lock())
                    return image;
        Statement q(db,
                    "SELECT pos,len,parent FROM frames WHERE part=? AND id BETWEEN "
                    "(SELECT max(id) FROM frames WHERE part=? AND id<=? AND parent=0) AND ? ORDER BY id",
                    part.id, part.id, id, id);
        Reader reader;
        auto decoder = media::recording_decoder(!part.config.empty());
        spiderui::Picture image;
        while (q.read())
            image = decoder->decode(reader.read(part, q.number(0), q.number(1), !q.number(2)));
        check(static_cast<bool>(image));
        return image;
    }
};
Store::Store(const fs::path& file) {
    if (!file.parent_path().empty())
        fs::create_directories(file.parent_path());
    impl_ = std::make_unique<Impl>(file);
}
Store::~Store() = default;
Cut Store::find(std::string_view name, bool create) {
    auto& db = impl_->db;
    if (create)
        Statement(db, "INSERT OR IGNORE INTO cuts(name) VALUES(?)", name).run();
    Statement query(db, "SELECT id FROM cuts WHERE name=?", name);
    return query.read() ? query.number(0) : 0;
}
Status Store::status(Cut cut) {
    if (!cut)
        return {};
    Statement q(impl_->db,
                "SELECT enabled,keep,(SELECT coalesce(sum(n),0) FROM segments WHERE cut=?) FROM cuts WHERE id=?", cut,
                cut);
    check(q.read());
    return {{static_cast<bool>(q.number(0)), static_cast<bool>(q.number(1))}, static_cast<std::size_t>(q.number(2))};
}
void Store::configure(Cut cut, Options o) {
    Statement(impl_->db, "UPDATE cuts SET enabled=?,keep=? WHERE id=?", o.enabled, o.keep_undone, cut).run();
    if (!o.enabled && impl_->current == cut)
        release_encoder();
}
Cut Store::relocate(Cut cut, std::string_view name, bool first_save) {
    if (!cut)
        return find(name);
    auto& s = *impl_;
    Transaction write(s.db);
    auto target = find(name);
    if (target)
        return target;
    if (!first_save) {
        auto id = find(name, true);
        configure(id, status(cut).options);
        write.commit();
        return id;
    }
    Statement(s.db, "UPDATE cuts SET name=? WHERE id=?", name, cut).run();
    const auto where = destination(s.db, s.path.parent_path(), cut);
    std::vector<Segment> moved;
    if (prepare_folder(where.preferred)) {
        for (const auto& old : s.parts(cut)) {
            if (!old.matches())
                continue;
            auto part = old;
            part.file = where.preferred / old.file.filename();
            std::error_code ec;
            if (!fs::copy_file(old.file, part.file, fs::copy_options::none, ec))
                continue;
            part.stamp = modified(part.file);
            check(part.matches());
            update_segment(s.db, cut, part);
            moved.push_back(old);
        }
    }
    write.commit();
    for (const auto& old : moved)
        s.retire(old);
    return cut;
}
void Store::append(Cut cut, const Step& event, spiderui::Picture picture) {
    auto& s = *impl_;
    check(cut && picture && !event.owner.empty());
    const auto w = picture->width, h = picture->height;
    if (!s.encoder || cut != s.current || w != s.width || h != s.height) {
        s.release();
        s.encoder = media::recording_encoder(w, h);
        s.current = cut;
        s.width = w;
        s.height = h;
    }
    try {
        bool force = event.force_key || !s.last;
        if (!force) {
            Statement last(s.db, "SELECT id,owner FROM frames WHERE cut=? ORDER BY id DESC LIMIT 1", cut);
            force = !last.read() || last.number(0) != s.last || last.text(1) != event.owner;
        }
        auto encode = [&](bool key) {
            try {
                return s.encoder->encode(picture, key);
            } catch (const std::runtime_error&) {
                // The platform can reject the first buffer of a new size.
                s.encoder = media::recording_encoder(w, h, false);
                return s.encoder->encode(picture, true);
            }
        };
        auto packet = encode(force);
        check(!force || packet.key);
        Transaction write(s.db);
        auto tail = last_segment(s.db, cut);
        if (!packet.key) {
            Statement current(s.db, "SELECT max(id) FROM frames WHERE cut=?", cut);
            if (!current.read() || current.number(0) != s.last)
                packet = encode(true);
        }
        std::unique_ptr<Output> output;
        Index start{};
        bool fallback{};
        if (tail && tail->matches() && tail->w == w && tail->h == h && tail->config == packet.configuration) {
            try {
                output = std::make_unique<Output>(*tail);
                start = output->append(packet);
                update_segment(s.db, cut, output->finish());
            } catch (const std::ios_base::failure&) {
                output.reset();
                fallback = true;
            }
        }
        if (!output) {
            if (!packet.key)
                packet = encode(true);
            const auto dirs = destination(s.db, s.path.parent_path(), cut);
            Statement(s.db, "INSERT INTO segments(cut,path,extent,stamp,n,w,h,config) VALUES(?,'',0,0,0,?,?,?)", cut, w,
                      h, packet.configuration)
                .run();
            auto part = sqlite3_last_insert_rowid(s.db.get());
            output = std::make_unique<Output>(dirs, part, packet, fallback);
            start = output->append(packet);
            const auto& next = output->finish();
            update_segment(s.db, cut, next);
            tail = next;
        }
        Statement(s.db, "INSERT INTO frames(cut,owner,rev,gen,parent,part,pos,len) VALUES(?,?,?,?,?,?,?,?)", cut,
                  std::string_view(event.owner), event.revision, event.key.generation, packet.key ? 0 : s.last,
                  tail->id, start, packet.data.size())
            .run();
        s.last = sqlite3_last_insert_rowid(s.db.get());
        s.recent.push_back({s.last, event, picture});
        if (s.recent.size() > 64)
            s.recent.pop_front();
        write.commit();
        output->commit();
    } catch (...) {
        s.release();
        throw;
    }
}
std::size_t Store::undo(Cut cut, std::string_view owner, std::uint64_t revision, bool keep,
                        std::uint64_t display_generation) {
    auto& s = *impl_;
    Transaction write(s.db);
    if (keep) {
        // Previously retained history must not be removed by a later undo
        // on a different branch.
        Statement(s.db,
                  "UPDATE frames SET live=0 WHERE cut=? AND owner=? AND live=1 AND "
                  "(CASE WHEN ?=0 THEN rev>? ELSE gen=? END)",
                  cut, owner, display_generation, revision, display_generation)
            .run();
        write.commit();
        return 0;
    }
    std::vector<Segment> affected;
    {
        Statement q(s.db,
                    "SELECT id,path,extent,stamp,n,w,h,config FROM segments WHERE cut=? AND id IN "
                    "(SELECT part FROM frames WHERE cut=? AND owner=? AND live=1 AND "
                    "(CASE WHEN ?=0 THEN rev>? ELSE gen=? END)) ORDER BY id",
                    cut, cut, owner, display_generation, revision, display_generation);
        while (q.read())
            affected.push_back(segment(q));
    }
    if (affected.empty())
        return 0;
    // Stage new fragments while the original byte ranges are still readable.
    // A cancelled/failed splice cannot lose any part of the published movie.
    struct Position {
        Index id, pos, len, parent;
    };
    const auto dirs = destination(s.db, s.path.parent_path(), cut);
    std::vector<std::unique_ptr<Output>> outputs;
    std::vector<Index> empty;
    bool reset = false;
    for (const auto& part : affected) {
        check(part.matches());
        std::vector<Position> positions;
        std::unique_ptr<Output> out;
        std::unique_ptr<media::RecordingEncoder> replacement;
        Reader reader;
        Index prev{};
#ifdef __APPLE__
        Statement prefix(s.db,
                         "SELECT count(*),max(pos+len),max(id) FROM frames WHERE part=? AND id < "
                         "(SELECT min(id) FROM frames WHERE part=? AND owner=? AND live=1 AND "
                         "(CASE WHEN ?=0 THEN rev>? ELSE gen=? END))",
                         part.id, part.id, owner, display_generation, revision, display_generation);
        if (prefix.read() && prefix.number(0)) {
            out = Output::prefix(part, prefix.number(0), prefix.number(1));
            if (out)
                prev = prefix.number(2);
        }
#endif
        Statement rows(s.db,
                       "SELECT id,pos,len,parent,owner,gen FROM frames WHERE part=? AND id>? AND "
                       "NOT(owner=? AND live=1 AND (CASE WHEN ?=0 THEN rev>? ELSE gen=? END)) ORDER BY id",
                       part.id, prev, owner, display_generation, revision, display_generation);
        while (rows.read()) {
            const auto id = rows.number(0), parent = rows.number(3);
            if (!parent)
                replacement.reset();
            else if (prev != parent && !replacement)
                replacement = media::recording_encoder(part.w, part.h, !part.config.empty());
            Sample packet;
            if (replacement) {
                auto image = s.recover(part, id, rows.text(4), rows.number(5));
                packet = replacement->encode(std::move(image), parent != prev);
                reset = true;
            } else {
                packet = reader.read(part, rows.number(1), rows.number(2), !parent);
            }
            if (!out)
                out = std::make_unique<Output>(dirs, part.id, packet);
            auto pos = out->append(packet);
            positions.push_back({id, pos, Index(packet.data.size()), packet.key ? 0 : prev});
            prev = id;
        }
        if (out) {
            update_segment(s.db, cut, out->finish());
            for (auto& p : positions)
                Statement(s.db, "UPDATE frames SET pos=?,len=?,parent=? WHERE id=?", p.pos, p.len, p.parent, p.id)
                    .run();
            outputs.push_back(std::move(out));
        } else {
            empty.push_back(part.id);
        }
    }
    Statement(s.db,
              "DELETE FROM frames WHERE cut=? AND owner=? AND live=1 AND "
              "(CASE WHEN ?=0 THEN rev>? ELSE gen=? END)",
              cut, owner, display_generation, revision, display_generation)
        .run();
    const auto removed = sqlite3_changes(s.db.get());
    for (auto id : empty)
        Statement(s.db, "DELETE FROM segments WHERE id=?", id).run();
    write.commit();
    for (auto& file : outputs)
        file->commit();
    for (const auto& old : affected)
        s.retire(old);
    if (s.current == cut) {
        Statement tail(s.db, "SELECT max(id) FROM frames WHERE cut=?", cut);
        if (reset || !tail.read() || tail.number(0) != s.last)
            s.release();
    }
    return std::size_t(removed);
}
void Store::clear(Cut cut) {
    auto& s = *impl_;
    Transaction write(s.db);
    auto parts = s.parts(cut);
    Statement(s.db, "DELETE FROM frames WHERE cut=?", cut).run();
    Statement(s.db, "DELETE FROM segments WHERE cut=?", cut).run();
    write.commit();
    for (const auto& part : parts)
        s.retire(part);
    if (s.current == cut)
        s.release();
    s.recent.clear();
}
void Store::release_encoder() {
    impl_->release();
}
std::vector<Entry> Store::entries(Cut cut) {
    Statement q(impl_->db, "SELECT id,parent,rev,gen,owner FROM frames WHERE cut=? ORDER BY id", cut);
    std::vector<Entry> result;
    while (q.read())
        result.push_back({q.number(0), q.number(1), static_cast<std::uint64_t>(q.number(2)),
                          static_cast<std::uint64_t>(q.number(3)), q.text(4)});
    return result;
}
media::RecordingExport Store::snapshot(Cut cut, media::MovieOutput options) {
    auto snap = std::make_shared<Snapshot>(impl_->path, cut);
    snap->spec.output = options;
    Statement rows(snap->db, "SELECT id,path,extent,stamp,n,w,h,config FROM segments WHERE cut=? ORDER BY id", cut);
    while (rows.read()) {
        auto part = segment(rows);
        if (!part.matches())
            throw std::runtime_error("record.missing");
        snap->add(impl_->lease(part), part);
    }
    if (!snap->spec.count)
        throw std::runtime_error("record.empty");
    return [snap](const fs::path& file, std::stop_token stop, std::atomic_size_t& frames, std::atomic_size_t& total) {
        snap->write(file, stop, frames, total);
    };
}
}  // namespace retas::studio::recording
