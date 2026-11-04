#include "drop_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <shlobj.h>
#include <limits.h>

/* Check the native multi-string bounds before asking Shell32 to walk it. */
static gty_status drop_native_admit(HDROP drop) {
    SIZE_T bytes=GlobalSize((HGLOBAL)drop);
    const size_t maximum=sizeof(DROPFILES)+2u*(GTY_DROP_MAX_BYTES+GTY_DROP_MAX_FILES+1u);
    if (bytes<sizeof(DROPFILES)+2u*sizeof(wchar_t)) return GTY_INVALID_DATA;
    if (bytes>maximum) return GTY_CAPACITY_EXCEEDED;
    const DROPFILES *files=GlobalLock((HGLOBAL)drop);
    if (files==NULL) return GTY_DEPENDENCY_ERROR;
    gty_status status=GTY_INVALID_DATA;
    if (files->fWide && files->pFiles>=sizeof(DROPFILES) && files->pFiles%sizeof(wchar_t)==0u && files->pFiles<bytes) {
        const wchar_t *paths=(const wchar_t *)((const unsigned char *)files+files->pFiles);
        size_t units=(bytes-files->pFiles)/sizeof(wchar_t),count=0u,at=0u;
        bool malformed=false;
        while (at<units && paths[at]!=L'\0') {
            size_t start=at;
            while (at<units && paths[at]!=L'\0') ++at;
            if (at==units || at-start>32767u) { malformed=true; break; }
            ++count; ++at;
            if (count>GTY_DROP_MAX_FILES) { status=GTY_CAPACITY_EXCEEDED; break; }
        }
        if (!malformed && status!=GTY_CAPACITY_EXCEEDED && count!=0u && at<units && paths[at]==L'\0') status=GTY_OK;
    }
    SetLastError(ERROR_SUCCESS);
    if (!GlobalUnlock((HGLOBAL)drop) && GetLastError()!=ERROR_SUCCESS) return GTY_DEPENDENCY_ERROR;
    return status;
}
gty_status gty_win32_drop_text(stl_allocator allocator,HDROP drop,gty_drop_mode mode,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || drop==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    gty_status status=drop_native_admit(drop); if (status!=GTY_OK) return status;
    UINT count=DragQueryFileW(drop,UINT_MAX,NULL,0u);
    if (count==0u) return GTY_INVALID_DATA;
    if (count>GTY_DROP_MAX_FILES) return GTY_CAPACITY_EXCEEDED;
    gty_owned_bytes owners[GTY_DROP_MAX_FILES]={0}; vstr paths[GTY_DROP_MAX_FILES]={0};
    size_t total=0u;
    for (UINT i=0u;status==GTY_OK && i<count;++i) {
        UINT units=DragQueryFileW(drop,i,NULL,0u);
        if (units==0u || units>32767u) { status=GTY_INVALID_DATA; break; }
        void *scratch=NULL; size_t bytes=0u;
        status=gty_array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&scratch,&bytes);
        if (status!=GTY_OK) break;
        wchar_t *wide=scratch;
        if (DragQueryFileW(drop,i,wide,units+1u)!=units || wide[units]!=L'\0') status=GTY_INVALID_DATA;
        int length=0;
        if (status==GTY_OK) {
            length=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide,(int)units,NULL,0,NULL,NULL);
            if (length<=0) status=GTY_INVALID_DATA;
            else if ((size_t)length>GTY_DROP_MAX_BYTES-total) status=GTY_CAPACITY_EXCEEDED;
        }
        if (status==GTY_OK) {
            status=gty_owned_bytes_allocate(allocator,(size_t)length,GTY_DROP_MAX_BYTES,&owners[i]);
            if (status==GTY_OK) {
                if (WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide,(int)units,(char *)owners[i].bytes.data,length,NULL,NULL)!=length) status=GTY_INVALID_DATA;
                else { paths[i]=owners[i].bytes; total+=(size_t)length; }
            }
        }
        allocator.deallocate(allocator.context,scratch,bytes);
    }
    if (status==GTY_OK) status=gty_drop_format(allocator,mode,paths,count,out);
    for (UINT i=0u;i<count;++i) gty_owned_bytes_destroy(&owners[i]);
    return status;
}
