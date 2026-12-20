# Single source of truth for Lixteen EDA version numbers.
# Reads <repo_root>/VERSION and generates build-tree headers & Win32 RC files
# so bumping the version never collides across multiple source files.

function(lixteen_configure_version REPO_ROOT OUT_PREFIX)
    set(_ver_file "${REPO_ROOT}/VERSION")
    if(NOT EXISTS "${_ver_file}")
        message(FATAL_ERROR "Missing root VERSION file at ${_ver_file}")
    endif()

    # Re-run CMake configure automatically whenever root VERSION changes.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ver_file}")

    file(READ "${_ver_file}" _ver_raw)
    string(STRIP "${_ver_raw}" _ver_str)

    if(NOT _ver_str MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
        message(FATAL_ERROR "Invalid VERSION format '${_ver_str}' in ${_ver_file}; expected MAJOR.MINOR.PATCH")
    endif()

    set(LIXTEEN_VERSION_STR   "${_ver_str}")
    set(LIXTEEN_VERSION_MAJOR "${CMAKE_MATCH_1}")
    set(LIXTEEN_VERSION_MINOR "${CMAKE_MATCH_2}")
    set(LIXTEEN_VERSION_PATCH "${CMAKE_MATCH_3}")

    set(_gen_root "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(_gen_hdr  "${_gen_root}/lixteen/version_generated.h")
    set(_gen_rc   "${_gen_root}/launcher_win32.rc")

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/include/lixteen/version_generated.h.in"
        "${_gen_hdr}"
        @ONLY
    )

    if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/launcher_win32.rc.in")
        configure_file(
            "${CMAKE_CURRENT_SOURCE_DIR}/launcher_win32.rc.in"
            "${_gen_rc}"
            @ONLY
        )
    endif()

    set(${OUT_PREFIX}_STR         "${LIXTEEN_VERSION_STR}"   PARENT_SCOPE)
    set(${OUT_PREFIX}_MAJOR       "${LIXTEEN_VERSION_MAJOR}" PARENT_SCOPE)
    set(${OUT_PREFIX}_MINOR       "${LIXTEEN_VERSION_MINOR}" PARENT_SCOPE)
    set(${OUT_PREFIX}_PATCH       "${LIXTEEN_VERSION_PATCH}" PARENT_SCOPE)
    set(${OUT_PREFIX}_GEN_INCLUDE "${_gen_root}"             PARENT_SCOPE)
    set(${OUT_PREFIX}_GEN_RC      "${_gen_rc}"               PARENT_SCOPE)
endfunction()
