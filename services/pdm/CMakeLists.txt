find_package(Qt6 COMPONENTS Core Network REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# The connection to a server, and the copies of its files. Tablets and phones have only this part.
add_library(spark3d_pdm_client STATIC
    include/spark3d/services/pdm/branches.hpp
    include/spark3d/services/pdm/change_orders.hpp
    include/spark3d/services/pdm/design_copy.hpp
    include/spark3d/services/pdm/file_search.hpp
    include/spark3d/services/pdm/google_account.hpp
    include/spark3d/services/pdm/google_drive.hpp
    include/spark3d/services/pdm/release_files.hpp
    include/spark3d/services/pdm/items.hpp
    include/spark3d/services/pdm/reviews.hpp
    include/spark3d/services/pdm/vault_settings.hpp
    include/spark3d/services/pdm/vault_types.hpp
    include/spark3d/services/pdm/vault_client.hpp
    include/spark3d/services/pdm/workspace.hpp
    src/content_hash.hpp
    src/design_copy.cpp
    src/file_search.cpp
    src/google_account.cpp
    src/google_drive.cpp
    src/items.cpp
    src/mail.cpp
    src/model_facts.cpp
    src/part_counts.cpp
    src/part_counts.hpp
    src/part_numbers.cpp
    src/repair.cpp
    src/vault_client.cpp
    src/vault_types.cpp
    src/wire.hpp
    src/workspace.cpp
    src/workspace_files.cpp
    src/workspace_hold.hpp
    src/workspace_instructions.cpp
    src/workspace_links.cpp
    src/workspace_numbers.cpp
    src/workspace_numbers.hpp
    src/workspace_properties.cpp
    src/workspace_files.hpp
)
add_library(spark3d::pdm_client ALIAS spark3d_pdm_client)
target_include_directories(spark3d_pdm_client PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(spark3d_pdm_client
    PUBLIC
        spark3d_compile_options
        spark3d::package
        nlohmann_json::nlohmann_json
        Qt6::Core
        Qt6::Network
)
target_compile_definitions(spark3d_pdm_client PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_pdm_client PUBLIC cxx_std_20)

if(TARGET spark3d::cloud AND NOT SPARK3D_MOBILE) # The system's store for passwords
    target_compile_definitions(spark3d_pdm_client PRIVATE SPARK3D_HAS_SECRET_STORE=1)
    target_link_libraries(spark3d_pdm_client PRIVATE spark3d::cloud)
endif()

if(NOT SQLite3_FOUND)
    return()
endif()

# The vault itself: on the computer with the server, and on each device that uses a vault in Google Drive.
add_library(spark3d_pdm_vault STATIC
    include/spark3d/services/pdm/drive_vault.hpp
    include/spark3d/services/pdm/vault.hpp
    src/command_rights.cpp
    src/command_rights.hpp
    src/commands.cpp
    src/commands.hpp
    src/database.cpp
    src/database.hpp
    src/drive_storage.cpp
    src/drive_storage.hpp
    src/drive_vault.cpp
    src/folder_roles.hpp
    src/link_graph.cpp
    src/link_graph.hpp
    src/vault.cpp
    src/vault_archive.cpp
    src/vault_audit.cpp
    src/vault_branches.cpp
    src/vault_changes.cpp
    src/vault_impl.cpp
    src/vault_impl.hpp
    src/vault_names.cpp
    src/vault_orders.cpp
    src/vault_pictures.cpp
    src/vault_release_files.cpp
    src/vault_items.cpp
    src/vault_reviews.cpp
    src/vault_rights.cpp
    src/vault_settings.cpp
    src/vault_annotation_rules.cpp
    src/vault_stages.cpp
    src/vault_storage.cpp
    src/vault_structure.cpp
    src/vault_views.cpp
    src/vault_work.cpp
)
add_library(spark3d::pdm_vault ALIAS spark3d_pdm_vault)
target_link_libraries(spark3d_pdm_vault
    PUBLIC
        spark3d::pdm_client
    PRIVATE
        spark3d::package
        SQLite::SQLite3
)
target_compile_definitions(spark3d_pdm_vault PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_pdm_vault PUBLIC cxx_std_20)

if(SPARK3D_MOBILE)
    return()
endif()

# The server for a vault. Never linked to OpenCASCADE or the interface, so that the server can run
# on a computer without graphics.
add_library(spark3d_pdm STATIC
    include/spark3d/services/pdm/vault_server.hpp
    src/identity.cpp
    src/mail_notices.cpp
    src/mail_notices.hpp
    src/mail_sender.cpp
    src/mail_sender.hpp
    src/vault_server.cpp
    src/web_pages.cpp
    src/web_pages.hpp
    web/web.qrc
)
add_library(spark3d::pdm ALIAS spark3d_pdm)
set_target_properties(spark3d_pdm PROPERTIES AUTOMOC ON AUTORCC ON)
target_include_directories(spark3d_pdm PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(spark3d_pdm
    PUBLIC
        spark3d::pdm_vault
    PRIVATE
        spark3d::package
        OpenSSL::Crypto
)
target_compile_definitions(spark3d_pdm PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_pdm PUBLIC cxx_std_20)

add_executable(spark3d_pdm_server src/server_main.cpp)
# Beside the app, which starts it from its own folder.
set_target_properties(spark3d_pdm_server PROPERTIES
    OUTPUT_NAME "spark3d-pdm-server"
    RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_BINARY_DIR}/ui/shell"
)
target_link_libraries(spark3d_pdm_server PRIVATE spark3d::pdm)
target_compile_definitions(spark3d_pdm_server PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_pdm_server PRIVATE cxx_std_20)
