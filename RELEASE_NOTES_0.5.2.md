WorldChunks 0.5.2 fixes the startup errors **`PluginEnableEvent must be triggered synchronously from server thread`** for the native core and bundle loader.

Both plugins now activate after world initialization on Endstone's server thread. Native hooks are still installed during `onLoad`, before world construction, so early chunk-view tracking is preserved. Listeners and policy tasks activate with the world ready.

Qualification now rejects ERROR-level messages throughout startup and shutdown. All **27 live/restart checks** must pass on glibc 2.31, modern Linux and Windows. The glibc 2.31 baseline, Python/C++ API, retention policy and configuration paths remain unchanged.

The target remains **Endstone 0.11.18 / BDS 1.26.71.1 / CPython 3.14**.

With the server stopped, replace the previous WorldChunks bundle wheel with the matching `0.5.2` wheel in `plugins/`. Preserve configuration folders and world data. The bundle contains both native plugins and the Python API.

[Developer API](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.5.2/docs/api.md)
