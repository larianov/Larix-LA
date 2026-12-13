include(FetchContent)
# Standalone Asio (no Boost): header-only, the repo has no CMake of its own.
FetchContent_Declare(asio
    GIT_REPOSITORY https://github.com/chriskohlhoff/asio
    GIT_TAG asio-1-39-0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(asio)

find_package(Threads REQUIRED)

add_library(asio INTERFACE)
target_include_directories(asio SYSTEM INTERFACE ${asio_SOURCE_DIR}/asio/include)
target_compile_definitions(asio INTERFACE ASIO_STANDALONE ASIO_NO_DEPRECATED)
target_link_libraries(asio INTERFACE Threads::Threads)

add_library(transport STATIC
    src/Serial.cpp
    src/Tcp.cpp
)
target_include_directories(transport PUBLIC include)
target_link_libraries(transport
    PUBLIC asio
    PRIVATE project_warnings
)
