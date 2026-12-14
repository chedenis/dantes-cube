#include "input_router.hpp"

#include <algorithm>
#include <cmath>

namespace dc::platform::detail {
namespace {

constexpr usize idx(Action a) {
    return static_cast<usize>(a);
}
template <class E> constexpr usize idx(E e) {
    return static_cast<usize>(e);
}

// Trigger hysteresis so a half-pulled trigger does not chatter.
constexpr f32 kTriggerPress = 0.5f;
constexpr f32 kTriggerRelease = 0.35f;

// Look stick response: magnitude squared after the dead zone, for fine aim
// near the centre and full speed at the edge.
vec2 lookCurve(vec2 v) {
    const f32 len = glm::length(v);
    return len > 0.0f ? v * len : v;
}

} // namespace

Bindings Bindings::defaults() {
    return from(platform::Bindings::defaults());
}

Bindings Bindings::from(const platform::Bindings& pub) {
    Bindings b;
    // Lower action indices win when two actions share a control.
    for (usize ai = kActionCount; ai-- > 0;) {
        const Action a = static_cast<Action>(ai);
        const Control k = pub.keyboardMouse[ai];
        switch (k.kind) {
        case ControlKind::Key:
            if (k.code < hid::Count)
                b.keys[k.code] = a;
            break;
        case ControlKind::MouseButton:
            if (k.code < kMouseButtonCount)
                b.mouse[k.code] = a;
            break;
        case ControlKind::MouseWheel:
            (k.code == 0 ? b.wheelUp : b.wheelDown) = a;
            break;
        default:
            break;
        }
        const Control g = pub.gamepad[ai];
        if (g.kind == ControlKind::PadButton && g.code < kPadButtonCount)
            b.pad[g.code] = a;
        else if (g.kind == ControlKind::PadTrigger)
            (g.code == 0 ? b.leftTrigger : b.rightTrigger) = a;
    }
    // Wheel and triggers default to bound in the table form; clear them when the
    // public bindings leave them free.
    const auto boundTo = [&](ControlKind kind, u16 code, bool pad) {
        for (usize ai = 0; ai < kActionCount; ++ai)
            if ((pad ? pub.gamepad[ai] : pub.keyboardMouse[ai]) == Control{kind, code})
                return true;
        return false;
    };
    if (!boundTo(ControlKind::MouseWheel, 0, false))
        b.wheelUp = Action::Count;
    if (!boundTo(ControlKind::MouseWheel, 1, false))
        b.wheelDown = Action::Count;
    if (!boundTo(ControlKind::PadTrigger, 0, true))
        b.leftTrigger = Action::Count;
    if (!boundTo(ControlKind::PadTrigger, 1, true))
        b.rightTrigger = Action::Count;
    const auto moveKey = [&](MoveKey m, u16 fallback) {
        const Control c = pub.move[static_cast<usize>(m)];
        return c.kind == ControlKind::Key ? c.code : (c.bound() ? fallback : static_cast<u16>(hid::Count));
    };
    b.moveForward = moveKey(MoveKey::Forward, hid::W);
    b.moveBack = moveKey(MoveKey::Back, hid::S);
    b.moveLeft = moveKey(MoveKey::Left, hid::A);
    b.moveRight = moveKey(MoveKey::Right, hid::D);
    return b;
}

InputRouter::InputRouter(const InputMapper::Settings& settings, const Bindings& bindings)
    : m_settings(settings), m_bindings(bindings) {
    m_pads.reserve(8);
}

void InputRouter::setBindings(const Bindings& b) {
    releaseAll(); // held counts refer to the old bindings
    m_bindings = b;
}

void InputRouter::beginFrame() {
    for (SlotFrame& f : m_frames) {
        f.downEvents.reset();
        f.upEvents.reset();
    }
    m_mouseDelta = vec2{0.0f};
    m_lastPressed = {};
}

void InputRouter::actionEdge(LocalPlayerIndex slot, Action a, bool down, DeviceKind device) {
    if (a == Action::Count || slot >= kMaxLocalPlayers)
        return;
    SlotFrame& f = m_frames[slot];
    (down ? f.downEvents : f.upEvents).set(idx(a));
    f.lastDevice = device;
}

void InputRouter::kbmAction(Action a, bool down) {
    if (a == Action::Count)
        return;
    u8& count = m_kbmHeldCount[idx(a)];
    if (down)
        ++count;
    else if (count > 0)
        --count;
    actionEdge(0, a, down, DeviceKind::KeyboardMouse);
}

void InputRouter::key(u16 scancode, bool down) {
    if (scancode >= hid::Count || m_keys[scancode] == down)
        return; // out of range, or a repeat / duplicate
    m_keys[scancode] = down;
    m_keyboardUsed = true;
    if (down)
        m_lastPressed = {ControlKind::Key, scancode};
    m_frames[0].lastDevice = DeviceKind::KeyboardMouse;
    kbmAction(m_bindings.keys[scancode], down);
}

void InputRouter::mouseButton(MouseButton button, bool down) {
    const usize i = idx(button);
    if (i >= kMouseButtonCount || m_mouseButtons[i] == down)
        return;
    m_mouseButtons[i] = down;
    m_keyboardUsed = true;
    if (down)
        m_lastPressed = {ControlKind::MouseButton, static_cast<u16>(i)};
    kbmAction(m_bindings.mouse[i], down);
}

void InputRouter::mouseMotion(f32 dx, f32 dy) {
    m_mouseDelta += vec2{dx, dy};
    if (dx != 0.0f || dy != 0.0f)
        m_frames[0].lastDevice = DeviceKind::KeyboardMouse;
}

void InputRouter::mouseWheel(f32 dy) {
    // Accumulate so high-resolution wheels and touchpads step once per notch.
    m_wheelAccum += dy;
    if (std::abs(m_wheelAccum) < 1.0f)
        return;
    const Action a = m_wheelAccum > 0.0f ? m_bindings.wheelUp : m_bindings.wheelDown;
    m_lastPressed = {ControlKind::MouseWheel, static_cast<u16>(m_wheelAccum > 0.0f ? 0 : 1)};
    m_wheelAccum = 0.0f;
    m_keyboardUsed = true;
    // A wheel step is a tap: pressed and released in the same frame, never held.
    actionEdge(0, a, true, DeviceKind::KeyboardMouse);
    actionEdge(0, a, false, DeviceKind::KeyboardMouse);
}

InputRouter::Pad* InputRouter::findPad(GamepadId id) {
    auto it = std::find_if(m_pads.begin(), m_pads.end(), [id](const Pad& p) { return p.id == id; });
    return it == m_pads.end() ? nullptr : &*it;
}

const InputRouter::Pad* InputRouter::findPad(GamepadId id) const {
    auto it = std::find_if(m_pads.begin(), m_pads.end(), [id](const Pad& p) { return p.id == id; });
    return it == m_pads.end() ? nullptr : &*it;
}

const InputRouter::Pad* InputRouter::padForSlot(LocalPlayerIndex slot) const {
    for (const Pad& p : m_pads)
        if (p.slot == slot)
            return &p;
    return nullptr;
}

std::optional<LocalPlayerIndex> InputRouter::freeSlotFor() const {
    // Player 0 belongs to the keyboard once it has been used; until then the
    // first pad takes it (Steam Deck, couch play). Pads otherwise fill 1..3,
    // and fall back to sharing player 0 only when everything else is taken.
    if (!m_keyboardUsed && !padForSlot(0))
        return 0u;
    for (LocalPlayerIndex s = 1; s < kMaxLocalPlayers; ++s)
        if (!padForSlot(s))
            return s;
    if (!padForSlot(0))
        return 0u;
    return std::nullopt;
}

std::optional<LocalPlayerIndex> InputRouter::gamepadAdded(GamepadId id) {
    if (Pad* existing = findPad(id))
        return existing->slot;
    Pad p;
    p.id = id;
    p.slot = freeSlotFor();
    m_pads.push_back(p);
    return p.slot;
}

void InputRouter::gamepadRemoved(GamepadId id) {
    auto it = std::find_if(m_pads.begin(), m_pads.end(), [id](const Pad& p) { return p.id == id; });
    if (it == m_pads.end())
        return;
    const std::optional<LocalPlayerIndex> freed = it->slot;
    if (freed) {
        // Release whatever the pad was holding so the player does not keep running.
        const ActionBits held = padHeld(*it);
        for (usize a = 0; a < kActionCount; ++a)
            if (held[a])
                actionEdge(*freed, static_cast<Action>(a), false, DeviceKind::Gamepad);
    }
    m_pads.erase(it);
    if (!freed)
        return;
    // The first waiting pad takes the freed slot.
    for (Pad& p : m_pads)
        if (!p.slot) {
            p.slot = freed;
            break;
        }
}

std::optional<LocalPlayerIndex> InputRouter::slotOf(GamepadId id) const {
    const Pad* p = findPad(id);
    return p ? p->slot : std::nullopt;
}

void InputRouter::gamepadButton(GamepadId id, PadButton button, bool down) {
    Pad* p = findPad(id);
    const usize i = idx(button);
    if (!p || i >= kPadButtonCount || p->buttons[i] == down)
        return;
    p->buttons[i] = down;
    if (down)
        m_lastPressed = {ControlKind::PadButton, static_cast<u16>(i)};
    if (p->slot) {
        m_frames[*p->slot].lastDevice = DeviceKind::Gamepad; // unbound buttons (d-pad) count as use too
        actionEdge(*p->slot, m_bindings.pad[i], down, DeviceKind::Gamepad);
    }
}

void InputRouter::updateTrigger(Pad& pad, bool& state, f32 value, Action a, u16 which) {
    const bool down = state ? value > kTriggerRelease : value >= kTriggerPress;
    if (down == state)
        return;
    state = down;
    if (down)
        m_lastPressed = {ControlKind::PadTrigger, which};
    if (pad.slot)
        actionEdge(*pad.slot, a, down, DeviceKind::Gamepad);
}

void InputRouter::gamepadAxis(GamepadId id, PadAxis axis, f32 value) {
    Pad* p = findPad(id);
    const usize i = idx(axis);
    if (!p || i >= kPadAxisCount)
        return;
    p->axes[i] = value;
    if (axis == PadAxis::LeftTrigger)
        updateTrigger(*p, p->leftTriggerDown, value, m_bindings.leftTrigger, 0);
    else if (axis == PadAxis::RightTrigger)
        updateTrigger(*p, p->rightTriggerDown, value, m_bindings.rightTrigger, 1);
    else if (p->slot && std::abs(value) > m_settings.stickDeadZone)
        m_frames[*p->slot].lastDevice = DeviceKind::Gamepad;
}

InputRouter::ActionBits InputRouter::padHeld(const Pad& pad) const {
    ActionBits held;
    for (usize b = 0; b < kPadButtonCount; ++b)
        if (pad.buttons[b] && m_bindings.pad[b] != Action::Count)
            held.set(idx(m_bindings.pad[b]));
    if (pad.leftTriggerDown && m_bindings.leftTrigger != Action::Count)
        held.set(idx(m_bindings.leftTrigger));
    if (pad.rightTriggerDown && m_bindings.rightTrigger != Action::Count)
        held.set(idx(m_bindings.rightTrigger));
    return held;
}

void InputRouter::releaseAll() {
    for (usize k = 0; k < hid::Count; ++k)
        if (m_keys[k])
            key(static_cast<u16>(k), false);
    for (usize b = 0; b < kMouseButtonCount; ++b)
        if (m_mouseButtons[b])
            mouseButton(static_cast<MouseButton>(b), false);
    m_kbmHeldCount.fill(0);
    m_mouseDelta = vec2{0.0f};
    m_wheelAccum = 0.0f;
    for (Pad& p : m_pads) {
        for (usize b = 0; b < kPadButtonCount; ++b)
            if (p.buttons[b])
                gamepadButton(p.id, static_cast<PadButton>(b), false);
        gamepadAxis(p.id, PadAxis::LeftTrigger, 0.0f);
        gamepadAxis(p.id, PadAxis::RightTrigger, 0.0f);
        p.axes.fill(0.0f);
    }
}

void InputRouter::endFrame(f32 dt) {
    const f32 ySign = m_settings.invertY ? 1.0f : -1.0f;

    for (LocalPlayerIndex s = 0; s < kMaxLocalPlayers; ++s) {
        SlotFrame& f = m_frames[s];
        InputSnapshot& snap = m_snapshots[s];
        const Pad* pad = padForSlot(s);
        const bool hasKeyboard = s == 0 && m_keyboardPresent;

        ActionBits down;
        vec2 move{0.0f};
        vec2 look{0.0f};

        if (hasKeyboard) {
            for (usize a = 0; a < kActionCount; ++a)
                if (m_kbmHeldCount[a] > 0)
                    down.set(a);
            const auto held = [&](u16 k) { return k < hid::Count && m_keys[k] ? 1.0f : 0.0f; };
            move = {held(m_bindings.moveRight) - held(m_bindings.moveLeft),
                    held(m_bindings.moveForward) - held(m_bindings.moveBack)};
            if (glm::dot(move, move) > 1.0f)
                move = glm::normalize(move);
            look = vec2{-m_mouseDelta.x, ySign * m_mouseDelta.y} * m_settings.mouseSensitivity;
        }

        if (pad) {
            down |= padHeld(*pad);
            // Keys win over the stick when both are used on player 0.
            if (move == vec2{0.0f}) {
                const vec2 stick = InputMapper::applyDeadZone(
                    {pad->axes[idx(PadAxis::LeftX)], pad->axes[idx(PadAxis::LeftY)]},
                    m_settings.stickDeadZone);
                move = {stick.x, -stick.y}; // stick +Y is down
            }
            // The d-pad moves too (menus step slot by slot with it).
            if (move == vec2{0.0f}) {
                const auto b = [&](PadButton pb) { return pad->buttons[idx(pb)] ? 1.0f : 0.0f; };
                move = {b(PadButton::DpadRight) - b(PadButton::DpadLeft), b(PadButton::DpadUp) - b(PadButton::DpadDown)};
                if (glm::dot(move, move) > 1.0f)
                    move = glm::normalize(move);
            }
            const vec2 rs = lookCurve(
                InputMapper::applyDeadZone({pad->axes[idx(PadAxis::RightX)], pad->axes[idx(PadAxis::RightY)]},
                                           m_settings.stickDeadZone));
            look += vec2{-rs.x, ySign * rs.y} * (m_settings.stickSensitivity * dt);
        }

        snap.hasCursor = hasKeyboard && m_cursor.has_value();
        snap.cursor = snap.hasCursor ? *m_cursor : vec2(0.0f);
        snap.connected = hasKeyboard || pad != nullptr;
        snap.move = move;
        snap.look = look;
        snap.down = down;
        // A tap that went down and up within one frame still reports pressed and released.
        snap.pressed = ~f.prevDown & (down | f.downEvents);
        snap.released = (f.prevDown & ~down) | (f.upEvents & ~down);
        if (!snap.connected)
            snap.device = DeviceKind::None;
        else if (f.lastDevice != DeviceKind::None)
            snap.device = f.lastDevice;
        else
            snap.device = hasKeyboard ? DeviceKind::KeyboardMouse : DeviceKind::Gamepad;
        f.prevDown = down;
    }
}

u32 InputRouter::connectedCount() const {
    u32 n = 0;
    for (const InputSnapshot& s : m_snapshots)
        n += s.connected ? 1u : 0u;
    return n;
}

} // namespace dc::platform::detail
