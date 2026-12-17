"""Use from an Endstone plugin's primary-thread command/scheduler callback."""
from endstone_worldchunks import WorldChunks


def occupied_chunk_retention(plugin):
    chunks = WorldChunks(plugin)
    return chunks.configure_retention(
        enabled=True, compatibility_mode=False, keep_radius=1,
        retain_ticking_areas=True, retain_ticking_mobs=True,
    )


def three_by_three_retention(plugin):
    return WorldChunks(plugin).configure_retention(keep_radius=2, simulation_radius=2)
