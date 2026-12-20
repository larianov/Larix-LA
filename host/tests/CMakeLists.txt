FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.15.2/googletest-1.15.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

add_executable(host_tests
    i2c_decoder_test.cpp
    spi_decoder_test.cpp
    uart_decoder_test.cpp
    toml_parser_test.cpp
    fst_parser_test.cpp
    transport_tcp_test.cpp
    transport_serial_test.cpp
    controller_test.cpp
)
target_link_libraries(host_tests PRIVATE
    decoders
    toml_parser
    fstparser
    transport
    controller
    ZLIB::ZLIB
    project_warnings
    GTest::gtest_main
)
# lets a test load the example config shipped in host/conf.toml
target_compile_definitions(host_tests PRIVATE
    HOST_EXAMPLE_CONFIG="${PROJECT_SOURCE_DIR}/conf.toml"
)

gtest_discover_tests(host_tests)
