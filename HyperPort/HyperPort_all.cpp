// =============================================================
// HyperPort / HyperPort_all.cpp  --  Step 1: image extraction & unpack
// C++20, Windows (MSVC / MinGW-w64)
//
// [Encoding: GBK + UTF-8 compatible]
//   This file is 100% ASCII. Every Chinese UI string is written as
//   L"\uXXXX" escapes; comments are ASCII English. Therefore saving
//   this .cpp as GBK or UTF-8 (with or without BOM) produces exactly
//   the same bytes and exactly the same compiled behaviour. No /utf-8,
//   no BOM, no code-page assumption on the source file is needed.
//   At runtime stdin/stdout are switched to UTF-16 (_O_U16TEXT) and
//   wide streams talk to the console in UTF-16, so a console using
//   CP 936 (GBK) or CP 65001 (UTF-8) both show Chinese correctly.
//   Paths use std::wstring / std::filesystem::path (UTF-16) and all
//   child processes are started with CreateProcessW, so Chinese file
//   names work under both code pages as well.
//
// Layout (relative to the exe working directory):
//   ./source/                     ROM zip packages
//   ./tools/payload_dumper-win32.exe / payload_dumper-win64.exe
//   ./tools/DNA/run.exe
//   ./output/                     the extracted partition .img files
//                                 (6 on modern ROMs, 2-5 on Android <= 7.1)
// Build (one program, three translation units):
//   g++ -std=c++20 -static -static-libgcc -static-libstdc++
//       start.cpp usePD.cpp useDNA.cpp -o HyperPort.exe
//   The -static flags remove libgcc_s_seh-1.dll / libstdc++-6.dll /
//   libwinpthread-1.dll dependencies, so the exe runs on other PCs.
//   See README.md for Dev-C++ GUI settings and fix_dll.cmd.
// =============================================================

// ---- Windows SDK macro hygiene -------------------------------------------
// MinGW-w64 / MSVC <windows.h> pulls in rpcndr.h, which defines MIDL type
// macros (hyper / small / boolean / interface, plus min / max on some SDKs).
// They silently replace ordinary C++ identifiers. Suppress them right after
// the include so local names such as `hyper` stay intact.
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
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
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

void print(const std::wstring& s) { std::wcout << s << std::flush; }
void println(const std::wstring& s) { std::wcout << s << L'\n' << std::flush; }

std::wstring readLine(const std::wstring& prompt) {
    print(prompt);
    std::wstring line;
    std::getline(std::wcin, line);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    return line;
}

const std::wstring kImgs[] = {
    L"system.img", L"vendor.img", L"system_ext.img",
    L"mi_ext.img", L"product.img", L"odm.img"
};

std::wstring lowerAscii(std::wstring s) {
    for (wchar_t& c : s)
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return s;
}

bool endsWithW(const std::wstring& s, const std::wstring& suf) {
    return suf.size() <= s.size() &&
           s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

std::wstring joinW(const std::vector<std::wstring>& v) {
    std::wstring r;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) r += L", ";
        r += v[i];
    }
    return r;
}

// Forward declarations (definitions follow the partition tables below).
std::vector<std::wstring> requiredImgNames();
std::vector<std::wstring> missingRequiredImgs(const fs::path& dir);

// GATE helper. This used to iterate ALL six kImgs, which blocked every
// Android <= 7.1 ROM (only system.img) and every partial images-zip before
// DNA was ever reached. It now reports ONLY the REQUIRED set (system by
// default, overridable with HP_PART_REQUIRED). Every "may we continue?"
// decision must go through this, never through a bare kImgs loop.
std::vector<std::wstring> missingImgs(const fs::path& dir) {
    return missingRequiredImgs(dir);
}

// ---- super.img / dynamic partitions --------------------------------------
// MUTUAL EXCLUSION IS ONLY AT THE tgz/images/ LEVEL:
//   A fastboot (tgz) ROM ships EITHER one super.img OR six loose .img files.
//   If super.img is present in images/, there is no loose system_ext.img
//   beside it, because the logical partitions live INSIDE super.
// It does NOT apply after DNA unpacks super: system_ext may well appear
// then, and Android-10 launch devices legitimately have NO system_ext at
// all. So system_ext is OPTIONAL, never required.
//   required : system                                 (1)
//   optional : vendor, product, odm, system_ext, mi_ext
// vendor/product/odm are OPTIONAL because AOSP only introduced vendor in
// API 26 (Android 8.0) and product in API 28 (Android 9): a 7.1-or-older
// ROM genuinely has none of them. When they ARE present they still get
// folded into /system/system by the srcApi merge plan.
// HP_PART_REQUIRED restores the old strict set, e.g.
//   HP_PART_REQUIRED=system,vendor,product,odm
// Always judge by NAME, never by "how many folders exist".
const std::wstring kPartsRequired[] = {
    L"system"
};
const std::wstring kPartsOptional[] = {
    L"vendor", L"product", L"odm", L"system_ext", L"mi_ext"
};

// All 6 known partition names: used by prune so an optional system_ext
// produced by unpacking super is NEVER deleted as "extra".
bool isPartName(std::wstring n) {
    n = lowerAscii(n);
    for (const auto& x : kPartsRequired) if (n == x) return true;
    for (const auto& x : kPartsOptional)  if (n == x) return true;
    return false;
}
std::vector<std::wstring> requiredParts() {
    const char* e = std::getenv("HP_PART_REQUIRED");
    if (!e || !*e) {
        return {kPartsRequired,
                kPartsRequired + sizeof(kPartsRequired) / sizeof(kPartsRequired[0])};
    }
    std::vector<std::wstring> v;
    std::string tok;
    const std::string cur = std::string(e) + ",";
    for (char c : cur) {
        if (c == ',' || c == ' ' || c == ';' || c == '\t') {
            if (!tok.empty()) {
                std::wstring w(tok.begin(), tok.end());
                w = lowerAscii(w);
                if (isPartName(w)) v.push_back(w);
                tok.clear();
            }
        } else tok += c;
    }
    if (v.empty())
        return {kPartsRequired,
                kPartsRequired + sizeof(kPartsRequired) / sizeof(kPartsRequired[0])};
    return v;
}
bool isRequiredPart(std::wstring n) {
    n = lowerAscii(n);
    for (const auto& x : requiredParts()) if (n == x) return true;
    return false;
}
// An odm that happens to sit next to a bare system half belongs to the same
// legacy ROM: tolerate it (it is still optional, never demanded, and it gets
// folded into /system/system when the target predates API 28).
bool legacySetComplete(const std::vector<std::wstring>& present) {
    for (const auto& x : requiredParts()) {
        bool ok = false;
        for (const auto& p : present) if (p == x) ok = true;
        if (!ok) return false;
    }
    return true;
}
std::wstring requiredPartsText() {
    std::wstring r;
    for (const auto& x : requiredParts()) {
        if (!r.empty()) r += L" / ";
        r += x;
    }
    return r;
}
std::size_t requiredPartCount() { return requiredParts().size(); }

// ---- partition-name based image helpers ----------------------------------
// Old ROMs (Android 7.x and earlier) ship FEWER than six images, so every PD
// judgement is made by NAME against the partition table above (kPartsRequired
// / kPartsOptional / requiredParts), never by counting files. "super" is a
// container, not a partition image, so it is skipped by isKnownPartImg.
std::wstring imgStem(std::wstring n) {
    n = lowerAscii(n);
    if (n.size() > 4 && n.compare(n.size() - 4, 4, L".img") == 0)
        n = n.substr(0, n.size() - 4);
    return n;
}
std::vector<std::wstring> requiredImgNames() {
    std::vector<std::wstring> v;
    for (const auto& p : requiredParts()) v.push_back(p + L".img");
    return v;
}
// All SIX known partition image names (required + optional). tar / PowerShell
// extractors enumerate this list so vendor/product/odm/system_ext/mi_ext are
// still pulled out when present, yet a missing one is never a hard failure.
std::vector<std::wstring> allKnownImgNames() {
    std::vector<std::wstring> v;
    for (const auto& p : kPartsRequired) v.push_back(p + L".img");
    for (const auto& p : kPartsOptional)  v.push_back(p + L".img");
    return v;
}
std::vector<std::wstring> missingRequiredImgs(const fs::path& dir) {
    std::vector<std::wstring> miss;
    std::error_code ec;
    for (const auto& n : requiredImgNames()) {
        if (!fs::is_regular_file(dir / n, ec)) miss.push_back(n);
        ec.clear();
    }
    return miss;
}
bool isKnownPartImg(const std::wstring& fileName) {
    const std::wstring stem = imgStem(fileName);
    if (stem.empty() || stem == L"super") return false;
    return isPartName(stem);
}
std::wstring requireText() {
    std::wstring t;
    for (const auto& n : requiredImgNames()) {
        if (!t.empty()) t += L", ";
        t += n;
    }
    return t;
}
bool isIoDirName(std::wstring n) {
    n = lowerAscii(n);
    static const std::wstring v[] = {
        L"dna_input", L"dna_in", L"input", L"in",
        L"dna_output", L"dna_out", L"output", L"out" };
    for (const auto& x : v) if (n == x) return true;
    return false;
}
std::vector<std::wstring> missingPartDirs(const fs::path& dir) {
    std::vector<std::wstring> miss;
    std::error_code ec;
    for (const auto& n : requiredParts()) {
        if (!fs::is_directory(dir / n, ec)) miss.push_back(n);
        ec.clear();
    }
    return miss;
}
std::vector<std::wstring> missingPartImgs(const fs::path& dir) {
    std::vector<std::wstring> miss;
    std::error_code ec;
    for (const auto& n : requiredParts()) {
        const std::wstring f = n + L".img";
        if (!fs::is_regular_file(dir / f, ec)) miss.push_back(f);
        ec.clear();
    }
    return miss;
}
// Delete folders / loose .img that are NOT one of the 6 known partitions
// (4 required + system_ext/mi_ext optional). system_ext appearing after
// unpacking super is kept, not deleted.
// IO folders are never touched. super.img itself is kept (source material).
std::vector<std::wstring> pruneExtraParts(const fs::path& root) {
    std::vector<std::wstring> deleted;
    std::vector<fs::path> victims;
    std::error_code ec;
    for (fs::directory_iterator
             it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const std::wstring n = p.filename().wstring();
        bool isDir = false, isFile = false;
        if (it->is_directory(ec)) isDir = true;
        ec.clear();
        if (!isDir && it->is_regular_file(ec)) isFile = true;
        ec.clear();
        if (isDir) {
            if (!isIoDirName(n) && !isPartName(n)) victims.push_back(p);
        } else if (isFile) {
            const std::wstring lo = lowerAscii(n);
            if (lo.size() > 4 && lo.substr(lo.size() - 4) == L".img") {
                const std::wstring stem = lo.substr(0, lo.size() - 4);
                if (!isPartName(stem) && stem != L"super")
                    victims.push_back(p);
            }
        }
    }
    for (const auto& v : victims) {
        deleted.push_back(v.filename().wstring());
        fs::remove_all(v, ec);
        ec.clear();
    }
    return deleted;
}


// Where the partition images to feed DNA live. payload_dumper now writes into
// ./output. First directory holding the whole REQUIRED set wins (extract has
// priority); old ROMs hold fewer than six.
fs::path resolveImgSource() {
    fs::path best;
    std::size_t bestCount = 0;
    for (const auto& c : {fs::path(L"./tools/extract"),
                          fs::path(L"/tools/extract"),
                          fs::path(L"./extract"),
                          fs::path(L"./output")}) {
        // E3: only the REQUIRED set gates. A directory with just system.img
        // (+ optionally vendor.img) is a perfectly valid Android <= 7.1 ROM.
        if (!missingRequiredImgs(c).empty()) continue;
        std::error_code ec;
        std::size_t cnt = 0;
        for (const auto& n : allKnownImgNames())
            if (fs::is_regular_file(c / n, ec)) ++cnt;
        // First candidate wins a tie (extract has priority). When two dirs
        // are both valid, prefer the one holding more known partitions.
        if (cnt > bestCount) { bestCount = cnt; best = c; }
    }
    return best;
}

void clearExtractDir() {
    std::error_code ec;
    for (const auto& c : {fs::path(L"./tools/extract"),
                          fs::path(L"/tools/extract"),
                          fs::path(L"./extract")})
        fs::remove_all(c, ec);
    ec.clear();
}

// Move a file; fall back to copy+delete when a cross-volume rename fails.
bool moveFile(const fs::path& from, const fs::path& to,
              bool consumeSource) {
    std::error_code ec;
    if (fs::exists(to, ec)) fs::remove(to, ec);
    ec.clear();
    if (consumeSource) {
        fs::rename(from, to, ec);
        if (!ec) return true;
        ec.clear();
    }
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    ec.clear();
    if (consumeSource) fs::remove(from, ec);
    return true;
}

// Child-process timeout. 1 hour matches the pack/unpack monitor timeouts.
// HP_PROC_TIMEOUT_MS only overrides for slow machines / automated tests.
constexpr DWORD kDefaultProcTimeoutMs = 3600000UL;   // 1 h
constexpr DWORD kDefaultCaptureTimeoutMs = 3600000UL; // 1 h (list/extract helpers)
constexpr DWORD kHourMs = 3600000UL;
// port.exe is interactive: 8h by default, NOT the generic 1h.
constexpr DWORD kDefaultInteractiveTimeoutMs = 28800000UL;  // 8 h
constexpr int kTimeoutExit = 124;

DWORD envTimeoutMs(const char* name, DWORD fallback) {
    if (const char* e = std::getenv(name)) {
        const long long v = std::atoll(e);
        if (v >= 1000 && v <= 86400000LL) return (DWORD)v;
    }
    return fallback;
}
DWORD procTimeoutMs()    { return envTimeoutMs("HP_PROC_TIMEOUT_MS",    kDefaultProcTimeoutMs); }
DWORD captureTimeoutMs() { return envTimeoutMs("HP_CAPTURE_TIMEOUT_MS", kDefaultCaptureTimeoutMs); }

// Dedicated ceiling for the INTERACTIVE port.exe child.
//   default                      -> 8 h
//   HP_PORT_TIMEOUT_MS=<ms>      -> explicit ceiling (>=1000, <=24h)
//   HP_PORT_NO_TIMEOUT=1         -> INFINITE (hourly reminders still print)
// Never call procTimeoutMs() for it: that 1h would stack with port.exe's own
// step-16 packing 1h and kill a perfectly healthy interactive session.
DWORD interactivePortTimeoutMs() {
    if (const char* e = std::getenv("HP_PORT_NO_TIMEOUT")) {
        if (std::atoi(e) == 1) return INFINITE;
    }
    return envTimeoutMs("HP_PORT_TIMEOUT_MS", kDefaultInteractiveTimeoutMs);
}

// Launch a process with a UTF-16 command line and wait for it.
//
// timeoutMs == 0            -> generic 1h (payload_dumper / tar / 7z / PS)
// remindEachMs > 0          -> INTERACTIVE mode: wait in chunks, print a
//                              reminder at every whole hour, kill only at
//                              timeoutMs (8h default) or never if INFINITE.
// On timeout kill the child and return 124 so callers can write a FAILED
// resume checkpoint.
int runAndWait(const std::wstring& app, const std::wstring& cmdLine,
               DWORD timeoutMs = 0, DWORD remindEachMs = 0,
               const std::wstring& childLabel = L"port.exe") {
    const bool interactive = (remindEachMs > 0);
    const bool infinite    = (timeoutMs == INFINITE);
    if (timeoutMs == 0) timeoutMs = procTimeoutMs();   // default: 1h helpers
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    const BOOL ok = CreateProcessW(app.empty() ? nullptr : app.c_str(),
                                   cmd.data(), nullptr, nullptr, FALSE,
                                   0, nullptr, nullptr, &si, &pi);
    if (!ok) return -1;

    DWORD code = 0;
    bool killed = false;
    if (!interactive) {
        // ---- generic helper: plain 1h, no hourly chatter ----
        if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_TIMEOUT)
            killed = true;
        else
            GetExitCodeProcess(pi.hProcess, &code);
    } else {
        // ---- interactive port.exe: chunked wait + whole-hour reminders ----
        unsigned long long elapsed = 0;
        int hoursShown = 0;
        for (;;) {
            DWORD chunk = remindEachMs;
            if (!infinite) {
                const unsigned long long left =
                    (timeoutMs > elapsed) ? (timeoutMs - elapsed) : 0ULL;
                if (left == 0ULL) { killed = true; break; }
                if ((unsigned long long)chunk > left) chunk = (DWORD)left;
            }
            if (WaitForSingleObject(pi.hProcess, chunk) == WAIT_OBJECT_0) {
                GetExitCodeProcess(pi.hProcess, &code);
                break;
            }
            elapsed += chunk;
            const int h = (int)(elapsed / kHourMs);
            if (h > hoursShown) {
                hoursShown = h;
                println(L"[\u4EA4\u4E92] " + childLabel + L" \u5DF2\u8FD0\u884C " +
                        std::to_wstring(h) +
                        (childLabel == L"port.exe"
                             ? L" \u5C0F\u65F6\uFF0C\u4ECD\u5728\u7B49\u5F85\u7528\u6237\u64CD\u4F5C\uFF08\u7B2C13\u6B65\u624B\u52A8\u8F93\u5165 / \u7B2C16\u6B65\u6253\u5305 / \u7B2C17\u6B65\u5B89\u88C5 DSU \u540E\u56DE\u8F66\uFF09\uFF1B"
                             : L" \u5C0F\u65F6\uFF0C\u4ECD\u5728\u7B49\u5F85\u7528\u6237\u64CD\u4F5C\uFF08\u5FAA\u73AF\u9009 bug / \u624B\u52A8\u628A\u6587\u4EF6\u653E\u8FDB input / \u7B49\u5F85 DNA \u89E3\u5305\uFF09\uFF1B"));
                if (infinite) {
                    println(L"      \u4EA4\u4E92\u8FDB\u7A0B\u5F53\u524D\u4E3A\u65E0\u5F3A\u5236\u4E0A\u9650\uFF08HP_PORT_NO_TIMEOUT=1\uFF09\uFF0C\u4E0D\u4F1A\u88AB\u901A\u7528 1 \u5C0F\u65F6\u8BEF\u6740\uFF1B\u4ECD\u4F1A\u6BCF\u5C0F\u65F6\u63D0\u9192");
                } else {
                    const unsigned long long totalH = timeoutMs / kHourMs;
                    const unsigned long long leftH =
                        (timeoutMs > elapsed) ? ((timeoutMs - elapsed) / kHourMs) : 0ULL;
                    println(L"      \u4EA4\u4E92\u8FDB\u7A0B\u72EC\u7ACB\u4E0A\u9650 " + std::to_wstring(totalH) +
                            L" \u5C0F\u65F6\uFF08\u975E\u901A\u7528 1 \u5C0F\u65F6\uFF09\uFF0C\u5269\u4F59\u7EA6 " +
                            std::to_wstring(leftH) + L" \u5C0F\u65F6\uFF1B\u5185\u5C42\u7B2C16\u6B65\u6253\u5305\u7684 1 \u5C0F\u65F6\u4E0D\u53D7\u5F71\u54CD");
                }
            }
            if (!infinite && elapsed >= timeoutMs) { killed = true; break; }
        }
    }

    if (killed) {
        const unsigned long long mins =
            infinite ? 0ULL : (unsigned long long)(timeoutMs / 60000);
        println(L"[\u8D85\u65F6] \u5B50\u8FDB\u7A0B\u8D85\u8FC7 " + std::to_wstring(mins) +
                L" \u5206\u949F\u672A\u9000\u51FA\uFF0C\u5DF2 TerminateProcess \u5F3A\u5236\u7EC8\u6B62\uFF1A" +
                (app.empty() ? cmdLine : app));
        if (interactive)
            println(L"      \uFF08\u8FD9\u662F " + childLabel +
                    L" \u4EA4\u4E92\u4E0A\u9650\uFF0C\u4E0D\u662F\u901A\u7528 1 \u5C0F\u65F6\uFF1B\u53EF\u7528 HP_PORT_TIMEOUT_MS / HP_PORT_NO_TIMEOUT=1 \u8C03\u6574\uFF09");
        TerminateProcess(pi.hProcess, (UINT)kTimeoutExit);
        WaitForSingleObject(pi.hProcess, 10000);   // let the kill land
        code = (DWORD)kTimeoutExit;
        println(L"      \u4E2D\u65AD\u8BB0\u5F55\u5DF2\u4FDD\u7559\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u4ECE\u4E2D\u65AD\u5904\u7EE7\u7EED");
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

// --- Windows system tool lookup -------------------------------------------
// Win10 1803+ ships tar.exe (bsdtar/libarchive) in System32; Win10 22H2
// always has it. Resolve by ABSOLUTE path so PATH edits / WOW64 redirection
// / a "powershell.exe" name collision in the working dir cannot break us.
std::wstring systemTool(const std::wstring& rel) {
    std::error_code ec;
    // WOW64: a 32-bit process cannot see System32\tar.exe by that name.
    // "Sysnative" bypasses file-system redirection. On a 64-bit process
    // this folder does not exist and is simply skipped.
    if (const wchar_t* wr = _wgetenv(L"SystemRoot")) {
        if (*wr) {
            const fs::path p = fs::path(wr) / L"Sysnative" / rel;
            if (fs::exists(p, ec)) return p.wstring();
            ec.clear();
        }
    }
    wchar_t sys[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const fs::path p = fs::path(sys) / rel;
        if (fs::exists(p, ec)) return p.wstring();
        ec.clear();
    }
    if (const wchar_t* wr = _wgetenv(L"SystemRoot")) {
        if (*wr) {
            const fs::path p = fs::path(wr) / L"System32" / rel;
            if (fs::exists(p, ec)) return p.wstring();
            ec.clear();
        }
    }
    return rel;    // last resort: let CreateProcessW search PATH
}

// ---------------------------------------------------------------- DNA launcher
// DNA run.exe resolves local/set/setup.json, DNA_* projects and helper
// scripts relative to ITS OWN FOLDER. Inheriting HyperPort's cwd makes it
// print "error" in its new console. Always use an absolute exe path and set
// lpCurrentDirectory to the exe folder.
[[maybe_unused]] constexpr DWORD kDnaProbeMs = 1500;

[[maybe_unused]] std::wstring dnaErrText(DWORD e) {
    switch (e) {
        case 2:   return std::wstring(L"ERROR_FILE_NOT_FOUND\uFF1A\u627E\u4E0D\u5230 run.exe\uFF08\u8DEF\u5F84\u4E0D\u5BF9\u6216\u6587\u4EF6\u88AB\u79FB\u52A8\uFF09");
        case 3:   return std::wstring(L"ERROR_PATH_NOT_FOUND\uFF1A\u8DEF\u5F84\u4E0D\u5B58\u5728");
        case 5:   return std::wstring(L"ERROR_ACCESS_DENIED\uFF1A\u62D2\u7EDD\u8BBF\u95EE\uFF08\u53EF\u80FD\u88AB Defender / SmartScreen \u62E6\u622A\uFF0C\u6216\u9700\u8981\u7BA1\u7406\u5458\u6743\u9650\uFF09");
        case 193: return std::wstring(L"ERROR_BAD_EXE_FORMAT\uFF1A\u4E0D\u662F\u6709\u6548\u7684 Win32 \u7A0B\u5E8F\uFF08\u53EF\u80FD\u662F .bat/.cmd \u811A\u672C\u3001\u4F4D\u6570\u4E0D\u5339\u914D\u6216\u6587\u4EF6\u635F\u574F\uFF09");
        case 216: return std::wstring(L"ERROR_EXE_MACHINE_TYPE_MISMATCH\uFF1A\u7A0B\u5E8F\u4F4D\u6570\u4E0E\u7CFB\u7EDF\u4E0D\u5339\u914D");
        case 267: return std::wstring(L"ERROR_DIRECTORY\uFF1A\u76EE\u5F55\u540D\u65E0\u6548");
        case 740: return std::wstring(L"ERROR_ELEVATION_REQUIRED\uFF1A\u9700\u8981\u4EE5\u7BA1\u7406\u5458\u8EAB\u4EFD\u8FD0\u884C");
        default:  return std::wstring(L"Win32 \u9519\u8BEF\u7801 ") + std::to_wstring(e);
    }
}

[[maybe_unused]] std::wstring resolveDnaExe(const std::vector<fs::path>& hints) {
    std::error_code ec;
    std::vector<fs::path> c;
    for (const auto& h : hints) if (!h.empty()) c.push_back(h);
    c.push_back(fs::path(L"./tools/DNA/run.exe"));
    c.push_back(fs::path(L"tools/DNA/run.exe"));
    c.push_back(fs::path(L"./DNA/run.exe"));
    c.push_back(fs::path(L"./tools/DNA/Run.exe"));
    wchar_t mod[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, mod, MAX_PATH) && *mod) {
        const fs::path d = fs::path(mod).parent_path();
        c.push_back(d / L"tools/DNA/run.exe");
        c.push_back(d / L"DNA/run.exe");
        c.push_back(d / L"run.exe");
    }
    for (const auto& p : c) {
        if (!fs::is_regular_file(p, ec)) { ec.clear(); continue; }
        return fs::absolute(p, ec).lexically_normal().wstring();
    }
    return {};
}

struct DnaLaunch {
    bool started = false, exitedEarly = false, windowKept = false;
    DWORD exitCode = 0, lastError = 0;
    std::wstring exe, workDir, method, attempts;
};

[[maybe_unused]] DnaLaunch launchDna(const std::wstring& exe,
                                    DWORD flags = CREATE_NEW_CONSOLE) {
    DnaLaunch r;
    r.exe = exe;
    std::error_code ec;
    r.workDir = fs::absolute(fs::path(exe).parent_path(), ec)
                   .lexically_normal().wstring();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    auto finish = [&](PROCESS_INFORMATION& p) {
        // A launcher-style run.exe may legitimately spawn the UI and exit.
        // Early exit is therefore a HINT, not a hard failure.
        if (WaitForSingleObject(p.hProcess, kDnaProbeMs) == WAIT_OBJECT_0) {
            DWORD code = 0;
            if (GetExitCodeProcess(p.hProcess, &code)) {
                r.exitedEarly = true;
                r.exitCode = code;
            }
        }
        CloseHandle(p.hThread);
        CloseHandle(p.hProcess);
    };

    // 1) Normal case: run.exe is a real PE.
    {
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + exe + L"\"";
        if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                           flags, nullptr, r.workDir.c_str(), &si, &pi)) {
            r.started = true; r.method = L"direct";
            finish(pi);
            return r;
        }
        r.lastError = GetLastError();
        r.attempts += L"direct:" + std::to_wstring(r.lastError) + L" ";
    }

    // 2) Script / batch wrapper (ERROR_BAD_EXE_FORMAT = 193). Use /k so the
    //    console STAYS OPEN when DNA prints "error" and exits -- otherwise
    //    the user never gets to read the actual error text.
    {
        std::wstring comspec;
        if (const wchar_t* cs = _wgetenv(L"COMSPEC")) comspec = cs;
        if (comspec.empty()) comspec = L"cmd.exe";
        // One quoted command, NOT the over-quoted /k ""exe"" form: cmd parses
        // double-double quotes badly when the path contains spaces and prints
        // an error instead of starting DNA.
        std::wstring cmd = L"\"" + comspec + L"\" /d /k \"" + exe + L"\"";
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(comspec.c_str(), cmd.data(), nullptr, nullptr,
                           FALSE, flags, nullptr, r.workDir.c_str(),
                           &si, &pi)) {
            r.started = true; r.method = L"cmd-k";
            r.windowKept = true;
            r.exitedEarly = false;      // cmd /k stays alive on purpose
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return r;
        }
        r.attempts += L"cmd-k:" +
                      std::to_wstring(GetLastError()) + L" ";
    }

    // 3) Let the Shell decide (file associations / SmartScreen).
    {
        HINSTANCE h = ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr,
                                    r.workDir.c_str(), SW_SHOW);
        if (reinterpret_cast<std::intptr_t>(h) > 32) {
            r.started = true; r.method = L"shell";
            return r;
        }
        r.attempts += L"shell:" +
                      std::to_wstring((unsigned long long)(std::intptr_t)h) +
                      L" ";
    }

    // 4) ERROR_ELEVATION_REQUIRED / Defender: ask for elevation.
    {
        HINSTANCE h = ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr,
                                    r.workDir.c_str(), SW_SHOW);
        if (reinterpret_cast<std::intptr_t>(h) > 32) {
            r.started = true; r.method = L"runas";
            return r;
        }
        r.attempts += L"runas:" +
                      std::to_wstring((unsigned long long)(std::intptr_t)h) +
                      L" ";
    }
    return r;
}

// Run a child process with stdout+stderr redirected into a file.
int runCaptureToFile(const std::wstring& app, const std::wstring& cmdLine,
                     const fs::path& out) {
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    ec.clear();
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    const std::wstring outW = out.wstring();
    const HANDLE h = CreateFileW(outW.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                 &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return -1;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = h;
    si.hStdError  = h;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    const BOOL ok = CreateProcessW(app.empty() ? nullptr : app.c_str(),
                                   cmd.data(), nullptr, nullptr, TRUE,
                                   0, nullptr, nullptr, &si, &pi);
    if (!ok) { CloseHandle(h); return -1; }
    CloseHandle(h);                    // child owns its duplicate
    const DWORD timeoutMs = captureTimeoutMs();
    DWORD code = 0;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_TIMEOUT) {
        println(L"[\u8D85\u65F6] \u8F85\u52A9\u5B50\u8FDB\u7A0B\u8D85\u8FC7 " +
                std::to_wstring((unsigned long long)(timeoutMs / 60000)) +
                L" \u5206\u949F\u672A\u9000\u51FA\uFF0C\u5DF2 TerminateProcess \u5F3A\u5236\u7EC8\u6B62");
        TerminateProcess(pi.hProcess, (UINT)kTimeoutExit);
        WaitForSingleObject(pi.hProcess, 10000);
        code = (DWORD)kTimeoutExit;
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

// bsdtar prints entry names using the console code page. CP_ACP handles
// plain ASCII (all normal ROM entries) and Chinese names alike.
std::wstring readAcpFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return L"";
    const std::string b((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
    if (b.empty()) return L"";
    const int n = MultiByteToWideChar(CP_ACP, 0, b.data(), (int)b.size(),
                                      nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, b.data(), (int)b.size(), w.data(), n);
    return w;
}


// Print a concrete checklist so a DNA "error" is actionable instead of a
// bare "launch failed". Inline strings: this helper lives in COMMON and is
// compiled into every translation unit, which have different msg namespaces.
[[maybe_unused]] void printDnaLaunchDiag(const std::wstring& exe,
                                         const std::wstring& workDir,
                                         const fs::path& base) {
    println(L"[\u8BCA\u65AD] DNA \u542F\u52A8\u73AF\u5883\u81EA\u68C0\uFF1A");
    println(L"      run.exe\uFF1A" + exe);
    println(L"      \u5DE5\u4F5C\u76EE\u5F55\uFF1A" + workDir);
    std::error_code ec;
    const fs::path cfg = fs::path(workDir) / L"local/set/setup.json";
    println(L"      local/set/setup.json\uFF1A" +
            (fs::exists(cfg, ec) ? std::wstring(L"OK") :
                                   std::wstring(L"MISSING")));
    ec.clear();
    println(L"      DNA \u540C\u7EA7\u76EE\u5F55\uFF1A" + base.wstring() +
            (fs::exists(base, ec) ? std::wstring(L"  (OK)") :
                                    std::wstring(L"  (MISSING)")));
    println(L"      \u82E5 DNA \u7A97\u53E3\u91CC\u51FA\u73B0 error\uFF0C\u8BF7\u5148\u786E\u8BA4\u6CA1\u6709\u53E6\u4E00\u4E2A run.exe \u5B9E\u4F8B\u5728\u8FD0\u884C\uFF08\u91CD\u590D\u542F\u52A8\u6700\u5E38\u89C1\uFF09");
}

} // namespace

// ---------------------------------------------------------------- resume state
// Shared checkpoint: HyperPort.exe and port.exe both read/write ./.hp_resume,
// so an interrupted run can be picked up on the next launch.
namespace resume {

const fs::path kFile = L"./.hp_resume";

inline std::string rsToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
                                      nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
                        s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring rsFromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(),
                                      nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

struct State {
    std::wstring phase, stage, zip, project, code, zipOut, status, note;
    int step = 0;
    bool exists = false;
};

inline State load() {
    State s;
    std::ifstream f(kFile, std::ios::binary);
    if (!f) return s;
    const std::string bytes((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());
    f.close();
    std::istringstream is(bytes);
    std::string line;
    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t p = line.find('=');
        if (p == std::string::npos) continue;
        const std::string k = line.substr(0, p), v = line.substr(p + 1);
        if (k == "step") { try { s.step = std::stoi(v); } catch (...) {} }
        else {
            const std::wstring w = rsFromUtf8(v);
            if      (k == "phase")   s.phase   = w;
            else if (k == "stage")   s.stage   = w;
            else if (k == "zip")     s.zip     = w;
            else if (k == "project") s.project = w;
            else if (k == "code")    s.code    = w;
            else if (k == "zipOut")  s.zipOut  = w;
            else if (k == "status")  s.status  = w;
            else if (k == "note")    s.note    = w;
        }
    }
    s.exists = true;
    return s;
}

inline void save(const State& s) {
    std::ofstream f(kFile, std::ios::binary | std::ios::trunc);
    if (!f) return;
    auto put = [&](const char* k, const std::wstring& v) {
        f << k << "=" << rsToUtf8(v) << "\n";
    };
    put("phase", s.phase);   put("stage", s.stage); put("zip", s.zip);
    put("project", s.project); put("code", s.code); put("zipOut", s.zipOut);
    put("status", s.status); put("note", s.note);
    f << "step=" << s.step << "\n";
}

inline void clear() { std::error_code ec; fs::remove(kFile, ec); }

inline std::wstring describe(const State& s) {
    std::wstring r;
    if (s.phase == L"PORT") {
        r = L"\u79FB\u690D\u6B65\u9AA4 port.exe \u7B2C " + std::to_wstring(s.step) + L" \u6B65";
        if (!s.project.empty()) r += L"\uFF0C\u5DE5\u7A0B\uFF1A" + s.project;
    } else if (s.stage == L"PD") {
        r = L"payload \u5168\u91CF\u89E3\u538B\uFF08usePD\uFF09";
        if (!s.zip.empty()) r += L"\uFF0C\u5305\uFF1A" + s.zip;
    } else if (s.stage == L"DNA") {
        r = L"DNA \u89E3\u538B\u955C\u50CF\uFF08useDNA\uFF09";
    } else {
        r = L"\u9009\u5305 / \u6821\u9A8C\u9636\u6BB5";
    }
    if      (s.status == L"FAILED")  r += L"\uFF08\u4E0A\u6B21\u8FD0\u884C\u5931\u8D25\uFF09";
    else if (s.status == L"RUNNING") r += L"\uFF08\u4E0A\u6B21\u8FD0\u884C\u4E2D\u65AD\uFF09";
    else if (s.status == L"NEW")     r += L"\uFF08\u4E0A\u6B21\u521A\u542F\u52A8\uFF09";
    if (!s.note.empty()) r += L"\uFF0C\u539F\u56E0\uFF1A" + s.note;
    return r;
}

inline bool ask(const State& s) {
    println(L"[\u6062\u590D] \u68C0\u6D4B\u5230\u4E0A\u6B21\u8FD0\u884C\u672A\u5B8C\u6210\uFF1A" + describe(s));
    println(L"      \u8BB0\u5F55\u6587\u4EF6\uFF1A" + kFile.wstring());
    const std::wstring a = readLine(
        L"\u662F\u5426\u4ECE\u4E2D\u65AD\u5904\u7EE7\u7EED\uFF1F\uFF08\u56DE\u8F66=\u7EE7\u7EED\uFF0C\u8F93\u5165 n = \u4ECE\u5934\u91CD\u65B0\u5F00\u59CB\uFF09\uFF1A");
    return !(a == L"n" || a == L"N");
}

} // namespace resume

#include <chrono>
#include <thread>

extern int runUseDNA();   // useDNA.cpp

namespace msg_pd {
constexpr auto DIRECT_ZIP = L"[STEP] payload_dumper \u76F4\u63A5\u63A5\u6536\u5B8C\u6574 zip \u5361\u5237\u5305\uFF08\u5305\u5185 payload.bin\uFF09\uFF0C\u65E0\u9700\u9884\u5148\u89E3\u538B\u6216\u88C1\u526A";
constexpr auto DIRECT_BIN = L"[STEP] \u8F93\u5165\u4E3A\u72EC\u7ACB payload.bin \u6587\u4EF6\uFF0C\u76F4\u63A5\u4EA4\u7ED9 payload_dumper";
constexpr auto TITLE     = L"===== usePD.cpp\uFF1Apayload \u5168\u91CF\u89E3\u5305 =====";
constexpr auto DETECT    = L"[STEP] \u6B63\u5728\u68C0\u6D4B\u7CFB\u7EDF\u4F4D\u6570\uFF0832 \u4F4D / 64 \u4F4D\uFF09...";
constexpr auto IS64      = L"\u68C0\u6D4B\u7ED3\u679C\uFF1A64 \u4F4D\u7CFB\u7EDF -> \u8C03\u7528 payload_dumper-win64.exe";
constexpr auto IS32      = L"\u68C0\u6D4B\u7ED3\u679C\uFF1A32 \u4F4D\u7CFB\u7EDF -> \u8C03\u7528 payload_dumper-win32.exe";
constexpr auto NO_EXE    = L"[\u9519\u8BEF] \u672A\u627E\u5230 payload_dumper\uFF08\u5DF2\u5C1D\u8BD5 ./tools/ \u4E0E /tools/ \u4E0B\u7684\u4E0B\u5212\u7EBF\u3001\u8FDE\u5B57\u7B26\u4E24\u79CD\u6587\u4EF6\u540D\uFF09";
constexpr auto OUT_DIR   = L"[STEP] \u89E3\u538B\u8F93\u51FA\u76EE\u5F55\u8BBE\u4E3A payload_dumper.exe \u540C\u7EA7\u7684 extract \u6587\u4EF6\u5939\uFF1A";
constexpr auto ALL       = L"[STEP] \u672C\u6B21\u89E3\u538B\u5168\u90E8\u955C\u50CF\uFF1A\u4E0D\u4F7F\u7528 -p \u90E8\u5206\u89E3\u538B\uFF08\u8BE5\u5DE5\u5177\u5BF9\u90E8\u5206\u89E3\u538B\u652F\u6301\u4E0D\u7A33\u5B9A\uFF09\uFF0C\u5148\u5168\u90E8\u8F93\u51FA\u518D\u7B5B\u9009";
constexpr auto CLEAN_OLD = L"  \u5DF2\u6E05\u7A7A\u4E0A\u4E00\u6B21\u9057\u7559\u7684 extract \u76EE\u5F55";
constexpr auto CMD       = L"\u5373\u5C06\u6267\u884C\uFF1A";
constexpr auto WAIT      = L"\u6B63\u5728\u8C03\u7528 payload_dumper \u5168\u91CF\u89E3\u5305\uFF0C\u8BF7\u7B49\u5F85 ...\uFF08\u5176\u8F93\u51FA\u4F1A\u76F4\u63A5\u663E\u793A\u5728\u672C\u7A97\u53E3\uFF09";
constexpr auto FAIL      = L"[\u9519\u8BEF] payload_dumper \u9000\u51FA\u7801\u975E 0\uFF0C\u89E3\u5305\u53EF\u80FD\u5931\u8D25\u3002\u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u4E0B\u6B21\u8FD0\u884C\u53EF\u4ECE\u8FD9\u91CC\u7EE7\u7EED";
constexpr auto MONITOR   = L"[STEP] \u7B49\u5F85\u89E3\u538B\u7ED3\u675F\uFF1A\u8981\u6C42 extract \u76EE\u5F55\u8FDE\u7EED ";
constexpr auto MONITOR_B = L" \u79D2\u6CA1\u6709\u4EFB\u4F55\u6587\u4EF6\u5199\u5165\uFF0C\u4E14\u5FC5\u9700\u955C\u50CF\u5DF2\u9F50\u5168\uFF08\u6309\u5206\u533A\u540D\u5224\u5B9A\uFF0C\u8001\u8BBE\u5907\u53EF\u5C11\u4E8E 6 \u4E2A\uFF09 ...";
constexpr auto MON_1     = L"[\u76D1\u63A7] \u7B2C ";
constexpr auto MON_2     = L" \u79D2\uFF1Aextract \u6587\u4EF6 ";
constexpr auto MON_3     = L" \u4E2A\u3001\u516D\u4EF6\u5957 ";
constexpr auto MON_4     = L" \u4E2A\u5206\u533A\u955C\u50CF\uFF0C\u672C\u79D2\u5199\u5165 ";
constexpr auto MON_5     = L" \u5B57\u8282\uFF0C\u5B89\u9759 ";
constexpr auto MON_6     = L"/";
constexpr auto STABLE    = L"\u5224\u5B9A\u89E3\u538B\u7ED3\u675F\uFF1A\u6307\u5B9A\u79D2\u6570\u5185\u65E0\u5199\u5165\u4E14\u5FC5\u9700\u955C\u50CF\u5DF2\u9F50\u5168\u3002";
constexpr auto TIMEOUT   = L"[\u9519\u8BEF] \u7B49\u5F85\u89E3\u538B\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\uFF0Cextract \u76EE\u5F55\u4ECD\u672A\u7A33\u5B9A\u6216\u516D\u4EF6\u5957\u4E0D\u9F50\u3002\u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u4E0B\u6B21\u53EF\u7EED\u8DD1";
constexpr auto PRUNE     = L"[STEP] \u53EA\u4FDD\u7559\u5206\u533A\u955C\u50CF\uFF08\u5FC5\u9700\uFF1Asystem, vendor, product, odm\uFF1B\u53EF\u9009\uFF1Asystem_ext, mi_ext\uFF1B\u8001\u8BBE\u5907\u53EF\u5C11\u4E8E 6 \u4E2A\uFF09\uFF0C\u5220\u9664 extract \u4E0B\u5176\u4F59\u5168\u90E8\u6587\u4EF6\u4E0E\u6587\u4EF6\u5939 ...";
constexpr auto DEL       = L"  - \u5220\u9664\uFF1A";
constexpr auto KEEP      = L"  + \u4FDD\u7559\uFF1A";
constexpr auto PRUNE_A   = L"\u6E05\u7406\u5B8C\u6210\uFF0C\u5171\u5220\u9664 ";
constexpr auto PRUNE_B   = L" \u4E2A\u65E0\u5173\u6761\u76EE\uFF0C\u4FDD\u7559 6 \u4E2A\u955C\u50CF";
constexpr auto VERIFY    = L"[STEP] \u590D\u6838 extract \u4E0B\u5FC5\u9700\u955C\u50CF ...";
constexpr auto VERIFY_OK = L"\u5FC5\u9700\u955C\u50CF\u9F50\u5168\uFF0C\u7559\u5728 extract \u6587\u4EF6\u5939\uFF0C\u4EA4\u7ED9 useDNA.cpp \u79FB\u52A8\u8FDB DNA \u5DE5\u7A0B";
constexpr auto VERIFY_NO = L"[\u9519\u8BEF] \u6E05\u7406\u540E\u5FC5\u9700\u955C\u50CF\u4E0D\u9F50\uFF1A";
constexpr auto VERIFY_HINT_A = L"  \u5F53\u524D\u5FC5\u9700\u96C6\u5408\uFF1A";
constexpr auto VERIFY_HINT_B = L"\u3002\u82E5\u8FD9\u662F\u51FA\u5382\u5B89\u5353 7.x \u53CA\u66F4\u8001\u7684\u8BBE\u5907\uFF0C\u672C\u5C31\u6CA1\u6709 product / odm \u5206\u533A\uFF0C\u53EF\u8BBE\u73AF\u5883\u53D8\u91CF HP_PART_REQUIRED=system,vendor \u7F29\u5C0F\u5FC5\u9700\u96C6\u5408\u540E\u91CD\u8DD1\uFF08\u4E0D\u5FC5\u91CD\u65B0\u89E3\u5305\uFF09";
constexpr auto DONE      = L"payload \u5168\u91CF\u89E3\u538B\u4E0E\u7B5B\u9009\u5B8C\u6210\u3002";
constexpr auto NEXT      = L"\u7EE7\u7EED\u6267\u884C useDNA.cpp ...";
} // namespace msg

namespace {

unsigned long long dirBytes(const fs::path& p) {
    unsigned long long total = 0;
    std::error_code ec;
    if (!fs::exists(p, ec)) return 0;
    for (fs::recursive_directory_iterator
             it(p, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const auto n = it->file_size(ec);
            if (!ec) total += n;
            ec.clear();
        }
    }
    return total;
}

int dirFileCount(const fs::path& p) {
    int n = 0;
    std::error_code ec;
    if (!fs::exists(p, ec)) return 0;
    for (fs::recursive_directory_iterator
             it(p, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) ++n;
        ec.clear();
    }
    return n;
}

std::map<std::wstring, fs::path> sixInExtract(const fs::path& dir) {
    std::map<std::wstring, fs::path> m;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return m;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        const std::wstring n = lowerAscii(it->path().filename().wstring());
        for (const auto& k : kImgs)
            if (lowerAscii(k) == n) m[k] = it->path();
        ec.clear();
    }
    return m;
}

std::vector<std::wstring> missingSix(const fs::path& dir) {
    std::vector<std::wstring> miss;
    const auto have = sixInExtract(dir);
    for (const auto& k : kImgs)
        if (!have.count(k)) miss.push_back(k);
    return miss;
}

} // namespace

int runUsePD(const std::wstring& input) {
    println(msg_pd::TITLE);
    if (endsWithW(lowerAscii(input), L".zip"))
        println(msg_pd::DIRECT_ZIP);
    else
        println(msg_pd::DIRECT_BIN);
    println(msg_pd::DETECT);

    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    const bool is64 =
        si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
        si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ||
        si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_IA64;
    println(is64 ? std::wstring(msg_pd::IS64) : std::wstring(msg_pd::IS32));

    const std::wstring stem = is64 ? L"win64" : L"win32";
    const std::vector<std::wstring> candidates = {
        L"./tools/payload_dumper-" + stem + L".exe",
        L"/tools/payload_dumper-"  + stem + L".exe",
        L"./tools/payload-dumper-" + stem + L".exe",
        L"/tools/payload-dumper-"  + stem + L".exe"
    };
    std::wstring exe;
    for (const auto& c : candidates)
        if (fs::exists(c)) { exe = c; break; }
    if (exe.empty()) {
        println(msg_pd::NO_EXE);
        return 1;
    }

    // extract/ folder sits next to the payload_dumper exe
    const fs::path extract = fs::path(exe).parent_path() / L"extract";
    std::error_code ec;
    fs::remove_all(extract, ec);
    ec.clear();
    fs::create_directories(extract, ec);
    ec.clear();
    println(msg_pd::OUT_DIR + extract.wstring());
    println(msg_pd::CLEAN_OLD);
    println(msg_pd::ALL);

    // Full extraction: no -p partial-extraction flag
    const std::wstring cmd =
        L"\"" + exe + L"\" \"" + input + L"\" -o \"" + extract.wstring() + L"\"";
    println(msg_pd::CMD + cmd);
    println(msg_pd::WAIT);
    const int rc = runAndWait(exe, cmd);
    if (rc == kTimeoutExit) {
        println(L"[\u9519\u8BEF] payload_dumper \u8D85\u8FC7 1 \u5C0F\u65F6\u672A\u9000\u51FA\uFF0C\u5DF2\u5F3A\u5236\u7EC8\u6B62\uFF1B1 \u5C0F\u65F6\u8D85\u65F6\u73B0\u5728\u8986\u76D6\u5B50\u8FDB\u7A0B\u672C\u4F53\uFF0C\u4E0D\u518D\u65E0\u9650\u7B49\u5F85");
        resume::State bad = resume::load();
        bad.phase = L"START"; bad.stage = L"PD"; bad.zip = input;
        bad.status = L"FAILED";
        bad.note = L"payload_dumper \u5B50\u8FDB\u7A0B\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\u5DF2\u5F3A\u5236\u7EC8\u6B62";
        resume::save(bad);
        println(L"[\u6062\u590D] \u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF1A\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u4ECE PD \u9636\u6BB5\u7EE7\u7EED");
        return 1;
    }
    if (rc != 0) {
        println(msg_pd::FAIL);
        return rc < 0 ? 1 : rc;
    }

    // Before deletion: N seconds with no writes AND the six imgs present
    int quietNeed = 10;
    if (const char* e = std::getenv("HP_PD_QUIET")) {
        const int v = std::atoi(e);
        if (v > 0) quietNeed = v;
    }
    println(msg_pd::MONITOR + std::to_wstring(quietNeed) + msg_pd::MONITOR_B);
    int quiet = 0;
    unsigned long long prevBytes = dirBytes(extract);
    int prevCount = dirFileCount(extract);
    const auto monStart = std::chrono::steady_clock::now();
    for (int sec = 1;; ++sec) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const unsigned long long nowBytes = dirBytes(extract);
        const int nowCount = dirFileCount(extract);
        const bool writing = (nowBytes != prevBytes || nowCount != prevCount);
        const unsigned long long delta =
            nowBytes > prevBytes ? nowBytes - prevBytes : 0;
        prevBytes = nowBytes; prevCount = nowCount;
        const auto six = sixInExtract(extract);
        // Complete = every REQUIRED partition image present, matched by NAME.
        // Old devices legitimately ship 2-5 images, so never count files.
        const bool complete = missingRequiredImgs(extract).empty();
        quiet = (!writing && complete) ? quiet + 1 : 0;
        long long el = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - monStart).count();
        if (const char* fe = std::getenv("HP_MONITOR_FAKE_SEC"))
            el = std::atoll(fe) + sec;   // test hook: 30-60min monitor branch
        const bool slow = el > 30 * 60;       // 30-60 min: print less often
        const int printEvery = slow ? 15 : 5; // judging still runs at 1 Hz
        if (sec % printEvery == 0 || quiet >= quietNeed)
            println(msg_pd::MON_1 + std::to_wstring(sec) + msg_pd::MON_2 +
                    std::to_wstring(nowCount) + msg_pd::MON_3 +
                    std::to_wstring(six.size()) + msg_pd::MON_4 +
                    std::to_wstring(delta) + msg_pd::MON_5 +
                    std::to_wstring(quiet) + msg_pd::MON_6 +
                    std::to_wstring(quietNeed) + L"s" +
                    (slow ? L"\uFF0830-60\u5206\u949F\u6BB5\uFF0C\u6BCF15\u79D2\u5237\u65B0\uFF09" : std::wstring()));
        if (quiet >= quietNeed) { println(msg_pd::STABLE); break; }
        if (el > 60 * 60) { println(msg_pd::TIMEOUT); return 1; }
    }

    // Keep only the six partitions, delete every other entry
    println(msg_pd::PRUNE);
    // Keep EVERY known partition image (required AND optional), so an optional
    // system_ext.img / mi_ext.img is never pruned as "extra". Everything else
    // - super container, bootloader/radio blobs, stray folders - is deleted.
    std::vector<fs::path> victims;
    for (fs::directory_iterator it(extract, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring n = lowerAscii(it->path().filename().wstring());
        if (!isKnownPartImg(n)) victims.push_back(it->path());
        ec.clear();
    }
    for (const auto& v : victims) {
        println(msg_pd::DEL + v.filename().wstring());
        fs::remove_all(v, ec);
        ec.clear();
    }
    for (fs::directory_iterator it(extract, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) &&
            isKnownPartImg(it->path().filename().wstring()))
            println(msg_pd::KEEP + it->path().filename().wstring());
        ec.clear();
    }
    println(msg_pd::PRUNE_A + std::to_wstring(victims.size()) + msg_pd::PRUNE_B);

    println(msg_pd::VERIFY);
    const std::vector<std::wstring> miss = missingRequiredImgs(extract);
    if (!miss.empty()) {
        println(msg_pd::VERIFY_NO + joinW(miss));
        println(msg_pd::VERIFY_HINT_A + requireText() + msg_pd::VERIFY_HINT_B);
        return 1;
    }
    println(msg_pd::VERIFY_OK);

    // Checkpoint: payload done, next resume can start at DNA
    {
        resume::State st = resume::load();
        st.phase = L"START"; st.stage = L"DNA"; st.zip = input;
        st.status = L"RUNNING"; st.step = 0;
        resume::save(st);
        println(L"[\u6062\u590D] \u5DF2\u8BB0\u5F55\u68C0\u67E5\u70B9\uFF1Apayload \u5168\u91CF\u89E3\u538B\u5B8C\u6210\uFF0C\u4E0B\u6B21\u53EF\u4ECE DNA \u9636\u6BB5\u7EE7\u7EED");
    }

    println(msg_pd::DONE);
    println(msg_pd::NEXT);
    return runUseDNA();
}

#include <chrono>
#include <thread>

namespace msg_dna {
constexpr auto TITLE      = L"===== useDNA.cpp\uFF1ADNA \u89E3\u538B\u955C\u50CF =====";
constexpr auto NO_OUTPUT  = L"[\u9519\u8BEF] ./output \u4E2D\u7F3A\u5C11\u5FC5\u9700\u7684\u955C\u50CF\uFF1A";
constexpr auto OUTPUT_OK  = L"\u5DF2\u786E\u8BA4 ./output \u4E0B 6 \u4E2A\u955C\u50CF\u9F50\u5168";
constexpr auto NO_EXE     = L"[\u9519\u8BEF] \u672A\u627E\u5230 DNA/run.exe\uFF08\u5DF2\u5C1D\u8BD5 ./tools/DNA/ \u4E0E /tools/DNA/\uFF09";
constexpr auto LAUNCH     = L"[STEP] \u6B63\u5728\u542F\u52A8 /tools/DNA/run.exe\uFF0C\u5C06\u5F39\u51FA\u72EC\u7ACB\u4EA4\u4E92\u7A97\u53E3 ...";
constexpr auto LAUNCH_FAIL= L"[\u9519\u8BEF] DNA \u542F\u52A8\u5931\u8D25\uFF0C\u8BF7\u68C0\u67E5 run.exe";
constexpr auto LAUNCH_PATH= L"[STEP] DNA run.exe \u7EDD\u5BF9\u8DEF\u5F84\uFF1A";
constexpr auto LAUNCH_CWD = L"       \u5DE5\u4F5C\u76EE\u5F55\uFF08\u5DF2\u8BBE\u4E3A run.exe \u540C\u7EA7\uFF0C\u907F\u514D\u627E\u4E0D\u5230 local/set/setup.json\uFF09\uFF1A";
constexpr auto LAUNCH_OK  = L"[OK]   DNA \u5DF2\u542F\u52A8\uFF08\u65B9\u5F0F\uFF1A";
constexpr auto LAUNCH_ERR  = L"[\u8BCA\u65AD] CreateProcessW / \u56DE\u9000\u5168\u90E8\u5931\u8D25\uFF0CGetLastError=";
constexpr auto LAUNCH_EARLY= L"[\u8B66\u544A] DNA \u7A97\u53E3\u5728 1.5 \u79D2\u5185\u9000\u51FA\uFF0C\u9000\u51FA\u7801=";
constexpr auto LAUNCH_EARLY_TIP = L"      \u8BF7\u67E5\u770B DNA \u7A97\u53E3\u91CC\u7684 error \u5185\u5BB9\uFF1B\u5E38\u89C1\u539F\u56E0\uFF1Asetup.json / \u5DE5\u7A0B\u76EE\u5F55\u7F3A\u5931\u3001\u88AB\u5B89\u5168\u8F6F\u4EF6\u62E6\u622A\u3001\u9700\u8981\u7BA1\u7406\u5458\u6743\u9650";
constexpr auto LAUNCH_MANUAL_1 = L"[\u624B\u52A8] \u81EA\u52A8\u542F\u52A8\u5168\u90E8\u5931\u8D25\uFF0C\u8BF7\u624B\u52A8\u53CC\u51FB\u4E0A\u9762\u7684 run.exe\uFF08\u8D44\u6E90\u7BA1\u7406\u5668\u4F1A\u81EA\u52A8\u628A\u5B83\u6240\u5728\u76EE\u5F55\u4F5C\u4E3A\u5DE5\u4F5C\u76EE\u5F55\uFF09";
constexpr auto LAUNCH_MANUAL_2 = L"      \u6216\u5728\u8BE5\u76EE\u5F55\u6253\u5F00 cmd\uFF0C\u6267\u884C run.exe\uFF0C\u7136\u540E\u8F93\u5165 0 \u65B0\u5EFA\u5DE5\u7A0B";
constexpr auto LAUNCH_MANUAL_3 = L"      \u672C\u7A0B\u5E8F\u4E0D\u4F1A\u7EC8\u6B62\uFF0C\u4F1A\u7EE7\u7EED\u7B49\u5F85 DNA_ \u5DE5\u7A0B\u76EE\u5F55\uFF1B\u6309 Ctrl+C \u53EF\u9000\u51FA";
constexpr auto LAUNCH_DIAG_H = L"[\u8BCA\u65AD] DNA \u542F\u52A8\u73AF\u5883\u81EA\u68C0\uFF1A";
constexpr auto LAUNCH_DIAG_EXE = L"      run.exe\uFF1A";
constexpr auto LAUNCH_DIAG_CWD = L"      \u5DE5\u4F5C\u76EE\u5F55\uFF1A";
constexpr auto LAUNCH_DIAG_CFG = L"      local/set/setup.json\uFF1A";
constexpr auto LAUNCH_DIAG_DIR = L"      DNA \u540C\u7EA7\u76EE\u5F55\uFF1A";
constexpr auto LAUNCH_DIAG_DUP = L"      \u82E5 DNA \u7A97\u53E3\u91CC\u51FA\u73B0 error\uFF0C\u8BF7\u5148\u786E\u8BA4\u6CA1\u6709\u53E6\u4E00\u4E2A run.exe \u5B9E\u4F8B\u5728\u8FD0\u884C\uFF08\u91CD\u590D\u542F\u52A8\u6700\u5E38\u89C1\uFF09";
constexpr auto LAUNCH_DIAG_KEEP= L"      \u5DF2\u7528 cmd /k \u542F\u52A8\uFF1A\u5373\u4F7F DNA \u62A5\u9519\u9000\u51FA\uFF0C\u7A97\u53E3\u4E5F\u4F1A\u4FDD\u7559\u4F9B\u67E5\u770B";
constexpr auto WINDOW_MARK_H   = L"[\u7A97\u53E3] \u5DF2\u8BB0\u5F55 DNA \u7A97\u53E3\u6807\u8BB0\uFF0Cport.exe \u7B2C 16 \u6B65\u5C06\u590D\u7528\u8BE5\u7A97\u53E3\uFF0C\u4E0D\u4F1A\u91CD\u590D\u542F\u52A8 run.exe";
constexpr auto TIP_HEAD   = L"\u8BF7\u5728\u5F39\u51FA\u7684 DNA \u7A97\u53E3\u4E2D\u64CD\u4F5C\uFF1A";
constexpr auto TIP_0      = L"  1) \u8F93\u5165 0 \u65B0\u5EFA\u5DE5\u7A0B\uFF08\u5DE5\u7A0B\u540D\u968F\u610F\uFF0C\u672C\u7A0B\u5E8F\u4F1A\u81EA\u52A8\u8BC6\u522B\uFF0C\u65E0\u9700\u56DE\u8F93\uFF09";
constexpr auto TIP_NAME   = L"  2) \u5EFA\u597D\u540E\u4E0D\u7528\u7BA1\u8FD9\u91CC\uFF0C\u7A0B\u5E8F\u4F1A\u81EA\u52A8\u626B\u63CF run.exe \u540C\u7EA7\u76EE\u5F55\u4E0B\u7684 DNA_ \u5DE5\u7A0B\u76EE\u5F55";
constexpr auto ASK_NAME   = L"\u8BF7\u624B\u52A8\u8F93\u5165\u5DE5\u7A0B\u540D\uFF08DNA_ \u540E\u9762\u7684\u90E8\u5206\uFF09\uFF1A";
constexpr auto EMPTY_NAME = L"\u5DE5\u7A0B\u540D\u4E0D\u80FD\u4E3A\u7A7A\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165\uFF1A";
constexpr auto TARGET     = L"\u5DE5\u7A0B\u76EE\u5F55\uFF1A";
constexpr auto AUTO_SCAN  = L"[STEP] \u6B63\u5728\u81EA\u52A8\u8BC6\u522B run.exe \u540C\u7EA7\u76EE\u5F55\u4E0B\u7684 DNA_ \u5DE5\u7A0B\u76EE\u5F55 ...";
constexpr auto AUTO_WAIT_A= L"  \u5C1A\u672A\u53D1\u73B0 DNA_ \u5DE5\u7A0B\u76EE\u5F55\uFF0C\u7B49\u5F85\u4F60\u5728 DNA \u7A97\u53E3\u8F93\u5165 0 \u65B0\u5EFA\u5DE5\u7A0B ... \u5DF2\u7B49\u5F85 ";
constexpr auto AUTO_WAIT_B= L" \u79D2";
constexpr auto AUTO_ONE   = L"\u81EA\u52A8\u8BC6\u522B\u5230\u552F\u4E00\u5DE5\u7A0B\u76EE\u5F55\uFF1A";
constexpr auto AUTO_NAME  = L"  \u5DE5\u7A0B\u540D\uFF1A";
constexpr auto AUTO_MANY  = L"\u68C0\u6D4B\u5230\u591A\u4E2A\u5DE5\u7A0B\u76EE\u5F55\uFF08\u6309\u6700\u8FD1\u4FEE\u6539\u6392\u5E8F\uFF0C\u7B2C 1 \u4E2A\u4E3A\u6700\u65B0\uFF09\uFF0C\u8BF7\u9009\u62E9\uFF1A";
constexpr auto AUTO_LATEST= L"  \uFF08\u6700\u8FD1\u4FEE\u6539\uFF09";
constexpr auto AUTO_PICK  = L"\u8BF7\u9009\u62E9\u5DE5\u7A0B\u7F16\u53F7\uFF08\u56DE\u8F66\u9ED8\u8BA4\u7B2C 1 \u4E2A\uFF0C\u4E5F\u53EF\u76F4\u63A5\u8F93\u5165\u76EE\u5F55\u540D\u6216\u5DE5\u7A0B\u540D\uFF09\uFF1A";
constexpr auto AUTO_BAD   = L"[\u9519\u8BEF] \u9009\u62E9\u65E0\u6548\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165";
constexpr auto AUTO_TIMEOUT = L"[\u63D0\u793A] \u7B49\u5F85\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\uFF0C\u672A\u68C0\u6D4B\u5230 DNA_ \u5DE5\u7A0B\u76EE\u5F55\uFF0C\u8F6C\u4E3A\u624B\u52A8\u8F93\u5165";
constexpr auto DNA_TIMEOUT  = L"[\u9519\u8BEF] \u7B49\u5F85 DNA \u89E3\u5305\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\uFF1A\u6309\u540D\u5B57\u4ECD\u672A\u51D1\u9F50\u5FC5\u9700\u5206\u533A\u76EE\u5F55\u4E14\u8FDE\u7EED\u5B89\u9759 20 \u79D2\uFF1B\u5DF2\u4FDD\u7559\u4E2D\u65AD\u8BB0\u5F55\uFF0C\u4E0B\u6B21\u53EF\u7EED\u8DD1";
constexpr auto IO_DETECT  = L"[STEP] \u6B63\u5728\u786E\u8BA4\u5DE5\u7A0B\u4E0B\u7684 input / output \u6587\u4EF6\u5939 ...";
constexpr auto IO_IN      = L"\u7F16\u8F91\u524D\u7684 6 \u4E2A\u955C\u50CF\u653E\u5165 input \u6587\u4EF6\u5939\uFF1A";
constexpr auto IO_OUT     = L"DNA \u6253\u5305\u7ED3\u679C\u5C06\u8F93\u51FA\u5230 output \u6587\u4EF6\u5939\uFF1A";
constexpr auto IO_CREATE  = L"  [\u63D0\u793A] \u5DE5\u7A0B\u5185\u672A\u9884\u7F6E\u8BE5\u6587\u4EF6\u5939\uFF0C\u5DF2\u81EA\u52A8\u521B\u5EFA\u540C\u540D\u6587\u4EF6\u5939";
constexpr auto COPY       = L"[STEP] \u6B63\u5728\u628A ./output \u4E0B\u7684 6 \u4E2A\u955C\u50CF\u590D\u5236\u5230 input \u6587\u4EF6\u5939 ...";
constexpr auto COPY_DONE  = L"\u590D\u5236\u5B8C\u6210\uFF08input \u6587\u4EF6\u5939\uFF09\u3002";
constexpr auto TIP_4      = L"\u8BF7\u56DE\u5230 DNA \u7A97\u53E3\u8F93\u5165 4\uFF08\u89E3\u538B img\uFF09\uFF0C\u5F00\u59CB\u89E3\u538B\u3002";
constexpr auto MONITOR    = L"[STEP] \u5F00\u59CB\u76D1\u63A7\uFF1A\u6309\u5206\u533A\u540D\u6821\u9A8C\u5FC5\u9700\u76EE\u5F55\uFF08\u4E0D\u6309\u6587\u4EF6\u5939\u6570\u91CF\uFF09\uFF0C\u4E14\u8FDE\u7EED 20 \u79D2\u65E0\u9AD8\u989D\u5199\u5165\uFF08\u9608\u503C 1 MiB/s\uFF09\uFF1Bsystem_ext / mi_ext \u53EF\u9009\uFF1Binput/output \u4E0D\u8BA1\u5165\uFF1B\u8D85\u65F6 1 \u5C0F\u65F6\uFF0C\u524D 30 \u5206\u949F\u6BCF 5 \u79D2\u5237\u65B0\u300130-60 \u5206\u949F\u6BCF 15 \u79D2\u5237\u65B0\uFF08\u5224\u5B9A\u4ECD\u6BCF\u79D2\uFF09...";
constexpr auto MON_1      = L"[\u76D1\u63A7] \u7B2C ";
constexpr auto MON_2      = L" \u79D2\uFF1A\u6587\u4EF6\u5939 ";
constexpr auto MON_3      = L"\uFF0C\u672C\u79D2\u5199\u5165 ";
constexpr auto MON_4      = L"\uFF0C\u5B89\u9759 ";
constexpr auto FINISH     = L"\u5224\u5B9A\u7ED3\u675F\uFF1A\u6309\u540D\u5B57\u5FC5\u9700\u5206\u533A\u76EE\u5F55\u5DF2\u5C31\u4F4D\u4E14\u8FDE\u7EED 20 \u79D2\u65E0\u9AD8\u989D\u5199\u5165\uFF08system_ext / mi_ext \u53EF\u9009\uFF0C\u51FA\u73B0\u4FDD\u7559\u3001\u7F3A\u5931\u4E0D\u7B97\u5931\u8D25\uFF09\u3002";
constexpr auto PART1      = L"\u7B2C\u4E00\u90E8\u5206\u5B8C\u6210\uFF08\u955C\u50CF\u63D0\u53D6\u4E0E\u89E3\u5305\uFF09\u3002";
constexpr auto NEXT_PORT  = L"[\u6D41\u7A0B] \u7B2C\u4E00\u90E8\u5206\u5224\u5B9A\u5B8C\u6210\uFF0C\u6B63\u5728\u8C03\u7528 port.exe \u8FDB\u5165\u79FB\u690D\u6B65\u9AA4 ...";
constexpr auto NO_PORT    = L"[\u9519\u8BEF] \u672A\u627E\u5230 ./port.exe\uFF0C\u8BF7\u5148\u7F16\u8BD1 port.cpp\uFF1Ag++ -std=c++20 port.cpp -o port.exe";
constexpr auto PORT_DONE  = L"port.exe \u9000\u51FA\u7801\uFF1A";
constexpr auto SRC_INFO   = L"[STEP] \u516D\u4EF6\u5957\u6765\u6E90\u76EE\u5F55\uFF1A";
// ---- super.img route ----
constexpr auto SUPER_TITLE = L"===== useDNA.cpp\uFF1Asuper.img \u52A8\u6001\u5206\u533A\u89E3\u5305\u8DEF\u7EBF =====";
constexpr auto SUPER_HINT1 = L"  DNA \u89E3\u5305 super.img \u65F6\u4F1A\u95EE\uFF1A\u53EA\u89E3\u5230 img \u5C31\u505C\uFF0C\u8FD8\u662F\u5F7B\u5E95\u89E3\u5230\u76EE\u5F55\u3002";
constexpr auto SUPER_HINT2 = L"  \u4E24\u79CD\u65B9\u5F0F\u672C\u7A0B\u5E8F\u90FD\u652F\u6301\uFF1B\u8BF7\u5728 DNA \u7A97\u53E3\u91CC\u9009\u62E9\u4E0E\u8FD9\u91CC\u4E00\u81F4\u7684\u65B9\u5F0F\u3002";
constexpr auto SUPER_ASK   = L"\u8BF7\u9009\u62E9 super \u89E3\u5305\u65B9\u5F0F [1] \u53EA\u89E3\u5230 img\uFF08\u4E4B\u540E\u81EA\u52A8\u590D\u7528 useDNA \u518D\u89E3\u6210\u76EE\u5F55\uFF0C\u63A8\u8350\uFF09 [2] \u5F7B\u5E95\u89E3\u5230\u76EE\u5F55\uFF08\u76F4\u63A5\u8FDB port.exe\uFF09\uFF08\u56DE\u8F66\u9ED8\u8BA4 1\uFF09\uFF1A";
constexpr auto SUPER_M1    = L"  \u5DF2\u9009\u65B9\u5F0F 1\uFF1A\u53EA\u89E3\u5230 img\uFF1B\u672C\u7A0B\u5E8F\u4F1A\u6E05\u7406 super \u5185\u591A\u4F59\u5206\u533A img\uFF0C\u518D\u628A\u5FC5\u9700\u5206\u533A\u4EA4\u7ED9 DNA \u8F93\u5165 4 \u89E3\u6210\u76EE\u5F55\uFF08system_ext / mi_ext \u53EF\u9009\uFF0C\u51FA\u73B0\u4E5F\u4E00\u5E76\u4FDD\u7559\uFF09";
constexpr auto SUPER_M2    = L"  \u5DF2\u9009\u65B9\u5F0F 2\uFF1A\u5F7B\u5E95\u89E3\u5230\u76EE\u5F55\uFF1B\u672C\u7A0B\u5E8F\u6309\u5206\u533A\u540D\u6821\u9A8C\u5E76\u5220\u6389\u591A\u4F59\u6587\u4EF6\u5939\uFF0C\u7136\u540E\u76F4\u63A5\u8FDB port.exe";
constexpr auto SUPER_DNAM  = L"  [\u63D0\u793A] DNA \u7A97\u53E3\u82E5\u4E5F\u8BE2\u95EE\u540C\u6837\u7684\u95EE\u9898\uFF0C\u8BF7\u9009\u4E0E\u8FD9\u91CC\u4E00\u81F4\u7684\u65B9\u5F0F\uFF0C\u5426\u5219\u76D1\u63A7\u4F1A\u4E00\u76F4\u7B49";
constexpr auto SUPER_NOFILE= L"[\u9519\u8BEF] \u627E\u4E0D\u5230 super.img\uFF1A";
constexpr auto SUPER_MOVED = L"[STEP] \u5DF2\u628A super.img \u79FB\u5165 DNA \u8F93\u5165\u76EE\u5F55\uFF1A";
constexpr auto SUPER_TIP   = L"\u8BF7\u5728 DNA \u7A97\u53E3\u91CC\u9009\u62E9\u89E3\u5305 super.img\uFF08\u65B0\u5EFA\u5DE5\u7A0B\u540E\u6309\u63D0\u793A\u64CD\u4F5C\uFF09\uFF0C\u672C\u7A0B\u5E8F\u4F1A\u81EA\u52A8\u8BC6\u522B\u4EA7\u51FA";
constexpr auto SUPER_MONIMG= L"[STEP] \u65B9\u5F0F 1 \u76D1\u63A7\uFF1A\u7B49\u5F85 super \u62C6\u51FA\u6309\u540D\u5B57\u5FC5\u9700\u7684\u5206\u533A img\uFF08\u9ED8\u8BA4 system / vendor / product / odm\uFF1Bsystem_ext / mi_ext \u53EF\u9009\uFF09\u4E14\u8FDE\u7EED 20 \u79D2\u65E0\u9AD8\u989D\u5199\u5165 ...";
constexpr auto SUPER_IMGOK = L"  super \u5DF2\u62C6\u51FA\u5206\u533A img\uFF0C\u6309\u540D\u5B57\u6821\u9A8C\u901A\u8FC7";
constexpr auto SUPER_IMGDEL= L"  - \u5220\u9664 super \u5185\u591A\u4F59\u5206\u533A img\uFF1A";
constexpr auto SUPER_IMGIN = L"  -> \u653E\u5165 DNA \u8F93\u5165\u76EE\u5F55\uFF1A";
constexpr auto SUPER_IMGRM = L"  \u5DF2\u79FB\u9664\u5B8C\u6210\u4F7F\u547D\u7684 super.img\uFF08\u8F93\u5165\u76EE\u5F55\u53EA\u4FDD\u7559\u5FC5\u9700 + \u53EF\u9009\u5206\u533A img\uFF0C\u907F\u514D DNA \u518D\u628A\u5B83\u5F53\u666E\u901A\u5206\u533A\u89E3\u5305\uFF09";
constexpr auto SUPER_TIP4  = L"\u8BF7\u56DE\u5230 DNA \u7A97\u53E3\u8F93\u5165 4\uFF08\u89E3\u538B img\uFF09\uFF0C\u628A\u5206\u533A img \u89E3\u6210\u76EE\u5F55\uFF1B\u672C\u7A0B\u5E8F\u4F1A\u6309\u5206\u533A\u540D\u5224\u5B9A\u7ED3\u675F\uFF0Csystem_ext \u6709\u6216\u6CA1\u6709\u90FD\u6B63\u5E38";
constexpr auto SUPER_MONDIR= L"[STEP] \u65B9\u5F0F 2 \u76D1\u63A7\uFF1A\u7B49\u5F85\u6309\u540D\u5B57\u9F50\u5168\u7684\u5FC5\u9700\u5206\u533A\u76EE\u5F55\uFF08\u9ED8\u8BA4 4 \u4E2A\uFF1Bsystem_ext / mi_ext \u53EF\u9009\uFF09\u4E14\u8FDE\u7EED 20 \u79D2\u65E0\u9AD8\u989D\u5199\u5165 ...";
constexpr auto SUPER_PRUNE = L"  - \u5220\u9664\u591A\u4F59\u5206\u533A\u6587\u4EF6\u5939 / \u955C\u50CF\uFF08\u6309\u5206\u533A\u540D\u6821\u9A8C\uFF0C\u4E0D\u6309\u6587\u4EF6\u5939\u6570\u91CF\uFF09\uFF1A";
constexpr auto SUPER_PRUNEN= L"  \u5171\u5220\u9664 ";
constexpr auto SUPER_TIMEOUT=L"[\u9519\u8BEF] super.img \u89E3\u5305\u76D1\u63A7\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\uFF0C\u5DF2\u4FDD\u7559\u4E2D\u65AD\u8BB0\u5F55\uFF0C\u4E0B\u6B21\u53EF\u7EED\u8DD1";
constexpr auto SUPER_SET   = L"  \u672C\u8F6E\u6309\u540D\u5B57\u5224\u5B9A\uFF1A\u5FC5\u9700 ";
constexpr auto SUPER_OPT   = L"\uFF1B\u53EF\u9009 system_ext / mi_ext\uFF08super \u89E3\u5305\u540E\u51FA\u73B0 system_ext \u6B63\u5E38\uFF0C\u5B89\u535310 \u51FA\u5382\u673A\u6CA1\u6709\u4E5F\u6B63\u5E38\uFF09";
constexpr auto SUPER_ENV   = L"  \u66F4\u8001\u8BBE\u5907\u7F3A product/odm\uFF1A\u8BBE HP_PART_REQUIRED=system,vendor \u7F29\u5C0F\u5FC5\u9700\u96C6\u5408";
constexpr auto NO_SRC     = L"[\u9519\u8BEF] \u627E\u4E0D\u5230\u5FC5\u9700\u955C\u50CF\uFF08\u5DF2\u68C0\u67E5 tools/extract \u4E0E ./output\uFF09\uFF1A";
constexpr auto MOVE       = L"[STEP] \u6B63\u5728\u628A 6 \u4E2A\u955C\u50CF\u4ECE\u6765\u6E90\u76EE\u5F55\u79FB\u52A8\u8FDB DNA \u5DE5\u7A0B\u7684 input \u6587\u4EF6\u5939 ...";
constexpr auto MOVED      = L"  -> \u79FB\u52A8\uFF1A";
constexpr auto COPIED     = L"  -> \u590D\u5236\uFF1A";
constexpr auto MOVE_DONE  = L"\u516D\u4EF6\u5957\u5DF2\u5C31\u4F4D\uFF08input \u6587\u4EF6\u5939\uFF09\u3002";
constexpr auto PORT_FRESH = L"[\u6062\u590D] \u5DF2\u5199\u5165\u68C0\u67E5\u70B9\uFF1A\u5373\u5C06\u542F\u52A8 port.exe\uFF08\u7B2C 1 \u6B65\uFF09";
} // namespace msg

namespace {

// DNA projects carry DNA_input / DNA_output (some builds: input / output).
// Both names are accepted; DNA_* takes priority.
struct IoDirs {
    fs::path in, out;
    bool createdIn = false, createdOut = false;
};

// Some DNA builds use DNA_out / DNA_in instead of DNA_output / DNA_input.
// Keep the full list so exclusion logic and folder counting stay honest.
const std::vector<std::wstring> kInNames = {
    L"DNA_input", L"DNA_in", L"input", L"in" };
const std::vector<std::wstring> kOutNames = {
    L"DNA_output", L"DNA_out", L"output", L"out" };

bool isIoName(const std::wstring& n) {
    for (const auto& x : kInNames)  if (n == x) return true;
    for (const auto& x : kOutNames) if (n == x) return true;
    return false;
}

fs::path pickIo(const fs::path& proj, const std::vector<std::wstring>& names) {
    std::error_code ec;
    for (const auto& n : names)
        if (fs::is_directory(proj / n, ec)) return proj / n;
    return {};
}

IoDirs resolveIoDirs(const fs::path& proj) {
    IoDirs d;
    std::error_code ec;
    d.in = pickIo(proj, kInNames);
    d.out = pickIo(proj, kOutNames);
    if (d.in.empty()) {
        d.in = proj / L"DNA_input";
        fs::create_directories(d.in, ec);
        d.createdIn = true;
        ec.clear();
    }
    if (d.out.empty()) {
        d.out = proj / L"DNA_output";
        fs::create_directories(d.out, ec);
        d.createdOut = true;
        ec.clear();
    }
    return d;
}

// Excluding input/output keeps the "six unpacked folders" count honest and
// avoids re-hashing several GB of static source .img every second.
unsigned long long dirSize(const fs::path& p) {
    unsigned long long total = 0;
    std::error_code ec;
    if (!fs::exists(p, ec)) return 0;
    for (fs::recursive_directory_iterator
             it(p, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (it.depth() == 0 &&
                isIoName(it->path().filename().wstring()))
                it.disable_recursion_pending();
            ec.clear();
            continue;
        }
        if (it->is_regular_file(ec)) {
            const auto sz = it->file_size(ec);
            if (!ec) total += sz;
            ec.clear();
        }
    }
    return total;
}

int countSubDirs(const fs::path& p) {
    int n = 0;
    std::error_code ec;
    if (!fs::exists(p, ec)) return 0;
    for (fs::directory_iterator
             it(p, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) &&
            !isIoName(it->path().filename().wstring())) ++n;
        ec.clear();
    }
    return n;
}

std::wstring projectName(const fs::path& p) {
    const std::wstring n = p.filename().wstring();
    return (n.rfind(L"DNA_", 0) == 0) ? n.substr(4) : n;
}

// All DNA_* directories sitting next to run.exe. Newest-modified first, so
// a project the user just created in the DNA window naturally ranks #1.
std::vector<fs::path> scanProjects(const fs::path& base) {
    std::vector<fs::path> v;
    std::error_code ec;
    if (!fs::exists(base, ec)) return v;
    for (fs::directory_iterator
             it(base, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::wstring n = it->path().filename().wstring();
        if (it->is_directory(ec) && n.rfind(L"DNA_", 0) == 0 &&
            !isIoName(n))                 // never treat io folders as projects
            v.push_back(it->path());
        ec.clear();
    }
    std::sort(v.begin(), v.end(), [](const fs::path& a, const fs::path& b) {
        std::error_code ea, eb;
        const auto ta = fs::last_write_time(a, ea);
        const auto tb = fs::last_write_time(b, eb);
        if (!ea && !eb && ta != tb) return ta > tb;
        return a.wstring() < b.wstring();
    });
    return v;
}

// Returns {} only when the wait times out (caller falls back to manual input).
// One match -> auto use it. Multiple -> ask the user to pick. Zero -> poll.
fs::path pickProject(const fs::path& base, std::wstring& nameOut) {
    println(msg_dna::AUTO_SCAN);
    const auto start = std::chrono::steady_clock::now();
    std::vector<fs::path> v;
    for (int sec = 1;; ++sec) {
        v = scanProjects(base);
        if (!v.empty()) break;
        long long el = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - start).count();
        if (const char* fe = std::getenv("HP_MONITOR_FAKE_SEC"))
            el = std::atoll(fe) + sec;   // test hook: 30-60min monitor branch
        const bool slow = el > 30 * 60;
        const int printEvery = slow ? 15 : 5;
        if ((sec - 1) % printEvery == 0)
            println(msg_dna::AUTO_WAIT_A + std::to_wstring(sec - 1) + msg_dna::AUTO_WAIT_B +
                    (slow ? L"\uFF0830-60\u5206\u949F\u6BB5\uFF0C\u6BCF15\u79D2\u5237\u65B0\uFF09" : std::wstring()));
        if (el >= 3600) {                 // 1 h safety net
            println(msg_dna::AUTO_TIMEOUT);
            return {};
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    if (v.size() == 1) {
        println(msg_dna::AUTO_ONE + v.front().wstring());
        nameOut = projectName(v.front());
        println(msg_dna::AUTO_NAME + nameOut);
        return v.front();
    }

    println(msg_dna::AUTO_MANY);
    for (size_t i = 0; i < v.size(); ++i)
        println(L"  [" + std::to_wstring(i + 1) + L"] " + v[i].wstring() +
                (i == 0 ? std::wstring(msg_dna::AUTO_LATEST) : L""));

    for (;;) {
        const std::wstring a = readLine(msg_dna::AUTO_PICK);
        if (a.empty()) {
            nameOut = projectName(v.front());
            println(msg_dna::AUTO_ONE + v.front().wstring());
            println(msg_dna::AUTO_NAME + nameOut);
            return v.front();
        }
        const bool digits = std::all_of(a.begin(), a.end(),
            [](wchar_t c) { return c >= L'0' && c <= L'9'; });
        if (digits) {
            const long long idx = std::stoll(a) - 1;
            if (idx >= 0 && idx < (long long)v.size()) {
                nameOut = projectName(v[(size_t)idx]);
                println(msg_dna::AUTO_ONE + v[(size_t)idx].wstring());
                println(msg_dna::AUTO_NAME + nameOut);
                return v[(size_t)idx];
            }
        } else {
            for (const auto& q : v) {
                if (a == q.filename().wstring() || a == projectName(q) ||
                    a == q.wstring()) {
                    nameOut = projectName(q);
                    println(msg_dna::AUTO_ONE + q.wstring());
                    println(msg_dna::AUTO_NAME + nameOut);
                    return q;
                }
            }
        }
        println(msg_dna::AUTO_BAD);
    }
}

} // namespace


// ---- shared: hand over to port.exe ---------------------------------------
int handOffToPort(const fs::path& target) {
    println(msg_dna::NEXT_PORT);
    {
        resume::State rs;
        rs.phase = L"PORT"; rs.stage = L"PORT_STEP";
        rs.step = 1; rs.project = target.wstring();
        rs.status = L"NEW";
        resume::save(rs);
        println(msg_dna::PORT_FRESH);
    }
    const std::wstring port = L"./port.exe";
    if (!fs::exists(port)) {
        println(msg_dna::NO_PORT);
        return 1;
    }
    const std::wstring cmd =
        L"\"" + port + L"\" \"" + target.wstring() + L"\" --fresh --no-pause";
    println(L"[\u4EA4\u4E92] port.exe \u4E3A\u957F\u4EA4\u4E92\u6D41\u7A0B\uFF1A\u72EC\u7ACB\u4E0A\u9650\uFF08\u9ED8\u8BA4 8 \u5C0F\u65F6\uFF0C\u6BCF\u5C0F\u65F6\u63D0\u9192\uFF09\uFF1Bpayload_dumper / tar / 7z / PowerShell \u8F85\u52A9\u4ECD\u4E3A 1 \u5C0F\u65F6");
    const int rc = runAndWait(port, cmd,
                              interactivePortTimeoutMs(), kHourMs);
    println(msg_dna::PORT_DONE + std::to_wstring(rc));
    if (rc == kTimeoutExit) {
        resume::State bad;
        bad.phase = L"PORT"; bad.stage = L"PORT_STEP";
        bad.step = 1; bad.project = target.wstring();
        bad.status = L"FAILED";
        bad.note = L"port.exe \u4EA4\u4E92\u5B50\u8FDB\u7A0B\u8D85\u8FC7\u72EC\u7ACB\u4E0A\u9650\uFF0C\u5DF2\u5F3A\u5236\u7EC8\u6B62";
        resume::save(bad);
        println(L"[\u6062\u590D] \u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u7EED\u8DD1");
    } else if (rc == 0) {
        resume::clear();
        println(L"[\u6062\u590D] port.exe \u5B8C\u6210\uFF0C\u5DF2\u6E05\u9664\u4E2D\u65AD\u8BB0\u5F55");
    } else {
        println(L"[\u6062\u590D] port.exe \u672A\u5B8C\u6210\uFF0C\u4E2D\u65AD\u8BB0\u5F55\u5DF2\u4FDD\u7559\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u7EED\u8DD1");
    }
    return rc;
}

// Part 1 verdict: judge by PARTITION NAME, not by "folder count >= 6".
// DNA unpacking a super.img can create extra logical partitions (my_product,
// odm_dlkm, ...); those must be deleted. system_ext may legitimately appear
// after unpacking super, and Android-10 launch devices legitimately lack it,
// so system_ext is OPTIONAL (never required, never pruned when present).
int waitPartDirsAndPort(const fs::path& target, const std::wstring& tag) {
    int QUIET_NEED = 20;
    if (const char* q = std::getenv("HP_DNA_QUIET")) {
        const int v = std::atoi(q);
        if (v > 0) QUIET_NEED = v;
    }
    constexpr unsigned long long HIGH_WRITE = 1024ULL * 1024ULL;
    int quiet = 0;
    unsigned long long prev = dirSize(target);
    const auto monStart = std::chrono::steady_clock::now();
    for (int sec = 1;; ++sec) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto miss = missingPartDirs(target);
        const int folders = countSubDirs(target);
        const unsigned long long now = dirSize(target);
        const unsigned long long delta = now > prev ? now - prev : 0;
        prev = now;
        const bool high = delta >= HIGH_WRITE;
        const bool ready = miss.empty() && !high;
        quiet = ready ? quiet + 1 : 0;
        long long el = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - monStart).count();
        if (const char* fe = std::getenv("HP_MONITOR_FAKE_SEC"))
            el = std::atoll(fe) + sec;
        const bool slow = el > 30 * 60;
        const int printEvery = slow ? 15 : 5;
        if (sec % printEvery == 0 || quiet >= QUIET_NEED)
            println(msg_dna::MON_1 + std::to_wstring(sec) + msg_dna::MON_2 +
                    std::to_wstring(folders) +
                    L" \u4E2A\uFF08\u6309\u540D\u5B57\u5FC5\u9700 " +
                    std::to_wstring((int)requiredPartCount() - (int)miss.size()) +
                    L"/" + std::to_wstring(requiredPartCount()) + L"\uFF09" +
                    msg_dna::MON_3 + std::to_wstring(delta / 1024 / 1024) +
                    L" MiB" + msg_dna::MON_4 + std::to_wstring(quiet) +
                    L"/" + std::to_wstring(QUIET_NEED) + L"s" +
                    (slow ? L"\uFF0830-60\u5206\u949F\u6BB5\uFF0C\u6BCF15\u79D2\u5237\u65B0\uFF09" : std::wstring()));
        if (quiet >= QUIET_NEED) {
            println(msg_dna::FINISH);
            println(msg_dna::PART1);
            const auto extra = pruneExtraParts(target);
            for (const auto& d : extra)
                println(msg_dna::SUPER_PRUNE + d);
            println(msg_dna::SUPER_PRUNEN + std::to_wstring(extra.size()) +
                    L" \u4E2A\u591A\u4F59\u6761\u76EE\uFF08tag\uFF1A" + tag + L"\uFF09");
            return handOffToPort(target);
        }
        if (el > 60 * 60) {
            println(msg_dna::DNA_TIMEOUT);
            return 1;
        }
    }
}

// All 6 known names, used to move optional system_ext/mi_ext too when DNA
// happened to produce them.
std::vector<std::wstring> isPartNameSet() {
    std::vector<std::wstring> v;
    for (const auto& x : kPartsRequired) v.push_back(x);
    for (const auto& x : kPartsOptional)  v.push_back(x);
    return v;
}

// Collect <part>.img produced when DNA stops at "img only". Look at BOTH the
// project root and the DNA output folder (DNA_out / DNA_output / out / ...).
std::map<std::wstring, fs::path> collectPartImgs(const fs::path& proj,
                                                  const fs::path& out) {
    std::map<std::wstring, fs::path> m;
    auto scan = [&](const fs::path& d) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) return;
        ec.clear();
        for (fs::directory_iterator
                 it(d, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                const std::wstring lo =
                    lowerAscii(it->path().filename().wstring());
                if (lo.size() > 4 && lo.substr(lo.size() - 4) == L".img") {
                    const std::wstring stem = lo.substr(0, lo.size() - 4);
                    if (isPartName(stem) && !m.count(stem))
                        m[stem] = it->path();
                }
            }
            ec.clear();
        }
    };
    scan(proj);
    if (!out.empty()) scan(out);
    return m;
}

// Delete .img whose stem is NOT a known partition and is NOT super.
std::vector<std::wstring> pruneExtraImgFiles(const std::vector<fs::path>& dirs) {
    std::vector<fs::path> victims;
    std::vector<std::wstring> deleted;
    std::error_code ec;
    for (const auto& d : dirs) {
        if (!fs::is_directory(d, ec)) { ec.clear(); continue; }
        ec.clear();
        for (fs::directory_iterator
                 it(d, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                const std::wstring lo =
                    lowerAscii(it->path().filename().wstring());
                if (lo.size() > 4 && lo.substr(lo.size() - 4) == L".img") {
                    const std::wstring stem = lo.substr(0, lo.size() - 4);
                    if (!isPartName(stem) && stem != L"super")
                        victims.push_back(it->path());
                }
            }
            ec.clear();
        }
    }
    for (const auto& v : victims) {
        deleted.push_back(v.filename().wstring());
        fs::remove_all(v, ec);
        ec.clear();
    }
    return deleted;
}

// ---- super.img route ------------------------------------------------------
int runUseDNASuper(const std::wstring& superImgW) {
    println(msg_dna::SUPER_TITLE);
    const fs::path superImg(superImgW);
    std::error_code ec;
    if (!fs::is_regular_file(superImg, ec)) {
        println(msg_dna::SUPER_NOFILE + superImg.wstring());
        return 1;
    }
    println(msg_dna::SUPER_HINT1);
    println(msg_dna::SUPER_HINT2);
    println(msg_dna::SUPER_SET + requiredPartsText() + msg_dna::SUPER_OPT);
    println(msg_dna::SUPER_ENV);
    const std::wstring ans = readLine(msg_dna::SUPER_ASK);
    const bool mode2 = (ans == L"2");
    println(mode2 ? msg_dna::SUPER_M2 : msg_dna::SUPER_M1);
    println(msg_dna::SUPER_DNAM);

    const std::wstring dna = resolveDnaExe({});
    if (dna.empty()) {
        println(msg_dna::NO_EXE);
        return 1;
    }
    println(msg_dna::LAUNCH);
    println(msg_dna::LAUNCH_PATH + dna);
    println(msg_dna::LAUNCH_CWD + fs::path(dna).parent_path().wstring());
    const DnaLaunch lr = launchDna(dna);
    if (!lr.started) {
        println(msg_dna::LAUNCH_FAIL);
        println(msg_dna::LAUNCH_ERR + std::to_wstring(lr.lastError) +
                L"\uFF1A" + dnaErrText(lr.lastError));
        printDnaLaunchDiag(dna, lr.workDir, fs::path(dna).parent_path());
        println(msg_dna::LAUNCH_MANUAL_1);
        println(msg_dna::LAUNCH_MANUAL_2);
    } else {
        println(msg_dna::LAUNCH_OK + lr.method + L"\uFF09");
        if (lr.exitedEarly) {
            println(msg_dna::LAUNCH_EARLY + std::to_wstring(lr.exitCode));
            println(msg_dna::LAUNCH_EARLY_TIP);
        }
        std::ofstream mf("./.hp_dna_window",
                         std::ios::binary | std::ios::trunc);
        if (mf) {
            mf << "DNA_WINDOW_OPENED_BY_HYPERPORT\n";
            mf.close();
            println(msg_dna::WINDOW_MARK_H);
        }
    }

    println(msg_dna::TIP_HEAD);
    println(msg_dna::TIP_0);
    println(msg_dna::TIP_NAME);
    const fs::path base = fs::path(dna).parent_path();
    std::wstring name;
    fs::path target = pickProject(base, name);
    if (target.empty()) {
        name = readLine(msg_dna::ASK_NAME);
        while (name.empty()) name = readLine(msg_dna::EMPTY_NAME);
        target = base / (L"DNA_" + name);
        fs::create_directories(target, ec);
        ec.clear();
    }
    println(msg_dna::TARGET + target.wstring());

    println(msg_dna::IO_DETECT);
    const IoDirs io = resolveIoDirs(target);
    println(msg_dna::IO_IN + io.in.wstring());
    println(msg_dna::IO_OUT + io.out.wstring());

    const fs::path inSuper = io.in / L"super.img";
    if (!moveFile(superImg, inSuper, true)) {
        println(L"[\u8B66\u544A] super.img \u79FB\u52A8\u5931\u8D25\uFF0C\u5C1D\u8BD5\u539F\u5730\u4F7F\u7528\uFF1A" +
                superImg.wstring());
    } else {
        println(msg_dna::SUPER_MOVED + inSuper.wstring());
    }
    println(msg_dna::SUPER_TIP);

    if (!mode2) {
        // ---- mode 1: DNA stops at per-partition .img ----
        println(msg_dna::SUPER_MONIMG);
        int QUIET_NEED = 20;
        if (const char* q = std::getenv("HP_DNA_QUIET")) {
            const int v = std::atoi(q);
            if (v > 0) QUIET_NEED = v;
        }
        constexpr unsigned long long HIGH_WRITE = 1024ULL * 1024ULL;
        int quiet = 0;
        unsigned long long prev = dirSize(target);
        const auto st = std::chrono::steady_clock::now();
        std::map<std::wstring, fs::path> imgs;
        for (int sec = 1;; ++sec) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            imgs = collectPartImgs(target, io.out);
            int have = 0;
            for (const auto& n : requiredParts())
                if (imgs.count(n)) ++have;
            const unsigned long long now = dirSize(target);
            const unsigned long long delta = now > prev ? now - prev : 0;
            prev = now;
            const bool high = delta >= HIGH_WRITE;
            const bool ready = (have == (int)requiredPartCount()) && !high;
            quiet = ready ? quiet + 1 : 0;
            if (sec % 5 == 0 || quiet >= QUIET_NEED)
                println(L"[super-img] \u7B2C " + std::to_wstring(sec) +
                        L" \u79D2\uFF1A\u6309\u540D\u5B57\u627E\u5230\u5206\u533A img " + std::to_wstring(have) +
                        L"/" + std::to_wstring(requiredPartCount()) +
                        L"\uFF0C\u5B89\u9759 " + std::to_wstring(quiet) + L"/" +
                        std::to_wstring(QUIET_NEED) + L"s");
            if (quiet >= QUIET_NEED) break;
            long long el = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - st).count();
            if (const char* fe = std::getenv("HP_MONITOR_FAKE_SEC"))
                el = std::atoll(fe) + sec;
            if (el > 60 * 60) {
                println(msg_dna::SUPER_TIMEOUT);
                return 1;
            }
        }
        println(msg_dna::SUPER_IMGOK);
        const auto extra = pruneExtraImgFiles({target, io.out, io.in});
        for (const auto& d : extra)
            println(msg_dna::SUPER_IMGDEL + d);
        for (const auto& n : isPartNameSet()) {
            auto it = imgs.find(n);
            if (it == imgs.end()) continue;
            const fs::path to = io.in / (n + L".img");
            if (moveFile(it->second, to, true))
                println(msg_dna::SUPER_IMGIN + to.wstring());
        }
        if (fs::exists(inSuper, ec)) {
            fs::remove(inSuper, ec);
            ec.clear();
            println(msg_dna::SUPER_IMGRM);
        }
        println(msg_dna::SUPER_TIP4);
    } else {
        println(msg_dna::SUPER_MONDIR);
    }

    // Reuse the SAME Part-1 verdict as the normal six-img route.
    println(msg_dna::MONITOR);
    return waitPartDirsAndPort(target, mode2 ? L"super \u65B9\u5F0F2"
                                             : L"super \u65B9\u5F0F1");
}

int runUseDNA() {
    println(msg_dna::TITLE);
    const fs::path src = resolveImgSource();
    if (src.empty()) {
        println(msg_dna::NO_SRC + joinW(missingRequiredImgs(L"./output")));
        return 1;
    }
    const bool consume = (src.filename().wstring() == L"extract");
    println(msg_dna::SRC_INFO + src.wstring() +
            (consume ? L"\uFF08\u5168\u91CF\u89E3\u538B\u4E34\u65F6\u76EE\u5F55\uFF0C\u79FB\u52A8\u540E\u6E90\u6587\u4EF6\u5220\u9664\uFF09"
                     : L"\uFF08\u6682\u5B58\u76EE\u5F55\uFF0C\u4FDD\u7559\u6E90\u6587\u4EF6\uFF09"));
    println(msg_dna::OUTPUT_OK);

    const std::wstring dna = resolveDnaExe({});
    if (dna.empty()) {
        println(msg_dna::NO_EXE);
        return 1;
    }

    println(msg_dna::LAUNCH);
    println(msg_dna::LAUNCH_PATH + dna);
    println(msg_dna::LAUNCH_CWD + fs::path(dna).parent_path().wstring());
    const DnaLaunch lr = launchDna(dna);
    if (!lr.started) {
        println(msg_dna::LAUNCH_FAIL);
        println(msg_dna::LAUNCH_ERR + std::to_wstring(lr.lastError) +
                L"\uFF1A" + dnaErrText(lr.lastError));
        println(L"      \u5404\u65B9\u5F0F\u9519\u8BEF\u7801\uFF1A" + lr.attempts);
        printDnaLaunchDiag(dna, lr.workDir, fs::path(dna).parent_path());
        println(msg_dna::LAUNCH_MANUAL_1);
        println(msg_dna::LAUNCH_MANUAL_2);
        println(msg_dna::LAUNCH_MANUAL_3);
        {
            resume::State rs;
            rs.phase = L"START"; rs.stage = L"DNA";
            rs.status = L"FAILED";
            rs.note = L"run.exe \u81EA\u52A8\u542F\u52A8\u5931\u8D25";
            resume::save(rs);
        }
        std::error_code ec;
        fs::remove(L"./.hp_dna_window", ec);
    } else {
        println(msg_dna::LAUNCH_OK + lr.method + L"\uFF09");
        if (lr.windowKept) println(msg_dna::LAUNCH_DIAG_KEEP);
        if (lr.exitedEarly) {
            println(msg_dna::LAUNCH_EARLY + std::to_wstring(lr.exitCode));
            println(msg_dna::LAUNCH_EARLY_TIP);
            printDnaLaunchDiag(dna, lr.workDir, fs::path(dna).parent_path());
        }
        // Remember a DNA window is (probably) still open. Step 16 reuses it
        // instead of starting a second run.exe that prints "error".
        // Narrow ASCII marker: portable across libstdc++ / MSVC, and the
        // content is irrelevant -- only existence matters to step 16.
        std::ofstream mf("./.hp_dna_window",
                         std::ios::binary | std::ios::trunc);
        if (mf) {
            mf << "DNA_WINDOW_OPENED_BY_HYPERPORT\n";
            mf.close();
            println(msg_dna::WINDOW_MARK_H);
        }
    }

    println(msg_dna::TIP_HEAD);
    println(msg_dna::TIP_0);
    println(msg_dna::TIP_NAME);

    // run.exe's own directory is authoritative: DNA creates DNA_<name> there.
    const fs::path base = fs::path(dna).parent_path();
    std::wstring name;
    fs::path target = pickProject(base, name);
    std::error_code ec;
    if (target.empty()) {
        // Fallback only when auto-detection timed out.
        name = readLine(msg_dna::ASK_NAME);
        while (name.empty()) name = readLine(msg_dna::EMPTY_NAME);
        target = base / (L"DNA_" + name);
        fs::create_directories(target, ec);
        ec.clear();
    }
    println(msg_dna::TARGET + target.wstring());

    println(msg_dna::IO_DETECT);
    const IoDirs io = resolveIoDirs(target);
    if (io.createdIn)
        println(std::wstring(msg_dna::IO_CREATE) + L" -> " + io.in.filename().wstring());
    if (io.createdOut)
        println(std::wstring(msg_dna::IO_CREATE) + L" -> " + io.out.filename().wstring());
    println(msg_dna::IO_IN + io.in.wstring());
    println(msg_dna::IO_OUT + io.out.wstring());

    println(msg_dna::MOVE);
    for (const auto& img : kImgs) {
        const fs::path from = src / img;
        const fs::path to   = io.in / img;
        if (!moveFile(from, to, consume))
            println(L"[\u8B66\u544A] \u79FB\u52A8\u5931\u8D25\uFF1A" + from.wstring());
        println((consume ? std::wstring(msg_dna::MOVED)
                         : std::wstring(msg_dna::COPIED)) +
                from.wstring() + L" -> " + to.wstring());
    }
    println(msg_dna::MOVE_DONE);

    println(msg_dna::TIP_4);
    println(msg_dna::MONITOR);
    // Judge by partition NAME (5 required + optional mi_ext), not by a bare
    // folder count; delete any extra logical partitions DNA created.
    return waitPartDirsAndPort(target, L"\u516D\u4EF6\u5957\u8DEF\u7EBF");
}

extern int runUsePD(const std::wstring& input);   // usePD.cpp
extern int runUseDNA();                           // useDNA.cpp
extern int runUseDNASuper(const std::wstring& superImg); // super.img route

namespace msg_start {
constexpr auto BANNER      = L"===== HyperPort \u7B2C\u4E00\u6B65\uFF1A\u955C\u50CF\u63D0\u53D6\u4E0E\u89E3\u5305 =====";
constexpr auto DEV_D0      = L"[\u5F00\u53D1\u8005\u9009\u9879] 0 / \u56DE\u8F66\uFF1A\u6B63\u5E38\u6D41\u7A0B\uFF08\u68C0\u67E5 source \u4E0B\u7684 zip \u5361\u5237\u5305 / tgz \u7EBF\u5237\u5305\uFF09";
constexpr auto DEV_D1      = L"           1\uFF1A\u6D4B\u8BD5 payload \u89E3\u5305\uFF08\u8DF3\u8FC7\u5305\u6821\u9A8C\uFF0C\u68C0\u6D4B payload.bin \u540E\u76F4\u63A5\u8FDB usePD\uFF09";
constexpr auto DEV_D2      = L"           2\uFF1A\u6D4B\u8BD5 DNA \u89E3\u538B\u955C\u50CF\uFF08\u8DF3\u8FC7\u5305\u6821\u9A8C\uFF0C\u68C0\u6D4B output \u516D\u4EF6\u5957\u540E\u76F4\u63A5\u8FDB useDNA\uFF09";
constexpr auto DEV_D3      = L"           3\uFF1A\u76F4\u63A5\u4FEE\u7CFB\u7EDF bug\uFF08\u542F\u52A8 bugfix.exe \u5FAA\u73AF\u4FEE\u590D 10 \u9879\uFF0C\u7ED5\u8FC7\u5305\u6821\u9A8C\u4E0E DNA \u89E3\u5305\uFF09";
constexpr auto ASK_CHOICE  = L"\u8BF7\u9009\u62E9\uFF1A";

constexpr auto DEV_BF_TITLE  = L"[\u5F00\u53D1\u8005\u9009\u9879\uFF1A\u76F4\u63A5\u4FEE\u7CFB\u7EDF bug] \u5DF2\u7ED5\u8FC7\u5305\u6821\u9A8C\uFF0C\u76F4\u63A5\u8FDB\u5165\u7CFB\u7EDF bug \u4FEE\u590D";
constexpr auto DEV_BF_LAUNCH = L"\u5373\u5C06\u542F\u52A8\u4EA4\u4E92\u4FEE\u590D\u7A0B\u5E8F\uFF1A";
constexpr auto DEV_BF_HINT   = L"\u63D0\u793A\uFF1Abugfix.exe \u662F\u4EA4\u4E92\u5FAA\u73AF\uFF08\u6BCF\u8F6E\u9009\u4E00\u4E2A bug / 0 \u9000\u51FA\uFF09\uFF0C\u4F7F\u7528\u72EC\u7ACB 8 \u5C0F\u65F6\u4E0A\u9650\uFF0C\u4E0D\u4F1A\u88AB\u8F85\u52A9\u8FDB\u7A0B\u7684 1 \u5C0F\u65F6\u8BEF\u6740";
constexpr auto DEV_BF_NOEXE  = L"[\u9519\u8BEF] \u672A\u627E\u5230 bugfix.exe\uFF08\u5DF2\u67E5\u5F53\u524D\u76EE\u5F55\u4E0E exe \u540C\u7EA7\u76EE\u5F55\uFF09\u3002\u8BF7\u5148\u7F16\u8BD1\uFF1Ag++ -std=c++20 -static bugfix.cpp -o bugfix.exe\uFF0C\u6216\u76F4\u63A5\u8FD0\u884C build.cmd";
constexpr auto DEV_BF_DONE   = L"bugfix.exe \u5DF2\u9000\u51FA\uFF0C\u8FD4\u56DE\u7801\uFF1A";

constexpr auto DEV_PD_TITLE  = L"[\u6D4B\u8BD5\u8282\u70B9\uFF1Apayload \u89E3\u5305] \u5DF2\u7ED5\u8FC7\u5B8C\u6574\u6821\u9A8C";
constexpr auto DEV_PD_SCAN   = L"[STEP] \u6B63\u5728\u68C0\u6D4B payload.bin \u662F\u5426\u5B58\u5728 ...";
constexpr auto DEV_PD_FOUND  = L"\u68C0\u6D4B\u5230\u72EC\u7ACB payload.bin\uFF1A";
constexpr auto DEV_PD_CALL   = L"\u76F4\u63A5\u8C03\u7528 usePD.cpp\uFF0C\u4F7F\u7528\u8BE5\u6587\u4EF6\u4F5C\u4E3A payload_dumper \u8F93\u5165";
constexpr auto DEV_PD_NOFILE = L"\u672A\u627E\u5230\u72EC\u7ACB payload.bin\uFF0C\u6539\u4E3A\u68C0\u6D4B zip \u5361\u5237\u5305\u5185\u7684 payload.bin";
constexpr auto DEV_PD_ZIP_OK = L"zip \u5185\u68C0\u6D4B\u5230 payload.bin\uFF0C\u76F4\u63A5\u628A\u5B8C\u6574 zip \u4EA4\u7ED9 usePD.cpp\uFF08\u4E0D\u88C1\u526A\u3001\u4E0D\u63D0\u53D6\u3001\u4E0D\u6821\u9A8C\u516D\u4EF6\u5957\uFF09";
constexpr auto DEV_PD_ERR    = L"[\u9519\u8BEF] \u672A\u68C0\u6D4B\u5230 payload.bin\uFF0C\u6D4B\u8BD5\u8282\u70B9\u7EC8\u6B62\u3002\u8BF7\u628A payload.bin \u653E\u5230\u7A0B\u5E8F\u76EE\u5F55\u6216 source/\uFF0C\u6216\u653E\u5165\u542B payload.bin \u7684 zip \u5361\u5237\u5305\uFF08tgz \u7EBF\u5237\u5305\u4E0D\u542B payload.bin\uFF09\u3002";
constexpr auto DEV_PD_NOTZIP = L"[\u9519\u8BEF] \u6240\u9009\u4E3A tgz \u7EBF\u5237\u5305\uFF0C\u4E0D\u542B payload.bin\uFF1B\u8BF7\u6539\u9009 zip \u5361\u5237\u5305";

constexpr auto DEV_DNA_TITLE = L"[\u6D4B\u8BD5\u8282\u70B9\uFF1ADNA \u89E3\u538B\u955C\u50CF] \u5DF2\u7ED5\u8FC7\u5B8C\u6574\u6821\u9A8C";
constexpr auto DEV_DNA_SCAN  = L"[STEP] \u6B63\u5728\u68C0\u6D4B ./output \u4E0B\u6240\u9700\u7684 6 \u4E2A\u955C\u50CF ...";
constexpr auto DEV_DNA_OK    = L"output \u516D\u4EF6\u5957\u9F50\u5168\uFF0C\u76F4\u63A5\u8C03\u7528 useDNA.cpp";
constexpr auto DEV_DNA_ERR   = L"[\u9519\u8BEF] ./output \u7F3A\u5C11\uFF1A";

constexpr auto CHECK_SOURCE = L"[STEP] \u6B63\u5728\u68C0\u67E5 source \u76EE\u5F55\u4E2D\u7684 zip / tgz \u5305 ...";
constexpr auto NO_SOURCE    = L"[\u9519\u8BEF] source \u76EE\u5F55\u4E0D\u5B58\u5728\u6216\u6CA1\u6709 zip / tgz \u5305";
constexpr auto FOUND_A      = L"\u627E\u5230 ";
constexpr auto FOUND_B      = L" \u4E2A\u5305\uFF08zip=\u5361\u5237 / tgz=\u7EBF\u5237\uFF09\uFF1A";
constexpr auto ASK_ZIP      = L"\u8BF7\u9009\u62E9\u5305\u7F16\u53F7\uFF08\u6216\u76F4\u63A5\u8F93\u5165\u6587\u4EF6\u540D\uFF09\uFF1A";
constexpr auto BAD_SEL      = L"[\u9519\u8BEF] \u9009\u62E9\u65E0\u6548";
constexpr auto VIEW_ZIP     = L"[STEP] \u6B63\u5728\u67E5\u770B zip \u5361\u5237\u5305\u5185\u5BB9\uFF1A";
constexpr auto TOTAL_A      = L"  \u6761\u76EE\u603B\u6570\uFF1A";
constexpr auto TOTAL_B      = L"";
constexpr auto SAMPLE_HEAD  = L"  \u793A\u4F8B\u6761\u76EE\uFF08\u6700\u591A 20 \u6761\uFF09\uFF1A";
constexpr auto LIST_FAIL    = L"[\u9519\u8BEF] \u65E0\u6CD5\u8BFB\u53D6\u538B\u7F29\u5305\u5185\u5BB9\uFF08\u5185\u7F6E\u89E3\u6790 / tar.exe / PowerShell \u4E09\u79CD\u65B9\u5F0F\u5747\u5931\u8D25\uFF0C\u8BCA\u65AD\u89C1\u4E0A\u65B9\uFF09";
constexpr auto ENV_DIR      = L"[\u73AF\u5883] \u5DE5\u4F5C\u76EE\u5F55\uFF1A";
constexpr auto ENV_SIZE     = L"[\u73AF\u5883] \u5305\u5927\u5C0F\uFF1A";
constexpr auto ENV_TOOL     = L"[\u73AF\u5883] \u7CFB\u7EDF\u5DE5\u5177\uFF1Atar=";
constexpr auto ENV_PS       = L"  powershell=";
constexpr auto ZIP_CPP_OK   = L"[\u8BFB\u53D6] \u4F7F\u7528\u5185\u7F6E ZIP \u89E3\u6790\u5217\u51FA\u6761\u76EE\uFF08\u4E0D\u8C03\u7528 PowerShell / tar.exe\uFF0C\u517C\u5BB9 Win10 22H2 \u4EFB\u610F\u6267\u884C\u7B56\u7565\uFF09";
constexpr auto ZIP_CPP_SKIP = L"  \u5185\u7F6E ZIP \u89E3\u6790\u672A\u6210\u529F\uFF0C\u6539\u7528 tar.exe ...";
constexpr auto ZIP_CPP_DIAG = L"  \u5185\u7F6E\u89E3\u6790\u8BCA\u65AD\uFF1A";
constexpr auto ZIP_TAR_DIAG = L"  tar.exe \u8BCA\u65AD\uFF1A";
constexpr auto LIST_HINT2   = L"  \u5982\u4ECD\u5931\u8D25\uFF1A\u786E\u8BA4 zip \u672A\u635F\u574F\u3001\u672A\u88AB\u52A0\u5BC6\uFF1B\u6216\u628A\u5305\u653E\u5230\u65E0\u7A7A\u683C/\u65E0\u4E2D\u6587\u7684\u77ED\u8DEF\u5F84\u4E0B\u91CD\u8BD5";
constexpr auto CHK_PAYLOAD  = L"[\u68C0\u67E5] payload.bin\uFF1A";
constexpr auto CHK_IMAGES   = L"[\u68C0\u67E5] images/ \u5FC5\u9700\u955C\u50CF\uFF1A";
constexpr auto FOUND        = L"\u627E\u5230";
constexpr auto NOT_FOUND    = L"\u672A\u627E\u5230";
constexpr auto COMPLETE     = L"\u9F50\u5168";
constexpr auto MISSING      = L"\u7F3A\u5C11 ";
constexpr auto ERR_INVALID  = L"[\u9519\u8BEF] \u538B\u7F29\u5305\u65E2\u6CA1\u6709 payload.bin\uFF0Cimages/ \u4E0B\u5FC5\u9700\u955C\u50CF\u4E5F\u4E0D\u9F50\u5168\uFF0C\u7EC8\u6B62\u3002\u7F3A\u5C11\uFF1A";
constexpr auto PRUNE        = L"[STEP] images \u8DEF\u7EBF\uFF1A\u6E05\u7406 zip\uFF0C\u4EC5\u4FDD\u7559 payload.bin \u4E0E images/ \u4E0B\u7684\u6587\u4EF6 ...";
constexpr auto PRUNE_DEL    = L"  - \u5220\u9664\uFF1A";
constexpr auto PRUNE_A      = L"\u6E05\u7406\u5B8C\u6210\uFF0C\u5171\u5220\u9664 ";
constexpr auto PRUNE_B      = L" \u4E2A\u65E0\u5173\u6761\u76EE";
constexpr auto EXTRACT      = L"[STEP] images \u8DEF\u7EBF\uFF1A\u628A zip \u5185 6 \u4E2A\u955C\u50CF\u91CA\u653E\u5230 ./output ...";
constexpr auto EXTRACTED    = L"  \u91CA\u653E\uFF1A";
constexpr auto EXTRACT_FAIL = L"[\u9519\u8BEF] \u91CA\u653E\u5230 ./output \u5931\u8D25\uFF0C\u7F3A\u5C11\uFF1A";
constexpr auto ROUTE_PD     = L"[\u6D41\u7A0B] \u5224\u5B9A\u4E3A payload \u8DEF\u7EBF -> \u8C03\u7528 usePD.cpp";
constexpr auto ROUTE_DNA    = L"[\u6D41\u7A0B] \u5224\u5B9A\u4E3A images \u8DEF\u7EBF -> \u8C03\u7528 useDNA.cpp";
constexpr auto PS_ERR       = L"[\u9519\u8BEF] \u65E0\u6CD5\u5199\u5165\u4E34\u65F6 PowerShell \u811A\u672C";
constexpr auto ZIP_TAR_OK   = L"[\u8BFB\u53D6] \u4F7F\u7528 Windows \u81EA\u5E26 tar.exe \u5217\u51FA zip \u6761\u76EE\uFF08\u65E0\u9700 PowerShell/.NET\uFF09";
constexpr auto ZIP_PS_OK    = L"[\u8BFB\u53D6] tar.exe \u4E0D\u53EF\u7528\uFF0C\u5DF2\u56DE\u9000 PowerShell \u5217\u51FA zip \u6761\u76EE";
constexpr auto ZIP_TAR_SKIP = L"  tar.exe \u672A\u5217\u51FA\u6761\u76EE\uFF0C\u6539\u7528 PowerShell ...";
constexpr auto ZIP_PS_DIAG  = L"  PowerShell \u8BCA\u65AD\uFF1A";
constexpr auto LIST_DIAG    = L"[\u8BCA\u65AD] zip \u8BFB\u53D6\u5168\u90E8\u5931\u8D25\uFF1A";
constexpr auto LIST_HINT    = L"  \u8BF7\u786E\u8BA4 zip \u672A\u635F\u574F\u3001\u672A\u88AB\u5360\u7528\uFF1BWin10 1803+ \u81EA\u5E26 C:\\\\Windows\\\\System32\\\\tar.exe";
constexpr auto PRUNE_WARN   = L"[\u8B66\u544A] \u6E05\u7406\u538B\u7F29\u5305\u5185\u65E0\u5173\u6761\u76EE\u5931\u8D25\uFF08\u4E0D\u5F71\u54CD\u540E\u7EED\uFF0C\u539F\u5305\u4FDD\u6301\u4E0D\u52A8\uFF09";
constexpr auto EXTRACT_TAR  = L"[\u8BFB\u53D6] \u4F7F\u7528 tar.exe \u7CBE\u786E\u89E3\u538B\u5305\u5185\u5B58\u5728\u7684\u5DF2\u77E5\u5206\u533A\u955C\u50CF\u5230 ./output";
constexpr auto EXTRACT_PS   = L"[\u8BFB\u53D6] tar.exe \u89E3\u538B\u672A\u6210\u529F\uFF0C\u56DE\u9000 PowerShell \u91CA\u653E\u5DF2\u77E5\u5206\u533A\u955C\u50CF";

constexpr auto PD_DIRECT_A  = L"[STEP] payload \u8DEF\u7EBF\uFF1Apayload_dumper \u53EF\u76F4\u63A5\u8BFB\u53D6\u5B8C\u6574 zip \u5361\u5237\u5305\u5185\u7684 payload.bin";
constexpr auto PD_DIRECT_B  = L"       \u4E0D\u9884\u5148\u89E3\u538B\u3001\u4E0D\u63D0\u53D6 payload.bin\u3001\u4E0D\u88C1\u526A\u539F\u5305\uFF0C\u539F zip \u4FDD\u6301\u4E0D\u52A8";
constexpr auto PD_SKIP_PRUNE= L"       \u56E0\u6B64\u8DF3\u8FC7\u6E05\u7406\u6B65\u9AA4\uFF0C\u76F4\u63A5\u628A\u539F\u59CB zip \u8DEF\u5F84\u4EA4\u7ED9 usePD.cpp";

constexpr auto TGZ_TITLE    = L"[\u7EBF\u5237\u5305] \u68C0\u6D4B\u5230 tgz \u683C\u5F0F\uFF0C\u8D70 images \u8DEF\u7EBF\uFF08\u4E0D\u7ECF payload_dumper\uFF09";
constexpr auto TGZ_EXTRACT  = L"[STEP] \u6B63\u5728\u89E3\u538B tgz \u7EBF\u5237\u5305 ...";
constexpr auto TGZ_CMD      = L"  \u6267\u884C\uFF1A";
constexpr auto TGZ_FALLBACK = L"  tar.exe \u89E3\u538B\u5931\u8D25\uFF0C\u6539\u7528 7z \u91CD\u8BD5 ...";
constexpr auto TGZ_FAIL     = L"[\u9519\u8BEF] tgz \u89E3\u538B\u5931\u8D25\uFF0C\u8BF7\u786E\u8BA4\u7CFB\u7EDF\u81EA\u5E26 tar.exe \u6216\u5DF2\u5B89\u88C5 7z";
constexpr auto TGZ_OPEN     = L"[STEP] \u5728\u89E3\u538B\u76EE\u5F55\u4E2D\u9010\u5C42\u6253\u5F00\uFF0C\u76F4\u5230\u540C\u7EA7\u51FA\u73B0 images \u76EE\u5F55 ...";
constexpr auto TGZ_ENTER    = L"  \u8FDB\u5165\uFF1A";
constexpr auto TGZ_FOUND    = L"  \u627E\u5230 images \u76EE\u5F55\uFF1A";
constexpr auto TGZ_NOIMG    = L"[\u9519\u8BEF] \u89E3\u538B\u76EE\u5F55\u4E2D\u59CB\u7EC8\u6CA1\u6709\u627E\u5230 images \u76EE\u5F55\uFF0C\u7EBF\u5237\u5305\u7ED3\u6784\u4E0D\u7B26\uFF0C\u7EC8\u6B62";
constexpr auto TGZ_CHECK    = L"[STEP] \u6253\u5F00 images \u76EE\u5F55\uFF0C\u68C0\u67E5 6 \u4E2A\u955C\u50CF\u662F\u5426\u90FD\u5728 ...";
constexpr auto TGZ_HAVE     = L"  \u5DF2\u627E\u5230\uFF1A";
constexpr auto TGZ_MISS     = L"[\u9519\u8BEF] images \u4E0B\u7F3A\u5C11\u5FC5\u9700\u955C\u50CF\uFF0C\u7EC8\u6B62\uFF1A";
constexpr auto TGZ_CLEAN    = L"[STEP] \u6E05\u7406\u89E3\u538B\u76EE\u5F55\uFF1A\u4EC5\u4FDD\u7559 images \u76EE\u5F55\u53CA\u5176\u5185\u5BB9 ...";
constexpr auto TGZ_CLEANDEL = L"  - \u5220\u9664\uFF1A";
constexpr auto TGZ_CLEANA   = L"\u6E05\u7406\u5B8C\u6210\uFF0C\u5171\u5220\u9664 ";
constexpr auto TGZ_CLEANB   = L" \u4E2A\u65E0\u5173\u6761\u76EE";
constexpr auto TGZ_COPY     = L"[STEP] \u628A images \u4E0B 6 \u4E2A\u955C\u50CF\u590D\u5236\u5230 ./output ...";
constexpr auto TGZ_COPIED   = L"  \u590D\u5236\uFF1A";
constexpr auto TGZ_COPY_FAIL= L"[\u9519\u8BEF] \u590D\u5236\u5230 ./output \u5931\u8D25\uFF1A";
constexpr auto TGZ_ROUTE    = L"[\u6D41\u7A0B] \u7EBF\u5237\u5305 images \u516D\u4EF6\u5957\u9F50\u5168 -> \u8C03\u7528 DNA \u7684 run.exe\uFF08\u7ECF useDNA.cpp\uFF09";
constexpr auto TGZ_SUPER    = L"[\u7EBF\u5237\u5305] images \u4E0B\u68C0\u6D4B\u5230 super.img\uFF08\u52A8\u6001\u5206\u533A\u5BB9\u5668\uFF09\uFF0C\u4E0D\u518D\u8981\u6C42 6 \u4E2A\u6563\u88C5 img";
constexpr auto TGZ_SUPER_H  = L"  \u4E92\u65A5\u53EA\u5728\u300C\u7EBF\u5237\u5305\u89E3\u538B\u540E\u7684 images/\u300D\u8FD9\u4E00\u5C42\uFF1A\u6709 super.img \u5C31\u4E0D\u4F1A\u6709\u6563\u88C5 system_ext.img\uFF1Bsuper \u518D\u6B21\u89E3\u5305\u540E\u51FA\u73B0 system_ext \u5B8C\u5168\u6B63\u5E38\uFF0C\u51FA\u5382\u5B89\u535310\u7684\u8BBE\u5907\u6CA1\u6709 system_ext \u4E5F\u6B63\u5E38";
constexpr auto TGZ_SUPER_SET= L"  \u89E3\u5305\u540E\u6309\u540D\u5B57\u5224\u5B9A\uFF1A\u5FC5\u9700 ";
constexpr auto TGZ_SUPER_OPT= L"\uFF1B\u53EF\u9009 system_ext / mi_ext\uFF08\u51FA\u73B0\u5C31\u4FDD\u7559\uFF0C\u7F3A\u5931\u4E0D\u7B97\u5931\u8D25\uFF09";
constexpr auto TGZ_SUPER_ENV= L"  \u66F4\u8001\u8BBE\u5907\u82E5\u8FDE product/odm \u90FD\u6CA1\u6709\uFF0C\u53EF\u8BBE\u73AF\u5883\u53D8\u91CF HP_PART_REQUIRED=system,vendor \u7F29\u5C0F\u5FC5\u9700\u96C6\u5408";
constexpr auto TGZ_SUPER_DEL= L"  - \u5220\u9664\u65E0\u5173\u6761\u76EE\uFF08\u53EA\u4FDD\u7559 super.img\uFF09\uFF1A";
constexpr auto TGZ_SUPER_KEEP=L"  \u4FDD\u7559\uFF1A";
constexpr auto TGZ_SUPER_MV = L"  \u5DF2\u628A super.img \u63D0\u5230 images \u9876\u5C42\uFF1A";
constexpr auto TGZ_SUPER_GO = L"[\u6D41\u7A0B] \u53EA\u4FDD\u7559 super.img -> \u4EA4\u7ED9 DNA \u89E3\u5305\uFF08\u7ECF useDNA.cpp \u7684 super \u8DEF\u7EBF\uFF09";
constexpr auto TGZ_DIRS     = L"[\u7EBF\u5237\u5305] images \u4E0B\u5DF2\u662F\u5206\u533A\u76EE\u5F55\u5E03\u5C40\uFF08super \u5DF2\u88AB\u5F7B\u5E95\u89E3\u5230\u76EE\u5F55\uFF09";
constexpr auto TGZ_DIRS_HAVE= L"  \u5DF2\u627E\u5230\u5206\u533A\u76EE\u5F55\uFF1A";
constexpr auto TGZ_DIRS_MISS= L"[\u9519\u8BEF] \u5206\u533A\u76EE\u5F55\u6309\u540D\u5B57\u6821\u9A8C\uFF0C\u7F3A\u5C11\u5FC5\u9700\u5206\u533A\uFF1A";
constexpr auto TGZ_DIRS_DEL = L"  - \u5220\u9664\u591A\u4F59\u6587\u4EF6\u5939 / \u955C\u50CF\uFF08\u6309\u5206\u533A\u540D\u6821\u9A8C\uFF0C\u4E0D\u6309\u6587\u4EF6\u5939\u6570\u91CF\uFF09\uFF1A";
constexpr auto TGZ_DIRS_CNT = L"  \u5171\u5220\u9664 ";
constexpr auto TGZ_DIRS_GO  = L"[\u6D41\u7A0B] \u5206\u533A\u76EE\u5F55\u9F50\u5168 -> \u76F4\u63A5\u8FDB\u5165 port.exe \u79FB\u690D\u6B65\u9AA4";
constexpr auto TGZ_NONE     = L"[\u9519\u8BEF] images \u4E0B\u65E2\u6CA1\u6709 6 \u4E2A\u6563\u88C5 img\u3001\u4E5F\u6CA1\u6709 super.img\u3001\u4E5F\u6CA1\u6709\u6309\u540D\u5B57\u9F50\u5168\u7684\u5FC5\u9700\u5206\u533A\u76EE\u5F55";
constexpr auto TGZ_NONE_MI  = L"  \u7F3A\u5C11\u6563\u88C5\u955C\u50CF\uFF1A";
constexpr auto TGZ_NONE_MD  = L"  \u7F3A\u5C11\u5206\u533A\u76EE\u5F55\uFF1A";
constexpr auto TGZ_NONE_TIP = L"  \u63D0\u793A\uFF1A\u7EBF\u5237\u5305\u82E5\u53EA\u6709 super.img\uFF0C\u672C\u7A0B\u5E8F\u4F1A\u81EA\u52A8\u6E05\u7406\u5176\u5B83\u6587\u4EF6\u5E76\u4EA4\u7ED9 DNA \u89E3\u5305\uFF1Bsuper \u5185\u591A\u4F59\u7684\u5206\u533A\u4F1A\u5728\u89E3\u5305\u540E\u6309\u540D\u5B57\u5220\u6389";

constexpr auto RESUME_FOUND  = L"[\u6062\u590D] \u68C0\u6D4B\u5230\u4E0A\u6B21\u8FD0\u884C\u672A\u5B8C\u6210\uFF1A";
constexpr auto RESUME_FILE   = L"      \u4E2D\u65AD\u8BB0\u5F55\u6587\u4EF6\uFF1A./.hp_resume";
constexpr auto RESUME_ASK    = L"\u662F\u5426\u4ECE\u4E2D\u65AD\u5904\u7EE7\u7EED\uFF1F\uFF08\u56DE\u8F66=\u7EE7\u7EED\uFF0C\u8F93\u5165 n = \u4ECE\u5934\u91CD\u65B0\u5F00\u59CB\uFF09\uFF1A";
constexpr auto RESUME_GO     = L"[\u6062\u590D] \u4ECE\u4E2D\u65AD\u5904\u7EE7\u7EED\uFF1A";
constexpr auto RESUME_NONE   = L"[\u6062\u590D] \u9009\u62E9\u4ECE\u5934\u5F00\u59CB\uFF0C\u5DF2\u6E05\u9664\u65E7\u7684\u4E2D\u65AD\u8BB0\u5F55";
constexpr auto RESUME_CLEAR  = L"[\u6062\u590D] \u672C\u6B21\u6D41\u7A0B\u5B8C\u6210\uFF0C\u5DF2\u6E05\u9664\u4E2D\u65AD\u8BB0\u5F55";
constexpr auto RESUME_KEEP   = L"[\u6062\u590D] \u672C\u6B21\u672A\u6210\u529F\u5B8C\u6210\uFF0C\u4E2D\u65AD\u8BB0\u5F55\u5DF2\u4FDD\u7559\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u518D\u6B21\u8BE2\u95EE";
constexpr auto RESUME_PORT   = L"[\u6062\u590D] \u4E0A\u6B21\u79FB\u690D\u6B65\u9AA4\uFF08port.exe\uFF09\u6CA1\u6709\u8DD1\u5B8C\uFF0C\u6B63\u5728\u91CD\u65B0\u8C03\u7528 port.exe \u7EED\u8DD1 ...";
constexpr auto RESUME_LAUNCH = L"[\u6062\u590D] \u6267\u884C\uFF1A";
constexpr auto RESUME_NOPORT = L"[\u9519\u8BEF] \u672A\u627E\u5230 ./port.exe\uFF0C\u65E0\u6CD5\u7EED\u8DD1\u79FB\u690D\u6B65\u9AA4\u3002\u8BF7\u5148\u7F16\u8BD1 port.cpp";
constexpr auto RESUME_BAD    = L"[\u9519\u8BEF] \u4E2D\u65AD\u8BB0\u5F55\u4E0D\u5B8C\u6574\uFF08\u7F3A\u5C11\u5DE5\u7A0B\u76EE\u5F55/\u5305\u8DEF\u5F84\uFF09\uFF0C\u6539\u4E3A\u4ECE\u5934\u5F00\u59CB";
constexpr auto EXCEPTION     = L"[\u9519\u8BEF] \u7A0B\u5E8F\u53D1\u751F\u5F02\u5E38\uFF1A";
constexpr auto UNKNOWN_EX    = L"[\u9519\u8BEF] \u7A0B\u5E8F\u53D1\u751F\u672A\u77E5\u5F02\u5E38";
constexpr auto PAUSE         = L"\u6309\u56DE\u8F66\u952E\u9000\u51FA ... ";
constexpr auto BAD_SEL_LOOP  = L"[\u9519\u8BEF] \u9009\u62E9\u65E0\u6548\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165\uFF08\u53EF\u76F4\u63A5\u8F93\u5165\u6587\u4EF6\u540D\uFF0C\u6216\u8F93\u5165 q \u9000\u51FA\uFF09";
constexpr auto QUIT          = L"\u5DF2\u9000\u51FA\u3002";
} // namespace msg

namespace {

const fs::path kTmp = L"./.hp_tmp";

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

bool writeUtf8File(const fs::path& p, const std::wstring& text) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
    f.write((const char*)bom, 3);
    const std::string u8 = wideToUtf8(text);
    f.write(u8.data(), (std::streamsize)u8.size());
    return true;
}

std::wstring readUtf8File(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return L"";
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF &&
        (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
        bytes.erase(0, 3);
    return utf8ToWide(bytes);
}

std::vector<std::wstring> splitLines(const std::wstring& s) {
    std::vector<std::wstring> v;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'\n') {
            if (!cur.empty() && cur.back() == L'\r') cur.pop_back();
            v.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) v.push_back(cur);
    return v;
}

// PowerShell single-quoted-string escape: ' -> ''
std::wstring psQuote(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) {
        r += c;
        if (c == L'\'') r += L'\'';
    }
    return r;
}

// PowerShell is now only a FALLBACK. Hardened for Win10 22H2: absolute
// System32 path, quoted -File, -ExecutionPolicy Bypass, captured stderr.
std::wstring execPs(const std::wstring& body, const std::wstring& tag,
                    int* rcOut = nullptr, std::wstring* diagOut = nullptr) {
    fs::create_directories(kTmp);
    const fs::path ps1 = kTmp / (tag + L".ps1");
    if (!writeUtf8File(ps1, body)) {
        println(msg_start::PS_ERR);
        if (rcOut) *rcOut = -1;
        return L"";
    }
    const std::wstring ps =
        systemTool(L"WindowsPowerShell\\v1.0\\powershell.exe");
    const fs::path errFile = kTmp / (tag + L".err");
    std::error_code ec;
    fs::remove(errFile, ec);
    const std::wstring cmd = L"\"" + ps +
        L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
        ps1.wstring() + L"\"";
    const int rc = runCaptureToFile(ps, cmd, errFile);
    if (rcOut) *rcOut = rc;
    const std::wstring diag = readAcpFile(errFile);
    if (diagOut) *diagOut = diag;
    return readUtf8File(kTmp / (tag + L".out"));
}

// ---------------------------------------------------------------- pure ZIP
// Engine 0: parse the ZIP central directory ourselves. No PowerShell, no
// tar.exe, no .NET, no ExecutionPolicy, no PATH, no WOW64 redirection.
// Only metadata is read, so a multi-GB OTA zip (ZIP64) is handled instantly.
static unsigned zr16(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}
static unsigned long zr32(const unsigned char* p) {
    return (unsigned long)zr16(p) | ((unsigned long)zr16(p + 2) << 16);
}
static unsigned long long zr64(const unsigned char* p) {
    return (unsigned long long)zr32(p) |
           ((unsigned long long)zr32(p + 4) << 32);
}

static std::wstring zNameToWide(const std::string& s, bool utf8) {
    if (s.empty()) return {};
#ifdef _WIN32
    const UINT cp = utf8 ? CP_UTF8 : CP_ACP;   // GBK names on CP936 systems
#else
    const UINT cp = CP_UTF8;                   // Linux test harness
#endif
    const int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(),
                                      nullptr, 0);
    if (n > 0) {
        std::wstring w((size_t)n, L'\0');
        MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), n);
        return w;
    }
    // Last resort: byte-to-wide (ASCII names still match).
    std::wstring w;
    for (unsigned char c : s) w += (wchar_t)c;
    return w;
}

using ZipReadAt =
    std::function<bool(unsigned long long, void*, std::size_t)>;

std::vector<std::wstring> parseZipCentral(unsigned long long fsz,
                                          const ZipReadAt& rd,
                                          std::wstring* errOut) {
    std::vector<std::wstring> names;
    auto fail = [&](const std::wstring& m) {
        if (errOut) *errOut = m;
        return std::vector<std::wstring>{};
    };
    if (fsz < 22) return fail(L"\u6587\u4EF6\u592A\u5C0F\uFF0C\u4E0D\u662F\u6709\u6548 zip");

    // EOCD lives in the last 65557 + 22 bytes.
    const unsigned long long tailLen =
        fsz < (65557ULL + 22ULL) ? fsz : (65557ULL + 22ULL);
    std::vector<unsigned char> tail((size_t)tailLen);
    if (!rd(fsz - tailLen, tail.data(), tail.size()))
        return fail(L"\u65E0\u6CD5\u8BFB\u53D6 zip \u5C3E\u90E8");

    long long eocd = -1;
    for (long long i = (long long)tail.size() - 22; i >= 0; --i) {
        if (zr32(tail.data() + (size_t)i) == 0x06054B50UL) { eocd = i; break; }
    }
    if (eocd < 0)
        return fail(L"\u672A\u627E\u5230 ZIP \u7ED3\u675F\u8BB0\u5F55(EOCD)\uFF1A\u4E0D\u662F\u6807\u51C6 zip \u6216\u6587\u4EF6\u5DF2\u635F\u574F");

    const unsigned char* e = tail.data() + (size_t)eocd;
    const unsigned long long eocdAbs = fsz - tailLen + (unsigned long long)eocd;
    unsigned long long cdCount = zr16(e + 10);
    unsigned long long cdSize  = zr32(e + 12);
    unsigned long long cdOff   = zr32(e + 16);

    // ZIP64: EOCD sentinel values -> real values in the ZIP64 EOCD record.
    if (cdCount == 0xFFFFULL || cdSize == 0xFFFFFFFFULL ||
        cdOff == 0xFFFFFFFFULL) {
        const long long loc = eocd - 20;
        if (loc >= 0 &&
            zr32(tail.data() + (size_t)loc) == 0x07064B50UL) {
            const unsigned long long z64Off = zr64(tail.data() + loc + 8);
            unsigned char z[56] = {};
            if (rd(z64Off, z, sizeof(z)) && zr32(z) == 0x06064B50UL) {
                cdCount = zr64(z + 32);
                cdSize  = zr64(z + 40);
                cdOff   = zr64(z + 48);
            }
        }
    }

    // Some tools prepend data (SFX / signing blocks), making cdOff relative.
    auto looksLikeCD = [&](unsigned long long off) {
        unsigned char sig[4] = {};
        return off + 4 <= fsz && rd(off, sig, 4) &&
               zr32(sig) == 0x02014B50UL;
    };
    if (!looksLikeCD(cdOff)) {
        if (cdSize <= eocdAbs && looksLikeCD(eocdAbs - cdSize))
            cdOff = eocdAbs - cdSize;
        else if (cdSize + 22 <= fsz && looksLikeCD(fsz - cdSize - 22))
            cdOff = fsz - cdSize - 22;
    }
    if (cdOff > fsz || cdSize > fsz ||
        cdOff + cdSize > fsz || cdSize > (512ULL << 20))
        return fail(L"\u4E2D\u592E\u76EE\u5F55\u504F\u79FB/\u5927\u5C0F\u5F02\u5E38\uFF0Czip \u53EF\u80FD\u635F\u574F");

    std::vector<unsigned char> cd((size_t)cdSize);
    if (!cd.empty() && !rd(cdOff, cd.data(), cd.size()))
        return fail(L"\u65E0\u6CD5\u8BFB\u53D6 zip \u4E2D\u592E\u76EE\u5F55");

    std::size_t p = 0;
    for (unsigned long long i = 0; i < cdCount; ++i) {
        if (p + 46 > cd.size()) break;
        const unsigned char* h = cd.data() + p;
        if (zr32(h) != 0x02014B50UL) break;
        const unsigned flags = zr16(h + 8);
        const std::size_t nl = zr16(h + 28);
        const std::size_t xl = zr16(h + 30);
        const std::size_t cl = zr16(h + 32);
        if (p + 46 + nl + xl + cl > cd.size()) break;
        std::string nm((const char*)h + 46, nl);
        for (char& c : nm) if (c == '\\') c = '/';
        if (!nm.empty()) names.push_back(zNameToWide(nm, (flags & 0x800) != 0));
        p += 46 + nl + xl + cl;
    }
    if (names.empty()) return fail(L"\u4E2D\u592E\u76EE\u5F55\u4E2D\u6CA1\u6709\u8BFB\u5230\u4EFB\u4F55\u6761\u76EE");
    return names;
}

std::vector<std::wstring> listZipByCpp(const fs::path& zip,
                                       std::wstring* errOut) {
#ifdef _WIN32
    const HANDLE h = CreateFileW(zip.c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (errOut)
            *errOut = L"\u65E0\u6CD5\u6253\u5F00 zip\uFF08\u88AB\u5360\u7528 / \u6743\u9650\u4E0D\u8DB3 / \u8DEF\u5F84\u9519\u8BEF\uFF09";
        return {};
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz)) {
        CloseHandle(h);
        if (errOut) *errOut = L"\u65E0\u6CD5\u83B7\u53D6 zip \u5927\u5C0F";
        return {};
    }
    const unsigned long long fsz = (unsigned long long)sz.QuadPart;
    ZipReadAt rd = [h](unsigned long long off, void* buf,
                       std::size_t n) -> bool {
        LARGE_INTEGER li{};
        li.QuadPart = (LONGLONG)off;
        if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
        DWORD got = 0;
        return ReadFile(h, buf, (DWORD)n, &got, nullptr) && got == (DWORD)n;
    };
    auto v = parseZipCentral(fsz, rd, errOut);
    CloseHandle(h);
    return v;
#else
    // Non-Windows test build: same parser, standard streams.
    std::ifstream f(zip, std::ios::binary);
    if (!f) {
        if (errOut) *errOut = L"\u65E0\u6CD5\u6253\u5F00 zip";
        return {};
    }
    f.seekg(0, std::ios::end);
    const unsigned long long fsz = (unsigned long long)f.tellg();
    f.clear();
    ZipReadAt rd = [&f](unsigned long long off, void* buf,
                        std::size_t n) -> bool {
        f.clear();
        f.seekg((std::streamoff)off, std::ios::beg);
        if (!f) return false;
        f.read((char*)buf, (std::streamsize)n);
        return (std::size_t)f.gcount() == n;
    };
    return parseZipCentral(fsz, rd, errOut);
#endif
}

// Engine 1: Windows built-in tar.exe (bsdtar). Present on every Win10 22H2.
std::vector<std::wstring> listZipByTar(const fs::path& zip,
                                        std::wstring* diagOut) {
    fs::create_directories(kTmp);
    const fs::path out = kTmp / L"list_tar.out";
    std::error_code ec;
    fs::remove(out, ec);
    const std::wstring tar = systemTool(L"tar.exe");
    const std::wstring cmd =
        L"\"" + tar + L"\" -tf \"" + zip.wstring() + L"\"";
    const int rc = runCaptureToFile(tar, cmd, out);
    std::vector<std::wstring> v, diag;
    // bsdtar may print all entries AND still exit non-zero (one bad entry).
    // Never discard a usable listing just because of the exit code.
    for (const auto& line : splitLines(readAcpFile(out))) {
        if (line.empty()) continue;
        const std::wstring low = lowerAscii(line);
        if (low.rfind(L"tar:", 0) == 0 || low.rfind(L"bsdtar:", 0) == 0 ||
            low.rfind(L"tar.exe:", 0) == 0 ||
            low.find(L"error opening archive") != std::wstring::npos) {
            diag.push_back(line);
            continue;
        }
        v.push_back(line);
    }
    if (diagOut) {
        std::wstring d;
        if (rc != 0)
            d += L"\u9000\u51FA\u7801=" + std::to_wstring(rc) + L"; ";
        for (const auto& x : diag) d += x + L"; ";
        *diagOut = d;
    }
    return v;
}

// Engine 2 (fallback): .NET ZipFile via PowerShell.
std::vector<std::wstring> listZipByPs(const fs::path& zip) {
    fs::create_directories(kTmp);
    const fs::path out = kTmp / L"list.out";
    std::error_code ec;
    fs::remove(out, ec);
    const std::wstring body =
        std::wstring(LR"PS($ErrorActionPreference='Stop'
try { Add-Type -AssemblyName System.IO.Compression.FileSystem } catch { }
$zip = ')PS") + psQuote(zip.wstring()) + std::wstring(LR"PS('
$outPath = ')PS") + psQuote(out.wstring()) + std::wstring(LR"PS('
$lines = New-Object System.Collections.Generic.List[string]
$z = [System.IO.Compression.ZipFile]::OpenRead($zip)
foreach($e in $z.Entries){ $lines.Add($e.FullName) }
$z.Dispose()
[System.IO.File]::WriteAllText($outPath, ($lines -join "`n"), [System.Text.UTF8Encoding]::new($false))
)PS");
    int rc = -1;
    std::wstring diag;
    const std::wstring txt = execPs(body, L"list", &rc, &diag);
    if (rc != 0 && !diag.empty())
        println(msg_start::ZIP_PS_DIAG + diag);
    return splitLines(txt);
}

std::vector<std::wstring> listZip(const fs::path& zip) {
    std::wstring cppDiag, tarDiag;
    std::vector<std::wstring> v;
    // Test-only switch: verify the tar / PowerShell fallback chain on a build
    // where engine 0 would otherwise always succeed. Never affects real use.
    if (std::getenv("HP_LIST_NO_CPP")) {
        println(L"[\u6D4B\u8BD5] \u5DF2\u6309 HP_LIST_NO_CPP \u8DF3\u8FC7\u5185\u7F6E ZIP \u89E3\u6790\uFF0C\u9A8C\u8BC1\u56DE\u9000\u5F15\u64CE");
    } else {
        v = listZipByCpp(zip, &cppDiag);
        if (!v.empty()) {
            println(msg_start::ZIP_CPP_OK);
            return v;
        }
        println(msg_start::ZIP_CPP_SKIP);
        if (!cppDiag.empty()) println(msg_start::ZIP_CPP_DIAG + cppDiag);
    }

    v = listZipByTar(zip, &tarDiag);
    if (!v.empty()) {
        println(msg_start::ZIP_TAR_OK);
        return v;
    }
    println(msg_start::ZIP_TAR_SKIP);
    if (!tarDiag.empty()) println(msg_start::ZIP_TAR_DIAG + tarDiag);

    v = listZipByPs(zip);
    if (!v.empty()) {
        println(msg_start::ZIP_PS_OK);
        return v;
    }
    println(msg_start::LIST_DIAG + zip.wstring());
    println(msg_start::LIST_HINT);
    println(msg_start::LIST_HINT2);
    return {};
}

std::vector<std::wstring> pruneZip(const fs::path& zip) {
    fs::create_directories(kTmp);
    const fs::path out = kTmp / L"prune.out";
    std::error_code ec;
    fs::remove(out, ec);
    const std::wstring body =
        std::wstring(LR"PS($ErrorActionPreference='Stop'
try { Add-Type -AssemblyName System.IO.Compression.FileSystem } catch { }
$zip = ')PS") + psQuote(zip.wstring()) + std::wstring(LR"PS('
$outPath = ')PS") + psQuote(out.wstring()) + std::wstring(LR"PS('
$lines = New-Object System.Collections.Generic.List[string]
$z = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Update)
foreach($e in @($z.Entries)){
  $n = $e.FullName
  $low = $n.ToLowerInvariant().Replace('\','/')
  if($low -eq 'payload.bin' -or $low.EndsWith('/payload.bin') -or $low.StartsWith('images/')){ continue }
  $lines.Add($n)
  $e.Delete()
}
$z.Dispose()
[System.IO.File]::WriteAllText($outPath, ($lines -join "`n"), [System.Text.UTF8Encoding]::new($false))
)PS");
    int rc = -1;
    std::wstring diag;
    const std::wstring txt = execPs(body, L"prune", &rc, &diag);
    if (rc != 0) {
        println(msg_start::PRUNE_WARN);
        if (!diag.empty()) println(msg_start::ZIP_PS_DIAG + diag);
        return {};                       // non-fatal: extraction still works
    }
    return splitLines(txt);
}

// Engine 1: ask bsdtar to extract EVERY known partition image that actually
// exists in this zip (by their exact names from listZip), then place them
// flat into ./output. Old / partial ROMs legitimately have fewer than six.
std::vector<std::wstring> extractImagesByTar(
    const fs::path& zip, const std::vector<std::wstring>& entries) {
    const std::wstring tar = systemTool(L"tar.exe");
    const fs::path tmpDir = kTmp / L"zipout";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    ec.clear();
    fs::create_directories(tmpDir, ec);
    ec.clear();

    std::vector<std::wstring> patterns;
    std::vector<std::wstring> presentNames;   // parallel to patterns
    for (const auto& img : allKnownImgNames()) {
        std::wstring best;
        for (const auto& raw : entries) {
            std::wstring n = raw;
            for (auto& c : n) if (c == L'\\') c = L'/';
            const std::wstring low = lowerAscii(n);
            if (low == lowerAscii(std::wstring(L"images/") + img)) {
                best = raw;
                break;                       // exact images/<img> wins
            }
            if (best.empty() &&
                (low == lowerAscii(img) ||
                 low.rfind(L"images/", 0) == 0 && endsWithW(low, L"/" + lowerAscii(img)) ||
                 endsWithW(low, L"/" + lowerAscii(img))))
                best = raw;
        }
        if (!best.empty()) {
            patterns.push_back(best);
            presentNames.push_back(img);
        }
    }
    // E2: the old six-pattern count check made the tar channel unusable for
    // every early ROM, forcing a PowerShell fallback. Gate on the REQUIRED
    // set by NAME instead; optional images are extracted when present.
    std::vector<std::wstring> stems;
    for (const auto& n : presentNames) stems.push_back(imgStem(n));
    if (!legacySetComplete(stems)) return {};

    std::wstring cmd = L"\"" + tar + L"\" -xf \"" + zip.wstring() +
                       L"\" -C \"" + tmpDir.wstring() + L"\"";
    for (const auto& p : patterns) cmd += L" \"" + p + L"\"";
    const int rc = runCaptureToFile(tar, cmd, kTmp / L"extract_tar.out");
    if (rc != 0) return {};

    fs::create_directories(L"./output", ec);
    ec.clear();
    std::vector<std::wstring> got;
    for (const auto& img : allKnownImgNames()) {
        fs::path found;
        for (fs::recursive_directory_iterator
                 it(tmpDir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) &&
                lowerAscii(it->path().filename().wstring()) == lowerAscii(img)) {
                found = it->path();
                break;
            }
            ec.clear();
        }
        if (found.empty()) continue;
        const fs::path to = fs::path(L"./output") / img;
        fs::copy_file(found, to, fs::copy_options::overwrite_existing, ec);
        if (!ec) got.push_back(img);
        ec.clear();
    }
    return got;
}

std::vector<std::wstring> extractImagesByPs(const fs::path& zip) {
    // E2: build the PS want-list from the SAME C++ partition table as tar,
    // so it is never a stale hard-coded six-name literal.
    std::wstring wantList;
    for (const auto& img : allKnownImgNames()) {
        if (!wantList.empty()) wantList += L",";
        wantList += L"'" + img + L"'";
    }
    fs::create_directories(kTmp);
    const fs::path out = kTmp / L"extract.out";
    std::error_code ec;
    fs::remove(out, ec);
    const std::wstring body =
        std::wstring(LR"PS($ErrorActionPreference='Stop'
try { Add-Type -AssemblyName System.IO.Compression.FileSystem } catch { }
$zip = ')PS") + psQuote(zip.wstring()) + std::wstring(LR"PS('
$outPath = ')PS") + psQuote(out.wstring()) + std::wstring(LR"PS('
$outDir = './output'
$lines = New-Object System.Collections.Generic.List[string]
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$want = @()PS") + wantList + std::wstring(LR"PS()
$z = [System.IO.Compression.ZipFile]::OpenRead($zip)
foreach($e in $z.Entries){
  $low = $e.FullName.ToLowerInvariant().Replace('\','/')
  foreach($w in $want){
    if($low -eq $w -or $low.EndsWith('images/' + $w)){
      [System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path $outDir $w), $true)
      $lines.Add($w)
    }
  }
}
$z.Dispose()
[System.IO.File]::WriteAllText($outPath, ($lines -join "`n"), [System.Text.UTF8Encoding]::new($false))
)PS");
    int rc = -1;
    std::wstring diag;
    const std::wstring txt = execPs(body, L"extract", &rc, &diag);
    if (rc != 0 && !diag.empty()) println(msg_start::ZIP_PS_DIAG + diag);
    return splitLines(txt);
}

std::vector<std::wstring> extractImages(
    const fs::path& zip, const std::vector<std::wstring>& entries) {
    std::vector<std::wstring> got = extractImagesByTar(zip, entries);
    if (missingRequiredImgs(L"./output").empty()) {
        println(msg_start::EXTRACT_TAR);
        return got;
    }
    println(msg_start::EXTRACT_PS);
    return extractImagesByPs(zip);
}

std::wstring normEntry(std::wstring s) {
    for (wchar_t& c : s)
        if (c == L'\\') c = L'/';
    return lowerAscii(std::move(s));
}

bool hasPayload(const std::vector<std::wstring>& es) {
    for (const auto& e : es) {
        const std::wstring n = normEntry(e);
        if (n == L"payload.bin" || endsWithW(n, L"/payload.bin")) return true;
    }
    return false;
}

std::vector<std::wstring> missingImagesInZip(const std::vector<std::wstring>& es) {
    // E1: an early images-zip with only system.img (+ maybe vendor.img) is a
    // VALID Android <= 7.1 ROM. Check the REQUIRED set, never all six kImgs.
    std::vector<std::wstring> miss;
    for (const auto& img : requiredImgNames()) {
        const std::wstring key = lowerAscii(L"images/" + img);
        bool found = false;
        for (const auto& e : es) {
            const std::wstring n = normEntry(e);
            if (n == key || endsWithW(n, L"/" + key)) { found = true; break; }
        }
        if (!found) miss.push_back(img);
    }
    return miss;
}

bool isTgz(const fs::path& p) {
    const std::wstring n = lowerAscii(p.filename().wstring());
    return endsWithW(n, L".tgz") || endsWithW(n, L".tar.gz");
}
bool isZipPkg(const fs::path& p) {
    return lowerAscii(p.extension().wstring()) == L".zip";
}

std::vector<fs::path> listPackages(bool onlyZip) {
    std::vector<fs::path> v;
    const fs::path d = L"./source";
    std::error_code ec;
    if (!fs::exists(d, ec)) return v;
    for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const fs::path p = it->path();
            if (isZipPkg(p) || (!onlyZip && isTgz(p))) v.push_back(p);
        }
        ec.clear();
    }
    std::sort(v.begin(), v.end());
    return v;
}

fs::path pickPackage(bool onlyZip = false) {
    const std::vector<fs::path> pkgs = listPackages(onlyZip);
    if (pkgs.empty()) {
        println(msg_start::NO_SOURCE);
        return {};
    }
    println(msg_start::FOUND_A + std::to_wstring(pkgs.size()) + msg_start::FOUND_B);
    for (size_t i = 0; i < pkgs.size(); ++i)
        println(L"  [" + std::to_wstring(i + 1) + L"] " + pkgs[i].filename().wstring());
    for (;;) {
        std::wstring s = readLine(msg_start::ASK_ZIP);
        // trim spaces/tabs so " 1 " does not fall into the filename branch
        while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
        while (!s.empty() && (s.back()  == L' ' || s.back()  == L'\t')) s.pop_back();
        if (s.empty()) return pkgs.front();
        if (s == L"q" || s == L"Q" || s == L"quit" || s == L"exit") {
            println(msg_start::QUIT);
            return {};
        }
        const bool digits = std::all_of(s.begin(), s.end(),
            [](wchar_t c) { return c >= L'0' && c <= L'9'; });
        if (digits) {
            // stoull throws on huge input -> uncaught exception = flash exit.
            size_t idx = 0;
            try { idx = (size_t)(std::stoull(s) - 1ULL); }
            catch (...) { println(msg_start::BAD_SEL_LOOP); continue; }
            if (idx < pkgs.size()) return pkgs[idx];
        } else {
            const fs::path p = fs::path(L"./source") / s;
            if (fs::exists(p)) return p;
            if (fs::exists(s)) return fs::path(s);
        }
        println(msg_start::BAD_SEL_LOOP);
    }
}

// Count files produced by an unpack attempt. dirFileCount() is declared
// later in this translation unit, so use a small local helper here.
int tgzProducedFiles(const fs::path& p) {
    int n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator
             it(p, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) ++n;
        ec.clear();
    }
    return n;
}

// A ".tgz" suffix is only a hint. Vendors sometimes ship a zip/7z container
// under that name (same trick as the pdf-as-7z files). Read magic bytes with
// plain C++ -- no PowerShell, no .NET, no execution policy.
std::wstring tgzMagic(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return L"unreadable";
    unsigned char b[512] = {};
    f.read((char*)b, sizeof(b));
    const std::streamsize n = f.gcount();
    if (n == 0) return L"empty";
    if (n >= 2 && b[0] == 0x1F && b[1] == 0x8B) return L"gzip/tgz";
    if (n >= 6 && b[0] == 0x37 && b[1] == 0x7A && b[2] == 0xBC &&
        b[3] == 0xAF && b[4] == 0x27 && b[5] == 0x1C) return L"7z";
    if (n >= 2 && b[0] == 'P' && b[1] == 'K') return L"zip";
    if (n >= 262 && b[257] == 'u' && b[258] == 's' && b[259] == 't' &&
        b[260] == 'a' && b[261] == 'r') return L"tar";
    if (n >= 6 && b[0] == 0xFD && b[1] == '7' && b[2] == 'z' &&
        b[3] == 'X' && b[4] == 'Z' && b[5] == 0x00) return L"xz";
    if (n >= 3 && b[0] == 'B' && b[1] == 'Z' && b[2] == 'h') return L"bzip2";
    if (n >= 4 && b[0] == 0x28 && b[1] == 0xB5 && b[2] == 0x2F &&
        b[3] == 0xFD) return L"zstd";
    return L"unknown";
}

// 7z.exe was invoked as a bare name, so a missing PATH entry produced only a
// generic "unpack failed". Resolve the usual install locations absolutely.
std::wstring resolve7z() {
    std::error_code ec;
    std::vector<fs::path> cands = {
        L"./tools/7z.exe", L"./tools/7-Zip/7z.exe", L"./7z.exe"
    };
    auto envDir = [](const wchar_t* k) -> fs::path {
        if (const wchar_t* v = _wgetenv(k)) if (*v) return fs::path(v);
        return {};
    };
    for (const wchar_t* k : {L"ProgramW6432", L"ProgramFiles",
                            L"ProgramFiles(x86)"}) {
        const fs::path b = envDir(k);
        if (!b.empty()) cands.push_back(b / L"7-Zip/7z.exe");
    }
    const fs::path la = envDir(L"LOCALAPPDATA");
    if (!la.empty()) cands.push_back(la / L"Programs/7-Zip/7z.exe");
    cands.push_back(L"C:/Program Files/7-Zip/7z.exe");
    for (const auto& c : cands) {
        if (fs::exists(c, ec) && fs::is_regular_file(c, ec)) return c.wstring();
        ec.clear();
    }
    return L"7z.exe";   // PATH-only fallback; reported clearly in diagnostics
}

bool extractTgz(const fs::path& pkg, const fs::path& dest) {
    std::error_code ec;
    const std::wstring magic = tgzMagic(pkg);
    const std::wstring tar   = systemTool(L"tar.exe");
    const std::wstring seven = resolve7z();
    // systemTool() returns an absolute path when it found the tool; a bare
    // name means "not found, let CreateProcessW search PATH".
    const bool tarFound   = fs::path(tar).is_absolute();
    const bool sevenFound = fs::path(seven).is_absolute();

    println(L"[\u7EBF\u5237\u5305] \u5168\u7A0B\u4F7F\u7528\u539F\u751F tar.exe / 7z.exe \u89E3\u538B\uFF1B\u4E0D\u8C03\u7528 PowerShell\u3001.NET \u6216\u6267\u884C\u7B56\u7565");
    std::uintmax_t fsz = 0;
    {
        std::error_code se;
        fsz = fs::file_size(pkg, se);
    }
    println(L"  \u5DE5\u4F5C\u76EE\u5F55\uFF1A" + fs::current_path().wstring());
    println(L"  \u5305\u5927\u5C0F\uFF1A" + std::to_wstring(fsz) +
            L" \u5B57\u8282\uFF1B\u6587\u4EF6\u5934\uFF1A" + magic);
    println(L"  tar = " + tar + L"\uFF1B7z = " + seven);
    if (magic == L"zip" || magic == L"7z")
        println(L"[\u63D0\u793A] \u6269\u5C55\u540D\u662F tgz\uFF0C\u4F46\u6587\u4EF6\u5934\u662F " + magic +
                L"\uFF1A\u5C06\u6309\u5BB9\u5668\u7C7B\u578B\u4F18\u5148\u7528 7z \u89E3\u538B\uFF1B\u82E5\u4ECD\u5931\u8D25\u8BF7\u6838\u5BF9\u5305\u540D\u6216\u91CD\u65B0\u4E0B\u8F7D");
    if (magic == L"empty" || magic == L"unreadable")
        println(L"[\u8B66\u544A] \u5305\u4E3A\u7A7A\u6216\u4E0D\u53EF\u8BFB\uFF1A\u8BF7\u786E\u8BA4\u4E0B\u8F7D\u5DF2\u5B8C\u6210\u3001\u6587\u4EF6\u672A\u635F\u574F");
    if (!tarFound)
        println(L"[\u8B66\u544A] \u672A\u627E\u5230 Windows \u81EA\u5E26 tar.exe\uFF08Win10 1803+ \u4F4D\u4E8E System32\uFF09\uFF1B\u5C06\u4F9D\u8D56 7-Zip");
    if (!sevenFound)
        println(L"[\u8B66\u544A] \u672A\u627E\u5230 7-Zip \u5B89\u88C5\uFF1A\u628A 7z.exe \u653E\u5230 tools/ \u76EE\u5F55\u6216\u5B89\u88C5\u5230\u9ED8\u8BA4\u8DEF\u5F84\uFF0C\u89E3\u538B\u5931\u8D25\u65F6\u624D\u6709\u56DE\u9000");

    const std::wstring p = L"\"" + pkg.wstring() + L"\"";
    const std::wstring d = L"\"" + dest.wstring() + L"\"";
    struct Attempt { std::wstring app, cmd, name; };
    const Attempt byTar  = { tar,
        L"\"" + tar + L"\" -xf " + p + L" -C " + d, L"tar.exe -xf" };
    const Attempt by7z   = { seven,
        L"\"" + seven + L"\" x -y -o" + d + L" " + p, L"7z.exe x" };
    // gzip/tgz is bsdtar's home turf. For a disguised zip/7z container, or
    // when tar.exe is missing, try 7-Zip first.
    const bool prefer7z = (magic == L"7z" || magic == L"zip" || !tarFound);
    std::vector<Attempt> tries;
    if (prefer7z) { tries.push_back(by7z); tries.push_back(byTar); }
    else          { tries.push_back(byTar); tries.push_back(by7z); }

    for (const Attempt& a : tries) {
        // A partial unpack must not be mixed with the next attempt's output.
        fs::remove_all(dest, ec);
        ec.clear();
        fs::create_directories(dest, ec);
        ec.clear();
        println(msg_start::TGZ_EXTRACT);
        println(L"  \u5C1D\u8BD5 " + a.name);
        println(msg_start::TGZ_CMD + a.cmd);
        const int rc = runAndWait(a.app, a.cmd);
        if (rc == kTimeoutExit) {          // do NOT retry after a hang
            println(L"[\u9519\u8BEF] \u7EBF\u5237\u5305\u89E3\u538B\u5B50\u8FDB\u7A0B\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\u5DF2\u5F3A\u5236\u7EC8\u6B62\uFF0C\u4E0D\u518D\u91CD\u8BD5");
            resume::State bad = resume::load();
            bad.phase = L"START"; bad.stage = L"START"; bad.zip = pkg.wstring();
            bad.status = L"FAILED";
            bad.note = L"tgz \u89E3\u538B\u5B50\u8FDB\u7A0B\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\u5DF2\u5F3A\u5236\u7EC8\u6B62";
            resume::save(bad);
            println(L"[\u6062\u590D] \u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u7EED\u8DD1");
            return false;
        }
        const int produced = tgzProducedFiles(dest);
        println(L"  \u89E3\u538B\u7ED3\u679C\uFF1A\u9000\u51FA\u7801 " + std::to_wstring(rc) +
                L"\uFF0C\u4EA7\u51FA\u6587\u4EF6 " + std::to_wstring(produced) + L" \u4E2A");
        if (rc == 0 && produced > 0) {
            println(L"  tgz \u89E3\u538B\u6210\u529F\uFF08\u539F\u751F\u5DE5\u5177\uFF0C\u5168\u7A0B\u65E0 PowerShell \u53C2\u4E0E\uFF09");
            return true;
        }
        println(L"  \u8BE5\u65B9\u5F0F\u672A\u4EA7\u51FA\u6709\u6548\u6587\u4EF6\uFF0C\u51C6\u5907\u5C1D\u8BD5\u4E0B\u4E00\u79CD ...");
    }

    println(msg_start::TGZ_FAIL);
    println(L"  \u8BCA\u65AD\uFF1A\u6587\u4EF6\u5934=" + magic + L"\uFF0Ctar=" + tar +
            L"\uFF0C7z=" + seven + L"\uFF0C\u5305\u5927\u5C0F=" + std::to_wstring(fsz) +
            L" \u5B57\u8282\uFF1B\u76EE\u6807\u76EE\u5F55=" + dest.wstring());
    if (!tarFound && !sevenFound)
        println(L"  \u5EFA\u8BAE\uFF1A\u5B89\u88C5 7-Zip\uFF08\u9ED8\u8BA4\u8DEF\u5F84\uFF09\u6216\u628A 7z.exe \u653E\u8FDB tools/\uFF1B\u4E5F\u53EF\u5728 Win10 1803+ \u7528\u7CFB\u7EDF\u81EA\u5E26 tar.exe");
    println(L"  \u5EFA\u8BAE\uFF1A\u7528 7-Zip \u624B\u52A8\u6253\u5F00\u8BE5\u5305\u786E\u8BA4\u80FD\u5426\u89E3\u538B\uFF1B\u82E5\u662F zip/7z \u9A6C\u7532\uFF0C\u6539\u540D\u4E3A\u771F\u5B9E\u6269\u5C55\u540D\u540E\u91CD\u65B0\u9009\u62E9");
    println(L"  \u5EFA\u8BAE\uFF1A\u786E\u8BA4\u5305\u5DF2\u4E0B\u8F7D\u5B8C\u6574\uFF08\u5BF9\u7167\u53D1\u5E03\u9875\u7684 MD5/SHA256\uFF09\uFF0C\u4E14\u78C1\u76D8\u5269\u4F59\u7A7A\u95F4\u8DB3\u591F");
    return false;
}

// Breadth-first walk: at each level print the folder we open, stop as soon
// as a sibling folder named "images" is seen.
fs::path locateImages(const fs::path& root) {
    std::vector<fs::path> q{root};
    size_t head = 0;
    int printed = 0;
    while (head < q.size() && q.size() < 20000) {
        const fs::path cur = q[head++];
        std::error_code ec;
        std::vector<fs::path> subs;
        for (fs::directory_iterator
                 it(cur, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_directory(ec)) { ec.clear(); continue; }
            const fs::path c = it->path();
            if (lowerAscii(c.filename().wstring()) == L"images") {
                println(msg_start::TGZ_ENTER + cur.wstring());
                println(msg_start::TGZ_FOUND + c.wstring());
                return c;
            }
            subs.push_back(c);
            ec.clear();
        }
        ec.clear();
        for (const auto& sub : subs) {
            q.push_back(sub);
            if (printed < 40) {
                println(msg_start::TGZ_ENTER + sub.wstring());
                ++printed;
            }
        }
    }
    return {};
}

std::map<std::wstring, fs::path> collectImagesFrom(const fs::path& images) {
    std::map<std::wstring, fs::path> m;
    std::error_code ec;
    for (const auto& n : kImgs) {
        const fs::path p = images / n;
        if (fs::is_regular_file(p, ec)) m[n] = p;
        ec.clear();
    }
    // Some line-flash packages nest the imgs one level deeper.
    for (fs::recursive_directory_iterator
             it(images, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const std::wstring n = lowerAscii(it->path().filename().wstring());
            for (const auto& k : kImgs)
                if (lowerAscii(k) == n && !m.count(k)) m[k] = it->path();
        }
        ec.clear();
    }
    return m;
}

std::vector<std::wstring> pruneUnpacked(const fs::path& parent,
                                        const std::wstring& keep) {
    std::vector<fs::path> victims;
    std::vector<std::wstring> deleted;
    std::error_code ec;
    const std::wstring k = lowerAscii(keep);
    for (fs::directory_iterator
             it(parent, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (lowerAscii(it->path().filename().wstring()) != k)
            victims.push_back(it->path());
        ec.clear();
    }
    for (const auto& v : victims) {
        deleted.push_back(v.filename().wstring());
        fs::remove_all(v, ec);
        ec.clear();
    }
    return deleted;
}


// ---- tgz images classification -------------------------------------------
// Three legal layouts:
//   1) six loose .img                 -> old path (copy to ./output, useDNA)
//   2) one super.img                 -> dynamic-partition path (runUseDNASuper)
//   3) already-unpacked part folders -> verify BY NAME, prune extras, port.exe
// NOTE: the mutual exclusion above is ONLY at this images/ level (a
// super.img vs a loose system_ext.img shipped BESIDE it). After DNA unpacks
// super the partition set MAY contain system_ext, and Android-10 launch
// devices legitimately have none. system_ext is optional downstream.
enum class ImagesKind { SixImgs, SuperImg, PartDirs, None };
struct ImagesScan {
    ImagesKind kind = ImagesKind::None;
    fs::path superImg;
    std::map<std::wstring, fs::path> imgs;
    fs::path partRoot;
};

fs::path findSuperImg(const fs::path& images) {
    std::error_code ec;
    const fs::path direct = images / L"super.img";
    if (fs::is_regular_file(direct, ec)) return direct;
    ec.clear();
    for (fs::recursive_directory_iterator
             it(images, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) &&
            lowerAscii(it->path().filename().wstring()) == L"super.img")
            return it->path();
        ec.clear();
    }
    return {};
}

// Also allow the part folders to sit one level deeper (DNA output wrappers).
fs::path findPartRoot(const fs::path& images) {
    if (missingPartDirs(images).empty()) return images;
    std::error_code ec;
    for (fs::directory_iterator
             it(images, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) && missingPartDirs(it->path()).empty())
            return it->path();
        ec.clear();
    }
    return {};
}

ImagesScan classifyImages(const fs::path& images) {
    ImagesScan r;
    const auto loose = collectImagesFrom(images);
    if (!loose.empty() && missingRequiredImgs(images).empty()) {
        // All REQUIRED partition images present as loose files. Old ROMs ship
        // fewer than six, so match by NAME - never count them.
        r.kind = ImagesKind::SixImgs; r.imgs = loose; return r;
    }
    r.superImg = findSuperImg(images);
    if (!r.superImg.empty()) {
        r.kind = ImagesKind::SuperImg; return r;
    }
    r.partRoot = findPartRoot(images);
    if (!r.partRoot.empty()) {
        r.kind = ImagesKind::PartDirs; return r;
    }
    return r;
}

// Case 2: keep ONLY super.img in images/, delete everything else there.
int runSuperImgRoute(const fs::path& images, fs::path superImg) {
    println(msg_start::TGZ_SUPER);
    println(msg_start::TGZ_SUPER_H);
    println(msg_start::TGZ_SUPER_SET + requiredPartsText() + msg_start::TGZ_SUPER_OPT);
    println(msg_start::TGZ_SUPER_ENV);
    println(L"[STEP] \u6E05\u7406\u89E3\u538B\u51FA\u7684 images \u76EE\u5F55\uFF1A\u53EA\u4FDD\u7559 super.img\uFF0C\u5176\u4F59\u5BF9\u540E\u7EED\u79FB\u690D\u6CA1\u7528 ...");

    // If super.img was nested, lift it to the images root first so the
    // cleanup below cannot delete its own parent chain.
    if (superImg.parent_path() != images) {
        const fs::path top = images / L"super.img";
        if (superImg != top) {
            if (!moveFile(superImg, top, true)) {
                println(L"[\u9519\u8BEF] \u65E0\u6CD5\u628A super.img \u63D0\u5230 images \u9876\u5C42\uFF1A" +
                        superImg.wstring());
                return 1;
            }
            println(msg_start::TGZ_SUPER_MV + top.wstring());
            superImg = top;
        }
    }

    std::vector<fs::path> victims;
    std::error_code ec;
    for (fs::directory_iterator
             it(images, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->path().filename().wstring() != superImg.filename().wstring())
            victims.push_back(it->path());
        ec.clear();
    }
    for (const auto& v : victims) {
        println(msg_start::TGZ_SUPER_DEL + v.filename().wstring());
        fs::remove_all(v, ec);
        ec.clear();
    }
    println(msg_start::TGZ_SUPER_KEEP + superImg.wstring());
    println(msg_start::TGZ_SUPER_GO);
    {
        resume::State st = resume::load();
        st.phase = L"START"; st.stage = L"DNA"; st.status = L"RUNNING";
        st.zip = superImg.wstring();
        resume::save(st);
    }
    return runUseDNASuper(superImg.wstring());
}

// Case 3: DNA already fully unpacked super into part folders.
int runPartDirsRoute(const fs::path& root) {
    println(msg_start::TGZ_DIRS);
    println(L"  \u6309\u540D\u5B57\u5224\u5B9A\uFF1A\u5FC5\u9700 " + requiredPartsText() +
            L"\uFF1B\u53EF\u9009 system_ext / mi_ext\uFF08\u51FA\u73B0\u4FDD\u7559\u3001\u7F3A\u5931\u4E0D\u7B97\u5931\u8D25\uFF09");
    const auto miss = missingPartDirs(root);
    if (!miss.empty()) {
        println(msg_start::TGZ_DIRS_MISS + joinW(miss));
        return 1;
    }
    for (const auto& n : requiredParts())
        println(msg_start::TGZ_DIRS_HAVE + n + L"  <- " + (root / n).wstring());
    for (const auto& n : kPartsOptional) {
        std::error_code oec;
        if (fs::is_directory(root / n, oec))
            println(msg_start::TGZ_DIRS_HAVE + n +
                    L"\uFF08\u53EF\u9009\uFF0C\u5DF2\u4FDD\u7559\uFF09 <- " + (root / n).wstring());
        oec.clear();
    }
    println(L"[STEP] \u6309\u5206\u533A\u540D\u6821\u9A8C\uFF08\u4E0D\u662F\u770B\u6587\u4EF6\u5939\u6570\u91CF\uFF09\uFF0C\u5220\u9664 super \u5185\u591A\u4F59\u7684\u5206\u533A\u6587\u4EF6\u5939 ...");
    const auto del = pruneExtraParts(root);
    for (const auto& d : del)
        println(msg_start::TGZ_DIRS_DEL + d);
    println(msg_start::TGZ_DIRS_CNT + std::to_wstring(del.size()) +
            L" \u4E2A\u591A\u4F59\u6761\u76EE");
    println(msg_start::TGZ_DIRS_GO);

    const fs::path port = L"./port.exe";
    if (!fs::exists(port)) {
        println(L"[\u9519\u8BEF] \u672A\u627E\u5230 ./port.exe\uFF0C\u8BF7\u5148\u7F16\u8BD1 port.cpp");
        return 1;
    }
    {
        resume::State rs;
        rs.phase = L"PORT"; rs.stage = L"PORT_STEP";
        rs.step = 1; rs.project = root.wstring();
        rs.status = L"NEW";
        resume::save(rs);
    }
    const std::wstring cmd = L"\"" + port.wstring() + L"\" \"" +
                             root.wstring() + L"\" --fresh --no-pause";
    println(L"[\u4EA4\u4E92] port.exe \u4E3A\u957F\u4EA4\u4E92\u6D41\u7A0B\uFF1A\u72EC\u7ACB\u4E0A\u9650\uFF08\u9ED8\u8BA4 8 \u5C0F\u65F6\uFF0C\u6BCF\u5C0F\u65F6\u63D0\u9192\uFF09\uFF1B\u8F85\u52A9\u8FDB\u7A0B\u4ECD\u4E3A 1 \u5C0F\u65F6");
    return runAndWait(port.wstring(), cmd,
                      interactivePortTimeoutMs(), kHourMs);
}

bool copyImagesToOutput(const std::map<std::wstring, fs::path>& m) {
    std::error_code ec;
    fs::create_directories(L"./output", ec);
    ec.clear();
    for (const auto& kv : m) {
        const fs::path to = fs::path(L"./output") / kv.first;
        fs::copy_file(kv.second, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            println(msg_start::TGZ_COPY_FAIL + to.wstring());
            return false;
        }
        ec.clear();
        println(msg_start::TGZ_COPIED + kv.second.wstring() + L" -> " + to.wstring());
    }
    return true;
}

std::wstring findPayloadBin() {
    const std::vector<fs::path> dirs = {L".", L"./source"};
    for (const auto& d : dirs) {
        std::error_code ec;
        if (!fs::exists(d, ec)) continue;
        for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) { ec.clear(); continue; }
            if (lowerAscii(it->path().filename().wstring()) == L"payload.bin")
                return it->path().wstring();
            ec.clear();
        }
    }
    return L"";
}

int devPayloadTest() {
    println(msg_start::DEV_PD_TITLE);
    println(msg_start::DEV_PD_SCAN);
    resume::State st;
    st.phase = L"START"; st.stage = L"PD"; st.status = L"RUNNING";
    resume::save(st);
    const std::wstring bin = findPayloadBin();
    if (!bin.empty()) {
        println(msg_start::DEV_PD_FOUND + bin);
        println(msg_start::DEV_PD_CALL);
        return runUsePD(bin);
    }
    println(msg_start::DEV_PD_NOFILE);
    const fs::path zip = pickPackage(false);  // list all, then reject tgz explicitly
    if (zip.empty()) {
        println(msg_start::DEV_PD_ERR);
        return 1;
    }
    if (isTgz(zip)) {
        println(msg_start::DEV_PD_NOTZIP);
        return 1;
    }
    if (!hasPayload(listZip(zip))) {
        println(msg_start::DEV_PD_ERR);
        return 1;
    }
    println(msg_start::DEV_PD_ZIP_OK);
    st.zip = zip.wstring();
    resume::save(st);
    return runUsePD(zip.wstring());
}

// Dev option 3: launch the standalone interactive bug fixer. The child is
// interactive (it loops until all 10 bugs are fixed or the user quits), so it
// MUST use the dedicated interactive ceiling, never the generic 1h helper
// timeout. It also never touches source/ zip validation or DNA unpacking.
int devBugfixTest() {
    println(msg_start::DEV_BF_TITLE);
    std::error_code ec;
    fs::path exe = L"./bugfix.exe";
    if (!fs::exists(exe, ec)) {
        ec.clear();
        wchar_t mod[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, mod, MAX_PATH) && *mod) {
            const fs::path c = fs::path(mod).parent_path() / L"bugfix.exe";
            if (fs::exists(c, ec)) exe = c;
        }
    }
    ec.clear();
    if (!fs::exists(exe, ec)) {
        println(msg_start::DEV_BF_NOEXE);
        return 1;
    }
    ec.clear();
    const std::wstring full =
        fs::absolute(exe, ec).lexically_normal().wstring();
    println(msg_start::DEV_BF_LAUNCH + full);
    println(msg_start::DEV_BF_HINT);
    const std::wstring cmd = L"\"" + full + L"\"";
    const int rc = runAndWait(full, cmd,
                              interactivePortTimeoutMs(), kHourMs,
                              L"bugfix.exe");
    println(msg_start::DEV_BF_DONE + std::to_wstring(rc));
    return rc;
}

int devDNATest() {
    println(msg_start::DEV_DNA_TITLE);
    println(msg_start::DEV_DNA_SCAN);
    const fs::path src = resolveImgSource();
    if (src.empty()) {
        println(msg_start::DEV_DNA_ERR + joinW(missingRequiredImgs(L"./output")));
        return 1;
    }
    println(std::wstring(msg_start::DEV_DNA_OK) + L"\uFF08\u6765\u6E90\uFF1A" + src.wstring() + L"\uFF09");
    resume::State st;
    st.phase = L"START"; st.stage = L"DNA"; st.status = L"RUNNING";
    resume::save(st);
    return runUseDNA();
}

int normalFlowTgz(const fs::path& pkg) {
    println(msg_start::TGZ_TITLE);
    println(msg_start::ENV_DIR + fs::current_path().wstring());
    clearExtractDir();   // stale payload extract must not win in resolveImgSource
    {
        resume::State st;
        st.phase = L"START"; st.stage = L"SELECT"; st.zip = pkg.wstring();
        st.status = L"RUNNING";
        resume::save(st);
    }
    const fs::path dest = fs::path(L"./source_unpack") / pkg.stem().wstring();
    if (!extractTgz(pkg, dest)) return 1;

    println(msg_start::TGZ_OPEN);
    const fs::path images = locateImages(dest);
    if (images.empty()) {
        println(msg_start::TGZ_NOIMG);
        return 1;
    }

    println(msg_start::TGZ_CHECK);
    const auto scan = classifyImages(images);

    if (scan.kind == ImagesKind::SuperImg)
        return runSuperImgRoute(images, scan.superImg);

    if (scan.kind == ImagesKind::PartDirs)
        return runPartDirsRoute(scan.partRoot);

    if (scan.kind == ImagesKind::SixImgs) {
        // F: scan.imgs is SPARSE - collectImagesFrom() fills it only for
        // images that actually exist. Iterating all six kImgs and calling
        // .at(n) throws std::out_of_range on every old / partial ROM
        // (e.g. Android <= 7.1 with only system.img). Walk the map itself:
        // print each present image, never demand an absent optional one.
        for (const auto& kv : scan.imgs)
            println(msg_start::TGZ_HAVE + kv.first + L"  <- " + kv.second.wstring());

        println(msg_start::TGZ_CLEAN);
        const auto deleted = pruneUnpacked(images.parent_path(), L"images");
        for (const auto& d : deleted) println(msg_start::TGZ_CLEANDEL + d);
        println(msg_start::TGZ_CLEANA + std::to_wstring(deleted.size()) + msg_start::TGZ_CLEANB);

        println(msg_start::TGZ_COPY);
        if (!copyImagesToOutput(scan.imgs)) return 1;

        println(msg_start::TGZ_ROUTE);
        {
            resume::State st = resume::load();
            st.phase = L"START"; st.stage = L"DNA"; st.status = L"RUNNING";
            st.zip = pkg.wstring();
            resume::save(st);
        }
        return runUseDNA();   // starts /tools/DNA/run.exe
    }

    // None: give an actionable diagnosis instead of just the six-img list.
    std::vector<std::wstring> missingLoose;
    const auto loose = collectImagesFrom(images);
    for (const auto& n : kImgs)
        if (!loose.count(n)) missingLoose.push_back(n);
    // Partial loose-img set: keep the original explicit message so the user
    // sees exactly which .img is missing (also used by the tgz regression).
    if (!loose.empty() && !missingLoose.empty())
        println(msg_start::TGZ_MISS + joinW(missingLoose));
    println(msg_start::TGZ_NONE);
    println(msg_start::TGZ_NONE_MI + joinW(missingLoose));
    println(msg_start::TGZ_NONE_MD + joinW(missingPartDirs(images)));
    println(msg_start::TGZ_NONE_TIP);
    println(L"  \u6309\u540D\u5B57\u5224\u5B9A\u53E3\u5F84\uFF1A\u5FC5\u9700 " + requiredPartsText() +
            L"\uFF1B\u53EF\u9009 system_ext / mi_ext\uFF1B\u53EF\u7528 HP_PART_REQUIRED \u8986\u76D6\u5FC5\u9700\u96C6\u5408");
    return 1;
}

int normalFlow() {
    println(msg_start::CHECK_SOURCE);
    resume::State st;
    st.phase = L"START"; st.stage = L"SELECT"; st.status = L"RUNNING";
    resume::save(st);
    const fs::path pkg = pickPackage(false);
    if (pkg.empty()) return 1;
    st.zip = pkg.wstring();
    resume::save(st);

    if (isTgz(pkg)) return normalFlowTgz(pkg);

    println(msg_start::ENV_DIR + fs::current_path().wstring());
    {
        std::error_code eec;
        println(msg_start::ENV_SIZE +
                std::to_wstring(fs::file_size(pkg, eec)) + L" \u5B57\u8282");
    }
    println(msg_start::ENV_TOOL + systemTool(L"tar.exe") + msg_start::ENV_PS +
            systemTool(L"WindowsPowerShell\\v1.0\\powershell.exe"));
    println(msg_start::VIEW_ZIP + pkg.filename().wstring() + L" ...");
    const std::vector<std::wstring> es = listZip(pkg);
    if (es.empty()) {
        println(msg_start::LIST_FAIL);
        return 1;
    }
    println(msg_start::TOTAL_A + std::to_wstring(es.size()) + msg_start::TOTAL_B);
    println(msg_start::SAMPLE_HEAD);
    for (size_t i = 0; i < es.size() && i < 20; ++i)
        println(L"    - " + es[i]);

    const bool hp = hasPayload(es);
    const std::vector<std::wstring> miss = missingImagesInZip(es);
    println(msg_start::CHK_PAYLOAD + std::wstring(hp ? msg_start::FOUND : msg_start::NOT_FOUND));
    println(msg_start::CHK_IMAGES +
            (miss.empty() ? std::wstring(msg_start::COMPLETE) : msg_start::MISSING + joinW(miss)));

    if (!hp && !miss.empty()) {
        println(msg_start::ERR_INVALID + joinW(miss));
        return 1;
    }

    if (hp) {
        // payload_dumper reads payload.bin inside the ORIGINAL zip directly.
        // No pruning, no extraction, no modification of the user's ROM file.
        println(msg_start::PD_DIRECT_A);
        println(msg_start::PD_DIRECT_B);
        println(msg_start::PD_SKIP_PRUNE);
        println(msg_start::ROUTE_PD);
        st.stage = L"PD"; st.status = L"RUNNING";
        resume::save(st);
        return runUsePD(pkg.wstring());
    }

    // images/ route: prune, then release the six imgs into ./output.
    clearExtractDir();   // payload extract from a previous run is not this route
    println(msg_start::PRUNE);
    const std::vector<std::wstring> deleted = pruneZip(pkg);
    for (const auto& d : deleted) println(msg_start::PRUNE_DEL + d);
    println(msg_start::PRUNE_A + std::to_wstring(deleted.size()) + msg_start::PRUNE_B);

    println(msg_start::EXTRACT);
    const std::vector<std::wstring> got = extractImages(pkg, es);
    for (const auto& g : got) println(msg_start::EXTRACTED + g);
    const std::vector<std::wstring> m2 = missingRequiredImgs(L"./output");
    if (!m2.empty()) {
        println(msg_start::EXTRACT_FAIL + joinW(m2));
        return 1;
    }
    println(msg_start::ROUTE_DNA);
    st.stage = L"DNA"; st.status = L"RUNNING";
    resume::save(st);
    return runUseDNA();
}

// ---------------------------------------------------------------- resume
int resumeFlow(const resume::State& st) {
    println(msg_start::RESUME_GO + resume::describe(st));
    if (st.phase == L"PORT") {
        println(msg_start::RESUME_PORT);
        if (st.project.empty() || st.step <= 0) {
            println(msg_start::RESUME_BAD);
            resume::clear();
            return normalFlow();
        }
        const fs::path port = L"./port.exe";
        if (!fs::exists(port)) {
            println(msg_start::RESUME_NOPORT);
            return 1;
        }
        const std::wstring cmd = L"\"" + port.wstring() + L"\" \"" +
            st.project + L"\" --resume " + std::to_wstring(st.step) +
            L" --no-pause";
        println(msg_start::RESUME_LAUNCH + cmd);
        println(L"[\u4EA4\u4E92] port.exe \u4E3A\u957F\u4EA4\u4E92\u6D41\u7A0B\uFF1A\u72EC\u7ACB\u4E0A\u9650\uFF08\u9ED8\u8BA4 8 \u5C0F\u65F6\uFF0C\u6BCF\u5C0F\u65F6\u63D0\u9192\uFF09\uFF1Bpayload_dumper / tar / 7z / PowerShell \u8F85\u52A9\u4ECD\u4E3A 1 \u5C0F\u65F6");
        const int rc = runAndWait(port.wstring(), cmd,
                                  interactivePortTimeoutMs(), kHourMs);
        if (rc == kTimeoutExit) {
            resume::State bad = st;
            bad.phase = L"PORT"; bad.stage = L"PORT_STEP";
            bad.step = st.step; bad.status = L"FAILED";
            bad.note = L"port.exe \u4EA4\u4E92\u5B50\u8FDB\u7A0B\u8D85\u8FC7\u72EC\u7ACB\u4E0A\u9650\uFF0C\u5DF2\u5F3A\u5236\u7EC8\u6B62";
            resume::save(bad);
            println(L"[\u6062\u590D] \u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u4E0B\u6B21\u8FD0\u884C\u4F1A\u8BE2\u95EE\u662F\u5426\u7EED\u8DD1");
        }
        return rc;
    }
    if (st.stage == L"PD") {
        if (st.zip.empty()) {
            println(msg_start::RESUME_BAD);
            resume::clear();
            return normalFlow();
        }
        return runUsePD(st.zip);
    }
    if (st.stage == L"DNA") return runUseDNA();
    println(msg_start::RESUME_BAD);
    resume::clear();
    return normalFlow();
}

int mainImpl() {
    println(msg_start::BANNER);

    const resume::State st = resume::load();
    if (st.exists && st.status != L"DONE") {
        println(msg_start::RESUME_FOUND + resume::describe(st));
        println(msg_start::RESUME_FILE);
        if (st.phase == L"PORT")
            println(L"      \u63D0\u793A\uFF1A\u4E0A\u6B21\u79FB\u690D\u6B65\u9AA4\uFF08port.exe\uFF09\u6CA1\u6709\u8DD1\u5B8C\uFF0C\u53EF\u4EE5\u4ECE\u4E2D\u65AD\u7684\u90A3\u4E00\u6B65\u7EE7\u7EED");
        if (resume::ask(st)) {
            const int rc = resumeFlow(st);
            if (rc == 0) {
                resume::clear();
                println(msg_start::RESUME_CLEAR);
            } else {
                println(msg_start::RESUME_KEEP);
            }
            return rc;
        }
        println(msg_start::RESUME_NONE);
        resume::clear();
    }

    println(msg_start::DEV_D0);
    println(msg_start::DEV_D1);
    println(msg_start::DEV_D2);
    println(msg_start::DEV_D3);
    const std::wstring c = readLine(msg_start::ASK_CHOICE);
    if (c == L"1") return devPayloadTest();
    if (c == L"2") return devDNATest();
    if (c == L"3") return devBugfixTest();
    return normalFlow();
}

} // namespace

int main() {
    _setmode(_fileno(stdout), _O_U16TEXT);
    _setmode(_fileno(stdin),  _O_U16TEXT);
    int rc = 0;
    try {
        rc = mainImpl();
    } catch (const std::exception& e) {
        println(msg_start::EXCEPTION + utf8ToWide(e.what()));
        rc = 1;
    } catch (...) {
        println(msg_start::UNKNOWN_EX);
        rc = 1;
    }
    // Keep the console open so an error is never just a flash-exit.
    println(L"");
    print(msg_start::PAUSE);
    std::wstring dummy;
    std::getline(std::wcin, dummy);
    return rc;
}
