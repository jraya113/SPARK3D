find_package(nlohmann_json CONFIG REQUIRED)

# Things that a trade makes again and again, from a few sizes: cabinets, storage bins, bricks, fan grilles, steel
# connections. They become ordinary features and parts. All geometry goes through the document.
add_library(spark3d_trade STATIC
    src/answers.cpp
    src/bricks.cpp
    src/builders.cpp
    src/cabinets.cpp
    src/fans.cpp
    src/gridfinity.cpp
    src/kitchens.cpp
    src/outline.cpp
    src/part_maker.cpp
    src/steel_connections.cpp
)
add_library(spark3d::trade ALIAS spark3d_trade)

target_include_directories(spark3d_trade
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_trade
    PUBLIC
        spark3d_compile_options
        spark3d::document
    PRIVATE
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_trade PUBLIC cxx_std_20)
