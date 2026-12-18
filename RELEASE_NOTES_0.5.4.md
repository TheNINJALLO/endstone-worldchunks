WorldChunks 0.5.4 adds bounded predictive loading for walking and flight.

The loader projects actual horizontal movement, requests nearby columns before a crossing, and temporarily protects their generation neighbors. Fast movement gets a longer lead up to the configured limit. Prediction does not change the player simulation size. The preload buffer expires after movement stops; manual unload rules still override it, while ticking areas, ticking mobs and developer-owned tickets remain independent.

Editable settings: `prefetch_enabled`, `prefetch_lookahead_seconds`, `prefetch_max_distance`, `prefetch_hold_seconds` and `prefetch_load_budget`. They are available through `/wco set` and Python/C++ `retention.configure`. Schema-2 configuration migrates automatically to schema 3, preserving radii. Status reports active, queued and generating preload targets.

Loading early gives BDS more time; it cannot guarantee immediate generation on overloaded hardware or at unrestricted travel speeds. Higher client view distance uses Bedrock's visual generation settings; authoritative server data and client rendering still consume resources. See `docs/optimizer.md` for the distinction.

Targets remain **Endstone 0.11.18 / BDS 1.26.71.1 / CPython 3.14**. The glibc 2.31 baseline and server-thread lifecycle fixes are retained. Replace the old platform bundle wheel while the server is stopped, preserve configuration folders, and restart.
