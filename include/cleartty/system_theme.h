#ifndef CLEARTTY_SYSTEM_THEME_H
#define CLEARTTY_SYSTEM_THEME_H
#include <cleartty/status.h>
#include <stdbool.h>
/* Read this user's application color preference once. Win32 uses the documented
 * AppsUseLightTheme DWORD, accepting only0/1. No default, search, caching, write
 * or notification ownership. Missing/native read failure -> IO_ERROR;
 * malformed type/value -> INVALID_DATA; NULL -> INVALID_ARGUMENT. Failures
 * preserve output. Example: query(&dark), then source_theme(source,dark,...).
 * The GUI observes WM_SETTINGCHANGE and owns subsequent queries. */
cleartty_status cleartty_system_theme_query(bool *out_dark);
#endif
