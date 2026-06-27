cmake_minimum_required(VERSION 3.16)
project(celerity
    VERSION 1.0.0
    DESCRIPTION "High-performance concurrent HTTP/1.1 server in C++20"
    LANGUAGES CXX)

# ---- Language / build defaults ----
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_compile_options(-Wall -Wextra -Wpedantic)

option(CELERITY_SANITIZE "Build with Address + UB sanitizers" OFF)
if(CELERITY_SANITIZE)
    message(STATUS "Celerity: AddressSanitizer + UBSan enabled")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

# ---- Select the platform readiness backend ----
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(CELERITY_POLLER_SRC src/epoll_poller.cpp)
    message(STATUS "Celerity: using epoll backend")
elseif(CMAKE_SYSTEM_NAME MATCHES "Darwin|.*BSD")
    set(CELERITY_POLLER_SRC src/kqueue_poller.cpp)
    message(STATUS "Celerity: using kqueue backend")
else()
    message(FATAL_ERROR "Celerity needs epoll (Linux) or kqueue (macOS/BSD)")
endif()

# ---- Core library ----
add_library(celerity_core STATIC
    src/config.cpp
    src/logger.cpp
    src/http_request.cpp
    src/http_response.cpp
    src/http_parser.cpp
    src/mime.cpp
    src/thread_pool.cpp
    src/static_file_handler.cpp
    src/router.cpp
    src/poller.cpp
    src/waker.cpp
    src/event_loop.cpp
    src/server.cpp
    ${CELERITY_POLLER_SRC})
target_include_directories(celerity_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(celerity_core PUBLIC Threads::Threads)

# ---- Server executable ----
add_executable(celerity src/main.cpp)
target_link_libraries(celerity PRIVATE celerity_core)

# ---- Tests ----
enable_testing()
add_subdirectory(tests)
