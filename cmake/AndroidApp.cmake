# Settings of an Android app. `package_folder` holds its manifest, pictures and Java code.
function(spark3d_android_app target package_folder)
    # Android only installs an update with a higher version code. The month and the build have two digits
    # each, and so do the review builds of a version. Without one it ends in 99: 2027.1.1 is 2027010199.
    set(SPARK3D_REVIEW_NUMBER "" CACHE STRING "Number of this review build (1-98), or empty for a release")
    set(_spark3d_version_name "${PROJECT_VERSION}")
    set(_spark3d_build 99)
    if(SPARK3D_REVIEW_NUMBER)
        string(APPEND _spark3d_version_name "-review.${SPARK3D_REVIEW_NUMBER}")
        set(_spark3d_build "${SPARK3D_REVIEW_NUMBER}")
    endif()
    if(PROJECT_VERSION_MINOR GREATER 99 OR PROJECT_VERSION_PATCH GREATER 99)
        message(FATAL_ERROR "The version code of Android has room for two digits of month and build, not for ${PROJECT_VERSION}.")
    endif()
    math(EXPR _spark3d_version_code
        "(${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}) * 100 + ${_spark3d_build}")
    set_target_properties(${target} PROPERTIES
        QT_ANDROID_VERSION_NAME "${_spark3d_version_name}"
        QT_ANDROID_VERSION_CODE "${_spark3d_version_code}"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${package_folder}"
        QT_ANDROID_ABIS "arm64-v8a"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 36
        # The QML files belong to the tablet library, but Qt only looks in this folder for imports. The
        # phone's files import nothing else.
        QT_QML_ROOT_PATH "${SPARK3D_SOURCE_DIR}/ui/tablet/qml"
    )
    # The Android tools always add debug data, which would make the app a gigabyte.
    target_link_options(${target} PRIVATE $<$<CONFIG:Release>:-Wl,--strip-debug,--gc-sections>)
    if(TARGET spark3d::sketch)
        get_target_property(_spark3d_libslvs spark3d_libslvs_imported IMPORTED_LOCATION)
        set_property(TARGET ${target} APPEND PROPERTY QT_ANDROID_EXTRA_LIBS "${_spark3d_libslvs}")
    endif()
    # Android has no OpenSSL that apps may use, and Qt opens these two by their names.
    file(GLOB _spark3d_openssl "${SPARK3D_SOURCE_DIR}/toolchains/android-openssl/3.1.8/*/ssl_3/arm64-v8a/lib*_3.so")
    if(_spark3d_openssl)
        set_property(TARGET ${target} APPEND PROPERTY QT_ANDROID_EXTRA_LIBS ${_spark3d_openssl})
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "Run scripts/setup_tools.sh --tools android-openssl first.")
    else()
        message(WARNING "Without scripts/setup_tools.sh --tools android-openssl, the app cannot connect to a PDM server.")
    endif()
endfunction()
