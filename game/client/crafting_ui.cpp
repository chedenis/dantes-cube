#include "crafting_ui.hpp"

#include <algorithm>
#include <format>
#include <string>

#include "dc/core/log.hpp"
#include "dc/items/inventory.hpp"

#if DC_WITH_IMGUI
#include <imgui.h>
#endif

namespace dc::game {
namespace {

items::Inventory toInventory(const net::InventorySnapshot* snap) {
    items::Inventory inv;
    if (!snap)
        return inv;
    for (u32 i = 0; i < items::kInventorySlots && i < snap->slots.size(); ++i)
        inv.setSlot(i, {snap->slots[i].item, snap->slots[i].count, snap->slots[i].instance});
    return inv;
}

std::string stackText(const items::ItemRegistry& items, const items::ItemStack& s) {
    if (s.empty())
        return "-";
    return s.count == 1 ? items.info(s.item).displayName
                        : std::format("{} {}", s.count, items.info(s.item).displayName);
}

std::string recipeText(const items::Content& c, const items::Recipe& r) {
    std::string in;
    for (const items::ItemStack& s : r.inputs)
        in += (in.empty() ? "" : " + ") + stackText(c.items, s);
    std::string out = stackText(c.items, r.output) + " <- " + in;
    if (!r.station.empty())
        out += std::format(" [{}]", items::ItemRegistry::defaultDisplayName(r.station));
    return out;
}

} // namespace

CraftingUi::CraftingUi(client::Client& client, const items::Content& content, u32 localPlayers)
    : m_client(client), m_content(content), m_players(localPlayers) {
    m_hotbarPanel = tools::registerPanel("Hotbar", [this] { drawHotbar(); }, true);
    m_craftPanel = tools::registerPanel("Crafting", [this] { drawCrafting(); }, false);
}

CraftingUi::~CraftingUi() {
    tools::unregisterPanel(m_hotbarPanel);
    tools::unregisterPanel(m_craftPanel);
}

bool CraftingUi::hasInputs(u32 local, items::RecipeId recipe) const {
    if (recipe >= m_content.recipes.size())
        return false;
    return toInventory(m_client.inventory(local)).canCraft(m_content.items, m_content.recipes.get(recipe));
}

void CraftingUi::describe(u32 local) const {
    const PlayerUi& p = m_players[local];
    if (m_content.recipes.size() == 0)
        return;
    const items::Recipe& r = m_content.recipes.get(p.recipe);
    DC_LOG_INFO("[Player {}] recipe {}/{}: {}{}", local + 1, p.recipe + 1, m_content.recipes.size(),
                recipeText(m_content, r), hasInputs(local, p.recipe) ? "  (can craft)" : "");
}

void CraftingUi::handleInput(u32 local, platform::InputSnapshot& in) {
    using platform::Action;
    if (local >= m_players.size() || !m_client.inventory(local))
        return;
    PlayerUi& p = m_players[local];
    auto consume = [&](Action a) { in.pressed[static_cast<usize>(a)] = false; };
    const auto n = static_cast<u32>(m_content.recipes.size());

    if (in.wasPressed(Action::Inventory)) {
        p.open = !p.open && n > 0;
        if (local == 0)
            tools::setPanelVisible(m_craftPanel, p.open);
        DC_LOG_INFO("[Player {}] crafting {}", local + 1, p.open ? "open: Next/Prev item to choose, Place to craft"
                                                                 : "closed");
        if (p.open)
            describe(local);
        return;
    }
    if (!p.open)
        return;
    if (in.wasPressed(Action::NextItem) || in.wasPressed(Action::PrevItem)) {
        const bool next = in.wasPressed(Action::NextItem);
        p.recipe = static_cast<items::RecipeId>((p.recipe + (next ? 1u : n - 1u)) % n);
        describe(local);
    }
    if (in.wasPressed(Action::Place)) {
        m_client.requestCraft(local, p.recipe, 1);
        DC_LOG_INFO("[Player {}] crafting {}", local + 1,
                    m_content.items.info(m_content.recipes.get(p.recipe).output.item).displayName);
    }
    if (in.wasPressed(Action::PickBlock)) {
        const u32 slot = m_client.selectedSlot(local);
        m_client.requestDrop(local, static_cast<u8>(slot), 1);
        DC_LOG_INFO("[Player {}] dropped one item from hotbar slot {}", local + 1, slot + 1);
    }
    if (in.wasPressed(Action::Break)) {
        p.open = false;
        DC_LOG_INFO("[Player {}] crafting closed", local + 1);
    }
    for (Action a : {Action::NextItem, Action::PrevItem, Action::Place, Action::Break, Action::PickBlock})
        consume(a);
}

void CraftingUi::drawHotbar() {
#if DC_WITH_IMGUI
    for (u32 local = 0; local < m_players.size(); ++local) {
        const net::InventorySnapshot* inv = m_client.inventory(local);
        if (!inv)
            continue;
        ImGui::Text("P%u", local + 1);
        for (u32 i = 0; i < items::kHotbarSlots && i < inv->slots.size(); ++i) {
            const net::SlotState& s = inv->slots[i];
            ImGui::SameLine();
            const bool sel = m_client.selectedSlot(local) == i;
            const std::string label = s.count == 0 ? std::format("{}: -", i + 1)
                : std::format("{}: {} x{}", i + 1, m_content.items.info(s.item).displayName, s.count);
            ImGui::TextColored(sel ? ImVec4(1.0f, 0.85f, 0.3f, 1.0f) : ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "[%s]",
                               label.c_str());
        }
    }
#endif
}

void CraftingUi::drawCrafting() {
#if DC_WITH_IMGUI
    if (m_players.size() > 1)
        ImGui::SliderInt("Player", &m_panelPlayer, 0, static_cast<int>(m_players.size()) - 1);
    const u32 local = static_cast<u32>(m_panelPlayer);
    const net::InventorySnapshot* inv = m_client.inventory(local);
    if (!inv) {
        ImGui::TextUnformatted("No inventory yet");
        return;
    }
    ImGui::TextUnformatted("Inventory (click two slots to move or swap; right click a slot to drop it)");
    for (u32 i = 0; i < inv->slots.size(); ++i) {
        const net::SlotState& s = inv->slots[i];
        if (i % items::kHotbarSlots != 0)
            ImGui::SameLine();
        const std::string label = s.count == 0 ? std::format("--##{}", i)
            : std::format("{} x{}##{}", m_content.items.info(s.item).displayName, s.count, i);
        const bool picked = m_moveFrom == static_cast<i32>(i);
        if (ImGui::Selectable(label.c_str(), picked, 0, ImVec2(110, 0))) {
            if (m_moveFrom < 0) {
                m_moveFrom = static_cast<i32>(i);
            } else {
                m_client.requestMoveSlot(local, static_cast<u8>(m_moveFrom), static_cast<u8>(i));
                m_moveFrom = -1;
            }
        }
        if (s.count > 0 && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            m_client.requestDrop(local, static_cast<u8>(i), static_cast<u8>(std::min<u16>(s.count, 255)));
    }
    ImGui::Separator();
    static bool onlyCraftable = true;
    ImGui::Checkbox("Only what I can craft", &onlyCraftable);
    for (usize r = 0; r < m_content.recipes.size(); ++r) {
        const auto id = static_cast<items::RecipeId>(r);
        const bool can = hasInputs(local, id);
        if (onlyCraftable && !can)
            continue;
        ImGui::PushID(static_cast<int>(r));
        ImGui::BeginDisabled(!can);
        if (ImGui::Button("Craft"))
            m_client.requestCraft(local, id, 1);
        ImGui::SameLine();
        if (ImGui::Button("x8"))
            m_client.requestCraft(local, id, 8);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextUnformatted(recipeText(m_content, m_content.recipes.get(id)).c_str());
        ImGui::PopID();
    }
#endif
}

} // namespace dc::game
