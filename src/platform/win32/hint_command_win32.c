#include <cleartty/hint_command.h>
#include <cleartty/drop.h>
#include "../../common/owned_bytes_internal.h"
#include <windows.h>
#include <file/fs.h>
#include <string.h>

static bool hint_absolute(vstr path) {
    if(path.len>=3u && ((path.data[0]>='A' && path.data[0]<='Z') || (path.data[0]>='a' && path.data[0]<='z')) &&
        path.data[1]==':' && (path.data[2]=='/' || path.data[2]=='\\')) return true;
    if(path.len<5u || path.data[0]!='\\' || path.data[1]!='\\') return false;
    size_t server=2u;while(server<path.len && path.data[server]!='\\' && path.data[server]!='/') ++server;
    return server>2u && server+1u<path.len && path.data[server+1u]!='\\' && path.data[server+1u]!='/';
}
static cleartty_status hint_wide(stl_allocator allocator,vstr value,void **owner,size_t *bytes,wchar_t **out) {
    if(value.len==0u || value.len>4u*32767u || !vstr_utf8_valid(value) || memchr(value.data,0,value.len)!=NULL) return CLEARTTY_INVALID_DATA;
    int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data,(int)value.len,NULL,0);
    if(units<=0) return CLEARTTY_INVALID_DATA;
    if(units>=32767) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage=NULL;size_t allocated=0u;
    cleartty_status status=array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&storage,&allocated);
    if(status!=CLEARTTY_OK) return status;
    wchar_t *wide=storage;
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data,(int)value.len,wide,units)!=units) {
        allocator.deallocate(allocator.context,storage,allocated);return CLEARTTY_INVALID_DATA;
    }
    wide[units]=L'\0';*owner=storage;*bytes=allocated;*out=wide;return CLEARTTY_OK;
}
cleartty_status cleartty_hint_command_admit(stl_allocator allocator,vstr executable) {
    if(!allocator_valid(allocator) || !vstr_is_valid(executable)) return CLEARTTY_INVALID_ARGUMENT;
    if(!hint_absolute(executable) || executable.len<4u ||
        !vstr_ieq(vstr_sub(executable,executable.len-4u,4u),vstr_from_cstr(".exe"))) return CLEARTTY_INVALID_DATA;
    if (!vstr_utf8_valid(executable) || memchr(executable.data, 0, executable.len)) return CLEARTTY_INVALID_DATA;
    cleartty_owned_bytes path = {0};
    cleartty_status status = cleartty_owned_bytes_copy(allocator, executable, CLEARTTY_HINT_MAX_EXPANSION, &path);
    if (status != CLEARTTY_OK) return status;
    fs_stat_t info;
    if (fs_stat(path.bytes.data, &info) != 0) status = CLEARTTY_IO_ERROR;
    else if (!info.is_file) status = CLEARTTY_INVALID_DATA;
    cleartty_owned_bytes_destroy(&path);
    return status;
}
cleartty_status cleartty_hint_command_launch(stl_allocator allocator,const cleartty_hint_plan *plan) {
    if(!allocator_valid(allocator) || plan==NULL || plan->action!=CLEARTTY_HINT_COMMAND || plan->executable.bytes.data==NULL || plan->directory.bytes.data==NULL ||
        plan->argument_count>CLEARTTY_HINT_MAX_ARGUMENTS) return CLEARTTY_INVALID_ARGUMENT;
    vstr exe=plan->executable.bytes,directory=plan->directory.bytes;
    if(!hint_absolute(exe) || !hint_absolute(directory) || exe.len<4u || !vstr_ieq(vstr_sub(exe,exe.len-4u,4u),vstr_from_cstr(".exe"))) return CLEARTTY_INVALID_DATA;
    vstr arguments[CLEARTTY_HINT_MAX_ARGUMENTS+1u]={exe};
    if (exe.len>CLEARTTY_HINT_MAX_EXPANSION) return CLEARTTY_CAPACITY_EXCEEDED;
    for(size_t i=0u;i<plan->argument_count;++i) {
        if(plan->arguments[i].bytes.data==NULL) return CLEARTTY_INVALID_DATA;
        if(plan->arguments[i].bytes.len>CLEARTTY_HINT_MAX_EXPANSION) return CLEARTTY_CAPACITY_EXCEEDED;
        arguments[i+1u]=plan->arguments[i].bytes;
    }
    cleartty_owned_bytes command={0}; void *owners[3]={0}; size_t sizes[3]={0};
    cleartty_status status=cleartty_windows_arguments_format(allocator,arguments,plan->argument_count+1u,4u*32767u,&command);
    wchar_t *program=NULL,*cwd=NULL,*line=NULL;
    if(status==CLEARTTY_OK) status=hint_wide(allocator,exe,&owners[0],&sizes[0],&program);
    if(status==CLEARTTY_OK) status=hint_wide(allocator,directory,&owners[1],&sizes[1],&cwd);
    if(status==CLEARTTY_OK) status=hint_wide(allocator,command.bytes,&owners[2],&sizes[2],&line);
    if(status==CLEARTTY_OK) {
        STARTUPINFOW startup={0};startup.cb=sizeof(startup);PROCESS_INFORMATION child={0};
        if(!CreateProcessW(program,line,NULL,NULL,FALSE,CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW,NULL,cwd,&startup,&child)) status=CLEARTTY_IO_ERROR;
        else {
            bool thread_closed=CloseHandle(child.hThread)!=0;
            bool process_closed=CloseHandle(child.hProcess)!=0;
            if(!thread_closed || !process_closed) status=CLEARTTY_DEPENDENCY_ERROR;
        }
    }
    cleartty_owned_bytes_destroy(&command);
    for(size_t i=0u;i<3u;++i) if(owners[i]!=NULL) allocator.deallocate(allocator.context,owners[i],sizes[i]);
    return status;
}
