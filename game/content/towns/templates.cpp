// Town structure templates, built procedurally from roles. Every template faces
// south (+Z): its entrance is on the +Z side, and the template origin (anchor)
// is the ground cell just outside the entrance, so placing a template is
// "put its front door here, facing that way".

#include "templates.hpp"

namespace dc::game::towns {

namespace {

// Gable roof over the footprint [x0,x1] x [z0,z1], eaves at the beam course y0,
// one block of overhang all round. Rises one block per block inward.
// Returns the y of the ridge.
i32 gableRoof(StructureBuilder& b, i32 x0, i32 x1, i32 z0, i32 z1, i32 y0, bool ridgeAlongX, bool alt = false) {
    const Role roof = alt ? Role::RoofAlt : Role::Roof, stair = alt ? Role::RoofAltStair : Role::RoofStair;
    // Work in (u = across the slopes, v = along the ridge) and map back.
    const i32 u0 = ridgeAlongX ? z0 : x0, u1 = ridgeAlongX ? z1 : x1;
    const i32 v0 = ridgeAlongX ? x0 : z0, v1 = ridgeAlongX ? x1 : z1;
    const Facing up = ridgeAlongX ? Facing::South : Facing::East;  // stairs on the low-u side ascend toward +u
    const Facing down = opposite(up);
    auto put = [&](i32 u, i32 y, i32 v, Role r, Facing f = Facing::North) {
        if (ridgeAlongX)
            b.set(v, y, u, r, f);
        else
            b.set(u, y, v, r, f);
    };
    i32 lo = u0 - 1, hi = u1 + 1, y = y0;
    i32 ridge = y0;
    for (; lo <= hi; ++lo, --hi, ++y) {
        ridge = y;
        for (i32 v = v0 - 1; v <= v1 + 1; ++v) {
            if (lo == hi) {
                put(lo, y, v, roof);
            } else {
                put(lo, y, v, stair, up);
                put(hi, y, v, stair, down);
            }
        }
        if (y > y0) {
            for (i32 u = lo + 1; u <= hi - 1; ++u) {
                put(u, y, v0, Role::Gable);
                put(u, y, v1, Role::Gable);
                for (i32 v = v0 + 1; v < v1; ++v)
                    put(u, y, v, Role::Air);
            }
        }
    }
    return ridge;
}

void lampPost(StructureBuilder& b, i32 x, i32 z) {
    b.set(x, 1, z, Role::Post);
    b.set(x, 2, z, Role::Post);
    b.set(x, 3, z, Role::Light);
}

} // namespace

Template buildHouse(const HouseSpec& s) {
    const i32 w = s.width, d = s.depth, F = s.floors, H = 4 * F, cx = w / 2;
    const ivec3 origin(cx, 0, d);
    StructureBuilder b(origin);
    Rng rng{s.seed};
    Template t;

    for (i32 z = 0; z < d; ++z)
        for (i32 x = 0; x < w; ++x) {
            const bool edge = x == 0 || z == 0 || x == w - 1 || z == d - 1;
            b.set(x, 0, z, edge ? Role::Foundation : Role::Floor);
            if (!edge)
                continue;
            const bool corner = (x == 0 || x == w - 1) && (z == 0 || z == d - 1);
            for (i32 y = 1; y <= H; ++y) {
                Role r = Role::Wall;
                if (corner || y % 4 == 0)
                    r = Role::Beam;
                else if (y == 1)
                    r = Role::Foundation;
                else if (y > 4)
                    r = Role::WallAlt;
                b.set(x, y, z, r);
            }
        }
    b.box({1, 1, 1}, {w - 2, H, d - 2}, Role::Air);
    for (i32 k = 1; k < F; ++k)
        b.box({1, 4 * k, 1}, {w - 2, 4 * k, d - 2}, Role::Floor);

    // Windows: two flanking the door, a rhythm along the back, one or two per side.
    for (i32 f = 0; f < F; ++f) {
        const i32 y = 4 * f + 2;
        for (i32 x = 1; x <= w - 2; ++x) {
            if (std::abs(x - cx) == 2 || (f > 0 && x == cx))
                b.set(x, y, d - 1, Role::Window);
            if (x % 3 == 1 && !(s.chimney && x == 1))
                b.set(x, y, 0, Role::Window);
        }
        for (i32 z : {d / 2, d >= 7 ? d / 2 - 2 : -1}) {
            if (z <= 0 || z >= d - 1)
                continue;
            b.set(0, y, z, Role::Window);
            b.set(w - 1, y, z, Role::Window);
        }
    }
    // An oak door, left open so villagers come and go, and window boxes.
    b.set(cx, 1, d - 1, Role::Door, Facing::North);
    b.set(cx, 2, d - 1, Role::DoorTop, Facing::North);
    for (i32 x : {cx - 2, cx + 2})
        if (x >= 1 && x <= w - 2)
            b.set(x, 1, d, rng.chance(50) ? Role::Flower : Role::FlowerAlt);

    // Inside: a light, a barrel and a crate by the front wall.
    b.set(1, 1, d - 2, Role::Light);
    if (w - 2 != cx + 1 || d > 5)
        b.set(w - 2, 1, d - 2, Role::Barrel);
    if (d >= 6)
        b.set(1, 1, d / 2, Role::Crate);
    if (F > 1) {
        for (i32 y = 1; y <= 4; ++y)
            b.set(w - 2, y, 1, Role::Ladder, Facing::South); // on the back wall
    }

    const bool ridgeAlongX = w >= d;
    const i32 ridge = gableRoof(b, 0, w - 1, 0, d - 1, H, ridgeAlongX, s.altRoof);
    if (s.chimney) {
        for (i32 y = 1; y <= ridge + 1; ++y)
            b.set(1, y, 1, Role::Foundation);
    }
    if (s.tavern) {
        // Banners either side of the door on the upper floor, benches out front.
        for (i32 y = 5; y <= 6; ++y) {
            b.set(cx - 1, y, d - 1, Role::ClothA);
            b.set(cx + 1, y, d - 1, Role::ClothA);
        }
        b.set(cx - 2, 1, d, Role::Bench, Facing::North);
        b.set(cx + 2, 1, d, Role::Bench, Facing::North);
        b.set(cx - 1, 1, 2, Role::Crate);
        b.set(cx + 1, 1, 2, Role::Crate);
        b.set(cx, 1, 1, Role::Barrel);
        t.pois.push_back({ivec3(cx - 2, 1, d + 1) - origin, PoiKind::Bench});
    }
    // Where the household sleeps: the back of the ground floor.
    if (d - 2 >= 2)
        t.pois.push_back({ivec3(cx, 1, 2) - origin, PoiKind::Bed});
    t.pois.push_back({ivec3(cx, 1, d) - origin, PoiKind::Door});
    t.structure = b.bake();
    return t;
}

Template buildChurch(bool tower, u64 seed) {
    const i32 w = tower ? 9 : 7, d = tower ? 15 : 11, H = tower ? 7 : 6, cx = w / 2;
    const i32 front = tower ? d + 5 : d; // z of the anchor
    const ivec3 origin(cx, 0, front);
    StructureBuilder b(origin);
    Rng rng{seed};
    Template t;

    // ---- Crypt and cellar stairs first: the nave floor and walls override them above ground.
    const i32 sw = tower ? 2 : 1;            // stair width
    const i32 sx0 = w - 1 - sw, sx1 = w - 2; // stairwell along the east aisle
    const i32 steps = 12, cz0 = 2 + steps + 1, cz1 = cz0 + 8;
    for (i32 z = cz0 - 1; z <= cz1 + 1; ++z)
        for (i32 y = -13; y <= -9; ++y)
            for (i32 x = 0; x < w; ++x)
                b.set(x, y, z, rng.chance(16) ? Role::Bone : Role::CryptWall);
    b.box({1, -12, cz0}, {w - 2, -10, cz1}, Role::Air);
    b.box({1, -13, cz0}, {w - 2, -13, cz1}, Role::CryptFloor);
    const i32 pz = (cz0 + cz1) / 2;
    for (i32 x : {cx - 2, cx + 2})
        b.box({x, -12, pz}, {x, -10, pz}, Role::CryptWall);
    // The sealed gate toward hell in the back wall.
    b.box({cx - 2, -13, cz1 + 1}, {cx + 2, -9, cz1 + 1}, Role::GateFrame);
    b.box({cx - 1, -12, cz1 + 1}, {cx + 1, -10, cz1 + 1}, Role::GateCore);
    b.set(1, -12, cz0 + 1, Role::DimLight);
    b.set(1, -12, cz1, Role::DimLight);
    b.set(w - 2, -12, cz1, Role::DimLight);
    t.cryptGate = ivec3(cx, -11, cz1 + 1) - origin;

    for (i32 i = 1; i <= steps; ++i) {
        const i32 z = 2 + i, y = -i;
        for (i32 x = sx0; x <= sx1; ++x) {
            b.set(x, y, z, Role::Stair, Facing::North);
            b.set(x, y - 1, z, Role::CryptWall);
            for (i32 a = y + 1; a <= y + 3 && a <= 0; ++a)
                b.set(x, a, z, Role::Air);
            if (y + 4 <= -1)
                b.set(x, y + 4, z, Role::CryptWall);
        }
        for (i32 a = y - 1; a <= y + 4 && a <= -1; ++a) {
            b.set(sx0 - 1, a, z, Role::CryptWall);
            b.set(sx1 + 1, a, z, Role::CryptWall);
        }
    }
    t.cellarEntrance = ivec3(sx0, -1, 3) - origin;

    // ---- Nave.
    for (i32 z = 0; z < d; ++z)
        for (i32 x = 0; x < w; ++x) {
            const bool edge = x == 0 || z == 0 || x == w - 1 || z == d - 1;
            const bool hole = x >= sx0 && x <= sx1 && z >= 3 && z <= 5;
            if (!hole)
                b.set(x, 0, z, edge ? Role::Foundation : Role::Floor);
            if (!edge)
                continue;
            const bool corner = (x == 0 || x == w - 1) && (z == 0 || z == d - 1);
            for (i32 y = 1; y <= H; ++y)
                b.set(x, y, z, corner || y == 1 ? Role::Foundation : y == H ? Role::Beam : Role::Wall);
        }
    b.box({1, 1, 1}, {w - 2, H, d - 2}, Role::Air);
    for (i32 z = 2; z <= d - 3; z += 3)
        for (i32 y = 2; y <= 4; ++y) {
            b.set(0, y, z, Role::Window);
            b.set(w - 1, y, z, Role::Window);
        }
    b.set(cx, 3, 0, Role::Window);
    b.set(cx, 4, 0, Role::Window);
    const i32 ridge = gableRoof(b, 0, w - 1, 0, d - 1, H, false);

    // Altar, lights, pews and the railing round the cellar stairs.
    b.box({cx - 1, 1, 1}, {cx + 1, 1, 1}, Role::Foundation);
    b.set(cx, 2, 1, Role::ClothA);
    b.set(cx - 2, 1, 1, Role::Light);
    b.set(sx1, 1, 1, Role::Light);
    for (i32 z = 5; z <= d - 3; z += 2)
        for (i32 x = 1; x <= cx - 1; ++x) {
            b.set(x, 1, z, Role::Bench, Facing::South);
            if (x == 1)
                t.pois.push_back({ivec3(x, 1, z - 1) - origin, PoiKind::Bench});
        }
    for (i32 z = 3; z <= 5; ++z)
        b.set(sx0 - 1, 1, z, Role::Fence);
    for (i32 x = sx0; x <= sx1; ++x)
        b.set(x, 1, 6, Role::Fence);
    b.set(sx0 - 1, 1, 6, Role::Fence);

    // ---- Entrance: bell tower, or a bell cote on the chapel's front gable.
    if (tower) {
        const i32 Ht = 15, z0 = d, z1 = d + 4;
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = cx - 2; x <= cx + 2; ++x) {
                const bool edge = x == cx - 2 || x == cx + 2 || z == z0 || z == z1;
                b.set(x, 0, z, edge ? Role::Foundation : Role::Floor);
                if (!edge)
                    continue;
                const bool corner = (x == cx - 2 || x == cx + 2) && (z == z0 || z == z1);
                for (i32 y = 1; y <= Ht; ++y)
                    b.set(x, y, z, corner || y == 1 ? Role::Foundation : Role::Wall);
            }
        b.box({cx - 1, 1, z0 + 1}, {cx + 1, Ht, z1 - 1}, Role::Air);
        b.box({cx - 1, Ht - 4, z0 + 1}, {cx + 1, Ht - 4, z1 - 1}, Role::Floor);
        for (i32 y = 1; y <= Ht - 4; ++y)
            b.set(cx - 1, y, z0 + 2, Role::Ladder, Facing::East);
        for (i32 y = Ht - 3; y <= Ht - 1; ++y) { // open belfry arches
            b.set(cx, y, z0, Role::Air);
            b.set(cx, y, z1, Role::Air);
            b.set(cx - 2, y, z0 + 2, Role::Air);
            b.set(cx + 2, y, z0 + 2, Role::Air);
        }
        b.set(cx, Ht, z0 + 2, Role::Beam);
        b.set(cx, Ht - 1, z0 + 2, Role::Bell);
        for (i32 k = 0; k <= 3; ++k)
            b.box({cx - 3 + k, Ht + 1 + k, z0 + 2 - 3 + k}, {cx + 3 - k, Ht + 1 + k, z0 + 2 + 3 - k}, Role::Roof);
        b.set(cx, Ht + 5, z0 + 2, Role::Light);
        for (i32 y = 1; y <= 3; ++y) {
            b.set(cx, y, d - 1, Role::Air); // nave <-> tower
            b.set(cx, y, z0, Role::Air);
            b.set(cx, y, z1, Role::Air);    // tower door
        }
        lampPost(b, cx - 2, z1 + 1);
        lampPost(b, cx + 2, z1 + 1);
    } else {
        for (i32 y = 1; y <= 3; ++y)
            b.set(cx, y, d - 1, Role::Air);
        b.set(cx, ridge + 1, d - 1, Role::Beam);
        b.set(cx, ridge + 2, d - 1, Role::Bell);
        b.set(cx, ridge + 3, d - 1, Role::Roof);
        lampPost(b, cx - 2, d);
        lampPost(b, cx + 2, d);
    }
    t.pois.push_back({ivec3(cx, 1, front) - origin, PoiKind::Church});
    t.structure = b.bake();
    return t;
}

Template buildWell() {
    // 4 x 4 stone ring round a 2 x 2 shaft, four posts and a little roof.
    const ivec3 origin(2, 0, 4);
    StructureBuilder b(origin);
    Template t;
    for (i32 z = 0; z <= 3; ++z)
        for (i32 x = 0; x <= 3; ++x) {
            const bool shaft = x >= 1 && x <= 2 && z >= 1 && z <= 2;
            for (i32 y = -9; y <= 1; ++y)
                b.set(x, y, z, shaft ? (y == -9 ? Role::Soil : Role::Air) : Role::Foundation);
        }
    for (i32 x : {0, 3})
        for (i32 z : {0, 3})
            for (i32 y = 2; y <= 3; ++y)
                b.set(x, y, z, Role::Post);
    b.box({0, 4, 0}, {3, 4, 3}, Role::Roof);
    b.box({1, 5, 1}, {2, 5, 2}, Role::Roof);
    b.set(1, 3, 1, Role::Light); // hanging lantern over the shaft
    b.set(0, 1, 4, Role::Flower);
    b.set(3, 1, 4, Role::FlowerAlt);
    b.set(0, 1, -1, Role::FlowerAlt);
    b.set(3, 1, -1, Role::Flower);
    t.pois.push_back({ivec3(1, 1, 4) - origin, PoiKind::Well});
    t.structure = b.bake();
    return t;
}

Template buildStall(u64 seed) {
    // 3 x 2 market stall: posts, a striped cloth awning and a counter of crates.
    const ivec3 origin(1, 0, 2);
    StructureBuilder b(origin);
    Rng rng{seed};
    Template t;
    for (i32 x : {0, 2})
        for (i32 z : {0, 1})
            for (i32 y = 1; y <= 2; ++y)
                b.set(x, y, z, Role::Post);
    for (i32 x = -1; x <= 3; ++x)
        for (i32 z = 0; z <= 2; ++z)
            b.set(x, 3, z, (x + 1) % 2 == 0 ? Role::ClothA : Role::ClothB);
    b.set(1, 1, 1, Role::Crate);
    b.set(1, 1, 0, rng.chance(50) ? Role::Barrel : Role::Hay);
    t.pois.push_back({ivec3(1, 1, 2) - origin, PoiKind::Market});
    t.structure = b.bake();
    return t;
}

const char* shopTitle(Role trade) {
    switch (trade) {
    case Role::Hay: return "Farmer";
    case Role::Furnace: return "Smith";
    case Role::Workbench: return "Carpenter";
    case Role::Campfire: return "Cook";
    case Role::Bookshelf: return "Librarian";
    case Role::BrewingStand: return "Alchemist";
    case Role::CartographyTable: return "Cartographer";
    default: return "";
    }
}

Template buildShop(Role trade, u64 seed) {
    // 3 x 3 under a 5 x 3 awning, open at the sides:
    //   z = 0  post  workstation  post     (back)
    //   z = 1  .     shopkeeper   .        (walk in from either side)
    //   z = 2  post  counter      post     (front)
    //   z = 3        customer              (the anchor, just off the plaza)
    const ivec3 origin(1, 0, 3);
    StructureBuilder b(origin);
    Rng rng{seed};
    Template t;
    for (i32 x : {0, 2})
        for (i32 z : {0, 2})
            for (i32 y = 1; y <= 2; ++y)
                b.set(x, y, z, Role::Post);
    const bool stripes = rng.chance(50);
    for (i32 x = -1; x <= 3; ++x)
        for (i32 z = 0; z <= 2; ++z)
            b.set(x, 3, z, ((stripes ? x : z) + 1) % 2 == 0 ? Role::ClothA : Role::ClothB);
    b.set(1, 1, 0, trade);
    b.set(1, 2, 0, Role::Air);
    b.set(1, 1, 1, Role::Air);
    b.set(1, 2, 1, Role::Air);
    b.set(1, 1, 2, Role::Crate); // the counter
    b.set(1, 1, 3, Role::Air);   // keeps the customer's spot clear (and reserved in layout)
    b.set(1, 2, 3, Role::Air);
    t.pois.push_back({ivec3(1, 1, 1) - origin, PoiKind::Shop});
    t.pois.push_back({ivec3(1, 1, 3) - origin, PoiKind::Counter});
    t.hasSign = shopTitle(trade)[0] != '\0';
    t.sign = ivec3(1, 4, 2) - origin; // on the awning, over the counter
    t.signTitle = shopTitle(trade);
    t.structure = b.bake();
    return t;
}

Template buildLampPost() {
    StructureBuilder b;
    Template t;
    lampPost(b, 0, 0);
    b.set(0, 1, 1, Role::Air); // keeps the spot beside the post clear (and reserved in layout)
    t.pois.push_back({ivec3(0, 1, 1), PoiKind::Lantern});
    t.structure = b.bake();
    return t;
}

Template buildBench() {
    StructureBuilder b;
    Template t;
    b.set(0, 1, -1, Role::Bench, Facing::North); // the sitter faces south, toward the anchor
    t.pois.push_back({ivec3(0, 1, 0), PoiKind::Bench});
    t.structure = b.bake();
    return t;
}

Template buildGarden(i32 w, i32 d, u64 seed) {
    // Fenced (or hedged) flower bed with the odd hay bale.
    const ivec3 origin(w / 2, 0, d);
    StructureBuilder b(origin);
    Rng rng{seed};
    Template t;
    for (i32 z = 0; z < d; ++z)
        for (i32 x = 0; x < w; ++x) {
            const bool edge = x == 0 || z == 0 || x == w - 1 || z == d - 1;
            b.set(x, 0, z, Role::Ground);
            if (edge)
                b.set(x, 1, z, Role::Fence);
            else
                b.set(x, 1, z, rng.chance(12) ? Role::Hay : rng.chance(50) ? Role::Flower : Role::FlowerAlt);
        }
    t.structure = b.bake();
    return t;
}

Template buildTree(u64 seed) {
    // A small round tree: 4-5 m trunk, a leafy crown with the corners nibbled off.
    StructureBuilder b;
    Rng rng{seed};
    Template t;
    const i32 h = rng.range(4, 5);
    for (i32 y = 1; y <= h; ++y)
        b.set(0, y, 0, Role::Trunk);
    for (i32 y = h - 1; y <= h + 2; ++y) {
        const i32 r = y >= h + 1 ? 1 : 2;
        for (i32 z = -r; z <= r; ++z)
            for (i32 x = -r; x <= r; ++x) {
                if (std::abs(x) == r && std::abs(z) == r && (r == 2 || y == h + 2 || rng.chance(50)))
                    continue;
                if (x == 0 && z == 0 && y <= h)
                    continue;
                b.set(x, y, z, Role::Hedge);
            }
    }
    t.structure = b.bake();
    return t;
}

} // namespace dc::game::towns
