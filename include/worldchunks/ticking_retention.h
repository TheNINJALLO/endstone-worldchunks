#pragma once
#include <cstdint>
#include <vector>

namespace worldchunks {
struct TickingRegion {
    uintptr_t dimension;
    int x1, z1, x2, z2;
    bool entity_owned;

    bool contains(uintptr_t dim, int x, int z) const
    {
        return dimension == dim && x >= x1 && x <= x2 && z >= z1 && z <= z2;
    }
};

inline bool retainedByTicking(const std::vector<TickingRegion>& regions, uintptr_t dimension, int x, int z,
                             bool retain_areas, bool retain_mobs)
{
    for (const auto& region : regions) {
        if ((region.entity_owned ? retain_mobs : retain_areas) && region.contains(dimension, x, z)) {
            return true;
        }
    }
    return false;
}
} // namespace worldchunks
