vcpkg_download_distfile(CONPTY_ARCHIVE
  URLS "https://api.nuget.org/v3-flatcontainer/microsoft.windows.console.conpty/1.25.260930003/microsoft.windows.console.conpty.1.25.260930003.nupkg"
  FILENAME "microsoft.windows.console.conpty.1.25.260930003.zip"
  SHA512 2eea8c93daf9a13cde4677b7e483a551d490ec3923a2b3886dc9ce0c667cd4cbe65294ebff5541433ddf01d08d0b091fb91d0c96eabe1fbad2dc77acfc0d5f3b)
vcpkg_extract_source_archive(CONPTY_SOURCE ARCHIVE "${CONPTY_ARCHIVE}" NO_REMOVE_ONE_LEVEL)
vcpkg_download_distfile(CONPTY_LICENSE
  URLS "https://raw.githubusercontent.com/microsoft/terminal/main/LICENSE"
  FILENAME "cleartty-conpty-MIT-LICENSE"
  SHA512 8366bdc59864d254d525e540c15f6500727cecb288a62a73d6714def834f56ef7fc80adb19f049f3324f03fa22073f61bf127ed84e37c6cdb1a7e28249752597)
file(INSTALL "${CONPTY_SOURCE}/inc/conpty.h" DESTINATION "${CURRENT_PACKAGES_DIR}/include")
foreach(prefix IN ITEMS "" "debug/")
  file(INSTALL "${CONPTY_SOURCE}/runtimes/win-${VCPKG_TARGET_ARCHITECTURE}/native/conpty.dll"
    "${CONPTY_SOURCE}/build/native/runtimes/${VCPKG_TARGET_ARCHITECTURE}/OpenConsole.exe"
    DESTINATION "${CURRENT_PACKAGES_DIR}/${prefix}bin")
  file(INSTALL "${CONPTY_SOURCE}/runtimes/win-${VCPKG_TARGET_ARCHITECTURE}/lib/uap10.0/conpty.lib"
    DESTINATION "${CURRENT_PACKAGES_DIR}/${prefix}lib")
endforeach()
file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/cleartty-conpty-config.cmake"
  DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST "${CONPTY_LICENSE}")
set(VCPKG_POLICY_ALLOW_EXES_IN_BIN enabled)
