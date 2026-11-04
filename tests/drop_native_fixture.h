#ifndef CLEARTTY_DROP_NATIVE_FIXTURE_H
#define CLEARTTY_DROP_NATIVE_FIXTURE_H
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wchar.h>
static HDROP drop_fixture_make(const wchar_t *const *paths,size_t count) {
    size_t units=1u;
    for (size_t i=0u;i<count;++i) units+=wcslen(paths[i])+1u;
    HGLOBAL storage=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+units*sizeof(wchar_t));
    if (storage==NULL) return NULL;
    DROPFILES *files=GlobalLock(storage);
    if (files==NULL) { (void)GlobalFree(storage); return NULL; }
    files->pFiles=sizeof(DROPFILES); files->fWide=TRUE;
    wchar_t *target=(wchar_t *)((unsigned char *)files+sizeof(DROPFILES));
    for (size_t i=0u;i<count;++i) {
        size_t length=wcslen(paths[i]); memcpy(target,paths[i],(length+1u)*sizeof(wchar_t)); target+=length+1u;
    }
    (void)GlobalUnlock(storage); return (HDROP)storage;
}
#endif
