#include <cleartty/actions.h>

#include <string.h>

static uint64_t keybind_key(const cleartty_keybind *entry) {
    return ((uint64_t)entry->key << 32u) | entry->mods;
}

static cleartty_status action_status(cmeta_status status) {
    if (status == CMETA_OK) return CLEARTTY_OK;
    if (status == CMETA_INVALID_ARGUMENT) return CLEARTTY_INVALID_ARGUMENT;
    if (status == CMETA_CAPACITY_EXCEEDED) return CLEARTTY_CAPACITY_EXCEEDED;
    if (status == CMETA_CALLBACK_ERROR) return CLEARTTY_CALLBACK_ERROR;
    return CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_action_chain_init(cleartty_action_chain *chain, void *target_context,
                                 cleartty_action_interceptor_target_fn target) {
    if (chain == NULL || target == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *chain = (cleartty_action_chain){0};
    chain->interceptor.target_context = target_context;
    chain->interceptor.target = target;
    chain->interceptor.hooks = chain->hooks;
    return CLEARTTY_OK;
}

cleartty_status cleartty_action_chain_add(cleartty_action_chain *chain,
                                cleartty_action_interceptor_hook hook) {
    if (chain == NULL || chain->interceptor.target == NULL || chain->invoking ||
        (hook.before == NULL && hook.after == NULL && hook.on_error == NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    if (chain->hook_count == CLEARTTY_ACTION_MAX_HOOKS) return CLEARTTY_CAPACITY_EXCEEDED;
    chain->hooks[chain->hook_count++] = hook;
    chain->interceptor.hook_count = chain->hook_count;
    return CLEARTTY_OK;
}

void cleartty_action_chain_reset(cleartty_action_chain *chain) {
    if (chain == NULL || chain->invoking) return;
    *chain = (cleartty_action_chain){0};
}

cleartty_status cleartty_action_chain_dispatch(cleartty_action_chain *chain,
                                     const cleartty_action_request *request,
                                     cleartty_action_response *response) {
    cleartty_action_response candidate = {false};
    cmeta_status status;
    if (chain == NULL || request == NULL || response == NULL ||
        chain->interceptor.target == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (chain->invoking) return CLEARTTY_INVALID_STATE;
    if (!vstr_is_valid(request->text)) return CLEARTTY_INVALID_ARGUMENT;
    chain->invoking = true;
    status = cleartty_action_interceptor_invoke(&chain->interceptor, request, &candidate);
    chain->invoking = false;
    if (status == CMETA_BUSY) {
        candidate.handled = true;
        *response = candidate;
        return CLEARTTY_OK;
    }
    if (status != CMETA_OK) return action_status(status);
    *response = candidate;
    return CLEARTTY_OK;
}

cleartty_status cleartty_keybind_table_init(cleartty_keybind_table *table,
                                  const cleartty_keybind *entries, size_t count) {
    size_t index, prefixes = 0u, secondary = 0u;
    if (table == NULL || (count != 0u && entries == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (count > CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_CAPACITY_EXCEEDED;
    *table = (cleartty_keybind_table){0};
    for (index = 0u; index < count; ++index) {
        const cleartty_keybind *entry = &entries[index];
        if (entry->key == 0u || entry->key > 0xfeu ||
            (entry->mods & ~UINT32_C(31)) != 0u ||
            entry->action == CLEARTTY_ACTION_TEXT || cleartty_action_to_string(entry->action) == NULL)
            return CLEARTTY_INVALID_DATA;
        if ((entry->mods & CLEARTTY_MOD_PREFIX) != 0u) {
            /* These transitions are reserved by the prefix state machine. */
            if (entry->key == 27u || (entry->key >= 0x10u && entry->key <= 0x12u) ||
                (entry->key >= 0xa0u && entry->key <= 0xa5u) || entry->key == 0x5bu || entry->key == 0x5cu)
                return CLEARTTY_INVALID_DATA;
            ++secondary;
        }
        if (entry->action == CLEARTTY_ACTION_KEY_PREFIX) {
            if (entry->mods != CLEARTTY_MOD_CONTROL || entry->key < 'A' || entry->key > 'Z')
                return CLEARTTY_INVALID_DATA;
            ++prefixes;
        }
        if (entry->action == CLEARTTY_ACTION_SEND_PREFIX && (entry->mods & CLEARTTY_MOD_PREFIX) == 0u)
            return CLEARTTY_INVALID_DATA;
    }
    if (prefixes > 1u || (prefixes == 0u) != (secondary == 0u)) return CLEARTTY_INVALID_DATA;
    if (count != 0u) memcpy(table->entries, entries, count * sizeof(entries[0]));
    table->count = count;
    for (index = 1u; index < count; ++index) {
        const cleartty_keybind value = table->entries[index];
        size_t insert = index;
        while (insert != 0u &&
               keybind_key(&table->entries[insert - 1u]) > keybind_key(&value)) {
            table->entries[insert] = table->entries[insert - 1u];
            --insert;
        }
        table->entries[insert] = value;
    }
    for (index = 1u; index < count; ++index)
        if (keybind_key(&table->entries[index - 1u]) ==
            keybind_key(&table->entries[index])) {
            *table = (cleartty_keybind_table){0};
            return CLEARTTY_INVALID_DATA;
        }
    return CLEARTTY_OK;
}

bool cleartty_keybind_table_lookup(const cleartty_keybind_table *table, uint32_t key,
                              uint32_t mods, cleartty_action *out_action) {
    const cleartty_keybind wanted = {key, mods, CLEARTTY_ACTION_NONE};
    const uint64_t wanted_key = keybind_key(&wanted);
    size_t left = 0u;
    size_t right;
    if (table == NULL || out_action == NULL || table->count > CLEARTTY_KEYBIND_MAX_ENTRIES)
        return false;
    right = table->count;
    while (left < right) {
        const size_t middle = left + (right - left) / 2u;
        const uint64_t candidate = keybind_key(&table->entries[middle]);
        if (candidate < wanted_key) left = middle + 1u;
        else if (candidate > wanted_key) right = middle;
        else {
            *out_action = table->entries[middle].action;
            return true;
        }
    }
    return false;
}

uint64_t cleartty_action_mask(cleartty_action action) {
    const unsigned value = (unsigned)action;
    return value < 64u ? UINT64_C(1) << value : UINT64_C(0);
}

cmeta_status cleartty_action_modal_before(void *context,
                                     const cleartty_action_request *request,
                                     bool *proceed) {
    cleartty_action_modal_gate *gate = (cleartty_action_modal_gate *)context;
    if (gate == NULL || request == NULL || proceed == NULL) return CMETA_INVALID_ARGUMENT;
    if (!gate->active || (gate->allowed_actions & cleartty_action_mask(request->action)) != 0u) {
        *proceed = true;
        return CMETA_OK;
    }
    *proceed = false;
    ++gate->consumed_count;
    return CMETA_BUSY;
}
