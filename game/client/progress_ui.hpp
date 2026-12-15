#pragma once
// Advancements and statistics (workstream Q2), one per local player inside
// their split-screen viewport:
//
//   * Toasts: a card slides in at the top right for each advancement earned
//     ("Advancement made!", "Goal reached!", "Challenge complete!") and stays
//     a few seconds; several queue up.
//   * The screen (Advancements, L): two tabs. Advancements lists the tree in
//     file order, indented under its parent, with the icon, title, what to
//     do and a progress bar (hidden ones show as "???" until earned).
//     Statistics shows headline numbers (time played, distances, blocks
//     mined, kills, deaths) and the top blocks mined, items crafted and
//     creatures defeated. Wheel / Next / Prev item scroll, hotbar keys 1 and
//     2 (or Place / Break) pick the tab, L or Esc closes.
//
// Everything goes through ProgressAccess, so tests drive it without a client.
#include <deque>
#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/progress.hpp"
#include "dc/net/protocol.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"
#include "dc/world/block.hpp"

namespace dc::client {
class Client;
}

namespace dc::game {

class ProgressAccess {
public:
    virtual ~ProgressAccess() = default;
    virtual std::vector<std::string> advancements(u32 local) = 0; // earned names
    virtual std::vector<std::string> takeNewAdvancements(u32 local) = 0;
    virtual void requestStats(u32 local) = 0;
    virtual std::vector<net::StatValue> stats(u32 local) = 0;
};

class ClientProgressAccess final : public ProgressAccess {
public:
    explicit ClientProgressAccess(client::Client& c) : m_client(c) {}
    std::vector<std::string> advancements(u32 local) override;
    std::vector<std::string> takeNewAdvancements(u32 local) override;
    void requestStats(u32 local) override;
    std::vector<net::StatValue> stats(u32 local) override;

private:
    client::Client& m_client;
};

// One row of the statistics tab.
struct StatRow {
    std::string label;
    std::string value;
    bool heading = false;
};
// The statistics tab's rows for these values (pure, for tests). Item and
// block names are turned into display names ("oak_log" -> "Oak log").
std::vector<StatRow> statRows(std::span<const net::StatValue> stats, u32 tickRateHz = 30);

class ProgressUi {
public:
    static constexpr f32 kToastSeconds = 4.0f;
    enum class Tab : u8 { Advancements = 0, Statistics };

    // book may be null (no advancements: the screen shows statistics only);
    // content and registry draw item icons when set.
    ProgressUi(ProgressAccess& access, const items::AdvancementBook* book, const items::Content* content,
               const world::BlockRegistry* registry, u32 localPlayers);

    // Pulls new advancements (toasts) and keeps statistics fresh for open screens.
    void update(f32 dt);
    // Opens or closes on Action::Advancements; while open, takes scrolling,
    // tab keys and Esc, and clears the snapshot so the player stands still.
    void handleInput(u32 local, platform::InputSnapshot& in);
    void open(u32 local, Tab tab = Tab::Advancements);
    void close(u32 local);
    bool isOpen(u32 local) const;
    Tab tab(u32 local) const;
    // Toast titles waiting or showing, oldest first (for tests).
    std::vector<std::string> toasts(u32 local) const;

    void build(uvec2 framebuffer, std::vector<render::UiQuad>& out) const;

private:
    struct Toast {
        std::string name;
        f32 age = 0.0f;
    };
    struct PlayerProgress {
        bool open = false;
        Tab tab = Tab::Advancements;
        f32 scroll = 0.0f; // rows
        std::vector<std::string> earned;
        std::vector<net::StatValue> stats;
        std::deque<Toast> toasts;
    };
    void buildScreen(const PlayerProgress& p, vec2 lo, vec2 size, f32 u, std::vector<render::UiQuad>& out) const;
    void buildToast(const Toast& t, vec2 lo, vec2 size, f32 u, std::vector<render::UiQuad>& out) const;
    void icon(std::string_view item, vec2 centre, f32 size, std::vector<render::UiQuad>& out) const;

    ProgressAccess& m_access;
    const items::AdvancementBook* m_book;
    const items::Content* m_content;
    const world::BlockRegistry* m_registry;
    std::vector<PlayerProgress> m_players;
};

} // namespace dc::game
