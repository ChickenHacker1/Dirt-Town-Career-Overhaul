// Save Manager owns the site, role and checkpoint. Only the native credits
// return value is changed here. The game installs it after open returns.
const SMApiWithLaunch* manager;
constexpr uint32_t data_version = 2;
struct Account {
    bool started = false, opened = false;
    uintptr_t site = 0;
    uint32_t role = SM_UNKNOWN, scope = SM_CHECKPOINT;
    fs::path profile_file;
    std::string session, choice, key = "balance", operation;
    uint64_t revision = 0;
    double global = 0, persisted = 0, staged = 0;
};
thread_local Account account;

bool available() {
    SMContext ctx{};
    ctx.size = sizeof ctx;
    if (!installed || !account.opened || !manager || manager->base.context(&ctx) != SM_OK ||
        !ctx.ready || account.session != ctx.session || account.role != ctx.role) return false;
    const auto site = account.site;
    if (ctx.role == SM_GUEST) return native_build::guest(site);
    return manageable_site(site) && native_build::online(site) == (ctx.role == SM_HOST);
}

bool legacy_key(std::string_view key) {
    return key.size() == 64 && key.find_first_not_of("0123456789abcdef") == key.npos;
}

// Pre-port local/Workshop names can exceed the record key limit. Preserve
// sharing between older saves with the very same profile wallet identity.
std::string import_key(const std::string& name) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0))
        throw std::runtime_error("Cannot identify a legacy account");
    unsigned char digest[32]{};
    const auto result = BCryptHash(algorithm, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(name.data())), static_cast<ULONG>(name.size()),
        digest, sizeof digest);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (result) throw std::runtime_error("Cannot identify a legacy account");
    constexpr char hex[] = "0123456789abcdef";
    std::string key;
    for (auto c : digest) { key += hex[c >> 4]; key += hex[c & 15]; }
    return key;
}

std::string_view payload(const SMRecord& row) {
    return {static_cast<const char*>(row.bytes), row.length};
}

int32_t validate_wallet(const SMRecord* row, void*) try {
    if (!row || row->version != data_version || !row->key || !row->bytes || !row->length) return SM_INVALID;
    const std::string_view key(row->key);
    if (row->scope == SM_CHECKPOINT) {
        if (key != "account") return SM_INVALID;
        auto value = payload(*row);
        if (value == "global" ||
            (value.substr(0,5) == "play/" && cash_control::valid_wallet_id(value.substr(5))) ||
            (framework::release_features::linked_maps && value.substr(0,4) == "run/" && cash_control::valid_wallet_id(value.substr(4))) ||
            (value.substr(0,7) == "import/" && legacy_key(value.substr(7)))) return SM_OK;
        if (value.substr(0,7) != "legacy:") return SM_INVALID;
        const auto old = cash_control::decode_save_cash(value.substr(7));
        if (old.linked && !framework::release_features::linked_maps) return SM_INVALID;
        return SM_OK;
    }
    if (!framework::release_features::linked_maps && row->scope == SM_RUN) return SM_INVALID;
    if (row->scope == SM_PROFILE) {
        if (!legacy_key(key) || account.role == SM_GUEST) return SM_INVALID;
    } else if ((row->scope != SM_PLAYTHROUGH && row->scope != SM_RUN) || key != "balance") return SM_INVALID;
    if (row->length != sizeof(double)) return SM_INVALID;
    double amount;
    std::memcpy(&amount, row->bytes, sizeof amount);
    return std::isfinite(amount) ? SM_OK : SM_INVALID;
} catch (...) { return SM_INVALID; }

int32_t migrate_wallet(const SMRecord* row, SMVisitor emit, void* sink, void*) try {
    if (!row || row->version != 1 || row->scope != SM_CHECKPOINT || !row->key ||
        strcmp(row->key,"account") || !row->bytes || row->length > 256) return SM_INVALID;
    std::string imported = "legacy:" + std::string(payload(*row));
    SMRecord choice{mod_id,"account",SM_CHECKPOINT,data_version,0,imported.data(),static_cast<uint32_t>(imported.size())};
    return validate_wallet(&choice,nullptr) == SM_OK ? emit(&choice,sink) : SM_INVALID;
} catch (...) { return SM_INVALID; }

int32_t restore_wallet(const SMRecord* row, void*) try {
    if (validate_wallet(row,nullptr) != SM_OK || row->scope != SM_CHECKPOINT) return SM_INVALID;
    account.choice = payload(*row);
    return SM_OK;
} catch (...) { return SM_IO_ERROR; }

int32_t collect_wallet(const SMContext*, SMVisitor emit, void* sink, void*) {
    if (!available() || account.role == SM_GUEST) return SM_UNAVAILABLE;
    const SMRecord row{mod_id,"account",SM_CHECKPOINT,data_version,0,account.choice.data(),
                       static_cast<uint32_t>(account.choice.size())};
    return emit(&row,sink);
}

void observe_wallet(uint32_t event, const SMContext* ctx, const char* id, void*) {
    if (event == SM_LAUNCH_REQUESTED || event == SM_SESSION_CLOSED || event == SM_LAUNCH_CANCELED) {
        account = {};
        account.started = event == SM_LAUNCH_REQUESTED;
    } else if (event == SM_IDENTITY_RESOLVED) {
        account.role = ctx->role;
    } else if (id && !account.operation.empty() && account.operation == id) {
        if (event == SM_TRANSACTION_COMMITTED) {
            account.persisted = account.staged;
            ++account.revision;
        }
        if (event == SM_TRANSACTION_COMMITTED || event == SM_TRANSACTION_FAILED) account.operation.clear();
    }
}

SMRecord stage_balance(const char* id, double value) {
    account.operation = id;
    account.staged = value;
    return {mod_id,account.key.c_str(),account.scope,data_version,account.revision,&account.staged,sizeof(double)};
}

int32_t snapshot_balance(const char* id, SMRecord* row) try {
    if (!available() || !row || !id) return SM_UNAVAILABLE;
    if (account.scope == SM_CHECKPOINT) return SM_MISSING;
    const double value = *reinterpret_cast<double*>(account.site + money_offset);
    if (!std::isfinite(value)) return SM_INVALID;
    *row = stage_balance(id,value);
    return SM_OK;
} catch (...) { return SM_IO_ERROR; }

int32_t persist(double amount) {
    char id[SM_ID_CAPACITY]{};
    if (!std::isfinite(amount) || manager->base.generate_id(id) != SM_OK) return SM_INVALID;
    const auto row = stage_balance(id,amount);
    const SMTransaction tx{sizeof(SMTransaction),account.session.c_str(),id,nullptr,&row,1};
    return manager->base.commit(&tx);
}

int32_t flush_balance() try {
    if (!available()) return SM_UNAVAILABLE;
    if (account.scope == SM_CHECKPOINT) return SM_OK;
    const double value = *reinterpret_cast<double*>(account.site + money_offset);
    return value == account.persisted ? SM_OK : persist(value);
} catch (...) { return SM_IO_ERROR; }

int32_t open_wallet(const SMContext* ctx, const wchar_t* root, double* credits) try {
    uint32_t resumed = 0;
    if (!manager || !account.started || account.opened || !ctx || !ctx->ready || !root ||
        !credits || !std::isfinite(*credits) || manager->launch_info(&account.site,&resumed) != SM_OK ||
        !account.site || ctx->role != account.role) return SM_INVALID;
    if (!framework::release_features::linked_maps && ctx->run[0]) return SM_CONFLICT;
    account.session = ctx->session;
    account.profile_file = fs::path(root) / L"player" / L"owned.toml";
    account.global = *credits;
    auto& choice = account.choice;
    std::string source;
    double seed = 0;
    bool require_existing = false;
    const std::string run = std::string("run/") + ctx->run;
    const std::string play = std::string("play/") + ctx->playthrough;
    if (ctx->role == SM_GUEST) {
        choice = "global";
    } else if (choice.empty() || choice.compare(0,7,"legacy:") == 0) {
        const bool legacy = !choice.empty();
        auto settings = legacy ? std::optional{cash_control::decode_save_cash(choice.substr(7))} :
                        resumed ? std::nullopt : cash_control::take_new_save_cash();
        choice = "global";
        if (!settings) {
            const auto map = cash_control::cash_map_path(pricing_site::native_filename(account.site),pricing_site::local_root());
            cash_control::MapCash defaults;
            try { defaults = cash_control::read_map_cash(map); }
            catch (const std::exception& e) { framework::log(LogLevel::warning,"cash","%s",e.what()); }
            if (ctx->run[0]) settings = cash_control::SaveCash{{},defaults.starting_cash,true};
            else if (defaults.enabled) {
                source = cash_control::wallet_key(map,{});
                choice = "import/" + import_key(source);
                seed = defaults.starting_cash;
            }
        }
        if (settings) {
            seed = settings->starting_cash;
            if (settings->linked) {
                if (legacy && settings->wallet_id != ctx->run) return SM_CONFLICT;
                require_existing = legacy;
                source = choice = run;
            } else if (settings->isolated) {
                if (legacy) {
                    source = "save/" + settings->wallet_id;
                    choice = "import/" + import_key(source);
                } else choice = play;
            }
        }
    } else require_existing = true;

    if (choice == "global") {
        account.opened = true;
        return available() ? SM_OK : SM_UNAVAILABLE;
    }
    if (choice == play && ctx->playthrough[0]) account.scope = SM_PLAYTHROUGH;
    else if (choice == run && ctx->role == SM_SOLO && ctx->run[0]) account.scope = SM_RUN;
    else if (choice.compare(0,7,"import/") == 0 && legacy_key(choice.substr(7))) {
        account.scope = SM_PROFILE;
        account.key = choice.substr(7);
    } else return SM_CONFLICT;

    const auto rc = manager->base.read(mod_id,account.scope,account.key.c_str(),
        [](const SMRecord* row, void*) -> int32_t {
            if (validate_wallet(row,nullptr) != SM_OK || !row->revision) return SM_INVALID;
            std::memcpy(&account.persisted,row->bytes,sizeof(double));
            account.revision = row->revision;
            return SM_OK;
        }, nullptr);
    if (rc == SM_MISSING) {
        std::optional<double> old;
        if (!source.empty()) {
            const ProfileLock lock(account.profile_file);
            old = cash_control::read_cash(account.profile_file).balance(source);
        }
        if (require_existing && !old) return SM_MISSING;
        if (persist(old.value_or(seed)) != SM_OK) return SM_IO_ERROR;
    } else if (rc != SM_OK) return rc;
    account.opened = true;
    if (!available() || !account.revision) return SM_UNAVAILABLE;
    *credits = account.persisted;
    return SM_OK;
} catch (const std::exception& error) {
    framework::log(LogLevel::error,"cash","%s",error.what());
    return SM_IO_ERROR;
}

constexpr uint32_t wallet_scopes = (1u<<SM_CHECKPOINT) | (1u<<SM_PLAYTHROUGH) | (1u<<SM_PROFILE) |
    (framework::release_features::linked_maps ? (1u<<SM_RUN) : 0u);
const SMProvider provider{sizeof(SMProvider),SM_API_VERSION,mod_id,"0.3.6",data_version,wallet_scopes,nullptr,
    validate_wallet,restore_wallet,collect_wallet,migrate_wallet,observe_wallet,nullptr};
const SMWallet wallet{sizeof(SMWallet),open_wallet,flush_balance,snapshot_balance};
