// dv_account.h -- which Discord account the plugin signs in as. READ-ONLY use of DiiscordU's own saved logins.
//
// The plugin has no sign-in screen, does not store credentials and does not keep a copy of them. It reads what DiiscordU
// saved (auth/token_storage.h in DiiscordU: sd:/diiscordu/auth.dat, AES-256-GCM, key = SHA-256(salt || the console's OTP))
// with DiiscordU's own, unchanged crypto and parser (auth::deriveKey / decryptBlob / parseAccounts), and picks the
// account DiiscordU used last (or the one the user chose in this plugin's menu).
//
// What it deliberately does NOT do (DiiscordU's TokenStorage class does): migrate an old accounts.json, wipe files, or write
// anything. If the console key cannot be read, the plugin says so and stays out: it never falls back to anything weaker.
//
// SECURITY NOTE for the README: reading the OTP means this plugin holds the same key DiiscordU does. That is inherent in
// sharing the login; DiiscordU's own SECURITYADVICE.md applies unchanged (other homebrew on the same console can do the same).
#pragma once

#include <string>

#include "auth/token_storage.h"   // from DiiscordU: OtpReader, kOtpBytes, deriveKey, decryptBlob
#include "auth/token_store.h"     // from DiiscordU: auth::Accounts, parseAccounts

namespace dv {

enum class AccountStatus { Ok, NoLogin, NoKey, Corrupt };

struct AccountSource {
    std::string tokenDir;          // DiiscordU's sd:/diiscordu (auth.dat / auth.json live here)
    std::string legacyAccounts;    // an old plain accounts.json ("" = ignore)
    auth::OtpReader readOtp;       // empty = auth::consoleOtpReader() (libmocha on the console; always false on a PC)
};

// Loads the saved accounts. Never writes. On Ok `out` holds at least one account.
AccountStatus loadAccounts(const AccountSource& src, auth::Accounts& out);

// Index of the account to use: `preferredName` when one with that name exists, else DiiscordU's "last", else 0. -1 = none.
int pickAccount(const auth::Accounts& a, const std::string& preferredName);

const char* describe(AccountStatus s);   // short, user-facing

// Removes the token from text before it is logged or shown.
std::string redact(const std::string& text, const std::string& token);

} // namespace dv
