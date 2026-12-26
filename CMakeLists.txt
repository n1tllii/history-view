cmake_minimum_required(VERSION 3.16)
project(histview LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# --- SQLiteCpp (внутри уже есть исходники sqlite3, отдельно ставить SQLite не нужно) ---
set(SQLITECPP_RUN_CPPLINT   OFF CACHE BOOL "" FORCE)
set(SQLITECPP_RUN_CPPCHECK  OFF CACHE BOOL "" FORCE)
set(SQLITECPP_BUILD_TESTS   OFF CACHE BOOL "" FORCE)
set(SQLITECPP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SQLiteCpp
    GIT_REPOSITORY https://github.com/SRombauts/SQLiteCpp.git
    GIT_TAG        3.3.2)

# --- nlohmann/json ---
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)

FetchContent_MakeAvailable(SQLiteCpp json)

add_executable(histview src/main.cpp src/profile.cpp)
target_link_libraries(histview PRIVATE SQLiteCpp nlohmann_json::nlohmann_json)

if(MSVC)
    # /utf-8: в исходниках кириллица; _CRT_SECURE_NO_WARNINGS: getenv
    target_compile_options(histview PRIVATE /W4 /utf-8)
    target_compile_definitions(histview PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(histview PRIVATE -Wall -Wextra)
endif()
