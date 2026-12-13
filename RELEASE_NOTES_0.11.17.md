Targets **Endstone 0.11.17**, **BDS 1.26.70.3 / runtime 26.70**, protocol **2259**, and **Python 3.14** on Linux and Windows x86-64. Linux binaries require glibc 2.38 or newer.

Install either the matching platform bundle wheel or both native plugins in `plugins/`. Replace older files while stopped, preserve configuration folders, restart, and check `/wc status` and `/wco status`.

This release ports the exact chunk hooks, binary guards and Linux player handle bridge. Both platforms passed native builds and all 11 headless checks: cleanup, pin protection, vanilla restoration, saved-block recovery, matching wheel startup, policy/data restart persistence and clean shutdown.

Qualification used `enable-script=true` with no connected players. Aggressive automatic cleanup remains opt-in through compatibility-mode configuration. Release assets include checksums and artifact qualification reports.
