WorldChunks 0.5.1 fixes **`GLIBC_2.38 not found`** when loading the Linux plugins in older hosting containers, including Pterodactyl installations.

Linux binaries now target **glibc 2.31 or newer**, matching Endstone's Linux wheel baseline. Both native plugins and their native dependencies are built inside Endstone's pinned Clang 20 / glibc 2.31 image. An ELF audit rejects newer glibc requirements and missing external runtime libraries. The same binaries and wheels must pass all 25 headless native/SDK/restart checks on glibc 2.31 and Ubuntu 24.04; Windows qualification remains required.

The target remains **Endstone 0.11.18 / BDS 1.26.71.1 / CPython 3.14**. API 1, retention policy 2, ticking-area/mob retention and configuration paths are unchanged.

With the server stopped, replace the previous WorldChunks bundle wheel with `endstone_worldchunks_bundle-0.5.1-py3-none-linux_x86_64.whl` in `plugins/`. Keep configuration folders and world data. Install the bundle wheel or the two raw native plugins. The bundle already includes the native libraries and Python API.

[Developer API](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.5.1/docs/api.md) · [Build baseline](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.5.1/compatibility/linux-build-baseline.json)
