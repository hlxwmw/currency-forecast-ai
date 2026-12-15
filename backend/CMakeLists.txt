cmake_minimum_required(VERSION 3.16)
project(fx_analytics_ua LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)

# Crow — HTTP-фреймворк (header-only, потребує Asio)
FetchContent_Declare(
  Crow
  GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
  GIT_TAG v1.2.0
  GIT_SHALLOW TRUE)
set(CROW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(Crow)

# nlohmann/json — системний пакет або завантаження
find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(
    json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(json)
endif()

find_package(CURL REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PQXX REQUIRED IMPORTED_TARGET libpqxx)

add_executable(fx_server
  src/main.cpp
  src/nbu_sync_service.cpp)
target_include_directories(fx_server PRIVATE include)
target_link_libraries(fx_server PRIVATE
  Crow::Crow nlohmann_json::nlohmann_json CURL::libcurl PkgConfig::PQXX Threads::Threads)

# Модульні тести математичного ядра
enable_testing()
add_executable(test_analytics tests/test_analytics.cpp)
target_include_directories(test_analytics PRIVATE include)
add_test(NAME analytics COMMAND test_analytics)

# Оцінка точності прогнозів на контрольній вибірці
add_executable(evaluate_forecasts tools/evaluate_forecasts.cpp)
target_include_directories(evaluate_forecasts PRIVATE include)
