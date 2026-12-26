#pragma once
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Общий, не зависящий от браузера тип записи
struct HistoryEntry {
    std::string url;
    std::string title;
    int         visit_count = 0;
    std::chrono::system_clock::time_point last_visit;  // уже нормализованное время
};

// Интерфейс профиля браузера
class BrowserProfile {
public:
    explicit BrowserProfile(std::filesystem::path p) : profilePath_(std::move(p)) {}
    virtual ~BrowserProfile() = default;

    virtual std::string browserName() const = 0;
    virtual std::vector<HistoryEntry> readHistory() = 0;

    const std::filesystem::path& path() const { return profilePath_; }

protected:
    std::filesystem::path profilePath_;
};

class ChromeProfile : public BrowserProfile {
public:
    using BrowserProfile::BrowserProfile;
    std::string browserName() const override { return "Chrome"; }
    std::vector<HistoryEntry> readHistory() override;
};

class FirefoxProfile : public BrowserProfile {
public:
    using BrowserProfile::BrowserProfile;
    std::string browserName() const override { return "Firefox"; }
    std::vector<HistoryEntry> readHistory() override;
};

// Метаданные о куках и сохранённых логинах — ТОЛЬКО счётчики и список доменов.
// Никаких значений кук и никаких паролей (даже зашифрованных) здесь нет и не будет:
// это сделано нарочно, чтобы программа оставалась читалкой истории, а не инструментом
// для кражи сессий/учётных данных.
struct SecurityMeta {
    bool hasCookiesDb     = false;
    bool hasLoginsFile    = false;
    int  cookieCount      = 0;
    int  savedLoginsCount = 0;
    std::vector<std::string> cookieDomains;   // уникальные, отсортированные
    std::vector<std::string> loginHostnames;  // уникальные, отсортированные (поле хранится в открытом виде)
};

// Работает только для Firefox-профиля (там есть cookies.sqlite и logins.json
// в известном плоском формате). Для прочих профилей вернёт SecurityMeta{} без данных.
SecurityMeta readSecurityMeta(const BrowserProfile& profile);

// Фабрика: тип определяется по содержимому папки. nullptr, если не профиль.
std::unique_ptr<BrowserProfile> detectProfile(const std::filesystem::path& dir);

// Если dir сам профиль - вернёт его; иначе проверит подпапки
// (так находятся Default, Profile 1... у Chrome и xxxx.default-release у Firefox).
std::vector<std::unique_ptr<BrowserProfile>> discoverProfiles(const std::filesystem::path& dir);

// Вспомогательные функции
std::string formatTime(std::chrono::system_clock::time_point tp);  // "2026-11-21 03:02"
std::string extractDomain(const std::string& url);
