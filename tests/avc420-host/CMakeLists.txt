# The AVC420 capture client against an installed static FreeRDP: how
# scripts/avc420-capture-windows.sh builds avc420-capture.exe with MinGW-w64.
# On Linux the Makefile here builds it against the build tree instead.
cmake_minimum_required(VERSION 3.13)
project(avc420-capture C)

# Pass WinPR_DIR, FreeRDP_DIR and FreeRDP-Client_DIR (lib/cmake/WinPR3, ...).
find_package(WinPR REQUIRED)
find_package(FreeRDP REQUIRED)
find_package(FreeRDP-Client REQUIRED)

add_executable(avc420-capture avc420_capture.c)
target_link_libraries(avc420-capture PRIVATE freerdp-client freerdp winpr)
# FreeRDP's headers import its functions from a DLL on Windows unless this is
# set; this FreeRDP is static, so they are linked in instead.
target_compile_definitions(avc420-capture PRIVATE FREERDP_EXPORTS)
target_compile_options(avc420-capture PRIVATE -Wall -Wextra -Wno-deprecated-declarations)
# One .exe: no MinGW runtime DLLs beside it.
target_link_options(avc420-capture PRIVATE -static)
