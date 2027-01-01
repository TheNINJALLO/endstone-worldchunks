## 0.5.5 - Endstone 0.11.19 / Bedrock 26.71

- Update the Linux and Windows native runtime checks and handle lookups for Endstone 0.11.19. The predictive loading settings from 0.5.4 carry over unchanged.
- The native plugins and bundle passed all 27 headless checks on Windows, Linux with glibc 2.31 and Ubuntu 24.04. Checks covered both SDKs, chunk retention, cleanup, restart persistence and shutdown.

## 0.5.4 - Predictive flight and walking prefetch

- Request a bounded corridor ahead of actual movement, with a safety margin for turns and diagonal crossings.
- Use short-lived movement intent to recover players already stopped at an unloaded boundary, with validated protocol-2259 input and server-thread ownership.
- Hold predicted columns through short stops and release their native ownership after an editable expiry.
- Share preload starts between players with a per-tick budget, an in-flight limit and a global 512-target ceiling; generation neighbors remain temporary.
- Add five editable preload settings to commands and both developer clients, status diagnostics and optional `retained_by_prefetch` inspection.
- Migrate schema-2 configuration to schema 3 without changing retained or simulated sizes. Compatibility mode and disabling prefetch release its ownership.
- Document Bedrock client-side visual generation separately from authoritative server chunk residency.

## 0.5.3 - Bounded player movement recovery

- Keep automatic loading blocks and view-reference eviction active during player recovery, preventing movement from restoring the entire vanilla render area.
- Stop resetting the 100-tick grace period on every chunk crossing. Ready player chunks retain the configured size; unfinished destinations use a six-chunk generation margin.
- Preserve existing unload rules across active configuration edits; finish loading the whole retained footprint before ending recovery.
- Continue bounded cleanup outside recovering player regions, prioritize new occupied chunks, and reject stale queued restores outside current retention/owner regions.
- Enforce player retention when footprints change and rescan for late chunks every ten server ticks; interval/TPS triggers remain additional maintenance requests.
- Report `recovering_players` separately from the legacy pause field; require a matching core/optimizer movement policy.

## 0.5.2 - Server-thread startup

- Activate the native core and bundle after world initialization, fixing the early `PluginEnableEvent must be triggered synchronously from server thread` errors.
- Keep native hooks installed during `onLoad` so chunk-view tracking still starts before world construction.
- Guard native activation against a missing world or incorrect thread; reject startup and later lifecycle errors during qualification.
- Require 27 live/restart checks per runtime, retaining the glibc 2.31 build and ABI gate.

## 0.5.1 - Linux container compatibility

- Build Linux binaries and all native dependencies against Endstone's glibc 2.31 / Clang 20 image, fixing `GLIBC_2.38 not found` in older hosting containers.
- Reject higher glibc symbol requirements and unbundled compiler/runtime dependencies before release.
- Require the same raw plugins and bundle wheel to pass all 25 runtime checks on glibc 2.31 and modern Linux; retain Windows qualification.
- Preserve API 1, retention policy 2, configuration paths and the exact BDS/Endstone binary guards.

## 0.5.0 - Python and C++ developer API

- Add public API 1, typed Python and header-only C++ clients, structured errors and capability discovery.
- Load chunks with owner-scoped tickets, asynchronous readiness, renewal, TTL and plugin-disable cleanup; preserve independent plugin/manual ownership.
- Add owner-scoped protection leases and atomic persisted retention patches through the optimizer.
- Package the Python SDK in bundle wheels and a standalone wheel; include C++ headers and API documentation in platform ZIPs.
- Advertise bundled native providers during dependency resolution so dependent Python/C++ plugins load correctly.
- Require both SDKs to pass native conformance probes in raw-plugin and bundle deployments on Linux and Windows.
- Audit the supplied Linux archive and pin matching upstream research revisions, including protocol 2259 data.

## 0.4.0 - editable retention policy 2

- Count the center in retention and simulation sizes: 1 = occupied chunk, 2 = 3×3, 3 = 5×5.
- Automatically retain active command/script/scoped ticking areas and entity-owned ticking areas, with separate editable flags.
- Refresh native owner footprints each tick, revoke stale automatic denies, and release retired/moved footprints for subsequent cleanup.
- Migrate schema-1 settings once while preserving existing footprints and vanilla/compatibility choices.
- Add policy/configuration checks, exact Windows/Linux accessor verification, and native qualification for area retention, ticking mobs, movement and removal of ticking abilities. Publication requires both platform runs to pass.

## 0.3.7 - Endstone 0.11.18 / Bedrock 26.71

- Update exact native addresses, instruction fingerprints and runtime guards for BDS 1.26.71.1.
- Native builds and disposable-server qualification passed.

## 0.3.6 - Endstone 0.11.17 / Bedrock 26.70

- Support BDS 1.26.70.3 / runtime 26.70 and Endstone 0.11.17 on Linux and Windows x86-64.
- Refresh exact binary guards and chunk hooks, and adapt Linux native player access and Level ticking-offset dispatch.
- Pass both platforms' native builds and 11 headless cleanup, protection, persistence, restart and shutdown checks.

## 0.3.5 - Endstone 0.11.16 update

- Target BDS 1.26.65.1 / runtime 26.65 and the exact Endstone 0.11.16 SDK/runtime.
- Refresh native binary identities, private hook addresses and instruction fingerprints from verified upstream inputs.
- Pass Linux/Windows native and wheel qualification, including cleanup, pin protection, saved-block recovery, policy/data restart persistence and clean shutdown; retain historical profiles.

# Changelog

## 0.3.4 - 2026-10-28

Update the exact native target to Minecraft 26.60 / BDS 1.26.60.6 and Endstone 0.11.15 (CPython 3.14). Refresh private addresses, instruction guards, and changed object layouts. Qualification evidence records the executed runtime checks.

## 0.3.2 - Endstone 0.11.13 / Minecraft 1.26.52

- Update the pinned SDK and runtime gates to Endstone 0.11.13 and BDS 1.26.52.3 / runtime 26.52.
- Refresh native hook addresses, binary identities, and instruction fingerprints.
- Keep network protocol 2193 and preserve earlier compatibility evidence.

## 0.3.1

- Rebuild for Endstone 0.11.12 on Linux and Windows with unchanged BDS 1.26.51.1.
- Refresh runtime hashes and accessor addresses; preserve exact binary verification.
- Compatibility mode enabled by default (including old-config migration), leaving
  chunk retention and simulation to Bedrock for unmodified structure add-ons.
  Aggressive eviction and simulation caps now require explicit opt-in.

- Temporary region protection for schematic and add-on chunk tickets, including
  generation neighbors, renewal, overlapping jobs, and expiry in server ticks.
- `wco protect` / `wco unprotect` commands and matching native JSON API operations.
- Optional NinjOS Schematic Cloud 1.6.0 compatibility patch for save, paste, undo,
  redo, cancellation, and failure cleanup.

## 0.3.0

- Windows x86-64 support for the exact Endstone 0.11.11 / BDS 1.26.51.1 build.
- Linux and Windows wheels containing both native plugins.
- Readable command replies, with `--json` for automation.
- Shared configuration paths for native and wheel installations.
- Installation, command, build, and optimizer documentation.

## 0.2.0

- Companion optimizer with player keep radius, simulation radius, timed cleanup,
  sustained low-TPS triggers, cooldown, and bounded cleanup batches.
- Movement and spawn grace, protected pins, and persistent operator settings.

## 0.1.0

- Linux native chunk loading, unloading, pinning, and simulation-radius control.
