# The PDM on a phone: finds a file in a vault and gets it, for looking only. The window that uses it
# shows the page and opens the files.
add_library(spark3d_ui_vault STATIC
    include/spark3d/ui/vault/vault_viewer.hpp
    src/vault_viewer.cpp
    vault_resources.qrc
)
add_library(spark3d::ui_vault ALIAS spark3d_ui_vault)
set_target_properties(spark3d_ui_vault PROPERTIES AUTOMOC ON AUTORCC ON)
target_include_directories(spark3d_ui_vault PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(spark3d_ui_vault
    PUBLIC
        spark3d_compile_options
        Qt6::Core
    PRIVATE
        Qt6::Gui
        spark3d::package
        spark3d::pdm_client
)
if(TARGET spark3d::pdm_vault) # A vault in Google Drive
    target_compile_definitions(spark3d_ui_vault PRIVATE SPARK3D_HAS_DRIVE_VAULT=1)
    target_link_libraries(spark3d_ui_vault PRIVATE spark3d::pdm_vault)
endif()
target_compile_features(spark3d_ui_vault PUBLIC cxx_std_20)
