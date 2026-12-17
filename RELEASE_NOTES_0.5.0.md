WorldChunks 0.5.0 adds a public Python and C++ developer API backed by the verified native loader for **Endstone 0.11.18 / BDS 1.26.71.1 / protocol 2259** on Linux and Windows x86-64.

- Owned chunk tickets load chunks, report asynchronous readiness, renew and release independently across plugins. Expiry and plugin-disable cleanup release native ownership.
- Owned region protections prevent automatic cleanup without loading chunks. Existing pins, ticking-area retention, ticking mobs and operator commands remain supported.
- API retention patches validate, apply and persist together: **1 = the player's occupied chunk; 2 = 3×3**. Area and mob retention remain independently editable.
- The platform bundle wheels include the Python module. A separate Python SDK wheel supports raw native installations; platform ZIPs include C++ headers and developer documentation.
- Linux and Windows release qualification must pass C++ and Python SDK probes with raw plugins and bundle wheels, including generation readiness, overlapping owners, expiry, cleanup and plugin disable. Existing native/restart checks also remain required. These are headless server tests; no connected client is used.

Compatibility mode remains enabled by default. To enable occupied-chunk cleanup:

```text
/wco set compatibility_mode false
/wco set keep_radius 1
/wco on
```

Install the matching platform bundle wheel **or** both raw native files while the server is stopped. Preserve configuration and world data. SDK tickets are temporary and do not survive restart. Exact server/runtime fingerprints remain mandatory.

[Developer API](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.5.0/docs/api.md) · [Commands](https://github.com/TheNINJALLO/endstone-worldchunks/blob/v0.5.0/docs/commands.md)
