# WorldChunks 0.3.6 candidate

Chunk control and automatic cleanup for **Endstone 0.11.17**,
**BDS 1.26.70.3 / runtime 26.70**, protocol **2259**, and **CPython 3.14**.

The candidate updates Linux and Windows hooks, exact binary guards, and the
Linux player handle bridge for the new runtime. Both platforms must pass builds
and disposable-server qualification before release. Aggressive cleanup remains
opt-in through compatibility-mode configuration.

See [the exact target](compatibility/bds-1.26.70.json) and
[the previous qualified release](docs/history/endstone-0.11.16.md).
