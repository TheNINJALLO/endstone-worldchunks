# WorldChunks 0.3.7

Chunk control and automatic cleanup for **Endstone 0.11.18**, **BDS 1.26.71.1 /
runtime 26.71**, protocol **2259**, and **CPython 3.14** on Linux and Windows x86-64.

Both native builds and all 11 headless live/restart checks per platform passed,
including cleanup, pin protection, saved-block recovery, bundle startup, policy
persistence and clean shutdown. Qualification used `enable-script=true` and no
connected players.

Download the matching platform assets from [v0.3.7](https://github.com/TheNINJALLO/endstone-worldchunks/releases/tag/v0.3.7).
Install either the platform bundle wheel or both native plugins in `plugins/`
while stopped, preserving configuration/data.
Use Python 3.14 and `endstone==0.11.18`, then check `/wc status` and `/wco status`.
Linux binaries require glibc 2.38 or newer. Aggressive cleanup remains opt-in.

See the [qualification record](compatibility/bds-1.26.71.json),
[build instructions](docs/building.md), and
[previous release](docs/history/endstone-0.11.17.md).
