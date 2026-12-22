// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <knuth/library.h>

#include <fs.h>
#include <tinyformat.h>
#include <util/system.h>

#include <vector>

#ifndef WIN32
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace knuth {

#ifdef __APPLE__
const char *const LIBRARY_NAME = "libbchn-knuth.dylib";
#else
const char *const LIBRARY_NAME = "libbchn-knuth.so";
#endif

#ifdef WIN32

std::unique_ptr<const Library> LoadLibraryFile(const std::string &, std::string &reason) {
    reason = "Knuth does not run on Windows yet";
    return nullptr;
}

const Library *GetLibrary(std::string &reason) {
    LoadLibraryFile("", reason);
    return nullptr;
}

#else

namespace {

    /** Whether this CPU has the instructions the library is built with (see contrib/knuth/build.sh). */
    bool IsCpuSupported() {
#if defined(__x86_64__)
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi") && __builtin_cpu_supports("bmi2") &&
               __builtin_cpu_supports("fma") && __builtin_cpu_supports("popcnt");
#else
        return true;
#endif
    }

    fs::path ProgramFolder() {
#ifdef __APPLE__
        std::vector<char> path(4096);
        uint32_t size = path.size();
        if (_NSGetExecutablePath(path.data(), &size) != 0) {
            return {};
        }
        const fs::path program(path.data());
#else
        const fs::path program("/proc/self/exe");
#endif
        boost::system::error_code error;
        return fs::canonical(program, error).parent_path();
    }

    template <typename Function>
    bool Find(void *handle, const char *name, Function &function) {
        function = reinterpret_cast<Function>(dlsym(handle, name));
        return function != nullptr;
    }

    std::unique_ptr<const Library> LoadOwnLibrary(std::string &reason) {
        if (gArgs.IsArgSet("-knuthlibrary")) {
            return LoadLibraryFile(gArgs.GetArg("-knuthlibrary", ""), reason);
        }
#ifdef __APPLE__
        const char *const library_folder = "Frameworks";
#else
        const char *const library_folder = "lib";
#endif
        const fs::path folder = ProgramFolder();
        for (const fs::path &path :
             {folder / LIBRARY_NAME, folder.parent_path() / library_folder / LIBRARY_NAME}) {
            if (fs::exists(path)) {
                return LoadLibraryFile(path.string(), reason);
            }
        }
        reason = strprintf("%s is not beside the program", LIBRARY_NAME);
        return nullptr;
    }

} // namespace

std::unique_ptr<const Library> LoadLibraryFile(const std::string &path, std::string &reason) {
    if (!IsCpuSupported()) {
        reason = "Knuth needs a processor with AVX2";
        return nullptr;
    }
    // Never unloaded: its threads and static objects may outlive the last call.
    void *handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!handle) {
        const char *error = dlerror();
        reason = error ? error : "unknown error";
        return nullptr;
    }
    decltype(&knuth_bridge_abi) abi{};
    if (!Find(handle, "knuth_bridge_abi", abi)) {
        reason = strprintf("%s is not a Knuth node library", path);
        return nullptr;
    }
    if (abi() != KNUTH_BRIDGE_ABI) {
        reason = strprintf("%s was made for another version of this program", path);
        return nullptr;
    }
    auto library = std::make_unique<Library>();
    library->path = path;
    if (!Find(handle, "knuth_bridge_version", library->version) ||
        !Find(handle, "knuth_bridge_create", library->create) ||
        !Find(handle, "knuth_bridge_start", library->start) ||
        !Find(handle, "knuth_bridge_wait_ended", library->wait_ended) ||
        !Find(handle, "knuth_bridge_stop", library->stop) ||
        !Find(handle, "knuth_bridge_destroy", library->destroy) ||
        !Find(handle, "knuth_bridge_get_status", library->get_status) ||
        !Find(handle, "knuth_bridge_get_peers", library->get_peers) ||
        !Find(handle, "knuth_bridge_disconnect", library->disconnect) ||
        !Find(handle, "knuth_bridge_rpc", library->rpc) ||
        !Find(handle, "knuth_bridge_rpc_methods", library->rpc_methods) ||
        !Find(handle, "knuth_bridge_get_headers", library->get_headers) ||
        !Find(handle, "knuth_bridge_get_block", library->get_block) ||
        !Find(handle, "knuth_bridge_get_transactions", library->get_transactions) ||
        !Find(handle, "knuth_bridge_has_transaction", library->has_transaction) ||
        !Find(handle, "knuth_bridge_announce_transaction", library->announce_transaction) ||
        !Find(handle, "knuth_bridge_get_double_spend_proofs", library->get_double_spend_proofs)) {
        reason = strprintf("%s is incomplete", path);
        return nullptr;
    }
    return library;
}

const Library *GetLibrary(std::string &reason) {
    static std::string load_error;
    static const std::unique_ptr<const Library> library = LoadOwnLibrary(load_error);
    reason = load_error;
    return library.get();
}

#endif

} // namespace knuth
