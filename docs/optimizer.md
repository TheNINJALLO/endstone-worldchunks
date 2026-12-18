# WorldChunks Optimizer

Install WorldChunks and WorldChunks Optimizer from the same release, or install
the platform wheel containing both. See the [installation instructions](../README.md#install).
Both plugins require the matching BDS 1.26.71.1 and Endstone 0.11.18 CPython 3.14 binaries.

Operators configure it with `/wco`. Permission: `worldchunks.optimizer.admin`, granted to operators by default.

Version 0.3.2 builds default to `compatibility_mode: true`, including migration of
existing configs that omit the field. This leaves chunk retention, generation
neighborhoods, and player simulation to Bedrock. TPS is still sampled, but interval,
TPS-triggered and manual `/wco run` eviction are inactive. Configured radii are
retained for later use. The native provider also suppresses direct API cleanup
requests, including requests from older companions.

Use compatibility mode for unreviewed structure add-ons. It relinquishes the
optimizer's forced chunk reduction; it is not selective detection of structure
jobs. A compatible pair of the core and companion is required. The following
example explicitly opts into aggressive cleanup, which can interrupt add-ons:

```text
/wco status
/wco set compatibility_mode false
/wco set keep_radius 2
/wco set simulation_radius 1
/wco set cleanup_interval_seconds 30
/wco set tps_threshold 18
/wco set low_tps_seconds 5
/wco set tps_cooldown_seconds 30
/wco set batch_size 32
/wco run
/wco off
/wco on
/wco reload
```

Retention policy 2 counts the **center chunk** in both `keep_radius` and `simulation_radius`: `1` means the occupied chunk, `2` means 3×3 (9 chunks), `3` means 5×5 (25), and `n` means `(2n-1)²`. Overlapping player areas share chunks, within each player's current dimension. Lowering `keep_radius` also clamps simulation to that size. Growing retention preserves a smaller simulation size. There is no per-player override.

With compatibility mode disabled, the keep size is a retention boundary; BDS still loads the player's area. Cleanup preserves the union of player squares, active native ticking-area views, active entity-owned ticking views, manual pins and explicit protection leases. `retain_ticking_areas` and `retain_ticking_mobs` default to `true` and can be edited independently. The native manager includes command, script/scoped and `minecraft:tick_world` owners, so these owners do not need an integration lease just to survive cleanup. Bedrock decides whether an area is active and how large its native loading footprint is. Ordinary mobs do not get an exemption.

Each server tick refreshes active owner bounds and lifts old automatic unload rules where an area starts or moves. Candidates are checked again immediately before eviction. Removed areas and old mob positions become eligible on the next cleanup trigger; the snapshot owns no chunks and cannot keep a retired area alive. Native loading/generation neighborhoods can exceed the configured player size. With no players online, active ticking owners, pins and leases remain protected; other fully loaded chunks are eligible. Manual `/wc unload` rules remain explicit overrides. [Integrations](integrations.md) covers pre-loading protection and generation jobs.

Player retention is enforced when a player footprint changes and checked every ten server ticks for late-loading chunks. Interval and low-TPS triggers request additional maintenance passes. Setting both triggers to zero disables those triggers while live player retention remains active. TPS is sampled once per second on the server thread; its sustained duration and cooldown use monotonic wall time. These controls cannot guarantee TPS recovery or recover a completely frozen server.

Default saved configuration at `plugins/worldchunks_optimizer/config.json`:

```json
{
  "schema": 3,
  "enabled": true,
  "compatibility_mode": true,
  "keep_radius": 2,
  "simulation_radius": 2,
  "retain_ticking_areas": true,
  "retain_ticking_mobs": true,
  "cleanup_interval_seconds": 30,
  "tps_threshold": 18.0,
  "low_tps_seconds": 5,
  "tps_cooldown_seconds": 30,
  "batch_size": 32,
  "prefetch_enabled": true,
  "prefetch_lookahead_seconds": 2.0,
  "prefetch_max_distance": 4,
  "prefetch_hold_seconds": 1.0,
  "prefetch_load_budget": 4
}
```

| Setting | Allowed values |
| --- | --- |
| `compatibility_mode` | `true` leaves retention/simulation to Bedrock; `false` enables forced cleanup and the simulation cap |
| `keep_radius` | 1 to 33; counts the center chunk |
| `simulation_radius` | 1 to keep_radius; counts the center and is capped by the original BDS offsets |
| `retain_ticking_areas` | `true` preserves active command/script/scoped area views |
| `retain_ticking_mobs` | `true` preserves active entity-owned ticking views |
| `cleanup_interval_seconds` | 0 disables the timer; otherwise 1â€“86400 |
| `tps_threshold` | 0 disables TPS cleanup; otherwise greater than 0 through 20 |
| `low_tps_seconds` | 1â€“300 |
| `tps_cooldown_seconds` | 1â€“3600 |
| `batch_size` | 1â€“512 candidate chunks processed each server tick |

Preload settings added in schema 3:

| Setting | Allowed values |
| --- | --- |
| `prefetch_enabled` | `true` enables predictive loading while forced cleanup is active |
| `prefetch_lookahead_seconds` | 0.25 to 5 seconds of actual horizontal movement |
| `prefetch_max_distance` | 1 to 8 chunks to the prediction endpoint, plus a one-chunk safety margin |
| `prefetch_hold_seconds` | 0.1 to 5 seconds before an unused target expires |
| `prefetch_load_budget` | 1 to 16 new target requests per server tick, shared between players |

`/wco set` validates and saves changes immediately. `/wco reload` validates the complete file before applying it. Invalid changes leave the active configuration intact. Schema-1 radii increase once to preserve their previous footprint; schema-2 optimizer configuration gains the preload defaults without changing radii and is saved as schema 3. Manual policy files remain schema 2. Vanilla `/wc radius 0` and the saved compatibility setting are preserved. Edits while forced cleanup remains active preserve temporary unload rules outside the new retained windows and restart scheduling timers. They do not restart the join grace period. The optimizer is enabled by default; `/wco off` persists the disabled state.

Automatic unload restrictions stay in memory and are separate from `worldchunks/policy.json`. `/wco off` clears them, restores visible chunks in batches, and restores the underlying `/wc radius` setting. It preserves manual pins and denies. `/wc allow` removes a manual deny only; use a manual pin to protect a remote chunk from subsequent automatic cleanup. `/wc status` and `/wc inspect` expose optimizer restrictions separately.

Switching compatibility mode on clears queued cleanup and automatic denies, restores
affected views in batches, and restores the original simulation offsets even when
a manual radius cap is saved. Manual unload rules remain explicit overrides.
Switching it off reactivates the saved aggressive settings after normal grace.
When downgrading to published 0.3.0 binaries, restore the previous config or remove
the new `compatibility_mode` field; that version rejects unknown config keys.

Ordinary chunk crossings no longer start or extend a grace period. Initialization, joining, teleporting and respawning retain a 100-tick recovery interval. An unfinished retained footprint also receives a temporary six-chunk generation margin around its edges: 13x13 for setting 1, 15x15 for setting 2. Recovery continues while the occupied chunk is missing or retained chunks already requested by BDS are unfinished; it does not force chunks beyond the client's view to load. Automatic load blocks remain active elsewhere, and cleanup continues outside those bounded windows. The simulation cap can temporarily return to vanilla while a player recovers, then returns to the configured value. Stale queued restores cannot refill a player's entire render view. `recovering_players` reports this state; `paused_for_players` remains false because recovery no longer globally pauses cleanup. Manual denies remain explicit overrides. Existing owners can delay disposal, and clients can retain cached terrain after server eviction.

The candidate scan uses Endstone's loaded chunk list; eviction is then spread across ticks. The batch setting limits candidates, not scan time or all native disposal work. Each cleanup discards old rules for coordinates that no native view covers anymore. Temporary deny rules are also capped at 65,536 coordinates; if that ceiling is reached, further candidates are skipped until rules are released. `status` reports pending work, skipped candidates, grace, trigger counts, and the effective simulation radius. No unload restriction is saved across restarts; settings are.

The companion communicates through a versioned C ABI with JSON strings owned by the provider. It does not install a second set of BDS hooks. A missing/old provider or unsupported native binary stops the optimizer with a clear log error.

## Walking and flight

Prediction follows measured horizontal motion, including creative flight, gliding and riding. Recent movement input also starts loading when an unloaded edge has already stopped the player; camera rotation alone does not. Faster movement extends the lead up to `prefetch_max_distance`. A narrow safety corridor covers diagonal crossings and turns. Stops/turns stop renewing old targets; their native ownership expires after `prefetch_hold_seconds`. When idle, the server returns to the configured retention footprint.

```text
/wco set prefetch_enabled true
/wco set prefetch_lookahead_seconds 2
/wco set prefetch_max_distance 4
/wco set prefetch_hold_seconds 1
/wco set prefetch_load_budget 4
```

Prefetch targets are additional to `keep_radius`, with at most 512 global targets and twice the per-tick budget in generating targets (maximum 32). Requests are shared between players, with nearby columns first. Generation temporarily needs a six-chunk neighborhood per pending column, released after readiness or expiry. These limits count targets, not every generation neighbor. Manual unloads override loading; pins, tickets and ticking owners remain independent.

`/wco status --json` reports `prefetch_active`, `prefetch_targets`, `prefetch_loaded`, `prefetch_pending`, `prefetch_queued` and capacity skips. `/wc inspect` reports `retained_by_prefetch`; `/wc players` reports actual flying state. Setting `prefetch_enabled false`, turning the optimizer off or enabling compatibility mode releases preload ownership. The feature requests work earlier; generation throughput still limits travel speed.

## Longer client views

Bedrock can build distant visual terrain on clients, separately from authoritative server residency. In `server.properties`, keep the desired `view-distance` and use:

```properties
client-side-chunk-generation-enabled=true
server-build-radius-ratio=Disabled
```

`Disabled` lets Bedrock choose the server/client split. This shifts visual work to clients; authoritative chunk loading, updates and packet delivery still cost server resources. Cached or client-generated terrain is not a guarantee that every server-modified distant chunk appears without delivery. See [Microsoft's server properties](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/server-properties?view=minecraft-bedrock-stable#client-side-chunk-generation-enabled).
