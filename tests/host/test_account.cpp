// Host tests for dv_account: reads what DiiscordU saved, read-only, and refuses when the console key is unusable.
#include <sys/stat.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

#include "../../voice-plugin/src/dv_account.h"
#include "check.h"

static int rnd(void*, unsigned char* out, size_t n) { static std::mt19937 g(7); for (size_t i = 0; i < n; i++) out[i] = (unsigned char)g(); return 0; }
static auth::OtpReader otpOf(unsigned char fill, bool ok = true) {
    return [=](uint8_t* out) { for (size_t i = 0; i < auth::kOtpBytes; i++) out[i] = (uint8_t)(fill + i); return ok; };
}
static void put(const std::string& p, const void* d, size_t n) { std::ofstream f(p, std::ios::binary); f.write((const char*)d, (std::streamsize)n); }
static std::string slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); }

int main() {
    char tmpl[] = "/tmp/dvacctXXXXXX";
    const std::string dir = mkdtemp(tmpl);

    auth::Accounts acc;
    acc.list = {{"main", "tok.main.aaaaaaaaaaaaaaaa"}, {"alt", "tok.alt.bbbbbbbbbbbbbbbbbb"}, {"third", "tok.third.cccccccccccccc"}};
    acc.last = 1;
    const std::string plain = auth::serializeAccounts(acc);

    dv::AccountSource src;
    src.tokenDir = dir;
    src.legacyAccounts = dir + "/legacy.json";

    // nothing saved yet
    { auth::Accounts out; src.readOtp = otpOf(1); CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::NoLogin); CHECK(out.list.empty()); }

    // DiiscordU's encrypted file, written with DiiscordU's own functions and this "console's" OTP
    uint8_t key[auth::kKeyBytes];
    { uint8_t otp[auth::kOtpBytes]; otpOf(1)(otp); CHECK(auth::deriveKey(otp, sizeof(otp), key)); }
    std::vector<uint8_t> blob;
    CHECK(auth::encryptBlob(key, plain, blob, rnd, nullptr));
    put(dir + "/auth.dat", blob.data(), blob.size());
    const std::string before = slurp(dir + "/auth.dat");

    { auth::Accounts out; src.readOtp = otpOf(1);
      CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::Ok);
      CHECK_EQ(out.list.size(), (size_t)3); CHECK_STR(out.list[1].token, "tok.alt.bbbbbbbbbbbbbbbbbb"); CHECK_EQ(out.last, 1);
      CHECK_EQ(dv::pickAccount(out, ""), 1);              // DiiscordU's last account
      CHECK_EQ(dv::pickAccount(out, "third"), 2);         // the user's choice in this plugin's menu
      CHECK_EQ(dv::pickAccount(out, "gone"), 1);          // an unknown name falls back
      CHECK_EQ(dv::pickAccount(auth::Accounts(), "x"), -1); }
    // another console (different OTP): cannot be decrypted
    { auth::Accounts out; src.readOtp = otpOf(9); CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::Corrupt); CHECK(out.list.empty()); }
    // the OTP cannot be read, or is blank / all ones: no key, and NO fallback
    { auth::Accounts out; src.readOtp = otpOf(1, false); CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::NoKey); }
    { auth::Accounts out; src.readOtp = [](uint8_t* o) { for (size_t i = 0; i < auth::kOtpBytes; i++) o[i] = 0; return true; }; CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::NoKey); }
    { auth::Accounts out; src.readOtp = [](uint8_t* o) { for (size_t i = 0; i < auth::kOtpBytes; i++) o[i] = 0xFF; return true; }; CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::NoKey); }
    // a tampered file
    { std::vector<uint8_t> bad = blob; bad[bad.size() - 1] ^= 1; put(dir + "/auth.dat", bad.data(), bad.size());
      auth::Accounts out; src.readOtp = otpOf(1); CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::Corrupt); CHECK(out.list.empty()); }
    // READ-ONLY: restore the good file; loading never changed, moved or removed anything
    put(dir + "/auth.dat", blob.data(), blob.size());
    { auth::Accounts out; src.readOtp = otpOf(1); dv::loadAccounts(src, out); }
    CHECK(slurp(dir + "/auth.dat") == before);

    // the plain-text opt-in file and the legacy accounts.json are read too, but never migrated or wiped
    remove((dir + "/auth.dat").c_str());
    put(dir + "/legacy.json", plain.data(), plain.size());
    { auth::Accounts out; src.readOtp = otpOf(1, false); CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::Ok); CHECK_EQ(out.list.size(), (size_t)3); }
    CHECK(slurp(dir + "/legacy.json") == plain);
    struct stat st; CHECK(stat((dir + "/auth.dat").c_str(), &st) != 0);     // no encrypted file was created
    put(dir + "/auth.json", plain.data(), plain.size());
    { auth::Accounts out; CHECK(dv::loadAccounts(src, out) == dv::AccountStatus::Ok); }

    // redact
    CHECK_STR(dv::redact("fail for tok.alt.bbbbbbbbbbbbbbbbbb here", "tok.alt.bbbbbbbbbbbbbbbbbb"), "fail for *** here");
    CHECK_STR(dv::redact("Authorization: abc.def\nnext", ""), "Authorization: ***\nnext");
    CHECK_STR(dv::redact("nothing", "tok"), "nothing");

    system(("rm -rf " + dir).c_str());
    return check::finish("test_account");
}
