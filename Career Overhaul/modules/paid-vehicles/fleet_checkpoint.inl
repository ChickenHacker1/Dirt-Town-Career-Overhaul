// Included inside ownership.cpp. Only Save Manager owns the terrain hooks.
// Network station requests can arrive off the local gameplay thread.
std::atomic<bool> managed_launch{false};
thread_local std::unique_ptr<Session> managed_fleet;

void block_fleet(const char* detail) noexcept {
    if (!session || session->restore_failed) return;
    session->restore_failed = true;
    session->sale.reset();
    framework::log(LogLevel::error,"fleet","%s",detail);
    if (!report_fleet_failure || session->manager_id.empty()) return;
    const bool live = session->opened && !session->suspended;
    if (report_fleet_failure(session->manager_id.c_str(),mod_id,detail)==SM_OK && live && fleet_toast)
        fleet_toast("Paid Vehicles paused saving and payments. Check Save Manager and reopen the site.");
}

bool fleet_session_active(uintptr_t site) {
    if (!session || !site || session->restore_failed || session->suspended) return false;
    if (session->role == SM_UNKNOWN) return session->manager_id.empty();
    const auto role = native_build::guest(site) ? SM_GUEST : native_build::online(site) ? SM_HOST : SM_SOLO;
    return session->opened && session->site == site && session->role == role;
}

bool decode_fleet_row(Session& target, std::string_view row) {
    const auto starts = [&](std::string_view tag) { return row.substr(0, tag.size()) == tag; };
    if (row == "paid_vehicles:ledger") return !std::exchange(target.isolated_ledger,true);
    if (starts(vehicle_settings_prefix)) {
        if (target.save_settings) return false;
        target.save_settings = decode_vehicle_settings(row);
        return target.save_settings.has_value();
    }
    if (starts(placement_prefix)) {
        const auto field = row.substr(placement_prefix.size());
        if (target.placements_known && (field == "-" || target.placements.empty())) return false;
        return restore_placement(target, field);
    }
    if (starts(snapshot_prefix) || starts(linked_runs::record_prefix)) {
        target.deferred_linked_records.emplace_back(row);
        return true;
    }
    return (starts(prefix) || starts(map_prefix)) && restore_entitlement(target, row);
}

template<class Push>
void write_fleet_rows(const Session& source, bool check_placements, Push push) {
    if (source.isolated_ledger) push(std::string("paid_vehicles:ledger"));
    if (source.save_settings) push(encode_vehicle_settings(*source.save_settings));
    if (source.placements_known) {
        bool empty = true;
        for (const auto& [slot,id] : source.placements) {
            if (check_placements && !claimed_placement(source.site, slot, id)) continue;
            push(std::string(placement_prefix) + std::to_string(slot) + ':' + id);
            empty = false;
        }
        if (empty) push(std::string(placement_prefix) + '-');
    }
    for (const auto& [scope, equipment] : source.owned) {
        const auto tag = scope.empty() ? std::string(prefix) : std::string(map_prefix) + scope + ':';
        for (const auto& [id, units] : equipment) {
            auto key = tag + id;
            if (units != 1) key += ':' + std::to_string(units);
            push(key);
        }
    }
    for (const auto& row : source.deferred_linked_records) push(row);
}

constexpr unsigned fleet_version = 2;
constexpr std::string_view namespace_prefix = "paid_vehicles:";
constexpr std::string_view fleet_header = "fleet\n";

std::string fleet_payload(const Session& source, bool check = false) {
    std::string bytes(fleet_header);
    write_fleet_rows(source, check, [&](const std::string& row) {
        bytes.append(row, namespace_prefix.size());
        bytes += '\n';
    });
    return bytes;
}

std::string_view fleet_data(const SMRecord& r, uint32_t scope, const char* key, unsigned version) {
    if (!r.module_id || strcmp(r.module_id, mod_id) || r.scope != scope || !r.key || strcmp(r.key,key) ||
        !r.bytes || !r.length || r.length >= 131072 || r.version != version)
        throw std::runtime_error("Invalid fleet record");
    const std::string_view data(static_cast<const char*>(r.bytes),r.length);
    if (data.find_first_of("\r\0", 0, 2) != data.npos) throw std::runtime_error("Invalid fleet data");
    return data;
}

std::string_view next_fleet_line(std::string_view& data) {
    const auto pos = data.find('\n');
    if (!pos || pos == data.npos) throw std::runtime_error("Incomplete fleet data");
    const auto line = data.substr(0,pos);
    data.remove_prefix(pos + 1);
    return line;
}

void decode_fleet(const SMRecord& r, Session& target, bool legacy = false) {
    const auto bytes = fleet_data(r, SM_CHECKPOINT, "fleet", legacy ? 1 : fleet_version);
    auto data = bytes;
    if (!legacy && next_fleet_line(data) != "fleet") throw std::runtime_error("Invalid fleet header");
    while (!data.empty()) {
        const auto line = next_fleet_line(data);
        if (!(legacy ? decode_fleet_row(target,line) :
                       decode_fleet_row(target,std::string(namespace_prefix).append(line))))
            throw std::runtime_error("Invalid fleet item");
    }
    if (!legacy && fleet_payload(target) != bytes) throw std::runtime_error("Conflicting fleet rows");
}

int32_t validate_profile(const SMRecord&, ProfileFleet*);
int32_t validate_fleet(const SMRecord* record, void*) noexcept try {
    if (!record) return SM_INVALID;
    if (record->scope == SM_PROFILE || record->scope == SM_PLAYTHROUGH) return validate_profile(*record, nullptr);
    Session decoded;
    decode_fleet(*record, decoded);
    return SM_OK;
} catch (...) { return SM_INVALID; }

int32_t emit_fleet(const Session& state, bool check, SMVisitor emit, void* sink) {
    const auto bytes = fleet_payload(state, check);
    if (!emit || bytes.size() >= 131072) return SM_INVALID;
    const SMRecord record{mod_id,"fleet",SM_CHECKPOINT,fleet_version,0,bytes.data(),static_cast<uint32_t>(bytes.size())};
    return emit(&record,sink);
}

int32_t migrate_fleet(const SMRecord* r, SMVisitor emit, void* sink, void*) noexcept try {
    if (!r) return SM_INVALID;
    Session legacy;
    decode_fleet(*r,legacy,true);
    return emit_fleet(legacy,false,emit,sink);
} catch (...) { return SM_INVALID; }

int32_t restore_fleet(const SMRecord* r, void*) noexcept try {
    if (!r || !session || session->opened || session->role == SM_GUEST) return SM_UNAVAILABLE;
    Session decoded;
    decode_fleet(*r,decoded);
    // Restore may be retried before another provider finishes recovery.
    session->isolated_ledger = decoded.isolated_ledger;
    session->owned = std::move(decoded.owned);
    session->placements = std::move(decoded.placements);
    session->placements_known = decoded.placements_known;
    session->save_settings = std::move(decoded.save_settings);
    session->deferred_linked_records = std::move(decoded.deferred_linked_records);
    session->resumed = true;
    return SM_OK;
} catch (...) { return SM_INVALID; }

int32_t collect_fleet(const SMContext* ctx, SMVisitor emit, void* sink, void*) noexcept try {
    if (!session || !ctx || !ctx->ready || session->manager_id != ctx->session ||
        ctx->role == SM_GUEST || ctx->role != session->role || !fleet_session_active(session->site))
        return SM_UNAVAILABLE;
    // Collection runs under the manager guard. Never issue starters or trade here.
    if (ready && !session->starting_fleet_initialized) return SM_UNAVAILABLE;
    // Scope is known before the first world tick. Don't initialize inventory
    // by checking placements while Save Manager is collecting a checkpoint.
    const auto result = emit_fleet(*session,ready && session->inventory.has_value(),emit,sink);
    if (result == SM_INVALID) block_fleet("Paid Vehicles could not encode the fleet checkpoint.");
    return result;
} catch (...) {
    block_fleet("Paid Vehicles could not serialize the fleet checkpoint.");
    return SM_IO_ERROR;
}

void fleet_event(uint32_t event, const SMContext* ctx, const char*, void*) noexcept try {
    if (event == SM_SESSION_CLOSED || event == SM_LAUNCH_CANCELED || event == SM_LAUNCH_REQUESTED) {
        session = nullptr;
        managed_launch = false;
        managed_fleet.reset();
        if (event == SM_LAUNCH_REQUESTED && ctx && ctx->session[0]) {
            managed_fleet = std::make_unique<Session>();
            session = managed_fleet.get();
            session->native_launch = true;
            session->manager_id = ctx->session;
            managed_launch = true;
        }
        return;
    }
    if (!ctx || !session || session->manager_id != ctx->session) return;
    if (event == SM_IDENTITY_RESOLVED) session->role = ctx->role;
    if (event == SM_RECOVERY_REQUIRED) {
        session->suspended = true;
        session->sale.reset();
    }
    if (event != SM_SESSION_READY || !ctx->ready || session->role != ctx->role) return;
    session->suspended = false;
    session->opened = true;
    session->profile_loaded = true;
} catch (...) {
    block_fleet("Paid Vehicles could not start the fleet session.");
}

uint32_t account_scope();
const char* account_key();

// Save Manager calls this after restoring provider rows, before opening the
// wallet. Leave native imports, dispatch classes and starter grants to gameplay.
int32_t prepare_fleet(const SMContext* ctx, void*) noexcept try {
    if (!ctx || !session || session->manager_id != ctx->session || session->role != ctx->role ||
        session->restore_failed || session->opened) return SM_UNAVAILABLE;
    uint32_t resumed{};
    if (launch_api->launch_info(&session->site,&resumed) != SM_OK || !session->site)
        throw std::runtime_error("No managed vehicle site");
    session->guest_profile = ctx->role == SM_GUEST;
    session->resumed |= resumed != 0;
    if (session->guest_profile) {
        session->scope = "";
        session->profile_fleet_initialized = session->starting_fleet_initialized = true;
    } else if (auto selection = take_new_save_vehicle_settings()) {
        session->save_settings = std::move(selection->settings);
        session->starting_equipment = std::move(selection->starting_equipment);
        session->resumed = false;
    } else session->starting_fleet_initialized = session->resumed;
    if (!prepare_ownership_scope(session->site)) {
        block_fleet("Paid Vehicles could not determine which inventory this site uses.");
        return SM_INVALID;
    }
    // read validates the record with validate_fleet. An empty account is
    // normal on first use, unless the checkpoint requires an existing ledger.
    const auto result = save_api->read(mod_id,account_scope(),account_key(),
        [](const SMRecord* row,void*) -> int32_t { return row && row->revision ? SM_OK : SM_INVALID; },nullptr);
    if (result == SM_OK || (result == SM_MISSING && !session->isolated_ledger)) return SM_OK;
    block_fleet("Paid Vehicles could not verify the saved inventory. Check the matching profile backup.");
    return SM_CONFLICT;
} catch (...) {
    block_fleet("Paid Vehicles could not prepare the fleet for this site.");
    return SM_IO_ERROR;
}

int32_t fleet_effect(const char*,int32_t,void*) noexcept;
const SMProviderWithSite fleet_provider{{
    sizeof(SMProviderWithSite), SM_API_VERSION, mod_id, "0.4.18", fleet_version, (1u << SM_CHECKPOINT) | (1u << SM_PROFILE) | (1u << SM_PLAYTHROUGH),
    nullptr, validate_fleet, restore_fleet, collect_fleet, migrate_fleet, fleet_event, fleet_effect
}, prepare_fleet};
