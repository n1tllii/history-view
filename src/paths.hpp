#pragma once
#include <cstdlib>
#include <filesystem>
#include <vector>

// Стандартные папки, в которых нужно искать профили (для текущей ОС).
inline std::vector<std::filesystem::path> defaultBrowserDirs() {
    namespace fs = std::filesystem;
    auto env = [](const char* name) -> fs::path {
        const char* v = std::getenv(name);
        return v ? fs::path(v) : fs::path();
    };
    std::vector<fs::path> r;
#if defined(_WIN32)
    fs::path local = env("LOCALAPPDATA"), roaming = env("APPDATA");
    if (!local.empty())   r.push_back(local / "Google" / "Chrome" / "User Data");
    if (!roaming.empty()) r.push_back(roaming / "Mozilla" / "Firefox" / "Profiles");
#elif defined(__APPLE__)
    fs::path home = env("HOME");
    if (!home.empty()) {
        r.push_back(home / "Library" / "Application Support" / "Google" / "Chrome");
        r.push_back(home / "Library" / "Application Support" / "Firefox" / "Profiles");
    }
#else
    fs::path home = env("HOME");
    if (!home.empty()) {
        r.push_back(home / ".config" / "google-chrome");
        r.push_back(home / ".mozilla" / "firefox");
        r.push_back(home / "snap" / "firefox" / "common" / ".mozilla" / "firefox");           // Ubuntu snap
        r.push_back(home / ".var" / "app" / "org.mozilla.firefox" / ".mozilla" / "firefox");  // Flatpak
    }
#endif
    return r;
}
