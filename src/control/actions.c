#include <cleartty/actions.h>

#include <string.h>

static uint64_t gty_keybind_key(const gty_keybind *entry) {
    return ((uint64_t)entry->key << 32u) | entry->mods;
}

static gty_status gty_action_status(cmeta_status status) {
    if (status == CMETA_OK) return GTY_OK;
    if (status == CMETA_INVALID_ARGUMENT) return GTY_INVALID_ARGUMENT;
    if (status == CMETA_CAPACITY_EXCEEDED) return GTY_CAPACITY_EXCEEDED;
    if (status == CMETA_CALLBACK_ERROR) return GTY_CALLBACK_ERROR;
    return GTY_DEPENDENCY_ERROR;
}

gty_status gty_action_chain_init(gty_action_chain *chain, void *target_context,
                                 gty_action_interceptor_target_fn target) {
    if (chain == NULL || target == NULL) return GTY_INVALID_ARGUMENT;
    *chain = (gty_action_chain){0};
    chain->interceptor.target_context = target_context;
    chain->interceptor.target = target;
    chain->interceptor.hooks = chain->hooks;
    return GTY_OK;
}

gty_status gty_action_chain_add(gty_action_chain *chain,
                                gty_action_interceptor_hook hook) {
    if (chain == NULL || chain->interceptor.target == NULL || chain->invoking ||
        (hook.before == NULL && hook.after == NULL && hook.on_error == NULL))
        return GTY_INVALID_ARGUMENT;
    if (chain->hook_count == GTY_ACTION_MAX_HOOKS) return GTY_CAPACITY_EXCEEDED;
    chain->hooks[chain->hook_count++] = hook;
    chain->interceptor.hook_count = chain->hook_count;
    return GTY_OK;
}

void gty_action_chain_reset(gty_action_chain *chain) {
    if (chain == NULL || chain->invoking) return;
    *chain = (gty_action_chain){0};
}

gty_status gty_action_chain_dispatch(gty_action_chain *chain,
                                     const gty_action_request *request,
                                     gty_action_response *response) {
    gty_action_response candidate = {false};
    cmeta_status status;
    if (chain == NULL || request == NULL || response == NULL ||
        chain->interceptor.target == NULL) return GTY_INVALID_ARGUMENT;
    if (chain->invoking) return GTY_INVALID_STATE;
    if (!vstr_is_valid(request->text)) return GTY_INVALID_ARGUMENT;
    chain->invoking = true;
    status = gty_action_interceptor_invoke(&chain->interceptor, request, &candidate);
    chain->invoking = false;
    if (status == CMETA_BUSY) {
        candidate.handled = true;
        *response = candidate;
        return GTY_OK;
    }
    if (status != CMETA_OK) return gty_action_status(status);
    *response = candidate;
    return GTY_OK;
}

gty_status gty_keybind_table_init(gty_keybind_table *table,
                                  const gty_keybind *entries, size_t count) {
    size_t index, prefixes = 0u, secondary = 0u;
    if (table == NULL || (count != 0u && entries == NULL)) return GTY_INVALID_ARGUMENT;
    if (count > GTY_KEYBIND_MAX_ENTRIES) return GTY_CAPACITY_EXCEEDED;
    *table = (gty_keybind_table){0};
    for (index = 0u; index < count; ++index) {
        const gty_keybind *entry = &entries[index];
        if (entry->key == 0u || entry->key > 0xfeu ||
            (entry->mods & ~UINT32_C(31)) != 0u ||
            entry->action == GTY_ACTION_TEXT || gty_action_to_string(entry->action) == NULL)
            return GTY_INVALID_DATA;
        if ((entry->mods & GTY_MOD_PREFIX) != 0u) {
            /* These transitions are reserved by the prefix state machine. */
            if (entry->key == 27u || (entry->key >= 0x10u && entry->key <= 0x12u) ||
                (entry->key >= 0xa0u && entry->key <= 0xa5u) || entry->key == 0x5bu || entry->key == 0x5cu)
                return GTY_INVALID_DATA;
            ++secondary;
        }
        if (entry->action == GTY_ACTION_KEY_PREFIX) {
            if (entry->mods != GTY_MOD_CONTROL || entry->key < 'A' || entry->key > 'Z')
                return GTY_INVALID_DATA;
            ++prefixes;
        }
        if (entry->action == GTY_ACTION_SEND_PREFIX && (entry->mods & GTY_MOD_PREFIX) == 0u)
            return GTY_INVALID_DATA;
    }
    if (prefixes > 1u || (prefixes == 0u) != (secondary == 0u)) return GTY_INVALID_DATA;
    if (count != 0u) memcpy(table->entries, entries, count * sizeof(entries[0]));
    table->count = count;
    for (index = 1u; index < count; ++index) {
        const gty_keybind value = table->entries[index];
        size_t insert = index;
        while (insert != 0u &&
               gty_keybind_key(&table->entries[insert - 1u]) > gty_keybind_key(&value)) {
            table->entries[insert] = table->entries[insert - 1u];
            --insert;
        }
        table->entries[insert] = value;
    }
    for (index = 1u; index < count; ++index)
        if (gty_keybind_key(&table->entries[index - 1u]) ==
            gty_keybind_key(&table->entries[index])) {
            *table = (gty_keybind_table){0};
            return GTY_INVALID_DATA;
        }
    return GTY_OK;
}

bool gty_keybind_table_lookup(const gty_keybind_table *table, uint32_t key,
                              uint32_t mods, gty_action *out_action) {
    const gty_keybind wanted = {key, mods, GTY_ACTION_NONE};
    const uint64_t wanted_key = gty_keybind_key(&wanted);
    size_t left = 0u;
    size_t right;
    if (table == NULL || out_action == NULL || table->count > GTY_KEYBIND_MAX_ENTRIES)
        return false;
    right = table->count;
    while (left < right) {
        const size_t middle = left + (right - left) / 2u;
        const uint64_t candidate = gty_keybind_key(&table->entries[middle]);
        if (candidate < wanted_key) left = middle + 1u;
        else if (candidate > wanted_key) right = middle;
        else {
            *out_action = table->entries[middle].action;
            return true;
        }
    }
    return false;
}

uint64_t gty_action_mask(gty_action action) {
    const unsigned value = (unsigned)action;
    return value < 64u ? UINT64_C(1) << value : UINT64_C(0);
}

cmeta_status gty_action_modal_before(void *context,
                                     const gty_action_request *request,
                                     bool *proceed) {
    gty_action_modal_gate *gate = (gty_action_modal_gate *)context;
    if (gate == NULL || request == NULL || proceed == NULL) return CMETA_INVALID_ARGUMENT;
    if (!gate->active || (gate->allowed_actions & gty_action_mask(request->action)) != 0u) {
        *proceed = true;
        return CMETA_OK;
    }
    *proceed = false;
    ++gate->consumed_count;
    return CMETA_BUSY;
}
