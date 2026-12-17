#pragma once
#include "worldchunks/client.h"
#include <endstone/plugin/plugin.h>
#ifdef _WIN32
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace worldchunks::sdk {
// Resolves the API in the already-loaded provider on every call. This does not
// load another native adapter and rejects calls after the provider is disabled.
inline Client connect(endstone::Plugin& plugin)
{
    return Client(plugin.getDescription().getName(), Client::Transport([&plugin](const std::string& request) {
        auto& server = plugin.getServer();
        if (!server.isPrimaryThread()) throw Error("wrong_thread", "Use the primary server thread");
        auto* provider = server.getPluginManager().getPlugin("worldchunks");
        if (!provider || !provider->isEnabled()) throw Error("not_available", "WorldChunks is not enabled");
        WorldChunksApiV1 function{};
#ifdef _WIN32
        HMODULE module{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(*reinterpret_cast<void**>(provider)), &module)) {
            throw Error("not_available", "Cannot locate the loaded WorldChunks provider");
        }
        function = reinterpret_cast<WorldChunksApiV1>(GetProcAddress(module, WORLDCHUNKS_PUBLIC_API_SYMBOL));
        if (!function) throw Error("unsupported_api", "Install WorldChunks 0.5.0 or newer");
        const auto* response = function(request.c_str());
        if (!response) throw Error("protocol_error", "WorldChunks returned a null response");
        return std::string(response);
#else
        Dl_info info{};
        if (!dladdr(*reinterpret_cast<void**>(provider), &info)) {
            throw Error("not_available", "Cannot locate the loaded WorldChunks provider");
        }
        void* module = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        if (!module) throw Error("not_available", "WorldChunks module is not loaded");
        function = reinterpret_cast<WorldChunksApiV1>(dlsym(module, WORLDCHUNKS_PUBLIC_API_SYMBOL));
        if (!function) {
            dlclose(module);
            throw Error("unsupported_api", "Install WorldChunks 0.5.0 or newer");
        }
        const auto* response = function(request.c_str());
        const std::string copied = response ? response : "";
        dlclose(module);
        if (!response) throw Error("protocol_error", "WorldChunks returned a null response");
        return copied;
#endif
    }));
}
} // namespace worldchunks::sdk
