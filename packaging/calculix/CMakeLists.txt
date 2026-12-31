# Builds ccx, the CalculiX solver for Windows and Linux, from the unchanged sources in tools-manifest.json.
# scripts/build_calculix.py downloads them and starts this. It is not part of the build of SPARK3D.
cmake_minimum_required(VERSION 3.28)
project(spark3d_calculix LANGUAGES C Fortran)

foreach(_source IN ITEMS CALCULIX ARPACK LAPACK SPOOLES)
    if(NOT IS_DIRECTORY "${${_source}_SOURCE}")
        message(FATAL_ERROR "${_source}_SOURCE is not a folder")
    endif()
endforeach()

# The same options as in the Makefiles of CalculiX. The sources are older than strict aliasing.
set(CMAKE_C_FLAGS_RELEASE "-O2 -fno-strict-aliasing")
set(CMAKE_Fortran_FLAGS_RELEASE "-O2")
add_compile_options(-w "-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
if(WIN32)
    # printf as on Linux: exponents with two digits, so the result files look the same on both systems.
    add_compile_definitions($<$<COMPILE_LANGUAGE:C>:__USE_MINGW_ANSI_STDIO=1>)
endif()

# LAPACK and BLAS, without the files for single precision (s) and complex numbers (c, z). CalculiX calculates
# in double precision, and the program could not be linked if it needed one of the others.
file(GLOB _lapack "${LAPACK_SOURCE}/BLAS/SRC/*.f" "${LAPACK_SOURCE}/BLAS/SRC/*.f90"
    "${LAPACK_SOURCE}/SRC/*.f" "${LAPACK_SOURCE}/SRC/*.f90" "${LAPACK_SOURCE}/SRC/*.F90")
list(FILTER _lapack EXCLUDE REGEX "/[scz][^/]*$")
add_library(lapack STATIC ${_lapack} "${LAPACK_SOURCE}/INSTALL/dlamch.f" "${LAPACK_SOURCE}/INSTALL/droundup_lwork.f")

# arpack-ng, likewise. Of its two clocks it uses second_NONE.f, and the clock only measures times.
file(GLOB _arpack "${ARPACK_SOURCE}/SRC/d*.f" "${ARPACK_SOURCE}/UTIL/d*.f" "${ARPACK_SOURCE}/UTIL/i*.f")
add_library(arpack STATIC ${_arpack} "${ARPACK_SOURCE}/UTIL/second_NONE.f")
target_include_directories(arpack PRIVATE "${ARPACK_SOURCE}")

# SPOOLES, without its parts for several computers (MPI) and several threads (MT).
file(GLOB _spooles "${SPOOLES_SOURCE}/*/src/*.c")
list(FILTER _spooles EXCLUDE REGEX "/(MPI|MT)/src/")
# i2ohash.c takes the place of this file, which calculates with numbers that are too large for it.
list(FILTER _spooles EXCLUDE REGEX "/I2Ohash/src/util\\.c$")
add_library(spooles STATIC ${_spooles} i2ohash.c)
target_include_directories(spooles PRIVATE "${SPOOLES_SOURCE}")

# CalculiX, with the list of files from its own Makefile.
file(READ "${CALCULIX_SOURCE}/src/Makefile.inc" _list)
string(REGEX REPLACE "SCCXCXX.*" "" _list "${_list}") # Only for material laws in DLLs
string(REGEX MATCHALL "[A-Za-z0-9_.+-]+\\.[cf]" _names "${_list}")
list(REMOVE_DUPLICATES _names)
list(TRANSFORM _names PREPEND "${CALCULIX_SOURCE}/src/")
add_executable(ccx "${CALCULIX_SOURCE}/src/ccx_2.24.c" "${CALCULIX_SOURCE}/src/buildinfo.c" ${_names})
target_include_directories(ccx PRIVATE "${SPOOLES_SOURCE}")
target_compile_definitions(ccx PRIVATE SPOOLES ARPACK MATRIXSTORAGE NETWORKOUT
    $<$<COMPILE_LANGUAGE:C>:ARCH=Linux>)
target_compile_options(ccx PRIVATE -fopenmp $<$<COMPILE_LANGUAGE:C>:-fcommon> $<$<COMPILE_LANGUAGE:Fortran>:-cpp>)
# One file without other libraries. Then it has only the parts of the runtime libraries that it uses, and
# the list in ccx.map shows which.
target_link_options(ccx PRIVATE -fopenmp -s "-Wl,-Map,${CMAKE_BINARY_DIR}/ccx.map")
if(WIN32)
    # Windows gives a program 2 MB for local values, Linux 8 MB.
    target_link_options(ccx PRIVATE -static -Wl,--no-insert-timestamp -Wl,--stack,67108864)
else()
    # The C library comes from the system. Named here, libgomp.a comes before the shared one.
    execute_process(COMMAND "${CMAKE_Fortran_COMPILER}" -print-file-name=libgomp.a
        OUTPUT_VARIABLE _gomp OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    target_link_options(ccx PRIVATE -static-libgcc -static-libgfortran -static-libquadmath
        -Wl,--as-needed -Wl,-z,relro,-z,now)
endif()
target_link_libraries(ccx PRIVATE spooles arpack lapack ${_gomp})
set_target_properties(ccx PROPERTIES LINKER_LANGUAGE Fortran)
