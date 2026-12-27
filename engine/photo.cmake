# Streaming readers. Use the same source trees and static dependencies on each target.
include(ExternalProject)
FetchContent_Declare(pngsrc URL https://codeload.github.com/pnggroup/libpng/tar.gz/v1.6.59
  URL_HASH SHA256=2540302A1844AD2B2B501977ABECFA850F265F97B78F065A712AB4074A89F5B5 SOURCE_SUBDIR unused)
FetchContent_Declare(zsource URL https://codeload.github.com/madler/zlib/tar.gz/v1.4
  URL_HASH SHA256=4331355048E286908260FDBEAA0B8CF75CEAF2907C75855A093A6487C7032AAA SOURCE_SUBDIR unused)
FetchContent_Declare(turbo URL https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/3.2.2
  URL_HASH SHA256=4472C52069C5E42CEB073ECF56CFB88C832227C7E04A6D2B53FE32CD47C7E4D9 SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(pngsrc zsource turbo)

set(z_files adler32.c crc32.c deflate.c inffast.c inflate.c inftrees.c trees.c zutil.c)
list(TRANSFORM z_files PREPEND "${zsource_SOURCE_DIR}/")
set(png_files png.c pngerror.c pngget.c pngmem.c pngpread.c pngread.c pngrio.c
  pngrtran.c pngrutil.c pngset.c pngtrans.c pngwio.c pngwrite.c pngwtran.c pngwutil.c)
list(TRANSFORM png_files PREPEND "${pngsrc_SOURCE_DIR}/")
configure_file("${pngsrc_SOURCE_DIR}/scripts/pnglibconf.h.prebuilt" pnglibconf.h COPYONLY)
add_library(png_reader STATIC ${z_files} ${png_files})
target_include_directories(png_reader PUBLIC "${pngsrc_SOURCE_DIR}" "${zsource_SOURCE_DIR}" "${CMAKE_BINARY_DIR}")
target_compile_definitions(png_reader PRIVATE PNG_ARM_NEON_OPT=0 PNG_INTEL_SSE_OPT=0
  PNG_POWERPC_VSX_OPT=0 PNG_MIPS_MSA_OPT=0)

# libjpeg-turbo requires its own top-level build. Propagate the cross-compiler,
# ABI and deployment target to keep the runtime independent of system codecs.
set(jpeg_dir "${CMAKE_BINARY_DIR}/jpeg")
set(jpeg_args)
foreach(setting CMAKE_TOOLCHAIN_FILE ANDROID_ABI ANDROID_PLATFORM ANDROID_NDK
    CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT)
  if(DEFINED ${setting})
    list(APPEND jpeg_args "-D${setting}=${${setting}}")
  endif()
endforeach()
if(MSVC)
  set(jpeg_lib "${jpeg_dir}/lib/jpeg-static.lib")
else()
  set(jpeg_lib "${jpeg_dir}/lib/libjpeg.a")
endif()
ExternalProject_Add(jpeg_reader SOURCE_DIR "${turbo_SOURCE_DIR}" BINARY_DIR "${jpeg_dir}"
  CMAKE_ARGS ${jpeg_args} -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DCMAKE_C_VISIBILITY_PRESET=hidden -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY_RELEASE=${jpeg_dir}/lib
    -DENABLE_SHARED=OFF -DWITH_TURBOJPEG=OFF -DWITH_SIMD=OFF -DWITH_CRT_DLL=OFF
  BUILD_COMMAND ${CMAKE_COMMAND} --build . --config Release --target jpeg-static --parallel 3
  BUILD_BYPRODUCTS "${jpeg_lib}" INSTALL_COMMAND "")
add_dependencies(moipicture jpeg_reader)
target_include_directories(moipicture PRIVATE "${turbo_SOURCE_DIR}/src" "${jpeg_dir}")
target_link_libraries(moipicture PRIVATE png_reader "${jpeg_lib}")
configure_file("${pngsrc_SOURCE_DIR}/LICENSE" "${pack}/libpng.txt" COPYONLY)
configure_file("${zsource_SOURCE_DIR}/LICENSE" "${pack}/zlib.txt" COPYONLY)
configure_file("${turbo_SOURCE_DIR}/LICENSE.md" "${pack}/libjpeg-turbo.txt" COPYONLY)
configure_file("${turbo_SOURCE_DIR}/README.ijg" "${pack}/ijg.txt" COPYONLY)
