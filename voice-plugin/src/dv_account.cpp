#include "dv_account.h"

#include <cstdio>
#include <vector>

#include "util/secure_zero.h"

namespace dv {

namespace {

bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        out.insert(out.end(), buf, buf + n);
        if (out.size() > maxBytes) break;
    }
    dcu::secureZero(buf, sizeof(buf));
    fclose(f);
    return true;
}

// The OTP -> key step of auth::TokenStorage::readKey, which is private there: a blank or all-ones buffer is not an OTP.
bool readKey(const auth::OtpReader& reader, uint8_t key[auth::kKeyBytes]) {
    uint8_t otp[auth::kOtpBytes];
    for (uint8_t& b : otp) b = 0;
    bool ok = reader && reader(otp);
    if (ok) {
        bool allZero = true, allOnes = true;
        for (uint8_t b : otp) { if (b != 0x00) allZero = false; if (b != 0xFF) allOnes = false; }
        ok = !allZero && !allOnes;
    }
    if (ok) ok = auth::deriveKey(otp, sizeof(otp), key);
    dcu::secureZero(otp, sizeof(otp));   // the raw OTP never stays in RAM
    return ok;
}

bool parsePlainFile(const std::string& path, auth::Accounts& out) {
    std::vector<uint8_t> raw;
    if (path.empty() || !readFile(path, raw, 256 * 1024)) return false;
    std::string text(raw.begin(), raw.end());
    dcu::secureZero(raw);
    const bool ok = auth::parseAccounts(text, out);
    dcu::secureZero(text);
    return ok;
}

} // namespace

AccountStatus loadAccounts(const AccountSource& src, auth::Accounts& out) {
    out = auth::Accounts();
    const std::string enc = src.tokenDir + "/auth.dat";
    std::vector<uint8_t> blob;
    if (readFile(enc, blob, auth::kMaxPlaintextBytes + auth::kBlobOverhead)) {
        uint8_t key[auth::kKeyBytes];
        if (!readKey(src.readOtp ? src.readOtp : auth::consoleOtpReader(), key)) return AccountStatus::NoKey;
        std::string plain;
        const auth::BlobStatus st = auth::decryptBlob(key, blob.data(), blob.size(), plain);
        dcu::secureZero(key, sizeof(key));
        if (st != auth::BlobStatus::Ok) return AccountStatus::Corrupt;
        const bool parsed = auth::parseAccounts(plain, out);
        dcu::secureZero(plain);
        return parsed ? AccountStatus::Ok : AccountStatus::NoLogin;
    }
    // No encrypted file: the plain-text copy DiiscordU writes only when the user opted in, or the old accounts.json.
    if (parsePlainFile(src.tokenDir + "/auth.json", out)) return AccountStatus::Ok;
    if (parsePlainFile(src.legacyAccounts, out)) return AccountStatus::Ok;
    return AccountStatus::NoLogin;
}

int pickAccount(const auth::Accounts& a, const std::string& preferredName) {
    if (a.list.empty()) return -1;
    if (!preferredName.empty())
        for (size_t i = 0; i < a.list.size(); i++)
            if (a.list[i].name == preferredName) return (int)i;
    if (a.last >= 0 && a.last < (int)a.list.size()) return a.last;
    return 0;
}

const char* describe(AccountStatus s) {
    switch (s) {
        case AccountStatus::Ok: return "Signed in";
        case AccountStatus::NoLogin: return "Open DiiscordU once and sign in";
        case AccountStatus::NoKey: return "Can't read the console key (Mocha)";
        case AccountStatus::Corrupt: return "DiiscordU's login can't be decrypted";
    }
    return "";
}

std::string redact(const std::string& text, const std::string& token) {
    std::string s = text;
    if (token.size() >= 8)
        for (size_t at = s.find(token); at != std::string::npos; at = s.find(token, at + 3)) s.replace(at, token.size(), "***");
    for (const char* key : {"Authorization: ", "token=", "\"token\":\""}) {
        const std::string k = key;
        for (size_t at = s.find(k); at != std::string::npos; at = s.find(k, at + k.size() + 3)) {
            size_t end = at + k.size();
            while (end < s.size() && s[end] != '&' && s[end] != ' ' && s[end] != '"' && s[end] != '\n') end++;
            s.replace(at + k.size(), end - (at + k.size()), "***");
        }
    }
    return s;
}

} // namespace dv
