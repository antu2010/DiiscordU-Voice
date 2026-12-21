#include "dv_library.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>

#include "discord/api.h"
#include "dv_account.h"
#include "dv_config.h"
#include "dv_log.h"
#include "dv_paths.h"
#include "util/json_safe.h"
#include "util/secure_zero.h"
#include "util/thread.h"

namespace dv {
namespace library {

// ------------------------------------------------------------------------------------------------ pure part

namespace {
std::string failText(const Reply& r) {
    if (r.status == 401 || r.status == 403) return "Sign in again in DiiscordU";
    return r.error.empty() ? "Could not reach Discord" : r.error;
}
} // namespace

bool fetchServers(const Getter& get, std::vector<Server>& out, std::string& error) {
    out.clear();
    std::string after;
    for (int page = 0; page < 3; page++) {                       // 200 per page, up to 600 servers
        const Reply r = get("/users/@me/guilds?limit=200" + (after.empty() ? std::string() : "&after=" + after));
        if (!r.ok) { error = failText(r); return false; }
        std::vector<Server> got;
        if (!parseServers(r.body, got)) { error = "Unexpected answer from Discord"; return false; }
        const size_t count = got.size();
        after = lastId(got);                                      // before the rows are moved away
        for (Server& s : got) out.push_back(std::move(s));
        if (count < 200 || after.empty()) break;
    }
    std::stable_sort(out.begin(), out.end(), [](const Server& a, const Server& b) {
        return text::foldCase(a.name) < text::foldCase(b.name);
    });
    return true;
}

bool fetchDms(const Getter& get, std::vector<Dm>& out, std::string& error) {
    const Reply r = get("/users/@me/channels");
    if (!r.ok) { error = failText(r); return false; }
    if (!parseDms(r.body, out)) { error = "Unexpected answer from Discord"; return false; }
    return true;
}

bool fetchVoiceChannels(const Getter& get, const std::string& serverId, std::vector<VoiceChannel>& out, std::string& error) {
    if (!djson::isSafeId(serverId)) { error = "No server"; return false; }
    const Reply r = get("/guilds/" + serverId + "/channels");
    if (!r.ok) { error = failText(r); return false; }
    if (!parseVoiceChannels(r.body, out)) { error = "Unexpected answer from Discord"; return false; }
    if (out.empty()) { error = "No voice channels here"; return false; }
    return true;
}

// ------------------------------------------------------------------------------------------------ identity

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kOverviewLife = std::chrono::minutes(10);
constexpr size_t kMaxCachedServers = 12;

std::mutex g_idMu;
auth::Accounts g_accounts;
bool g_accountsLoaded = false;
AccountStatus g_accountStatus = AccountStatus::NoLogin;

struct Cache {
    std::string token;                                   // whose lists these are (compared, never shown)
    Overview ov;
    Clock::time_point at;
    bool have = false;
    std::map<std::string, std::vector<VoiceChannel>> channels;   // server id -> its voice channels
};
Cache g_cache;
std::string g_preferred;
bool g_preferredSet = false;

bool ensureAccounts(std::string& error) {
    std::lock_guard<std::mutex> l(g_idMu);
    if (!g_accountsLoaded) {
        AccountSource src;
        src.tokenDir = kDiiscordUTokenDir;
        src.legacyAccounts = kDiiscordULegacyAccounts;
        g_accountStatus = loadAccounts(src, g_accounts);
        g_accountsLoaded = g_accountStatus == AccountStatus::Ok;
    }
    if (!g_accountsLoaded) { error = describe(g_accountStatus); return false; }
    return true;
}
} // namespace

bool identity(Identity& out, std::string& error) {
    if (!ensureAccounts(error)) return false;
    std::string want;
    {
        std::lock_guard<std::mutex> l(g_idMu);
        want = g_preferred;
    }
    if (!g_preferredSet) { Settings s; loadSettings(kPluginSettingsPath, s); want = s.account; }
    std::lock_guard<std::mutex> l(g_idMu);
    const int i = pickAccount(g_accounts, want);
    if (i < 0) { error = describe(AccountStatus::NoLogin); return false; }
    out.name = g_accounts.list[(size_t)i].name;
    out.token = g_accounts.list[(size_t)i].token;
    return true;
}

void setPreferredAccount(const std::string& name) {
    std::lock_guard<std::mutex> l(g_idMu);
    if (!g_preferredSet || g_preferred != name) { g_cache.have = false; g_cache.channels.clear(); }   // another account: other servers
    g_preferred = name;
    g_preferredSet = true;
}

std::vector<std::string> accountNames() {
    std::vector<std::string> v;
    std::string err;
    if (!ensureAccounts(err)) return v;
    std::lock_guard<std::mutex> l(g_idMu);
    for (const auth::Account& a : g_accounts.list) v.push_back(a.name);
    return v;
}

void clearIdentity() {
    std::lock_guard<std::mutex> l(g_idMu);
    for (auth::Account& a : g_accounts.list) { dcu::secureZero(a.token); }
    g_accounts = auth::Accounts();
    g_accountsLoaded = false;
    dcu::secureZero(g_cache.token);
    g_cache = Cache();
}

void clearCache() { g_cache.have = false; g_cache.channels.clear(); }

// ------------------------------------------------------------------------------------------------ the real calls

namespace {

// Runs `job` on a helper thread with a roomy stack (TLS) and waits for it. Falls back to running it right here.
struct Job {
    std::function<void()> fn;
    static void entry(void* p) { static_cast<Job*>(p)->fn(); }
};
void runBlocking(std::function<void()> fn) {
    Job job{std::move(fn)};
    std::unique_ptr<util::Thread> t(new util::Thread());
    if (!t->start(&Job::entry, &job, 160 * 1024, 20)) { job.fn(); return; }
    t->join();
}

Getter makeGetter(discord::Api& api, const std::string& token) {
    return [&api, token](const std::string& path) {
        const discord::ApiResult r = api.request("GET", path);
        Reply out;
        out.ok = r.ok; out.status = r.status; out.body = r.body;
        out.error = redact(r.error, token);
        return out;
    };
}

} // namespace

bool loadOverview(Overview& out, std::string& error, bool force) {
    Identity id;
    if (!identity(id, error)) return false;
    if (!force && g_cache.have && g_cache.token == id.token && Clock::now() - g_cache.at < kOverviewLife) {
        out = g_cache.ov;
        out.fromCache = true;
        return true;
    }
    bool ok = false;
    std::string err;
    Overview ov;
    runBlocking([&] {
        discord::Api api;
        api.setToken(id.token);
        const Getter get = makeGetter(api, id.token);
        std::string e1, e2;
        const bool s = fetchServers(get, ov.servers, e1);
        const bool d = fetchDms(get, ov.dms, e2);
        if (!s && !d) { err = e1; return; }
        if (!s) ov.warning = "Servers: " + e1;
        else if (!d) ov.warning = "DMs: " + e2;
        ok = true;
    });
    if (!ok) { error = err.empty() ? "Could not load your servers" : err; DV_LOG("library: overview failed: %s", error.c_str()); return false; }
    DV_LOG("library: %u servers, %u DMs", (unsigned)ov.servers.size(), (unsigned)ov.dms.size());
    g_cache.token = id.token; g_cache.ov = ov; g_cache.at = Clock::now(); g_cache.have = true; g_cache.channels.clear();
    out = std::move(ov);
    out.fromCache = false;
    return true;
}

bool loadVoiceChannels(const std::string& serverId, std::vector<VoiceChannel>& out, std::string& error) {
    const auto hit = g_cache.channels.find(serverId);
    if (hit != g_cache.channels.end()) { out = hit->second; return true; }
    Identity id;
    if (!identity(id, error)) return false;
    bool ok = false;
    std::string err;
    std::vector<VoiceChannel> v;
    runBlocking([&] {
        discord::Api api;
        api.setToken(id.token);
        ok = fetchVoiceChannels(makeGetter(api, id.token), serverId, v, err);
    });
    if (!ok) { error = err.empty() ? "Could not load the channels" : err; DV_LOG("library: channels failed: %s", error.c_str()); return false; }
    if (g_cache.channels.size() >= kMaxCachedServers) g_cache.channels.clear();   // a small cache: forget the old ones all at once
    g_cache.channels[serverId] = v;
    out = std::move(v);
    return true;
}

} // namespace library
} // namespace dv
