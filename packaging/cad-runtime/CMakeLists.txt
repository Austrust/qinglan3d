cmake_minimum_required(VERSION 3.18...4.0)
project(ql_cad_runtime LANGUAGES C CXX)
if(NOT MINGW)
  message(FATAL_ERROR "This optional runtime is for the MSYS2 UCRT64 package")
endif()

# OCCT's STEP exchange links TKService even for headless readers. Build this
# one library without video codecs, OpenVR or FreeImage. Use the same OCCT
# version, public headers, C++ runtime and FreeType as the other MSYS2 DLLs.
find_path(OCCT_INCLUDE Standard_Version.hxx PATH_SUFFIXES opencascade REQUIRED)
file(STRINGS "${OCCT_INCLUDE}/Standard_Version.hxx" version REGEX "^#define OCC_VERSION_COMPLETE ")
if(NOT version MATCHES "\"7\\.9\\.3\"")
  message(FATAL_ERROR "This runtime requires OCCT 7.9.3. Found ${version}. Build without --runtime or update both versions together.")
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

# GdkPixbuf links TIFF even though the viewer only requests PNG and SVG.
# Keep the matching ABI without pulling in optional image codecs such as JBIG.
FetchContent_Declare(ql_tiff
  URL https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz
  URL_HASH SHA256=672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a)
set(BUILD_SHARED_LIBS ON)
foreach(feature tiff-static tiff-tools tiff-tests tiff-contrib tiff-docs tiff-install
                jbig lerc webp libdeflate lzma jpeg zstd)
  set(${feature} OFF CACHE BOOL "Disable unused TIFF features")
endforeach()
FetchContent_MakeAvailable(ql_tiff)
set_target_properties(tiff PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_link_options(tiff PRIVATE -s)
add_custom_target(portable DEPENDS TKService tiff)
