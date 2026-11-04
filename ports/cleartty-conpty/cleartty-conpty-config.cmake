get_filename_component(_cleartty_conpty_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT TARGET cleartty-conpty::conpty)
  add_library(cleartty-conpty::conpty SHARED IMPORTED)
  set_target_properties(cleartty-conpty::conpty PROPERTIES
    IMPORTED_LOCATION "${_cleartty_conpty_root}/bin/conpty.dll"
    IMPORTED_IMPLIB "${_cleartty_conpty_root}/lib/conpty.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${_cleartty_conpty_root}/include")
endif()
set(cleartty_conpty_host "${_cleartty_conpty_root}/bin/OpenConsole.exe")
set(cleartty_conpty_dll "${_cleartty_conpty_root}/bin/conpty.dll")
unset(_cleartty_conpty_root)
