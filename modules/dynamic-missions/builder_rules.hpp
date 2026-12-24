#pragma once
#include "package/dynamic_missions/editor_api.h"
#include "editor_flags.hpp"
#include <cmath>

namespace dynamic_missions {
inline DMEditorRules builder_rules(const OfferFile& f, int id, const MissionIds& ids,
                                  const RequirementSuggestions& suggestions) {
    DMEditorRules out{};
    out.contract = f.dynamic_ids.count(id) != 0;
    out.reputation_enabled = f.reputation_enabled;
    const auto rep = f.reputation.count(id) ? f.reputation.at(id) : MissionReputation{};
    out.required = rep.required;
    out.earned = rep.reward;
    if (f.cash_penalties.count(id)) out.abandon = f.cash_penalties.at(id).abandon;
    const auto links = mission_prerequisites(f,id);
    for (int other : ids) {
        if (other == id) continue;
        if (links.count(other)) out.links[out.link_count++] = other;
        else if (!can_add_prerequisite(f,id,other)) out.blocked[out.blocked_count++] = other;
    }
    const auto it = f.requirements.find(id);
    const auto* cats = &suggestions.vehicle_categories;
    if (it != f.requirements.end()) {
        const auto& fields = it->second;
        out.legacy_models = fields.required_vehicles && !fields.required_vehicles->empty();
        if (fields.vehicle_categories) cats = &*fields.vehicle_categories;
        else if (fields.required_vehicles) return out;
    }
    for (size_t i=0; i<vehicle_categories.size(); ++i) {
        const auto found = cats->find(vehicle_categories[i].category);
        if (found == cats->end()) continue;
        auto& row = out.sizes[i];
        row.selected = 1;
        if (const auto& v=found->second) {
            row.minimum = v->minimum.value_or(0);
            row.maximum = v->maximum.value_or(0);
        } else row.automatic = 1;
    }
    return out;
}

// Validate the whole edit against a copy. Never replace unrelated native-editor settings.
inline bool merge_builder_rules(OfferFile& dest, int id, const MissionIds& ids, const DMEditorRules& in) {
    if (!ids.count(id) || in.link_count < 0 || in.link_count > 4096 ||
        in.required<0 || in.earned<0 || in.required>max_mission_reputation ||
        in.earned>max_mission_reputation || !valid_mission_cash_penalty(in.abandon)) return false;
    auto f = dest;
    MissionIds next(in.links,in.links+in.link_count);
    auto old = mission_prerequisites(f,id);
    for (int v : old) if (!next.count(v)) set_mission_prerequisite(f,id,v,false);
    for (int v : next) if (!ids.count(v) || (!old.count(v) && !set_mission_prerequisite(f,id,v,true))) return false;
    if (in.contract) {
        f.dynamic_ids.insert(id);
        if (in.edit_equipment) {
            VehicleRequirements categories;
            for (size_t i=0; i<vehicle_categories.size(); ++i) {
                const auto& v = in.sizes[i];
                if (!v.selected) continue;
                auto& range = categories[vehicle_categories[i].category];
                if (v.automatic) continue;
                range.emplace();
                if (v.minimum!=0) range->minimum=v.minimum;
                if (v.maximum!=0) range->maximum=v.maximum;
                if (!range->valid() || (!vehicle_categories[i].size_label && (v.minimum||v.maximum))) return false;
            }
            auto& fields=f.requirements[id];
            fields.vehicle_categories=std::move(categories);
            fields.required_vehicles.reset();
        }
        if (in.abandon || f.cash_penalties.count(id)) f.cash_penalties[id].abandon=in.abandon;
    } else {
        f.dynamic_ids.erase(id);
        f.scheduled_unlock_ids.erase(id);
    }
    f.reputation_enabled=in.reputation_enabled!=0;
    if (in.required || in.earned!=1) f.reputation[id]={in.required,in.earned};
    else f.reputation.erase(id);
    dest=std::move(f);
    return true;
}
}
