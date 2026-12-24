// Draw inside the native Jobs column. Its header, tracking checkboxes and
// task list belong to Dirt Town. Only this inserted region is measured here.
namespace jobs_panel {
namespace ui = framework::gui;

struct Face {
    ImFont* font;
    float size;
    ImU32 color = ui::paper::ink;
};

struct Cell {
    float x;
    Face face;
    std::string text;
};

struct Line {
    std::vector<Cell> cells;
    float height = 0;
    bool objective = false;
    bool rule = false;
};

struct Layout {
    float width, scale;
    std::vector<Line> lines;
    size_t terms_begin = 0, terms_end = 0;
    size_t resources_begin = SIZE_MAX;
    std::vector<float> dividers;

    // Wrap once, using the same fonts and scale as the final ImGui draw.
    // Preserve explicit newlines and allow very long tokens to span pages.
    size_t text(size_t row, Face face, std::string_view value, float left, float right, bool align_right = false) {
        if (value.empty()) return row;
        ImGui::PushFont(face.font, face.size * scale);
        auto* font = ImGui::GetFont();
        const float pixels = ImGui::GetFontSize();
        const char* at = value.data();
        const char* end = at + value.size();
        while (at < end) {
            const auto* stop = font->CalcWordWrapPosition(pixels, at, end, std::max(1.f, right - left - 1.f));
            if (row >= lines.size()) lines.resize(row + 1);
            auto& line = lines[row++];
            const float x = align_right ? std::max(left, right - ImGui::CalcTextSize(at, stop).x) : left;
            line.cells.push_back({x, face, std::string(at, stop)});
            line.height = std::max(line.height, std::ceil(pixels + 2.f * scale));
            at = stop;
            while (at < end && (*at == ' ' || *at == '\t' || *at == '\r')) ++at;
            if (at < end && *at == '\n') ++at;
        }
        ImGui::PopFont();
        return row;
    }

    void rule() { lines.push_back({{}, 7.f * scale, false, true}); }

    float height(size_t begin, size_t end) const {
        float sum = 0;
        for (size_t i = begin; i < end; ++i) sum += lines[i].height;
        return sum;
    }

    std::vector<size_t> pages(float available, size_t first) const {
        std::vector<size_t> starts{first};
        float used = 0;
        for (size_t i = first; i < lines.size(); ++i) {
            // Keep the terms together whenever they fit on one page.
            float required = lines[i].height;
            if (i == terms_begin && terms_end > i) {
                const float block = height(i, terms_end);
                if (block <= available) required = block;
            }
            // Start short offers' resource notes on page two. For longer
            // offers use the next free space, keeping the heading with text.
            if (i == resources_begin) required = height(i, std::min(i + 3, lines.size()));
            if (used && (used + required > available || (i == resources_begin && starts.size() == 1))) {
                starts.push_back(i);
                used = 0;
            }
            used += lines[i].height;
        }
        starts.push_back(lines.size());
        return starts;
    }

    float draw(ImVec2 origin, size_t first, size_t end) const {
        auto* draw = ImGui::GetWindowDrawList();
        const auto rule_color = ImGui::GetColorU32(ui::paper::rule);
        float y = origin.y;
        for (size_t i = first; i < end; ++i) {
            const auto& line = lines[i];
            const float middle = y + line.height * 0.5f;
            if (line.rule)
                draw->AddLine({origin.x, middle}, {origin.x + width, middle}, rule_color);
            if (line.objective)
                draw->AddRect({origin.x, middle - 3.5f * scale}, {origin.x + 7.f * scale, middle + 3.5f * scale},
                              ImGui::GetColorU32(ui::paper::ink), 0.f, std::max(1.f, scale));
            if (i > terms_begin && i + 1 < terms_end)
                for (float x : dividers)
                    draw->AddLine({origin.x + x, y}, {origin.x + x, y + line.height}, rule_color);
            for (const auto& cell : line.cells) {
                ImGui::PushFont(cell.face.font, cell.face.size * scale);
                ImGui::SetCursorScreenPos({origin.x + cell.x, middle - ImGui::GetFontSize() * 0.5f});
                ImGui::PushStyleColor(ImGuiCol_Text, cell.face.color);
                ImGui::TextUnformatted(cell.text.c_str());
                ImGui::PopStyleColor();
                ImGui::PopFont();
            }
            y += line.height;
        }
        return y;
    }
};

struct Typography {
    ImFont* regular = static_cast<ImFont*>(frame_gui.font_regular);
    ImFont* bold = frame_gui.font_bold ? static_cast<ImFont*>(frame_gui.font_bold) : regular;
    ImFont* mono = frame_gui.font_mono ? static_cast<ImFont*>(frame_gui.font_mono) : regular;
};

void terms(Layout& layout, const PendingOfferRow& offer, const Typography& type, bool reputation) {
    struct Column { const char* heading; std::string value; float share; };
    std::vector<Column> columns;
    std::string reward = offer.payout;
    if (reputation) reward += " · +" + std::to_string(offer.reward) + " rep";
    columns.push_back({"EXPECTED REWARD", reward, 1.f});
    const auto loss = [](int points, std::string cash) {
        if (!points) return cash;
        return "Lose up to " + std::to_string(points) + " rep" + (cash.empty() ? "" : "\n" + cash);
    };
    if (offer.abandon_rep || offer.abandon_fee)
        columns.push_back({"IF ABANDONED", loss(offer.abandon_rep, offer.abandon_fee ?
            "$" + std::to_string(offer.abandon_fee) + " if unfinished" : ""), 1.f});
    if (offer.violation_rep || !offer.fine.empty())
        columns.push_back({"SUBMIT WITH VIOLATIONS", loss(offer.violation_rep, offer.fine), 1.55f});

    layout.terms_begin = layout.lines.size();
    layout.rule();
    float shares = 0;
    for (const auto& col : columns) shares += col.share;
    const size_t row = layout.lines.size();
    float x = 0;
    for (const auto& col : columns) {
        const float next = x + layout.width * col.share / shares;
        if (x) layout.dividers.push_back(x);
        const float left = x ? x + 6.f * layout.scale : 0.f;
        const float right = next - (&col == &columns.back() ? 0.f : 5.f * layout.scale);
        const auto body = layout.text(row, {type.bold, 10.f}, col.heading, left, right);
        layout.text(body, {type.regular, 12.f}, col.value, left, right);
        x = next;
    }
    layout.rule();
    layout.terms_end = layout.lines.size();
}

struct EquipmentLine { std::string text; ImU32 color; };

std::vector<EquipmentLine> equipment(const PendingOfferRow& offer) {
    std::vector<EquipmentLine> result;
    if (offer.blocked_reason && (offer.blocked_reason != missing_equipment_note || offer.equipment.empty()))
        result.push_back({offer.blocked_reason, ui::paper::red});
    for (const auto& item : offer.equipment) {
        const char* status = "Unverified";
        auto color = ui::paper::muted;
        switch (item.match) {
        case EquipmentMatch::owned: status = "Owned"; color = ui::paper::green; break;
        case EquipmentMatch::supplied: status = "Provided"; color = ui::paper::green; break;
        case EquipmentMatch::missing: status = "Missing"; color = ui::paper::red; break;
        case EquipmentMatch::unverified: break;
        }
        result.push_back({std::string(status) + " · " + item.label, color});
    }
    if (!offer.provided_model.empty() && std::none_of(offer.equipment.begin(), offer.equipment.end(),
        [&](const auto& item) { return item.match == EquipmentMatch::supplied && item.label == offer.provided_model; }))
        result.push_back({"Job vehicle · " + offer.provided_model, ui::paper::ink});
    return result;
}

template<class Row>
size_t selected_index(const std::vector<Row>& rows, int id) {
    const auto it = std::find_if(rows.begin(), rows.end(), [id](const Row& row) { return row.id == id; });
    return it == rows.end() ? 0 : static_cast<size_t>(it - rows.begin());
}

float button_width(const char* label) {
    return std::ceil(ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.f);
}

float action_width(const char* first, const char* second) {
    return button_width(first) + (second ? ImGui::GetStyle().ItemSpacing.x + button_width(second) : 0.f);
}
} // namespace jobs_panel

float draw_offer_list(uint64_t position, uintptr_t site, const std::vector<ActiveJobRow>& active = {},
                      bool* has_jobs = nullptr, const LO_ApiV9* land = land_job_site_api()) {
    using namespace jobs_panel;
    if (!site || !std::isfinite(frame_gui.scale) || frame_gui.scale <= 0.f) return 0.f;
    const ui::FrameScope frame(frame_gui);
    if (!frame.has_window()) return 0.f;
    std::optional<uint64_t> reputation;
    const auto rows = pending_rows(site, &reputation, land);
    if (has_jobs) *has_jobs = !rows.empty() || !active.empty();
    if (rows.empty() && active.empty() && !reputation) return 0.f;

    ImVec2 origin;
    std::memcpy(&origin, &position, sizeof origin);
    const ui::InlineRegion region(mod_id, origin);
    const Typography type;
    const float s = frame_gui.scale;
    const float width = std::min(ImGui::GetContentRegionAvail().x, 440.f * s);
    if (width <= 0.f) return 0.f;
    const float right = origin.x + width;
    const auto at = [&](float x, float y) { ImGui::SetCursorScreenPos({x, y}); };
    const float gap = 6.f * s;
    const float control = std::ceil(21.f * s);
    float y = origin.y;
    auto& selection = jobs_selection;
    std::optional<Phase> decision;
    ImTextInitClassifiers();
    ImGui::PushTextWrapPos(-1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f * s, 2.f * s});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, 0.f});
    ImGui::PushStyleColor(ImGuiCol_Text, ui::paper::ink);
    ImGui::PushFont(type.regular, 14.f * s);

    size_t selected = 0;
    if (!rows.empty() || reputation) {
        ImGui::PushFont(type.bold, 12.f * s);
        if (!rows.empty()) {
            selected = ui::paper_pager("offers", "Offer", selected_index(rows, selection.offer), rows.size(), control);
            if (selection.offer != rows[selected].id) {
                selection.offer = rows[selected].id;
                selection.page = 0;
            }
        }
        if (reputation) {
            const auto label = "Reputation  " + std::to_string(*reputation);
            const float start = right - ImGui::CalcTextSize(label.c_str()).x;
            if (!rows.empty() && ImGui::GetItemRectMax().x + gap > start) y += control;
            at(start, y + 2.f * s);
            ImGui::TextUnformatted(label.c_str());
            const float rule = ImGui::GetItemRectMax().y + s;
            ImGui::GetWindowDrawList()->AddLine({right - 14.f * s, rule + s}, {right, rule},
                                               ImGui::GetColorU32(ui::paper::red), 1.5f * s);
        }
        ImGui::PopFont();
        y += control;
    }

    if (!rows.empty()) {
        const auto& offer = rows[selected];
        ImGui::PushID(offer.id);
        Layout body{width, s};
        body.rule();
        const auto title_end = body.text(body.lines.size(), {type.bold, 16.f}, offer.title, 0, width);
        body.text(body.lines.size(), {type.mono, 11.5f}, offer.brief, 0, width);
        for (const auto& objective : offer.objectives) {
            const auto row = body.lines.size();
            const float inset = 13.f * s;
            ImGui::PushFont(type.mono, 11.f * s);
            const float progress = ImGui::CalcTextSize(objective.progress.c_str()).x;
            ImGui::PopFont();
            const bool beside = progress > 0 && progress < width * 0.56f;
            const auto next = body.text(row, {type.regular, 12.f}, objective.label,
                                        inset, beside ? width - progress - gap : width);
            body.text(beside ? row : next, {type.mono, 11.f}, objective.progress,
                      beside ? width - progress - 2.f : inset, width, true);
            if (row < body.lines.size()) body.lines[row].objective = true;
        }
        terms(body, offer, type, reputation.has_value());

        // Reserve the native bottom controls and room for the first tracked
        // job. The offer uses the remaining space, independent of offer count.
        const float bottom = std::min(ImGui::GetWindowDrawList()->GetClipRectMax().y,
                                     ImGui::GetWindowPos().y + ImGui::GetWindowHeight());
        const bool waiting = !active.empty() && active[selected_index(active, selection.active)].waiting_for_vehicle;
        const float reserve = ((active.empty() ? 58.f : active.size() == 1 ? 120.f : 144.f) +
                               (waiting ? 34.f : 0.f)) * s;
        float available = std::clamp(bottom - y - control - reserve, 64.f * s, 265.f * s);
        const float actions = action_width("Accept", "Reject");
        const auto gear = equipment(offer);
        bool inline_gear = false;
        if (offer.site_resources.empty() && gear.size() == 1 && body.height(0, body.lines.size()) <= available) {
            ImGui::PushFont(type.bold, 12.f * s);
            inline_gear = ImGui::CalcTextSize(gear.front().text.c_str()).x + gap + actions <= width;
            ImGui::PopFont();
        }
        if (!inline_gear) {
            for (const auto& item : gear)
                body.text(body.lines.size(), {type.regular, 12.f, item.color}, item.text, 0, width);
        }
        if (!offer.site_resources.empty()) {
            body.resources_begin = body.lines.size();
            body.rule();
            body.text(body.lines.size(), {type.bold, 13.f}, "Site resources", 0, width);
            body.text(body.lines.size(), {type.regular, 12.f}, offer.site_resources, 0, width);
        }
        // Keep the job name on every page. An unusually long authored title
        // joins the paged text instead of consuming the entire detail area.
        const float title_height = body.height(0, title_end);
        const bool pin_title = title_height + 60.f * s <= available;
        if (pin_title) {
            y = body.draw({origin.x, y}, 0, title_end);
            available -= title_height;
        }
        const auto starts = body.pages(available, pin_title ? title_end : 0);
        const size_t count = starts.size() - 1;
        selection.page = std::min(selection.page, count - 1);
        const size_t page = selection.page;
        const float end = body.draw({origin.x, y}, starts[page], starts[page + 1]);
        // Keep the arrows and decision buttons stationary across detail pages.
        y = (count > 1 ? y + available : end) + 3.f * s;
        at(origin.x, y);
        ImGui::PushFont(type.bold, 12.f * s);
        if (count > 1) {
            selection.page = ui::paper_pager("details", "Page", page, count, control);
            if (ImGui::GetItemRectMax().x + gap > right - actions) y += control + gap;
        } else if (inline_gear) {
            at(origin.x, y + 3.f * s);
            ImGui::PushStyleColor(ImGuiCol_Text, gear.front().color);
            ImGui::TextUnformatted(gear.front().text.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopFont();
        at(right - actions, y);
        ImGui::BeginDisabled(offer.blocked_reason != nullptr);
        if (ui::paper_button("Accept", {button_width("Accept"), control})) decision = Phase::accepted;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ui::paper_button("Reject", {button_width("Reject"), control})) decision = Phase::rejected;
        ImGui::PopID();
        y += control + gap;
    } else {
        selection.offer = -1;
        selection.page = 0;
    }

    if (!active.empty()) {
        size_t index = selected_index(active, selection.active);
        if (active.size() > 1) {
            at(origin.x, y);
            ImGui::PushFont(type.bold, 12.f * s);
            index = ui::paper_pager("active", "Active", index, active.size(), control);
            ImGui::PopFont();
            y += control + 3.f * s;
        }
        const auto& job = active[index];
        selection.active = job.id;
        ImGui::PushID(job.id);
        const char* close_label = job.delivery_failed ? "Cancel job" : "Abandon";
        const float buttons = job.delivery_failed ? action_width("Retry", close_label) :
                              job.ready_to_submit ? action_width("Submit job", job.contract ? close_label : nullptr) :
                              job.waiting_for_vehicle ? 0.f : button_width(close_label);
        const bool separate = width - buttons < 135.f * s;
        Layout title{width, s};
        title.text(0, {type.bold, 13.f}, job.title, 0, separate ? width : width - buttons - gap);
        if (job.waiting_for_vehicle) {
            const float edge = separate ? width : width - buttons - gap;
            title.text(title.lines.size(), {type.bold, 12.f, ui::paper::red}, "Waiting for vehicle delivery", 0, edge);
            if (job.delivery_failed)
                title.text(title.lines.size(), {type.regular, 11.5f}, "Retries automatically. No penalty to cancel.", 0, edge);
        }
        const float end = title.draw({origin.x, y + 2.f * s}, 0, title.lines.size());
        if (separate) y = end + gap;
        at(right - buttons, y);
        if (job.delivery_failed) {
            if (ui::paper_button("Retry", {button_width("Retry"), control}) && retry_delivery(site, job.id) &&
                api && api->Toast) api->Toast("Vehicle delivery will retry when play resumes.");
            ImGui::SameLine();
        } else if (job.ready_to_submit) {
            if (ui::paper_button("Submit job", {button_width("Submit job"), control})) requested_submission = job.id;
            if (job.contract) ImGui::SameLine();
        }
        if (job.contract && (!job.waiting_for_vehicle || job.delivery_failed) &&
            ui::paper_button(close_label, {button_width(close_label), control}))
            abandon_review = AbandonReview{site, job};
        ImGui::PopID();
        y = std::max(end, y + control) + gap;
    }
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::PopTextWrapPos();
    if (decision && change_offer(site, rows[selected].id, *decision) == DM_RESULT_OK) {
        selection.offer = rows.size() > 1 ? rows[(selected + 1) % rows.size()].id : -1;
        selection.page = 0;
    }
    return y - origin.y;
}
