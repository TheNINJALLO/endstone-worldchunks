# WorldChunks 0.3.6

Chunk control and automatic cleanup for **Endstone 0.11.17**, **BDS 1.26.70.3 /
runtime 26.70**, protocol **2259**, and **CPython 3.14** on Linux and Windows x86-64.

Both platforms passed native builds and all 11 headless runtime checks, including
cleanup, manual pin protection, vanilla restoration, saved-block recovery,
matching wheel startup, policy/data restart persistence and clean shutdown.
Qualification used `enable-script=true` and no connected players.

## Install

Download the matching platform assets from the [v0.3.6 release](https://github.com/TheNINJALLO/endstone-worldchunks/releases/tag/v0.3.6).
Install either the platform bundle wheel or both native plugins in `plugins/`.
Replace older WorldChunks files while the server is stopped and preserve the
configuration folders. Restart and check `/wc status` and `/wco status`.

Use Python 3.14 with `endstone==0.11.17`. Linux native binaries require glibc 2.38
or newer. The optimizer requires WorldChunks. Automatic aggressive cleanup
remains opt-in through compatibility-mode configuration.

See the [commands](docs/commands.md), [optimizer guide](docs/optimizer.md),
[build instructions](docs/building.md), and [qualification record](compatibility/bds-1.26.70.json).
The previous release documentation is [preserved here](docs/history/endstone-0.11.16.md).
