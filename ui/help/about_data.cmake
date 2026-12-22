# Collects what the About window shows: the date and commit of this version, and every package
# that vcpkg built for it with its version, license, website and license text.
#
#   spark3d_about_data(<source folder> <vcpkg "share" folder or ""> <output folder>)
#
# writes <output folder>/about.qrc, which holds about.json, THIRD_PARTY_NOTICES.md, LICENSE and licenses/*.txt.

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
    if(EXISTS "${source}/external/libslvs/COPYING.txt") # The only one that does not come from vcpkg
        string(APPEND _packages
            "{\"name\": \"libslvs\", \"version\": \"\", \"license\": \"GPL-3.0-or-later\", \"website\": \"https://solvespace.com\"}")
        string(APPEND _files "<file alias=\"licenses/libslvs.txt\">${source}/external/libslvs/COPYING.txt</file>\n")
    endif()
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
