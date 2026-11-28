# Cross toolchain: clang-cl + lld-link + llvm-rc targeting 32-bit Windows (MSVC ABI),
# with the SDK and CRT that `xwin --arch x86 splat --output ~/.xwin` installs.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR X86)

if(DEFINED ENV{XWIN_DIR})
  set(XWIN_DIR "$ENV{XWIN_DIR}")
else()
  set(XWIN_DIR "$ENV{HOME}/.xwin")
endif()
if(NOT EXISTS "${XWIN_DIR}/crt/include")
  message(FATAL_ERROR "no MSVC CRT in ${XWIN_DIR}; run: xwin --accept-license --arch x86 splat --output ~/.xwin")
endif()

set(CMAKE_C_COMPILER clang-cl)
set(CMAKE_CXX_COMPILER clang-cl)
set(CMAKE_C_COMPILER_TARGET i686-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET i686-pc-windows-msvc)
set(CMAKE_LINKER lld-link)
set(CMAKE_AR llvm-lib)
set(CMAKE_RC_COMPILER llvm-rc)
set(CMAKE_MT llvm-mt)

set(_xwin_inc
  "/imsvc${XWIN_DIR}/crt/include"
  "/imsvc${XWIN_DIR}/sdk/include/ucrt"
  "/imsvc${XWIN_DIR}/sdk/include/um"
  "/imsvc${XWIN_DIR}/sdk/include/shared")
string(JOIN " " _xwin_inc_flags ${_xwin_inc})
set(_xwin_lib_flags
  "/libpath:${XWIN_DIR}/crt/lib/x86 /libpath:${XWIN_DIR}/sdk/lib/um/x86 /libpath:${XWIN_DIR}/sdk/lib/ucrt/x86")

set(CMAKE_C_FLAGS_INIT   "${_xwin_inc_flags}")
set(CMAKE_CXX_FLAGS_INIT "${_xwin_inc_flags}")
set(CMAKE_RC_FLAGS_INIT  "/I${XWIN_DIR}/sdk/include/um /I${XWIN_DIR}/sdk/include/shared /I${XWIN_DIR}/crt/include")
foreach(kind EXE SHARED MODULE)
  set(CMAKE_${kind}_LINKER_FLAGS_INIT "${_xwin_lib_flags}")
endforeach()

# static CRT (/MT): nothing extra is needed in the prefix; debug info embedded (/Z7) + PDB at link
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded" CACHE STRING "")
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0141 NEW)

set(CMAKE_FIND_ROOT_PATH "${XWIN_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
