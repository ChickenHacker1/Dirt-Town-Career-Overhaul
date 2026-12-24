// Included in player_offers.cpp. Save Manager owns native apply, both collectors
// and disk completion. All mission state belongs to one terrain checkpoint.

std::string encode_missions(const SaveOfferStrings& state) {
    std::string bytes;
    write_save_decisions([&](std::string_view row) {
        bytes.append(row.substr(decision_prefix.size()));
        bytes.push_back('\n');
    }, state.decisions, state.pacing_work, state.purchased_parcels, state.inspection_jobs,
       state.reputation_awards, state.reputation_losses, state.default_contracts);
    return bytes;
}

SaveOfferStrings decode_missions(const SMRecord& record, bool legacy) {
    if (record.scope != SM_CHECKPOINT || record.version != (legacy ? 1u : checkpoint_version) ||
        !record.module_id || std::strcmp(record.module_id, mod_id) || !record.key || std::strcmp(record.key, "state") ||
        !record.bytes || !record.length || record.length >= 131072)
        throw std::runtime_error("Invalid mission checkpoint");
    const std::string_view payload(static_cast<const char*>(record.bytes), record.length);
    auto data = payload;
    std::vector<std::string> rows;
    std::vector<std::string_view> original;
    while (!data.empty()) {
        const auto end = data.find('\n');
        if (!end || end == data.npos) throw std::runtime_error("Incomplete mission row");
        const auto line = data.substr(0, end);
        if (!legacy) rows.emplace_back(std::string(decision_prefix).append(line));
        else {
            if (starts_with(line, decision_prefix)) original.push_back(line.substr(decision_prefix.size()));
            else if (!starts_with(line, legacy_decision_prefix)) throw std::runtime_error("Unknown mission row");
            rows.emplace_back(line);
        }
        data.remove_prefix(end + 1);
    }
    std::vector<std::string_view> views(rows.begin(), rows.end());
    const auto site = legacy ? local_site_path(session.site, local_sites_root()).stem().u8string() : std::string{};
    auto state = read_save_decisions(views, site);
    // The historical parser tolerates stray rows in shared purchase data. Never
    // allow that tolerance to silently erase a malformed checkpoint on rewrite.
    const auto encoded = encode_missions(state);
    if (!legacy && encoded != payload) throw std::runtime_error("Invalid mission state");
    if (legacy && !original.empty()) {
        std::vector<std::string_view> expected;
        std::string_view text(encoded);
        while (!text.empty()) {
            const auto n = text.find('\n');
            expected.push_back(text.substr(0, n));
            text.remove_prefix(n + 1);
        }
        std::sort(expected.begin(), expected.end());
        std::sort(original.begin(), original.end());
        if (expected != original) throw std::runtime_error("Invalid legacy mission state");
    }
    return state;
}

int32_t emit_missions(const SaveOfferStrings& state, SMVisitor emit, void* sink) {
    const auto bytes = encode_missions(state);
    if (!emit || bytes.size() >= 131072) return SM_INVALID;
    const SMRecord record{mod_id, "state", SM_CHECKPOINT, checkpoint_version, 0,
                          bytes.data(), static_cast<uint32_t>(bytes.size())};
    return emit(&record, sink);
}

int32_t validate_missions(const SMRecord* record, void*) noexcept try {
    if (!record) return SM_INVALID;
    if (record->scope == SM_PLAYTHROUGH) {
        if (!record->key || !starts_with(record->key, "payment.") || !record->bytes ||
            record->version != checkpoint_version || record->length != sizeof(int64_t)) return SM_INVALID;
        int64_t cents;
        std::memcpy(&cents, record->bytes, sizeof cents);
        return cents >= 0 ? SM_OK : SM_INVALID;
    }
    decode_missions(*record, false);
    return SM_OK;
} catch (...) { return SM_INVALID; }

int32_t migrate_missions(const SMRecord* record, SMVisitor emit, void* sink, void*) noexcept try {
    if (!record || !session.site) return SM_INVALID;
    return emit_missions(decode_missions(*record, true), emit, sink);
} catch (...) { return SM_INVALID; }

int32_t restore_missions(const SMRecord* record, void*) noexcept try {
    const std::lock_guard lock(session_mutex);
    if (!record || launch.id.empty() || launch.opened || launch.role == SM_GUEST) return SM_UNAVAILABLE;
    launch.restored = decode_missions(*record, false);
    return SM_OK;
} catch (...) { return SM_INVALID; }

bool matches_role(unsigned role, Role current) {
    return (role == SM_SOLO && current == Role::solo) || (role == SM_HOST && current == Role::host) ||
           (role == SM_GUEST && current == Role::guest);
}

int32_t collect_missions(const SMContext* ctx, SMVisitor emit, void* sink, void*) noexcept try {
    SaveOfferStrings state;
    {
        const std::lock_guard lock(session_mutex);
        const auto site = session.site;
        if (!ctx || ctx->size < sizeof(SMContext) || !ctx->ready || !launch.opened || !launch.ready ||
            launch.id != ctx->session || ctx->role != launch.role || ctx->role == SM_GUEST ||
            !matches_role(ctx->role, session_role(site)) || session.rules_failed) return SM_UNAVAILABLE;
        // Host carries the solo snapshot without advancing it. Save Manager
        // collects synchronously on the gameplay thread after native collection.
        if (ctx->role == SM_SOLO) {
            if (!session.job_land && !session.inspection_jobs.empty() && land_job_api()) sync_mission_land(site);
            grant_completion_unlocks(site);
        }
        state = {session.saved_decisions, session.remaining_pacing_work, session.purchased_parcels,
                 session.inspection_jobs, session.reputation_awards, session.reputation_losses, session.default_contracts};
    }
    return emit_missions(state, emit, sink);
} catch (...) { return SM_IO_ERROR; }

void mission_event(uint32_t event, const SMContext* ctx, const char*, void*) noexcept try {
    if (!ctx || ctx->size < sizeof(SMContext)) return;
    if (event != SM_LAUNCH_REQUESTED && event != SM_SESSION_CLOSED && event != SM_LAUNCH_CANCELED &&
        event != SM_IDENTITY_RESOLVED && event != SM_SESSION_READY && event != SM_RECOVERY_REQUIRED) return;
    const std::lock_guard lock(session_mutex);
    if (event == SM_LAUNCH_REQUESTED || event == SM_SESSION_CLOSED || event == SM_LAUNCH_CANCELED) {
        enabled = false;
        reset_session();
        launch = {};
        if (event == SM_LAUNCH_REQUESTED && ctx->session[0]) {
            launch.id = ctx->session;
            enabled = true;
        }
        return;
    }
    if (launch.id.empty() || launch.id != ctx->session) return;
    if (event == SM_IDENTITY_RESOLVED) launch.role = ctx->role;
    if (event == SM_RECOVERY_REQUIRED) launch.ready = false;
    if (event != SM_SESSION_READY || !ctx->ready || ctx->role != launch.role) return;
    const auto site = session.site;
    if (!matches_role(ctx->role, current_role(site))) throw std::runtime_error("Mission site or role unavailable");
    launch.ready = true;
    if (launch.opened) return; // Transaction recovery must not rewind live decisions.
    SaveOfferStrings state;
    state.default_contracts = launch.defaults;
    if (launch.restored) {
        state = std::move(*launch.restored);
        launch.restored.reset();
        if (ctx->role == SM_SOLO) upgrade_saved_submissions(site, state.decisions, state.inspection_jobs);
    }
    begin_session(site, std::move(state.decisions), state.pacing_work, paid_vehicles_module() != nullptr,
                  std::move(state.purchased_parcels), land_ownership_api(), std::move(state.inspection_jobs),
                  std::move(state.reputation_awards), std::move(state.reputation_losses), state.default_contracts);
    launch.opened = true;
} catch (...) {
    launch.ready = false;
    if (api && api->Log) api->Log(mod_id, "Mission checkpoint unavailable. Reopen the site before saving.");
}

const SMProvider checkpoint_provider{
    sizeof(SMProvider), SM_API_VERSION, mod_id, "0.1.77", checkpoint_version, (1u << SM_CHECKPOINT) | (1u << SM_PLAYTHROUGH),
    nullptr, validate_missions, restore_missions, collect_missions, migrate_missions, mission_event, payment_effect
};
