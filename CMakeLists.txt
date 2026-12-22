cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Define VITASDK to point at the VitaSDK install.")
  endif()
endif()

project(VitaWarm C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# VitaWarm *KERNEL plugin (Stage 4). No VPK, no user module, no hooks.
add_executable(VitaWarm src/vitawarm_v1_beta.c)
target_compile_options(VitaWarm PRIVATE
  -O1 -Wall -Wextra -ffreestanding -fno-builtin -fno-stack-protector
  -fno-unwind-tables -fno-asynchronous-unwind-tables
  -mgeneral-regs-only
)
target_link_options(VitaWarm PRIVATE -nostdlib -nodefaultlibs)
target_link_libraries(VitaWarm
  SceSysmemForDriver_stub
  SceDisplayForDriver_stub
  SceCtrlForDriver_stub
  SceThreadmgrForDriver_stub
  SceIofilemgrForDriver_stub
)
set(VITA_MAKE_FSELF_FLAGS "")
set(VITA_ELF_CREATE_FLAGS "")
vita_create_self("VitaWarm.skprx" VitaWarm
  UNSAFE
  CONFIG ${CMAKE_SOURCE_DIR}/iftu/exports.yml
)
