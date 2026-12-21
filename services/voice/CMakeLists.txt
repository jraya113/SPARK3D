find_package(whisper CONFIG QUIET)
find_package(Qt6 COMPONENTS Core Multimedia WebSockets QUIET)

add_library(spark3d_voice STATIC
    src/speech_to_text.cpp
    src/command_router.cpp
)
add_library(spark3d::voice ALIAS spark3d_voice)

target_include_directories(spark3d_voice
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_voice
    PUBLIC
        spark3d_compile_options
)

if(whisper_FOUND AND TARGET whisper)
    target_compile_definitions(spark3d_voice PRIVATE SPARK3D_HAS_WHISPER=1)
    target_link_libraries(spark3d_voice PRIVATE whisper)
endif()

if(TARGET Qt6::Multimedia)
    target_compile_definitions(spark3d_voice PRIVATE SPARK3D_HAS_QT_MULTIMEDIA=1)
    target_link_libraries(spark3d_voice PRIVATE Qt6::Core Qt6::Multimedia)
endif()

if(TARGET Qt6::WebSockets)
    target_compile_definitions(spark3d_voice PRIVATE SPARK3D_HAS_QT_WEBSOCKETS=1)
    target_link_libraries(spark3d_voice PRIVATE Qt6::WebSockets)
endif()

target_compile_features(spark3d_voice PUBLIC cxx_std_20)
