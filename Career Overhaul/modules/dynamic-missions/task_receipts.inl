// The native credit routine pays one positive task reward. A checkpoint can
// rewind its objective, but the profile's cash and playthrough receipts persist.
using CreditTask = void (*)(uintptr_t, size_t);
struct PendingCredit {
    char operation[SM_ID_CAPACITY]{};
    uintptr_t site;
    size_t task;
    CreditTask credit;
    double amount;
};
thread_local PendingCredit* pending_credit;
thread_local char last_confirmed_credit[SM_ID_CAPACITY]{};

int32_t payment_effect(const char* operation, int32_t check_only, void*) noexcept {
    if (!operation || !*operation) return SM_INVALID;
    if (!std::strcmp(operation, last_confirmed_credit)) return SM_OK;
    // A crash between the native call and journal confirmation cannot be
    // resolved from an unrelated later cash balance. Never issue it again.
    if (check_only) return SM_RECOVERY;
    const auto* payment = pending_credit;
    if (!payment || std::strcmp(operation, payment->operation)) return SM_RECOVERY;
    double before = 0, after = 0;
    const auto balance = payment->site + mission_balance_offset;
    if (current_role(payment->site) != Role::solo || !read_game(balance, before) ||
        !std::isfinite(before) || before + payment->amount == before) return SM_MISSING;
    payment->credit(payment->site, payment->task);
    if (!read_game(balance, after) || !std::isfinite(after) || after != before + payment->amount)
        return SM_RECOVERY;
    strcpy_s(last_confirmed_credit, payment->operation);
    return SM_OK;
}

bool pay_contract_task(uintptr_t site, int mission, size_t index, CreditTask credit) noexcept {
    try {
        const auto tasks = native_range(site + gameplay_tasks_offset, task_stride);
        if (!tasks || index >= tasks->count) throw std::runtime_error("Invalid mission task");
        const auto target = tasks->first + index * task_stride;
        float pay = 0;
        int owner = -1;
        if (!read_game(target + task_pay_offset, pay) || !std::isfinite(pay) || pay > 9e16 ||
            !read_game(target + task_mission_index_offset, owner)) throw std::runtime_error("Invalid task payment");
        if (pay <= 0) { credit(site, index); return true; }

        // Other missions can be reordered in the native task vector.
        size_t ordinal = 0;
        for (auto at = tasks->first; at < target; at += task_stride) {
            int prior = -1;
            if (!read_game(at + task_mission_index_offset, prior)) throw std::runtime_error("Missing task owner");
            if (prior == owner) ++ordinal;
        }
        SMContext ctx{};
        ctx.size = sizeof ctx;
        if (!save_manager || pending_credit || save_manager->context(&ctx) != SM_OK || !ctx.ready ||
            ctx.role != SM_SOLO || launch.id != ctx.session) throw std::runtime_error("Inactive payment session");
        const auto key = "payment." + std::to_string(mission) + "." + std::to_string(ordinal);
        const auto prior = save_manager->read(mod_id, SM_PLAYTHROUGH, key.c_str(),
            [](const SMRecord*, void*) -> int32_t { return SM_OK; }, nullptr);
        if (prior == SM_OK) return false; // Already paid in this playthrough.
        PendingCredit pending{{},site,index,credit,pay};
        if (prior != SM_MISSING || save_manager->generate_id(pending.operation) != SM_OK)
            throw std::runtime_error("Cannot verify task receipt");
        const int64_t cents = std::llround(static_cast<double>(pay) * 100);
        const SMRecord record{mod_id,key.c_str(),SM_PLAYTHROUGH,checkpoint_version,0,&cents,sizeof cents};
        const SMTransaction tx{sizeof(SMTransaction),ctx.session,pending.operation,mod_id,&record,1};
        pending_credit = &pending;
        struct Clear { ~Clear() { pending_credit = nullptr; } } clear;
        const auto result = save_manager->commit(&tx);
        if (result == SM_OK) return true;
        if (result == SM_RECOVERY && !std::strcmp(last_confirmed_credit, pending.operation)) return true;
        throw std::runtime_error("Cannot confirm task payment");
    } catch (...) {
        const std::lock_guard lock(session_mutex);
        session.rules_failed = true;
        launch.ready = false;
        if (api && api->Toast) api->Toast("Mission payment could not be confirmed. Check Save Manager before continuing.");
        return false;
    }
}
