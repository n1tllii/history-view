#include "profile.hpp"

#include <SQLiteCpp/SQLiteCpp.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;
using Clock = std::chrono::system_clock;

namespace {

// SQLite ждёт путь в UTF-8 (важно для Windows с кириллицей в имени пользователя)
std::string toUtf8(const fs::path& p) {
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// RAII: копирует базу (и -wal/-shm) во временную папку, в деструкторе всё удаляет.
// Так можно читать историю, пока браузер держит оригинал заблокированным.
class TempDbCopy {
public:
    explicit TempDbCopy(const fs::path& src) {
        std::random_device rd;
        dir_ = fs::temp_directory_path() / ("histview_" + std::to_string(rd()));
        fs::create_directories(dir_);
        try {
            db_ = dir_ / "history.db";
            fs::copy_file(src, db_, fs::copy_options::overwrite_existing);
            for (const char* suffix : {"-wal", "-shm"}) {
                fs::path side = src;
                side += suffix;
                fs::path dst = db_;
                dst += suffix;
                std::error_code ec;
                if (fs::exists(side, ec)) fs::copy_file(side, dst, ec);
            }
        } catch (...) {
            cleanup();
            throw;
        }
    }
    ~TempDbCopy() { cleanup(); }
    TempDbCopy(const TempDbCopy&) = delete;
    TempDbCopy& operator=(const TempDbCopy&) = delete;

    const fs::path& dbPath() const { return db_; }

private:
    void cleanup() noexcept {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }
    fs::path dir_, db_;
};

Clock::time_point fromUnixMicros(std::int64_t us) {
    return Clock::time_point{std::chrono::duration_cast<Clock::duration>(std::chrono::microseconds(us))};
}

// Chrome: микросекунды от 1601-01-01 (WebKit time)
Clock::time_point chromeTime(std::int64_t webkitUs) {
    constexpr std::int64_t kEpochDeltaUs = 11644473600LL * 1000000LL;  // 1601 -> 1970
    if (webkitUs <= 0) return fromUnixMicros(0);
    return fromUnixMicros(webkitUs - kEpochDeltaUs);
}

// Firefox: микросекунды от 1970-01-01 (Unix time)
Clock::time_point firefoxTime(std::int64_t unixUs) {
    return fromUnixMicros(unixUs > 0 ? unixUs : 0);
}

// Общий код чтения: свой SQL и своя функция конвертации времени
template <class TimeConv>
std::vector<HistoryEntry> queryHistory(const fs::path& dbFile, const char* sql, TimeConv convert) {
    TempDbCopy copy(dbFile);
    // Работаем с КОПИЕЙ, поэтому READWRITE безопасен (нужен, чтобы SQLite мог
    // создать -shm для WAL-базы). Оригинал мы не трогаем.
    SQLite::Database db(toUtf8(copy.dbPath()), SQLite::OPEN_READWRITE);
    SQLite::Statement query(db, sql);

    std::vector<HistoryEntry> out;
    while (query.executeStep()) {
        HistoryEntry e;
        e.url         = query.getColumn(0).getText("");
        e.title       = query.getColumn(1).getText("");
        e.visit_count = query.getColumn(2).getInt();
        e.last_visit  = query.getColumn(3).isNull() ? fromUnixMicros(0)
                                                    : convert(query.getColumn(3).getInt64());
        out.push_back(std::move(e));
    }
    return out;
}

}  // namespace

std::vector<HistoryEntry> ChromeProfile::readHistory() {
    return queryHistory(profilePath_ / "History",
                        "SELECT url, title, visit_count, last_visit_time FROM urls",
                        chromeTime);
}

std::vector<HistoryEntry> FirefoxProfile::readHistory() {
    return queryHistory(profilePath_ / "places.sqlite",
                        "SELECT url, title, visit_count, last_visit_date FROM moz_places "
                        "WHERE visit_count > 0",
                        firefoxTime);
}

std::unique_ptr<BrowserProfile> detectProfile(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return nullptr;
    if (fs::is_regular_file(dir / "places.sqlite", ec)) return std::make_unique<FirefoxProfile>(dir);
    if (fs::is_regular_file(dir / "History", ec))       return std::make_unique<ChromeProfile>(dir);
    return nullptr;
}

std::vector<std::unique_ptr<BrowserProfile>> discoverProfiles(const fs::path& dir) {
    std::vector<std::unique_ptr<BrowserProfile>> result;
    if (auto p = detectProfile(dir)) {
        result.push_back(std::move(p));
        return result;
    }
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_directory(ec2)) continue;
        if (auto p = detectProfile(it->path())) result.push_back(std::move(p));
    }
    std::sort(result.begin(), result.end(),
              [](const auto& a, const auto& b) { return a->path() < b->path(); });
    return result;
}

std::string formatTime(Clock::time_point tp) {
    if (tp.time_since_epoch().count() == 0) return "-";  // даты нет
    std::time_t t = Clock::to_time_t(tp);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
    return buf;
}

SecurityMeta readSecurityMeta(const BrowserProfile& profile) {
    SecurityMeta meta;
    if (profile.browserName() != "Firefox") return meta;  // только Firefox: плоский известный формат

    // --- cookies.sqlite: читаем ТОЛЬКО столбец host, значение куки (value) не запрашиваем вовсе ---
    fs::path cookiesDb = profile.path() / "cookies.sqlite";
    std::error_code ec;
    if (fs::is_regular_file(cookiesDb, ec)) {
        meta.hasCookiesDb = true;
        try {
            TempDbCopy copy(cookiesDb);
            SQLite::Database db(toUtf8(copy.dbPath()), SQLite::OPEN_READWRITE);
            SQLite::Statement q(db, "SELECT host FROM moz_cookies");
            std::set<std::string> domains;
            int count = 0;
            while (q.executeStep()) {
                ++count;
                std::string host = q.getColumn(0).getText("");
                if (!host.empty() && host[0] == '.') host.erase(0, 1);  // ведущая точка в domain-cookie
                if (!host.empty()) domains.insert(host);
            }
            meta.cookieCount = count;
            meta.cookieDomains.assign(domains.begin(), domains.end());
        } catch (const std::exception&) {
            // база недоступна/повреждена - молча оставляем hasCookiesDb=true, cookieCount=0
        }
    }

    // --- logins.json: читаем ТОЛЬКО поле "hostname" (оно хранится в открытом виде).
    // Поля encryptedUsername / encryptedPassword не читаются и никуда не передаются. ---
    fs::path loginsFile = profile.path() / "logins.json";
    if (fs::is_regular_file(loginsFile, ec)) {
        meta.hasLoginsFile = true;
        try {
            std::ifstream in(loginsFile, std::ios::binary);
            std::ostringstream buf;
            buf << in.rdbuf();
            nlohmann::json j = nlohmann::json::parse(buf.str());
            std::set<std::string> hosts;
            int count = 0;
            if (j.contains("logins") && j["logins"].is_array()) {
                for (const auto& entry : j["logins"]) {
                    ++count;
                    if (entry.contains("hostname") && entry["hostname"].is_string())
                        hosts.insert(entry["hostname"].get<std::string>());
                }
            }
            meta.savedLoginsCount = count;
            meta.loginHostnames.assign(hosts.begin(), hosts.end());
        } catch (const std::exception&) {
            // файл не распарсился - оставляем hasLoginsFile=true, savedLoginsCount=0
        }
    }

    return meta;
}

std::string extractDomain(const std::string& url) {
    auto start = url.find("://");
    start = (start == std::string::npos) ? 0 : start + 3;
    auto end = url.find_first_of("/?#", start);
    std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (auto at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    if (auto colon = host.find(':'); colon != std::string::npos) host.erase(colon);
    if (host.rfind("www.", 0) == 0) host.erase(0, 4);
    return host;
}
