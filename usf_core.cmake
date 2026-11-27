# The Nintendo 64 core's sources, for whoever builds it into something: include this file and use
#   USF_CORE_SOURCES       the core and the sound processor it drives
#   USF_CORE_INCLUDE_DIRS  where usf_core.h is (the only header a user of the core needs)
#   USF_CORE_PRIVATE_DIRS  what the sources themselves include from
#
# The sound processor is cxd4's RSP interpreter (CC0), built as published and never changed:
# su.c and vu/*.c alone. Its plug-in glue (module.c) is replaced by src/rsp_host.c, and the three
# osal_dynamiclib* files beside it, which are GPL, are not built and must not be.
#
# USF_CORE_RSP_DIR says where that interpreter is. By default the submodule: beside these files
# (third_party/rsp-cxd4) where the core is a repository of its own, RetroTunes' where it is in
# RetroTunes.

set(USF_CORE_ROOT "${CMAKE_CURRENT_LIST_DIR}")
if(NOT DEFINED USF_CORE_RSP_DIR)
    if(IS_DIRECTORY "${USF_CORE_ROOT}/third_party/rsp-cxd4")
        set(USF_CORE_RSP_DIR "${USF_CORE_ROOT}/third_party/rsp-cxd4")
    else()
        set(USF_CORE_RSP_DIR "${USF_CORE_ROOT}/../../third_party/rsp-cxd4")
    endif()
endif()
if(NOT EXISTS "${USF_CORE_RSP_DIR}/su.c")
    message(FATAL_ERROR "The RSP interpreter is not at ${USF_CORE_RSP_DIR}: run `git submodule update --init`.")
endif()

set(USF_CORE_OWN_SOURCES
    "${USF_CORE_ROOT}/src/n64_cpu.c"
    "${USF_CORE_ROOT}/src/n64_bus.c"
    "${USF_CORE_ROOT}/src/rsp_host.c"
    "${USF_CORE_ROOT}/src/usf_core.c"
)
set(USF_CORE_RSP_SOURCES
    "${USF_CORE_RSP_DIR}/su.c"
    "${USF_CORE_RSP_DIR}/vu/vu.c"
    "${USF_CORE_RSP_DIR}/vu/add.c"
    "${USF_CORE_RSP_DIR}/vu/divide.c"
    "${USF_CORE_RSP_DIR}/vu/logical.c"
    "${USF_CORE_RSP_DIR}/vu/multiply.c"
    "${USF_CORE_RSP_DIR}/vu/select.c"
)
set(USF_CORE_SOURCES ${USF_CORE_OWN_SOURCES} ${USF_CORE_RSP_SOURCES})
set(USF_CORE_INCLUDE_DIRS "${USF_CORE_ROOT}/include")
set(USF_CORE_PRIVATE_DIRS "${USF_CORE_ROOT}/src" "${USF_CORE_RSP_DIR}")

# The interpreter is another project's code and warns a good deal under a strict compiler.
set_source_files_properties(${USF_CORE_RSP_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
