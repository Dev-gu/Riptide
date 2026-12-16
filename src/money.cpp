// Riptide - Money & Bank: your BuckMe bank balance first, cash on hand second.
//
// Both go through wallet.cpp (the game's own inventory code, build 1.0.2.1, signature-checked and guarded). The bank
// is the Bank bucket: BuckMe (the first stack, what big purchases come out of) plus any savings stack, and the game's
// bank getter, which also counts a little that sits in neither. Set Bank makes that getter read exactly the amount;
// lowering takes from BuckMe first, then savings. Cash on hand is capped at $20,000 by the game itself.
//
// Before the first change of a session the save folder is copied to Riptide\save-backups\<date-time>, so any
// change can be undone by putting a save back.
#include "kerosene.h"
#include "money.h"

#include <filesystem>

namespace money {
namespace {
namespace fs = std::filesystem;

const int64_t kBankSteps[] = {1000, 10000, 50000, 100000, 250000, 500000, 1000000, 5000000, 10000000};
const int64_t kCashSteps[] = {100, 500, 1000, 2500, 5000, 10000, 15000, 20000};
constexpr int kBankN = int(sizeof kBankSteps / sizeof *kBankSteps);
constexpr int kCashN = int(sizeof kCashSteps / sizeof *kCashSteps);
int g_bankIdx = 6;        // $1,000,000
int g_cashIdx = 7;        // $20,000
int64_t g_bankCustom = 0;  // a typed amount: the list's last entry while set
int64_t g_cashCustom = 0;
bool g_backedUp = false;
std::string g_backupText = "before 1st change";

std::string dollars(int64_t v) {
    const bool neg = v < 0;
    std::string d = std::to_string(neg ? -v : v), out;
    for (size_t i = 0; i < d.size(); ++i) {
        if (i && (d.size() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return (neg ? "-$" : "$") + out;
}

std::vector<std::string> labels(const int64_t* steps, int n, int64_t custom) {
    std::vector<std::string> v;
    for (int i = 0; i < n; ++i) v.push_back(dollars(steps[i]));
    if (custom > 0) v.push_back(dollars(custom));  // the typed amount, last
    return v;
}
int64_t chosen(const int64_t* steps, int n, int idx, int64_t custom) {
    if (custom > 0 && idx >= n) return custom;
    return steps[std::max(0, std::min(idx, n - 1))];
}

// "250000", "250,000", "$250k", "1.5m", "1b": dollars, or -1 if it isn't an amount.
int64_t parseAmount(std::string s) {
    s = util::lower(util::trim(s));
    std::string t;
    for (char c : s)
        if (c != ',' && c != '$' && c != ' ' && c != '_') t += c;
    if (t.empty()) return -1;
    double mult = 1;
    const char last = t.back();
    if (last == 'k') mult = 1e3;
    else if (last == 'm') mult = 1e6;
    else if (last == 'b') mult = 1e9;
    if (mult > 1) t.pop_back();
    if (t.empty() || t.find_first_not_of("0123456789.") != std::string::npos || std::count(t.begin(), t.end(), '.') > 1) return -1;
    const double v = atof(t.c_str()) * mult;
    if (!(v >= 1) || v > 1e12) return -1;
    return int64_t(v + 0.5);
}

// The save folders of the layer the game runs under (<data>\<title>\saves), copied whole to
// Riptide\save-backups\<stamp>\<title>. larp: LARP_DATA_DIR (its launcher sets it to Larp\data);
// darner: DARNER_HOME\data when set, else %LOCALAPPDATA%\darner\data.
bool backupSaves(std::string* where, std::string* why) {
    wchar_t buf[MAX_PATH] = {};
    fs::path data;
    if (ui::larpFamily() && GetEnvironmentVariableW(L"LARP_DATA_DIR", buf, MAX_PATH)) {
        data = fs::path(buf);
    } else if (GetEnvironmentVariableW(L"DARNER_HOME", buf, MAX_PATH)) {
        data = fs::path(buf) / L"data";
    } else {
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH)) return *why = "LOCALAPPDATA isn't set", false;
        data = fs::path(buf) / L"darner" / L"data";
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string stamp = util::fmt("%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const fs::path dest = fs::path(util::dataDir()) / L"save-backups" / util::toWide(stamp);
    std::error_code ec;
    int copied = 0;
    for (fs::directory_iterator it(data, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path saves = it->path() / L"saves";
        if (!fs::is_directory(saves, ec)) continue;
        const fs::path to = dest / it->path().filename() / L"saves";
        fs::create_directories(to, ec);
        if (!ec) fs::copy(saves, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) return *why = "copying " + util::toUtf8(saves.wstring()) + ": " + ec.message(), false;
        ++copied;
    }
    if (ec) return *why = "reading " + util::toUtf8(data.wstring()) + ": " + ec.message(), false;
    if (!copied) return *why = "no darner save folder was found", false;
    *where = stamp;  // the folder's name in Riptide\save-backups
    return true;
}

void ensureBackup() {
    if (g_backedUp) return;
    std::string where, why;
    if (backupSaves(&where, &why)) {
        g_backedUp = true;
        g_backupText = where;
        util::log("money: saves backed up to Riptide\\save-backups\\%s", where.c_str());
    } else {
        util::log("money: save backup failed: %s", why.c_str());
        util::notify("Couldn't back up your saves first (%s)", why.c_str());
    }
}

// Read for the info rows, at most once a second while they're on screen.
struct Snapshot {
    double at = -10;
    bool ok = false, cashOk = false;
    int64_t bank = 0, cash = 0, stacks[8] = {};
    int n = 0;
};
Snapshot g_snap;
const Snapshot& snap() {
    Snapshot& s = g_snap;
    const double t = util::now();
    if (t - s.at < 1.0) return s;
    s.at = t;
    int64_t all[4] = {};
    s.ok = wallet::balances(all) == wallet::Result::Ok;
    s.bank = all[1];
    s.cash = all[0];
    s.cashOk = s.ok && wallet::read(&s.cash) == wallet::Result::Ok;
    s.n = 0;
    if (s.ok && wallet::stacks(wallet::Bucket::Bank, s.stacks, 8, &s.n) != wallet::Result::Ok) s.n = 0;
    return s;
}
void invalidate() { g_snap.at = -10; }

void bankChange(bool absolute) {
    const int64_t amount = chosen(kBankSteps, kBankN, g_bankIdx, g_bankCustom);
    ensureBackup();
    int64_t all[4] = {};
    const bool raises = !absolute || (wallet::balances(all) == wallet::Result::Ok && all[1] <= amount);
    if (raises && wallet::bankCreditSupported()) {
        // Paid in through the game's own transaction, as a deposit (from Kerosene 0.12.0): it can be spent, withdrawn and
        // moved to savings. Writing the number (below) only ever lowers the balance now.
        static bool s_busy = false;
        if (s_busy) return util::notify("The bank is still booking the last one");
        s_busy = true;
        if (!jobs::post("Paying into the bank", [amount, absolute] {
                struct Done { ~Done() { s_busy = false; } } done;
                int64_t before = 0, after = 0;
                const wallet::Result r = absolute ? wallet::topUpBank(amount, &before, &after) : wallet::creditBank(amount, &before, &after);
                invalidate();
                if (r == wallet::Result::AtLimit) return util::notify("The bank is already at %s", dollars(wallet::kBuckMeCap).c_str());
                if (r != wallet::Result::Ok) return util::notify("Bank not changed: %s", wallet::text(r));
                util::notify("Bank %s -> %s", dollars(before).c_str(), dollars(after).c_str());
                if (after < (absolute ? amount : before + amount)) util::notify("That's all the bank holds for now: the game's limit grows with the story");
            }))
            s_busy = false;
        return;
    }
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after, wallet::Bucket::Bank)
                                      : wallet::add(amount, &before, &after, wallet::Bucket::Bank);
    invalidate();
    if (r == wallet::Result::Ok) {
        util::notify("Bank %s -> %s", dollars(before).c_str(), dollars(after).c_str());
        if (!absolute && after < before + amount) util::notify("The bank holds at most %s here", dollars(wallet::kBuckMeCap).c_str());
    } else if (r == wallet::Result::AtLimit) {
        util::notify("The bank is already at %s", dollars(wallet::kBuckMeCap).c_str());
    } else if (r == wallet::Result::Invalid && absolute && amount < before) {
        util::notify("Bank not changed: %s is below what the game keeps outside your accounts", dollars(amount).c_str());
    } else {
        util::notify("Bank not changed: %s", wallet::text(r));
    }
}

void cashChange(bool absolute) {
    const int64_t amount = chosen(kCashSteps, kCashN, g_cashIdx, g_cashCustom);
    ensureBackup();
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after) : wallet::add(amount, &before, &after);
    invalidate();
    if (r == wallet::Result::Ok) {
        util::notify("Cash %s -> %s (the HUD catches up at your next purchase)", dollars(before).c_str(), dollars(after).c_str());
        if (!absolute && after < before + amount) util::notify("Cash on hand tops out at %s (the game's own limit)", dollars(wallet::kWalletCap).c_str());
    } else {
        util::notify("Cash not changed: %s", wallet::text(r));
    }
}

void typeAmount(bool bank) {
    const int64_t cap = bank ? wallet::kBuckMeCap : wallet::kWalletCap;
    ui::textInput(bank ? "Bank amount (e.g. 2500000, 2.5m)" : "Cash amount, up to 20,000", "", [bank, cap](const std::string& s) {
        if (util::trim(s).empty()) return;
        int64_t v = parseAmount(s);
        if (v < 1) return util::notify("\"%s\" isn't an amount", s.c_str());
        if (v > cap) {
            util::notify("%s is the most %s can hold: using that", dollars(cap).c_str(), bank ? "the bank" : "cash on hand");
            v = cap;
        }
        if (bank) {
            g_bankCustom = v;
            g_bankIdx = kBankN;
        } else {
            g_cashCustom = v;
            g_cashIdx = kCashN;
        }
        ui::refresh();
        util::notify("%s amount: %s", bank ? "Bank" : "Cash", dollars(v).c_str());
    });
}
}  // namespace

int buildMenu() {
    const int id = ui::create("Money & Bank");
    ui::get(id).rebuild = [](ui::Menu& m) {
        std::string why;
        const bool ok = wallet::supported(&why);
        const std::string off = "Not available: " + why + ".";
        auto gate = [&m, ok] { if (!ok) m.na(); };
        m.info("Bank Balance", "Your whole bank balance as the game counts it: BuckMe plus savings (plus a little the game keeps outside both). "
               "Shops, ATMs and the BuckMe app use this. Refreshed every second.",
               [] { const Snapshot& s = snap(); return s.ok ? dollars(s.bank) : std::string("n/a"); });
        gate();
        m.info("    BuckMe (Checking)", "The account purchases come out of. Add to Bank goes here.", [] {
            const Snapshot& s = snap();
            return s.n > 0 ? dollars(s.stacks[0]) : std::string("n/a");
        });
        gate();
        m.info("    Savings", "Your savings account, if this save has one.", [] {
            const Snapshot& s = snap();
            return s.n > 1 ? dollars(s.stacks[1]) : s.n == 1 ? std::string("none") : std::string("n/a");
        });
        gate();
        m.list("Bank Amount", &g_bankIdx, labels(kBankSteps, kBankN, g_bankCustom),
               "The amount Add to Bank adds or Set Bank Balance sets. Type Bank Amount for any other figure.");
        m.action("Type Bank Amount", "Type any amount up to $10,000,000 (more breaks the game's bank app). Accepts 2500000, 2,500,000, 2.5m or 250k.", [] { typeAmount(true); });
        const char* bankTail = " The game's bank screens, ATMs and the BuckMe app show it the next time you open them. "
                               "Your saves are backed up first (see Save Backup below).";
        m.action("Add to Bank", ok ? std::string("Adds the Bank Amount to your BuckMe checking account.") + bankTail : off,
                 [] { bankChange(false); });
        gate();
        m.action("Set Bank Balance", ok ? std::string("Makes your bank balance exactly the Bank Amount. Raising adds to BuckMe; lowering takes "
                                                      "from BuckMe first, then savings.") + bankTail : off,
                 [] { bankChange(true); });
        gate();
        m.info("Cash On Hand", "The cash in your wallet, as the game counts it. Refreshed every second.",
               [] { const Snapshot& s = snap(); return s.cashOk ? dollars(s.cash) : std::string("n/a"); });
        gate();
        m.list("Cash Amount", &g_cashIdx, labels(kCashSteps, kCashN, g_cashCustom),
               "The amount Add Cash adds or Set Cash sets. GTA VI caps cash on hand at $20,000: above it shops refuse to sell.");
        m.action("Type Cash Amount", "Type any amount up to $20,000.", [] { typeAmount(false); });
        const char* cashTail = " The HUD's cash catches up at your next purchase or shop visit. Needs at least $1 on you already (the game "
                               "removes an empty wallet).";
        m.action("Add Cash", ok ? std::string("Adds the Cash Amount to your wallet, up to $20,000.") + cashTail : off, [] { cashChange(false); });
        gate();
        m.action("Set Cash", ok ? std::string("Sets your wallet to exactly the Cash Amount.") + cashTail : off, [] { cashChange(true); });
        gate();
        m.info("Save Backup", "Your darner saves are copied to Riptide\\save-backups before the first money change each session. "
               "To undo, close the game and copy a backup's saves folder back.",
               [] { return g_backupText; });
        m.action("Back Up Saves Now", "Copies your darner saves to Riptide\\save-backups right now.", [] {
            std::string where, why;
            if (backupSaves(&where, &why)) {
                g_backedUp = true;
                g_backupText = where;
                util::notify("Saves backed up to Riptide\\save-backups\\%s", where.c_str());
            } else {
                util::notify("Backup failed: %s", why.c_str());
            }
        });
    };
    return id;
}

}  // namespace money
