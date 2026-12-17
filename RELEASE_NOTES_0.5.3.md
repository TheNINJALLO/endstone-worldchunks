WorldChunks 0.5.3 fixes movement reopening the entire vanilla loading area after cleanup.

Ordinary chunk crossings no longer restart a global 100-tick grace period. Existing automatic unload rules remain active during recovery. Ready players keep their configured footprint (**1 = occupied chunk; 2 = 3x3**); unfinished destinations receive a bounded generation neighborhood, while cleanup continues elsewhere. Old queued restores cannot refill unrelated chunks.

Player movement and ten-tick checks keep retention active between scheduled maintenance passes. Interval/TPS triggers request additional cleanup. Active ticking areas, ticking mobs, pins and API protections retain their existing behavior. Status now exposes `recovering_players` and `movement_policy:1`; the legacy global pause flag stays false.

Editing settings while forced cleanup stays active preserves unload rules outside the new retained footprint. Expansion waits for all retained chunks to finish loading, with a bounded generation margin.

The glibc 2.31 baseline and server-thread startup fixes are retained. This release targets **Endstone 0.11.18 / BDS 1.26.71.1 / CPython 3.14**. Native qualification covers glibc 2.31, modern Linux and Windows; those CI runs are headless. The policy suite includes a 9,025-coordinate movement replay.

Stop the server, replace the previous WorldChunks bundle wheel with the matching `0.5.3` wheel, keep configuration folders, and restart.
