cmake_minimum_required(VERSION 3.18...4.0)
project(ql_cad_runtime LANGUAGES CXX)
if(NOT MINGW)
  message(FATAL_ERROR "This optional runtime is for the MSYS2 UCRT64 package")
endif()

# OCCT's STEP exchange links TKService even for headless readers. Build this
# one library without video codecs, OpenVR or FreeImage. Use the same OCCT
# version, public headers, C++ runtime and FreeType as the other MSYS2 DLLs.
find_path(OCCT_INCLUDE Standard_Version.hxx PATH_SUFFIXES opencascade REQUIRED)
file(STRINGS "${OCCT_INCLUDE}/Standard_Version.hxx" version REGEX "^#define OCC_VERSION_COMPLETE ")
if(NOT version MATCHES "\"7\\.9\\.3\"")
  message(FATAL_ERROR "This runtime requires OCCT 7.9.3. Found ${version}. Build without --tk-service or update both versions together.")
endif()
include(FetchContent)
FetchContent_Declare(occt
  URL https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/refs/tags/V7_9_3
  URL_HASH SHA256=5ecf094ec6b12d5413dfb851d8c3590c354058aee556e32e408bdfbf8c357d57
  SOURCE_SUBDIR src/Aspect)
FetchContent_MakeAvailable(occt)
find_package(Freetype REQUIRED)
find_library(TKERNEL TKernel REQUIRED)
find_library(TKMATH TKMath REQUIRED)
add_library(TKService SHARED)
target_compile_features(TKService PRIVATE cxx_std_17)
target_compile_definitions(TKService PRIVATE HAVE_FREETYPE _USE_MATH_DEFINES UNICODE _UNICODE)
target_include_directories(TKService PRIVATE "${OCCT_INCLUDE}")
target_link_libraries(TKService PRIVATE ${TKERNEL} ${TKMATH} Freetype::Freetype winmm advapi32 user32)
# The MSYS2 TKXCAF and TKV3d import libraries also reference C++ vtables
# in TKService. The explicit OCCT export annotations alone omit those.
target_link_options(TKService PRIVATE -s -Wl,--export-all-symbols)
file(STRINGS "${occt_SOURCE_DIR}/src/TKService/PACKAGES" packages)
foreach(package IN LISTS packages)
  file(GLOB sources "${occt_SOURCE_DIR}/src/${package}/*.cxx")
  target_sources(TKService PRIVATE ${sources})
  target_compile_definitions(TKService PRIVATE "__${package}_DLL")
endforeach()
