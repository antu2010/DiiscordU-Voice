// dv_library.h -- what the "Pick a channel" menu asks Discord: your servers, your DMs, and one server's voice channels.
//
// Same shape as Ufin-BGM's bgm_library: BLOCKING calls (the menu shows "Loading..." while they run) whose network work runs on a
// short helper thread (the plugin menu's thread has little stack; TLS wants a roomy one), results kept in a small cache, and
// only id + name per row ever kept (see dv_parse.h for how the JSON is read without a tree). The token comes from DiiscordU's
// saved login (dv_account.h) and never leaves this module: it is not logged and not stored beyond the cached account list.
// REST calls go through DiiscordU's own discord::Api, so its rate-limit manager (per-bucket queue, global limit, 429 handling) applies.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "dv_parse.h"
#include "dv_text.h"

namespace dv {
namespace library {

struct Overview {
    std::vector<Server> servers;   // sorted by name
    std::vector<Dm> dms;           // most recent first
    bool fromCache = false;
    std::string warning;           // one short line when only part of it loaded ("DMs could not be loaded")
};

// How a request is made: (path) -> (ok, body, error). The real one is discord::Api::request; tests pass a fake.
struct Reply { bool ok = false; int status = 0; std::string body, error; };
using Getter = std::function<Reply(const std::string& path)>;

// Pure paging/merging logic on top of a Getter (host-tested with a fake one).
bool fetchServers(const Getter& get, std::vector<Server>& out, std::string& error);
bool fetchDms(const Getter& get, std::vector<Dm>& out, std::string& error);
bool fetchVoiceChannels(const Getter& get, const std::string& serverId, std::vector<VoiceChannel>& out, std::string& error);

// The real thing: sign in with DiiscordU's saved account, fetch on a helper thread, cache. `force` skips the cache.
bool loadOverview(Overview& out, std::string& error, bool force = false);
bool loadVoiceChannels(const std::string& serverId, std::vector<VoiceChannel>& out, std::string& error);
void clearCache();

// The account the plugin acts as (loaded once from DiiscordU's files, then kept in RAM until clearIdentity()).
struct Identity { std::string name, token; };
bool identity(Identity& out, std::string& error);     // false + one short line ("Open DiiscordU once and sign in")
void setPreferredAccount(const std::string& name);    // what the menu chose (applies at once; the settings file is written later)
std::vector<std::string> accountNames();              // for the menu's account chooser
void clearIdentity();                                 // wipes the cached tokens (application end)

} // namespace library
} // namespace dv
