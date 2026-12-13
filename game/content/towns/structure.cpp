#include "structure.hpp"

#include <algorithm>
#include <climits>

namespace dc::game::towns {

Structure StructureBuilder::bake() const {
    Structure s;
    if (m_cells.empty())
        return s;
    ivec3 lo{INT_MAX}, hi{INT_MIN};
    for (const auto& [k, e] : m_cells) {
        lo = glm::min(lo, ivec3(e.x, e.y, e.z));
        hi = glm::max(hi, ivec3(e.x, e.y, e.z));
    }
    s.size = hi - lo + 1;
    s.anchor = -lo;
    s.cells.assign(static_cast<usize>(s.size.x * s.size.y * s.size.z), Cell{});
    for (const auto& [k, e] : m_cells) {
        const ivec3 p = ivec3(e.x, e.y, e.z) - lo;
        s.cells[static_cast<usize>(p.x + p.z * s.size.x + p.y * s.size.x * s.size.z)] = e.cell;
    }
    return s;
}

ivec3 toWorld(const Placement& p, ivec3 c) {
    const ivec2 r = rotateXZ(ivec2(c.x, c.z), p.turns);
    return p.pos + ivec3(r.x, c.y, r.y);
}

Placement place(const Structure& s, ivec3 pos, i32 turns) {
    Placement p{&s, pos, turns & 3, {}, {}};
    const ivec3 a = toWorld(p, -s.anchor);
    const ivec3 b = toWorld(p, s.size - 1 - s.anchor);
    p.lo = glm::min(a, b);
    p.hi = glm::max(a, b);
    return p;
}

} // namespace dc::game::towns
