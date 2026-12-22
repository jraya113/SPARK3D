add_library(spark3d_voice STATIC
    src/audio.cpp
    src/speech_to_text.cpp
    src/spoken_command.cpp
    src/spoken_words.cpp
)
add_library(spark3d::voice ALIAS spark3d_voice)

target_include_directories(spark3d_voice
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_voice
    PUBLIC
        spark3d_compile_options
    PRIVATE
        nlohmann_json::nlohmann_json
)

if(whisper_FOUND AND TARGET whisper)
    target_compile_definitions(spark3d_voice PRIVATE SPARK3D_HAS_WHISPER=1)
    target_link_libraries(spark3d_voice PRIVATE whisper)
endif()

target_compile_features(spark3d_voice PUBLIC cxx_std_20)
