# Resolve vcpkg toolchain from VCPKG_ROOT or Visual Studio's bundled vcpkg.
set(_vcpkg_root "")

if(DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}" _vcpkg_root)
else()
    set(_vcpkg_candidates
        "C:/Program Files/Microsoft Visual Studio/18/Community/VC/vcpkg"
        "C:/Program Files/Microsoft Visual Studio/18/Professional/VC/vcpkg"
        "C:/Program Files/Microsoft Visual Studio/18/Enterprise/VC/vcpkg"
        "C:/Program Files/Microsoft Visual Studio/2022/Community/VC/vcpkg"
        "C:/Program Files/Microsoft Visual Studio/2022/Professional/VC/vcpkg"
        "C:/Program Files/Microsoft Visual Studio/2022/Enterprise/VC/vcpkg"
    )
    foreach(_candidate IN LISTS _vcpkg_candidates)
        if(EXISTS "${_candidate}/scripts/buildsystems/vcpkg.cmake")
            set(_vcpkg_root "${_candidate}")
            break()
        endif()
    endforeach()
endif()

if(_vcpkg_root STREQUAL "")
    message(FATAL_ERROR "vcpkg toolchain not found; set VCPKG_ROOT to a valid vcpkg installation.")
endif()

set(ENV{VCPKG_ROOT} "${_vcpkg_root}")
include("${_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
