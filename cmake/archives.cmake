# bzip2 for archives and for nod (cmake/disc.cmake): library only
FetchContent_Declare(bzip2 URL https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz
                     URL_HASH SHA256=ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269)
FetchContent_MakeAvailable(bzip2)
add_library(bz2 STATIC ${bzip2_SOURCE_DIR}/blocksort.c ${bzip2_SOURCE_DIR}/huffman.c ${bzip2_SOURCE_DIR}/crctable.c ${bzip2_SOURCE_DIR}/randtable.c
            ${bzip2_SOURCE_DIR}/compress.c ${bzip2_SOURCE_DIR}/decompress.c ${bzip2_SOURCE_DIR}/bzlib.c)
target_include_directories(bz2 PUBLIC ${bzip2_SOURCE_DIR})
target_compile_options(bz2 PRIVATE -w -O2)
# liblzma for 7z archives (LZMA/LZMA2) (runtime/src/android/unpack.cpp): library only
FetchContent_Declare(xz URL https://github.com/tukaani-project/xz/archive/refs/tags/v5.8.5.tar.gz
                     URL_HASH SHA256=bb8cd43164df8cc54ed3359a66a78e8805a1fed0d40c7bac04ba89fac837c4f1)
foreach(opt XZ_NLS XZ_DOC XZ_TOOL_XZ XZ_TOOL_XZDEC XZ_TOOL_LZMADEC XZ_TOOL_LZMAINFO XZ_TOOL_SCRIPTS XZ_DOXYGEN)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(xz)
# libarchive's find_package(LibLZMA) takes these as found (no library file exists at configure time;
# its try-compile checks then fail quietly: LZMA_API_STATIC is a Windows matter, the MT encoder unused)
set(LIBLZMA_INCLUDE_DIR ${xz_SOURCE_DIR}/src/liblzma/api CACHE PATH "" FORCE)
set(LIBLZMA_LIBRARY liblzma CACHE STRING "" FORCE)
foreach(v LIBLZMA_HAS_AUTO_DECODER LIBLZMA_HAS_EASY_ENCODER LIBLZMA_HAS_LZMA_PRESET)
  set(${v} 1 CACHE INTERNAL "")
endforeach()
# the same for bzip2 and the zstd in runtime/third_party
set(BZIP2_INCLUDE_DIR ${bzip2_SOURCE_DIR} CACHE PATH "" FORCE)
set(BZIP2_LIBRARIES bz2 CACHE STRING "" FORCE)
set(ZSTD_INCLUDE_DIR ${ZSTD_DIR} CACHE PATH "" FORCE)
set(ZSTD_LIBRARY zstd_dec CACHE STRING "" FORCE)
set(HAVE_LIBZSTD 1 CACHE INTERNAL "")
set(HAVE_ZSTD_compressStream 0 CACHE INTERNAL "")
set(HAVE_ZSTD_minCLevel 0 CACHE INTERNAL "")
# runtime/src/android/unpack.cpp: archives, read only, no crypto
FetchContent_Declare(libarchive URL https://github.com/libarchive/libarchive/archive/refs/tags/v3.8.12.tar.gz
                     URL_HASH SHA256=3a4944481eaf483ce1773684aadffc6573a4b59943a0db8424cc18271e7b9ef4)
foreach(opt ENABLE_MBEDTLS ENABLE_NETTLE ENABLE_OPENSSL ENABLE_LIBB2 ENABLE_LZ4 ENABLE_LZO
            ENABLE_LIBXML2 ENABLE_WIN32_XMLLITE ENABLE_BSDXML ENABLE_EXPAT ENABLE_PCREPOSIX ENABLE_PCRE2POSIX ENABLE_LIBGCC ENABLE_CNG ENABLE_MD
            ENABLE_TAR ENABLE_CPIO ENABLE_CAT ENABLE_UNZIP ENABLE_XATTR ENABLE_ACL ENABLE_ICONV ENABLE_TEST ENABLE_INSTALL ENABLE_COVERAGE ENABLE_WERROR)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
foreach(opt ENABLE_ZSTD ENABLE_BZip2)
  set(${opt} ON CACHE BOOL "" FORCE)
endforeach()
set(ENABLE_ZLIB ON CACHE BOOL "" FORCE)
set(ENABLE_LZMA ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(libarchive)
