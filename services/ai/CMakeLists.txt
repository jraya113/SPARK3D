find_package(Qt6 COMPONENTS Core Network REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_ai STATIC
    src/chat_claude.cpp
    src/chat_client.cpp
    src/chat_formats.cpp
    src/chat_gemini.cpp
    src/chat_ollama.cpp
    src/chat_openai.cpp
    src/chat_session.cpp
    src/llm_client.cpp
)
add_library(spark3d::ai ALIAS spark3d_ai)

target_include_directories(spark3d_ai
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ai
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Network
    PRIVATE
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_ai PUBLIC cxx_std_20)
