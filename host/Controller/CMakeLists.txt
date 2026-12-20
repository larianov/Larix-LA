add_library(controller STATIC
    src/Controller.cpp
)
target_include_directories(controller PUBLIC include)
target_link_libraries(controller
    PUBLIC transport toml_parser
    PRIVATE project_warnings
)
