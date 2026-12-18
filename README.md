# WorldChunks 0.5.4

Chunk control and automatic cleanup for **Endstone 0.11.18**, **BDS 1.26.71.1 /
runtime 26.71**, protocol **2259**, and **CPython 3.14** on Linux and Windows x86-64.

Retention and simulation sizes count the player's occupied chunk: **1 = one
chunk**, **2 = 3×3**, **3 = 5×5**. Active command/script/scoped ticking areas and
entity-owned ticking areas (`minecraft:tick_world`) are retained by default, with
independent `retain_ticking_areas` and `retain_ticking_mobs` settings. Pins and
protection leases remain supported. Travel and generation can temporarily retain
neighboring chunks.

Download the matching platform assets from [v0.5.4](https://github.com/TheNINJALLO/endstone-worldchunks/releases/tag/v0.5.4).
Install either the platform bundle wheel or both native plugins in `plugins/`
while stopped, preserving configuration/data.
Use Python 3.14 and `endstone==0.11.18`, then check `/wc status` and `/wco status`.
Linux binaries require glibc 2.31 or newer. Version 0.5.1 fixes the
`GLIBC_2.38 not found` failure from 0.5.0 on older hosting containers.
Aggressive cleanup remains opt-in.
Version 0.5.2 activates both plugins after world initialization to prevent the
early `PluginEnableEvent` thread errors; native hooks are still installed during load.
Version 0.5.4 adds predictive loading based on actual horizontal movement, covering
walking, creative flight and gliding. Editable lookahead, distance, expiry and load
budgets bound the extra work. Moving players temporarily retain a preload buffer;
after stopping it expires back to the configured retained footprint. The 0.5.3
movement rules remain active outside retained and preloading regions.

Schema-1 settings preserve their old footprint by increasing positive radii once.
Schema-2 settings gain the preload defaults without changing their radii; saved
optimizer configuration is now schema 3. Keep a configuration backup for
downgrades. Compatibility mode remains enabled by default and leaves loading and
simulation to Bedrock. To enable cleanup with occupied-chunk retention:

```text
/wco set compatibility_mode false
/wco set keep_radius 1
/wco on
/wco run
```

Lowering retention also lowers simulation when needed. Set `keep_radius` to `2`
for a 3×3 player area. Manual `/wc unload` rules remain explicit overrides. See
[commands](docs/commands.md), [optimizer behavior](docs/optimizer.md), and
[integrations](docs/integrations.md).

The [Python and C++ developer API](docs/api.md) adds owned chunk tickets,
asynchronous readiness, expiring region protection, plugin-disable cleanup and
atomic retention configuration. Bundle wheels include the Python module;
raw-plugin users can install the standalone API wheel. C++ headers are included
in platform ZIPs. Tickets keep chunks resident; native ticking owners determine
whether they simulate.

The release workflow builds both native platforms, runs deterministic policy and
configuration tests, and qualifies raw plugins and bundle wheels in disposable
headless servers before publishing. Release archives contain executed platform
qualification reports and checksums. Checks cover active areas, ticking mobs,
movement, removal of ticking abilities, saved data, restart and clean shutdown.
Both SDKs are also exercised inside raw-plugin and bundle deployments, including
distant generation, independent ownership, expiry and native cleanup.
Linux builds use Endstone's pinned glibc 2.31 / Clang 20 image, rebuild native
dependencies, audit ELF requirements and repeat live qualification on modern Linux.
No connected client is used by that workflow; connected-player checks remain a
separate test. See [validation scope](docs/validation.md).

See the [binary compatibility record](compatibility/bds-1.26.71.json),
[build instructions](docs/building.md), and
[previous release](docs/history/endstone-0.11.17.md).
