#include "library/parts_database_internal.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/csv.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#if defined(LIXTEEN_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::db_detail;

namespace
{
bool ParseStrictKiCadSubUnitDb(std::string_view subName, int& outUnit)
{
    const std::size_t u2 = subName.rfind('_');
    if (u2 == std::string_view::npos || u2 == 0 || u2 + 1 >= subName.size()) return false;
    const std::size_t u1 = subName.rfind('_', u2 - 1);
    if (u1 == std::string_view::npos || u1 == 0 || u2 <= u1 + 1) return false;
    const std::string_view uStr = subName.substr(u1 + 1, u2 - u1 - 1);
    const std::string_view sStr = subName.substr(u2 + 1);
    if (uStr.empty() || uStr.size() > 2 || sStr.empty() || sStr.size() > 1) return false;
    for (unsigned char c : uStr) if (!std::isdigit(c)) return false;
    for (unsigned char c : sStr) if (!std::isdigit(c)) return false;
    const int u = std::atoi(std::string(uStr).c_str());
    const int s = std::atoi(std::string(sStr).c_str());
    if (u < 0 || u > 64 || s < 0 || s > 2) return false;
    outUnit = u;
    return true;
}

std::string InferCategoryFromRefOrLib(std::string_view ref, std::string_view lib_id)
{
    return NormalizePartCategory({}, !lib_id.empty() ? lib_id : ref, ref);
}

std::string SanitizePartIdToken(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')
        {
            out.push_back(static_cast<char>(std::toupper(c)));
        }
        else if (c == ' ' || c == '/' || c == '.' || c == ':')
        {
            if (!out.empty() && out.back() != '_') out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? "CUSTOM" : out;
}

}  // namespace

PartsDatabase::~PartsDatabase()
{
    Close();
}

void PartsDatabase::Close()
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    closeLocked();
}

void PartsDatabase::invalidateReuseCacheLocked() const
{
    std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
    m_reuseCacheDirty = true;
}

void PartsDatabase::closeLocked()
{
#if defined(LIXTEEN_HAS_SQLITE3)
    if (m_sqlite)
    {
        sqlite3_close_v2(static_cast<sqlite3*>(m_sqlite));
        m_sqlite = nullptr;
    }
#endif
    m_open                       = false;
    m_sqliteBacked               = false;
    m_lastGlobalScanTime         = {};
    m_lastGlobalScanRoot.clear();
    m_lastExternalPrettyScanTime = {};
    m_lastExternalPrettyDirs.clear();
    invalidateReuseCacheLocked();
}

bool PartsDatabase::Open(const std::filesystem::path& sqlite_path, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    closeLocked();
    if (sqlite_path.empty())
    {
        if (out_err) *out_err = "数据库路径为空";
        return false;
    }
    std::error_code ec;
    if (sqlite_path.has_parent_path())
    {
        std::filesystem::create_directories(sqlite_path.parent_path(), ec);
    }
    m_dbPath            = sqlite_path;
    m_builtinFootprints = BuiltinFootprintCatalog();

#if defined(LIXTEEN_HAS_SQLITE3)
    if (!openSqliteAndSync(sqlite_path, out_err))
    {
        return false;
    }
    m_sqliteBacked = true;
    m_open         = true;
    invalidateReuseCacheLocked();
    return true;
#else
    m_sqliteBacked = false;
    m_categories.clear();
    m_alternates.clear();
    m_symbols      = BuiltinSymbolCatalog();
    m_footprints   = m_builtinFootprints;
    m_parts        = BuiltinPartsCatalog();
    seedCategoriesIntoMemoryAndDb();
    loadJsonFallback();
    syncPartHeightsFromFootprintsLocked();
    seedPrimaryAlternatesIfEmpty();
    m_open = true;
    invalidateReuseCacheLocked();
    saveJsonFallback();
    return true;
#endif
}

bool PartsDatabase::openSqliteAndSync(const std::filesystem::path& db_path, std::string* out_err)
{
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = nullptr;
    const std::string u8 = PathToUtf8String(db_path);
    const int rc = sqlite3_open_v2(u8.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                                   nullptr);
    if (rc != SQLITE_OK || !db)
    {
        if (out_err)
        {
            *out_err = db ? sqlite3_errmsg(db) : "无法创建 SQLite 封装与器件数据库";
        }
        if (db)
        {
            sqlite3_close_v2(db);
        }
        return false;
    }
    m_sqlite = db;

    const char* kSchemaSql = R"SQL(
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;
CREATE TABLE IF NOT EXISTS meta (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS symbols (
    symbol_id TEXT PRIMARY KEY,
    lib_nick TEXT NOT NULL,
    symbol_name TEXT NOT NULL,
    display_name TEXT NOT NULL,
    category TEXT NOT NULL,
    archetype TEXT NOT NULL,
    reference_prefix TEXT NOT NULL,
    pin_count INTEGER NOT NULL DEFAULT 0,
    unit_count INTEGER NOT NULL DEFAULT 1,
    default_footprint_id TEXT NOT NULL DEFAULT '',
    description TEXT NOT NULL DEFAULT '',
    keywords TEXT NOT NULL DEFAULT '',
    source_kind TEXT NOT NULL DEFAULT 'builtin',
    disk_sym_lib_path TEXT NOT NULL DEFAULT '',
    revision INTEGER NOT NULL DEFAULT 1,
    updated_at_epoch INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_sym_cat ON symbols(category, source_kind);
CREATE TABLE IF NOT EXISTS footprints (
    footprint_id TEXT PRIMARY KEY,
    standard_code TEXT NOT NULL,
    display_name TEXT NOT NULL,
    package_family TEXT NOT NULL,
    mount_type TEXT NOT NULL,
    pin_count INTEGER NOT NULL,
    pitch_mm REAL NOT NULL,
    body_w_mm REAL NOT NULL,
    body_h_mm REAL NOT NULL,
    ipc_density TEXT NOT NULL,
    keywords TEXT NOT NULL,
    description TEXT NOT NULL,
    kicad_fpid TEXT NOT NULL,
    source_kind TEXT NOT NULL,
    disk_mod_path TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS parts (
    part_id TEXT PRIMARY KEY,
    category TEXT NOT NULL,
    title TEXT NOT NULL,
    symbol_lib_id TEXT NOT NULL,
    value TEXT NOT NULL,
    footprint_id TEXT NOT NULL,
    package_code TEXT NOT NULL,
    mpn TEXT NOT NULL,
    manufacturer TEXT NOT NULL,
    lcsc_part TEXT NOT NULL,
    jlcpcb_class TEXT NOT NULL,
    specs TEXT NOT NULL,
    datasheet_url TEXT NOT NULL,
    keywords TEXT NOT NULL,
    is_favorite INTEGER NOT NULL DEFAULT 0,
    is_user_custom INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_fp_mount ON footprints(mount_type, package_family, pin_count);
CREATE INDEX IF NOT EXISTS idx_parts_val_pkg ON parts(category, package_code, value);
CREATE TABLE IF NOT EXISTS part_categories (
    code TEXT PRIMARY KEY,
    parent_code TEXT NOT NULL DEFAULT '',
    display_name TEXT NOT NULL,
    sort_order INTEGER NOT NULL DEFAULT 100,
    is_builtin INTEGER NOT NULL DEFAULT 0,
    sym_lib_nick TEXT NOT NULL DEFAULT '',
    facet_keys_json TEXT NOT NULL DEFAULT ''
);
CREATE TABLE IF NOT EXISTS part_alternates (
    alt_id INTEGER PRIMARY KEY AUTOINCREMENT,
    part_id TEXT NOT NULL,
    manufacturer TEXT NOT NULL DEFAULT '',
    mpn TEXT NOT NULL DEFAULT '',
    lcsc_part TEXT NOT NULL DEFAULT '',
    jlcpcb_class TEXT NOT NULL DEFAULT 'Extended',
    stock INTEGER NOT NULL DEFAULT -1,
    unit_price_cny REAL NOT NULL DEFAULT 0,
    price_tiers_json TEXT NOT NULL DEFAULT '',
    datasheet_url TEXT NOT NULL DEFAULT '',
    purchase_url TEXT NOT NULL DEFAULT '',
    is_primary INTEGER NOT NULL DEFAULT 0,
    updated_at_epoch INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_part_alt_part ON part_alternates(part_id, is_primary);
CREATE TABLE IF NOT EXISTS deleted_builtins (
    kind TEXT NOT NULL,
    item_id TEXT NOT NULL,
    deleted_at INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY(kind, item_id)
);
)SQL";

    char* errMsg = nullptr;
    if (sqlite3_exec(db, kSchemaSql, nullptr, nullptr, &errMsg) != SQLITE_OK)
    {
        if (out_err) *out_err = errMsg ? errMsg : "SQLite schema initialization error";
        if (errMsg) sqlite3_free(errMsg);
        closeLocked();
        return false;
    }

    // Check existing schema_version so warm opens skip all 39 PRAGMA table_info queries!
    std::string curSchemaVer;
    {
        sqlite3_stmt* stVer = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key = 'schema_version';", -1, &stVer, nullptr) == SQLITE_OK)
        {
            if (sqlite3_step(stVer) == SQLITE_ROW)
            {
                const unsigned char* v = sqlite3_column_text(stVer, 0);
                if (v) curSchemaVer = reinterpret_cast<const char*>(v);
            }
            sqlite3_finalize(stVer);
        }
    }

    if (curSchemaVer != "6")
    {
        // Non-destructive schema v2..v5 migrations
        auto ensureColumn = [&](const char* table, const char* col, const char* ddl)
        {
            std::set<std::string> existing;
            sqlite3_stmt*         st = nullptr;
            const std::string     q  = std::string("PRAGMA table_info(") + table + ");";
            if (sqlite3_prepare_v2(db, q.c_str(), -1, &st, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    const unsigned char* nm = sqlite3_column_text(st, 1);
                    if (nm) existing.insert(ToLowerAscii(reinterpret_cast<const char*>(nm)));
                }
                sqlite3_finalize(st);
            }
            if (existing.count(ToLowerAscii(col)) == 0)
            {
                const std::string alter = std::string("ALTER TABLE ") + table + " ADD COLUMN " + col + " " + ddl + ";";
                sqlite3_exec(db, alter.c_str(), nullptr, nullptr, nullptr);
            }
        };
        ensureColumn("symbols", "verify_status", "TEXT NOT NULL DEFAULT 'verified'");
        ensureColumn("symbols", "verified_note", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("footprints", "model_3d_path", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("footprints", "revision", "INTEGER NOT NULL DEFAULT 1");
        ensureColumn("footprints", "updated_at_epoch", "INTEGER NOT NULL DEFAULT 0");
        ensureColumn("footprints", "density_tier", "TEXT NOT NULL DEFAULT 'N'");
        ensureColumn("footprints", "base_footprint_id", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("footprints", "body_z_mm", "REAL NOT NULL DEFAULT 0");
        ensureColumn("footprints", "silk_width_mm", "REAL NOT NULL DEFAULT 0.10");
        ensureColumn("footprints", "geom_fingerprint", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("footprints", "aliases_json", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("footprints", "verify_status", "TEXT NOT NULL DEFAULT 'verified'");
        ensureColumn("footprints", "verified_note", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "revision", "INTEGER NOT NULL DEFAULT 1");
        ensureColumn("parts", "updated_at_epoch", "INTEGER NOT NULL DEFAULT 0");
        ensureColumn("parts", "sync_source", "TEXT NOT NULL DEFAULT 'builtin'");
        ensureColumn("parts", "params_json", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "lcsc_stock", "INTEGER NOT NULL DEFAULT -1");
        ensureColumn("parts", "lcsc_price_cny", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "price_tiers_json", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "market_updated_at", "INTEGER NOT NULL DEFAULT 0");
        ensureColumn("parts", "datasheet_local_path", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "image_url", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "image_local_path", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "purchase_url", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "purchase_links_json", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "voltage_rating_v", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "current_rating_a", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "power_rating_w", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "tolerance_pct", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "dcr_or_rds_mohm", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "efficiency_pct", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "temp_max_c", "INTEGER NOT NULL DEFAULT 0");
        ensureColumn("parts", "spec_tag", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "height_mm", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "verify_status", "TEXT NOT NULL DEFAULT 'verified'");
        ensureColumn("parts", "verified_note", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "vin_range", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "vout_range", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "ripple_mv", "REAL NOT NULL DEFAULT 0");
        ensureColumn("parts", "subcategory", "TEXT NOT NULL DEFAULT ''");
        ensureColumn("parts", "extra_specs_json", "TEXT NOT NULL DEFAULT ''");
        sqlite3_exec(db, "CREATE INDEX IF NOT EXISTS idx_parts_cat_rating ON parts(category, voltage_rating_v, current_rating_a, spec_tag);", nullptr, nullptr, nullptr);
        sqlite3_exec(db, "CREATE INDEX IF NOT EXISTS idx_parts_height_verify ON parts(height_mm, verify_status);", nullptr, nullptr, nullptr);
        sqlite3_exec(db, "CREATE INDEX IF NOT EXISTS idx_fp_geom_fp ON footprints(geom_fingerprint, density_tier);", nullptr, nullptr, nullptr);
    }

    loadDeletedBuiltinsLocked();
    seedCategoriesIntoMemoryAndDb();
    seedBuiltinsIntoMemoryAndDb();
    syncPartHeightsFromFootprintsLocked();
    seedPrimaryAlternatesIfEmpty();
    return true;
#else
    (void)db_path;
    (void)out_err;
    return false;
#endif
}

void PartsDatabase::loadDeletedBuiltinsLocked()
{
    m_deletedBuiltins.clear();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT kind, item_id FROM deleted_builtins;", -1, &st, nullptr) == SQLITE_OK)
    {
        while (sqlite3_step(st) == SQLITE_ROW)
        {
            const unsigned char* k = sqlite3_column_text(st, 0);
            const unsigned char* v = sqlite3_column_text(st, 1);
            if (k && v)
            {
                m_deletedBuiltins.emplace(ToLowerAscii(reinterpret_cast<const char*>(k)),
                                          ToLowerAscii(reinterpret_cast<const char*>(v)));
            }
        }
        sqlite3_finalize(st);
    }
#endif
}

bool PartsDatabase::recordDeletedBuiltinLocked(std::string_view kind, std::string_view item_id)
{
    const std::string k = ToLowerAscii(TrimAscii(kind));
    const std::string v = ToLowerAscii(TrimAscii(item_id));
    if (k.empty() || v.empty()) return false;
    m_deletedBuiltins.emplace(k, v);
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db,
                           "INSERT OR REPLACE INTO deleted_builtins(kind, item_id, deleted_at) VALUES(?,?,?);",
                           -1, &st, nullptr) != SQLITE_OK)
    {
        return false;
    }
    sqlite3_bind_text(st, 1, k.c_str(), static_cast<int>(k.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, NowUnixSeconds());
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
#else
    return true;
#endif
}

bool PartsDatabase::clearDeletedBuiltinLocked(std::string_view kind, std::string_view item_id)
{
    const std::string k = ToLowerAscii(TrimAscii(kind));
    const std::string v = ToLowerAscii(TrimAscii(item_id));
    if (k.empty() || v.empty()) return false;
    m_deletedBuiltins.erase({k, v});
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM deleted_builtins WHERE kind = ? AND item_id = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        return false;
    }
    sqlite3_bind_text(st, 1, k.c_str(), static_cast<int>(k.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
#else
    return true;
#endif
}

bool PartsDatabase::isBuiltinDeletedLocked(std::string_view kind, std::string_view item_id) const
{
    const std::string k = ToLowerAscii(TrimAscii(kind));
    const std::string v = ToLowerAscii(TrimAscii(item_id));
    if (k.empty() || v.empty()) return false;
    return m_deletedBuiltins.count({k, v}) != 0;
}

bool PartsDatabase::deleteAlternatesForPartLocked(std::string_view part_id)
{
    invalidateReuseCacheLocked();
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    m_alternates.erase(
        std::remove_if(m_alternates.begin(), m_alternates.end(),
                       [&](const PartAlternateRecord& a) { return ToLowerAscii(a.part_id) == low; }),
        m_alternates.end());
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM part_alternates WHERE LOWER(part_id) = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        return false;
    }
    sqlite3_bind_text(st, 1, low.c_str(), static_cast<int>(low.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
#else
    return true;
#endif
}

bool PartsDatabase::persistSymbolRow(const SymbolRecord& rec, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return false;
    const char* sql = "INSERT OR REPLACE INTO symbols("
                      "symbol_id, lib_nick, symbol_name, display_name, category, archetype, reference_prefix, "
                      "pin_count, unit_count, default_footprint_id, description, keywords, source_kind, "
                      "disk_sym_lib_path, revision, updated_at_epoch, verify_status, verified_note) "
                      "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    auto bindStr = [&](int idx, const std::string& val) {
        sqlite3_bind_text(st, idx, val.c_str(), static_cast<int>(val.size()), SQLITE_TRANSIENT);
    };
    bindStr(1, rec.symbol_id);
    bindStr(2, rec.lib_nick);
    bindStr(3, rec.symbol_name);
    bindStr(4, rec.display_name);
    bindStr(5, rec.category);
    bindStr(6, rec.archetype);
    bindStr(7, rec.reference_prefix);
    sqlite3_bind_int(st, 8, rec.pin_count);
    sqlite3_bind_int(st, 9, std::max(1, rec.unit_count));
    bindStr(10, rec.default_footprint_id);
    bindStr(11, rec.description);
    bindStr(12, rec.keywords);
    bindStr(13, rec.source_kind.empty() ? "user" : rec.source_kind);
    bindStr(14, PathToUtf8String(rec.disk_sym_lib_path));
    sqlite3_bind_int(st, 15, std::max(1, rec.revision));
    sqlite3_bind_int64(st, 16, rec.updated_at_epoch);
    bindStr(17, rec.verify_status.empty() ? "verified" : rec.verify_status);
    bindStr(18, rec.verified_note);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)rec;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::deleteSymbolRow(std::string_view symbol_id, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM symbols WHERE symbol_id = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    sqlite3_bind_text(st, 1, symbol_id.data(), static_cast<int>(symbol_id.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)symbol_id;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::deleteFootprintRow(std::string_view footprint_id, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM footprints WHERE footprint_id = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    sqlite3_bind_text(st, 1, footprint_id.data(), static_cast<int>(footprint_id.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)footprint_id;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::persistFootprintRow(const FootprintRecord& rec, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db)
    {
        return false;
    }
    const char* sql = "INSERT OR REPLACE INTO footprints("
                      "footprint_id, standard_code, display_name, package_family, mount_type, "
                      "pin_count, pitch_mm, body_w_mm, body_h_mm, ipc_density, keywords, "
                      "description, kicad_fpid, source_kind, disk_mod_path, model_3d_path, revision, updated_at_epoch, "
                      "density_tier, base_footprint_id, body_z_mm, silk_width_mm, geom_fingerprint, aliases_json, "
                      "verify_status, verified_note) "
                      "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    auto bindStr = [&](int idx, const std::string& val)
    {
        sqlite3_bind_text(st, idx, val.c_str(), static_cast<int>(val.size()), SQLITE_TRANSIENT);
    };
    bindStr(1, rec.footprint_id);
    bindStr(2, rec.standard_code);
    bindStr(3, rec.display_name);
    bindStr(4, rec.package_family);
    bindStr(5, rec.mount_type);
    sqlite3_bind_int(st, 6, rec.pin_count);
    sqlite3_bind_double(st, 7, rec.pitch_mm);
    sqlite3_bind_double(st, 8, rec.body_w_mm);
    sqlite3_bind_double(st, 9, rec.body_h_mm);
    bindStr(10, rec.ipc_density);
    bindStr(11, rec.keywords);
    bindStr(12, rec.description);
    bindStr(13, rec.kicad_fpid);
    bindStr(14, rec.source_kind);
    bindStr(15, PathToUtf8String(rec.disk_mod_path));
    bindStr(16, PathToUtf8String(rec.model_3d_path));
    sqlite3_bind_int(st, 17, std::max(1, rec.revision));
    sqlite3_bind_int64(st, 18, rec.updated_at_epoch);
    bindStr(19, rec.density_tier.empty() ? ExtractFootprintDensityTier(rec.footprint_id) : rec.density_tier);
    bindStr(20, rec.base_footprint_id.empty() ? StripFootprintDensitySuffix(rec.footprint_id) : rec.base_footprint_id);
    sqlite3_bind_double(st, 21, rec.body_z_mm);
    sqlite3_bind_double(st, 22, rec.silk_width_mm > 0.0 ? rec.silk_width_mm : 0.10);
    bindStr(23, rec.geom_fingerprint);
    bindStr(24, rec.aliases_json);
    bindStr(25, rec.verify_status.empty() ? "verified" : rec.verify_status);
    bindStr(26, rec.verified_note);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)rec;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::persistPartRow(const PartRecord& rec, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db)
    {
        return false;
    }
    const char* sql = "INSERT OR REPLACE INTO parts("
                      "part_id, category, title, symbol_lib_id, value, footprint_id, package_code, "
                      "mpn, manufacturer, lcsc_part, jlcpcb_class, specs, datasheet_url, keywords, "
                      "is_favorite, is_user_custom, revision, updated_at_epoch, sync_source, "
                      "params_json, lcsc_stock, lcsc_price_cny, price_tiers_json, market_updated_at, "
                      "datasheet_local_path, image_url, image_local_path, purchase_url, purchase_links_json, "
                      "voltage_rating_v, current_rating_a, power_rating_w, tolerance_pct, dcr_or_rds_mohm, "
                      "efficiency_pct, temp_max_c, spec_tag, height_mm, verify_status, verified_note, "
                      "vin_range, vout_range, ripple_mv, subcategory, extra_specs_json) "
                      "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    auto bindStr = [&](int idx, const std::string& val)
    {
        sqlite3_bind_text(st, idx, val.c_str(), static_cast<int>(val.size()), SQLITE_TRANSIENT);
    };
    bindStr(1, rec.part_id);
    bindStr(2, rec.category);
    bindStr(3, rec.title);
    bindStr(4, rec.symbol_lib_id);
    bindStr(5, rec.value);
    bindStr(6, rec.footprint_id);
    bindStr(7, rec.package_code);
    bindStr(8, rec.mpn);
    bindStr(9, rec.manufacturer);
    bindStr(10, rec.lcsc_part);
    bindStr(11, rec.jlcpcb_class);
    bindStr(12, rec.specs);
    bindStr(13, rec.datasheet_url);
    bindStr(14, rec.keywords);
    sqlite3_bind_int(st, 15, rec.is_favorite ? 1 : 0);
    sqlite3_bind_int(st, 16, rec.is_user_custom ? 1 : 0);
    sqlite3_bind_int(st, 17, std::max(1, rec.revision));
    sqlite3_bind_int64(st, 18, rec.updated_at_epoch);
    bindStr(19, rec.sync_source.empty() ? (rec.is_user_custom ? "user" : "builtin") : rec.sync_source);
    bindStr(20, rec.params_json);
    sqlite3_bind_int(st, 21, rec.lcsc_stock);
    sqlite3_bind_double(st, 22, rec.lcsc_price_cny);
    bindStr(23, rec.price_tiers_json);
    sqlite3_bind_int64(st, 24, rec.market_updated_at);
    bindStr(25, rec.datasheet_local_path);
    bindStr(26, rec.image_url);
    bindStr(27, rec.image_local_path);
    bindStr(28, rec.purchase_url);
    bindStr(29, rec.purchase_links_json);
    sqlite3_bind_double(st, 30, rec.voltage_rating_v);
    sqlite3_bind_double(st, 31, rec.current_rating_a);
    sqlite3_bind_double(st, 32, rec.power_rating_w);
    sqlite3_bind_double(st, 33, rec.tolerance_pct);
    sqlite3_bind_double(st, 34, rec.dcr_or_rds_mohm);
    sqlite3_bind_double(st, 35, rec.efficiency_pct);
    sqlite3_bind_int(st, 36, rec.temp_max_c);
    bindStr(37, rec.spec_tag);
    sqlite3_bind_double(st, 38, rec.height_mm);
    bindStr(39, rec.verify_status.empty() ? "verified" : rec.verify_status);
    bindStr(40, rec.verified_note);
    bindStr(41, rec.vin_range);
    bindStr(42, rec.vout_range);
    sqlite3_bind_double(st, 43, rec.ripple_mv);
    bindStr(44, rec.subcategory);
    bindStr(45, rec.extra_specs_json);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)rec;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::deletePartRow(std::string_view part_id, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db)
    {
        return false;
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM parts WHERE part_id = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    sqlite3_bind_text(st, 1, part_id.data(), static_cast<int>(part_id.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)part_id;
    (void)out_err;
    return saveJsonFallback();
#endif
}

bool PartsDatabase::saveJsonFallback() const
{
    if (m_dbPath.empty())
    {
        return false;
    }
    std::filesystem::path jp = m_dbPath;
    jp += ".json";
    return exportCatalogJsonLocked(jp, false);
}

bool PartsDatabase::loadJsonFallback()
{
    std::filesystem::path jp = m_dbPath;
    jp += ".json";
    std::error_code ec;
    if (!std::filesystem::exists(jp, ec))
    {
        return false;
    }
    int dummy = 0;
    return importCatalogJsonLocked(jp, &dummy, nullptr);
}

void PartsDatabase::ScanExternalPrettyDirectories(
    const std::vector<std::pair<std::string, std::filesystem::path>>& nick_and_pretty_dirs)
{
    ScanExternalPrettyDirectories(nick_and_pretty_dirs, false);
}

void PartsDatabase::ScanExternalPrettyDirectories(
    const std::vector<std::pair<std::string, std::filesystem::path>>& nick_and_pretty_dirs,
    bool                                                              force)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!force &&
        m_lastExternalPrettyScanTime != std::chrono::steady_clock::time_point{} &&
        m_lastExternalPrettyDirs == nick_and_pretty_dirs &&
        (now - m_lastExternalPrettyScanTime) < std::chrono::seconds(3))
    {
        return;
    }

    std::error_code ecSig;
    std::uint64_t   mtimeSig = 14695981039346656037ULL;
    for (const auto& [nick, dir] : nick_and_pretty_dirs)
    {
        mtimeSig ^= std::hash<std::string>{}(nick);
        mtimeSig *= 1099511628211ULL;
        if (!dir.empty() && std::filesystem::exists(dir, ecSig))
        {
            const auto wt = std::filesystem::last_write_time(dir, ecSig).time_since_epoch().count();
            mtimeSig ^= static_cast<std::uint64_t>(wt);
            mtimeSig *= 1099511628211ULL;
        }
    }
    if (!force &&
        m_lastExternalPrettyMtimeSig != 0 &&
        m_lastExternalPrettyDirs == nick_and_pretty_dirs &&
        m_lastExternalPrettyMtimeSig == mtimeSig)
    {
        m_lastExternalPrettyScanTime = now;
        return;
    }

    // Remove previous transient project-scanned records while keeping builtin + user records
    m_footprints.erase(
        std::remove_if(m_footprints.begin(), m_footprints.end(),
                       [](const FootprintRecord& r) { return r.source_kind == "project"; }),
        m_footprints.end());

    std::unordered_set<std::string> knownFpids;
    knownFpids.reserve(m_footprints.size() * 2 + 16);
    for (const auto& f : m_footprints)
    {
        knownFpids.insert(ToLowerAscii(f.footprint_id));
        if (!f.kicad_fpid.empty())
        {
            knownFpids.insert(ToLowerAscii(f.kicad_fpid));
        }
    }

    std::error_code ec;
    for (const auto& [nick, dir] : nick_and_pretty_dirs)
    {
        if (dir.empty() || !std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec))
        {
            continue;
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
        {
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".kicad_mod")
            {
                continue;
            }
            const std::string fpStem = PathToUtf8String(entry.path().stem());
            const std::string fullId = nick.empty() ? fpStem : (nick + ":" + fpStem);
            if (knownFpids.count(ToLowerAscii(fullId)) != 0 ||
                knownFpids.count(ToLowerAscii(fpStem)) != 0)
            {
                continue;
            }

            FootprintPreviewGeometry geom;
            bool                     hasSmd = false, hasTht = false;
            if (!ParseKicadModFilePreview(entry.path(), geom, hasSmd, hasTht))
            {
                continue;
            }

            const std::string lowStem = ToLowerAscii(fpStem);
            FootprintRecord   rec;
            rec.footprint_id  = fullId;
            rec.standard_code = NormalizePackageToken(fpStem);
            if (rec.standard_code.empty()) rec.standard_code = fpStem;
            rec.display_name  = fpStem + " (" + nick + ")";
            if (lowStem.find("qfn") != std::string::npos || lowStem.find("qfp") != std::string::npos ||
                lowStem.find("bga") != std::string::npos || lowStem.find("wlcsp") != std::string::npos)
            {
                rec.package_family = "qfn_qfp";
            }
            else if (lowStem.find("sop") != std::string::npos || lowStem.find("soic") != std::string::npos || lowStem.find("tssop") != std::string::npos)
            {
                rec.package_family = "soic_tssop";
            }
            else if (lowStem.find("sot") != std::string::npos || lowStem.find("sod") != std::string::npos || lowStem.find("sma") != std::string::npos)
            {
                rec.package_family = "sot_sod";
            }
            else if (lowStem.find("0201") != std::string::npos || lowStem.find("0402") != std::string::npos || lowStem.find("0603") != std::string::npos ||
                     lowStem.find("0805") != std::string::npos || lowStem.find("1206") != std::string::npos)
            {
                rec.package_family = "chip";
            }
            else if (lowStem.find("xtal") != std::string::npos || lowStem.find("crystal") != std::string::npos || lowStem.find("sw") != std::string::npos || lowStem.find("tp") != std::string::npos)
            {
                rec.package_family = "crystal_sw";
            }
            else
            {
                rec.package_family = "connector";
            }

            rec.mount_type    = (hasTht && !hasSmd) ? "THT" : ((geom.smd_pad_count + geom.tht_pad_count == 0) ? "MECH" : "SMD");
            rec.pin_count     = geom.smd_pad_count + geom.tht_pad_count;
            rec.pitch_mm      = geom.pitch_mm;
            rec.body_w_mm     = std::round(geom.body_w_mm * 100.0) / 100.0;
            rec.body_h_mm     = std::round(geom.body_h_mm * 100.0) / 100.0;
            rec.keywords      = lowStem + " " + ToLowerAscii(nick) + " project 导入";
            rec.description   = "工作区工程关联封装 · " + PathToUtf8String(entry.path().filename());
            rec.kicad_fpid    = fullId;
            rec.source_kind   = "project";
            rec.disk_mod_path = entry.path();
            knownFpids.insert(ToLowerAscii(fullId));
            m_footprints.push_back(std::move(rec));
        }
    }
    m_lastExternalPrettyDirs     = nick_and_pretty_dirs;
    m_lastExternalPrettyMtimeSig = mtimeSig;
    m_lastExternalPrettyScanTime = std::chrono::steady_clock::now();
    invalidateReuseCacheLocked();
}

void PartsDatabase::ScanGlobalUserLibraries(const std::filesystem::path& user_lib_root)
{
    ScanGlobalUserLibraries(user_lib_root, false);
}

void PartsDatabase::ScanGlobalUserLibraries(const std::filesystem::path& user_lib_root,
                                            bool                         force)
{
    if (user_lib_root.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(user_lib_root, ec) || !std::filesystem::is_directory(user_lib_root, ec))
    {
        return;
    }

    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!force &&
        m_lastGlobalScanTime != std::chrono::steady_clock::time_point{} &&
        m_lastGlobalScanRoot == user_lib_root &&
        (now - m_lastGlobalScanTime) < std::chrono::seconds(3))
    {
        return;
    }

    std::uint64_t globalSig = 14695981039346656037ULL;
    auto mixDirSig = [&](const std::filesystem::path& p)
    {
        std::error_code lEc;
        if (std::filesystem::exists(p, lEc))
        {
            const auto wt = std::filesystem::last_write_time(p, lEc).time_since_epoch().count();
            globalSig ^= static_cast<std::uint64_t>(wt);
            globalSig *= 1099511628211ULL;
        }
    };
    mixDirSig(user_lib_root);
    mixDirSig(user_lib_root / "symbols");
    mixDirSig(user_lib_root / "footprints");
    if (std::filesystem::is_directory(user_lib_root / "footprints", ec))
    {
        for (const auto& d : std::filesystem::directory_iterator(user_lib_root / "footprints", ec))
        {
            if (d.is_directory(ec)) mixDirSig(d.path());
        }
    }
    if (!force &&
        m_lastGlobalScanMtimeSig != 0 &&
        m_lastGlobalScanRoot == user_lib_root &&
        m_lastGlobalScanMtimeSig == globalSig)
    {
        m_lastGlobalScanTime = now;
        return;
    }

    // 1. Scan global user `.kicad_sym` files (root and `symbols/` subfolder)
    std::vector<std::filesystem::path> symFiles;
    auto collectSymDir = [&](const std::filesystem::path& dir)
    {
        if (!std::filesystem::is_directory(dir, ec)) return;
        for (const auto& ent : std::filesystem::directory_iterator(dir, ec))
        {
            if (ent.is_regular_file(ec) && ent.path().extension() == ".kicad_sym")
                symFiles.push_back(ent.path());
        }
    };
    collectSymDir(user_lib_root);
    collectSymDir(user_lib_root / "symbols");

    std::unordered_map<std::string, std::size_t> symIdxByLowId;
    symIdxByLowId.reserve(m_symbols.size() * 2 + 16);
    for (std::size_t i = 0; i < m_symbols.size(); ++i)
    {
        symIdxByLowId.emplace(ToLowerAscii(m_symbols[i].symbol_id), i);
    }

    for (const auto& symFile : symFiles)
    {
        std::ifstream ifs(symFile, std::ios::binary);
        if (!ifs.is_open()) continue;
        const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const std::string libNick = PathToUtf8String(symFile.stem());

        std::size_t pos = 0;
        while ((pos = content.find("(symbol \"", pos)) != std::string::npos)
        {
            // Only top-level symbols inside `(kicad_symbol_lib ...)`, skip sub-unit `(symbol "Name_0_1")`
            std::string_view blk;
            std::size_t      endPos = 0;
            if (!TryExtractSubExpr(content, pos, blk, endPos)) { pos += 9; continue; }
            pos = endPos;

            const std::size_t ns = 9;
            const std::size_t ne = blk.find('"', ns);
            if (ne == std::string_view::npos) continue;
            const std::string symName(blk.substr(ns, ne - ns));
            if (symName.empty()) continue;
            // Skip child unit blocks strictly ending in `_<unit>_<style>`
            int dummyUnit = 0;
            if (ParseStrictKiCadSubUnitDb(symName, dummyUnit))
            {
                continue;
            }

            const std::string fullId = libNick + ":" + symName;
            // Update disk_sym_lib_path if already known; else register new global user symbol!
            int pinCnt = 0;
            {
                std::size_t pp = 0;
                while ((pp = blk.find("(pin ", pp)) != std::string_view::npos) { ++pinCnt; pp += 5; }
            }
            int unitCnt = 1;
            {
                std::size_t sp = 9;
                while ((sp = blk.find("(symbol \"", sp)) != std::string_view::npos)
                {
                    const std::size_t us = sp + 9;
                    const std::size_t ue = blk.find('"', us);
                    if (ue == std::string_view::npos) break;
                    int u = 0;
                    if (ParseStrictKiCadSubUnitDb(blk.substr(us, ue - us), u) && u >= 1 && u > unitCnt)
                    {
                        unitCnt = u;
                    }
                    sp = ue + 1;
                }
            }
            auto extractProp = [&](std::string_view propName) -> std::string {
                const std::string pNeedle = "(property \"" + std::string(propName) + "\" \"";
                const std::size_t pp = blk.find(pNeedle);
                if (pp == std::string_view::npos) return {};
                const std::size_t vs = pp + pNeedle.size();
                const std::size_t ve = blk.find('"', vs);
                return (ve != std::string_view::npos) ? std::string(blk.substr(vs, ve - vs)) : std::string();
            };

            const std::string refPfxProp = extractProp("Reference");
            const std::string defFpProp  = extractProp("Footprint");
            const std::string descrProp  = extractProp("Description");
            const std::string autoCat    = InferSymbolCategoryDb(symName, refPfxProp, descrProp, defFpProp);

            const std::string lowNick = ToLowerAscii(libNick);
            const bool isBuiltinLib   = (lowNick.rfind("lx_sym_", 0) == 0 && lowNick != "lx_sym_user");

            const std::string lowFull = ToLowerAscii(fullId);
            if (isBuiltinLib &&
                (isBuiltinDeletedLocked("symbol", lowFull) || isBuiltinDeletedLocked("symbol", symName)))
            {
                continue;
            }
            if (const auto symIt = symIdxByLowId.find(lowFull); symIt != symIdxByLowId.end())
            {
                auto& existing = m_symbols[symIt->second];
                bool  changed  = false;
                if (existing.disk_sym_lib_path != symFile) { existing.disk_sym_lib_path = symFile; changed = true; }
                if (pinCnt > 0 && existing.pin_count != pinCnt) { existing.pin_count = pinCnt; changed = true; }
                if (unitCnt > 0 && existing.unit_count != unitCnt) { existing.unit_count = unitCnt; changed = true; }
                if (!defFpProp.empty() && existing.default_footprint_id.empty()) { existing.default_footprint_id = defFpProp; changed = true; }
                if (existing.category.empty() || existing.category == "user") { existing.category = autoCat; changed = true; }
                if (changed) (void)persistSymbolRow(existing, nullptr);
                continue;
            }

            SymbolRecord rec;
            rec.symbol_id            = fullId;
            rec.lib_nick             = libNick;
            rec.symbol_name          = symName;
            rec.display_name         = symName;
            rec.reference_prefix     = refPfxProp.empty() ? "U" : refPfxProp;
            rec.default_footprint_id = defFpProp;
            rec.description          = descrProp.empty() ? PathToUtf8String(symFile.filename()) : descrProp;
            rec.category             = autoCat;
            rec.archetype            = (autoCat == "connector") ? "connector" : "ic";
            rec.pin_count            = pinCnt;
            rec.unit_count           = unitCnt;
            rec.keywords             = ToLowerAscii(symName + " " + libNick + " " + autoCat + " " + rec.description);
            rec.source_kind          = isBuiltinLib ? "builtin" : "user";
            rec.disk_sym_lib_path    = symFile;
            (void)persistSymbolRow(rec, nullptr);
            m_symbols.push_back(std::move(rec));
            symIdxByLowId[lowFull] = m_symbols.size() - 1;
        }
    }

    // 2. Scan global user `.pretty` footprint directories (root and `footprints/` subfolder)
    std::vector<std::pair<std::string, std::filesystem::path>> prettyDirs;
    auto collectPrettyDir = [&](const std::filesystem::path& dir)
    {
        if (!std::filesystem::is_directory(dir, ec)) return;
        for (const auto& ent : std::filesystem::directory_iterator(dir, ec))
        {
            if (ent.is_directory(ec) && ent.path().extension() == ".pretty")
            {
                prettyDirs.emplace_back(PathToUtf8String(ent.path().stem()), ent.path());
            }
        }
    };
    collectPrettyDir(user_lib_root);
    collectPrettyDir(user_lib_root / "footprints");

    std::unordered_set<std::string>              knownFpids;
    std::unordered_map<std::string, std::size_t> fpIdxByFullId;
    std::unordered_map<std::string, std::size_t> builtinFpIdxByStem;
    std::unordered_map<std::string, std::size_t> userFpIdxByStem;
    knownFpids.reserve(m_footprints.size() * 2 + 32);
    fpIdxByFullId.reserve(m_footprints.size() * 2 + 16);
    builtinFpIdxByStem.reserve(m_footprints.size() + 16);
    userFpIdxByStem.reserve(m_footprints.size() + 16);

    for (std::size_t i = 0; i < m_footprints.size(); ++i)
    {
        const auto&       f       = m_footprints[i];
        const std::string lowFpId = ToLowerAscii(f.footprint_id);
        knownFpids.insert(lowFpId);
        if (f.source_kind == "builtin")
        {
            builtinFpIdxByStem.emplace(lowFpId, i);
        }
        else
        {
            userFpIdxByStem.emplace(lowFpId, i);
        }
        if (!f.kicad_fpid.empty())
        {
            const std::string lowKicadId = ToLowerAscii(f.kicad_fpid);
            knownFpids.insert(lowKicadId);
            fpIdxByFullId.emplace(lowKicadId, i);
        }
    }

    auto resolveModel3dForMod = [&](const std::filesystem::path& modPath,
                                    const std::string& libNick,
                                    const std::string& fpStem) -> std::filesystem::path {
        std::ifstream ifs(modPath, std::ios::binary);
        if (ifs.is_open())
        {
            const std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            std::size_t mp = txt.find("(model \"");
            if (mp != std::string::npos)
            {
                const std::size_t ms = mp + 8;
                const std::size_t me = txt.find('"', ms);
                if (me != std::string::npos)
                {
                    std::string uri = txt.substr(ms, me - ms);
                    auto replacePrefix = [&](const std::string& tok, const std::filesystem::path& base) {
                        if (uri.rfind(tok, 0) == 0)
                        {
                            std::string rest = uri.substr(tok.size());
                            while (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) rest.erase(rest.begin());
                            if (rest.empty() || lixteen::util::IsUncOrDevicePath(rest)) return std::filesystem::path{};
                            const auto cand = base / lixteen::util::PathFromUtf8(rest);
                            if (!lixteen::util::IsPathWithinDir(cand, base)) return std::filesystem::path{};
                            if (std::filesystem::exists(cand, ec)) return cand;
                        }
                        return std::filesystem::path{};
                    };
                    if (auto c = replacePrefix("${KICAD10_3DMODEL_DIR}", user_lib_root / "3dmodels"); !c.empty()) return c;
                    if (auto c = replacePrefix("${KICAD9_3DMODEL_DIR}", user_lib_root / "3dmodels"); !c.empty()) return c;
                    if (auto c = replacePrefix("${KICAD8_3DMODEL_DIR}", user_lib_root / "3dmodels"); !c.empty()) return c;
                    if (!lixteen::util::IsUncOrDevicePath(uri))
                    {
                        const auto direct = lixteen::util::PathFromUtf8(uri);
                        if (direct.is_absolute() && !lixteen::util::IsUncOrDevicePath(direct) &&
                            std::filesystem::exists(direct, ec))
                        {
                            return direct;
                        }
                    }
                }
            }
        }
        const std::string baseStem = StripFootprintDensitySuffix(fpStem);
        const std::string shapesDir = Model3dShapesDirForFpLib(libNick);
        const std::filesystem::path cands[] = {
            user_lib_root / "3dmodels" / shapesDir / (baseStem + ".step"),
            user_lib_root / "3dmodels" / shapesDir / (baseStem + ".stp"),
            user_lib_root / "3dmodels" / shapesDir / (baseStem + ".wrl"),
            user_lib_root / "3dmodels" / "LX_3D_User.3dshapes" / (baseStem + ".step"),
            user_lib_root / "3dmodels" / "LX_3D_User.3dshapes" / (baseStem + ".wrl"),
        };
        for (const auto& c : cands)
        {
            if (std::filesystem::exists(c, ec) && std::filesystem::is_regular_file(c, ec)) return c;
        }
        return {};
    };

    for (const auto& [nick, pdir] : prettyDirs)
    {
        const std::string lowNick = ToLowerAscii(nick);
        const bool isBuiltinFpLib = (lowNick.rfind("lx_fp_", 0) == 0 && lowNick != "lx_fp_user");
        for (const auto& entry : std::filesystem::directory_iterator(pdir, ec))
        {
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".kicad_mod") continue;
            const std::string fpStem = PathToUtf8String(entry.path().stem());
            const std::string fullId = nick + ":" + fpStem;
            if (isBuiltinFpLib &&
                (isBuiltinDeletedLocked("footprint", fullId) || isBuiltinDeletedLocked("footprint", fpStem)))
            {
                continue;
            }
            const std::string lowFull = ToLowerAscii(fullId);
            const std::string lowStem = ToLowerAscii(fpStem);
            if (knownFpids.count(lowFull) != 0 ||
                (isBuiltinFpLib && knownFpids.count(lowStem) != 0))
            {
                // Strict library isolation in O(1): match by full `libNick:fpStem`, OR allow bare stem ONLY
                // when BOTH the disk file and DB entry belong to the same builtin vs user domain.
                std::size_t matchedIdx = m_footprints.size();
                if (const auto fullIt = fpIdxByFullId.find(lowFull); fullIt != fpIdxByFullId.end())
                {
                    matchedIdx = fullIt->second;
                }
                else
                {
                    const auto& domainMap = isBuiltinFpLib ? builtinFpIdxByStem : userFpIdxByStem;
                    if (const auto stemIt = domainMap.find(lowStem); stemIt != domainMap.end())
                    {
                        matchedIdx = stemIt->second;
                    }
                }
                if (matchedIdx < m_footprints.size())
                {
                    auto& existing = m_footprints[matchedIdx];
                    bool  changed  = false;
                    if (existing.disk_mod_path != entry.path())
                    {
                        existing.disk_mod_path = entry.path();
                        changed = true;
                    }
                    if (existing.model_3d_path.empty() || !std::filesystem::exists(existing.model_3d_path, ec))
                    {
                        const auto resolved3d = resolveModel3dForMod(entry.path(), nick, fpStem);
                        if (!resolved3d.empty() && existing.model_3d_path != resolved3d)
                        {
                            existing.model_3d_path = resolved3d;
                            changed = true;
                        }
                    }
                    if (changed) (void)persistFootprintRow(existing, nullptr);
                }
                continue;
            }
            // Avoid colliding a user footprint ID with an existing builtin footprint_id (e.g. LX_FP_User:SOT-23-5 vs builtin SOT-23-5)
            const std::string resolvedFpId =
                (!isBuiltinFpLib && knownFpids.count(lowStem) != 0) ? fullId : fpStem;
            FootprintPreviewGeometry geom;
            bool hasSmd = false, hasTht = false;
            if (!ParseKicadModFilePreview(entry.path(), geom, hasSmd, hasTht)) continue;

            const auto stdNorm = NormalizeFootprintNameToLixteenStandard(fpStem);
            FootprintRecord rec;
            rec.footprint_id      = resolvedFpId;
            rec.standard_code     = fpStem;
            rec.display_name      = fpStem;
            rec.package_family    = NormalizeFootprintFamilyDb(stdNorm.package_family.empty() ? "connector" : stdNorm.package_family);
            rec.mount_type        = (hasTht && !hasSmd) ? "THT" : ((geom.smd_pad_count + geom.tht_pad_count == 0) ? "MECH" : "SMD");
            rec.pin_count         = geom.smd_pad_count + geom.tht_pad_count;
            rec.pitch_mm          = geom.pitch_mm;
            rec.body_w_mm         = std::round(geom.body_w_mm * 100.0) / 100.0;
            rec.body_h_mm         = std::round(geom.body_h_mm * 100.0) / 100.0;
            rec.density_tier      = ExtractFootprintDensityTier(fpStem);
            rec.base_footprint_id = StripFootprintDensitySuffix(fpStem);
            rec.silk_width_mm     = 0.10;
            rec.keywords          = ToLowerAscii(fpStem + " " + nick);
            rec.description       = PathToUtf8String(entry.path().filename());
            rec.kicad_fpid        = fullId;
            rec.source_kind       = isBuiltinFpLib ? "builtin" : "user";
            rec.disk_mod_path     = entry.path();
            rec.model_3d_path     = resolveModel3dForMod(entry.path(), nick, fpStem);
            const std::string lowResolved = ToLowerAscii(resolvedFpId);
            knownFpids.insert(lowFull);
            knownFpids.insert(lowStem);
            knownFpids.insert(lowResolved);
            (void)persistFootprintRow(rec, nullptr);
            m_footprints.push_back(std::move(rec));
            const std::size_t newIdx = m_footprints.size() - 1;
            fpIdxByFullId[lowFull]   = newIdx;
            if (isBuiltinFpLib) builtinFpIdxByStem[lowResolved] = newIdx;
            else userFpIdxByStem[lowResolved] = newIdx;
        }
    }
    m_lastGlobalScanRoot     = user_lib_root;
    m_lastGlobalScanMtimeSig = globalSig;
    m_lastGlobalScanTime     = std::chrono::steady_clock::now();
    invalidateReuseCacheLocked();
}

bool PartsDatabase::UpsertGlobalSymbol(const SymbolRecord& rec, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    SymbolRecord clean = rec;
    clean.symbol_name  = TrimAscii(clean.symbol_name.empty() ? StripLibPrefix(clean.symbol_id) : clean.symbol_name);
    if (clean.symbol_name.empty())
    {
        if (out_err) *out_err = "符号名称不能为空";
        return false;
    }
    if (clean.lib_nick.empty())
    {
        if (const std::size_t c = clean.symbol_id.find(':'); c != std::string::npos)
            clean.lib_nick = TrimAscii(clean.symbol_id.substr(0, c));
        else
            clean.lib_nick = kLxSymUser;
    }
    clean.symbol_id = clean.lib_nick + ":" + clean.symbol_name;
    if (clean.display_name.empty()) clean.display_name = clean.symbol_name;
    if (clean.reference_prefix.empty()) clean.reference_prefix = "U";
    if (clean.category.empty()) clean.category = "user";
    if (clean.archetype.empty()) clean.archetype = "ic";
    if (clean.source_kind.empty() || clean.source_kind == "builtin") clean.source_kind = "user";
    clean.unit_count       = std::max(1, clean.unit_count);
    clean.updated_at_epoch = NowUnixSeconds();

    auto it = std::find_if(m_symbols.begin(), m_symbols.end(),
                           [&](const SymbolRecord& s) { return ToLowerAscii(s.symbol_id) == ToLowerAscii(clean.symbol_id); });
    if (it != m_symbols.end())
    {
        clean.revision = std::max(1, it->revision) + 1;
        *it            = clean;
    }
    else
    {
        clean.revision = std::max(1, clean.revision);
        m_symbols.insert(m_symbols.begin(), clean);
    }
    clearDeletedBuiltinLocked("symbol", clean.symbol_id);
    clearDeletedBuiltinLocked("symbol", clean.symbol_name);
    m_lastGlobalScanTime = {};
    invalidateReuseCacheLocked();
    return persistSymbolRow(clean, out_err);
}

namespace
{

bool RemoveTopLevelSymbolFromKiCadSymFile(const std::filesystem::path& symPath,
                                          std::string_view             targetSymName,
                                          std::string*                 outErr)
{
    std::error_code ec;
    if (symPath.empty() || !std::filesystem::is_regular_file(symPath, ec))
    {
        return true;
    }
    std::ifstream ifs(symPath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (outErr) *outErr = "无法打开符号库文件: " + PathToUtf8String(symPath);
        return false;
    }
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();

    const std::string targetLow = ToLowerAscii(TrimAscii(targetSymName));
    if (targetLow.empty()) return true;

    bool        removedAny = false;
    std::size_t pos        = 0;
    while ((pos = content.find("(symbol \"", pos)) != std::string::npos)
    {
        std::string_view blk;
        std::size_t      endPos = 0;
        if (!TryExtractSubExpr(content, pos, blk, endPos))
        {
            pos += 9;
            continue;
        }
        const std::size_t ne = blk.find('"', 9);
        if (ne == std::string_view::npos)
        {
            pos = endPos;
            continue;
        }
        const std::string symName(blk.substr(9, ne - 9));
        int               dummyUnit = 0;
        if (ParseStrictKiCadSubUnitDb(symName, dummyUnit))
        {
            pos = endPos;
            continue;
        }
        if (ToLowerAscii(symName) == targetLow)
        {
            std::size_t eraseStart = pos;
            while (eraseStart > 0 && (content[eraseStart - 1] == ' ' || content[eraseStart - 1] == '\t'))
            {
                --eraseStart;
            }
            std::size_t eraseEnd = endPos;
            if (eraseEnd < content.size() && content[eraseEnd] == '\r') ++eraseEnd;
            if (eraseEnd < content.size() && content[eraseEnd] == '\n') ++eraseEnd;
            content.erase(eraseStart, eraseEnd - eraseStart);
            pos        = eraseStart;
            removedAny = true;
        }
        else
        {
            pos = endPos;
        }
    }
    if (!removedAny) return true;
    return WriteTextFileBinary(symPath, content, outErr);
}

}  // namespace

bool PartsDatabase::DeleteGlobalSymbol(std::string_view             symbol_id,
                                       std::string*                 out_err,
                                       const std::filesystem::path& lib_root)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low     = ToLowerAscii(TrimAscii(symbol_id));
    const std::string itemLow = ToLowerAscii(StripLibPrefix(low));
    auto it = std::find_if(m_symbols.begin(), m_symbols.end(),
                           [&](const SymbolRecord& s) { return ToLowerAscii(s.symbol_id) == low; });
    if (it == m_symbols.end() && !itemLow.empty())
    {
        it = std::find_if(m_symbols.begin(), m_symbols.end(),
                          [&](const SymbolRecord& s) { return ToLowerAscii(s.symbol_name) == itemLow; });
    }
    if (it == m_symbols.end())
    {
        if (out_err) *out_err = "未找到目标全局符号";
        return false;
    }

    const SymbolRecord recCopy = *it;
    bool               isBuiltinSym = (recCopy.source_kind == "builtin");
    std::string        tombSymId    = recCopy.symbol_id;
    if (!isBuiltinSym)
    {
        const std::string recIdLow = ToLowerAscii(recCopy.symbol_id);
        for (const auto& bs : BuiltinSymbolCatalog())
        {
            if (ToLowerAscii(bs.symbol_id) == recIdLow)
            {
                isBuiltinSym = true;
                tombSymId    = bs.symbol_id;
                break;
            }
        }
    }
    if (isBuiltinSym)
    {
        (void)recordDeletedBuiltinLocked("symbol", tombSymId);
    }

    // Remove the actual (symbol ...) block from the disk .kicad_sym file
    std::filesystem::path symLibPath = recCopy.disk_sym_lib_path;
    std::error_code       ec;
    if ((symLibPath.empty() || !std::filesystem::is_regular_file(symLibPath, ec)) && !lib_root.empty() && !recCopy.lib_nick.empty())
    {
        const auto cand = lib_root / "symbols" / (recCopy.lib_nick + ".kicad_sym");
        if (std::filesystem::is_regular_file(cand, ec)) symLibPath = cand;
    }
    if (!symLibPath.empty())
    {
        std::string diskErr;
        (void)RemoveTopLevelSymbolFromKiCadSymFile(symLibPath, recCopy.symbol_name, &diskErr);
    }

    m_symbols.erase(it);
    m_lastGlobalScanTime = {};
    invalidateReuseCacheLocked();
    return deleteSymbolRow(recCopy.symbol_id, out_err);
}

bool PartsDatabase::DeleteGlobalFootprint(std::string_view             footprint_id,
                                          std::string*                 out_err,
                                          const std::filesystem::path& lib_root)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(footprint_id));
    auto it = std::find_if(m_footprints.begin(), m_footprints.end(),
                           [&](const FootprintRecord& f) {
                               return ToLowerAscii(f.footprint_id) == low || ToLowerAscii(f.kicad_fpid) == low;
                           });
    if (it == m_footprints.end())
    {
        if (out_err) *out_err = "未找到目标全局封装";
        return false;
    }

    const FootprintRecord recCopy     = *it;
    bool                  isBuiltinFp = (recCopy.source_kind == "builtin");
    std::string           tombFpId    = recCopy.footprint_id;
    if (!isBuiltinFp)
    {
        const std::string recFpLow   = ToLowerAscii(recCopy.footprint_id);
        const std::string recFpidLow = ToLowerAscii(recCopy.kicad_fpid);
        for (const auto& bf : m_builtinFootprints)
        {
            if (ToLowerAscii(bf.footprint_id) == recFpLow ||
                (!recFpidLow.empty() && ToLowerAscii(bf.kicad_fpid) == recFpidLow))
            {
                isBuiltinFp = true;
                tombFpId    = bf.footprint_id;
                break;
            }
        }
    }
    if (isBuiltinFp)
    {
        (void)recordDeletedBuiltinLocked("footprint", tombFpId);
    }

    // Delete the actual .kicad_mod file on disk if located
    std::filesystem::path modPath = recCopy.disk_mod_path;
    std::error_code       ec;
    if ((modPath.empty() || !std::filesystem::is_regular_file(modPath, ec)) && !lib_root.empty())
    {
        std::string libNick;
        std::string fpStem = recCopy.footprint_id;
        if (const std::size_t col = recCopy.kicad_fpid.find(':'); col != std::string::npos)
        {
            libNick = recCopy.kicad_fpid.substr(0, col);
            fpStem  = recCopy.kicad_fpid.substr(col + 1);
        }
        else
        {
            libNick = StandardFpLibNickForFamily(recCopy.package_family);
        }
        const auto cand = lib_root / "footprints" / (libNick + ".pretty") / (fpStem + ".kicad_mod");
        if (std::filesystem::is_regular_file(cand, ec)) modPath = cand;
    }
    if (!modPath.empty() && std::filesystem::is_regular_file(modPath, ec))
    {
        std::filesystem::remove(modPath, ec);
    }

    m_footprints.erase(it);
    m_lastGlobalScanTime         = {};
    m_lastExternalPrettyScanTime = {};
    invalidateReuseCacheLocked();
    return deleteFootprintRow(recCopy.footprint_id, out_err);
}

bool PartsDatabase::UpdatePartMarketInfo(std::string_view part_id,
                                         int              lcsc_stock,
                                         double           lcsc_price_cny,
                                         std::string_view price_tiers_json,
                                         std::string_view datasheet_url,
                                         std::string_view image_url,
                                         std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    for (auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            if (lcsc_stock >= 0) p.lcsc_stock = lcsc_stock;
            if (lcsc_price_cny > 0.0) p.lcsc_price_cny = lcsc_price_cny;
            if (!price_tiers_json.empty()) p.price_tiers_json = std::string(price_tiers_json);
            if (!datasheet_url.empty()) p.datasheet_url = std::string(datasheet_url);
            if (!image_url.empty()) p.image_url = std::string(image_url);
            p.market_updated_at = NowUnixSeconds();
            p.updated_at_epoch  = p.market_updated_at;
            return persistPartRow(p, out_err);
        }
    }
    if (out_err) *out_err = "未找到目标器件";
    return false;
}

bool PartsDatabase::UpsertCustomFootprint(const FootprintRecord& rec, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    return upsertCustomFootprintLocked(rec, out_err);
}

bool PartsDatabase::upsertCustomFootprintLocked(const FootprintRecord& rec, std::string* out_err)
{
    if (TrimAscii(rec.footprint_id).empty() || TrimAscii(rec.standard_code).empty())
    {
        if (out_err) *out_err = "封装 ID 与标准代码不能为空";
        return false;
    }
    FootprintRecord clean = rec;
    if (clean.source_kind.empty() || clean.source_kind == "builtin")
    {
        clean.source_kind = "user";
    }
    if (clean.kicad_fpid.empty())
    {
        clean.kicad_fpid = clean.footprint_id;
    }
    if (clean.display_name.empty())
    {
        clean.display_name = clean.standard_code;
    }
    if (clean.density_tier.empty())
    {
        clean.density_tier = ExtractFootprintDensityTier(clean.footprint_id);
    }
    if (clean.base_footprint_id.empty())
    {
        clean.base_footprint_id = StripFootprintDensitySuffix(clean.footprint_id);
    }
    if (clean.silk_width_mm <= 0.0) clean.silk_width_mm = 0.10;
    if (clean.geom_fingerprint.empty())
    {
        FootprintGeometryHint gh;
        gh.mount_type = clean.mount_type;
        gh.pin_count  = clean.pin_count;
        gh.pitch_mm   = clean.pitch_mm;
        gh.body_w_mm  = clean.body_w_mm;
        gh.body_h_mm  = clean.body_h_mm;
        clean.geom_fingerprint = ComputeFootprintGeometryFingerprint(gh);
    }

    clean.updated_at_epoch = NowUnixSeconds();
    auto it = std::find_if(m_footprints.begin(), m_footprints.end(),
                           [&](const FootprintRecord& f) { return ToLowerAscii(f.footprint_id) == ToLowerAscii(clean.footprint_id); });
    if (it != m_footprints.end())
    {
        clean.revision = std::max(1, it->revision) + 1;
        *it = clean;
    }
    else
    {
        clean.revision = std::max(1, clean.revision);
        m_footprints.push_back(clean);
    }
    clearDeletedBuiltinLocked("footprint", clean.footprint_id);
    if (!clean.kicad_fpid.empty())
    {
        clearDeletedBuiltinLocked("footprint", clean.kicad_fpid);
        clearDeletedBuiltinLocked("footprint", StripLibPrefix(clean.kicad_fpid));
    }
    m_lastGlobalScanTime         = {};
    m_lastExternalPrettyScanTime = {};
    invalidateReuseCacheLocked();
    return persistFootprintRow(clean, out_err);
}

bool PartsDatabase::UpsertCustomPart(const PartRecord& rec, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    return upsertCustomPartLocked(rec, out_err);
}

bool PartsDatabase::upsertCustomPartLocked(const PartRecord& rec, std::string* out_err)
{
    if (TrimAscii(rec.part_id).empty() || TrimAscii(rec.value).empty())
    {
        if (out_err) *out_err = "物料编码 (Part ID) 与参数值 (Value) 不能为空";
        return false;
    }
    PartRecord clean       = rec;
    clean.is_user_custom   = true;
    clean.updated_at_epoch = NowUnixSeconds();
    if (clean.sync_source.empty() || clean.sync_source == "builtin")
    {
        clean.sync_source = "user";
    }
    if (clean.title.empty())
    {
        clean.title = clean.value + (clean.package_code.empty() ? "" : (" (" + clean.package_code + ")"));
    }
    if (clean.purchase_url.empty() && !clean.lcsc_part.empty())
    {
        clean.purchase_url = "https://so.szlcsc.com/global.html?k=" + clean.lcsc_part;
    }
    if (clean.height_mm <= 0.0 && !clean.footprint_id.empty())
    {
        if (const FootprintRecord* fp = findFootprintLocked(clean.footprint_id); fp && fp->body_z_mm > 0.0)
        {
            clean.height_mm = fp->body_z_mm;
        }
    }
    PopulatePartIndexedParameters(clean);

    auto it = std::find_if(m_parts.begin(), m_parts.end(),
                           [&](const PartRecord& p) { return ToLowerAscii(p.part_id) == ToLowerAscii(clean.part_id); });
    if (it != m_parts.end())
    {
        clean.revision = std::max(1, it->revision) + 1;
        *it = clean;
    }
    else
    {
        clean.revision = std::max(1, clean.revision);
        m_parts.insert(m_parts.begin(), clean);
    }
    clearDeletedBuiltinLocked("part", clean.part_id);
    invalidateReuseCacheLocked();
    return persistPartRow(clean, out_err);
}

SchematicSyncEvaluation PartsDatabase::EvaluateSchematicSyncStatus(const SchematicComponentSyncInput& input) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return evaluateSchematicSyncStatusLocked(input);
}

SchematicSyncEvaluation PartsDatabase::evaluateSchematicSyncStatusLocked(const SchematicComponentSyncInput& input) const
{
    SchematicSyncEvaluation ev;
    const PartRecord*       matched = nullptr;

    // First detect copy-edit stale conflict (User copied a component and edited Value/Footprint while stale LCSC/MPN remained)
    const auto rematch = matchByValueAndFootprintLocked(
        input.ref.empty() ? input.lib_id : input.ref,
        input.value, input.footprint,
        input.lcsc_part, input.mpn, input.part_id, input.specs);
    if (rematch.has_stale_conflict)
    {
        ev.state           = SchematicSyncStateKind::StaleCopyConflict;
        ev.matched_part_id = rematch.best_match ? rematch.best_match->part_id : std::string();
        ev.db_revision     = rematch.best_match ? std::max(1, rematch.best_match->revision) : 0;
        std::string recTag;
        if (rematch.best_match)
        {
            recTag = " → 推荐:" + (!rematch.best_match->lcsc_part.empty() ? rematch.best_match->lcsc_part : rematch.best_match->mpn);
        }
        ev.diff_summary = (!rematch.conflict_reason.empty() ? rematch.conflict_reason : "料号与值/封装冲突") + recTag;
        return ev;
    }

    if (!TrimAscii(input.part_id).empty())
    {
        matched = findPartLocked(input.part_id);
    }
    if (!matched && (!TrimAscii(input.lcsc_part).empty() || !TrimAscii(input.mpn).empty()))
    {
        const std::string lcLow  = ToLowerAscii(TrimAscii(input.lcsc_part));
        const std::string mpnLow = ToLowerAscii(TrimAscii(input.mpn));
        for (const auto& p : m_parts)
        {
            if ((!lcLow.empty() && ToLowerAscii(TrimAscii(p.lcsc_part)) == lcLow) ||
                (!mpnLow.empty() && ToLowerAscii(TrimAscii(p.mpn)) == mpnLow))
            {
                matched = &p;
                if (p.is_user_custom) break;
            }
        }
    }
    if (!matched)
    {
        matched = matchBestPartLocked(input.ref.empty() ? input.lib_id : input.ref,
                                      input.value, input.footprint, input.lcsc_part, input.mpn);
    }
    if (!matched)
    {
        ev.state        = SchematicSyncStateKind::Unlinked;
        ev.diff_summary = "未入库";
        return ev;
    }

    ev.matched_part_id = matched->part_id;
    ev.db_revision     = std::max(1, matched->revision);

    std::vector<std::string> diffs;
    auto cmpField = [&](const char* label, std::string_view schVal, std::string_view dbVal, bool normalizePkg = false)
    {
        const std::string a = normalizePkg ? NormalizePackageToken(schVal) : ToLowerAscii(TrimAscii(schVal));
        const std::string b = normalizePkg ? NormalizePackageToken(dbVal) : ToLowerAscii(TrimAscii(dbVal));
        if (!a.empty() && a != b) diffs.push_back(label);
    };
    const ParsedComponentSpec parsedSch = ParseComponentValueAndSpecs(
        input.ref.empty() ? input.lib_id : input.ref, input.value, input.footprint, input.specs);
    const std::string schPrimaryNorm = !parsedSch.primary_value_norm.empty()
                                           ? parsedSch.primary_value_norm
                                           : NormalizeComponentValueToken(input.value);
    const std::string dbPrimaryNorm  = NormalizeComponentValueToken(matched->value);
    if (!schPrimaryNorm.empty() && !dbPrimaryNorm.empty() && schPrimaryNorm != dbPrimaryNorm &&
        ToLowerAscii(TrimAscii(input.value)) != ToLowerAscii(TrimAscii(matched->mpn)))
    {
        diffs.push_back("值");
    }
    if (parsedSch.voltage_from_value && parsedSch.voltage_v > 0.0 && matched->voltage_rating_v > 0.0)
    {
        const double tolV = std::max(0.2, parsedSch.voltage_v * 0.05);
        if (std::abs(parsedSch.voltage_v - matched->voltage_rating_v) > tolV)
        {
            diffs.push_back("耐压");
        }
    }
    if (!TrimAscii(input.footprint).empty() &&
        ToLowerAscii(TrimAscii(input.footprint)) != ToLowerAscii(TrimAscii(matched->footprint_id)))
    {
        const std::string fpShortSch = NormalizePackageToken(input.footprint);
        const std::string fpShortDb  = NormalizePackageToken(matched->footprint_id);
        if (fpShortSch != fpShortDb || TrimAscii(matched->footprint_id).empty())
            diffs.push_back("封装");
    }
    cmpField("LCSC", input.lcsc_part, matched->lcsc_part);
    cmpField("MPN", input.mpn, matched->mpn);
    cmpField("厂商", input.manufacturer, matched->manufacturer);
    cmpField("规格", input.specs, matched->specs);

    if (diffs.empty())
    {
        ev.state        = SchematicSyncStateKind::Synced;
        ev.diff_summary = "已同步 v" + std::to_string(ev.db_revision);
    }
    else
    {
        ev.state = SchematicSyncStateKind::SchematicDiffers;
        std::ostringstream os;
        os << "差异(";
        for (size_t i = 0; i < diffs.size(); ++i)
        {
            if (i > 0) os << "/";
            os << diffs[i];
        }
        os << ")";
        ev.diff_summary = os.str();
    }
    return ev;
}

bool PartsDatabase::WritebackFromSchematicComponent(const SchematicComponentSyncInput& input,
                                                    std::string*                       out_part_id,
                                                    int*                               out_new_revision,
                                                    std::string*                       out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string val = TrimAscii(input.value);
    if (val.empty())
    {
        if (out_err) *out_err = "原理图器件参数值 (Value) 为空，无法回写本地物料库";
        return false;
    }

    const SchematicSyncEvaluation eval = evaluateSchematicSyncStatusLocked(input);
    PartRecord rec;
    bool       foundExisting = false;

    if (!eval.matched_part_id.empty())
    {
        if (const PartRecord* ex = findPartLocked(eval.matched_part_id))
        {
            rec           = *ex;
            foundExisting = true;
        }
    }

    if (!foundExisting)
    {
        const std::string baseTok = !TrimAscii(input.mpn).empty()
                                        ? SanitizePartIdToken(input.mpn)
                                        : (!TrimAscii(input.lcsc_part).empty()
                                               ? SanitizePartIdToken(input.lcsc_part)
                                               : SanitizePartIdToken(val + "_" + NormalizePackageToken(input.footprint)));
        rec.part_id      = "USR_" + baseTok;
        rec.category     = InferCategoryFromRefOrLib(input.ref, input.lib_id);
        rec.jlcpcb_class = "Extended";
    }
    else if (!rec.is_user_custom)
    {
        // Preserve immutable built-in seed row under its original ID if user only changed minor fields?
        // UpsertCustomPart keeps user override on same part_id so subsequent MatchBestPart/BOM resolves immediately!
        rec.is_user_custom = true;
    }

    rec.value = val;
    if (!TrimAscii(input.lib_id).empty()) rec.symbol_lib_id = TrimAscii(input.lib_id);
    if (!TrimAscii(input.footprint).empty())
    {
        rec.footprint_id = TrimAscii(input.footprint);
        const std::string pkgNorm = NormalizePackageToken(rec.footprint_id);
        if (!pkgNorm.empty()) rec.package_code = pkgNorm;
    }
    if (!TrimAscii(input.package_code).empty()) rec.package_code = TrimAscii(input.package_code);
    if (!TrimAscii(input.lcsc_part).empty()) rec.lcsc_part = TrimAscii(input.lcsc_part);
    if (!TrimAscii(input.mpn).empty()) rec.mpn = TrimAscii(input.mpn);
    if (!TrimAscii(input.manufacturer).empty()) rec.manufacturer = TrimAscii(input.manufacturer);
    if (!TrimAscii(input.specs).empty()) rec.specs = TrimAscii(input.specs);
    if (!TrimAscii(input.datasheet_url).empty()) rec.datasheet_url = TrimAscii(input.datasheet_url);

    rec.title       = rec.value + (rec.package_code.empty() ? "" : (" (" + rec.package_code + ")"));
    rec.sync_source = "schematic_writeback";
    rec.keywords    = rec.value + " " + rec.mpn + " " + rec.lcsc_part + " " + rec.manufacturer + " " + rec.package_code;

    if (!upsertCustomPartLocked(rec, out_err))
    {
        return false;
    }
    if (const PartRecord* saved = findPartLocked(rec.part_id))
    {
        if (out_part_id) *out_part_id = saved->part_id;
        if (out_new_revision) *out_new_revision = saved->revision;
    }
    return true;
}

bool PartsDatabase::DeleteCustomPart(std::string_view part_id, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    auto it = std::find_if(m_parts.begin(), m_parts.end(),
                           [&](const PartRecord& p) { return ToLowerAscii(p.part_id) == low; });
    if (it == m_parts.end())
    {
        if (out_err) *out_err = "未找到目标器件记录";
        return false;
    }
    const std::string exactId  = it->part_id;
    bool              wasBuilt = !it->is_user_custom;
    if (!wasBuilt)
    {
        const std::string exactLow = ToLowerAscii(exactId);
        for (const auto& bp : BuiltinPartsCatalog())
        {
            if (ToLowerAscii(bp.part_id) == exactLow)
            {
                wasBuilt = true;
                break;
            }
        }
    }
    if (wasBuilt)
    {
        (void)recordDeletedBuiltinLocked("part", exactId);
    }
    m_parts.erase(it);
    (void)deleteAlternatesForPartLocked(exactId);
    invalidateReuseCacheLocked();
    return deletePartRow(exactId, out_err);
}

bool PartsDatabase::SetPartCategory(std::string_view part_id,
                                    std::string_view category_or_subcat,
                                    std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low    = ToLowerAscii(TrimAscii(part_id));
    const std::string catLow = ToLowerAscii(TrimAscii(category_or_subcat));
    if (catLow.empty())
    {
        if (out_err) *out_err = "目标分类不能为空";
        return false;
    }
    for (auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            const std::size_t sl = catLow.find('/');
            if (sl != std::string::npos)
            {
                p.category    = catLow.substr(0, sl);
                p.subcategory = catLow;
            }
            else
            {
                p.category = catLow;
                p.subcategory.clear();
                PopulatePartIndexedParameters(p);
            }
            p.is_user_custom   = true;
            p.updated_at_epoch = NowUnixSeconds();
            p.revision         = std::max(1, p.revision) + 1;
            return persistPartRow(p, out_err);
        }
    }
    if (out_err) *out_err = "未找到目标器件";
    return false;
}

int PartsDatabase::DeletedBuiltinCount() const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return static_cast<int>(m_deletedBuiltins.size());
}

bool PartsDatabase::RestoreAllDeletedBuiltins(const std::filesystem::path& lib_root,
                                              int*                         out_restored_count,
                                              std::string*                 out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const int prevCount = static_cast<int>(m_deletedBuiltins.size());
    m_deletedBuiltins.clear();

#if defined(LIXTEEN_HAS_SQLITE3)
    if (sqlite3* db = static_cast<sqlite3*>(m_sqlite))
    {
        sqlite3_exec(db, "DELETE FROM deleted_builtins;", nullptr, nullptr, nullptr);
    }
#endif

    // Re-seed missing built-in disk footprints & symbols non-destructively!
    if (!lib_root.empty())
    {
        // Invalidate the cold-start stock export stamp so deleted builtin files are re-seeded now.
        std::error_code stampEc;
        std::filesystem::remove(lib_root / ".lixteen_stock_stamp", stampEc);

        // Re-create missing .kicad_mod & .step files (never overwrites user-edited files)
        (void)ExportBuiltinStockLibraries(lib_root, out_err, false);

        // Also re-insert any missing built-in symbols into existing LX_SYM_*.kicad_sym files
        const std::filesystem::path symbolsDir = lib_root / "symbols";
        std::map<std::string, std::vector<lixteen::agent::SynthSymbolSpec>> missingByLib;
        for (const auto& bs : BuiltinSymbolCatalog())
        {
            const std::filesystem::path symPath = symbolsDir / (bs.lib_nick + ".kicad_sym");
            std::string                 existingTxt;
            {
                std::ifstream ifs(symPath, std::ios::binary);
                if (ifs.is_open())
                    existingTxt.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            }
            const std::string needle = "(symbol \"" + bs.symbol_name + "\"";
            if (existingTxt.find(needle) == std::string::npos)
            {
                lixteen::agent::SynthSymbolSpec sp;
                if (lixteen::agent::TryBuildBuiltinSymbolSpec(bs.symbol_name, sp))
                {
                    if (!sp.default_footprint.empty() && sp.default_footprint.find(':') == std::string::npos)
                    {
                        sp.default_footprint = NormalizeFootprintNameToLixteenStandard(sp.default_footprint).full_fpid;
                    }
                    missingByLib[bs.lib_nick].push_back(std::move(sp));
                }
            }
        }
        for (const auto& [libNick, specs] : missingByLib)
        {
            if (!specs.empty())
            {
                (void)lixteen::agent::UpsertSymbolsIntoKiCadSymLib(symbolsDir / (libNick + ".kicad_sym"), specs, nullptr);
            }
        }
    }

    seedCategoriesIntoMemoryAndDb();
    seedBuiltinsIntoMemoryAndDb();
    syncPartHeightsFromFootprintsLocked();
    seedPrimaryAlternatesIfEmpty();
    m_lastGlobalScanTime         = {};
    m_lastExternalPrettyScanTime = {};
    invalidateReuseCacheLocked();
    if (out_restored_count) *out_restored_count = prevCount;
    return true;
}

bool PartsDatabase::SetPartFavorite(std::string_view part_id, bool favorite)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    for (auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            p.is_favorite = favorite;
            return persistPartRow(p, nullptr);
        }
    }
    return false;
}

bool PartsDatabase::SetPartVerifyStatus(std::string_view part_id,
                                        std::string_view verify_status,
                                        std::string_view verified_note,
                                        std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    const std::string st  = ToLowerAscii(TrimAscii(verify_status));
    if (st != "verified" && st != "unverified" && st != "error")
    {
        if (out_err) *out_err = "无效校验状态";
        return false;
    }
    for (auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            p.verify_status    = st;
            p.verified_note    = TrimAscii(verified_note);
            p.updated_at_epoch = NowUnixSeconds();
            return persistPartRow(p, out_err);
        }
    }
    if (out_err) *out_err = "未找到目标器件";
    return false;
}

bool PartsDatabase::SetSymbolVerifyStatus(std::string_view symbol_id,
                                          std::string_view verify_status,
                                          std::string_view verified_note,
                                          std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(symbol_id));
    const std::string st  = ToLowerAscii(TrimAscii(verify_status));
    if (st != "verified" && st != "unverified" && st != "error")
    {
        if (out_err) *out_err = "无效校验状态";
        return false;
    }
    for (auto& s : m_symbols)
    {
        if (ToLowerAscii(s.symbol_id) == low || ToLowerAscii(s.symbol_name) == low)
        {
            s.verify_status    = st;
            s.verified_note    = TrimAscii(verified_note);
            s.updated_at_epoch = NowUnixSeconds();
            return persistSymbolRow(s, out_err);
        }
    }
    if (out_err) *out_err = "未找到目标符号";
    return false;
}

bool PartsDatabase::SetFootprintVerifyStatus(std::string_view footprint_id,
                                             std::string_view verify_status,
                                             std::string_view verified_note,
                                             std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(footprint_id));
    const std::string st  = ToLowerAscii(TrimAscii(verify_status));
    if (st != "verified" && st != "unverified" && st != "error")
    {
        if (out_err) *out_err = "无效校验状态";
        return false;
    }
    for (auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == low || ToLowerAscii(f.kicad_fpid) == low)
        {
            f.verify_status    = st;
            f.verified_note    = TrimAscii(verified_note);
            f.updated_at_epoch = NowUnixSeconds();
            return persistFootprintRow(f, out_err);
        }
    }
    if (out_err) *out_err = "未找到目标封装";
    return false;
}

bool PartsDatabase::persistCategoryRow(const PartCategoryRecord& rec, std::string* out_err)
{
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    const char* sql = "INSERT OR REPLACE INTO part_categories("
                      "code, parent_code, display_name, sort_order, is_builtin, sym_lib_nick, facet_keys_json) "
                      "VALUES(?,?,?,?,?,?,?);";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    auto bindStr = [&](int idx, const std::string& val) {
        sqlite3_bind_text(st, idx, val.c_str(), static_cast<int>(val.size()), SQLITE_TRANSIENT);
    };
    bindStr(1, rec.code);
    bindStr(2, rec.parent_code);
    bindStr(3, rec.display_name);
    sqlite3_bind_int(st, 4, rec.sort_order);
    sqlite3_bind_int(st, 5, rec.is_builtin ? 1 : 0);
    bindStr(6, rec.sym_lib_nick);
    bindStr(7, rec.facet_keys_json);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)rec;
    (void)out_err;
    return true;
#endif
}

bool PartsDatabase::deleteCategoryRow(std::string_view code, std::string* out_err)
{
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM part_categories WHERE code = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    sqlite3_bind_text(st, 1, code.data(), static_cast<int>(code.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)code;
    (void)out_err;
    return true;
#endif
}

std::vector<PartCategoryRecord> PartsDatabase::ListCategories() const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return m_categories;
}

std::optional<PartCategoryRecord> PartsDatabase::FindCategory(std::string_view code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(code));
    for (const auto& c : m_categories)
    {
        if (ToLowerAscii(c.code) == low) return c;
    }
    return std::nullopt;
}

bool PartsDatabase::UpsertCategory(const PartCategoryRecord& rec, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    PartCategoryRecord clean = rec;
    clean.code         = ToLowerAscii(TrimAscii(clean.code));
    clean.parent_code  = ToLowerAscii(TrimAscii(clean.parent_code));
    clean.display_name = TrimAscii(clean.display_name);
    if (clean.code.empty() || clean.display_name.empty())
    {
        if (out_err) *out_err = "分类编码和显示名称不能为空";
        return false;
    }
    if (clean.sym_lib_nick.empty()) clean.sym_lib_nick = kLxSymUser;

    auto it = std::find_if(m_categories.begin(), m_categories.end(),
                           [&](const PartCategoryRecord& c) { return ToLowerAscii(c.code) == clean.code; });
    if (it != m_categories.end())
    {
        clean.is_builtin = it->is_builtin;
        *it = clean;
    }
    else
    {
        if (clean.sort_order <= 0) clean.sort_order = 500;
        m_categories.push_back(clean);
        std::sort(m_categories.begin(), m_categories.end(), [](const PartCategoryRecord& a, const PartCategoryRecord& b) {
            if (a.sort_order != b.sort_order) return a.sort_order < b.sort_order;
            return a.code < b.code;
        });
    }
    clearDeletedBuiltinLocked("category", clean.code);
    return persistCategoryRow(clean, out_err);
}

bool PartsDatabase::DeleteCategoryAndMigrateParts(std::string_view code,
                                                  std::string_view target_category_code,
                                                  std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(code));
    if (low == "custom")
    {
        if (out_err) *out_err = "基础兜底分类 custom 不可删除";
        return false;
    }
    auto it = std::find_if(m_categories.begin(), m_categories.end(),
                           [&](const PartCategoryRecord& c) { return ToLowerAscii(c.code) == low; });
    if (it == m_categories.end())
    {
        if (out_err) *out_err = "未找到目标分类";
        return false;
    }

    const std::string exactCode  = it->code;
    const bool        wasBuiltin = it->is_builtin;
    if (wasBuiltin)
    {
        (void)recordDeletedBuiltinLocked("category", exactCode);
    }
    m_categories.erase(it);
    (void)deleteCategoryRow(exactCode, out_err);

    // Also remove ALL child categories (including built-in subcategories) and tombstone built-ins cleanly
    std::vector<std::string> removedCodes = {low};
    for (auto cit = m_categories.begin(); cit != m_categories.end();)
    {
        if (ToLowerAscii(cit->parent_code) == low)
        {
            const std::string cLow = ToLowerAscii(cit->code);
            removedCodes.push_back(cLow);
            if (cit->is_builtin)
            {
                (void)recordDeletedBuiltinLocked("category", cit->code);
            }
            (void)deleteCategoryRow(cit->code, nullptr);
            cit = m_categories.erase(cit);
        }
        else
        {
            ++cit;
        }
    }

    std::string target = TrimAscii(target_category_code).empty() ? "custom" : ToLowerAscii(TrimAscii(target_category_code));
    for (const auto& rc : removedCodes)
    {
        if (target == rc)
        {
            target = "custom";
            break;
        }
    }

    for (auto& p : m_parts)
    {
        const std::string pCat = ToLowerAscii(p.category);
        const std::string pSub = ToLowerAscii(p.subcategory);
        bool hit = false;
        for (const auto& rc : removedCodes)
        {
            if (pCat == rc || pSub == rc) { hit = true; break; }
        }
        if (hit)
        {
            p.is_user_custom = true;
            p.category       = target;
            p.subcategory.clear();
            (void)persistPartRow(p, nullptr);
        }
    }
    return true;
}

int PartsDatabase::CountPartsInCategoryTree(std::string_view category_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(category_code));
    if (low.empty()) return static_cast<int>(m_parts.size());
    int cnt = 0;
    for (const auto& p : m_parts)
    {
        if (partMatchesCategoryTreeLocked(p, low)) ++cnt;
    }
    return cnt;
}

void PartsDatabase::syncPartHeightsFromFootprintsLocked()
{
    for (auto& p : m_parts)
    {
        if (p.height_mm > 0.0) continue;
        if (const FootprintRecord* fp = findFootprintLocked(p.footprint_id); fp && fp->body_z_mm > 0.0)
        {
            p.height_mm = fp->body_z_mm;
        }
        else if (const FootprintRecord* fp2 = findFootprintLocked(p.package_code); fp2 && fp2->body_z_mm > 0.0)
        {
            p.height_mm = fp2->body_z_mm;
        }
    }
}

bool PartsDatabase::persistAlternateRow(PartAlternateRecord& rec, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db)
    {
        if (rec.alt_id <= 0) rec.alt_id = static_cast<std::int64_t>(m_alternates.size() + 1);
        return true;
    }
    sqlite3_stmt* st = nullptr;
    const bool isUpdate = (rec.alt_id > 0);
    const char* sql = isUpdate
        ? "UPDATE part_alternates SET part_id=?, manufacturer=?, mpn=?, lcsc_part=?, jlcpcb_class=?, "
          "stock=?, unit_price_cny=?, price_tiers_json=?, datasheet_url=?, purchase_url=?, is_primary=?, "
          "updated_at_epoch=? WHERE alt_id=?;"
        : "INSERT INTO part_alternates(part_id, manufacturer, mpn, lcsc_part, jlcpcb_class, stock, "
          "unit_price_cny, price_tiers_json, datasheet_url, purchase_url, is_primary, updated_at_epoch) "
          "VALUES(?,?,?,?,?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    auto bindStr = [&](int idx, const std::string& val) {
        sqlite3_bind_text(st, idx, val.c_str(), static_cast<int>(val.size()), SQLITE_TRANSIENT);
    };
    bindStr(1, rec.part_id);
    bindStr(2, rec.manufacturer);
    bindStr(3, rec.mpn);
    bindStr(4, rec.lcsc_part);
    bindStr(5, rec.jlcpcb_class);
    sqlite3_bind_int(st, 6, rec.stock);
    sqlite3_bind_double(st, 7, rec.unit_price_cny);
    bindStr(8, rec.price_tiers_json);
    bindStr(9, rec.datasheet_url);
    bindStr(10, rec.purchase_url);
    sqlite3_bind_int(st, 11, rec.is_primary ? 1 : 0);
    sqlite3_bind_int64(st, 12, rec.updated_at_epoch);
    if (isUpdate) sqlite3_bind_int64(st, 13, rec.alt_id);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    if (!isUpdate) rec.alt_id = sqlite3_last_insert_rowid(db);
    return true;
#else
    if (rec.alt_id <= 0) rec.alt_id = static_cast<std::int64_t>(m_alternates.size() + 1);
    (void)out_err;
    return true;
#endif
}

bool PartsDatabase::deleteAlternateRow(std::int64_t alt_id, std::string* out_err)
{
    invalidateReuseCacheLocked();
#if defined(LIXTEEN_HAS_SQLITE3)
    sqlite3* db = static_cast<sqlite3*>(m_sqlite);
    if (!db) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM part_alternates WHERE alt_id = ?;", -1, &st, nullptr) != SQLITE_OK)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    sqlite3_bind_int64(st, 1, alt_id);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
    {
        if (out_err) *out_err = sqlite3_errmsg(db);
        return false;
    }
    return true;
#else
    (void)alt_id;
    (void)out_err;
    return true;
#endif
}

std::vector<PartAlternateRecord> PartsDatabase::GetPartAlternates(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    std::vector<PartAlternateRecord> out;
    for (const auto& a : m_alternates)
    {
        if (ToLowerAscii(a.part_id) == low) out.push_back(a);
    }
    std::stable_sort(out.begin(), out.end(), [](const PartAlternateRecord& a, const PartAlternateRecord& b) {
        if (a.is_primary != b.is_primary) return a.is_primary;
        return a.alt_id < b.alt_id;
    });
    return out;
}

int PartsDatabase::CountPartAlternates(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    ensureReuseCacheLocked();
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    if (low.empty()) return 0;
    std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
    const auto it = m_cachedAltCounts.find(low);
    return (it != m_cachedAltCounts.end()) ? it->second : 0;
}

bool PartsDatabase::UpsertPartAlternate(const PartAlternateRecord& alt,
                                        std::int64_t*              out_alt_id,
                                        std::string*               out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    PartAlternateRecord clean = alt;
    clean.part_id      = TrimAscii(clean.part_id);
    clean.manufacturer = TrimAscii(clean.manufacturer);
    clean.mpn          = TrimAscii(clean.mpn);
    clean.lcsc_part    = TrimAscii(clean.lcsc_part);
    if (clean.part_id.empty() || (clean.mpn.empty() && clean.lcsc_part.empty()))
    {
        if (out_err) *out_err = "替代料必须指定器件 ID 及型号或立创编号";
        return false;
    }
    if (clean.purchase_url.empty() && !clean.lcsc_part.empty())
    {
        clean.purchase_url = "https://so.szlcsc.com/global.html?k=" + clean.lcsc_part;
    }
    clean.updated_at_epoch = NowUnixSeconds();

    // Dedup existing alternate for same part by LCSC or (Manufacturer+MPN)
    if (clean.alt_id <= 0)
    {
        for (const auto& ex : m_alternates)
        {
            if (ToLowerAscii(ex.part_id) != ToLowerAscii(clean.part_id)) continue;
            const bool sameLcsc = !clean.lcsc_part.empty() && ToLowerAscii(ex.lcsc_part) == ToLowerAscii(clean.lcsc_part);
            const bool sameMpn  = !clean.mpn.empty() && ToLowerAscii(ex.mpn) == ToLowerAscii(clean.mpn) &&
                                  ToLowerAscii(ex.manufacturer) == ToLowerAscii(clean.manufacturer);
            if (sameLcsc || sameMpn)
            {
                clean.alt_id = ex.alt_id;
                break;
            }
        }
    }

    if (!persistAlternateRow(clean, out_err)) return false;

    auto it = std::find_if(m_alternates.begin(), m_alternates.end(),
                           [&](const PartAlternateRecord& a) { return a.alt_id == clean.alt_id; });
    if (it != m_alternates.end()) *it = clean;
    else m_alternates.push_back(clean);

    if (out_alt_id) *out_alt_id = clean.alt_id;

    if (clean.is_primary)
    {
        const std::string pidLow = ToLowerAscii(clean.part_id);
        for (auto& a : m_alternates)
        {
            if (ToLowerAscii(a.part_id) == pidLow && a.alt_id != clean.alt_id && a.is_primary)
            {
                a.is_primary = false;
                (void)persistAlternateRow(a, nullptr);
            }
        }
        for (auto& p : m_parts)
        {
            if (ToLowerAscii(p.part_id) == pidLow)
            {
                if (!clean.manufacturer.empty()) p.manufacturer = clean.manufacturer;
                if (!clean.mpn.empty()) p.mpn = clean.mpn;
                if (!clean.lcsc_part.empty()) p.lcsc_part = clean.lcsc_part;
                if (!clean.jlcpcb_class.empty()) p.jlcpcb_class = clean.jlcpcb_class;
                if (clean.stock >= 0) p.lcsc_stock = clean.stock;
                if (clean.unit_price_cny > 0.0) p.lcsc_price_cny = clean.unit_price_cny;
                if (!clean.datasheet_url.empty()) p.datasheet_url = clean.datasheet_url;
                if (!clean.purchase_url.empty()) p.purchase_url = clean.purchase_url;
                p.updated_at_epoch = clean.updated_at_epoch;
                (void)persistPartRow(p, nullptr);
                break;
            }
        }
    }
    return true;
}

bool PartsDatabase::SetPrimaryPartAlternate(std::string_view part_id,
                                            std::int64_t     alt_id,
                                            std::string*     out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    const std::string pidLow = ToLowerAscii(TrimAscii(part_id));
    PartAlternateRecord* chosen = nullptr;
    for (auto& a : m_alternates)
    {
        if (ToLowerAscii(a.part_id) == pidLow && a.alt_id == alt_id)
        {
            chosen = &a;
            break;
        }
    }
    if (!chosen)
    {
        if (out_err) *out_err = "未找到目标替代厂商记录";
        return false;
    }
    for (auto& a : m_alternates)
    {
        if (ToLowerAscii(a.part_id) != pidLow) continue;
        const bool want = (a.alt_id == alt_id);
        if (a.is_primary != want)
        {
            a.is_primary = want;
            (void)persistAlternateRow(a, nullptr);
        }
    }
    for (auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == pidLow)
        {
            p.manufacturer     = chosen->manufacturer;
            p.mpn              = chosen->mpn;
            p.lcsc_part        = chosen->lcsc_part;
            if (!chosen->jlcpcb_class.empty()) p.jlcpcb_class = chosen->jlcpcb_class;
            if (chosen->stock >= 0) p.lcsc_stock = chosen->stock;
            if (chosen->unit_price_cny > 0.0) p.lcsc_price_cny = chosen->unit_price_cny;
            if (!chosen->datasheet_url.empty()) p.datasheet_url = chosen->datasheet_url;
            if (!chosen->purchase_url.empty()) p.purchase_url = chosen->purchase_url;
            p.updated_at_epoch = NowUnixSeconds();
            return persistPartRow(p, out_err);
        }
    }
    return true;
}

bool PartsDatabase::DeletePartAlternate(std::int64_t alt_id, std::string* out_err)
{
    std::unique_lock<std::shared_mutex> lk(m_mutex);
    auto it = std::find_if(m_alternates.begin(), m_alternates.end(),
                           [&](const PartAlternateRecord& a) { return a.alt_id == alt_id; });
    if (it == m_alternates.end())
    {
        if (out_err) *out_err = "未找到目标替代厂商";
        return false;
    }
    if (it->is_primary)
    {
        if (out_err) *out_err = "主选厂商不可直接删除，请先切换其他替代料为主选";
        return false;
    }
    m_alternates.erase(it);
    return deleteAlternateRow(alt_id, out_err);
}


}  // namespace lixteen::library
