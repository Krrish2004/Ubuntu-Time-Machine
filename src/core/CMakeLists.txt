set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(OpenSSL 3.0 REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(nlohmann_json 3.7 REQUIRED)
find_package(Threads REQUIRED)

add_library(utm STATIC
  src/util.cpp src/logging.cpp src/config.cpp src/codec.cpp src/manifest.cpp src/store.cpp
  src/backup_engine.cpp src/restore_engine.cpp src/scheduler.cpp src/system_utils.cpp)
target_include_directories(utm PUBLIC include)
target_compile_definitions(utm PUBLIC UTM_VERSION="${PROJECT_VERSION}" _FILE_OFFSET_BITS=64)
target_compile_options(utm PUBLIC -Wall -Wextra)
target_link_libraries(utm PUBLIC OpenSSL::Crypto SQLite::SQLite3 ZLIB::ZLIB nlohmann_json::nlohmann_json Threads::Threads)

add_executable(utm-core src/main.cpp)
target_link_libraries(utm-core PRIVATE utm)
install(TARGETS utm-core RUNTIME DESTINATION bin)

option(UTM_SANITIZE "Build with address and undefined-behaviour sanitizers" OFF)
if(UTM_SANITIZE)
  target_compile_options(utm PUBLIC -fsanitize=address,undefined -g)
  target_link_options(utm PUBLIC -fsanitize=address,undefined)
endif()

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
