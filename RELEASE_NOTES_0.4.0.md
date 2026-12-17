WorldChunks 0.4.0 adds editable retention policy 2 for Endstone **0.11.18**, BDS **1.26.71.1 / runtime 26.71**, protocol **2259**, and **CPython 3.14** on Linux and Windows x86-64.

- Sizes count the player's occupied chunk: **1 = one chunk**, **2 = 3×3**, **3 = 5×5**. Both retention and player simulation use this numbering.
- Active command, script/scoped and entity-owned ticking areas are preserved during cleanup by default. Edit `retain_ticking_areas` and `retain_ticking_mobs` independently. Moving a ticking mob or removing its ticking ability releases its previous footprint for later cleanup.
- `/wco set keep_radius 1` also lowers simulation when needed. Existing schema-1 configurations and manual policies migrate once while preserving their previous footprint. `/wc radius 0` still restores vanilla simulation.
- Manual pins and protection leases remain supported. Explicit manual unload rules remain operator overrides. Travel and generation can temporarily retain neighboring chunks.

Install the matching bundle wheel or both native plugins together while the server is stopped, preserving configuration/data. Remove the previous plugin files and keep a configuration backup for downgrades. Use `endstone==0.11.18`; Linux requires glibc 2.38 or newer. The native server/runtime hashes must match the compatibility manifests.

Compatibility mode remains enabled by default. To use occupied-chunk retention with automatic ticking-owner protection:

```text
/wco set compatibility_mode false
/wco set keep_radius 1
/wco on
/wco run
```

This release is published only after Linux and Windows native builds, 81 deterministic C++ checks, Python tests, and 16 headless live/restart checks per platform pass. The live checks cover retained ticking areas/mobs, movement, removal of ticking abilities, cleanup opt-out, manual pins, saved blocks, bundle startup, persistence and shutdown. No connected client or large multiplayer soak test is included. Platform qualification reports and `SHA256SUMS` are included in the release assets.

[Command reference](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.4.0/docs/commands.md) · [Retention behavior](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.4.0/docs/optimizer.md)
