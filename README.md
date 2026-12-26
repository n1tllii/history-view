# histview — читалка истории браузера (C++17, SQLiteCpp, nlohmann/json)

## 1. Установка инструментов

### Linux (Ubuntu/Debian)
    sudo apt update
    sudo apt install build-essential cmake git

### Windows
1. Visual Studio 2022 Community (или Build Tools) с компонентом «Разработка классических приложений на C++».
2. CMake (https://cmake.org/download) — при установке выбрать «Add to PATH». Он также есть внутри Visual Studio.
3. Git (https://git-scm.com) — нужен, чтобы CMake скачал SQLiteCpp.

Проверка: `cmake --version`, `git --version`, `g++ --version` (Linux) или «x64 Native Tools Command Prompt» (Windows).

## 2. Сборка

### Linux
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j
    ./build/histview --help

### Windows (x64 Native Tools Command Prompt)
    cmake -S . -B build
    cmake --build build --config Release
    build\Release\histview.exe --help

Первая конфигурация скачивает SQLiteCpp и nlohmann/json (нужен интернет).
SQLite отдельно ставить не нужно: он идёт внутри SQLiteCpp.

## 3. Запуск
    ./build/histview                                  # стандартные пути, оба браузера
    ./build/histview --top 10 --domains
    ./build/histview --search github --days 30
    ./build/histview --chrome ~/.config/google-chrome --json out.json
    ./build/histview --firefox ~/.mozilla/firefox
    ./build/histview --firefox ~/.mozilla/firefox --privacy-info   # см. ниже

В --chrome / --firefox можно указать как сам профиль (…/Default), так и папку, где профили лежат
(…/google-chrome, …/firefox): подпапки перебираются автоматически.
Тип профиля определяется по файлам: `History` -> Chrome, `places.sqlite` -> Firefox.

## 3.1 `--privacy-info` (только для Firefox)

Показывает, сколько кук и сохранённых логинов лежит в профиле и к каким доменам они относятся:
только счётчики и имена доменов. Сами значения кук (сессионные токены и т.п.) и пароли —
даже в зашифрованном виде — программа не читает и никуда не выводит. Расшифровать пароли
и так нельзя без мастер-ключа NSS, привязанного к профилю (см. README ниже, п. «Теория»).

    ./build/histview --firefox ~/.mozilla/firefox/xxxxxxxx.default-release --privacy-info

## 4. Структура
    CMakeLists.txt     FetchContent: SQLiteCpp 3.3.2, nlohmann/json 3.11.3
    src/profile.hpp    HistoryEntry, BrowserProfile, ChromeProfile, FirefoxProfile, detectProfile
    src/profile.cpp    чтение БД, конвертация времени, RAII-копия базы
    src/paths.hpp      стандартные пути для Linux / Windows / macOS
    src/main.cpp       CLI, фильтры, вывод, статистика доменов, JSON
