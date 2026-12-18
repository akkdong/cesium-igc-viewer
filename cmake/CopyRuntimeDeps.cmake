# Resolves and copies all transitive runtime DLLs from SEARCH_DIR next to TARGET_EXE
if(NOT DEFINED TARGET_EXE OR NOT DEFINED DEST_DIR OR NOT DEFINED SEARCH_DIR)
    message(FATAL_ERROR "TARGET_EXE, DEST_DIR, and SEARCH_DIR must be defined.")
endif()

if(NOT EXISTS "${SEARCH_DIR}")
    return()
endif()

if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)
endif()

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${TARGET_EXE}"
    RESOLVED_DEPENDENCIES_VAR _resolved
    UNRESOLVED_DEPENDENCIES_VAR _unresolved
    DIRECTORIES "${SEARCH_DIR}"
    PRE_EXCLUDE_REGEXES "api-ms-.*" "ext-ms-.*" "hvsifiletrust.*"
    POST_EXCLUDE_REGEXES ".*system32/.*" ".*SYSTEM32/.*" ".*SysWOW64/.*" ".*Windows/.*" ".*WINDOWS/.*"
)

cmake_path(NORMAL_PATH SEARCH_DIR OUTPUT_VARIABLE _norm_search)
string(TOLOWER "${_norm_search}" _norm_search_lower)

foreach(_dep IN LISTS _resolved)
    cmake_path(NORMAL_PATH _dep OUTPUT_VARIABLE _norm_dep)
    string(TOLOWER "${_norm_dep}" _norm_dep_lower)
    string(FIND "${_norm_dep_lower}" "${_norm_search_lower}" _pos)
    if(_pos EQUAL 0)
        get_filename_component(_fname "${_dep}" NAME)
        file(COPY_FILE "${_dep}" "${DEST_DIR}/${_fname}" ONLY_IF_DIFFERENT)
    endif()
endforeach()
