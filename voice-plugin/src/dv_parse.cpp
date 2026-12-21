#include "dv_parse.h"

#include <algorithm>
#include <map>

#include <nlohmann/json.hpp>

#include "dv_text.h"

namespace dv {

bool snowflakeLess(const std::string& a, const std::string& b) {
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}

namespace {

struct Row {
    std::string id, name, parentId, lastMessageId;
    int type = -1;
    int position = 0;
    std::vector<Person> people;
};

// Walks a JSON array of objects and hands every object to `onRow`, keeping only: id, name, type, position, parent_id,
// last_message_id and recipients[].{id, global_name, username}. Everything else (permission overwrites, topics, icons ...) is
// read by the parser and dropped on the spot.
//
// Depth bookkeeping: depth 1 = the root array, 2 = a row (object), 3 = a member of the row, 4 = an object inside a member
// array (a recipient).
class RowSax : public nlohmann::json::json_sax_t {
public:
    using Fn = bool (*)(void* ctx, Row& row);   // false: stop (cap reached)
    RowSax(Fn fn, void* ctx) : fn_(fn), ctx_(ctx) {}

    bool rootWasArray() const { return rootArray_; }
    bool stoppedEarly() const { return stopped_; }

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t v) override { return number((long long)v); }
    bool number_unsigned(number_unsigned_t v) override { return number((long long)v); }
    bool number_float(number_float_t, const string_t&) override { return true; }
    bool binary(binary_t&) override { return true; }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

    bool string(string_t& v) override {
        if (depth_ == 2) {
            const std::string& k = key_[2];
            if (k == "id") row_.id = v;
            else if (k == "name") row_.name = v;
            else if (k == "parent_id") row_.parentId = v;
            else if (k == "last_message_id") row_.lastMessageId = v;
        } else if (depth_ == 4 && personOpen_) {
            const std::string& k = key_[4];
            if (k == "id") person_.id = v;
            else if (k == "global_name") { if (!v.empty()) person_.name = v; hasGlobal_ = !v.empty(); }
            else if (k == "username") username_ = v;
        }
        return true;
    }

    bool start_object(std::size_t) override {
        if (depth_ == 0) { rootArray_ = false; return false; }   // an error object, not a list
        ++depth_;
        if (depth_ == 2) row_ = Row();
        else if (depth_ == 4 && key_[2] == "recipients") {
            personOpen_ = true; person_ = Person(); username_.clear(); hasGlobal_ = false;
        }
        if (depth_ < (int)(sizeof(key_) / sizeof(key_[0]))) key_[depth_].clear();
        return true;
    }
    bool end_object() override {
        if (depth_ == 2) {
            --depth_;
            if (!fn_(ctx_, row_)) { stopped_ = true; return false; }
            return true;
        }
        if (depth_ == 4 && personOpen_) {
            personOpen_ = false;
            if (!hasGlobal_) person_.name = username_;
            if (!person_.id.empty() && row_.people.size() < kMaxPeople) row_.people.push_back(person_);
        }
        --depth_;
        return true;
    }
    bool start_array(std::size_t) override {
        if (depth_ == 0) rootArray_ = true;
        ++depth_;
        if (depth_ < (int)(sizeof(key_) / sizeof(key_[0]))) key_[depth_].clear();
        return true;
    }
    bool end_array() override { --depth_; return true; }
    bool key(string_t& v) override {
        if (depth_ >= 0 && depth_ < (int)(sizeof(key_) / sizeof(key_[0]))) key_[depth_] = v.size() > 24 ? v.substr(0, 24) : v;
        return true;
    }

private:
    bool number(long long v) {
        if (depth_ == 2) {
            if (key_[2] == "type") row_.type = (int)v;
            else if (key_[2] == "position") row_.position = (int)v;
        }
        return true;
    }
    Fn fn_;
    void* ctx_;
    int depth_ = 0;
    std::string key_[6];
    Row row_;
    Person person_;
    std::string username_;
    bool hasGlobal_ = false;
    bool personOpen_ = false;
    bool rootArray_ = false;
    bool stopped_ = false;
};

template <class F>
bool skim(const std::string& body, F&& onRow, bool* truncated) {
    struct Ctx { F* f; } ctx{&onRow};
    RowSax sax([](void* c, Row& r) { return (*static_cast<Ctx*>(c)->f)(r); }, &ctx);
    const bool ok = nlohmann::json::sax_parse(body, &sax);
    if (truncated) *truncated = sax.stoppedEarly();
    if (sax.stoppedEarly()) return true;           // the cap was reached: what we have is what we show
    return ok && sax.rootWasArray();
}

} // namespace

bool parseServers(const std::string& body, std::vector<Server>& out, bool* truncated) {
    out.clear();
    const bool ok = skim(body, [&](Row& r) {
        if (!r.id.empty()) out.push_back({r.id, r.name});
        return out.size() < kMaxServers;
    }, truncated);
    std::stable_sort(out.begin(), out.end(), [](const Server& a, const Server& b) {
        const std::string x = text::foldCase(a.name), y = text::foldCase(b.name);
        return x != y ? x < y : snowflakeLess(a.id, b.id);
    });
    return ok;
}

std::string lastId(const std::vector<Server>& s) {
    std::string best;
    for (const Server& x : s) if (best.empty() || snowflakeLess(best, x.id)) best = x.id;
    return best;
}

bool parseVoiceChannels(const std::string& body, std::vector<VoiceChannel>& out, bool* truncated) {
    out.clear();
    struct Item { VoiceChannel ch; std::string parent; int pos; };
    std::vector<Item> items;
    std::map<std::string, int> categoryPos;          // category id -> its position (categories are tiny: id + number)
    const bool ok = skim(body, [&](Row& r) {
        if (r.type == 4 && !r.id.empty()) categoryPos[r.id] = r.position;
        else if ((r.type == 2 || r.type == 13) && !r.id.empty()) {
            VoiceChannel c; c.id = r.id; c.name = r.name.empty() ? std::string("voice") : r.name; c.type = r.type;
            items.push_back({std::move(c), r.parentId, r.position});
        }
        return items.size() < kMaxVoiceChannels;
    }, truncated);
    // Discord's own order: channels outside any category first, then category by category, each by position (then id).
    auto catOf = [&](const Item& it) {
        if (it.parent.empty()) return -1;
        const auto f = categoryPos.find(it.parent);
        return f == categoryPos.end() ? -1 : f->second;
    };
    std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
        const int ca = catOf(a), cb = catOf(b);
        if (ca != cb) return ca < cb;
        if (a.pos != b.pos) return a.pos < b.pos;
        return snowflakeLess(a.ch.id, b.ch.id);
    });
    for (Item& it : items) out.push_back(std::move(it.ch));
    return ok;
}

bool parseDms(const std::string& body, std::vector<Dm>& out, bool* truncated) {
    out.clear();
    struct Item { Dm dm; std::string last; };
    std::vector<Item> items;
    const bool ok = skim(body, [&](Row& r) {
        if ((r.type != 1 && r.type != 3) || r.id.empty()) return true;
        Dm d;
        d.id = r.id;
        d.group = r.type == 3;
        d.people = r.people;
        if (!r.name.empty()) d.name = r.name;                        // a named group
        else {
            for (const Person& p : r.people) { if (!d.name.empty()) d.name += ", "; d.name += p.name; }
            if (d.name.empty()) d.name = d.group ? "Group" : "Direct message";
        }
        items.push_back({std::move(d), r.lastMessageId});
        return items.size() < kMaxDms;
    }, truncated);
    // The most recent conversation first (a DM that never had a message has no last_message_id: it goes last).
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.last.empty() != b.last.empty()) return !a.last.empty();
        return snowflakeLess(b.last, a.last);
    });
    for (Item& it : items) out.push_back(std::move(it.dm));
    return ok;
}

} // namespace dv
