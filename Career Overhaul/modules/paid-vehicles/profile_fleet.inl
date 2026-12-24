// Local profiles and isolated playthroughs. A zero is a sale receipt, distinct from an absent starter.
std::string profile_bytes(const ProfileFleet& items) {
    std::string bytes;
    for (const auto& [id, count] : items) {
        bytes += id;
        bytes += ':';
        bytes += quantity_digits.at(count);
        bytes += '\n';
    }
    return bytes;
}

bool add_profile_item(ProfileFleet& items, std::string_view row) {
    const auto id = take_field(row);
    if (!valid_id(id) || row.size() != 1) return false;
    const auto count = quantity_digits.find(row.front());
    return count != quantity_digits.npos && items.emplace(id,static_cast<unsigned>(count)).second;
}

int32_t validate_profile(const SMRecord& record, ProfileFleet* output) {
    if (!record.key) return SM_INVALID;
    const std::string_view key(record.key);
    if (key.size()==38 && key.substr(0,6)=="trade.") {
        auto trade = fleet_data(record,record.scope,record.key,fleet_version);
        if (!valid_id(take_field(trade))) return SM_INVALID;
        int64_t amount{};
        const auto end = trade.data()+trade.size();
        const auto parsed = std::from_chars(trade.data(),end,amount);
        return parsed.ec==std::errc{} && parsed.ptr==end ? SM_OK : SM_INVALID;
    }
    auto data = fleet_data(record,record.scope,record.scope==SM_PROFILE ? "personal" : "isolated",fleet_version);
    ProfileFleet items;
    while (!data.empty()) if (!add_profile_item(items,next_fleet_line(data))) return SM_INVALID;
    if (output) *output = std::move(items);
    return SM_OK;
}

struct FleetPayment {
    const char* id;
    double* slot;
    double before, after;
    bool applied = false;
};
thread_local FleetPayment* pending_payment;

int32_t fleet_effect(const char* operation, int32_t check_only, void*) noexcept {
    // Native credits have no operation ID on disk. Never repeat an ambiguous
    // debit or credit after process loss.
    auto* payment = pending_payment;
    if (!payment || !operation || strcmp(operation,payment->id)) return SM_RECOVERY;
    if (payment->applied) return SM_OK;
    if (check_only) return SM_RECOVERY;
    if (!session || !fleet_session_active(session->site) || *payment->slot!=payment->before ||
        !std::isfinite(payment->after)) return SM_MISSING;
    *payment->slot = payment->after;
    payment->applied = *payment->slot == payment->after;
    return payment->applied ? SM_OK : SM_RECOVERY;
}

uint32_t account_scope() { return session->scope->empty() ? SM_PROFILE : SM_PLAYTHROUGH; }
const char* account_key() { return session->scope->empty() ? "personal" : "isolated"; }

bool store_inventory(ProfileFleet items, double* balance=nullptr, int64_t cents=0, std::string_view id={}) try {
    if (!save_api || !session || !session->inventory || !fleet_session_active(session->site) || pending_payment)
        return false;
    if (cents && fleet_needs_checkpoint(session->site)) return false;
    const auto bytes = profile_bytes(items);
    char operation[SM_ID_CAPACITY]{};
    if (bytes.empty() || bytes.size() >= 131072 || save_api->generate_id(operation) != SM_OK) return false;
    const auto scope = account_scope();
    SMRecord rows[2]{{mod_id,account_key(),scope,fleet_version,session->revision,
                       bytes.data(),static_cast<uint32_t>(bytes.size())}};
    SMTransaction tx{sizeof(SMTransaction),session->manager_id.c_str(),operation,nullptr,rows,1};
    std::string receipt, key;
    FleetPayment payment{};
    // Free equipment has no wallet effect and needs no cash reservation.
    if (balance && cents) {
        receipt = std::string(id)+":"+std::to_string(cents);
        key = std::string("trade.")+operation;
        rows[1] = {mod_id,key.c_str(),scope,fleet_version,0,receipt.data(),static_cast<uint32_t>(receipt.size())};
        tx.count = 2;
        tx.effect_provider = mod_id;
        payment = {operation,balance,*balance,*balance+cents/100.0};
        pending_payment = &payment;
    }
    struct Clear { ~Clear(){pending_payment=nullptr;} } clear;
    const auto result = save_api->commit(&tx);
    if (result != SM_OK || (tx.effect_provider && !payment.applied)) {
        if (result == SM_CONFLICT)
            block_fleet("Paid Vehicles detected a conflicting fleet or wallet revision.");
        else if (result == SM_RECOVERY || payment.applied || result == SM_OK)
            block_fleet("Paid Vehicles could not verify the inventory payment.");
        framework::log(LogLevel::error,"fleet","Inventory revision could not be committed (%d)",result);
        return false;
    }
    ++session->revision;
    if (scope==SM_PLAYTHROUGH) session->isolated_ledger=true;
    session->inventory->swap(items);
    return true;
} catch (...) { return false; }

bool load_inventory(uintptr_t site) try {
    if (session->inventory) return true;
    if (!save_api || !fleet_session_active(site)) return false;
    ProfileFleet items;
    const auto result = save_api->read(mod_id, account_scope(), account_key(), [](const SMRecord* r,void* out) -> int32_t {
        if (!r || validate_profile(*r,static_cast<ProfileFleet*>(out)) != SM_OK) return SM_INVALID;
        session->revision = r->revision;
        return SM_OK;
    }, &items);
    if (result == SM_MISSING && account_scope()==SM_PROFILE) {
        // One-way import of this player's pre-port keys. Do not replace an
        // existing manager revision with anything from owned.toml or terrain.
        const auto set = site + native_owned_offset;
        const auto first = *reinterpret_cast<const uintptr_t*>(set + tree_first_offset);
        const auto last = *reinterpret_cast<const uintptr_t*>(set + tree_last_offset);
        size_t visited = 0;
        for (auto node = first; node && node != set + tree_header_offset; node = next_node(node)) {
            if (++visited > 65536) throw std::runtime_error("Invalid vehicle profile tree");
            const auto& value = *reinterpret_cast<const NativeString*>(node + node_string_offset);
            const std::string_view row(value.data,value.size);
            if (row.substr(0,profile_prefix.size()) == profile_prefix &&
                !add_profile_item(items,row.substr(profile_prefix.size())))
                throw std::runtime_error("Invalid profile equipment");
            if (node == last) break;
        }
    } else if (result != SM_OK && (result != SM_MISSING || session->isolated_ledger))
        throw std::runtime_error("Fleet account unavailable");

    const auto legacy = session->owned.find(*session->scope);
    bool import = result==SM_MISSING && !items.empty();
    if (legacy != session->owned.end() && (account_scope()==SM_PROFILE || result==SM_MISSING)) {
        for (const auto& [id,units] : legacy->second) {
            if (!items.try_emplace(id,units).second) continue;
            import = true;
            if (units && !ensure_class(site+native_owned_offset,id))
                throw std::runtime_error("Native dispatch class unavailable");
        }
    }
    session->inventory.emplace();
    if (import) {
        if (!store_inventory(std::move(items))) throw std::runtime_error("Fleet import failed");
    } else *session->inventory = std::move(items);
    if (account_scope()==SM_PLAYTHROUGH && result==SM_OK) session->isolated_ledger=true;
    if (legacy!=session->owned.end()) session->owned.erase(legacy);
    return true;
} catch (...) {
    block_fleet("Paid Vehicles could not restore the inventory. Check the profile and reopen.");
    return false;
}

ProfileOwnership profile_ownership(uintptr_t site, std::string_view id) {
    if (!load_inventory(site)) return ProfileOwnership::invalid;
    const auto entry = session->inventory->find(id);
    if (entry == session->inventory->end()) return ProfileOwnership::missing;
    return entry->second ? ProfileOwnership::owned : ProfileOwnership::unowned;
}

bool update_inventory(uintptr_t site, std::string_view id, unsigned units, double* balance=nullptr, int64_t cents=0) try {
    if (!load_inventory(site)) return false;
    auto items = *session->inventory;
    const std::string key(id);
    if (items.count(key) && items.at(key) == units) return true;
    items[key] = units;
    // The plain equipment class is used by native dispatch, never as proof of ownership.
    const auto set = site + native_owned_offset;
    const bool adding = units && !class_node(set,key.data(),key.size());
    if (adding && !ensure_class(set,key)) return false;
    if (store_inventory(std::move(items),balance,cents,id)) return true;
    if (adding) remove_class(set,class_node(set,key.data(),key.size()));
    return false;
} catch (...) { return false; }
