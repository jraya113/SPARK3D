# Collects what the About window shows: the date and commit of this version, and every package
# that vcpkg built for it with its version, license, website and license text.
#
#   spark3d_about_data(<source folder> <vcpkg "share" folder or ""> <output folder>)
#
# writes <output folder>/about.qrc, which holds about.json, THIRD_PARTY_NOTICES.md, LICENSE and licenses/*.txt.

# Licenses and websites that the vcpkg recipes leave out, from the license files and source headers
# of the projects at the pinned versions. The help tests fail when a package without a license is not here.
set(_qt "LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only")
set(SPARK3D_PACKAGE_FACTS
    "cpp-base64|Zlib|"
    "double-conversion|BSD-3-Clause|"
    "gl2ps|LGPL-2.0-or-later OR GL2PS|"
    "glew|BSD-3-Clause AND MIT|"
    "libb2|CC0-1.0|"
    "libgcrypt|LGPL-2.1-or-later|"
    "libiconv|LGPL-2.1-or-later (library), GPL-3.0-or-later (iconv program)|"
    "libmount|LGPL-2.1-or-later|"
    "libsystemd|LGPL-2.1-or-later|"
    "libtheora|BSD-3-Clause|"
    "libxcrypt|LGPL-2.1-or-later|"
    "netcdf-c|BSD-3-Clause AND BSL-1.0|"
    "opengl|Part of Windows, under Microsoft's terms|https://developer.microsoft.com/windows/downloads/windows-sdk/"
    "embree|Apache-2.0|"
    "jsmn|MIT|https://github.com/zserge/jsmn"
    "opengl-registry|Apache-2.0 AND MIT|"
    "pkgconf|ISC|"
    "pulseaudio|LGPL-2.1-or-later (client library), GPL-2.0-or-later (server)|"
    "qtbase|${_qt}|"
    "qtdeclarative|${_qt}|"
    "qtlanguageserver|${_qt}|"
    "qtmultimedia|${_qt}|"
    "qtshadertools|${_qt}|"
    "qtsvg|${_qt}|"
    "qttools|${_qt}, programs GPL-3.0-only WITH Qt-GPL-exception-1.0|"
    "qtwebsockets|${_qt}|"
    "seacas|BSD-3-Clause|"
    "soxr|LGPL-2.1-or-later|"
    "verdict|BSD-3-Clause|"
    "v-hacd|BSD-3-Clause|"
    "vtk|BSD-3-Clause|"
    "vtk-compile-tools|BSD-3-Clause|"
    "libdxfrw||https://github.com/LibreCAD/libdxfrw"
)
# The recipe says GPL-2.0-only, but the README and the source files say "or any later version".
set(SPARK3D_LICENSE_OF_libdxfrw "GPL-2.0-or-later")
# The recipe names the license of the document that lists the licenses.
set(SPARK3D_LICENSE_OF_ngspice "BSD-3-Clause AND LGPL-2.0-or-later AND MIT AND MPL-2.0")
set(SPARK3D_LICENSE_OF_libngspice "${SPARK3D_LICENSE_OF_ngspice}")

function(spark3d_about_data source share output)
    # The date of the newest commit, so that the same code always gives the same program.
    set(_date "")
    set(_commit "")
    if(EXISTS "${source}/.git")
        find_package(Git QUIET)
        if(Git_FOUND)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${source}" log -1 --format=%cs
                OUTPUT_VARIABLE _date OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${source}" log -1 --format=%h --abbrev=8
                OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        endif()
        if(EXISTS "${source}/.git/logs/HEAD") # A new commit has a new date.
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}/.git/logs/HEAD")
        endif()
    endif()
    if(NOT _date MATCHES "^[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$")
        string(TIMESTAMP _date "%Y-%m-%d" UTC) # Source without its history: the day of the build
        set(_commit "")
    endif()

    set(_files "<file alias=\"THIRD_PARTY_NOTICES.md\">${source}/THIRD_PARTY_NOTICES.md</file>\n")
    string(APPEND _files "<file alias=\"LICENSE\">${source}/LICENSE</file>\n")
    set(_packages "")
    # The ones that do not come from vcpkg: name, license, website and file with the license text.
    foreach(_submodule IN ITEMS
            "libslvs|GPL-3.0-or-later|https://solvespace.com|COPYING.txt"
            "simavr|GPL-3.0-or-later|https://github.com/buserror/simavr|COPYING")
        string(REPLACE "|" ";" _submodule "${_submodule}")
        list(GET _submodule 0 _name)
        list(GET _submodule 1 _license)
        list(GET _submodule 2 _website)
        list(GET _submodule 3 _text)
        set(_text "${source}/external/${_name}/${_text}")
        if(NOT EXISTS "${_text}")
            continue()
        endif()
        set(_version "")
        if(_commit) # They have no version number here, so this is the pinned commit.
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${source}" rev-parse --short=8 "HEAD:external/${_name}"
                OUTPUT_VARIABLE _version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        endif()
        if(_packages)
            string(APPEND _packages ",\n")
        endif()
        string(APPEND _packages
            "{\"name\": \"${_name}\", \"version\": \"${_version}\", \"license\": \"${_license}\", \"website\": \"${_website}\"}")
        string(APPEND _files "<file alias=\"licenses/${_name}.txt\">${_text}</file>\n")
    endforeach()
    file(GLOB _manifests "${share}/*/vcpkg.spdx.json")
    foreach(_manifest IN LISTS _manifests)
        get_filename_component(_folder "${_manifest}" DIRECTORY)
        get_filename_component(_name "${_folder}" NAME)
        if(_name MATCHES "^vcpkg-" OR NOT EXISTS "${_folder}/copyright")
            continue() # Build scripts, and names that only stand for another package
        endif()
        file(READ "${_manifest}" _json)
        string(JSON _version ERROR_VARIABLE _error GET "${_json}" packages 0 versionInfo)
        string(JSON _license ERROR_VARIABLE _error GET "${_json}" packages 0 licenseConcluded)
        string(JSON _website ERROR_VARIABLE _error GET "${_json}" packages 0 homepage)
        string(REGEX REPLACE "#[0-9]+$" "" _version "${_version}") # The revision of the recipe
        if(_license MATCHES "^NOASSERTION$|^LicenseRef-vcpkg-null$|NOTFOUND$")
            set(_license "")
        endif()
        if(NOT _website MATCHES "^https?://")
            set(_website "")
        endif()
        foreach(_fact IN LISTS SPARK3D_PACKAGE_FACTS)
            if(_fact MATCHES "^${_name}\\|([^|]*)\\|(.*)$")
                if(NOT _license)
                    set(_license "${CMAKE_MATCH_1}")
                endif()
                if(NOT _website)
                    set(_website "${CMAKE_MATCH_2}")
                endif()
                break()
            endif()
        endforeach()
        if(DEFINED SPARK3D_LICENSE_OF_${_name})
            set(_license "${SPARK3D_LICENSE_OF_${_name}}")
        endif()
        if(_packages)
            string(APPEND _packages ",\n")
        endif()
        string(APPEND _packages
            "{\"name\": \"${_name}\", \"version\": \"${_version}\", \"license\": \"${_license}\", \"website\": \"${_website}\"}")
        string(APPEND _files "<file alias=\"licenses/${_name}.txt\">${_folder}/copyright</file>\n")
    endforeach()

    file(CONFIGURE OUTPUT "${output}/about.json" CONTENT
"{\"date\": \"${_date}\", \"commit\": \"${_commit}\", \"packages\": [
${_packages}
]}
")
    file(CONFIGURE OUTPUT "${output}/about.qrc" CONTENT
"<RCC><qresource prefix=\"/spark3d/about\">
<file>about.json</file>
${_files}</qresource></RCC>
")
endfunction()
