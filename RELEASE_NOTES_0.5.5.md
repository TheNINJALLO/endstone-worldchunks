WorldChunks 0.5.5 targets **Endstone 0.11.19** with Bedrock Dedicated Server **1.26.71.1** (26.71, protocol 2259) and CPython 3.14 on Linux and Windows x86-64.

This release updates the Linux and Windows native runtime checks and handle lookups for Endstone 0.11.19. The predictive loading settings from 0.5.4 carry over unchanged.

## Upgrading

Stop the server and keep your configuration and data. Replace the previous plugin files and use `endstone==0.11.19`. Install the bundle wheel for your platform or the two matching native plugins in `plugins/`. Check `/wc status` and `/wco status` after startup. Linux requires glibc 2.31 or newer.

## Verification

The native plugins and bundle passed all 27 headless checks on Windows, Linux with glibc 2.31 and Ubuntu 24.04. Checks covered both SDKs, chunk retention, cleanup, restart persistence and shutdown. The tests ran without a connected player.
