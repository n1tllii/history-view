#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "paths.hpp"
#include "profile.hpp"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;
using Clock = std::chrono::system_clock;

struct Options {
    std::vector<fs::path> chrome, firefox;
    int         top = 20;
    std::string search;
    std::string jsonFile;
    int         days = 0;      // 0 = без фильтра по дате
    bool        domains = false;
    bool        privacyInfo = false;
    bool        help = false;
};

static void printUsage() {
    std::cout <<
        "Использование:\n"
        "  histview [--chrome <путь>]... [--firefox <путь>]... [--top N]\n"
        "           [--search <подстрока>] [--json <файл>] [--days N] [--domains]\n\n"
        "  --chrome <путь>     папка профиля Chrome (или папка, где лежат профили)\n"
        "  --firefox <путь>    папка профиля Firefox (или папка Profiles)\n"
        "  --top N             показать N самых посещаемых (по умолчанию 20)\n"
        "  --search <строка>   только записи, где строка есть в URL (без учёта регистра)\n"
        "  --json <файл>       выгрузить результат в JSON\n"
        "  --days N            только посещения за последние N дней\n"
        "  --domains           топ-10 доменов\n"
        "  --privacy-info      по Firefox-профилю: сколько сохранено кук и логинов\n"
        "                      и к каким доменам они относятся. Только счётчики и\n"
        "                      имена доменов - ни значений кук, ни паролей (даже в\n"
        "                      зашифрованном виде) программа не читает и не выводит.\n";
}

static int parsePositive(const std::string& s, const std::string& flag) {
    try {
        int v = std::stoi(s);
        if (v < 0) throw std::invalid_argument("");
        return v;
    } catch (const std::exception&) {
        throw std::invalid_argument("для " + flag + " нужно неотрицательное число, получено: " + s);
    }
}

static Options parseArgs(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("для " + a + " нужно значение");
            return argv[++i];
        };
        if      (a == "--chrome")  o.chrome.emplace_back(value());
        else if (a == "--firefox") o.firefox.emplace_back(value());
        else if (a == "--top")     o.top = parsePositive(value(), a);
        else if (a == "--search")  o.search = value();
        else if (a == "--json")    o.jsonFile = value();
        else if (a == "--days")    o.days = parsePositive(value(), a);
        else if (a == "--domains") o.domains = true;
        else if (a == "--privacy-info") o.privacyInfo = true;
        else if (a == "--help" || a == "-h") o.help = true;
        else throw std::invalid_argument("неизвестный аргумент: " + a);
    }
    return o;
}

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Убираем схему и обрезаем до n байт, не ломая UTF-8
static std::string shortUrl(std::string u, std::size_t n = 50) {
    for (const char* scheme : {"https://", "http://"})
        if (u.rfind(scheme, 0) == 0) { u.erase(0, std::string(scheme).size()); break; }
    if (u.size() <= n) return u;
    std::size_t cut = n - 3;
    while (cut > 0 && (static_cast<unsigned char>(u[cut]) & 0xC0) == 0x80) --cut;
    return u.substr(0, cut) + "...";
}

// Дополняем пробелами по числу СИМВОЛОВ (а не байт), чтобы кириллица не сбивала колонки
static std::string padRight(const std::string& s, std::size_t width) {
    std::size_t chars = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++chars;
    return chars >= width ? s : s + std::string(width - chars, ' ');
}

struct Section {
    std::string label;
    std::string browser;
    std::string folder;
    std::vector<HistoryEntry> entries;  // отфильтрованные и отсортированные
    SecurityMeta security;              // заполняется только с --privacy-info
};

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    Options opt;
    try {
        opt = parseArgs(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << "\n\n";
        printUsage();
        return 1;
    }
    if (opt.help) { printUsage(); return 0; }


    std::vector<fs::path> given = opt.chrome;
    given.insert(given.end(), opt.firefox.begin(), opt.firefox.end());
    const bool explicitPaths = !given.empty();
    if (!explicitPaths) given = defaultBrowserDirs();

    std::vector<std::unique_ptr<BrowserProfile>> profiles;
    std::set<fs::path> seen;
    for (const auto& dir : given) {
        auto found = discoverProfiles(dir);
        if (found.empty() && explicitPaths)
            std::cerr << "Предупреждение: в \"" << dir.string()
                      << "\" не найден профиль Chrome или Firefox, пропускаю\n";
        for (auto& p : found) {
            std::error_code ec;
            fs::path key = fs::weakly_canonical(p->path(), ec);
            if (ec) key = p->path();
            if (seen.insert(key).second) profiles.push_back(std::move(p));
        }
    }
    if (profiles.empty()) {
        std::cerr << "Профили браузеров не найдены. Укажите путь через --chrome / --firefox.\n";
        return 1;
    }


    const std::string needle = lower(opt.search);
    const auto cutoff = Clock::now() - std::chrono::hours(24LL * opt.days);

    std::vector<Section> sections;
    for (auto& p : profiles) {
        Section s;
        s.browser = p->browserName();
        s.folder  = p->path().filename().string();
        s.label   = "[" + s.browser + ": " + s.folder + "]";

        std::vector<HistoryEntry> all;
        try {
            all = p->readHistory();
        } catch (const std::exception& e) {
            std::cerr << "Предупреждение: " << s.label << ": не удалось прочитать историю ("
                      << e.what() << ")\n";
            continue;
        }
        for (auto& e : all) {
            if (!needle.empty() && lower(e.url).find(needle) == std::string::npos) continue;
            if (opt.days > 0 && e.last_visit < cutoff) continue;
            s.entries.push_back(std::move(e));
        }
        std::stable_sort(s.entries.begin(), s.entries.end(),
                         [](const HistoryEntry& a, const HistoryEntry& b) {
                             return a.visit_count > b.visit_count;
                         });
        if (opt.privacyInfo) {
            try {
                s.security = readSecurityMeta(*p);
            } catch (const std::exception& e) {
                std::cerr << "Предупреждение: " << s.label << ": --privacy-info не удался ("
                          << e.what() << ")\n";
            }
        }
        sections.push_back(std::move(s));
    }

    
    const std::size_t top = static_cast<std::size_t>(opt.top);
    for (const auto& s : sections) {
        std::cout << s.label << " " << s.entries.size() << " записей\n";
        for (std::size_t i = 0; i < s.entries.size() && i < top; ++i) {
            const auto& e = s.entries[i];
            std::cout << "  " << padRight(shortUrl(e.url), 52)
                      << std::right << std::setw(6) << e.visit_count << " посещений   "
                      << formatTime(e.last_visit) << "\n";
        }
        std::cout << "\n";
    }

    
    if (opt.domains) {
        struct Stat { long long visits = 0; int urls = 0; };
        std::unordered_map<std::string, Stat> stats;
        for (const auto& s : sections)
            for (const auto& e : s.entries) {
                std::string d = extractDomain(e.url);
                if (d.empty()) d = "(без домена)";
                stats[d].visits += e.visit_count;
                stats[d].urls   += 1;
            }
        std::vector<std::pair<std::string, Stat>> v(stats.begin(), stats.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            return a.second.visits > b.second.visits;
        });
        std::cout << "Топ-10 доменов:\n";
        for (std::size_t i = 0; i < v.size() && i < 10; ++i)
            std::cout << "  " << std::left << std::setw(35) << v[i].first
                      << std::right << std::setw(7) << v[i].second.visits << " посещений ("
                      << v[i].second.urls << " URL)\n";
        std::cout << "\n";
    }

    
    if (opt.privacyInfo) {
        bool any = false;
        for (const auto& s : sections) {
            if (s.browser != "Firefox") continue;
            any = true;
            std::cout << s.label << " приватность (только метаданные, без значений/паролей):\n";
            if (s.security.hasCookiesDb)
                std::cout << "  куки: " << s.security.cookieCount << " записей, доменов: "
                          << s.security.cookieDomains.size() << "\n";
            else
                std::cout << "  куки: файл cookies.sqlite не найден\n";
            if (s.security.hasLoginsFile)
                std::cout << "  сохранённые логины: " << s.security.savedLoginsCount
                          << ", доменов: " << s.security.loginHostnames.size() << "\n";
            else
                std::cout << "  сохранённые логины: файл logins.json не найден\n";
            if (!s.security.loginHostnames.empty()) {
                std::cout << "  сайты с сохранённым логином:\n";
                for (const auto& h : s.security.loginHostnames) std::cout << "    " << h << "\n";
            }
        }
        if (!any) std::cout << "--privacy-info поддерживается только для Firefox-профилей.\n";
        std::cout << "\n";
    }

    
    if (!opt.jsonFile.empty()) {
        nlohmann::json j;
        j["profiles"] = nlohmann::json::array();
        for (const auto& s : sections) {
            nlohmann::json entries = nlohmann::json::array();
            for (std::size_t i = 0; i < s.entries.size() && i < top; ++i) {
                const auto& e = s.entries[i];
                entries.push_back({{"url", e.url},
                                   {"title", e.title},
                                   {"visit_count", e.visit_count},
                                   {"last_visit", formatTime(e.last_visit)}});
            }
            nlohmann::json entry = {{"browser", s.browser},
                                    {"profile", s.folder},
                                    {"entries", entries}};
            if (opt.privacyInfo && s.browser == "Firefox") {
                entry["privacy_meta"] = {
                    {"cookie_count", s.security.cookieCount},
                    {"cookie_domains", s.security.cookieDomains},
                    {"saved_logins_count", s.security.savedLoginsCount},
                    {"login_hostnames", s.security.loginHostnames}};
            }
            j["profiles"].push_back(std::move(entry));
        }
        std::ofstream out{fs::path(opt.jsonFile)};
        if (!out) {
            std::cerr << "Ошибка: не удалось открыть файл для записи: " << opt.jsonFile << "\n";
            return 2;
        }
        out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
        std::cout << "JSON сохранён: " << opt.jsonFile << "\n";
    }
    return 0;
}
