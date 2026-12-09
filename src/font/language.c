#include <cleartty/font_language.h>
#include "../common/allocation_internal.h"
#include <hb.h>

static cleartty_status language_status(hb_language_storage_status_t status) {
    switch(status) {
    case HB_LANGUAGE_STORAGE_OK:return CLEARTTY_OK;
    case HB_LANGUAGE_STORAGE_INVALID_ARGUMENT:return CLEARTTY_INVALID_ARGUMENT;
    case HB_LANGUAGE_STORAGE_INVALID_STATE:return CLEARTTY_INVALID_STATE;
    case HB_LANGUAGE_STORAGE_OUT_OF_MEMORY:return CLEARTTY_OUT_OF_MEMORY;
    case HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:return CLEARTTY_CAPACITY_EXCEEDED;
    case HB_LANGUAGE_STORAGE_INVALID_DATA:return CLEARTTY_INVALID_DATA;
    default:return CLEARTTY_DEPENDENCY_ERROR;
    }
}
static hb_language_storage_status_t language_allocate(void *context,size_t bytes,void **out) {
    cleartty_font_language_owner *owner=context;
    stl_status status=owner->_allocator.allocate(owner->_allocator.context,bytes,out);
    switch(status) {
    case STL_OK:return HB_LANGUAGE_STORAGE_OK;
    case STL_OUT_OF_MEMORY:return HB_LANGUAGE_STORAGE_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED:return HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED;
    case STL_INVALID_ARGUMENT:return HB_LANGUAGE_STORAGE_INVALID_ARGUMENT;
    default:return HB_LANGUAGE_STORAGE_DEPENDENCY_ERROR;
    }
}
static void language_deallocate(void *context,void *storage,size_t bytes) {
    cleartty_font_language_owner *owner=context;owner->_allocator.deallocate(owner->_allocator.context,storage,bytes);
}
static hb_language_allocator_t language_allocator(cleartty_font_language_owner *owner) {
    return (hb_language_allocator_t){owner,language_allocate,language_deallocate};
}
static bool language_empty(const cleartty_font_language_owner *owner) {
    return owner->_allocator.context==NULL && owner->_allocator.allocate==NULL && owner->_allocator.deallocate==NULL;
}
bool cleartty_font_language_active(const cleartty_font_language_owner *owner) {return owner!=NULL && allocator_valid(owner->_allocator);}
cleartty_status cleartty_font_language_status(void) {return language_status(hb_language_storage_status());}
cleartty_status cleartty_font_language_close(cleartty_font_language_owner *owner) {
    if(owner==NULL)return CLEARTTY_INVALID_ARGUMENT;
    if(language_empty(owner))return CLEARTTY_OK;
    if(!cleartty_font_language_active(owner))return CLEARTTY_INVALID_STATE;
    hb_language_allocator_t native=language_allocator(owner);
    cleartty_status status=language_status(hb_language_storage_close(&native));
    if(status==CLEARTTY_OK)*owner=(cleartty_font_language_owner){0};
    return status;
}
cleartty_status cleartty_font_language_open(stl_allocator allocator,cleartty_font_language_owner *owner) {
    if(!allocator_valid(allocator) || owner==NULL)return CLEARTTY_INVALID_ARGUMENT;
    if(!language_empty(owner))return CLEARTTY_INVALID_STATE;
    hb_language_allocator_t native=language_allocator(owner);
    cleartty_status status=language_status(hb_language_storage_open(&native));
    if(status!=CLEARTTY_OK)return status;
    owner->_allocator=allocator;
    if(hb_language_get_default()!=HB_LANGUAGE_INVALID)return CLEARTTY_OK;
    status=cleartty_font_language_status();
    if(status==CLEARTTY_OK)status=CLEARTTY_DEPENDENCY_ERROR;
    cleartty_status cleanup=cleartty_font_language_close(owner);
    return cleanup==CLEARTTY_OK?status:cleanup;
}
