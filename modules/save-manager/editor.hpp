#pragma once

#include <filesystem>

struct MLApi;

namespace linked_saves::editor {
bool initialize(const MLApi&, std::filesystem::path (*profile)(), void (*groups_changed)());
}
