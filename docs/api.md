# Developer API 1

WorldChunks 0.5.4 provides Python and C++ clients for the same native chunk
loader used by `/wc`. It targets Endstone 0.11.18 / BDS 1.26.71.1 exactly.
Declare `worldchunks` as a plugin dependency; retention configuration additionally
requires `worldchunks_optimizer`.

Predictive movement loading is configurable through either client's existing
retention call. For example, Python
`chunks.configure_retention(prefetch_enabled=True, prefetch_lookahead_seconds=2.0, prefetch_max_distance=4)`
and C++ `chunks.configureRetention({{"prefetch_enabled", true}, {"prefetch_max_distance", 4}})`
apply the same validated settings. `capabilities` advertises `prefetch_policy: 1`;
inspection adds `retained_by_prefetch` without changing ownership of plugin tickets.

The platform bundle wheel includes `endstone_worldchunks`. For a server using
the two raw native plugins, install `endstone_worldchunks_api-0.5.4-py3-none-any.whl`
into the server's Python environment with pip. The standalone SDK has no plugin
entry point. Choose the bundle's Python module or the standalone SDK according
to your installation. C++ headers are in each platform ZIP under `include/`.

## Loaded, ready and ticking

A **ticket** requests a chunk and holds native strong ownership until release,
expiry, owner-plugin disable or server shutdown. `resident` means the native
source has a live object; `ready` means native state 11, after disk loading or
generation and lighting finish. A load call can return before readiness. Poll
from scheduled tasks; blocking the primary thread prevents loading from finishing.
Keep the ticket alive for the entire operation, including scheduled callbacks.

A ticket guarantees residency while active. Simulation still follows Bedrock's
native ticking owners and the configured simulation policy. A **protection**
exempts a bounded region from automatic cleanup, including a six-chunk generation
margin, without loading that region. Neither operation creates a ticking area.

IDs belong to the owning plugin. Two plugins may use the same ID and coordinate;
releasing one leaves the other's native ownership intact. Reacquiring a ticket's
owner/ID renews it in place; moving a ticket requires release first. Tickets coexist
with manual pins. `/wc release` affects only the manual pin; `/wc reset` preserves
API tickets. An explicit `/wc unload` cancels tickets at that coordinate and
overrides protection. Acquisition rejects overlapping manual denies, including
the generation margin, with `conflict`.

All API resources are temporary and are absent after restart. A duration is
1..72000 **server ticks** (default 1200). Renew before expiry for longer work.
There are at most 1024 tickets and 256 protection regions, shared across plugins;
a protection covers at most 4096 chunks. Releasing a ticket makes a chunk eligible
for normal disposal; other Bedrock owners may still retain it.

## Python

Create the client in `on_enable` or another primary-thread callback and call it
on that thread. The client rejects calls from another Python thread; the native
provider also checks Endstone's primary thread. The client uses the supported
`CommandSenderWrapper` to capture a versioned, correlated reply from the loaded
provider. It does not load native libraries through ctypes.

```python
from endstone_worldchunks import WorldChunks, WorldChunksError

# In your plugin's on_enable:
self.chunks = WorldChunks(self)

# In a command or scheduled callback:
ticket = self.chunks.load_chunk("Overworld", 20, -3, ticks=1200)

def continue_job():
    try:
        if not ticket.ready:
            self.server.scheduler.run_task(self, continue_job, delay=1)
            return
        # Read or modify the chunk here, while the ticket remains active.
        ticket.close()
    except WorldChunksError as error:
        self.logger.error(f"Chunk job failed ({error.code}): {error}")
        try:
            ticket.close()
        except WorldChunksError:
            pass  # Provider shutdown also releases owned resources.

self.server.scheduler.run_task(self, continue_job, delay=1)
```

For synchronous work on an already-ready chunk, tickets and protections also
support `with` blocks. A ticket handle has `info`, `ready`, `renew(ticks)` and
idempotent `close()`. Python garbage collection does not issue server commands;
close explicitly, use a context manager or rely on the declared TTL.

`inspect(dimension, chunk_x, chunk_z)` reports native residency and readiness,
ticket count, deny flags, ticking retention and cleanup protection.
`inspect_block(dimension, block_x, block_z)` converts with floor division,
including negative coordinates: block -0.1 is chunk -1.

Other methods are `capabilities()`, `status()`, `ticket_info(id)`, `tickets()`,
`renew_ticket(id, ticks)`, `release_ticket(id)`, `protect(dimension, x1, z1, x2,
z2, protection_id=..., ticks=...)`, `protections()`, `release_protection(id)` and
`release_all()`. Lists and releases are scoped to the client plugin's owner.

## C++

Include `worldchunks/endstone_client.h`, add the SDK `include/` directory and
link `nlohmann_json::nlohmann_json` plus `${CMAKE_DL_LIBS}`. Compile for Endstone's
supported C++20 platform/toolchain. `worldchunks::sdk::connect(*this)` resolves
the export in the already-loaded provider, checks its enabled state on every
call and never loads another adapter instance.

```cpp
auto chunks = worldchunks::sdk::connect(*this);
auto ticket = chunks.loadChunk("copy_job", "Overworld", 20, -3, 1200);
auto state = ticket.info();
// If !state.ready, retain both objects and poll from a scheduled task.
// Keep the ticket until all work finishes. Its destructor releases ownership.
```

`Ticket` is move-only RAII; its `Client` must outlive it. Call `close()` explicitly
to observe release errors. Its destructor never throws; expiry and plugin-disable
cleanup remain fallbacks. SDK methods use camelCase, including `acquireTicket`,
`ticketInfo`, `renewTicket`, `releaseTicket`, `releaseProtection`, `releaseAll`,
`configureRetention`; `inspect`, `protect`, `tickets`, `protections`, `retention`
and `cleanup` have the same meaning as their Python counterparts. Native errors
throw `worldchunks::sdk::Error` with a string `code`.

## Retention settings

```python
result = self.chunks.configure_retention(
    enabled=True, compatibility_mode=False, keep_radius=1,
    retain_ticking_areas=True, retain_ticking_mobs=True,
)
```

The entire patch is validated, applied and saved through the optimizer. Supported
keys are `enabled`, `compatibility_mode`, `keep_radius`, `simulation_radius`,
`retain_ticking_areas`, and `retain_ticking_mobs`. `retention()` returns both saved
`config` and live `native` state. Shrinking `keep_radius` also lowers simulation
when omitted; an explicit simulation value larger than retention is rejected
without changing the configuration.

Sizes count the center: **1 = occupied chunk; 2 = 3×3; 3 = 5×5**. Active native
ticking areas and mobs with active entity-owned ticking areas remain independent
owners when their retention flags are enabled. Compatibility mode defaults to
true. `cleanup()` requires the optimizer enabled and compatibility mode false.
Travel, generation and other native owners can temporarily retain more chunks.

## Wire interface

The public C export is `worldchunks_api_v1(const char*) noexcept`; the returned
UTF-8 string belongs to the provider. Copy it before another call on that thread.
Only strings cross this boundary. The legacy `worldchunks_request_v1` optimizer
export remains available with its original envelope.

```json
{"api":1,"op":"ticket.acquire","owner":"my_plugin","id":"job","dimension":"Overworld","x":20,"z":-3,"ticks":1200}
```

Replies contain `api:1`, Boolean `ok`, and either `result` or
`error:{"code":"...","message":"..."}`. Optional `request_id` is echoed.
Requests are limited to 8192 UTF-8 bytes. Owner/ID/request IDs use 1..64 ASCII
letters, digits, `_`, `:`, `-`, or `.`. Coordinates are integer chunks within
-1874999..1874999. `capabilities` lists the available operations and limits.

Operations: `capabilities`, `status`, `chunk.inspect`, `ticket.acquire`,
`ticket.get`, `ticket.renew`, `ticket.release`, `ticket.list`,
`protection.acquire`, `protection.release`, `protection.list`, `owner.release`,
`retention.get`, `retention.configure`, and `cleanup.run`.

Errors include `invalid_request`, `unsupported_api`, `wrong_thread`,
`not_available`, `not_found`, `conflict`, `limit_reached`, `forbidden`,
`native_error` and client-side `protocol_error`. API requests require a live
world. Acquiring resources/configuring requires an enabled owner plugin; raw
console callers may use reserved owner `console`. Plugin ownership is a
cooperation mechanism, not an isolation boundary between trusted native plugins.

The command transport is `/wc api <hex-encoded JSON>`, replying with
`WORLDCHUNKS_API <JSON>`. It requires `worldchunks.admin`. Existing human commands
and `--json` automation remain supported.
