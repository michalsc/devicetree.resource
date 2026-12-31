cmake_minimum_required(VERSION 3.30.0)
project(devicetree VERSION 2.0.0)

include(cmake/bin2h.cmake)
include(cmake/verstring.cmake)
include(cmake/sfdc.cmake)

get_verstring(VERSTRING)
sfdc(sfd/devicetree_lib.sfd)

# The header with the structures and error codes of the calls, beside the generated ones
configure_file(include/resources/devicetree.h include/resources/devicetree.h COPYONLY)

add_executable(devicetree.resource
    src/main.c
    src/init.c
    src/closekey.c
    src/openkey.c
    src/findproperty.c
    src/getpropname.c
    src/getpropvalue.c
    src/getproplen.c
    src/getchild.c
    src/getproperty.c
    src/getparent.c
    src/addram.c
    src/getkeyname.c
    src/cells.c
    src/find.c
    src/property.c
    src/translate.c
    src/interrupt.c
)

bin_to_header(devicetree.resource)

target_compile_options(devicetree.resource PRIVATE -Os -m68040 -msmall-code -fomit-frame-pointer)
# One place for the version: project(), above. The id string, lib_Version and lib_Revision all come from it
target_compile_definitions(devicetree.resource PRIVATE
    VERSION_STRING="${VERSTRING}"
    DT_VERSION=${PROJECT_VERSION_MAJOR}
    DT_REVISION=${PROJECT_VERSION_MINOR}
)
target_include_directories(devicetree.resource PRIVATE include)
target_link_options(devicetree.resource PRIVATE -ffreestanding -nostdlib -nostartfiles -s -Wl,-e_rom_start -Wl,-T${CMAKE_CURRENT_SOURCE_DIR}/ldscript.lds)
target_link_libraries(devicetree.resource devicetree)

set_target_properties(devicetree.resource PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ldscript.lds)

# no install for devicetree.resource itself, it goes to ROM
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/sfd DESTINATION Developer)
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Autodocs DESTINATION Developer)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/FD DESTINATION Developer)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/include DESTINATION Developer)
