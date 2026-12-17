#pragma once
// Linux/Windows C ABI. Resolve this symbol from the loaded WorldChunks plugin module.
// Call only on the primary server thread. JSON input/output use UTF-8.
// The provider owns the returned string; copy it before the next API call.
// Exceptions and C++ allocations never cross the plugin boundary.
// Status advertises retention_policy=2. Configure requests with that field use
// center-inclusive sizes (1=one chunk, 2=3x3) and optional retain_ticking_areas /
// retain_ticking_mobs booleans. Requests omitting the field retain schema-1 radius
// interpretation for existing callers. The C ABI and protection API stay at v1.
using WorldChunksRequestV1 = const char* (*)(const char*) noexcept;
inline constexpr char WORLDCHUNKS_API_SYMBOL[] = "worldchunks_request_v1";

// Public developer API, separate from the backward-compatible optimizer ABI.
// Requests/responses use the api=1 envelope documented in docs/api.md.
using WorldChunksApiV1 = const char* (*)(const char*) noexcept;
inline constexpr char WORLDCHUNKS_PUBLIC_API_SYMBOL[] = "worldchunks_api_v1";
