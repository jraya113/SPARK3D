# Puts what runs Python programs of a Raspberry Pi in step with a circuit beside the circuit program.
# Python runs it, and the user installs that.

set(SPARK3D_PI_FOLDER "${SPARK3D_BINARY_DIR}/ui/shell/pi")
set(_files "")
foreach(_file pi_board.py pi_modules.py)
    add_custom_command(OUTPUT "${SPARK3D_PI_FOLDER}/${_file}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SPARK3D_PI_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_LIST_DIR}/program/pi/${_file}" "${SPARK3D_PI_FOLDER}"
        DEPENDS "${CMAKE_CURRENT_LIST_DIR}/program/pi/${_file}"
        VERBATIM)
    list(APPEND _files "${SPARK3D_PI_FOLDER}/${_file}")
endforeach()
add_custom_target(spark3d_pi_files DEPENDS ${_files})
add_dependencies(spark3d_circuit_program spark3d_pi_files)

# For the installation of the app.
set_property(GLOBAL PROPERTY SPARK3D_PI_FOLDER "${SPARK3D_PI_FOLDER}")
