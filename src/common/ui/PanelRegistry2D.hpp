#pragma once
#include <algorithm>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace SeisWave::Ui {
enum class ParameterCategory2D { Model, Survey, Run, Display, Export };
struct PanelDefinition2D {
    std::string id; // Stable untranslated identity, also used by the ImGui host.
    ParameterCategory2D category{};
    int order{};
    std::string english, chinese;
    std::function<void()> draw;
};
// Startup registration only. The host owns UI scopes; callbacks never run on a worker.
class PanelRegistry2D {
    std::vector<PanelDefinition2D> panels_;
    bool sealed_{};

  public:
    void add(PanelDefinition2D panel) {
        if (sealed_)
            throw std::logic_error("Panel registration is sealed.");
        if (panel.id.empty() ||
            panel.id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-") !=
                std::string::npos ||
            !panel.draw)
            throw std::invalid_argument("Panel requires a stable ASCII id and a drawing callback.");
        if (std::any_of(panels_.begin(), panels_.end(),
                        [&](const auto &p) { return p.id == panel.id; }))
            throw std::invalid_argument("Duplicate panel id: " + panel.id);
        panels_.push_back(std::move(panel));
    }
    void seal() {
        std::stable_sort(panels_.begin(), panels_.end(), [](const auto &a, const auto &b) {
            if (a.category != b.category)
                return a.category < b.category;
            if (a.order != b.order)
                return a.order < b.order;
            return a.id < b.id;
        });
        sealed_ = true;
    }
    const std::vector<PanelDefinition2D> &panels() const { return panels_; }
};
} // namespace SeisWave::Ui
