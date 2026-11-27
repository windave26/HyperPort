// =============================================================
// HyperPort / bugfix.cpp  --  post-port system bug fixer (standalone)
// C++20, Windows (MSVC / MinGW-w64), standalone executable bugfix.exe
//
// Entry points:
//   * HyperPort.exe / HyperPort_all.exe  -> dev option 3 launches bugfix.exe
//   * bugfix.exe [projectDir]            -> can also run on its own
//
// [Encoding: GBK + UTF-8 compatible]
//   This file is 100% ASCII. Every Chinese UI string is written as
//   L"\uXXXX" escapes; comments are ASCII English. Saving this .cpp as
//   GBK or UTF-8 produces byte-identical files and identical behaviour.
//   Console I/O uses UTF-16 (_O_U16TEXT) so CP936 and CP65001 both work.
//   build.prop / xml are edited as RAW BYTES with ASCII-only patterns,
//   preserving GBK or UTF-8 content and CRLF/LF line endings.
//
// Build:  g++ -std=c++20 -static -static-libgcc -static-libstdc++ bugfix.cpp -o bugfix.exe
//
// Layout (relative to the exe working directory):
//   ./tools/DNA/DNA_<name>/   the unpacked 6 partition dirs (the "port" project)
//   ./tools/                  Provision.apk / Nfc_st.apk / platform-tools/adb.exe
//   ./input/                  USER-PROVIDED files (odm.img, vendor.img,
//                            already-unpacked odm/ vendor/, apk files ...).
//                            Created automatically; never touched by accident.
// =============================================================

// ---- Windows SDK macro hygiene -------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef hyper
#undef hyper
#endif
#ifdef small
#undef small
#endif
#ifdef boolean
#undef boolean
#endif
#ifdef interface
#undef interface
#endif
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include <io.h>
#include <fcntl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

#ifndef _O_U16TEXT
#define _O_U16TEXT 0x20000
#endif

// ---------------------------------------------------------------- console I/O
void print(const std::wstring& s) { std::wcout << s << std::flush; }
void println(const std::wstring& s) { std::wcout << s << L'\n' << std::flush; }
void info(const std::wstring& s)  { println(L"[OK]    " + s); }
void warn(const std::wstring& s)  { println(L"[WARN]  " + s); }
void err(const std::wstring& s)   { println(L"[ERROR] " + s); }
void step(int n, const std::wstring& s) {
    println(L"\n[BUG " + std::to_wstring(n) + L"/10] " + s);
}

std::wstring readLine(const std::wstring& prompt) {
    print(prompt);
    std::wstring line;
    std::getline(std::wcin, line);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    return line;
}

std::string trimAscii(std::string s) {
    auto sp = [](unsigned char c) { return c <= ' '; };
    while (!s.empty() && sp((unsigned char)s.front())) s.erase(s.begin());
    while (!s.empty() && sp((unsigned char)s.back()))  s.pop_back();
    return s;
}
std::string lowerStr(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::wstring lowerW(std::wstring s) {
    for (wchar_t& c : s)
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return s;
}
std::string wideToUtf8(const std::wstring& w) {
    // Values we convert are ASCII in this tool; keep it dependency-free.
    std::string r;
    for (wchar_t c : w) r += (char)(c < 128 ? c : '?');
    return r;
}
std::wstring acpToWide(const std::string& s) {
    std::wstring r;
    for (unsigned char c : s) r += (wchar_t)c;
    return r;
}
int parseInt(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && !(s[i] >= '0' && s[i] <= '9')) ++i;
    if (i == s.size()) return 0;
    std::string d;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') d += s[i++];
    try { long long v = std::stoll(d); return (int)(v > 9999 ? 9999 : v); }
    catch (...) { return 0; }
}
std::wstring sanitizeCode(std::wstring s) {
    std::wstring r;
    for (wchar_t c : s)
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') ||
            (c >= L'a' && c <= L'z')) r += c;
    return r;
}

// ---------------------------------------------------------------- child process
struct ExecResult { int code = -1; bool timedOut = false; std::string out; };

ExecResult execCapture(const std::wstring& app, const std::wstring& cmdLine,
                       DWORD timeoutMs = 15000,
                       const std::wstring& cwd = L"") {
    static unsigned long counter = 0;
    fs::create_directories(L"./.hp_tmp");
    const fs::path tmp = L"./.hp_tmp/cap_" +
                         std::to_wstring(++counter) + L".out";
    std::error_code ec;
    fs::remove(tmp, ec);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h = CreateFileW(tmp.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                           &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    ExecResult r;
    if (h == INVALID_HANDLE_VALUE) return r;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = h;
    si.hStdError  = h;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    if (!CreateProcessW(app.empty() ? nullptr : app.c_str(), cmd.data(),
                        nullptr, nullptr, TRUE, 0, nullptr,
                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
        CloseHandle(h);
        return r;
    }
    CloseHandle(h);
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 124);
        r.timedOut = true;
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.code = (int)code;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::ifstream f(tmp, std::ios::binary);
    r.out.assign(std::istreambuf_iterator<char>(f), {});
    fs::remove(tmp, ec);
    return r;
}

// Start an interactive helper WITHOUT waiting (used for DNA run.exe).
bool launchDetached(const fs::path& exe) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const std::wstring cwd = exe.parent_path().wstring();
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    const BOOL ok = CreateProcessW(exe.wstring().c_str(), cmd.data(),
                                   nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE,
                                   nullptr, cwd.c_str(), &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ---------------------------------------------------------------- adb helpers
std::wstring findAdb() {
    for (const auto& c : {std::wstring(L"./tools/platform-tools/adb.exe"),
                          std::wstring(L"./tools/adb.exe"),
                          std::wstring(L"./adb.exe")}) {
        std::error_code ec;
        if (fs::exists(c, ec))
            return fs::absolute(c, ec).lexically_normal().wstring();
    }
    return L"adb.exe";
}
std::string adbGetProp(const std::wstring& key) {
    const std::wstring adb = findAdb();
    const std::wstring app = (adb == L"adb.exe") ? std::wstring() : adb;
    const auto r = execCapture(app, L"\"" + adb + L"\" shell getprop " + key,
                               10000);
    return trimAscii(r.out);
}
std::string adbDumpsysDisplayId() {
    const std::wstring adb = findAdb();
    const std::wstring app = (adb == L"adb.exe") ? std::wstring() : adb;
    const auto r = execCapture(app, L"\"" + adb + L"\" shell dumpsys display",
                               15000);
    std::smatch m;
    if (std::regex_search(r.out, m,
            std::regex(R"(uniqueId='local:([0-9]+)')")))
        return m[1].str();
    if (std::regex_search(r.out, m,
            std::regex(R"(uniqueId=\"local:([0-9]+)\")")))
        return m[1].str();
    return "";
}

// ---------------------------------------------------------------- raw text files
bool readBytes(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
bool writeBytes(const fs::path& p, const std::string& s) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(s.data(), (std::streamsize)s.size());
    return (bool)f;
}
struct Line { std::string body, eol; };
std::vector<Line> splitRaw(const std::string& s) {
    std::vector<Line> v;
    size_t i = 0;
    for (;;) {
        const size_t e = s.find('\n', i);
        std::string ln = s.substr(i, (e == std::string::npos ? s.size() : e) - i);
        bool cr = !ln.empty() && ln.back() == '\r';
        if (cr) ln.pop_back();
        if (e == std::string::npos) {
            if (!ln.empty() || !v.empty()) v.push_back({ln, ""});
            break;
        }
        v.push_back({ln, cr ? "\r\n" : "\n"});
        i = e + 1;
    }
    return v;
}
void lpush(std::vector<Line>& v, const std::string& body,
           const std::string& eol = "\n") {
    if (!v.empty() && v.back().eol.empty()) v.back().eol = eol;
    v.push_back({body, eol});
}
std::string joinRaw(const std::vector<Line>& v, const std::string& mainEol) {
    std::string s;
    for (const auto& l : v) s += l.body + (l.eol.empty() ? mainEol : l.eol);
    return s;
}

// Upsert "key=value" lines: replace an existing key, otherwise append.
// Returns number of changed / appended lines. Every change is printed.
int upsertProps(const fs::path& p, const std::vector<std::string>& kv) {
    std::string s;
    if (!readBytes(p, s)) { warn(L"\u65E0\u6CD5\u8BFB\u53D6\u6587\u4EF6\uFF1A" + p.wstring()); return -1; }
    auto lines = splitRaw(s);
    const std::string eol = (s.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    int changed = 0;
    for (const std::string& one : kv) {
        const size_t eq = one.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trimAscii(one.substr(0, eq));
        const std::string val = trimAscii(one.substr(eq + 1));
        bool hit = false;
        for (auto& l : lines) {
            const std::string t = trimAscii(l.body);
            if (t.empty() || t[0] == '#' || t[0] == '!') continue;
            const size_t le = t.find('=');
            if (le == std::string::npos) continue;
            if (trimAscii(t.substr(0, le)) != key) continue;
            const std::string old = trimAscii(t.substr(le + 1));
            l.body = key + "=" + val;
            println(L"  \u4FEE\u6539 " + acpToWide(key) + L"\uFF1A" +
                    acpToWide(old) + L" -> " + acpToWide(val));
            ++changed;
            hit = true;
            break;
        }
        if (!hit) {
            if (!lines.empty() && !lines.back().eol.empty() &&
                !lines.back().body.empty()) {
                // keep a trailing empty line separator from the original file
            }
            lines.push_back({key + "=" + val, eol});
            println(L"  \u8FFD\u52A0 " + acpToWide(one));
            ++changed;
        }
    }
    if (writeBytes(p, joinRaw(lines, eol))) {
        info(L"\u5DF2\u4FDD\u5B58\uFF1A" + p.wstring() + L"\uFF08\u6539\u52A8 " +
             std::to_wstring(changed) + L" \u5904\uFF09");
        return changed;
    }
    err(L"\u4FDD\u5B58\u5931\u8D25\uFF1A" + p.wstring());
    return -1;
}

// Upsert only keys that ALREADY exist in a file (bug 7 density).
int replaceExistingProps(const fs::path& p,
                         const std::vector<std::string>& keys,
                         const std::string& val) {
    std::string s;
    if (!readBytes(p, s)) return 0;
    auto lines = splitRaw(s);
    const std::string eol = (s.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    int changed = 0;
    for (auto& l : lines) {
        const std::string t = trimAscii(l.body);
        if (t.empty() || t[0] == '#' || t[0] == '!') continue;
        const size_t le = t.find('=');
        if (le == std::string::npos) continue;
        const std::string key = trimAscii(t.substr(0, le));
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) continue;
        const std::string old = trimAscii(t.substr(le + 1));
        if (old == val) continue;
        l.body = key + "=" + val;
        println(L"  \u4FEE\u6539 " + acpToWide(key) + L"\uFF1A" +
                acpToWide(old) + L" -> " + acpToWide(val));
        ++changed;
    }
    if (changed > 0 && writeBytes(p, joinRaw(lines, eol)))
        info(L"\u5DF2\u4FDD\u5B58\uFF1A" + p.wstring() + L"\uFF08\u6539\u52A8 " +
             std::to_wstring(changed) + L" \u5904\uFF09");
    return changed;
}

// ---------------------------------------------------------------- fs helpers
bool isIoName(const std::wstring& n) {
    const std::wstring l = lowerW(n);
    return l == L"dna_input" || l == L"dna_output" || l == L"dna_out" ||
           l == L"input" || l == L"output" || l == L"out";
}
std::vector<fs::path> walk(const fs::path& root, int maxDepth = 8) {
    std::vector<fs::path> v;
    std::error_code ec;
    if (!fs::exists(root, ec)) return v;
    std::function<void(const fs::path&, int)> rec = [&](const fs::path& d, int dep) {
        if (dep > maxDepth) return;
        std::error_code e;
        for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, e), end;
             it != end; it.increment(e)) {
            if (e) { e.clear(); continue; }
            const fs::path p = it->path();
            v.push_back(p);
            if (fs::is_directory(p, e) && !isIoName(p.filename().wstring()))
                rec(p, dep + 1);
            e.clear();
        }
    };
    rec(root, 0);
    return v;
}
std::vector<fs::path> findNamesCI(const fs::path& root, const std::wstring& name) {
    std::vector<fs::path> v;
    const std::wstring want = lowerW(name);
    for (const auto& p : walk(root))
        if (lowerW(p.filename().wstring()) == want) v.push_back(p);
    return v;
}
fs::path findProp(const fs::path& root) {
    for (const auto& rel : {L"etc/build.prop", L"build.prop",
                           L"system/build.prop", L"system/etc/build.prop"}) {
        const fs::path c = root / rel;
        std::error_code ec;
        if (fs::is_regular_file(c, ec)) return c;
    }
    for (const auto& p : walk(root)) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec) &&
            lowerW(p.filename().wstring()) == L"build.prop") return p;
    }
    return {};
}
std::vector<fs::path> allProps(const fs::path& root) {
    std::vector<fs::path> v;
    for (const auto& p : walk(root)) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec) &&
            lowerW(p.filename().wstring()) == L"build.prop") v.push_back(p);
    }
    return v;
}
bool removePath(const fs::path& p, const std::wstring& why) {
    std::error_code ec;
    const bool wasDir = fs::is_directory(p, ec);
    const auto n = fs::remove_all(p, ec);
    if (ec || n == 0) {
        warn(L"\u5220\u9664\u5931\u8D25\u6216\u4E0D\u5B58\u5728\uFF1A" + p.wstring());
        return false;
    }
    info(std::wstring(L"\u5DF2\u5220\u9664") + (wasDir ? L"\u6587\u4EF6\u5939" : L"\u6587\u4EF6") + std::wstring(L"\uFF1A") +
         p.wstring() + L"\uFF08" + why + L"\uFF0C\u5171 " +
         std::to_wstring(n) + L" \u9879\uFF09");
    return true;
}
size_t mergeDir(const fs::path& src, const fs::path& dst,
                size_t& added, size_t& overwritten) {
    added = overwritten = 0;
    std::error_code ec;
    if (!fs::is_directory(src, ec) || !fs::exists(src, ec)) return 0;
    std::function<void(const fs::path&, const fs::path&)> rec =
        [&](const fs::path& s, const fs::path& d) {
        fs::create_directories(d, ec);
        ec.clear();
        for (fs::directory_iterator it(s, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            const fs::path from = it->path();
            const fs::path to = d / from.filename();
            if (fs::is_directory(from, ec)) { rec(from, to); ec.clear(); continue; }
            const bool existed = fs::exists(to, ec);
            ec.clear();
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                if (existed) ++overwritten; else ++added;
                println(L"    + " + to.wstring() +
                        (existed ? L"\uFF08\u8986\u76D6\uFF09" : L"\uFF08\u65B0\u589E\uFF09"));
            } else ec.clear();
        }
    };
    rec(src, dst);
    return added + overwritten;
}
bool copyFileSmart(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    ec.clear();
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) { warn(L"\u590D\u5236\u5931\u8D25\uFF1A" + from.wstring()); return false; }
    info(L"\u5DF2\u590D\u5236\uFF1A" + from.wstring() + L" -> " + to.wstring());
    return true;
}

// ---------------------------------------------------------------- input/ assist
fs::path inputDir() {
    std::error_code ec;
    fs::create_directories(L"./input", ec);
    return fs::absolute(L"./input", ec).lexically_normal();
}
std::vector<fs::path> inputEntries() {
    std::vector<fs::path> v;
    std::error_code ec;
    for (fs::directory_iterator it(L"./input", fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        v.push_back(it->path());
    }
    return v;
}

enum class Assist { Retry = 0, ManualDone = 1, Skip = 2 };
Assist g_lastAssist = Assist::Skip;   // lets applyFix() retry after new input files

// Global rule from the bug list: "every situation of a bug not found ->
// ask the user, let them do it manually; user-provided files all go to the
// input/ folder next to the program (create it if missing)".
Assist assist(int bugNo, const std::vector<std::wstring>& need,
              const std::wstring& hint) {
    const fs::path in = inputDir();
    println(L"\n  ------------------------------------------------------------");
    warn(L"\u7B2C " + std::to_wstring(bugNo) +
         L" \u9879\uFF1A\u6240\u6709\u81EA\u52A8\u80FD\u627E\u5230\u7684\u60C5\u51B5\u90FD\u627E\u4E0D\u5230\uFF0C\u8F6C\u4E3A\u624B\u52A8\u534F\u52A9");
    info(L"\u7528\u6237\u63D0\u4F9B\u7684\u6587\u4EF6\u7EDF\u4E00\u653E\u5230\u4E0E\u7A0B\u5E8F\u540C\u7EA7\u7684 input \u76EE\u5F55\uFF1A" + in.wstring());
    println(L"  \u9700\u8981\u4F60\u63D0\u4F9B / \u624B\u52A8\u653E\u7F6E\u7684\u5185\u5BB9\uFF1A");
    for (const auto& x : need) println(L"    - " + x);
    if (!hint.empty()) println(L"  \u64CD\u4F5C\u63D0\u793A\uFF1A" + hint);
    const auto before = inputEntries();
    std::map<fs::path, fs::file_time_type> beforeTimes;
    for (const auto& p : before) {
        std::error_code te;
        beforeTimes[p] = fs::last_write_time(p, te);
    }
    println(L"  \u5F53\u524D input \u76EE\u5F55\u5185\u5BB9\uFF1A");
    if (before.empty()) println(L"    \uFF08\u7A7A\uFF09");
    for (const auto& p : before) println(L"    + " + p.filename().wstring());
    // Optional grace period: gives the user (or a scripted test feeder) time
    // to actually place the file before we snapshot input/ again.
    if (const char* w = std::getenv("HP_BUGFIX_ASSIST_WAIT_MS")) {
        const int ms = parseInt(w);
        if (ms > 0 && ms <= 60000) {
            println(L"  \uFF08\u7559\u51FA\u653E\u7F6E\u6587\u4EF6\u7684\u65F6\u95F4\uFF1A" + std::to_wstring(ms) +
                    L" ms\uFF09");
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        }
    }
    const std::wstring a = readLine(
        L"\u653E\u597D\u6587\u4EF6\u540E\u6309\u56DE\u8F66\u91CD\u8BD5\uFF1B\u8F93\u5165 y \u8868\u793A\u5DF2\u624B\u52A8\u5904\u7406\u5B8C\u8FD9\u4E2A bug\uFF1B\u8F93\u5165 n \u8FD4\u56DE\u83DC\u5355\uFF1A");
    const std::string s = trimAscii(std::string(a.begin(), a.end()));
    if (!s.empty() && (s[0] == 'y' || s[0] == 'Y')) {
        info(L"\u5DF2\u6309\u4F60\u7684\u786E\u8BA4\uFF0C\u628A\u7B2C " + std::to_wstring(bugNo) +
             L" \u9879\u8BB0\u4E3A\u624B\u52A8\u5904\u7406\u5B8C\u6210");
        return g_lastAssist = Assist::ManualDone;
    }
    if (!s.empty() && (s[0] == 'n' || s[0] == 'N'))
        return g_lastAssist = Assist::Skip;
    const auto after = inputEntries();
    bool changed = (after.size() != before.size());
    for (const auto& p : after) {
        if (std::find(before.begin(), before.end(), p) == before.end()) {
            println(L"  \u68C0\u6D4B\u5230\u65B0\u653E\u5165\uFF1A" + p.filename().wstring());
            changed = true;
        } else {
            std::error_code te;
            auto it = beforeTimes.find(p);
            if (it != beforeTimes.end() &&
                fs::last_write_time(p, te) != it->second) {
                println(L"  \u68C0\u6D4B\u5230\u5185\u5BB9\u66F4\u65B0\uFF1A" + p.filename().wstring());
                changed = true;
            }
        }
    }
    if (changed) {
        info(L"input \u76EE\u5F55\u51FA\u73B0\u65B0\u6587\u4EF6\uFF0C\u81EA\u52A8\u91CD\u8BD5\u672C\u9879\u4FEE\u590D");
        return g_lastAssist = Assist::Retry;
    }
    warn(L"input \u76EE\u5F55\u6CA1\u6709\u65B0\u6587\u4EF6\uFF0C\u672C\u8F6E\u4E0D\u6807\u8BB0\u5B8C\u6210\uFF1B\u53EF\u4E0B\u8F6E\u518D\u9009\u6216\u628A\u6587\u4EF6\u653E\u597D\u540E\u91CD\u8BD5");
    return g_lastAssist = Assist::Skip;
}

// ---------------------------------------------------------------- user partitions
// bug 3 / 8 / 10 need the USER DEVICE's odm / vendor, NOT the port project's.
// Accept an already-unpacked <input>/<name>/build.prop, or <input>/<name>.img
// which is sent to DNA's run.exe for unpacking (user operates the DNA window).
//
// B3: ONE global DNA session per bugfix.exe process.
//   * baseline = DNA_* project names that existed BEFORE the first launch;
//     only projects that appear AFTER the launch may be accepted, so a stale
//     build.prop inside an old DNA_* project is never mistaken for a fresh
//     unpack result.
//   * launched  = run.exe has already been started. A retried fix (or a
//     second partition such as vendor after odm) reuses the SAME console
//     instead of spawning another run.exe window.
struct DnaSession {
    bool launched = false;
    std::set<std::wstring> baseline;
};
static DnaSession g_dna;

std::set<std::wstring> existingDnaProjects(const fs::path& root) {
    std::set<std::wstring> v;
    std::error_code ec;
    for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path p = it->path();
        const std::wstring fn = p.filename().wstring();
        const bool isDir = fs::is_directory(p, ec);
        ec.clear();
        if (isDir && fn.rfind(L"DNA_", 0) == 0 && !isIoName(fn) &&
            fn.find(L"_legacy_") == std::wstring::npos)
            v.insert(fn);
    }
    return v;
}

int dnaPollSeconds() {
    if (const char* e = std::getenv("HP_BUGFIX_DNA_POLL_SEC")) {
        const int v = parseInt(e);
        if (v >= 1 && v <= 300) return v;   // default stays 30 s
    }
    return 30;
}

fs::path resolveUserPart(const std::wstring& name) {
    const fs::path in = inputDir();
    const fs::path dir = in / name;
    const fs::path prop = dir / L"build.prop";
    std::error_code ec;
    if (fs::is_regular_file(prop, ec)) {
        info(L"\u4F7F\u7528\u5DF2\u89E3\u538B\u7684" + name + L"\uFF1A" + prop.wstring());
        return prop;
    }
    for (const auto& p : walk(dir))
        if (lowerW(p.filename().wstring()) == L"build.prop" &&
            fs::is_regular_file(p, ec)) {
            info(L"\u4F7F\u7528\u5DF2\u89E3\u538B\u7684" + name + L"\uFF1A" + p.wstring());
            return p;
        }
    const fs::path img = in / (name + L".img");
    if (fs::is_regular_file(img, ec)) {
        info(L"\u68C0\u6D4B\u5230\u7528\u6237\u63D0\u4F9B\u7684 " + img.wstring() +
             L"\uFF1B\u6309\u65B9\u6848\u8981\u6C42\u8C03\u7528 DNA \u89E3\u5305\uFF08run.exe\uFF09\u7684\u955C\u50CF");
        const fs::path run = fs::absolute(L"./tools/DNA/run.exe", ec)
                                 .lexically_normal();
        ec.clear();
        if (!fs::exists(run, ec)) {
            warn(L"\u672A\u627E\u5230 tools/DNA/run.exe\uFF0C\u8BF7\u81EA\u884C\u7528 DNA \u89E3\u5305\u540E\u628A\u76EE\u5F55\u653E\u8FDB input");
            return {};
        }
        if (!g_dna.launched) {
            g_dna.baseline = existingDnaProjects(run.parent_path());
            info(L"\u542F\u52A8 DNA\uFF1A" + run.wstring());
            println(L"  \u8BF7\u5728 DNA \u7A97\u53E3\u8F93\u5165 0 \u65B0\u5EFA\u5DE5\u7A0B\uFF08\u540D\u5B57\u968F\u610F\uFF09\uFF0C\u628A " +
                    img.filename().wstring() +
                    L" \u653E\u8FDB DNA_input\uFF0C\u518D\u8F93\u5165 4 \u89E3\u5305 img\uFF1B\u672C\u7A0B\u5E8F\u53EA\u8BA4\u542F\u52A8\u540E\u65B0\u5EFA\u7684 DNA_* \u5DE5\u7A0B");
            if (!launchDetached(run)) {
                warn(L"run.exe \u542F\u52A8\u5931\u8D25\uFF0C\u8BF7\u81EA\u884C\u7528 DNA \u89E3\u5305\u540E\u628A\u76EE\u5F55\u653E\u8FDB input");
                return {};
            }
            g_dna.launched = true;
            println(L"  \u542F\u52A8\u524D\u5DF2\u5B58\u5728\u7684 DNA \u5DE5\u7A0B\u5171 " +
                    std::to_wstring(g_dna.baseline.size()) +
                    L" \u4E2A\uFF0C\u5747\u4E0D\u4F1A\u88AB\u5F53\u6210\u672C\u6B21\u89E3\u5305\u7ED3\u679C");
        } else {
            info(L"\u6CBF\u7528\u672C\u7A0B\u5E8F\u5DF2\u542F\u52A8\u7684 DNA \u7A97\u53E3\uFF08\u4E0D\u91CD\u590D\u8FD0\u884C run.exe\uFF09\uFF1Bodm / vendor \u90FD\u8BF7\u5728\u540C\u4E00\u4E2A\u7A97\u53E3\u89E3\u5305");
        }
        const fs::path dnaRoot = run.parent_path();
        const int ticks = dnaPollSeconds();
        for (int i = 0; i < ticks; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const auto cur = existingDnaProjects(dnaRoot);
            std::vector<fs::path> fresh;
            for (const auto& fn : cur)
                if (!g_dna.baseline.count(fn)) fresh.push_back(dnaRoot / fn);
            for (const auto& p : fresh) {
                const fs::path q = findProp(p / name);
                if (!q.empty()) {
                    info(L"DNA \u89E3\u5305\u5B8C\u6210\uFF08\u65B0\u5DE5\u7A0B " + p.filename().wstring() +
                         L"\uFF09\uFF0C\u8BFB\u5230" + name + L"\uFF1A" + q.wstring());
                    return q;
                }
            }
        }
        warn(L"\u7B49\u5F85 DNA \u89E3\u5305\u8D85\u65F6\uFF1B\u672C\u6B21\u53EA\u8BA4\u542F\u52A8\u540E\u65B0\u5EFA\u7684 DNA_* \u5DE5\u7A0B\uFF0C\u672A\u628A\u65E7\u5DE5\u7A0B\u7684 build.prop \u5F53\u4F5C\u7ED3\u679C\uFF1B\u4E5F\u53EF\u76F4\u63A5\u628A\u89E3\u538B\u597D\u7684 " +
             name + L" \u76EE\u5F55\u653E\u8FDB input \u540E\u91CD\u8BD5");
    }
    return {};
}

fs::path toolsFile(const std::vector<std::wstring>& names) {
    for (const auto& base : {fs::path(L"./tools"), inputDir()}) {
        std::error_code ec;
        for (fs::directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            const std::wstring fn = lowerW(it->path().filename().wstring());
            for (const auto& n : names)
                if (fn == lowerW(n)) return it->path();
        }
    }
    return {};
}

// ---------------------------------------------------------------- project dir
fs::path resolveProject(const std::vector<std::wstring>& args) {
    if (const char* e = std::getenv("HP_BUGFIX_PROJ")) {
        fs::path p(e);
        std::error_code ec;
        if (fs::is_directory(p, ec)) return fs::absolute(p, ec).lexically_normal();
    }
    for (const auto& a : args) {
        fs::path p(a);
        std::error_code ec;
        if (fs::is_directory(p, ec) && a != L"--fresh")
            return fs::absolute(p, ec).lexically_normal();
    }
    const fs::path dnaRoot = L"./tools/DNA";
    std::vector<fs::path> projs;
    std::error_code ec;
    for (fs::directory_iterator it(dnaRoot, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path p = it->path();
        const std::wstring fn = p.filename().wstring();
        if (fs::is_directory(p, ec) && fn.rfind(L"DNA_", 0) == 0 &&
            !isIoName(fn) && fn.find(L"_legacy_") == std::wstring::npos)
            projs.push_back(p);
    }
    std::sort(projs.begin(), projs.end(), [](const fs::path& a, const fs::path& b) {
        std::error_code ea, eb;
        return fs::last_write_time(a, ea) > fs::last_write_time(b, eb);
    });
    if (projs.size() == 1) {
        info(L"\u81EA\u52A8\u8BC6\u522B\u5230\u552F\u4E00\u5DE5\u7A0B\u76EE\u5F55\uFF1A" + projs[0].wstring());
        return fs::absolute(projs[0], ec).lexically_normal();
    }
    if (projs.size() > 1) {
        println(L"\u68C0\u6D4B\u5230\u591A\u4E2A\u5DE5\u7A0B\u76EE\u5F55\uFF0C\u8BF7\u9009\u62E9\uFF1A");
        for (size_t i = 0; i < projs.size(); ++i)
            println(L"    [" + std::to_wstring(i + 1) + L"] " + projs[i].wstring());
        const std::wstring a = readLine(L"\u8BF7\u8F93\u5165\u7F16\u53F7\uFF08\u56DE\u8F66\u9ED8\u8BA4 1\uFF09\uFF1A");
        const int n = parseInt(wideToUtf8(a));
        const size_t k = (n >= 1 && (size_t)n <= projs.size()) ? (size_t)n - 1 : 0;
        return fs::absolute(projs[k], ec).lexically_normal();
    }
    warn(L"\u672A\u53D1\u73B0 tools/DNA/DNA_* \u5DE5\u7A0B\u76EE\u5F55");
    const std::wstring a = readLine(
        L"\u8BF7\u8F93\u5165\u89E3\u5305\u540E\u7684\u5DE5\u7A0B\u76EE\u5F55\u8DEF\u5F84\uFF08\u56DE\u8F66\u5219\u7528\u5F53\u524D\u76EE\u5F55\uFF09\uFF1A");
    if (!a.empty()) {
        fs::path p(a);
        if (fs::is_directory(p, ec)) return fs::absolute(p, ec).lexically_normal();
        warn(L"\u8DEF\u5F84\u65E0\u6548\uFF0C\u6539\u7528\u5F53\u524D\u76EE\u5F55\uFF1A");
    }
    return fs::absolute(fs::current_path(ec), ec).lexically_normal();
}

// ---------------------------------------------------------------- fix state
const fs::path kStateFile = L"./.hp_bugfix";
struct FixState { bool done[11] = {}; int count() const {
    int n = 0; for (int i = 1; i <= 10; ++i) if (done[i]) ++n; return n;
} };
FixState loadState() {
    FixState st;
    std::ifstream f(kStateFile);
    if (!f) return st;
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("done=", 0) != 0) continue;
        std::istringstream is(line.substr(5));
        std::string x;
        while (std::getline(is, x, ',')) {
            const int n = parseInt(x);
            if (n >= 1 && n <= 10) st.done[n] = true;
        }
    }
    return st;
}
void saveState(const FixState& st) {
    std::ofstream f(kStateFile, std::ios::binary | std::ios::trunc);
    if (!f) return;
    f << "done=";
    bool first = true;
    for (int i = 1; i <= 10; ++i) if (st.done[i]) {
        if (!first) f << ",";
        f << i; first = false;
    }
    f << "\n";
}
void clearState() { std::error_code ec; fs::remove(kStateFile, ec); }

// ---------------------------------------------------------------- property tables
static const char* kDesktopProps[] = {
    "ro.miui.region=cn",
    "ro.miui.product.home=com.miui.home",
    "ro.apex.updatable=true"
};
static const char* kOdmProps[] = {
    "ro.product.odm.brand=Xiaomi",
    "ro.product.odm.device=%CODE%",
    "ro.product.odm.manufacturer=Xiaomi",
    "ro.product.odm.marketname=%NAME%",
    "ro.product.odm.name=%CODE%",
    "ro.product.brand_for_attestation=Xiaomi",
    "ro.product.name_for_attestation=%CODE%",
    "ro.product.device_for_attestation=%CODE%",
    "ro.product.manufacturer_for_attestation=Xiaomi",
    "ro.odm.build.version.incremental=%INC%",
    "ro.product.manufacturer=Xiaomi",
    "ro.product.brand=Xiaomi",
    "ro.product.model=%MODEL%",
    "ro.product.name=%CODE%"
};
static const char* kNfc1[] = {
    "ro.vendor.nfc.repair=1",
    "ro.vendor.nfc.wallet_fusion=1",
    "ro.vendor.nfc.secure_display_optim=1",
    "ro.vendor.nfc.mitouch=1",
    "ro.vendor.nfc.phonecase=1"
};
static const char* kNfc2[] = {
    "ro.vendor.se.type=eSE,HCE,UICC",
    "ro.vendor.nfc.selectcard=1",
    "ro.vendor.nfc.repair=1",
    "ro.vendor.nfc.dispatch_optim=2",
    "ro.vendor.nfc.disable.i2c=false",
    "ro.vendor.se.info=18-1010212",
    "ro.vendor.se.chip.model=ST54L",
    "ro.vendor.nfc.wallet_fusion=1",
    "ro.vendor.nfc.secure_display_optim=1",
    "ro.vendor.nfc.debounce_field_on=1",
    "ro.vendor.nfc.field_on_debounce=800",
    "nfc.fw.is_downloading=false",
    "ro.vendor.nfc.default.conf=st54l_conf.txt",
    "ro.vendor.nfc.RF.conf.items=8",
    "ro.vendor.nfc.customRF=1",
    "ro.vendor.nfc.mitouch=1"
};
// Bug 8 plan 2: verbatim from the bug list (includes the original
// "ro.vendor.cabc.enable=fasle" spelling - kept intentionally).
static const char* kFpsProps[] = {
    "ro.vendor.touchfeature.type=183",
    "ro.vendor.audio.spatializer.support.speaker=true",
    "vendor.audio.useXiaomiSpatializer=true",
    "audio.spatializer.pose_predictor_type=2",
    "audio.spatializer.prediction_duration_ms=50",
    "persist.vendor.audio.effectimplenter=dolby",
    "persist.vendor.audio.spatializer.enable=false",
    "ro.vendor.audio.dolby.spatial.profile=dynamic",
    "ro.vendor.audio.karaoke.enable=true",
    "ro.surface_flinger.enable_frame_rate_override=false",
    "ro.vendor.colorpick_adjust=true",
    "ro.vendor.all_modes.colorpick_adjust=true",
    "ro.vendor.display.type=oled",
    "ro.vendor.xiaomi.bl.poll=true",
    "ro.vendor.histogram.enable=true",
    "ro.vendor.cabc.enable=fasle",
    "ro.vendor.bcbc.enable=true",
    "ro.vendor.fps.switch.default=true",
    "ro.vendor.display.default_fps=60",
    "ro.vendor.sre.enable=true",
    "ro.vendor.gcp.enable=1",
    "ro.vendor.localhbm.enable=true",
    "ro.vendor.video_box.version=2",
    "ro.vendor.soft_backlight.enable=true",
    "ro.vendor.hbm_backlight.enable=true",
    "ro.vendor.display.nature_mode.enable=true",
    "ro.vendor.display.ai_disp.enable=true",
    "ro.vendor.standard.video.enable=true",
    "vendor.display.use_layer_ext=0",
    "ro.vendor.display.mi_calib.enable=true",
    "ro.vendor.thermal.dimming.enable=true",
    "sys.displayfeature_hidl=false",
    "sys.displayfeature.entry.enable=true",
    "persist.vendor.dc_backlight.enable=false",
    "persist.vendor.dc_backlight.threshold=0",
    "vendor.display.enable_fb_scaling=1",
    "ro.vendor.display.touch.idle.enable=true",
    "ro.vendor.display.idle_default_fps=60",
    "ro.vendor.display.idle_default_fps.support=true",
    "ro.vendor.display.fod_monitor_default_fps=120",
    "ro.vendor.fps.switch.thermal=true",
    "vendor.display.disable_3d_adaptive_tm=0",
    "ro.vendor.display.dolbyvision.support=true",
    "ro.vendor.display.dynamic_refresh_rate=120,90,60,30:100,60,5",
    "ro.vendor.display.primary_idle_refresh_rate=60,10:528",
    "persist.vendor.disable_idle_fps=true",
    "persist.vendor.disable_idle_fps.threshold=528",
    "ro.vendor.display.ltpo.sync.tp=false",
    "vendor.display.disable_stc_dimming=1",
    "ro.vendor.display.switch_resolution.support=1",
    "ro.vendor.display.skip_idle_for_90hz=true",
    "ro.vendor.mi_sf.skip_90hz_forVrrVote=true",
    "ro.vendor.display.standard_d75_enable=true",
    "ro.vendor.display.mode_change_optimize.enable=true",
    "ro.vendor.mi_sf.ltpo.support=true",
    "sys.rhythmic_mode_default_level=50",
    "ro.vendor.display.dobly_dpu.enable=true",
    "ro.vendor.display.update_dbi_by_temperature=true",
    "ro.vendor.mi_sf.aod_mode_ddic_refresh_rate=10",
    "ro.vendor.mi_sf.enable_tp_idle_automode=true",
    "ro.vendor.mi_sf.enable_automode_for_maxfps_setting=true",
    "ro.vendor.mi_sf.supported_automode_maxfps_list=60,120",
    "ro.vendor.mi_sf.support_automode_for_normalfps=true",
    "ro.vendor.mi_sf.skip_promtionfps_for_90hz=true",
    "ro.vendor.mi_sf.set_gradient_idle_timer_ms=50000",
    "ro.vendor.mi_sf.support_gradient_idleframerate=true",
    "vendor.mi_sf.enable_second_refresh_rate_overlay=1",
    "ro.vendor.display.framework_thermal_dimming=true",
    "ro.vendor.mi_sf.support_barrage_recogn_althm=true",
    "ro.vendor.mi_sf.support_aidl_display_config=true",
    "ro.vendor.display.kernel_recoder_enable=true",
    "vendor.display.boost_cpu_layer_number_threshold=10",
    "ro.vendor.display.video_or_camera_fps.support=true",
    "ro.vendor.display.set_fps_stat_timer_ms=250",
    "debug.sf.set_idle_timer_ms=110",
    "persist.sys.miui_resolution=1080,2400,420",
    "vendor.display.disable_cwb_call=0",
    "vendor.display.reserved_writeback_config=1",
    "vendor.display.force_tonemapping=1"
};
// Bug 10: verbatim from the bug list.
static const char* kLagProps[] = {
    "ro.vendor.touchfeature.type=35",
    "ro.vendor.audio.spatializer.support.speaker=true",
    "vendor.audio.useXiaomiSpatializer=true",
    "audio.spatializer.pose_predictor_type=2",
    "audio.spatializer.prediction_duration_ms=50",
    "persist.vendor.audio.effectimplenter=dolby",
    "persist.vendor.audio.spatializer.enable=false",
    "ro.vendor.audio.dolby.spatial.profile=dynamic",
    "ro.vendor.audio.karaoke.enable=true",
    "ro.surface_flinger.enable_frame_rate_override=false",
    "ro.vendor.colorpick_adjust=true",
    "ro.vendor.all_modes.colorpick_adjust=true",
    "ro.vendor.display.type=lcd",
    "ro.vendor.xiaomi.bl.poll=true",
    "ro.vendor.histogram.enable=true",
    "ro.vendor.bcbc.enable=false",
    "ro.vendor.fps.switch.default=true",
    "ro.vendor.display.default_fps=60",
    "ro.vendor.sre.enable=true",
    "ro.vendor.gcp.enable=1",
    "ro.vendor.localhbm.enable=false",
    "ro.vendor.video_box.version=2",
    "ro.vendor.soft_backlight.enable=true",
    "ro.vendor.hbm_backlight.enable=true",
    "ro.vendor.display.nature_mode.enable=true",
    "ro.vendor.standard.video.enable=true",
    "vendor.display.use_layer_ext=0",
    "ro.vendor.display.mi_calib.enable=true",
    "ro.vendor.thermal.dimming.enable=true",
    "sys.displayfeature.entry.enable=true",
    "persist.vendor.dc_backlight.enable=false",
    "persist.vendor.dc_backlight.threshold=0",
    "ro.vendor.display.touch.idle.enable=true",
    "ro.vendor.display.fod_monitor_default_fps=120",
    "ro.vendor.fps.switch.thermal=true",
    "vendor.display.disable_3d_adaptive_tm=1",
    "ro.vendor.display.dolbyvision.support=true",
    "ro.vendor.display.dynamic_refresh_rate=120,90,60,50:100,60,5",
    "persist.vendor.disable_idle_fps.threshold=0",
    "vendor.display.disable_stc_dimming=1",
    "ro.vendor.display.standard_d75_enable=true",
    "ro.vendor.display.dobly_dpu.enable=true",
    "vendor.display.boost_cpu_layer_number_threshold=12",
    "ro.vendor.display.video_or_camera_fps.support=true",
    "ro.vendor.display.set_fps_stat_timer_ms=250",
    "debug.sf.set_idle_timer_ms=1100",
    "vendor.display.disable_cwb_call=0",
    "vendor.display.force_tonemapping=1",
    "ro.vendor.dfps.enable=false",
    "vendor.display.disable_sdr_dimming=0",
    "ro.vendor.mi_sf.gallery_p3_dolby_opt=true"
};

std::vector<std::string> table(const char* const* arr, size_t n) {
    std::vector<std::string> v;
    for (size_t i = 0; i < n; ++i) v.emplace_back(arr[i]);
    return v;
}
#define TABLE(a) table((a), sizeof(a) / sizeof((a)[0]))

std::string fillPlaceholders(std::string s, const std::string& code,
                             const std::string& name, const std::string& model,
                             const std::string& inc) {
    auto repAll = [](std::string& x, const std::string& k, const std::string& v) {
        size_t p;
        while ((p = x.find(k)) != std::string::npos) x.replace(p, k.size(), v);
    };
    repAll(s, "%CODE%", code);
    repAll(s, "%NAME%", name);
    repAll(s, "%MODEL%", model);
    repAll(s, "%INC%", inc);
    return s;
}

std::string askValue(const std::wstring& label, const std::wstring& adbKey,
                     const std::wstring& fallback) {
    std::string v;
    if (!adbKey.empty()) v = adbGetProp(adbKey);
    if (!v.empty()) {
        info(label + L"\uFF08adb \u8BFB\u5230\uFF09\uFF1A" + acpToWide(v));
        return v;
    }
    if (!fallback.empty()) {
        info(label + L"\uFF08\u4F7F\u7528\u9ED8\u8BA4\u503C\uFF09\uFF1A" + fallback);
        return wideToUtf8(fallback);
    }
    const std::wstring a = readLine(label + L"\uFF08\u672A\u8BFB\u5230\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\uFF09\uFF1A");
    return trimAscii(std::string(a.begin(), a.end()));
}

// ---- device identity helpers (same rule as port.cpp) --------------------
// OPPO / OnePlus put OP6xxxLx board codenames in ro.product.device; the real
// model code (PLQ110) is in ro.product.mod_device / ro.product.model / the
// build fingerprint. Do not write a board code into %CODE% placeholders.
bool looksBoardCode(const std::string& s) {
    if (s.size() < 6 || s.size() > 14) return false;
    if (!(s[0] == 'O' && s[1] == 'P')) return false;
    bool digit = false, hasL = false;
    for (size_t i = 2; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (!std::isalnum(c)) return false;
        if (std::isdigit(c)) digit = true;
        if (c == 'L' || c == 'l') hasL = true;
    }
    return digit && hasL;
}
bool looksModelCode(const std::string& s) {
    if (s.size() < 5 || s.size() > 12) return false;
    bool letter = false, digit = false;
    for (const unsigned char c : s) {
        if (!std::isalnum(c)) return false;
        if (std::isalpha(c)) letter = true; else digit = true;
    }
    return letter && digit && std::isalpha((unsigned char)s[0]);
}
std::string codeFromBuildString(const std::string& s) {
    std::string cur;
    std::vector<std::string> toks;
    for (const unsigned char c : s) {
        if (std::isalnum(c)) cur += (char)c;
        else { if (!cur.empty()) toks.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) toks.push_back(cur);
    for (const auto& t : toks)
        if (looksModelCode(t) && !looksBoardCode(t)) return t;
    return {};
}
std::string autoDeviceCode() {
    static std::map<std::wstring, std::string> cache;
    auto get = [&](const std::wstring& k) -> std::string {
        auto it = cache.find(k);
        if (it != cache.end()) return it->second;
        const std::string v = adbGetProp(k);
        cache[k] = v;
        return v;
    };
    static const std::vector<std::wstring> t1 = {
        L"ro.product.mod_device", L"ro.product.model", L"ro.product.name",
        L"ro.product.vendor.device", L"ro.product.odm.device" };
    std::string board;
    for (const auto& k : t1) {
        const std::string v = get(k);
        if (v.empty()) continue;
        if (looksBoardCode(v)) { if (board.empty()) board = v; continue; }
        if (looksModelCode(v)) return v;
    }
    for (const auto& k : {std::wstring(L"ro.build.fingerprint"),
                          std::wstring(L"ro.build.display.id"),
                          std::wstring(L"ro.build.version.incremental")}) {
        const std::string c = codeFromBuildString(get(k));
        if (!c.empty()) return c;
    }
    for (const auto& k : {std::wstring(L"ro.product.device"),
                          std::wstring(L"ro.build.product")}) {
        const std::string v = get(k);
        if (v.empty()) continue;
        if (looksBoardCode(v)) {
            if (board.empty()) board = v;
            warn(L"  " + k + L" = " + acpToWide(v) +
                 L" \u662F OPPO / \u4E00\u52A0 \u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx \u4E00\u7C7B\uFF09\uFF0C\u4E0D\u662F\u673A\u578B\u4EE3\u53F7\uFF0C\u5DF2\u8DF3\u8FC7");
            continue;
        }
        if (looksModelCode(v)) return v;
    }
    if (!board.empty())
        warn(L"\u53EA\u8BC6\u522B\u5230\u677F\u7EA7\u5185\u90E8\u4EE3\u53F7 " + acpToWide(board) +
             L"\uFF1B\u8BF7\u5728 input \u653E\u597D\u6587\u4EF6\u6216\u624B\u52A8\u8F93\u5165\u673A\u578B\u4EE3\u53F7\uFF08\u5982 PLQ110\uFF09");
    return {};
}
std::string askDeviceCode(const std::wstring& label) {
    const std::string v = autoDeviceCode();
    if (!v.empty()) {
        info(label + L"\uFF08adb \u81EA\u52A8\u8BC6\u522B\u673A\u578B\u4EE3\u53F7\uFF09\uFF1A" + acpToWide(v));
        return v;
    }
    for (;;) {
        const std::wstring a = readLine(label + L"\uFF08\u672A\u81EA\u52A8\u8BC6\u522B\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\uFF0C\u5982 PLQ110\uFF09\uFF1A");
        const std::string s = trimAscii(std::string(a.begin(), a.end()));
        if (s.empty()) { warn(L"\u8F93\u5165\u4E3A\u7A7A\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165"); continue; }
        if (looksBoardCode(s)) {
            warn(L"\u8FD9\u662F OPPO / \u4E00\u52A0 \u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx\uFF09\uFF0C\u4E0D\u662F\u673A\u578B\u4EE3\u53F7\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165");
            continue;
        }
        return s;
    }
}

// ---------------------------------------------------------------- auto identity
// "--auto-identity <proj> <code>" : non-interactive version of item 3.
// It is called by port.exe after its post-port audit finds a mismatch.
// Unlike the interactive fix3 (which asks the user to put the ORIGINAL odm
// into input/), this walks the PROJECT tree and fixes vendor/odm/product/
// system/system_ext build.prop in place. No input/, no prompt, no menu.
int autoIdentityFix(const fs::path& proj, const std::wstring& wcode) {
    step(3, L"\u673A\u578B\u8BC6\u522B\u4E0D\u5BF9 / \u8BBE\u5907\u53C2\u6570\u4E0D\u5BF9\uFF08\u81EA\u52A8\u6A21\u5F0F\uFF0C\u76F4\u63A5\u5728\u5DE5\u7A0B\u76EE\u5F55\u4FEE\uFF0C\u65E0\u9700\u63D0\u4F9B vendor\uFF09");
    if (proj.empty() || wcode.empty()) {
        err(L"\u81EA\u52A8\u6A21\u5F0F\u7F3A\u5C11\u5DE5\u7A0B\u76EE\u5F55\u6216\u673A\u578B\u4EE3\u53F7");
        return 1;
    }
    const std::string code = wideToUtf8(wcode);
    std::string market;
    if (const char* e = std::getenv("HP_DEVICE_MARKETNAME")) market = trimAscii(e);
    if (market.empty()) market = adbGetProp(L"ro.product.marketname");
    if (market.empty()) market = code;

    const auto props = allProps(proj);
    info(L"\u81EA\u52A8\u5B9A\u4F4D\u5DE5\u7A0B\u5185 " + std::to_wstring(props.size()) +
         L" \u4E2A build.prop\uFF08\u542B vendor\uFF0C\u672A\u4F7F\u7528 input \u76EE\u5F55\uFF09\uFF1A");

    // Collect internal codename tokens (ossi from the original vendor,
    // missi from the Xiaomi source) from every identity value.
    std::set<std::string> tokens;
    for (const auto& p : props) {
        std::string raw;
        if (!readBytes(p, raw)) continue;
        for (const auto& l : splitRaw(raw)) {
            const size_t q = l.body.find('=');
            if (q == std::string::npos || l.body.empty() ||
                l.body[0] == '#' || l.body[0] == '!') continue;
            const std::string key = trimAscii(l.body.substr(0, q));
            const std::string val = trimAscii(l.body.substr(q + 1));
            const std::string lo = lowerStr(key);
            const bool idKey = lo.rfind("ro.product.", 0) == 0 &&
                (lo.find("model") != std::string::npos ||
                 lo.find("device") != std::string::npos ||
                 lo.find(".name") != std::string::npos ||
                 lo.find("marketname") != std::string::npos ||
                 lo.find("mod_device") != std::string::npos);
            if (!idKey) continue;
            bool ok = val.size() >= 3 && val.size() <= 12;
            for (const unsigned char c : val)
                if (!std::isalnum(c)) { ok = false; break; }
            if (!ok || lowerStr(val) == lowerStr(code)) continue;
            static const std::set<std::string> stop = {
                "xiaomi", "qualcomm", "oneplus", "oppo", "realme", "qcom",
                "android", "oplus", "user", "release", "keys" };
            if (!stop.count(lowerStr(val))) tokens.insert(val);
        }
    }
    if (!tokens.empty()) {
        std::string t;
        for (const auto& x : tokens) t += (t.empty() ? "" : ", ") + x;
        info(L"\u8BC6\u522B\u5230\u9700\u66FF\u6362\u7684\u5185\u90E8\u4EE3\u53F7\uFF1A" + acpToWide(t));
    }

    auto repl = [&](std::string s) {
        for (const auto& t : tokens) {
            const std::string lo = lowerStr(t);
            std::string out;
            size_t i = 0;
            while (i < s.size()) {
                if (i + t.size() <= s.size() &&
                    lowerStr(s.substr(i, t.size())) == lo) {
                    const bool a = i == 0 || !std::isalnum((unsigned char)s[i-1]);
                    const bool z = i + t.size() == s.size() ||
                                   !std::isalnum((unsigned char)s[i+t.size()]);
                    if (a && z) { out += code; i += t.size(); continue; }
                }
                out += s[i++];
            }
            s = out;
        }
        return s;
    };

    int files = 0, linesChanged = 0;
    for (const auto& p : props) {
        std::string raw;
        if (!readBytes(p, raw)) continue;
        const std::string mainEol =
            (raw.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
        auto lines = splitRaw(raw);
        std::set<std::string> have;
        for (const auto& l : lines) {
            const size_t q = l.body.find('=');
            if (q != std::string::npos && !l.body.empty() && l.body[0] != '#')
                have.insert(lowerStr(trimAscii(l.body.substr(0, q))));
        }
        int n = 0;
        for (auto& l : lines) {
            const size_t q = l.body.find('=');
            if (q == std::string::npos || l.body.empty() ||
                l.body[0] == '#' || l.body[0] == '!') continue;
            const std::string key = trimAscii(l.body.substr(0, q));
            const std::string val = trimAscii(l.body.substr(q + 1));
            const std::string lo = lowerStr(key);
            std::string nv = val;
            if (lo.rfind("ro.product.", 0) == 0 &&
                (lo.find("model") != std::string::npos ||
                 lo.find("device") != std::string::npos ||
                 lo.find(".name") != std::string::npos ||
                 lo.find("mod_device") != std::string::npos) &&
                lo.find("_for_attestation") == std::string::npos &&
                lo.find("cpu.abi") == std::string::npos) {
                nv = code;
            } else if (lo.rfind("ro.product.", 0) == 0 &&
                       lo.find("marketname") != std::string::npos) {
                nv = market;
            } else if (lo == "ro.product.property_source_order") {
                // Match port.cpp: the GSI's system partition must win the
                // ro.product.* resolution so the untouched vendor's ossi
                // cannot leak into Settings -> device model.
                nv = "system,system_ext,product,vendor,odm";
            } else if (lo == "ro.build.product") {
                nv = code;
            } else if (lo.find("build.fingerprint") != std::string::npos ||
                       lo.find("build.description") != std::string::npos ||
                       lo.find("build.flavor") != std::string::npos) {
                nv = repl(val);
            } else if (lo.rfind("ro.product.", 0) == 0 &&
                       lo.find("_for_attestation") != std::string::npos &&
                       (lo.find("device") != std::string::npos ||
                        lo.find("name") != std::string::npos ||
                        lo.find("model") != std::string::npos)) {
                nv = code;
            } else continue;
            if (nv == val) continue;
            l.body = key + "=" + nv;
            ++n; ++linesChanged;
        }
        // Plain keys: a GSI source may lack them, causing Settings to fall
        // back to the vendor's ossi. Add to system/product-like props only.
        const std::wstring wp = lowerW(p.wstring());
        const bool addPlain = wp.find(L"/system/") != std::wstring::npos ||
                              wp.find(L"/system_ext/") != std::wstring::npos ||
                              wp.find(L"/product/") != std::wstring::npos;
        if (addPlain) {
            static const char* plain[] = {
                "ro.product.model", "ro.product.marketname",
                "ro.product.device", "ro.product.name",
                "ro.product.mod_device" };
            for (const char* k : plain) {
                if (have.count(k)) continue;
                const std::string v = std::string(k).find("marketname") !=
                                      std::string::npos ? market : code;
                lpush(lines, std::string(k) + "=" + v, mainEol);
                ++n; ++linesChanged;
            }
            if (!have.count("ro.product.property_source_order") &&
                wp.find(L"/system/") != std::wstring::npos) {
                lpush(lines,
                      "ro.product.property_source_order=system,system_ext,product,vendor,odm",
                      mainEol);
                ++n; ++linesChanged;
            }
        }
        if (!n) continue;
        if (writeBytes(p, joinRaw(lines, mainEol))) {
            ++files;
            info(L"  \u5DF2\u4FEE " + p.wstring() + L"\uFF08" + std::to_wstring(n) +
                 L" \u884C\uFF09");
        }
    }
    info(L"\u7B2C 3 \u9879\u81EA\u52A8\u65B9\u6848\u5B8C\u6210\uFF1A" + std::to_wstring(files) +
         L" \u4E2A\u6587\u4EF6 / " + std::to_wstring(linesChanged) +
         L" \u884C\uFF0C\u76EE\u6807\u673A\u578B\u4EE3\u53F7 " + wcode);
    info(L"system \u4F18\u5148\u5DF2\u5199\u5165 system/build.prop\uFF1A\u539F\u673A vendor / odm \u91CC\u7684 ossi \u4E0D\u9700\u8981\u63D0\u4F9B\u6216\u91CD\u5237\uFF0C\u542F\u52A8\u65F6\u4F1A\u88AB\u8986\u76D6");
    info(L"\u91CD\u65B0\u6253\u5305\u5E76 DSU \u5B89\u88C5 / \u5237\u5165\u540E\uFF0C\u8BBE\u7F6E\u9875\u8BBE\u5907\u578B\u53F7\u624D\u4F1A\u53D8\u6210 " + wcode);
    return 0;
}

// ============================================================ fix3: one pack,
// many devices. Ask the operator for the target device identity (exactly the
// 14 lines of kOdmProps), then write the equivalent keys into EVERY build.prop
// of the project plus the system-first property order, the same way port.exe
// does during the port. No original odm.img is needed and the same unpacked
// pack can be re-targeted by running item 3 again.
struct BfIdentity {
    std::string code, market, model, inc, brand, manu;
    // Build identity of the TARGET phone (ColorOS on the OnePlus), NOT the
    // HyperOS / MIUI source package. Read from adb before flashing / DSU.
    std::string bid, display, desc, fp;
};
static const fs::path kBfIdentFile = L"./.hp_bugfix_identity";

static BfIdentity bfLoadIdentity() {
    BfIdentity p;
    std::ifstream f(kBfIdentFile);
    std::string ln;
    while (std::getline(f, ln)) {
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) ln.pop_back();
        const size_t q = ln.find('=');
        if (q == std::string::npos) continue;
        const std::string k = ln.substr(0, q), v = ln.substr(q + 1);
        if      (k == "code")   p.code   = v;
        else if (k == "market") p.market = v;
        else if (k == "model")  p.model  = v;
        else if (k == "inc")    p.inc    = v;
        else if (k == "brand")  p.brand  = v;
        else if (k == "manu")   p.manu   = v;
        else if (k == "bid")    p.bid    = v;
        else if (k == "display")p.display= v;
        else if (k == "desc")   p.desc   = v;
        else if (k == "fp")     p.fp     = v;
    }
    return p;
}
static void bfSaveIdentity(const BfIdentity& p) {
    const std::string s = "code=" + p.code + "\nmarket=" + p.market +
        "\nmodel=" + p.model + "\ninc=" + p.inc + "\nbrand=" + p.brand +
        "\nmanu=" + p.manu + "\n" +
        "bid=" + p.bid + "\ndisplay=" + p.display + "\n" +
        "desc=" + p.desc + "\nfp=" + p.fp + "\n";
    writeBytes(kBfIdentFile, s);
}
static std::string bfAsk(const std::wstring& label, const std::string& cur,
                         const std::string& fallback) {
    const std::string def = cur.empty() ? fallback : cur;
    const std::wstring hint = def.empty()
        ? std::wstring(L"\uFF08\u56DE\u8F66 = \u4E0D\u5199\u5165 / \u7559\u7A7A\uFF09")
        : (L"\uFF08\u56DE\u8F66\u6CBF\u7528 " + acpToWide(def) + L"\uFF0C\u6216\u8F93\u5165\u65B0\u503C\uFF09");
    const std::wstring a = readLine(label + hint + L"\uFF1A");
    const std::string v = trimAscii(wideToUtf8(a));
    if (!v.empty()) return v;
    return def;
}
// Strict plain decimal, 1..40 (same convention as port.exe).
static int bfStrictInt(const std::wstring& raw) {
    std::string t = trimAscii(wideToUtf8(raw));
    if (t.empty()) return 0;
    for (char c : t) if (c < '0' || c > '9') return 0;
    if (t.size() > 9) return 0;
    const int v = std::stoi(t);
    return (v >= 1 && v <= 40) ? v : 0;
}

// The 14 lines, expanded with the operator's values.
static void bfPrint14(const BfIdentity& p) {
    const std::string brand = p.brand.empty() ? std::string("Xiaomi") : p.brand;
    const std::string manu  = p.manu.empty()  ? std::string("Xiaomi") : p.manu;
    const std::string name  = p.market.empty() ? p.code : p.market;
    const std::string model = p.model.empty()  ? p.code : p.model;
    struct R { const char* k; std::string v; };
    const std::vector<R> rows = {
        {"ro.product.odm.brand",                    brand},
        {"ro.product.odm.device",                   p.code},
        {"ro.product.odm.manufacturer",             manu},
        {"ro.product.odm.marketname",               name},
        {"ro.product.odm.name",                     p.code},
        {"ro.product.brand_for_attestation",        brand},
        {"ro.product.name_for_attestation",         p.code},
        {"ro.product.device_for_attestation",       p.code},
        {"ro.product.manufacturer_for_attestation", manu},
        {"ro.odm.build.version.incremental",        p.inc},
        {"ro.product.manufacturer",                 manu},
        {"ro.product.brand",                        brand},
        {"ro.product.model",                        model},
        {"ro.product.name",                         p.code}
    };
    println(L"  ---- 14 \u884C\u8BBE\u5907\u53C2\u6570\uFF08\u5C06\u5199\u5165\u5DE5\u7A0B\uFF09----");
    for (const auto& r : rows)
        println(std::wstring(L"    ") + acpToWide(std::string(r.k) + "=" + r.v));
    println(L"  ---- \u6784\u5EFA\u6807\u8BC6\uFF085 \u884C\uFF0C\u5FC5\u987B\u662F\u63A5\u6536\u673A\u539F\u503C\uFF0C\u4E0D\u662F\u6E90\u5305 HyperOS/MIUI \u503C\uFF09----");
    struct B { const char* k; std::string v; };
    const std::vector<B> bs = {
        {"ro.build.version.incremental", p.inc},
        {"ro.build.id",                  p.bid},
        {"ro.build.display.id",          p.display},
        {"ro.build.description",         p.desc},
        {"ro.build.fingerprint",         p.fp} };
    for (const auto& r : bs)
        println(std::wstring(L"    ") + acpToWide(std::string(r.k) + "=" +
                (r.v.empty() ? std::string("(\u672A\u63D0\u4F9B\uFF0C\u4E0D\u5199\u5165)") : r.v)));
    println(L"  \u8BFB\u53D6\u65F6\u673A\uFF1A\u5237\u5165 / DSU \u5B89\u88C5\u4E4B\u524D\u7684\u539F\u673A\uFF1B\u5DF2\u5237\u8FC7\u79FB\u690D\u5305\u5219\u8BF7\u624B\u52A8\u8F93\u5165");
}

static std::string bfLower(const std::string& s) {
    std::string r; for (char c : s) r += (char)std::tolower((unsigned char)c); return r;
}
static bool bfEnds(const std::string& s, const char* suf) {
    const size_t n = std::string(suf).size();
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}
// 0 none / 1 code / 2 market / 3 brand / 4 manu / 5 build string / 6 inc / 7 order
static int bfKind(const std::string& key) {
    const std::string k = bfLower(key);
    if (k == "ro.product.property_source_order") return 7;
    if (k == "ro.build.product" || k == "ro.product.mod_device") return 1;
    if (k.find("build.version.incremental") != std::string::npos) return 6;
    // TARGET-phone build identity: write the confirmed ColorOS value as a
    // whole string (not a token substitution). 9=b.id 10=display.id
    // 11=description 12=fingerprint; 5 remains the generic flavor fallback.
    if (k == "ro.build.id" || k.find(".build.id") != std::string::npos) return 9;
    if (k == "ro.build.display.id" ||
        k.find(".build.display.id") != std::string::npos) return 10;
    if (k == "ro.build.description" ||
        k.find(".build.description") != std::string::npos) return 11;
    if (k == "ro.build.fingerprint" ||
        k.find(".build.fingerprint") != std::string::npos) return 12;
    if (k.rfind("ro.product.", 0) == 0) {
        if (bfEnds(k, ".marketname")) return 2;
        if (k.find("_for_attestation") != std::string::npos) {
            if (k.find("brand") != std::string::npos) return 3;
            if (k.find("manufacturer") != std::string::npos) return 4;
            return 1;
        }
        if (bfEnds(k, ".brand")) return 3;
        if (bfEnds(k, ".manufacturer")) return 4;
        if (bfEnds(k, ".device") || bfEnds(k, ".name") ||
            bfEnds(k, ".model") || bfEnds(k, ".mod_device")) return 1;
        return 0;
    }
    if (k.find("build.fingerprint") != std::string::npos ||
        k.find("build.description") != std::string::npos ||
        k.find("build.flavor") != std::string::npos) return 5;
    return 0;
}
static std::vector<fs::path> bfAllProps(const fs::path& proj) {
    std::vector<fs::path> v;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(proj,
             fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        const std::wstring fn = lowerW(it->path().filename().wstring());
        if (fn != L"build.prop") continue;
        bool skip = false;
        bool firstSeg = true;
        for (const auto& seg : it->path().lexically_relative(proj)) {
            const std::wstring x = lowerW(seg.wstring());
            // vendor / odm stay on the phone and are NOT shipped with the
            // pack: port.exe's identityFix deliberately leaves them alone.
            if (firstSeg && (x == L"vendor" || x == L"odm")) { skip = true; break; }
            if (isIoName(x) || x == L"dna_input" || x == L"dna_output") { skip = true; break; }
            firstSeg = false;
        }
        if (!skip) v.push_back(it->path());
    }
    std::sort(v.begin(), v.end());
    return v;
}
static std::string bfReplaceTokens(std::string s,
        const std::set<std::string>& tokens, const std::string& code) {
    for (const auto& t : tokens) {
        const std::string lo = bfLower(t);
        std::string out; size_t i = 0;
        while (i < s.size()) {
            if (i + t.size() <= s.size() && bfLower(s.substr(i, t.size())) == lo) {
                const bool a = i == 0 || !std::isalnum((unsigned char)s[i-1]);
                const bool z = i + t.size() == s.size() ||
                               !std::isalnum((unsigned char)s[i+t.size()]);
                if (a && z) { out += code; i += t.size(); continue; }
            }
            out += s[i++];
        }
        s = out;
    }
    return s;
}
static int bfApplyIdentity(const fs::path& proj, const BfIdentity& p) {
    const auto props = bfAllProps(proj);
    if (props.empty()) {
        err(L"\u5DE5\u7A0B\u91CC\u627E\u4E0D\u5230\u4EFB\u4F55 build.prop\uFF1A\u8BF7\u5148\u7528 DNA \u89E3\u5305\u5230\u76EE\u5F55\u518D\u8DD1\u7B2C 3 \u9879");
        return 1;
    }
    info(L"\u626B\u63CF\u5DE5\u7A0B\u5185 " + std::to_wstring(props.size()) +
         L" \u4E2A build.prop");
    // Collect internal codenames (ossi / missi / old model) from identity values.
    std::set<std::string> tokens;
    for (const auto& f : props) {
        std::string raw; if (!readBytes(f, raw)) continue;
        for (const auto& l : splitRaw(raw)) {
            const size_t q = l.body.find('=');
            if (q == std::string::npos || l.body.empty() ||
                l.body[0] == '#' || l.body[0] == '!') continue;
            const std::string k = bfLower(trimAscii(l.body.substr(0, q)));
            const std::string v = trimAscii(l.body.substr(q + 1));
            if (k.rfind("ro.product.", 0) != 0) continue;
            bool ok = v.size() >= 3 && v.size() <= 12;
            for (unsigned char c : v) if (!std::isalnum(c)) { ok = false; break; }
            if (!ok || bfLower(v) == bfLower(p.code)) continue;
            static const std::set<std::string> stop = {
                "xiaomi", "qualcomm", "oneplus", "oppo", "realme", "qcom",
                "android", "oplus", "user", "release", "keys" };
            if (!stop.count(bfLower(v))) tokens.insert(v);
        }
    }
    if (!tokens.empty()) {
        std::string t;
        for (const auto& x : tokens) t += (t.empty() ? "" : ", ") + x;
        info(L"\u8BC6\u522B\u5230\u65E7\u5185\u90E8\u4EE3\u53F7\uFF1A" + acpToWide(t));
    }
    int files = 0, lines = 0;
    for (const auto& f : props) {
        std::string raw; if (!readBytes(f, raw)) continue;
        const std::string mainEol = raw.find("\r\n") != std::string::npos ? "\r\n" : "\n";
        auto ls = splitRaw(raw);
        std::set<std::string> have;
        for (const auto& l : ls) {
            const size_t q = l.body.find('=');
            if (q != std::string::npos && !l.body.empty() && l.body[0] != '#')
                have.insert(bfLower(trimAscii(l.body.substr(0, q))));
        }
        int n = 0;
        for (auto& l : ls) {
            const size_t q = l.body.find('=');
            if (q == std::string::npos || l.body.empty() ||
                l.body[0] == '#' || l.body[0] == '!') continue;
            const std::string key = trimAscii(l.body.substr(0, q));
            const std::string val = trimAscii(l.body.substr(q + 1));
            const int k = bfKind(key);
            std::string nv;
            if (k == 7) nv = "system,system_ext,product,vendor,odm";
            else if (k == 1) nv = (bfLower(key) == "ro.product.model")
                                ? (p.model.empty() ? p.code : p.model) : p.code;
            else if (k == 2) nv = p.market.empty() ? p.code : p.market;
            else if (k == 3) { if (p.brand.empty()) continue; nv = p.brand; }
            else if (k == 4) { if (p.manu.empty())  continue; nv = p.manu; }
            else if (k == 6) { if (p.inc.empty())   continue; nv = p.inc; }
            else if (k == 9) { if (p.bid.empty())   continue;
                               nv = bfReplaceTokens(p.bid, tokens, p.code); }
            else if (k == 10){ if (p.display.empty())continue;
                               nv = bfReplaceTokens(p.display, tokens, p.code); }
            else if (k == 11){ if (p.desc.empty())  continue;
                               nv = bfReplaceTokens(p.desc, tokens, p.code); }
            else if (k == 12){ if (p.fp.empty())    continue;
                               nv = bfReplaceTokens(p.fp, tokens, p.code); }
            else if (k == 5) nv = bfReplaceTokens(val, tokens, p.code);
            else continue;
            if (nv == val) continue;
            l.body = key + "=" + nv;
            ++n; ++lines;
        }
        // Make sure the 14-line equivalent exists on the system partition.
        const std::wstring wp = lowerW(f.wstring());
        const bool isSystem = wp.find(L"/system/") != std::wstring::npos;
        if (isSystem) {
            struct A { const char* k; std::string v; };
            const std::vector<A> add = {
                {"ro.product.property_source_order", "system,system_ext,product,vendor,odm"},
                {"ro.product.model",          p.model.empty()  ? p.code : p.model},
                {"ro.product.marketname",     p.market.empty() ? p.code : p.market},
                {"ro.product.device",         p.code},
                {"ro.product.name",           p.code},
                {"ro.product.mod_device",     p.code},
                {"ro.build.product",          p.code},
                {"ro.product.name_for_attestation",  p.code},
                {"ro.product.device_for_attestation",p.code},
                {"ro.product.model_for_attestation", p.model.empty() ? p.code : p.model},
                {"ro.product.brand_for_attestation", p.brand.empty()? "Xiaomi" : p.brand},
                {"ro.product.manufacturer_for_attestation", p.manu.empty()? "Xiaomi" : p.manu},
                {"ro.product.brand",          p.brand.empty() ? "Xiaomi" : p.brand},
                {"ro.product.manufacturer",   p.manu.empty()  ? "Xiaomi" : p.manu},
                {"ro.build.version.incremental", p.inc},
                {"ro.build.id",          p.bid},
                {"ro.build.display.id",  p.display},
                {"ro.build.description", p.desc},
                {"ro.build.fingerprint", p.fp},
            };
            for (const auto& a : add) {
                if (a.v.empty() || have.count(bfLower(a.k))) continue;
                lpush(ls, std::string(a.k) + "=" +
                      bfReplaceTokens(a.v, tokens, p.code), mainEol);
                ++n; ++lines;
            }
        }
        if (!n) continue;
        if (writeBytes(f, joinRaw(ls, mainEol))) {
            ++files;
            info(L"  \u5DF2\u4FEE " + f.wstring() + L"\uFF08" +
                 std::to_wstring(n) + L" \u884C\uFF09");
        }
    }
    info(L"\u7B2C 3 \u9879\u5B8C\u6210\uFF1A" + std::to_wstring(files) +
         L" \u4E2A\u6587\u4EF6 / " + std::to_wstring(lines) +
         L" \u884C\uFF0C\u76EE\u6807\u673A\u578B = " + acpToWide(p.code) +
         L"\u3002\u540C\u4E00\u4E2A\u5305\u60F3\u6362\u624B\u673A\uFF0C\u518D\u9009\u4E00\u6B21\u7B2C 3 \u9879\u8F93\u65B0\u503C\u5373\u53EF");
    return files > 0 ? 0 : 1;
}

// ============================================================ pack on exit
// Mirrors port.exe steps 16-18: clear old images, let DNA repack the edited
// folders, wait for fresh non-empty images, then either build a STORED DSU
// zip and push it, or fastboot-flash system/product only (never vendor/odm).
static std::wstring bfToolLocal(const fs::path& p) {
    std::error_code ec;
    std::wstring w = fs::absolute(p, ec).lexically_normal().wstring();
    for (wchar_t& c : w) if (c == L'\\') c = L'/';
    return L"\"" + w + L"\"";
}
static fs::path bfFindTool(const std::vector<std::wstring>& names) {
    std::error_code ec;
    for (const auto& base : {fs::path(L"./tools/platform-tools"),
                             fs::path(L"./tools"), fs::path(L".")}) {
        for (const auto& n : names) {
            const fs::path c = base / n;
            if (fs::exists(c, ec)) return fs::absolute(c, ec).lexically_normal();
            ec.clear();
        }
    }
    return {};
}
static std::vector<fs::path> bfOutDirs(const fs::path& proj) {
    std::vector<fs::path> v;
    std::set<std::wstring> seen;
    auto add = [&](const fs::path& d) {
        std::error_code ec;
        const fs::path a = fs::absolute(d, ec).lexically_normal();
        if (seen.insert(a.wstring()).second) v.push_back(a);
    };
    for (const wchar_t* n : {L"DNA_output", L"DNA_out", L"output", L"out"})
        add(proj / n);
    add(L"./output");
    return v;
}
static std::vector<fs::path> bfImgs(const std::vector<fs::path>& dirs) {
    std::vector<fs::path> v;
    std::error_code ec;
    for (const auto& d : dirs) {
        if (!fs::is_directory(d, ec)) { ec.clear(); continue; }
        for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (!it->is_regular_file(ec)) { ec.clear(); continue; }
            const std::wstring fn = lowerW(it->path().filename().wstring());
            if (fn.size() > 4 && fn.substr(fn.size() - 4) == L".img")
                v.push_back(it->path());
            ec.clear();
        }
    }
    std::sort(v.begin(), v.end());
    return v;
}
static int bfClearOldImgs(const fs::path& proj, const std::vector<fs::path>& dirs) {
    int n = 0;
    std::error_code ec;
    for (fs::directory_iterator it(proj, ec), end; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path p = it->path();
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        const std::wstring fn = lowerW(p.filename().wstring());
        if (fn.size() <= 4 || fn.substr(fn.size() - 4) != L".img") continue;
        std::error_code de;
        if (fs::remove(p, de)) {
            println(L"  \u5220\u9664\u65E7\u955C\u50CF\uFF1A" + p.wstring());
            ++n;
        }
    }
    for (const auto& p : bfImgs(dirs)) {
        std::error_code de;
        if (fs::remove(p, de)) {
            println(L"  \u5220\u9664\u65E7\u8F93\u51FA\uFF1A" + p.wstring());
            ++n;
        }
    }
    return n;
}
static std::wstring bfStem(const fs::path& p) {
    return lowerW(p.stem().wstring());
}
static std::vector<std::wstring> bfRequired(const fs::path& proj, int mode) {
    std::error_code ec;
    const bool hasExt = fs::is_directory(proj / L"system_ext", ec);
    if (mode == 3)
        return hasExt ? std::vector<std::wstring>{L"system", L"system_ext", L"product"}
                      : std::vector<std::wstring>{L"system", L"product"};
    if (hasExt)
        return {L"system", L"vendor", L"system_ext", L"product", L"odm"};
    return {L"system", L"vendor", L"product", L"odm"};
}
struct BfSig { unsigned long long size = 0; long long mtime = 0; };
static BfSig bfSigOf(const fs::path& p) {
    BfSig s{};
    std::error_code ec;
    s.size = (unsigned long long)fs::file_size(p, ec);
    if (ec) { ec.clear(); s.size = 0; }
    s.mtime = (long long)fs::last_write_time(p, ec).time_since_epoch().count();
    return s;
}
static bool bfSameSig(const BfSig& a, const BfSig& b) {
    return a.size == b.size && a.mtime == b.mtime;
}
static std::vector<fs::path> bfWaitImgs(const fs::path& proj, int mode,
                                        const std::vector<fs::path>& dirs) {
    const auto req = bfRequired(proj, mode);
    std::wstring reqText;
    for (size_t i = 0; i < req.size(); ++i)
        reqText += (i ? L", " : L"") + req[i];
    info(L"\u7B49\u5F85 DNA \u6253\u5305\uFF1A\u5FC5\u9700\u96C6 " + reqText +
         L"\uFF08" + (mode == 3 ? L"\u5BBD\u5BB9\u6A21\u5F0F" : L"\u5B8C\u6574\u6A21\u5F0F") +
         L"\uFF09\uFF1B\u8F93\u51FA\u76EE\u5F55\uFF1A");
    for (const auto& d : dirs) println(L"    " + d.wstring());
    int kTimeout = 3600;
    if (const char* e = std::getenv("HP_BUGFIX_PACK_TIMEOUT_SEC")) {
        const int v = std::atoi(e);
        if (v > 0 && v <= 7200) kTimeout = v;
    }
    std::map<std::wstring, BfSig> last;
    int stable = 0;
    for (int t = 0; t <= kTimeout; ++t) {
        const auto imgs = bfImgs(dirs);
        bool all = true;
        std::map<std::wstring, BfSig> cur;
        for (const auto& r : req) {
            fs::path hit;
            for (const auto& p : imgs)
                if (bfStem(p) == r) { hit = p; break; }
            if (hit.empty()) { all = false; continue; }
            const BfSig sg = bfSigOf(hit);
            cur[r] = sg;
            if (sg.size == 0) all = false;      // DNA creates a 0-byte placeholder first
        }
        if (all) {
            bool same = (cur.size() == last.size());
            if (same)
                for (const auto& kv : cur)
                    if (!last.count(kv.first) || !bfSameSig(last[kv.first], kv.second))
                        { same = false; break; }
            stable = same ? stable + 1 : 1;
        } else stable = 0;
        last = cur;
        const bool show = (t < 1800) ? (t % 5 == 0) : (t % 15 == 0);
        if (show || stable == 5) {
            std::wstring zero;
            for (const auto& p : imgs)
                if (bfSigOf(p).size == 0) zero += (zero.empty() ? L"" : L", ") + p.filename().wstring();
            println(L"  [\u76D1\u63A7 " + std::to_wstring(t) + L"s] \u955C\u50CF " +
                    std::to_wstring(imgs.size()) + L" \u4E2A\uFF0C\u5FC5\u9700 " +
                    std::to_wstring(cur.size()) + L"/" + std::to_wstring(req.size()) +
                    L"\uFF0C\u5927\u5C0F\u7A33\u5B9A " + std::to_wstring(stable) + L"/5" +
                    (t >= 1800 ? L"\uFF0830-60\u5206\u949F\u6BB5\uFF0C\u6BCF15\u79D2\u5237\u65B0\uFF09" : L"") +
                    (zero.empty() ? L"" : L"\uFF0C0\u5B57\u8282\uFF1A" + zero));
        }
        if (all && stable >= 5) {
            std::vector<fs::path> out;
            for (const auto& p : imgs)
                if (fs::file_size(p) > 0) out.push_back(p);
            info(L"\u6253\u5305\u5B8C\u6210\uFF1A" + std::to_wstring(out.size()) +
                 L" \u4E2A\u975E\u7A7A\u955C\u50CF\uFF08\u5DF2\u6392\u9664 0 \u5B57\u8282\u5360\u4F4D\uFF09");
            if (mode == 3)
                info(L"\u5BB9\u8BB8\u6A21\u5F0F\uFF1A\u53EF\u5173\u6389 DNA \u7A97\u53E3\uFF0Cvendor / odm \u4E0D\u518D\u7B49\u5F85");
            return out;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    err(L"\u7B49\u5F85 DNA \u6253\u5305\u8D85\u65F6 1 \u5C0F\u65F6\uFF0C\u8BF7\u786E\u8BA4 DNA \u7A97\u53E3\u662F\u5426\u5361\u4F4F\u6216\u8F93\u51FA\u76EE\u5F55\u9009\u9519");
    return {};
}

// ---- pure C++ STORED + ZIP64 writer (no PowerShell / no .NET) --------------
static unsigned long bfCrcTable[256];
static bool bfCrcReady = false;
static void bfInitCrc() {
    if (bfCrcReady) return;
    for (unsigned long i = 0; i < 256; ++i) {
        unsigned long c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        bfCrcTable[i] = c;
    }
    bfCrcReady = true;
}
static unsigned long bfCrc(const fs::path& p) {
    bfInitCrc();
    unsigned long c = 0xFFFFFFFFUL;
    std::ifstream f(p, std::ios::binary);
    char buf[1 << 16];
    while (f) {
        f.read(buf, sizeof(buf));
        for (std::streamsize i = 0, n = f.gcount(); i < n; ++i)
            c = bfCrcTable[(c ^ (unsigned char)buf[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFUL;
}
static void bw16(std::ofstream& f, unsigned v) {
    const unsigned char b[2] = {(unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF)};
    f.write((const char*)b, 2);
}
static void bw32(std::ofstream& f, unsigned long v) {
    const unsigned char b[4] = {(unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF),
        (unsigned char)((v >> 16) & 0xFF), (unsigned char)((v >> 24) & 0xFF)};
    f.write((const char*)b, 4);
}
static void bw64(std::ofstream& f, unsigned long long v) {
    for (int i = 0; i < 8; ++i) f.put((char)((unsigned char)(v >> (8 * i)) & 0xFF));
}
static bool bfZipStore(const std::vector<fs::path>& items, const fs::path& zip) {
    std::error_code ec;
    fs::create_directories(zip.parent_path(), ec);
    fs::remove(zip, ec);
    std::ofstream f(zip, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    struct E { std::string name; unsigned long long size, off; unsigned long crc; };
    std::vector<E> ents;
    for (const auto& src : items) {
        const auto sz = (unsigned long long)fs::file_size(src, ec);
        if (ec) { ec.clear(); return false; }
        const unsigned long crc = bfCrc(src);
        const unsigned long long off = (unsigned long long)f.tellp();
        const std::string name = wideToUtf8(src.filename().wstring());
        bw32(f, 0x04034B50UL); bw16(f, 45); bw16(f, 0); bw16(f, 0);
        bw16(f, 0); bw16(f, 0); bw32(f, crc);
        bw32(f, 0xFFFFFFFFUL); bw32(f, 0xFFFFFFFFUL);
        bw16(f, (unsigned)name.size()); bw16(f, 20);
        f.write(name.data(), (std::streamsize)name.size());
        bw16(f, 0x0001); bw16(f, 16); bw64(f, sz); bw64(f, sz);
        std::ifstream in(src, std::ios::binary);
        char buf[1 << 16];
        while (in) { in.read(buf, sizeof(buf));
                     const std::streamsize n = in.gcount();
                     if (n > 0) f.write(buf, n); }
        ents.push_back({name, sz, off, crc});
    }
    if (ents.empty()) return false;
    const unsigned long long cdOff = (unsigned long long)f.tellp();
    for (const auto& e : ents) {
        bw32(f, 0x02014B50UL); bw16(f, 45); bw16(f, 45); bw16(f, 0); bw16(f, 0);
        bw16(f, 0); bw16(f, 0); bw32(f, e.crc);
        bw32(f, 0xFFFFFFFFUL); bw32(f, 0xFFFFFFFFUL);
        bw16(f, (unsigned)e.name.size()); bw16(f, 28); bw16(f, 0); bw16(f, 0);
        bw16(f, 0); bw32(f, 0); bw32(f, 0xFFFFFFFFUL);
        f.write(e.name.data(), (std::streamsize)e.name.size());
        bw16(f, 0x0001); bw16(f, 24);
        bw64(f, e.size); bw64(f, e.size); bw64(f, e.off);
    }
    const unsigned long long cdSize = (unsigned long long)f.tellp() - cdOff;
    const unsigned long long z64 = (unsigned long long)f.tellp();
    bw32(f, 0x06064B50UL); bw64(f, 44ULL); bw16(f, 45); bw16(f, 45);
    bw32(f, 0); bw32(f, 0); bw64(f, ents.size()); bw64(f, ents.size());
    bw64(f, cdSize); bw64(f, cdOff);
    bw32(f, 0x07064B50UL); bw32(f, 0); bw64(f, z64); bw32(f, 1);
    bw32(f, 0x06054B50UL); bw16(f, 0); bw16(f, 0);
    bw16(f, 0xFFFF); bw16(f, 0xFFFF);
    bw32(f, 0xFFFFFFFFUL); bw32(f, 0xFFFFFFFFUL); bw16(f, 0);
    f.flush();
    return f.good();
}

static ExecResult bfAdb(const std::wstring& args, DWORD ms = 30000) {
    const fs::path adb = bfFindTool({L"adb.exe"});
    const std::wstring exe = adb.empty() ? L"adb.exe" : adb.wstring();
    return execCapture(adb.empty() ? L"" : exe,
                       L"\"" + exe + L"\" " + args, ms,
                       adb.empty() ? L"" : adb.parent_path().wstring());
}
static ExecResult bfFastboot(const std::wstring& args, DWORD ms = 60000) {
    const fs::path fb = bfFindTool({L"fastboot.exe"});
    if (fb.empty()) { ExecResult r; r.out = "fastboot.exe not found"; return r; }
    return execCapture(fb.wstring(), L"\"" + fb.wstring() + L"\" " + args, ms,
                       fb.parent_path().wstring());
}
static int bfAskFirstApi() {
    const std::string a = trimAscii(adbGetProp(L"ro.product.first_api_level"));
    int v = 0;
    if (!a.empty() && std::all_of(a.begin(), a.end(), [](unsigned char c){ return c >= '0' && c <= '9'; }))
        v = std::stoi(a);
    if (v >= 1 && v <= 40) {
        info(L"adb \u8BFB\u5230\u63A5\u6536\u673A first_api_level = " + std::to_wstring(v));
        return v;
    }
    info(L"adb \u672A\u8BFB\u5230 first_api_level\uFF0C\u6539\u4E3A\u624B\u52A8\u8F93\u5165\uFF087.0=24 / 8.0=26 / 9=28 / 10=29 / 11=30 ...\uFF09");
    for (int i = 0; i < 3; ++i) {
        const std::wstring raw = readLine(L"\u8BF7\u8F93\u5165 first_api_level\uFF08\u7EAF\u6574\u6570 1..40\uFF0C\u76F4\u63A5\u56DE\u8F66 = \u6309 30 \u8D70 zip/DSU\uFF09\uFF1A");
        if (raw.empty()) return 30;
        const int t = bfStrictInt(raw);
        if (t > 0) return t;
        warn(L"\u8F93\u5165\u65E0\u6548\uFF0C\u8BF7\u91CD\u8F93");
    }
    warn(L"\u8FDE\u7EED 3 \u6B21\u65E0\u6548\uFF0C\u6309 30 \u5904\u7406");
    return 30;
}

static int bfZipFlow(const std::vector<fs::path>& imgs) {
    const fs::path zip = L"./output/HyperGSI_bugfix.zip";
    if (!bfZipStore(imgs, zip)) {
        err(L"\u4EC5\u5B58\u50A8 zip \u751F\u6210\u5931\u8D25\uFF1A" + zip.wstring());
        return 1;
    }
    info(L"\u4EC5\u5B58\u50A8 zip \u5DF2\u751F\u6210\uFF1A" + zip.wstring() +
         L"\uFF08" + std::to_wstring(imgs.size()) + L" \u4E2A\u955C\u50CF\uFF09");
    // Same cwd fix as port.exe: adb resolves LOCAL paths relative to its own
    // working directory (platform-tools), so always pass absolute paths.
    const std::wstring lz = bfToolLocal(zip);
    const fs::path apk = bfFindTool({L"DSU sideloader.apk", L"DSUSideloader.apk",
                                     L"dsu-sideloader.apk"});
    const std::wstring la = apk.empty() ? L"" : bfToolLocal(apk);
    println(L"  \u624B\u52A8\u547D\u4EE4\uFF08\u82E5\u672A\u81EA\u52A8\u63A8\u9001\uFF09\uFF1A");
    if (!la.empty()) println(L"    adb push " + la + L" /sdcard/");
    println(L"    adb shell mkdir -p /sdcard/HyperGSI");
    println(L"    adb push " + lz + L" /sdcard/HyperGSI/");
    bfAdb(L"shell mkdir -p /sdcard/HyperGSI");
    if (!la.empty()) {
        const auto r1 = bfAdb(L"push " + la + L" /sdcard/");
        info(std::wstring(L"\u63A8\u9001 DSU sideloader.apk\uFF1A") +
             (r1.code == 0 ? std::wstring(L"\u6210\u529F")
                           : std::wstring(L"\u5931\u8D25\uFF08\u8BF7\u7528\u4E0A\u65B9\u624B\u52A8\u547D\u4EE4\uFF09")));
    } else warn(L"\u672A\u627E\u5230 DSU sideloader.apk\uFF0C\u8BF7\u624B\u52A8\u5B89\u88C5 DSU Sideloader");
    const auto r2 = bfAdb(L"push " + lz + L" /sdcard/HyperGSI/", 1800000);
    if (r2.code == 0)
        info(L"\u5DF2\u63A8\u9001\u5230 /sdcard/HyperGSI/" + zip.filename().wstring());
    else
        warn(L"\u81EA\u52A8\u63A8\u9001\u5931\u8D25\uFF08adb \u672A\u8FDE\u6216\u672A\u6388\u6743\uFF09\uFF0C\u8BF7\u7528\u4E0A\u65B9\u624B\u52A8\u547D\u4EE4");
    println(L"  \u624B\u673A\uFF1A\u6253\u5F00 DSU Sideloader \u2192 \u9009 HyperGSI_bugfix.zip \u2192 \u5B89\u88C5 \u2192 \u91CD\u542F\uFF08\u7B2C 18 \u6B65\uFF09");
    return 0;
}

static int bfFastbootFlow(const std::vector<fs::path>& imgs, int firstApi) {
    const fs::path fb = bfFindTool({L"fastboot.exe"});
    if (fb.empty()) { err(L"\u672A\u627E\u5230 tools/platform-tools/fastboot.exe"); return 1; }
    const auto dev = bfFastboot(L"devices", 15000);
    if (dev.out.find("fastboot") == std::string::npos)
        warn(L"fastboot devices \u672A\u8BFB\u5230\u8BBE\u5907\uFF0C\u8BF7\u786E\u8BA4\u624B\u673A\u5DF2\u8FDB\u5165 fastboot / fastbootd");
    std::string slot;
    {
        const auto sc = bfFastboot(L"getvar slot-count", 20000);
        const auto cs = bfFastboot(L"getvar current-slot", 20000);
        if (sc.out.find("slot-count: 2") != std::string::npos ||
            cs.out.find("_a") != std::string::npos || cs.out.find("_b") != std::string::npos) {
            slot = (cs.out.find("current-slot: b") != std::string::npos ||
                    cs.out.find("current-slot:b") != std::string::npos) ? "b" : "a";
            info(L"\u68C0\u6D4B\u5230 AB \u69FD\u4F4D\uFF0C\u4F7F\u7528 _" + acpToWide(slot) +
                 L" \u540E\u7F00\uFF08\u5DF2\u5728 fastboot \u6A21\u5F0F\u590D\u68C0\uFF09");
        } else info(L"onlyA \u9759\u6001\u5E03\u5C40\uFF0C\u5206\u533A\u540D\u4E0D\u5E26\u69FD\u4F4D\u540E\u7F00");
    }
    bool logical = false;
    {
        const std::wstring probe = std::wstring(L"is-logical:system") +
            (slot.empty() ? std::wstring() : std::wstring(L"_") + acpToWide(slot));
        const auto lg = bfFastboot(L"getvar " + probe, 20000);
        logical = lg.out.find("yes") != std::string::npos;
    }
    if (firstApi == 29 || logical) {
        info(L"\u9700\u8981 fastbootd\uFF08\u51FA\u5382 API29 \u6216\u52A8\u6001\u5206\u533A\uFF09\uFF1Afastboot reboot fastboot");
        bfFastboot(L"reboot fastboot", 30000);
        for (int i = 0; i < 15; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            const auto d = bfFastboot(L"devices", 10000);
            if (d.out.find("fastboot") != std::string::npos) {
                info(L"\u8BBE\u5907\u5DF2\u91CD\u65B0\u4E0A\u7EBF\uFF08" + std::to_wstring((i + 1) * 2) + L"s\uFF09");
                break;
            }
            if (i == 14) warn(L"30s \u5185\u672A\u89C1\u8BBE\u5907\u91CD\u65B0\u4E0A\u7EBF\uFF0C\u53EF\u80FD\u53EA\u662F\u542F\u52A8\u5EF6\u8FDF");
        }
        logical = true;
    }
    const std::wstring sfx = slot.empty() ? L"" : L"_" + acpToWide(slot);
    struct Job { std::wstring part; fs::path img; };
    std::vector<Job> jobs;
    for (const auto& p : imgs) {
        const std::wstring st = bfStem(p);
        if (st == L"system" || st == L"product") jobs.push_back({st, p});
    }
    if (jobs.empty()) { err(L"\u8F93\u51FA\u91CC\u6CA1\u6709 system / product \u955C\u50CF"); return 1; }
    println(L"  \u53EA\u5237 system / product\uFF1Bvendor / odm \u4FDD\u7559\u539F\u673A\u9A71\u52A8\u5206\u533A\uFF0C\u4E0D\u5237\u5165");
    for (size_t k = 0; k < jobs.size(); ++k) {
        const std::wstring part = jobs[k].part + sfx;
        const auto sz = bfFastboot(L"getvar partition-size:" + part, 30000);
        if (sz.out.find("partition-size:") == std::string::npos ||
            sz.out.find("0x0") != std::string::npos) {
            if (jobs[k].part == L"system") {
                err(L"\u76EE\u6807\u5206\u533A " + part + L" \u4E0D\u5B58\u5728\uFF0C\u7EC8\u6B62\u5237\u5165");
                return 1;
            }
            warn(L"\u76EE\u6807\u5206\u533A " + part +
                 L" \u4E0D\u5B58\u5728\uFF1A\u8DF3\u8FC7 product\uFF0C\u5EFA\u8BAE\u50CF system_ext \u4E00\u6837\u628A product \u5408\u5E76\u5230 /system/system \u540E\u91CD\u65B0\u6253\u5305");
            continue;
        }
        const std::wstring cmd = L"flash " + part + L" " + bfToolLocal(jobs[k].img);
        info(L"\u6267\u884C\uFF1Afastboot " + cmd);
        const auto r = bfFastboot(cmd, 1800000);
        if (!r.out.empty()) println(acpToWide(r.out));
        const std::string lo = lowerStr(r.out);
        const bool ok = r.code == 0 && !r.timedOut &&
                        r.out.find("OKAY") != std::string::npos &&
                        r.out.find("finished") != std::string::npos &&
                        lo.find("failed") == std::string::npos &&
                        lo.find("error") == std::string::npos;
        if (!ok) {
            err(L"\u5237\u5165 " + part + L" \u5931\u8D25\uFF08\u9000\u51FA\u7801/\u8F93\u51FA\u672A\u540C\u65F6\u51FA\u73B0 OKAY \u4E0E finished\uFF09\uFF1A\u4E2D\u6B62\u540E\u7EED\u5237\u5165\uFF0C\u4E0D\u6267\u884C reboot");
            println(L"  \u5269\u4F59\u624B\u52A8\u547D\u4EE4\uFF1A");
            for (size_t j = k; j < jobs.size(); ++j)
                println(L"    fastboot flash " + jobs[j].part + sfx + L" " +
                        bfToolLocal(jobs[j].img));
            return 1;
        }
        info(L"  " + part + L" \u5237\u5165\u6210\u529F\uFF08OKAY + finished\uFF09");
    }
    const std::wstring a = readLine(L"\u662F\u5426\u6267\u884C fastboot reboot \u91CD\u542F\uFF1F\uFF08\u56DE\u8F66 / y = \u662F\uFF0Cn = \u4FDD\u6301 fastboot\uFF09\uFF1A");
    const std::string t = trimAscii(wideToUtf8(a));
    if (t.empty() || t[0] == 'y' || t[0] == 'Y') {
        info(L"\u6267\u884C\uFF1Afastboot reboot");
        bfFastboot(L"reboot", 60000);
    } else println(L"  \u4FDD\u6301 fastboot \u6A21\u5F0F\uFF1B\u5982\u9700\u91CD\u542F\u8BF7\u624B\u52A8\u6267\u884C fastboot reboot");
    return 0;
}

static int bfPackFlow(const fs::path& proj) {
    println(L"");
    println(L"  ============================================================");
    const std::wstring a = readLine(L"\u9000\u51FA\u524D\u662F\u5426\u6253\u5305\u4FEE\u6539\u540E\u7684\u955C\u50CF\uFF1F\uFF08\u56DE\u8F66 / y = \u662F\uFF0Cn = \u5426\uFF09\uFF1A");
    const std::string t = trimAscii(wideToUtf8(a));
    if (!t.empty() && (t[0] == 'n' || t[0] == 'N')) {
        info(L"\u4E0D\u6253\u5305\uFF0C\u4FEE\u6539\u4FDD\u7559\u5728\u5DE5\u7A0B\u76EE\u5F55\u91CC");
        return 0;
    }
    const std::wstring m = readLine(L"\u6253\u5305\u6A21\u5F0F\uFF1A1 = \u5B8C\u6574\uFF08\u56DE\u8F66\uFF09\uFF0C3 = \u53EA\u7B49 3/2 \u4E2A\u6838\u5FC3\u955C\u50CF\u5BB9\u8BB8\uFF1A");
    const std::string ms = trimAscii(wideToUtf8(m));
    const int mode = (ms == "3") ? 3 : 5;
    const auto dirs = bfOutDirs(proj);
    info(L"\u6B65\u9AA4 16\uFF1A\u6E05\u9664\u65E7\u955C\u50CF\uFF08\u9632\u6B62 DNA \u628A\u4E0A\u6B21\u7ED3\u679C\u5F53\u672C\u6B21\uFF09");
    const int cleared = bfClearOldImgs(proj, dirs);
    info(L"\u5DF2\u6E05\u9664 " + std::to_wstring(cleared) + L" \u4E2A\u65E7 img");
    const fs::path dna = bfFindTool({L"DNA/run.exe", L"run.exe"});
    if (!dna.empty()) {
        info(L"\u8C03\u51FA DNA\uFF1A" + dna.wstring() + L"\uFF08\u8BF7\u5728 DNA \u7A97\u53E3\u9009\u62E9\u6253\u5305\uFF09");
        if (!launchDetached(dna))
            warn(L"DNA \u542F\u52A8\u5931\u8D25\uFF0C\u8BF7\u624B\u52A8\u6253\u5F00 run.exe \u6253\u5305\uFF1B\u672C\u7A0B\u5E8F\u4F1A\u7EE7\u7EED\u7B49\u5F85");
    } else warn(L"\u672A\u627E\u5230 tools/DNA/run.exe\uFF0C\u8BF7\u624B\u52A8\u6253\u5F00 DNA \u6253\u5305\uFF1B\u672C\u7A0B\u5E8F\u4F1A\u7EE7\u7EED\u7B49\u5F85");
    const auto imgs = bfWaitImgs(proj, mode, dirs);
    if (imgs.empty()) return 1;
    const int api = bfAskFirstApi();
    println(std::wstring(L"  \u6B65\u9AA4 17/18\uFF1A") + (api < 30
        ? std::wstring(L"SDK<30 \u2192 fastboot \u5237\u5165\u6D4B\u8BD5\uFF08\u4E0D\u6253\u5305 zip\uFF09")
        : std::wstring(L"SDK>=30 \u2192 \u4EC5\u5B58\u50A8 zip + DSU Sideloader")));
    return (api < 30) ? bfFastbootFlow(imgs, api) : bfZipFlow(imgs);
}

// ---------------------------------------------------------------- the 10 fixes
// return 0 = done/marked complete, 1 = not completed this round.
int fix1(const fs::path& proj) {
    step(1, L"\u684C\u9762\u8FDB\u4E0D\u53BB\uFF1A\u8865 miui \u684C\u9762 / \u533A\u57DF / apex \u5C5E\u6027");
    fs::path p = findProp(proj / L"product");
    if (p.empty()) {
        println(L"  product \u4E0B\u6CA1\u6709 build.prop\uFF0C\u6309\u65B9\u6848\u6539\u67E5 system \u4E0B\u7684 build.prop");
        p = findProp(proj / L"system");
    }
    if (p.empty()) {
        const Assist a = assist(1,
            {L"\u542B product/etc/build.prop \u6216 system/build.prop \u7684\u79FB\u690D\u5305\u5DE5\u7A0B\u76EE\u5F55"},
            L"\u628A\u89E3\u5305\u540E\u7684\u5DE5\u7A0B\u76EE\u5F55\u653E\u5230 input\uFF0C\u6216\u5728\u4E3B\u7A0B\u5E8F\u91CC\u5148\u5B8C\u6210 DNA \u89E3\u5305");
        return a == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u76EE\u6807 build.prop\uFF1A" + p.wstring());
    upsertProps(p, TABLE(kDesktopProps));
    return 0;
}

int fix2(const fs::path& proj) {
    step(2, L"\u5F00\u673A\u5F15\u5BFC\u9ED1\u5C4F\uFF1A\u5220\u9664\u4E24\u4E2A FrameworkResOverlay.apk");
    size_t removed = 0;
    for (const auto& name : {L"AospFrameworkResOverlay.apk",
                             L"MiuiFrameworkResOverlay.apk"}) {
        std::vector<fs::path> hits = findNamesCI(proj / L"system_ext", name);
        if (hits.empty()) {
            println(std::wstring(L"  system_ext \u4E0B\u672A\u627E\u5230 ") + name +
                    L"\uFF0C\u6309\u65B9\u6848\u53BB product/overlay \u4E0B\u627E");
            hits = findNamesCI(proj / L"product", name);
        }
        for (const auto& h : hits)
            if (removePath(h, L"\u5F00\u673A\u5F15\u5BFC\u9ED1\u5C4F\u4FEE\u590D")) ++removed;
        if (hits.empty()) warn(std::wstring(L"  \u4E24\u5904\u90FD\u6CA1\u627E\u5230\uFF1A") + name);
    }
    if (removed == 0) {
        const Assist a = assist(2,
            {L"\u542B AospFrameworkResOverlay.apk / MiuiFrameworkResOverlay.apk \u7684 system_ext \u6216 product/overlay \u76EE\u5F55"},
            L"\u82E5\u539F\u672C\u5C31\u6CA1\u6709\u8FD9\u4E24\u4E2A overlay\uFF0C\u53EF\u8F93\u5165 y \u76F4\u63A5\u8BB0\u4E3A\u5DF2\u5904\u7406");
        return a == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u5171\u5220\u9664 " + std::to_wstring(removed) + L" \u4E2A overlay \u6587\u4EF6");
    return 0;
}

// Default for a build-identity line: env override -> adb (TARGET phone) ->
// previous cached value. Read BEFORE the DSU / zip is installed; after that
// ro.build.* belongs to the ported system and must be entered by hand.
static std::string bfBuildDefault(const wchar_t* adbKey, const char* envKey,
                                  const std::string& prev) {
    if (envKey) {
        if (const char* e = std::getenv(envKey)) {
            const std::string v = trimAscii(e);
            if (!v.empty()) return v;
        }
    }
    const std::string v = trimAscii(adbGetProp(adbKey));
    if (!v.empty()) return v;
    return prev;
}

int fix3(const fs::path& proj) {
    step(3, L"\u4E00\u5305\u591A\u7528\uFF1A\u8BE2\u95EE\u624B\u673A\u540D\u79F0 / \u4EE3\u53F7 + \u6784\u5EFA\u6807\u8BC6\uFF0C\u518D\u6539 14 \u884C\u8BBE\u5907\u53C2\u6570");
    info(L"\u4E0D\u9700\u8981\u63D0\u4F9B\u539F\u673A odm.img\uFF1B\u76F4\u63A5\u6539\u5DE5\u7A0B\u91CC\u6240\u6709 build.prop\uFF0C\u914D system \u4F18\u5148\u7684\u5C5E\u6027\u6E90\u987A\u5E8F\uFF08\u4E0E port.exe \u79FB\u690D\u65F6\u7684\u673A\u578B\u64CD\u4F5C\u4E00\u81F4\uFF09");
    info(L"\u540C\u4E00\u4E2A\u5305\u60F3\u6362\u624B\u673A\uFF0C\u91CD\u65B0\u9009\u7B2C 3 \u9879\u8F93\u5165\u65B0\u503C\u5373\u53EF\uFF1B\u56DE\u8F66\u6CBF\u7528\u4E0A\u6B21\u503C");
    const BfIdentity prev = bfLoadIdentity();
    BfIdentity p;
    const std::string autoCode = autoDeviceCode();
    const std::string defCode = prev.code.empty() ? autoCode : prev.code;
    if (!defCode.empty())
        info(L"\u9884\u586B\u673A\u578B\u4EE3\u53F7\uFF1A" + acpToWide(defCode) +
             L"\uFF08" + (prev.code.empty() ? L"adb \u81EA\u52A8\u8BC6\u522B" : L"\u4E0A\u6B21\u503C") + L"\uFF09");
    p.code = bfAsk(L"\u673A\u578B\u4EE3\u53F7 (device / mod_device\uFF0C\u5982 PLQ110)",
                   defCode, std::string());
    if (p.code.size() < 2 || looksBoardCode(p.code)) {
        err(L"\u673A\u578B\u4EE3\u53F7\u65E0\u6548\u6216\u662F\u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx \u4E00\u7C7B\uFF09\uFF0C\u8BF7\u91CD\u65B0\u9009\u7B2C 3 \u9879");
        return 1;
    }
    p.market = bfAsk(L"\u8BBE\u5907\u540D\u79F0 (marketname)", prev.market, p.code);
    p.model  = bfAsk(L"\u673A\u5668\u578B\u53F7 (model)",      prev.model,  p.code);
    p.brand  = bfAsk(L"\u54C1\u724C (brand)",             prev.brand, std::string("Xiaomi"));
    p.manu   = bfAsk(L"\u5236\u9020\u5546 (manufacturer)", prev.manu,  std::string("Xiaomi"));
    // ---- 5 build-identity lines: TARGET phone (ColorOS), not the source ROM ----
    println(L"  ---- \u6784\u5EFA\u6807\u8BC6\uFF085 \u884C\uFF09----");
    println(L"  \u8FD9\u4E9B\u5FC5\u987B\u586B\u63A5\u6536\u673A\uFF08\u76EE\u6807\u624B\u673A\uFF09\u7684\u539F\u503C\uFF0C\u4E0D\u662F\u6E90\u5305 HyperOS/MIUI \u7684\u503C\uFF1B\u7A0B\u5E8F\u4F1A\u5148\u81EA\u52A8\u8BFB adb");
    println(L"  \u8BF7\u5728\u5237\u5165 / DSU \u5B89\u88C5\u4E4B\u524D\u8BFB\uFF1Aadb shell getprop ro.build.version.incremental\uFF08\u4EE5\u53CA id / display.id / description / fingerprint\uFF09");
    println(L"  \u82E5\u624B\u673A\u5DF2\u7ECF\u5237\u8FC7\u79FB\u690D\u5305\uFF0Cadb \u8BFB\u5230\u7684\u4F1A\u662F\u6E90\u5305\u503C\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\u539F\u673A ColorOS \u7684\u503C\uFF1B\u7559\u7A7A\u5219\u4E0D\u5199\u5165");
    p.inc = bfAsk(L"\u7CFB\u7EDF\u7248\u672C (incremental)",
        bfBuildDefault(L"ro.build.version.incremental", "HP_DEVICE_INC", prev.inc), std::string());
    p.bid = bfAsk(L"\u6784\u5EFA ID (ro.build.id)",
        bfBuildDefault(L"ro.build.id", "HP_DEVICE_BUILD_ID", prev.bid), std::string());
    p.display = bfAsk(L"\u663E\u793A\u7248\u672C (ro.build.display.id)",
        bfBuildDefault(L"ro.build.display.id", "HP_DEVICE_BUILD_DISPLAY", prev.display), std::string());
    p.desc = bfAsk(L"\u6784\u5EFA\u63CF\u8FF0 (ro.build.description)",
        bfBuildDefault(L"ro.build.description", "HP_DEVICE_BUILD_DESC", prev.desc), std::string());
    p.fp = bfAsk(L"\u6307\u7EB9 (ro.build.fingerprint)",
        bfBuildDefault(L"ro.build.fingerprint", "HP_DEVICE_BUILD_FP", prev.fp), std::string());
    if (!p.fp.empty() && p.fp.find(p.code) == std::string::npos)
        warn(L"  \u6307\u7EB9\u91CC\u6CA1\u6709\u673A\u578B\u4EE3\u53F7 " + acpToWide(p.code) +
             L"\uFF1A\u8BF7\u786E\u8BA4\u8FD9\u662F\u63A5\u6536\u673A\u7684\u539F\u503C\uFF0C\u4E0D\u662F\u6E90\u5305\u6216\u4E0A\u4E00\u53F0\u624B\u673A\u7684");
    bfPrint14(p);
    bfSaveIdentity(p);
    return bfApplyIdentity(proj, p);
}

int fix4(const fs::path& proj) {
    step(4, L"\u65E0\u6CD5\u5F55\u5C4F\uFF1A\u628A product/pangu/system \u8865\u5230 system \u4E0B");
    fs::path src = proj / L"product" / L"pangu" / L"system";
    std::error_code ec;
    if (!fs::is_directory(src, ec)) {
        const auto hits = findNamesCI(proj / L"product", L"system");
        src.clear();
        for (const auto& h : hits)
            if (fs::is_directory(h, ec) &&
                lowerW(h.parent_path().filename().wstring()) == L"pangu") {
                src = h; break;
            }
    }
    if (src.empty()) {
        const Assist a = assist(4,
            {L"\u542B product/pangu/system \u7684\u79FB\u690D\u5305\u76EE\u5F55\uFF0C\u6216\u5355\u72EC\u7684 pangu/system \u6587\u4EF6\u5939"},
            L"\u628A pangu \u6587\u4EF6\u5939\u653E\u5230 input \u540E\u6309\u56DE\u8F66\u91CD\u8BD5");
        return a == Assist::ManualDone ? 0 : 1;
    }
    size_t added = 0, overwritten = 0;
    // B1: in this project layout the SYSTEM PARTITION ROOT is
    //   <proj>/system/system/   (see port.cpp step 1/2 and
    //   system/system/build.prop). Merging into <proj>/system/ would put
    //   app/framework next to system/system and OUTSIDE the packed image.
    const fs::path dst = proj / L"system" / L"system";
    std::error_code dec;
    fs::create_directories(dst, dec);
    info(L"\u5408\u5E76\u76EE\u6807\uFF08system \u5206\u533A\u6839\uFF09\uFF1A" + dst.wstring());
    mergeDir(src, dst, added, overwritten);
    info(L"\u5408\u5E76\u5B8C\u6210\uFF1A\u65B0\u589E " + std::to_wstring(added) +
         L" \u4E2A\u6587\u4EF6\uFF0C\u8986\u76D6 " + std::to_wstring(overwritten) + L" \u4E2A\u6587\u4EF6");
    return 0;
}

int fix5(const fs::path& proj) {
    step(5, L"\u8DF3\u8FC7\u5F00\u673A\u5F15\u5BFC\uFF1A\u7528 tools/provision.apk \u66FF\u6362\u5E76\u5220 lib / oat");
    fs::path apk = toolsFile({L"provision.apk", L"Provision.apk"});
    if (apk.empty()) {
        const Assist a = assist(5,
            {L"Provision.apk\uFF08\u8865\u5145\u5305\u5185\uFF0C\u653E\u5230 tools \u6216 input \u76EE\u5F55\uFF09"},
            L"\u8865\u5145 zip \u91CC\u7684 Provision.apk \u76F4\u63A5\u653E\u8FDB input \u5373\u53EF\uFF0C\u7A0B\u5E8F\u4F1A\u81EA\u52A8\u53D6\u7528");
        return a == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u4F7F\u7528\u5B89\u88C5\u5305\uFF1A" + apk.wstring());
    std::vector<fs::path> targets = findNamesCI(proj / L"system_ext", L"provision.apk");
    if (targets.empty()) {
        println(L"  system_ext \u91CC\u6CA1\u6709 provision.apk\uFF0C\u6309\u65B9\u6848\u53BB system \u91CC\u627E");
        targets = findNamesCI(proj / L"system", L"provision.apk");
    }
    if (targets.empty()) {
        const Assist a = assist(5,
            {L"\u542B system_ext/priv-app/Provision/provision.apk \u7684\u79FB\u690D\u5305\u76EE\u5F55"},
            L"\u786E\u8BA4 DNA \u89E3\u5305\u5DF2\u5305\u542B system_ext \u5206\u533A");
        return a == Assist::ManualDone ? 0 : 1;
    }
    for (const auto& t : targets) {
        copyFileSmart(apk, t);
        const fs::path appDir = t.parent_path();
        for (const auto& sub : {L"lib", L"oat"}) {
            const fs::path p = appDir / sub;
            std::error_code ec;
            if (fs::exists(p, ec))
                removePath(p, L"\u8DF3\u8FC7\u5F00\u673A\u5F15\u5BFC\uFF1A\u5220\u9664\u65E7\u7684 lib / oat");
            else
                println(L"  \u65E0\u9700\u5220\u9664\uFF08\u4E0D\u5B58\u5728\uFF09\uFF1A" + p.wstring());
        }
    }
    return 0;
}

int fix6(const fs::path& proj) {
    step(6, L"\u4FEE\u590D\u65E0\u57FA\u5E26\uFF1A\u5220\u9664 qcrilmsgtunnel");
    std::vector<fs::path> hits = findNamesCI(proj / L"system_ext", L"qcrilmsgtunnel");
    if (hits.empty()) {
        println(L"  \u6CA1\u6709 system_ext \u5206\u533A\u76EE\u5F55\uFF0C\u6309\u65B9\u6848\u53BB system \u91CC\u627E");
        hits = findNamesCI(proj / L"system", L"qcrilmsgtunnel");
    }
    size_t n = 0;
    for (const auto& h : hits)
        if (removePath(h, L"\u4FEE\u590D\u65E0\u57FA\u5E26")) ++n;
    if (n == 0) {
        const Assist a = assist(6,
            {L"\u542B system_ext/priv-app/qcrilmsgtunnel \u7684\u79FB\u690D\u5305\u76EE\u5F55"},
            L"\u82E5\u539F\u5305\u672C\u6765\u5C31\u6CA1\u6709\u8BE5\u76EE\u5F55\uFF0C\u53EF\u8F93\u5165 y \u8BB0\u4E3A\u5DF2\u5904\u7406");
        return a == Assist::ManualDone ? 0 : 1;
    }
    return 0;
}

int fix7(const fs::path& proj) {
    step(7, L"\u5C4F\u5E55\u5206\u8FA8\u7387\u4E0D\u5BF9\uFF1A\u5BF9\u9F50\u672C\u673A lcd_density");
    std::string density = adbGetProp(L"ro.sf.lcd_density");
    if (density.empty()) {
        println(L"  \u672A\u8BFB\u5230 ro.sf.lcd_density\uFF0C\u6309\u65B9\u6848\u6539\u8BFB persist.sys.lcd_density");
        density = adbGetProp(L"persist.sys.lcd_density");
    }
    if (density.empty()) {
        const std::wstring a = readLine(
            L"  adb \u4E24\u4E2A\u5C5E\u6027\u90FD\u6CA1\u8BFB\u5230\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\u672C\u673A\u5C4F\u5E55\u5BC6\u5EA6\uFF08\u5982 420\uFF09\uFF1A");
        density = trimAscii(std::string(a.begin(), a.end()));
    }
    if (density.empty()) {
        const Assist a = assist(7,
            {L"\u6B63\u5E38\u624B\u673A\u7684 ro.sf.lcd_density / persist.sys.lcd_density \u6570\u503C"},
            L"\u53EF\u8FDE adb \u81EA\u52A8\u8BFB\u53D6\uFF0C\u6216\u624B\u52A8\u8F93\u5165\u6570\u503C");
        return a == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u672C\u673A\u5C4F\u5E55\u5BC6\u5EA6 = " + acpToWide(density));
    const std::vector<std::string> keys =
        {"ro.sf.lcd_density", "persist.sys.lcd_density"};
    int changed = 0;
    std::vector<fs::path> props = allProps(proj / L"product");
    if (props.empty())
        println(L"  product \u4E0B\u6CA1\u6709 build.prop\uFF0C\u6309\u65B9\u6848\u53BB system \u4E0B\u627E");
    std::vector<fs::path> sysProps = allProps(proj / L"system");
    props.insert(props.end(), sysProps.begin(), sysProps.end());
    for (const auto& p : props) {
        println(L"  \u68C0\u67E5\uFF1A" + p.wstring());
        changed += replaceExistingProps(p, keys, density);
    }
    if (changed == 0) {
        const Assist a = assist(7,
            {L"\u542B ro.sf.lcd_density / persist.sys.lcd_density \u7684 build.prop"},
            L"product \u4E0E system \u4E0B\u90FD\u6CA1\u627E\u5230\u8FD9\u4E24\u4E2A\u952E");
        return a == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u5171\u4FEE\u6539 " + std::to_wstring(changed) + L" \u5904\u5BC6\u5EA6\u5C5E\u6027");
    return 0;
}

// Bug 8 plan 1: device_features xml.
int fix8Plan1(const fs::path& proj) {
    const std::string code = askDeviceCode(L"\u7528\u4E8E\u5B9A\u4F4D device_features \u7684\u673A\u578B\u4EE3\u53F7");
    const fs::path dir = proj / L"product" / L"etc" / L"device_features";
    fs::path xml;
    std::error_code ec;
    if (!code.empty()) {
        xml = dir / (acpToWide(code) + L".xml");
        if (!fs::is_regular_file(xml, ec)) xml.clear();
    }
    if (xml.empty()) {
        const auto xs = walk(dir);
        std::vector<fs::path> cand;
        for (const auto& p : xs)
            if (fs::is_regular_file(p, ec) &&
                lowerW(p.extension().wstring()) == L".xml") cand.push_back(p);
        if (cand.size() == 1) xml = cand[0];
        else if (cand.size() > 1) {
            println(L"  device_features \u4E0B\u6709\u591A\u4E2A xml\uFF0C\u8BF7\u9009\u62E9\uFF1A");
            for (size_t i = 0; i < cand.size(); ++i)
                println(L"    [" + std::to_wstring(i + 1) + L"] " + cand[i].wstring());
            const int n = parseInt(wideToUtf8(readLine(L"\u8BF7\u8F93\u5165\u7F16\u53F7\uFF08\u56DE\u8F66\u9ED8\u8BA4 1\uFF09\uFF1A")));
            xml = cand[(n >= 1 && (size_t)n <= cand.size()) ? (size_t)n - 1 : 0];
        }
    }
    if (xml.empty()) {
        warn(L"\u672A\u627E\u5230 product/etc/device_features/<\u673A\u578B\u4EE3\u53F7>.xml");
        return 1;
    }
    std::string s;
    if (!readBytes(xml, s)) { warn(L"\u65E0\u6CD5\u8BFB\u53D6\uFF1A" + xml.wstring()); return 1; }
    info(L"\u76EE\u6807 xml\uFF1A" + xml.wstring());
    const std::wstring a = readLine(
        L"\u8BF7\u8F93\u5165\u9AD8\u5237\u65B0\u7387\u6863\u4F4D\uFF08120 / 144 / 165 / 185\uFF0C\u56DE\u8F66\u9ED8\u8BA4 120\uFF09\uFF1A");
    const int sel = parseInt(wideToUtf8(a));
    const int fps = (sel == 144 || sel == 165 || sel == 185 || sel == 120) ? sel : 120;
    info(L"\u91C7\u7528\u9AD8\u5237\u6863\u4F4D\uFF1A" + std::to_wstring(fps));
    // <integer name="smart_fps_value">N</integer>
    {
        const std::regex re(
            R"(<integer\s+name="smart_fps_value"\s*>\s*[0-9]+\s*</integer>)");
        std::smatch m;
        if (std::regex_search(s, m, re)) {
            const std::string nw = "<integer name=\"smart_fps_value\">" +
                                   std::to_string(fps) + "</integer>";
            s.replace((size_t)m.position(0), (size_t)m.length(0), nw);
            println(L"  \u5DF2\u628A smart_fps_value \u6539\u6210 " + std::to_wstring(fps));
        } else warn(L"  \u672A\u627E\u5230 smart_fps_value \u8282\u70B9\uFF0C\u8DF3\u8FC7\u8BE5\u9879\u4FEE\u6539");
    }
    // <integer-array name="fpsList"> ... </integer-array>
    {
        const std::regex re(
            R"((<integer-array\s+name="fpsList"[^>]*>)([\s\S]*?)(</integer-array>))");
        std::smatch m;
        if (std::regex_search(s, m, re)) {
            std::vector<int> items;
            if (fps >= 185) items = {185, 165, 144, 120, 90, 60};
            else if (fps == 165) items = {165, 144, 120, 90, 60};
            else if (fps == 144) items = {144, 120, 90, 60};
            else items = {120, 90, 60};   // "only 120 -> delete 144"
            std::string body = "\n";
            for (int v : items) body += "        <item>" + std::to_string(v) + "</item>\n";
            body += "    ";
            const std::string block = m[1].str() + body + m[3].str();
            s.replace((size_t)m.position(0), (size_t)m.length(0), block);
            println(L"  fpsList \u5DF2\u6309\u6863\u4F4D\u91CD\u5EFA\uFF1A");
            for (int v : items) println(L"    <item>" + std::to_wstring(v) + L"</item>");
        } else warn(L"  \u672A\u627E\u5230 fpsList \u8282\u70B9\uFF0C\u8DF3\u8FC7\u8BE5\u9879\u4FEE\u6539");
    }
    if (writeBytes(xml, s)) { info(L"\u5DF2\u4FDD\u5B58\uFF1A" + xml.wstring()); return 0; }
    return 1;
}

// Bug 8 plan 2: vendor build.prop props + display id xml.
int fix8Plan2(const fs::path& proj) {
    const fs::path prop = resolveUserPart(L"vendor");
    if (prop.empty()) {
        const Assist a = assist(8,
            {L"\u7528\u6237\u539F\u673A vendor.img\uFF0C\u6216\u5DF2\u7528 DNA \u89E3\u5305\u597D\u7684 vendor \u76EE\u5F55\uFF08\u542B build.prop\uFF09"},
            L"vendor.img \u653E input \u540E\u4F1A\u8C03\u7528 DNA run.exe \u89E3\u5305");
        return a == Assist::ManualDone ? 0 : 1;
    }
    println(L"  \u5411 vendor/build.prop \u8FFD\u52A0 / \u8986\u76D6\u5237\u65B0\u7387\u76F8\u5173\u5C5E\u6027\uFF1A");
    upsertProps(prop, TABLE(kFpsProps));
    std::string id = adbDumpsysDisplayId();
    if (id.empty()) {
        const std::wstring a = readLine(
            L"  adb dumpsys display \u672A\u8BFB\u5230 uniqueId\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\u5C4F\u5E55 id \u6570\u5B57\uFF1A");
        id = wideToUtf8(sanitizeCode(a));
    }
    if (id.empty()) {
        warn(L"\u6CA1\u6709\u5C4F\u5E55 id\uFF0C\u8DF3\u8FC7 display_id \u66FF\u6362\uFF1B\u5982\u9700\u8865\u505A\u8BF7\u91CD\u65B0\u9009\u672C\u9879");
        return 0;   // props part already done
    }
    info(L"dumpsys display \u5F97\u5230\u5C4F\u5E55 id = " + acpToWide(id));
    const fs::path dc = proj / L"product" / L"etc" / L"displayconfig";
    int n = 0, nContent = 0, nRenamed = 0;
    for (const auto& p : walk(dc)) {
        std::error_code ec;
        if (!fs::is_regular_file(p, ec) ||
            lowerW(p.extension().wstring()) != L".xml") continue;
        const std::string fn = wideToUtf8(p.filename().wstring());
        std::smatch m;
        std::string oldId;
        if (std::regex_search(fn, m, std::regex(R"(display_id_([0-9]+)\.xml)")))
            oldId = m[1].str();
        std::string s;
        if (!readBytes(p, s)) continue;
        std::string out = s;
        if (!oldId.empty() && oldId != id) {
            // ONE-PASS replacement. The new id may itself contain the old
            // digits (e.g. old "123", new "4630946501234567890"), so a
            // while(find)+replace loop would re-match its own output and
            // grow the string forever. Build a fresh string from the ORIGINAL
            // bytes instead, advancing past every consumed match.
            std::string built;
            size_t pos = 0;
            for (;;) {
                const size_t q = s.find(oldId, pos);
                if (q == std::string::npos) { built += s.substr(pos); break; }
                built += s.substr(pos, q - pos);
                built += id;
                pos = q + oldId.size();
            }
            out = built;
        }
        // Also normalise any display_id_<digits> token inside the content.
        out = std::regex_replace(out,
                  std::regex(R"(display_id_[0-9]+)"), "display_id_" + id);
        bool touched = false;
        if (out != s) {
            if (writeBytes(p, out)) {
                println(L"  \u5DF2\u66FF\u6362\u5C4F\u5E55 id\uFF08\u6587\u4EF6\u5185\u5BB9\uFF09\uFF1A" + p.wstring());
                ++nContent;
                touched = true;
            } else warn(L"  \u6587\u4EF6\u5185\u5BB9\u5199\u5165\u5931\u8D25\uFF1A" + p.wstring());
        }
        // B2: the bug list says replace the number in the FILE NAME too:
        //   displayconfig/display_id_<oldId>.xml -> display_id_<newId>.xml
        // The old code only edited the content and never called fs::rename.
        if (!oldId.empty() && oldId != id) {
            const std::string newFn = "display_id_" + id + ".xml";
            if (fn != newFn) {
                const fs::path target = p.parent_path() / acpToWide(newFn);
                std::error_code re;
                if (fs::exists(target, re)) fs::remove(target, re);
                re.clear();
                fs::rename(p, target, re);
                if (!re) {
                    println(L"  \u5DF2\u628A xml \u6587\u4EF6\u540D\u6539\u6210\uFF1A" + target.wstring());
                    ++nRenamed;
                    touched = true;
                } else {
                    warn(L"  xml \u6587\u4EF6\u540D\u66FF\u6362\u5931\u8D25\uFF08\u53EF\u624B\u52A8\u6539\u540D\uFF09\uFF1A" +
                         p.wstring() + L" -> " + target.wstring());
                }
            }
        }
        if (touched) ++n;
    }
    if (n == 0) warn(L"displayconfig \u4E0B\u6CA1\u6709\u9700\u8981\u66FF\u6362\u7684 xml\uFF0C\u8BF7\u4EBA\u5DE5\u6838\u5BF9\u5C4F\u5E55 id");
    else info(L"\u5171\u5904\u7406 " + std::to_wstring(n) +
              L" \u4E2A display_id xml\uFF08\u5185\u5BB9\u66FF\u6362 " +
              std::to_wstring(nContent) + L" \u4E2A\uFF0C\u6587\u4EF6\u540D\u6539\u540D " +
              std::to_wstring(nRenamed) + L" \u4E2A\uFF09");
    return 0;
}

int fix8(const fs::path& proj) {
    step(8, L"\u4FEE\u590D\u9501\u5B9A\u5237\u65B0\u7387\uFF1A\u8BF7\u9009\u62E9\u65B9\u6848");
    println(L"  [1] \u6539 product/etc/device_features/<\u673A\u578B\u4EE3\u53F7>.xml \u7684 smart_fps_value \u4E0E fpsList");
    println(L"  [2] \u7528\u6237\u63D0\u4F9B vendor \u89E3\u5305\u540E\u8865 build.prop\uFF0C\u5E76\u7528 dumpsys display \u6539 display_id xml");
    const std::wstring a = readLine(L"\u8BF7\u9009\u62E9\u65B9\u6848 1 / 2\uFF08\u56DE\u8F66\u9ED8\u8BA4 1\uFF09\uFF1A");
    const int plan = parseInt(wideToUtf8(a));
    if (plan == 2) return fix8Plan2(proj);
    const int rc = fix8Plan1(proj);
    if (rc != 0) {
        println(L"  \u65B9\u6848 1 \u627E\u4E0D\u5230\u76EE\u6807 xml\uFF0C\u8BE2\u95EE\u662F\u5426\u6539\u7528\u65B9\u6848 2");
        const std::wstring b = readLine(L"\u8F93\u5165 2 \u6539\u7528\u65B9\u6848 2\uFF0C\u5176\u5B83\u952E\u8FD4\u56DE\u83DC\u5355\uFF1A");
        if (parseInt(wideToUtf8(b)) == 2) return fix8Plan2(proj);
        const Assist c = assist(8,
            {L"product/etc/device_features/<\u673A\u578B\u4EE3\u53F7>.xml\uFF0C\u6216\u7528\u6237\u539F\u673A vendor"},
            L"\u4E24\u4E2A\u65B9\u6848\u7684\u7D20\u6750\u90FD\u653E\u5230 input \u540E\u6309\u56DE\u8F66\u91CD\u8BD5");
        return c == Assist::ManualDone ? 0 : 1;
    }
    return 0;
}

int fix9(const fs::path& proj) {
    step(9, L"\u4FEE\u590D NFC\uFF1A\u8BF7\u9009\u62E9\u65B9\u6848");
    println(L"  [1] \u4F18\u5148\uFF1A5 \u884C\u5C5E\u6027\u8865\u5230\u4EFB\u610F build.prop");
    println(L"  [2] \u539F\u5305\u6765\u81EA K20-K100\uFF1A17 \u884C\u5C5E\u6027\u8865\u5230 system/build.prop");
    println(L"  [3] \u5220 NQNfcNci \u5E76\u628A nfc_st.apk \u653E\u8FDB product/app/nfc_st/");
    const std::wstring a = readLine(L"\u8BF7\u9009\u62E9\u65B9\u6848 1 / 2 / 3\uFF08\u56DE\u8F66\u9ED8\u8BA4 1\uFF09\uFF1A");
    const int plan = parseInt(wideToUtf8(a));
    if (plan == 2) {
        fs::path p = proj / L"system" / L"build.prop";
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) p = proj / L"system" / L"system" / L"build.prop";
        if (!fs::is_regular_file(p, ec)) p = findProp(proj / L"system");
        if (p.empty()) {
            const Assist c = assist(9, {L"system/build.prop"}, L"");
            return c == Assist::ManualDone ? 0 : 1;
        }
        info(L"\u76EE\u6807\uFF1A" + p.wstring());
        upsertProps(p, TABLE(kNfc2));
        return 0;
    }
    if (plan == 3) {
        size_t n = 0;
        for (const auto& p : findNamesCI(proj, L"NQNfcNci"))
            if (removePath(p, L"\u4FEE\u590D NFC \u65B9\u68483")) ++n;
        if (n == 0) println(L"  \u672A\u627E\u5230 NQNfcNci \u6587\u4EF6 / \u6587\u4EF6\u5939\uFF0C\u6309\u65B9\u6848\u8DF3\u8FC7\u5220\u9664");
        fs::path apk = toolsFile({L"nfc_st.apk", L"Nfc_st.apk"});
        if (apk.empty()) {
            const Assist c = assist(9,
                {L"Nfc_st.apk\uFF08\u8865\u5145\u5305\u5185\uFF0C\u653E\u5230 tools \u6216 input \u76EE\u5F55\uFF09"},
                L"\u8865\u5145 zip \u91CC\u7684 Nfc_st.apk \u76F4\u63A5\u653E\u8FDB input \u5373\u53EF");
            return c == Assist::ManualDone ? 0 : 1;
        }
        const fs::path dstDir = proj / L"product" / L"app" / L"nfc_st";
        const fs::path dst = dstDir / L"nfc_st.apk";
        info(L"\u5EFA\u7ACB\u540C\u540D\uFF08\u4E0D\u5E26\u540E\u7F00\uFF09\u6587\u4EF6\u5939\uFF1A" + dstDir.wstring());
        if (!copyFileSmart(apk, dst)) return 1;
        info(L"nfc_st.apk \u5DF2\u653E\u5230\u540C\u540D\u6587\u4EF6\u5939\u4E0B\uFF1A" + dst.wstring());
        return 0;
    }
    // plan 1 (default / priority)
    fs::path p = findProp(proj / L"product");
    if (p.empty()) p = findProp(proj / L"system");
    if (p.empty()) p = findProp(proj);
    if (p.empty()) {
        const Assist c = assist(9, {L"\u4EFB\u610F\u4E00\u4E2A build.prop"}, L"");
        return c == Assist::ManualDone ? 0 : 1;
    }
    info(L"\u8865\u5230\u4EFB\u610F build.prop\uFF08\u4F18\u5148\u9009\u4E2D\uFF09\uFF1A" + p.wstring());
    upsertProps(p, TABLE(kNfc1));
    return 0;
}

int fix10(const fs::path& proj) {
    (void)proj;
    step(10, L"\u4FEE\u590D\u5F00\u673A\u6574\u4F53\u8FD0\u884C\u5361\u987F\uFF08\u4E0D\u662F\u5361\u5728\u684C\u9762\uFF09\uFF1A\u8865 vendor \u5C5E\u6027");
    const fs::path prop = resolveUserPart(L"vendor");
    if (prop.empty()) {
        const Assist a = assist(10,
            {L"\u7528\u6237\u539F\u673A vendor.img\uFF0C\u6216\u5DF2\u7528 DNA \u89E3\u5305\u597D\u7684 vendor \u76EE\u5F55\uFF08\u542B build.prop\uFF09"},
            L"vendor.img \u653E input \u540E\u4F1A\u8C03\u7528 DNA run.exe \u89E3\u5305");
        return a == Assist::ManualDone ? 0 : 1;
    }
    println(L"  \u5411 vendor/build.prop \u8FFD\u52A0 / \u8986\u76D6\u5361\u987F\u4FEE\u590D\u5C5E\u6027\uFF1A");
    upsertProps(prop, TABLE(kLagProps));
    return 0;
}

using FixFn = int (*)(const fs::path&);
static const FixFn kFixes[11] = {
    nullptr, fix1, fix2, fix3, fix4, fix5, fix6, fix7, fix8, fix9, fix10
};
static const wchar_t* kTitles[11] = {
    nullptr,
    L"\u684C\u9762\u8FDB\u4E0D\u53BB",
    L"\u5F00\u673A\u5F15\u5BFC\u9ED1\u5C4F",
    L"\u4E00\u5305\u591A\u7528\uFF1A\u6539\u8BBE\u5907\u53C2\u6570\uFF0814\u884C\uFF09",
    L"\u65E0\u6CD5\u5F55\u5C4F",
    L"\u8DF3\u8FC7\u5F00\u673A\u5F15\u5BFC",
    L"\u4FEE\u590D\u65E0\u57FA\u5E26",
    L"\u5C4F\u5E55\u5206\u8FA8\u7387\u4E0D\u5BF9",
    L"\u4FEE\u590D\u9501\u5B9A\u5237\u65B0\u7387",
    L"\u4FEE\u590D NFC",
    L"\u4FEE\u590D\u5F00\u673A\u6574\u4F53\u8FD0\u884C\u5361\u987F\uFF08\u4E0D\u662F\u5361\u5728\u684C\u9762\uFF09"
};

int applyFix(int n, const fs::path& proj) {
    // After the manual-assist rule detected NEW files in input/, actually
    // re-run this fix (up to 3 attempts) instead of just printing "retry".
    for (int attempt = 0; attempt < 3; ++attempt) {
        g_lastAssist = Assist::Skip;
        const int rc = kFixes[n](proj);
        if (rc == 0) return 0;
        if (g_lastAssist != Assist::Retry) return rc;
        info(L"\u6309 input \u76EE\u5F55\u7684\u65B0\u6587\u4EF6\u91CD\u8BD5\u7B2C " + std::to_wstring(n) +
             L" \u9879\uFF08\u7B2C " + std::to_wstring(attempt + 2) + L" \u6B21\u5C1D\u8BD5\uFF09");
    }
    return 1;
}

// ---------------------------------------------------------------- main loop
int bugfixMain(const std::vector<std::wstring>& args) {
    // Non-interactive auto mode, invoked by port.exe's post-port audit.
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] != L"--auto-identity") continue;
        const fs::path proj = (i + 1 < args.size())
            ? fs::path(args[i + 1]) : fs::path();
        const std::wstring code = (i + 2 < args.size())
            ? args[i + 2] : std::wstring();
        println(L"===== HyperPort \u7CFB\u7EDF bug \u4FEE\u590D\uFF08\u81EA\u52A8\u6A21\u5F0F\uFF09=====");
        return autoIdentityFix(proj, code);
    }
    println(L"===== HyperPort \u7CFB\u7EDF bug \u4FEE\u590D\uFF08bugfix.exe\uFF09=====");
    println(L"\u89C4\u5219\uFF1A\u6BCF\u4E2A bug \u7684\u6240\u6709\u81EA\u52A8\u60C5\u51B5\u90FD\u627E\u4E0D\u5230\u65F6\uFF0C\u4F1A\u8BF7\u4F60\u624B\u52A8\u64CD\u4F5C\uFF1B\u4F60\u63D0\u4F9B\u7684\u6587\u4EF6\u7EDF\u4E00\u653E\u5230\u7A0B\u5E8F\u540C\u7EA7\u7684 input \u76EE\u5F55\uFF08\u6CA1\u6709\u5C31\u81EA\u52A8\u521B\u5EFA\uFF09");
    const fs::path in = inputDir();
    info(L"input \u76EE\u5F55\uFF1A" + in.wstring());
    const fs::path proj = resolveProject(args);
    info(L"\u79FB\u690D\u5305\u5DE5\u7A0B\u76EE\u5F55\uFF1A" + proj.wstring());
    info(L"tools \u76EE\u5F55\uFF08Provision.apk / Nfc_st.apk / adb\uFF09\uFF1A" +
         fs::absolute(L"./tools").wstring());

    FixState st = loadState();
    if (st.count() > 0)
        info(L"\u8BFB\u5230\u4E0A\u6B21\u8FDB\u5EA6\uFF1A\u5DF2\u4FEE " + std::to_wstring(st.count()) + L" / 10 \u9879");

    for (;;) {
        println(L"\n  ============================================================");
        println(L"  \u5F53\u524D\u8FDB\u5EA6\uFF1A" + std::to_wstring(st.count()) + L" / 10");
        for (int i = 1; i <= 10; ++i)
            println(L"  [" + std::to_wstring(i) + L"] " + kTitles[i] +
                    (st.done[i] ? L"   [\u5DF2\u4FEE]" : L"   [\u672A\u4FEE]"));
        println(L"  \u8F93\u5165 1-10 \u9009\u62E9\u8981\u4FEE\u7684 bug\uFF1B\u8F93\u5165 a \u4F9D\u6B21\u4FEE\u5B8C\u5269\u4F59\u9879\uFF1B\u8F93\u5165 0 / q \u9000\u51FA\u7A0B\u5E8F");
        const std::wstring raw = readLine(L"\u8BF7\u9009\u62E9\uFF1A");
        const std::string s = trimAscii(std::string(raw.begin(), raw.end()));
        if (s.empty()) continue;
        if (s == "0" || s == "q" || s == "Q") {
            saveState(st);
            info(L"\u5DF2\u9000\u51FA\uFF1B\u672C\u6B21\u5171\u4FEE\u597D " + std::to_wstring(st.count()) +
                 L" / 10 \u9879\u3002\u8FDB\u5EA6\u5DF2\u5199\u5165 ./.hp_bugfix\uFF0C\u4E0B\u6B21\u8FD0\u884C\u53EF\u7EE7\u7EED");
            break;
        }
        if (s == "a" || s == "A") {
            for (int i = 1; i <= 10; ++i) {
                if (st.done[i]) continue;
                if (applyFix(i, proj) == 0) {
                    st.done[i] = true;
                    saveState(st);
                    info(L"\u7B2C " + std::to_wstring(i) + L" \u9879\u5DF2\u5B8C\u6210\uFF08" +
                         std::to_wstring(st.count()) + L" / 10\uFF09");
                } else warn(L"\u7B2C " + std::to_wstring(i) +
                            L" \u9879\u672C\u8F6E\u672A\u5B8C\u6210\uFF0C\u7A0D\u540E\u53EF\u518D\u9009");
            }
        } else {
            const int n = parseInt(s);
            if (n < 1 || n > 10) { warn(L"\u65E0\u6548\u9009\u62E9\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165"); continue; }
            if (st.done[n]) {
                const std::wstring b = readLine(
                    L"\u8BE5\u9879\u5DF2\u6807\u8BB0\u4E3A\u5B8C\u6210\uFF0C\u662F\u5426\u91CD\u505A\uFF1F\uFF08\u56DE\u8F66 / y = \u91CD\u505A\uFF0Cn = \u8FD4\u56DE\u83DC\u5355\uFF09\uFF1A");
                const std::string t = trimAscii(std::string(b.begin(), b.end()));
                if (!t.empty() && (t[0] == 'n' || t[0] == 'N')) continue;
            }
            if (applyFix(n, proj) == 0) {
                st.done[n] = true;
                saveState(st);
                info(L"\u7B2C " + std::to_wstring(n) + L" \u9879\u5DF2\u5B8C\u6210\uFF08" +
                     std::to_wstring(st.count()) + L" / 10\uFF09");
            } else warn(L"\u7B2C " + std::to_wstring(n) +
                        L" \u9879\u672C\u8F6E\u672A\u5B8C\u6210\uFF0C\u53EF\u653E\u597D\u6587\u4EF6\u540E\u518D\u9009");
        }
        if (st.count() == 10) {
            println(L"\n  ============================================================");
            info(L"10 \u4E2A bug \u5168\u90E8\u4FEE\u5B8C\uFF01\u7B2C\u4E00\u90E8\u5206\u7ED3\u675F\u3002");
            clearState();
            info(L"\u5DF2\u6E05\u9664\u8FDB\u5EA6\u6587\u4EF6 ./.hp_bugfix");
            break;
        }
    }
    // Same exit hook for BOTH exits (manual quit and all-10-done): ask
    // whether to repack, then run the port-like 16-18 flow.
    const int packRc = bfPackFlow(proj);
    print(L"\u6309\u56DE\u8F66\u952E\u9000\u51FA ... ");
    std::wstring dummy;
    std::getline(std::wcin, dummy);
    return packRc;
}

} // namespace

int main() {
    _setmode(_fileno(stdout), _O_U16TEXT);
    _setmode(_fileno(stdin),  _O_U16TEXT);
    // Dependency-free command line tokenizer (no shellapi.h needed).
    std::vector<std::wstring> args;
    {
        std::wstring cl = GetCommandLineW();
        std::vector<std::wstring> toks;
        std::wstring cur;
        bool quoted = false;
        for (size_t i = 0; i < cl.size(); ++i) {
            const wchar_t c = cl[i];
            if (c == L'"') { quoted = !quoted; continue; }
            if (!quoted && (c == L' ' || c == L'\t')) {
                if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
                continue;
            }
            cur += c;
        }
        if (!cur.empty()) toks.push_back(cur);
        for (size_t i = 1; i < toks.size(); ++i) args.push_back(toks[i]);
    }
    int rc = 0;
    try { rc = bugfixMain(args); }
    catch (const std::exception& e) {
        println(L"[\u5F02\u5E38] " + acpToWide(e.what()));
        rc = 1;
    } catch (...) { println(L"[\u672A\u77E5\u5F02\u5E38]"); rc = 1; }
    return rc;
}
