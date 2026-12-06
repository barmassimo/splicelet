cmake_minimum_required(VERSION 3.25)
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM windows+pe)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL dumpbin)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${DUMPBIN}")

file(GLOB crt "${CRT_DIR}/*.dll")
if(NOT crt)
    message(FATAL_ERROR "No Visual C++ runtime DLLs in ${CRT_DIR}")
endif()
file(COPY ${crt} DESTINATION "${PACKAGE_DIR}")
set(exclude_imports "^(api|ext)-ms-")
foreach(library IN LISTS crt)
    cmake_path(GET library FILENAME name)
    string(TOLOWER "${name}" name)
    string(REPLACE "." "[.]" pattern "${name}")
    # Resolve these imports to the Visual Studio copy. Scan that copy below.
    list(APPEND exclude_imports "^${pattern}$")
endforeach()

file(GLOB_RECURSE modules "${PACKAGE_DIR}/*.dll")
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${PACKAGE_DIR}/splicelet-cpp.exe" "${PACKAGE_DIR}/ffmpeg.exe"
    MODULES ${modules}
    DIRECTORIES "${PACKAGE_DIR}" "${SDK_BIN}"
    PRE_EXCLUDE_REGEXES ${exclude_imports}
    POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]"
    CONFLICTING_DEPENDENCIES_PREFIX conflicts
    RESOLVED_DEPENDENCIES_VAR resolved
    UNRESOLVED_DEPENDENCIES_VAR missing)
if(missing)
    list(JOIN missing ", " names)
    message(FATAL_ERROR "Unresolved portable runtime dependencies: ${names}")
endif()

# The Qt deployment tool may already have copied a DLL that is also imported
# by a library in the SDK. Either location is valid if the files are identical.
foreach(name IN LISTS conflicts_FILENAMES)
    set(paths "${conflicts_${name}}")
    list(GET paths 0 first)
    file(SHA256 "${first}" expected)
    foreach(path IN LISTS paths)
        file(SHA256 "${path}" actual)
        if(NOT actual STREQUAL expected)
            message(FATAL_ERROR "Different copies of '${name}' found: ${paths}")
        endif()
    endforeach()
    list(APPEND resolved ${paths})
endforeach()

cmake_path(SET sdk_bin NORMALIZE "${SDK_BIN}")
foreach(library IN LISTS resolved)
    cmake_path(IS_PREFIX sdk_bin "${library}" NORMALIZE from_sdk)
    if(from_sdk)
        cmake_path(GET library FILENAME name)
        if(NOT EXISTS "${PACKAGE_DIR}/${name}")
            file(COPY "${library}" DESTINATION "${PACKAGE_DIR}")
        endif()
    endif()
endforeach()
