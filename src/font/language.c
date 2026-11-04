#include <cleartty/font_language.h>
#include "../common/allocation_internal.h"
#include <hb.h>

static gty_status language_status(hb_language_storage_status_t status) {
    switch(status) {
    case HB_LANGUAGE_STORAGE_OK:return GTY_OK;
    case HB_LANGUAGE_STORAGE_INVALID_ARGUMENT:return GTY_INVALID_ARGUMENT;
    case HB_LANGUAGE_STORAGE_INVALID_STATE:return GTY_INVALID_STATE;
    case HB_LANGUAGE_STORAGE_OUT_OF_MEMORY:return GTY_OUT_OF_MEMORY;
    case HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:return GTY_CAPACITY_EXCEEDED;
    case HB_LANGUAGE_STORAGE_INVALID_DATA:return GTY_INVALID_DATA;
    default:return GTY_DEPENDENCY_ERROR;
    }
}
static hb_language_storage_status_t language_allocate(void *context,size_t bytes,void **out) {
    gty_font_language_owner *owner=context;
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
    gty_font_language_owner *owner=context;owner->_allocator.deallocate(owner->_allocator.context,storage,bytes);
}
static hb_language_allocator_t language_allocator(gty_font_language_owner *owner) {
    return (hb_language_allocator_t){owner,language_allocate,language_deallocate};
}
static bool language_empty(const gty_font_language_owner *owner) {
    return owner->_allocator.context==NULL && owner->_allocator.allocate==NULL && owner->_allocator.deallocate==NULL;
}
bool gty_font_language_active(const gty_font_language_owner *owner) {return owner!=NULL && gty_allocator_valid(owner->_allocator);}
gty_status gty_font_language_status(void) {return language_status(hb_language_storage_status());}
gty_status gty_font_language_close(gty_font_language_owner *owner) {
    if(owner==NULL)return GTY_INVALID_ARGUMENT;
    if(language_empty(owner))return GTY_OK;
    if(!gty_font_language_active(owner))return GTY_INVALID_STATE;
    hb_language_allocator_t native=language_allocator(owner);
    gty_status status=language_status(hb_language_storage_close(&native));
    if(status==GTY_OK)*owner=(gty_font_language_owner){0};
    return status;
}
gty_status gty_font_language_open(stl_allocator allocator,gty_font_language_owner *owner) {
    if(!gty_allocator_valid(allocator) || owner==NULL)return GTY_INVALID_ARGUMENT;
    if(!language_empty(owner))return GTY_INVALID_STATE;
    hb_language_allocator_t native=language_allocator(owner);
    gty_status status=language_status(hb_language_storage_open(&native));
    if(status!=GTY_OK)return status;
    owner->_allocator=allocator;
    if(hb_language_get_default()!=HB_LANGUAGE_INVALID)return GTY_OK;
    status=gty_font_language_status();
    if(status==GTY_OK)status=GTY_DEPENDENCY_ERROR;
    gty_status cleanup=gty_font_language_close(owner);
    return cleanup==GTY_OK?status:cleanup;
}
