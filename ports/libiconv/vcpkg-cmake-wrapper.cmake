# ClearTTY's font decoder requires GNU libiconv, not the libc/Darwin ABI.
# Resolve the real selected vcpkg package; never probe or substitute libc.
set(Iconv_IS_BUILT_IN FALSE)
find_path(Iconv_INCLUDE_DIR NAMES iconv.h
    PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include"
    NO_DEFAULT_PATH REQUIRED)
find_library(Iconv_LIBRARY_RELEASE NAMES iconv libiconv
    PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
    NO_DEFAULT_PATH REQUIRED)
find_library(CHARSET_LIBRARY_RELEASE NAMES charset libcharset
    PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
    NO_DEFAULT_PATH REQUIRED)
set(Iconv_LIBRARY "${Iconv_LIBRARY_RELEASE}")
set(_cleartty_iconv_link "${Iconv_LIBRARY_RELEASE}")
set(_cleartty_charset_link "${CHARSET_LIBRARY_RELEASE}")
if(NOT "@VCPKG_BUILD_TYPE@" STREQUAL "release")
    find_library(Iconv_LIBRARY_DEBUG NAMES iconvd libiconvd iconv libiconv
        PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib"
        NO_DEFAULT_PATH REQUIRED)
    find_library(CHARSET_LIBRARY_DEBUG NAMES charsetd libcharsetd charset libcharset
        PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib"
        NO_DEFAULT_PATH REQUIRED)
    set(_cleartty_iconv_link "$<$<CONFIG:Debug>:${Iconv_LIBRARY_DEBUG}>;$<$<NOT:$<CONFIG:Debug>>:${Iconv_LIBRARY_RELEASE}>")
    set(_cleartty_charset_link "$<$<CONFIG:Debug>:${CHARSET_LIBRARY_DEBUG}>;$<$<NOT:$<CONFIG:Debug>>:${CHARSET_LIBRARY_RELEASE}>")
endif()
_find_package(${ARGS})
if(Iconv_FOUND)
    if(NOT TARGET Iconv::Charset)
        add_library(Iconv::Charset INTERFACE IMPORTED)
    endif()
    set_target_properties(Iconv::Charset PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${Iconv_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${_cleartty_charset_link}")
    set(Iconv_LIBRARIES "${_cleartty_iconv_link};Iconv::Charset")
    set_target_properties(Iconv::Iconv PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${Iconv_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${Iconv_LIBRARIES}")
endif()
unset(_cleartty_iconv_link)
unset(_cleartty_charset_link)
