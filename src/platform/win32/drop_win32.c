#include "drop_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <shlobj.h>
#include <limits.h>

/* Check the native multi-string bounds before asking Shell32 to walk it. */
static cleartty_status drop_native_admit(HDROP drop) {
    SIZE_T bytes=GlobalSize((HGLOBAL)drop);
    const size_t maximum=sizeof(DROPFILES)+2u*(CLEARTTY_DROP_MAX_BYTES+CLEARTTY_DROP_MAX_FILES+1u);
    if (bytes<sizeof(DROPFILES)+2u*sizeof(wchar_t)) return CLEARTTY_INVALID_DATA;
    if (bytes>maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    const DROPFILES *files=GlobalLock((HGLOBAL)drop);
    if (files==NULL) return CLEARTTY_DEPENDENCY_ERROR;
    cleartty_status status=CLEARTTY_INVALID_DATA;
    if (files->fWide && files->pFiles>=sizeof(DROPFILES) && files->pFiles%sizeof(wchar_t)==0u && files->pFiles<bytes) {
        const wchar_t *paths=(const wchar_t *)((const unsigned char *)files+files->pFiles);
        size_t units=(bytes-files->pFiles)/sizeof(wchar_t),count=0u,at=0u;
        bool malformed=false;
        while (at<units && paths[at]!=L'\0') {
            size_t start=at;
            while (at<units && paths[at]!=L'\0') ++at;
            if (at==units || at-start>32767u) { malformed=true; break; }
            ++count; ++at;
            if (count>CLEARTTY_DROP_MAX_FILES) { status=CLEARTTY_CAPACITY_EXCEEDED; break; }
        }
        if (!malformed && status!=CLEARTTY_CAPACITY_EXCEEDED && count!=0u && at<units && paths[at]==L'\0') status=CLEARTTY_OK;
    }
    SetLastError(ERROR_SUCCESS);
    if (!GlobalUnlock((HGLOBAL)drop) && GetLastError()!=ERROR_SUCCESS) return CLEARTTY_DEPENDENCY_ERROR;
    return status;
}
cleartty_status win32_drop_text(stl_allocator allocator,HDROP drop,cleartty_drop_mode mode,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || drop==NULL || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    cleartty_status status=drop_native_admit(drop); if (status!=CLEARTTY_OK) return status;
    UINT count=DragQueryFileW(drop,UINT_MAX,NULL,0u);
    if (count==0u) return CLEARTTY_INVALID_DATA;
    if (count>CLEARTTY_DROP_MAX_FILES) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_owned_bytes owners[CLEARTTY_DROP_MAX_FILES]={0}; vstr paths[CLEARTTY_DROP_MAX_FILES]={0};
    size_t total=0u;
    for (UINT i=0u;status==CLEARTTY_OK && i<count;++i) {
        UINT units=DragQueryFileW(drop,i,NULL,0u);
        if (units==0u || units>32767u) { status=CLEARTTY_INVALID_DATA; break; }
        void *scratch=NULL; size_t bytes=0u;
        status=array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&scratch,&bytes);
        if (status!=CLEARTTY_OK) break;
        wchar_t *wide=scratch;
        if (DragQueryFileW(drop,i,wide,units+1u)!=units || wide[units]!=L'\0') status=CLEARTTY_INVALID_DATA;
        int length=0;
        if (status==CLEARTTY_OK) {
            length=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide,(int)units,NULL,0,NULL,NULL);
            if (length<=0) status=CLEARTTY_INVALID_DATA;
            else if ((size_t)length>CLEARTTY_DROP_MAX_BYTES-total) status=CLEARTTY_CAPACITY_EXCEEDED;
        }
        if (status==CLEARTTY_OK) {
            status=owned_bytes_allocate(allocator,(size_t)length,CLEARTTY_DROP_MAX_BYTES,&owners[i]);
            if (status==CLEARTTY_OK) {
                if (WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide,(int)units,(char *)owners[i].bytes.data,length,NULL,NULL)!=length) status=CLEARTTY_INVALID_DATA;
                else { paths[i]=owners[i].bytes; total+=(size_t)length; }
            }
        }
        allocator.deallocate(allocator.context,scratch,bytes);
    }
    if (status==CLEARTTY_OK) status=cleartty_drop_format(allocator,mode,paths,count,out);
    for (UINT i=0u;i<count;++i) cleartty_owned_bytes_destroy(&owners[i]);
    return status;
}
