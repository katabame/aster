# The text service for Windows on ARM. Applications for ARM and for x64 both load
# the one DLL that is registered, so it holds the code for both (ARM64X). It
# takes two builds (Visual Studio 17.11 or later), see build.ps1:
#
#   cmake -A ARM64   -DASTER_ARM64X=ARM64   -DASTER_ARM64X_INPUTS=<file> ...
#       writes what the linker was given, the paths in full, to <file>
#   cmake -A ARM64EC -DASTER_ARM64X=ARM64EC -DASTER_ARM64X_INPUTS=<file> ...
#       links that, too
#
# (learn.microsoft.com/windows/arm/arm64x-build)

set(ASTER_ARM64X "" CACHE STRING "Which half of the ARM64X text service: ARM64 or ARM64EC")
set(ASTER_ARM64X_INPUTS "" CACHE FILEPATH "What the linker was given in the ARM64 build")

if(ASTER_ARM64X STREQUAL "ARM64")
  target_link_options(aster-tip PRIVATE "/LINKREPROFULLPATHRSP:${ASTER_ARM64X_INPUTS}")
elseif(ASTER_ARM64X STREQUAL "ARM64EC")
  foreach(kind obj lib def)
    # One to a line, in quotes: "C:\...\dllmain.obj", /def:"C:\...\aster.def"
    file(STRINGS "${ASTER_ARM64X_INPUTS}" ${kind}_inputs REGEX "${kind}\"$")
    string(REPLACE "\"" "" ${kind}_inputs "${${kind}_inputs}")
    if(NOT ${kind}_inputs)
      message(FATAL_ERROR "No .${kind} in ${ASTER_ARM64X_INPUTS}")
    endif()
  endforeach()
  string(REGEX REPLACE "[/-][dD][eE][fF]:" "/defArm64Native:" def_inputs "${def_inputs}")
  target_sources(aster-tip PRIVATE ${obj_inputs})
  target_link_options(aster-tip PRIVATE /machine:arm64x ${def_inputs} ${lib_inputs})
elseif(ASTER_ARM64X)
  message(FATAL_ERROR "ASTER_ARM64X is ARM64 or ARM64EC")
endif()
