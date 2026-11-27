// =============================================================
// HyperPort / port.cpp  --  Step 2: port HyperOS to OPPO / OnePlus
// C++20, Windows (MSVC / MinGW-w64), standalone executable port.exe
//
// Called by useDNA.cpp immediately after Part 1 finishes:
//     port.exe "<tools/DNA/DNA_<name>>"
// (argv[1] is optional; without it the project is auto-detected / asked.)
// Optional flag: --notepad  (also pop up Notepad for each text file)
//
// [Encoding: GBK + UTF-8 compatible]
//   This file is 100% ASCII. Every Chinese UI string is written as
//   L"\uXXXX" escapes; comments are ASCII English. Saving this .cpp as
//   GBK or UTF-8 produces byte-identical files and identical behaviour.
//   Console I/O uses UTF-16 (_O_U16TEXT) so CP936 and CP65001 both work.
//   build.prop / setup.json are edited as RAW BYTES with ASCII-only
//   patterns, preserving GBK or UTF-8 content byte-for-byte (line endings
//   \n / \r\n included). No charset conversion on those files.
//
// Build:  g++ -std=c++20 port.cpp -o port.exe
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

// Older MinGW / Dev-C++ SDKs may not expose this Vista+ constant.
#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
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

bool g_openNotepad = false;

void print(const std::wstring& s) { std::wcout << s << std::flush; }
void println(const std::wstring& s) { std::wcout << s << L'\n' << std::flush; }

std::wstring readLine(const std::wstring& prompt) {
    print(prompt);
    std::wstring line;
    std::getline(std::wcin, line);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    return line;
}

std::wstring pad2(int n) {
    return (n < 10 ? std::wstring(L"0") : std::wstring(L"")) + std::to_wstring(n);
}
void step(int n, const std::wstring& title) {
    println(L"\n[STEP " + pad2(n) + L"/18] " + title);
}
void info(const std::wstring& s) { println(L"  [OK]   " + s); }
void warn(const std::wstring& s) { println(L"  [WARN] " + s); }
void err(const std::wstring& s)  { println(L"  [ERR]  " + s); }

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
std::wstring acpToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(GetACP(), 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(GetACP(), 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string trimAscii(std::string s) {
    auto sp = [](unsigned char c) {
        return c == '\r' || c == '\n' || c == ' ' || c == '\t';
    };
    size_t a = 0, b = s.size();
    while (a < b && sp((unsigned char)s[a])) ++a;
    while (b > a && sp((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
std::wstring lowerAscii(std::wstring s) {
    for (wchar_t& c : s)
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return s;
}
std::wstring sanitizeCode(std::wstring s) {
    std::wstring r;
    for (wchar_t c : s)
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') ||
            (c >= L'a' && c <= L'z')) r += c;
    return r;
}
// Extract the FIRST contiguous run of digits anywhere in the string.
// sanitizeCode() deliberately keeps letters (device codes such as PLQ110),
// so a manual "v35" / "V35" / "35abc" / " 35 (REL)" must NOT become 0.
// Pure-digit input behaves exactly as before; out-of-range values are
// clamped instead of throwing back 0.
int parseInt(const std::string& s) {
    const std::string t = trimAscii(s);
    const char* p = t.c_str();
    while (*p && !(*p >= '0' && *p <= '9')) ++p;   // skip leading non-digits
    if (!*p) return 0;
    std::string d;
    while (*p >= '0' && *p <= '9') d += *p++;       // first digit run
    if (d.empty()) return 0;
    try {
        const long long v = std::stoll(d);
        if (v > 2147483647LL) return 2147483647;
        if (v < 0) return 0;
        return (int)v;
    } catch (...) { return 0; }
}
// Explicit "first contiguous digit run" for ROM version strings. Do not rely
// on parseInt()'s generic behaviour here: version.name is a mixed string like
// "OS2.0.1.0.VNAMIXM" / "HyperOS 3.0" and MUST yield 2 / 3 without needing
// ro.mi.os.version.code or the step-13 regex fallback.
int firstNumberRun(const std::string& v) {
    size_t i = 0;
    while (i < v.size() && !(v[i] >= '0' && v[i] <= '9')) ++i;
    if (i == v.size()) return 0;
    std::string d;
    while (i < v.size() && v[i] >= '0' && v[i] <= '9') d += v[i++];
    try {
        const long long n = std::stoll(d);
        if (n > 99) return 99;      // a ROM major version is never 3+ digits
        return (int)n;
    } catch (...) { return 0; }
}

std::wstring fmtSize(std::uintmax_t n) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2)
       << (double)n / (1024.0 * 1024.0) << " MiB";
    return utf8ToWide(os.str()) + L" (" + std::to_wstring(n) + L" bytes)";
}

// ---------------------------------------------------------------- io dirs
// DNA builds differ: DNA_output / DNA_out / output / out all occur.
// Resolve by NAME each time (a folder may be created mid-run).
const std::vector<std::wstring> kInNames = {
    L"DNA_input", L"DNA_in", L"input", L"in" };
const std::vector<std::wstring> kOutNames = {
    L"DNA_output", L"DNA_out", L"output", L"out" };

struct IoDirs {
    fs::path in, out;
    std::wstring inName, outName;
    std::vector<fs::path> outAll;
};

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
        ec.clear();
    }
    if (d.out.empty()) {
        d.out = proj / L"DNA_output";
        fs::create_directories(d.out, ec);
        ec.clear();
    }
    d.inName = d.in.filename().wstring();
    d.outName = d.out.filename().wstring();
    for (const auto& n : kOutNames) {
        std::error_code e2;
        if (fs::is_directory(proj / n, e2)) d.outAll.push_back(proj / n);
        e2.clear();
    }
    if (d.outAll.empty()) d.outAll.push_back(d.out);
    return d;
}

// ---------------------------------------------------------------- process
struct ExecResult { int code = -1; bool timedOut = false; std::string out; };

ExecResult execCapture(const std::wstring& app, const std::wstring& cmdLine,
                       DWORD timeoutMs = 20000,
                       const std::wstring& cwd = L"") {
    static unsigned long counter = 0;
    fs::create_directories(L"./.hp_tmp");
    const fs::path tmp = L"./.hp_tmp/cap_" + std::to_wstring(++counter) + L".out";
    std::error_code ec;
    fs::remove(tmp, ec);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    const std::wstring tmpW = tmp.wstring();
    HANDLE h = CreateFileW(tmpW.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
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

// 1 h child-process timeout. A hung PowerShell / helper must not block the
// parent forever: the 1h monitor only starts AFTER the child exits.
constexpr DWORD kDefaultProcTimeoutMs = 3600000UL;
constexpr int kTimeoutExit = 124;
DWORD procTimeoutMs() {
    if (const char* e = std::getenv("HP_PROC_TIMEOUT_MS")) {
        const long long v = std::atoll(e);
        if (v >= 1000 && v <= 86400000LL) return (DWORD)v;
    }
    return kDefaultProcTimeoutMs;
}

int runAndWait(const std::wstring& app, const std::wstring& cmdLine,
               DWORD timeoutMs = 0) {
    if (timeoutMs == 0) timeoutMs = procTimeoutMs();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    if (!CreateProcessW(app.empty() ? nullptr : app.c_str(), cmd.data(),
                        nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return -1;
    DWORD code = 0;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_TIMEOUT) {
        warn(L"[\u8D85\u65F6] \u5B50\u8FDB\u7A0B\u8D85\u8FC7 " +
             std::to_wstring((unsigned long long)(timeoutMs / 60000)) +
             L" \u5206\u949F\u672A\u9000\u51FA\uFF0C\u5DF2 TerminateProcess \u5F3A\u5236\u7EC8\u6B62\uFF1A" +
             (app.empty() ? cmdLine : app));
        TerminateProcess(pi.hProcess, (UINT)kTimeoutExit);
        WaitForSingleObject(pi.hProcess, 10000);   // let the kill land
        code = (DWORD)kTimeoutExit;
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

bool launchNoWait(const std::wstring& app, const std::wstring& cmdLine, DWORD flags) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    BOOL ok = CreateProcessW(app.empty() ? nullptr : app.c_str(), cmd.data(),
                             nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

#ifdef _WIN32
#include <tlhelp32.h>
#endif
// ---------------------------------------------------------------- DNA process
// A marker file only says "we once opened a DNA window". Query the real
// process table instead: that is the only reliable way to decide whether a
// second run.exe would hit DNA's single-instance lock (its "error" message).
struct DnaProcInfo {
    int count = 0;       // run.exe processes that really are OUR DNA
    int other = 0;       // same-name processes at a different path (ignored)
    bool queryOk = false;
    std::wstring note;
};

// Case-insensitive Windows path comparison without _wcsicmp (MSVC/MinGW
// extension). Handles / vs \, the \\?\ prefix, and relative vs absolute.
bool sameExePath(const std::wstring& a, const std::wstring& b) {
    auto norm = [](std::wstring s) {
        for (auto& c : s) {
            if (c == L'/') c = L'\\';
            if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        }
        if (s.rfind(L"\\\\?\\", 0) == 0) s.erase(0, 4);
        return s;
    };
    if (norm(a) == norm(b)) return true;
    std::error_code e1, e2;
    const fs::path pa = fs::weakly_canonical(fs::path(a), e1);
    const fs::path pb = fs::weakly_canonical(fs::path(b), e2);
    return (!e1 && !e2) && norm(pa.wstring()) == norm(pb.wstring());
}

DnaProcInfo countDnaProcesses(const std::wstring& exe) {
    DnaProcInfo r;
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        r.note = L"\u65E0\u6CD5\u679A\u4E3E\u8FDB\u7A0B\uFF08CreateToolhelp32Snapshot \u5931\u8D25\uFF09";
        return r;
    }
    r.queryOk = true;
    // Avoid _wcsicmp (MSVC/MinGW extension, not guaranteed by <cwchar>).
    auto ieq = [](const wchar_t* a, const wchar_t* b) {
        for (; *a && *b; ++a, ++b) {
            const wchar_t ca = (*a >= L'A' && *a <= L'Z')
                ? (wchar_t)(*a - L'A' + L'a') : *a;
            const wchar_t cb = (*b >= L'A' && *b <= L'Z')
                ? (wchar_t)(*b - L'A' + L'a') : *b;
            if (ca != cb) return false;
        }
        return *a == *b;
    };
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (!ieq(pe.szExeFile, L"run.exe")) continue;
            // A different tool's run.exe must NOT make us think DNA is
            // alive (that is exactly how "run.exe call failed / error"
            // happens). If the full path cannot be queried (permissions),
            // count it conservatively instead of missing a real instance.
            bool hit = true;
            HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                    pe.th32ProcessID);
            if (ph) {
                std::vector<wchar_t> img(32768, L'\0');
                DWORD sz = (DWORD)img.size();
                if (QueryFullProcessImageNameW(ph, 0, img.data(), &sz) &&
                    sz > 0 && sz < img.size())
                    hit = sameExePath(std::wstring(img.data(), sz), exe);
                CloseHandle(ph);
            }
            if (hit) ++r.count; else ++r.other;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (r.count == 0)
        r.note = L"\u8FDB\u7A0B\u8868\u4E2D\u6CA1\u6709\u672C\u5DE5\u7A0B\u7684 run.exe";
    else
        r.note = L"\u8FDB\u7A0B\u8868\u4E2D\u6709 " + std::to_wstring(r.count) +
                 L" \u4E2A\u672C\u5DE5\u7A0B run.exe \u5B9E\u4F8B";
    if (r.other > 0)
        r.note += L"\uFF1B\u53E6\u6709 " + std::to_wstring(r.other) +
                  L" \u4E2A\u540C\u540D\u4F46\u8DEF\u5F84\u4E0D\u540C\u7684 run.exe\uFF08\u5DF2\u5FFD\u7565\uFF09";
#else
    // Non-Windows test harness: HP_DNA_PROC_COUNT=<n>,
    // HP_DNA_PROC_QUERY=0 simulates a failed process enumeration,
    // HP_DNA_PROC_PATH=<path> simulates same-name processes elsewhere.
    r.queryOk = true;
    if (const char* q = std::getenv("HP_DNA_PROC_QUERY"))
        r.queryOk = (std::atoi(q) != 0);
    if (!r.queryOk) {
        r.note = L"\u65E0\u6CD5\u679A\u4E3E\u8FDB\u7A0B\uFF08\u6D4B\u8BD5\u6A21\u62DF\uFF09";
        return r;
    }
    int n = 0;
    if (const char* e = std::getenv("HP_DNA_PROC_COUNT")) n = std::atoi(e);
    if (const char* op = std::getenv("HP_DNA_PROC_PATH")) {
        if (sameExePath(utf8ToWide(op), exe)) r.count = n;
        else { r.other = n; r.count = 0; }
    } else {
        r.count = n;
    }
    r.note = (r.count == 0)
        ? std::wstring(L"\u8FDB\u7A0B\u8868\u4E2D\u6CA1\u6709\u672C\u5DE5\u7A0B\u7684 run.exe\uFF08\u6D4B\u8BD5\u6A21\u62DF\uFF09")
        : L"\u8FDB\u7A0B\u8868\u4E2D\u6709 " + std::to_wstring(r.count) +
          L" \u4E2A\u672C\u5DE5\u7A0B run.exe \u5B9E\u4F8B\uFF08\u6D4B\u8BD5\u6A21\u62DF\uFF09";
    if (r.other > 0)
        r.note += L"\uFF1B\u53E6\u6709 " + std::to_wstring(r.other) +
                  L" \u4E2A\u540C\u540D\u4F46\u8DEF\u5F84\u4E0D\u540C\u7684 run.exe\uFF08\u5DF2\u5FFD\u7565\uFF0C\u6D4B\u8BD5\u6A21\u62DF\uFF09";
#endif
    return r;
}

// Optional: stop DNA's run.exe when lenient mode finishes before vendor is
// done. Exact image-path matching avoids killing an unrelated tool's run.exe.
int stopDnaProcesses(const std::wstring& exe) {
    int killed = 0;
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (lowerAscii(pe.szExeFile) != L"run.exe") continue;
            HANDLE ph = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
            if (!ph) continue;
            std::vector<wchar_t> img(32768, L'\0');
            DWORD sz = (DWORD)img.size();
            const bool match =
                QueryFullProcessImageNameW(ph, 0, img.data(), &sz) &&
                sz > 0 && sz < img.size() &&
                sameExePath(std::wstring(img.data(), sz), exe);
            if (match && TerminateProcess(ph, 0)) ++killed;
            CloseHandle(ph);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
#else
    // Test harness: report how many instances would have been stopped.
    if (const char* e = std::getenv("HP_DNA_PROC_COUNT")) killed = std::atoi(e);
#endif
    return killed;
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
        // Interactive DNA should stay alive; exiting within 1.5s means it
        // errored out (bad cwd / missing config / blocked by AV).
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

    // 2) Script / batch wrapper. /k keeps the console open after DNA exits,
    //    so a printed "error" can actually be read instead of flashing away.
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
            r.exitedEarly = false;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return r;
        }
        r.attempts += L"cmd-k:" + std::to_wstring(GetLastError()) + L" ";
    }

    // 3) Let the Shell decide.
    {
        HINSTANCE h = ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr,
                                    r.workDir.c_str(), SW_SHOW);
        if (reinterpret_cast<std::intptr_t>(h) > 32) {
            r.started = true; r.method = L"shell";
            return r;
        }
        r.attempts += L"shell:" +
                      std::to_wstring((unsigned long long)(std::intptr_t)h) + L" ";
    }

    // 4) UAC / Defender elevation.
    {
        HINSTANCE h = ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr,
                                    r.workDir.c_str(), SW_SHOW);
        if (reinterpret_cast<std::intptr_t>(h) > 32) {
            r.started = true; r.method = L"runas";
            return r;
        }
        r.attempts += L"runas:" +
                      std::to_wstring((unsigned long long)(std::intptr_t)h) + L" ";
    }
    return r;
}

// ---------------------------------------------------------------- text file
struct Line { std::string body; std::string eol; };

std::vector<Line> splitRaw(const std::string& s) {
    std::vector<Line> v;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find('\n', i);
        if (j == std::string::npos) {
            v.push_back({s.substr(i), ""});
            break;
        }
        std::string body = s.substr(i, j - i);
        std::string eol = "\n";
        if (!body.empty() && body.back() == '\r') { body.pop_back(); eol = "\r\n"; }
        v.push_back({body, eol});
        i = j + 1;
    }
    return v;
}
std::string joinRaw(const std::vector<Line>& v) {
    std::string out;
    for (const auto& l : v) { out += l.body; out += l.eol; }
    return out;
}
bool readBytes(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
bool writeBytes(const fs::path& p, const std::string& data) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), (std::streamsize)data.size());
    return (bool)f;
}
std::string dominantEol(const std::vector<Line>& v) {
    size_t crlf = 0, lf = 0;
    for (const auto& l : v) {
        if (l.eol == "\r\n") ++crlf;
        else if (l.eol == "\n") ++lf;
    }
    return crlf >= lf ? "\r\n" : "\n";
}

void maybeNotepad(const fs::path& p) {
    if (!g_openNotepad) {
        println(L"  \uFF08\u6309\u7EAF\u6587\u672C\u6587\u4EF6\u5904\u7406\uFF0C\u672A\u81EA\u52A8\u5F39\u51FA\u8BB0\u4E8B\u672C\uFF1B\u52A0 --notepad \u53EF\u5F00\u542F\uFF09");
        return;
    }
    const std::wstring cmd = L"notepad.exe \"" + p.wstring() + L"\"";
    if (launchNoWait(L"notepad.exe", cmd, 0))
        info(L"\u5DF2\u7528\u8BB0\u4E8B\u672C\u6253\u5F00\uFF1A" + p.wstring());
    else
        warn(L"\u8BB0\u4E8B\u672C\u542F\u52A8\u5931\u8D25\uFF0C\u4ECD\u6309\u7EAF\u6587\u672C\u6587\u4EF6\u7EE7\u7EED\u5904\u7406\uFF1A" + p.wstring());
}

// ---------------------------------------------------------------- dir merge
void mergeDir(const fs::path& src, const fs::path& dst,
              size_t& added, size_t& replaced) {
    std::error_code ec;
    if (!fs::exists(src, ec) || !fs::is_directory(src, ec)) {
        warn(L"\u6E90\u76EE\u5F55\u4E0D\u5B58\u5728\uFF0C\u8DF3\u8FC7\u5408\u5E76\uFF1A" + src.wstring());
        return;
    }
    fs::create_directories(dst, ec);
    std::vector<std::wstring> sample;
    for (fs::recursive_directory_iterator
             it(src, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const fs::path rel = fs::relative(p, src, ec);
        const fs::path to = dst / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(to, ec);
            ec.clear();
            continue;
        }
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        fs::create_directories(to.parent_path(), ec);
        const bool existed = fs::exists(to, ec);
        fs::copy_file(p, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            warn(L"\u590D\u5236\u5931\u8D25\uFF1A" + rel.wstring());
            ec.clear();
            continue;
        }
        if (existed) ++replaced; else ++added;
        if (sample.size() < 6) sample.push_back(rel.wstring());
        ec.clear();
    }
    info(L"\u65B0\u589E " + std::to_wstring(added) + L", replaced " +
         std::to_wstring(replaced) + L" \u4E2A\u6587\u4EF6 -> " + dst.wstring());
    for (const auto& s : sample) println(L"    + " + s);
    if (added + replaced > sample.size()) println(L"    ...");
}

// ---------------------------------------------------------------- adb
enum class AdbState {
    Missing, NoExe, NoDevice, Unauthorized, Offline, Recovery, Sideload,
    NoPermissions, Online, Multi, Unknown
};

struct AdbDevice {
    std::string serial, state, model, product, codename, transport;
};

struct Adb {
    std::wstring exe;             // absolute path, or L"adb.exe" (PATH fallback)
    std::wstring cwd;             // adb.exe's directory, for sibling DLLs
    std::string  version;
    std::string  serial;          // chosen online serial
    std::vector<AdbDevice> devices;
    AdbState state = AdbState::Unknown;
    std::string selinux, uid, rootKind;
    bool shellOk = false;
    bool ok = false;              // a usable shell on the chosen serial
    bool preflightDone = false;   // an attempt has been made (even if failed)
    std::map<std::wstring, std::string> props;   // cached getprop results
};
Adb g_adb;

// The extracted platform-tools folder lives at tools/platform-tools/adb.exe.
// adb.exe / fastboot.exe are started with lpCurrentDirectory set to their
// own folder (tools/platform-tools) so AdbWinApi.dll etc. resolve. A LOCAL
// file argument of "adb push" / "fastboot flash" is opened by the CLIENT
// relative to THAT cwd, NOT relative to port.exe's cwd. A path such as
//   "./output\HyperGSI_1.zip"  or  "./tools/DSU sideloader.apk"
// is then looked up as tools/platform-tools/output/... and adb reports
//   "adb: error: cannot stat ...: No such file or directory".
// Always hand the tool an ABSOLUTE, normalised, forward-slash, quoted path.
std::wstring toolLocalPath(const fs::path& p) {
    std::error_code ec;
    fs::path a = fs::absolute(p, ec).lexically_normal();
    if (ec) a = p;
    std::wstring w = a.wstring();
    for (wchar_t& c : w) if (c == L'\\') c = L'/';
    return L"\"" + w + L"\"";
}
void printPathFixNote() {
    println(L"[\u8DEF\u5F84\u4FEE\u6B63] adb / fastboot \u7684\u5DE5\u4F5C\u76EE\u5F55\u662F tools/platform-tools\uFF0C\u672C\u5730\u6587\u4EF6\u53C2\u6570\u4E00\u5F8B\u8F6C\u4E3A\u7EDD\u5BF9\u8DEF\u5F84\uFF08\u5426\u5219 ./output/xxx.zip \u4F1A\u88AB\u89E3\u6790\u6210 platform-tools/output/xxx.zip\uFF0C\u62A5 cannot stat\uFF09");
}

std::wstring findAdb() {
    for (const auto& c : {std::wstring(L"./tools/platform-tools/adb.exe"),
                          std::wstring(L"./tools/adb.exe"),
                          std::wstring(L"./adb.exe")}) {
        std::error_code ec;
        if (fs::exists(c, ec)) return fs::absolute(c, ec).lexically_normal().wstring();
    }
    return L"adb.exe";            // last resort: let PATH resolve it
}

std::wstring adbApp() {
    // When falling back to PATH, lpApplicationName must be nullptr so that
    // CreateProcess searches PATH for the first token of the command line.
    return (g_adb.exe == L"adb.exe") ? std::wstring() : g_adb.exe;
}

std::wstring adbPrefix() {
    std::wstring pre = L"\"" + g_adb.exe + L"\"";
    if (!g_adb.serial.empty()) pre += L" -s " + acpToWide(g_adb.serial);
    return pre;
}

ExecResult adbRaw(const std::wstring& args, DWORD timeoutMs = 15000) {
    return execCapture(adbApp(), adbPrefix() + L" " + args,
                       timeoutMs, g_adb.cwd);
}

// Kept as an alias so the rest of the file (step 17) keeps its old calls.
ExecResult adbCmd(const std::wstring& args, DWORD timeoutMs = 30000) {
    return adbRaw(args, timeoutMs);
}

std::vector<AdbDevice> parseDevices(const std::string& out) {
    std::vector<AdbDevice> v;
    std::istringstream is(out);
    std::string line;
    while (std::getline(is, line)) {
        line = trimAscii(line);
        if (line.empty() || line.rfind("List of", 0) == 0 ||
            line.rfind("* daemon", 0) == 0 || line.rfind("daemon", 0) == 0 ||
            line.rfind("adb server", 0) == 0 || line.rfind("Version", 0) == 0 ||
            line[0] == '*')
            continue;
        AdbDevice d;
        std::istringstream ls(line);
        ls >> d.serial;
        if (d.serial.empty()) continue;
        if (line.find("no permissions") != std::string::npos) {
            d.state = "no permissions";
        } else {
            ls >> d.state;
        }
        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0)        d.model = tok.substr(6);
            else if (tok.rfind("product:", 0) == 0) d.product = tok.substr(8);
            else if (tok.rfind("device:", 0) == 0)  d.codename = tok.substr(7);
            else if (tok.rfind("transport_id:", 0) == 0)
                d.transport = tok.substr(13);
        }
        v.push_back(d);
    }
    return v;
}

std::wstring stateName(AdbState st) {
    switch (st) {
        case AdbState::Missing:       return L"\u672A\u627E\u5230\u53EF\u7528\u7684 adb.exe";
        case AdbState::NoExe:         return L"adb.exe \u65E0\u6CD5\u6267\u884C";
        case AdbState::NoDevice:      return L"\u6CA1\u6709\u8BBE\u5907";
        case AdbState::Unauthorized:  return L"\u8BBE\u5907\u672A\u6388\u6743";
        case AdbState::Offline:       return L"\u8BBE\u5907\u79BB\u7EBF";
        case AdbState::Recovery:      return L"\u5904\u4E8E recovery";
        case AdbState::Sideload:      return L"\u5904\u4E8E sideload";
        case AdbState::NoPermissions: return L"\u65E0 USB \u8BBF\u95EE\u6743\u9650";
        case AdbState::Online:        return L"\u5DF2\u6388\u6743\u5355\u8BBE\u5907";
        case AdbState::Multi:         return L"\u5DF2\u6388\u6743\u591A\u8BBE\u5907\uFF08\u5F85\u9009\u62E9\uFF09";
        default:                      return L"\u672A\u77E5";
    }
}

void adbGuidance(AdbState st) {
    switch (st) {
        case AdbState::Missing:
        case AdbState::NoExe:
            warn(L"\u8BF7\u628A platform-tools \u89E3\u538B\u5230 tools/ \u4E0B\uFF08\u5E94\u4E3A tools/platform-tools/adb.exe\uFF09\uFF0C\u6216\u628A adb.exe \u52A0\u5165 PATH");
            break;
        case AdbState::NoDevice:
            warn(L"\u8BF7\u5F00\u542F\u5F00\u53D1\u8005\u9009\u9879 -> USB \u8C03\u8BD5\uFF0C\u6362\u6570\u636E\u7EBF/USB \u53E3\uFF0C\u901A\u77E5\u680F\u5207\u5230\u300C\u6587\u4EF6\u4F20\u8F93(MTP)\u300D\uFF0C\u5FC5\u8981\u65F6\u88C5 OEM USB \u9A71\u52A8");
            break;
        case AdbState::Unauthorized:
            warn(L"\u624B\u673A\u4E0A\u70B9\u300C\u5141\u8BB8 USB \u8C03\u8BD5\u300D\uFF08\u53EF\u52FE\u9009\u4E00\u5F8B\u5141\u8BB8\uFF09\uFF0C\u7136\u540E\u91CD\u65B0\u63D2\u62D4\uFF1B\u5FC5\u8981\u65F6 adb kill-server \u540E\u91CD\u6765");
            break;
        case AdbState::Offline:
            warn(L"\u91CD\u63D2 USB\u3001\u6362\u7EBF\u6362\u53E3\u3001\u5173\u95ED\u518D\u5F00 USB \u8C03\u8BD5\uFF1BWindows \u68C0\u67E5\u8BBE\u5907\u7BA1\u7406\u5668\u91CC\u7684 Android \u9A71\u52A8");
            break;
        case AdbState::Recovery:
        case AdbState::Sideload:
            warn(L"\u5F53\u524D\u4E0D\u5728\u7CFB\u7EDF\u91CC\uFF0C\u8BF7\u91CD\u542F\u624B\u673A\u56DE\u6B63\u5E38\u7CFB\u7EDF\u540E\u518D\u7EE7\u7EED");
            break;
        case AdbState::NoPermissions:
            warn(L"USB \u6743\u9650\u4E0D\u8DB3\uFF1AWindows \u68C0\u67E5\u9A71\u52A8/\u7BA1\u7406\u5458\u6743\u9650\uFF0CLinux \u9700 udev \u89C4\u5219");
            break;
        default: break;
    }
}

void checkAdbDlls() {
    if (g_adb.exe == L"adb.exe" || g_adb.cwd.empty()) return;
    const fs::path dir(g_adb.cwd);
    bool all = true;
    for (const auto& n : {L"AdbWinApi.dll", L"AdbWinUsbApi.dll",
                          L"libwinpthread-1.dll"}) {
        std::error_code ec;
        if (!fs::exists(dir / n, ec)) {
            warn(L"\u7F3A\u5C11 adb \u4F9D\u8D56\u5E93\uFF1A" + std::wstring(n));
            all = false;
        }
    }
    if (all) info(L"adb \u4F9D\u8D56\u5E93\u9F50\u5168\uFF08AdbWinApi / AdbWinUsbApi / libwinpthread\uFF09");
}

// ---- device identity helpers -------------------------------------------
// OPPO / OnePlus / realme put a BOARD-LEVEL engineering codename in
// ro.product.device / ro.build.product: OP + platform digits + L + rev,
// e.g. OP6117L1, OP6D00L1, OP52E1L1 (the "OP6xxxLx" family). This is NOT the
// model code that ro.product.mod_device and setup.json DEVICE_CODE need
// (PLQ110 / PLR110 / CPH2767 / PJZ110 ...). Never confuse the two.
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

// A market model code: alphanumeric only, starts with a letter, contains
// BOTH letters and digits, 5..12 chars. Rejects market names ("OnePlus Ace 6"),
// pure numbers ("35"), pure words ("VNAMIXM") and build tokens ("OS2").
bool looksModelCode(const std::string& s) {
    if (s.size() < 5 || s.size() > 12) return false;
    bool letter = false, digit = false;
    for (const unsigned char c : s) {
        if (!std::isalnum(c)) return false;
        if (std::isalpha(c)) letter = true; else digit = true;
    }
    return letter && digit && std::isalpha((unsigned char)s[0]);
}

// Pull PLQ110 out of strings like
//   OnePlus/PLQ110/OP6117L1:16/BP2A.250605.031/...  or  PLQ110_16.0.9.401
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

void collectAdbProps(bool verbose) {
    static const std::vector<std::wstring> keys = {
        L"ro.product.mod_device", L"ro.product.model",
        L"ro.product.marketname", L"ro.product.name",
        L"ro.product.device", L"ro.build.product",
        L"ro.product.vendor.device", L"ro.product.odm.device",
        L"ro.build.fingerprint", L"ro.build.display.id",
        L"ro.build.version.incremental", L"ro.build.version.release",
        L"ro.build.version.sdk", L"ro.product.first_api_level",
        L"ro.boot.dynamic_partitions", L"ro.boot.super", L"ro.boot.slot_suffix",
        L"ro.vndk.version", L"ro.vendor.api_level", L"ro.llndk.api_level",
        L"ro.product.cpu.abilist" };
    for (const auto& k : keys) {
        if (g_adb.props.count(k)) continue;
        const std::string v = trimAscii(
            adbRaw(L"shell getprop " + k, 10000).out);
        g_adb.props[k] = v;
        if (verbose)
            println(L"    " + k + L" = " +
                    (v.empty() ? std::wstring(L"-") : acpToWide(v)));
    }
    if (verbose) {
        const std::string md = g_adb.props[L"ro.product.mod_device"];
        const std::string mo = g_adb.props[L"ro.product.model"];
        const std::string dv = g_adb.props[L"ro.product.device"];
        const std::string bp = g_adb.props[L"ro.build.product"];
        std::string code;
        for (const auto& v : {md, mo})
            if (looksModelCode(v) && !looksBoardCode(v)) { code = v; break; }
        const std::string devVal = dv.empty() ? bp : dv;
        println(L"  [\u8BBE\u5907\u8EAB\u4EFD] \u673A\u578B\u4EE3\u53F7 = " +
                (code.empty() ? std::wstring(L"-") : acpToWide(code)) +
                L"\uFF08\u6765\u6E90 ro.product.mod_device / ro.product.model\uFF1B\u7528\u4E8E ro.product.mod_device \u4E0E DEVICE_CODE\uFF09");
        println(L"  [\u8BBE\u5907\u8EAB\u4EFD] ro.product.device / ro.build.product \u539F\u503C = " +
                (devVal.empty() ? std::wstring(L"-") : acpToWide(devVal)) +
                (looksBoardCode(devVal)
                    ? L"\uFF1B\u8FD9\u662F OPPO / \u4E00\u52A0 \u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx \u4E00\u7C7B\uFF09\uFF0C\u4E0D\u4F5C\u4E3A\u673A\u578B\u4EE3\u53F7"
                    : L"\uFF1B\u53EF\u4F5C\u4E3A\u673A\u578B\u4EE3\u53F7\u53C2\u8003"));
    }
}

// Full read-only preflight. Returns true when a usable shell is available.
bool probeAdb(bool verbose = true) {
    g_adb = Adb{};
    g_adb.preflightDone = true;   // mark attempted even on early failure
    g_adb.exe = findAdb();
    if (g_adb.exe != L"adb.exe")
        g_adb.cwd = fs::path(g_adb.exe).parent_path().wstring();

    if (verbose) {
        println(L"[\u9884\u68C0] ADB \u72B6\u6001\u68C0\u6D4B\u5F00\u59CB\uFF08\u53EA\u8BFB\uFF0C\u4E0D\u4FEE\u6539\u624B\u673A\uFF09");
        println(L"  1) \u5B9A\u4F4D adb.exe\uFF1A" + g_adb.exe);
    }
    std::error_code ec;
    if (g_adb.exe != L"adb.exe" && !fs::exists(g_adb.exe, ec)) {
        g_adb.state = AdbState::Missing;
        if (verbose) { err(stateName(g_adb.state)); adbGuidance(g_adb.state); }
        return false;
    }
    if (verbose) {
        info(L"\u5DF2\u5B9A\u4F4D adb.exe");
        checkAdbDlls();
    }

    // 2) adb version
    const auto ver = adbRaw(L"version", 10000);
    g_adb.version = ver.out.empty() ? std::string() :
                    trimAscii(ver.out.substr(0, ver.out.find('\n')));
    if (ver.code == -1 || ver.timedOut ||
        (g_adb.version.empty() && ver.out.find("Debug Bridge") == std::string::npos)) {
        g_adb.state = AdbState::NoExe;
        if (verbose) { err(stateName(g_adb.state)); adbGuidance(g_adb.state); }
        return false;
    }
    if (verbose && !g_adb.version.empty())
        info(L"adb version\uFF1A" + acpToWide(g_adb.version));

    // 3) adb devices -l
    const auto dev = adbRaw(L"devices -l", 15000);
    g_adb.devices = parseDevices(dev.out);
    if (verbose) {
        println(L"  2) \u89E3\u6790 adb devices -l\uFF1A");
        if (g_adb.devices.empty()) println(L"    \uFF08\u65E0\u8BBE\u5907\u6761\u76EE\uFF09");
        for (const auto& d : g_adb.devices)
            println(L"    " + acpToWide(d.serial) + L"  " +
                    acpToWide(d.state) +
                    (d.model.empty() ? L"" : L"  model:" + acpToWide(d.model)) +
                    (d.codename.empty() ? L"" : L"  device:" + acpToWide(d.codename)));
    }

    std::vector<AdbDevice> online;
    bool unauth = false, offline = false, recovery = false,
         sideload = false, noperm = false;
    for (const auto& d : g_adb.devices) {
        if (d.state == "device") online.push_back(d);
        else if (d.state == "unauthorized") unauth = true;
        else if (d.state == "offline") offline = true;
        else if (d.state == "recovery") recovery = true;
        else if (d.state == "sideload") sideload = true;
        else if (d.state == "no permissions") noperm = true;
    }

    if (online.empty()) {
        g_adb.state = unauth ? AdbState::Unauthorized
                    : offline ? AdbState::Offline
                    : recovery ? AdbState::Recovery
                    : sideload ? AdbState::Sideload
                    : noperm ? AdbState::NoPermissions
                             : AdbState::NoDevice;
        if (verbose) {
            warn(L"  \u72B6\u6001\uFF1A" + stateName(g_adb.state));
            adbGuidance(g_adb.state);
        }
        return false;
    }

    if (online.size() == 1) {
        g_adb.serial = online.front().serial;
        g_adb.state = AdbState::Online;
        if (verbose) info(L"  \u5DF2\u6388\u6743\u5355\u8BBE\u5907\uFF1A" + acpToWide(g_adb.serial));
    } else {
        g_adb.state = AdbState::Multi;
        if (verbose) {
            println(L"  \u68C0\u6D4B\u5230\u591A\u4E2A\u5DF2\u6388\u6743\u8BBE\u5907\uFF0C\u8BF7\u9009\u62E9\uFF08\u9ED8\u8BA4\u7B2C 1 \u4E2A\uFF09\uFF1A");
            for (size_t i = 0; i < online.size(); ++i)
                println(L"    [" + std::to_wstring(i + 1) + L"] " +
                        acpToWide(online[i].serial) +
                        (online[i].model.empty() ? L"" :
                         L"  model:" + acpToWide(online[i].model)));
        }
        const std::wstring a = readLine(L"  \u8BF7\u9009\u62E9\u8BBE\u5907\u7F16\u53F7\uFF1A");
        size_t idx = 0;
        if (!a.empty()) {
            const bool digits = std::all_of(a.begin(), a.end(),
                [](wchar_t c) { return c >= L'0' && c <= L'9'; });
            if (digits) {
                const long long k = std::stoll(a) - 1;
                if (k >= 0 && k < (long long)online.size()) idx = (size_t)k;
            } else {
                const std::string t = wideToUtf8(a);
                for (size_t i = 0; i < online.size(); ++i)
                    if (online[i].serial == t) { idx = i; break; }
            }
        }
        g_adb.serial = online[idx].serial;
        if (verbose) info(L"  \u5DF2\u9009\u7528\uFF1A" + acpToWide(g_adb.serial));
    }

    // 4) shell liveness by CONTENT, never by exit code alone.
    const auto ping = adbRaw(L"shell echo __HP_OK__", 10000);
    g_adb.shellOk = (!ping.timedOut &&
                     ping.out.find("__HP_OK__") != std::string::npos);
    if (verbose) {
        println(L"  3) shell \u8FDE\u901A\u6027\uFF1A" +
                std::wstring(g_adb.shellOk ? L"\u53EF\u7528\uFF08\u54E8\u5175\u56DE\u663E\u5339\u914D\uFF09"
                                           : L"\u4E0D\u53EF\u7528"));
    }
    if (!g_adb.shellOk) {
        if (verbose) warn(L"  adb shell \u672A\u5C31\u7EEA\uFF0C\u540E\u7EED\u8BFB\u5C5E\u6027\u4F1A\u964D\u7EA7\u4E3A\u624B\u52A8\u8F93\u5165");
        return false;
    }

    // 5) two-step root detection + SELinux
    const auto uid = adbRaw(L"shell id -u", 10000);
    g_adb.uid = trimAscii(uid.out);
    if (g_adb.uid == "0") {
        g_adb.rootKind = "adbd-root";
    } else {
        const auto su = adbRaw(L"shell su -c 'id -u'", 12000);
        if (!su.timedOut && trimAscii(su.out).find("0") != std::string::npos)
            g_adb.rootKind = "su-root";
        else
            g_adb.rootKind = "shell";
    }
    g_adb.selinux = trimAscii(adbRaw(L"shell getenforce", 10000).out);
    if (verbose) {
        info(L"  4) \u6743\u9650\uFF1Auid=" +
             (g_adb.uid.empty() ? std::wstring(L"-") : acpToWide(g_adb.uid)) +
             L"\uFF0Croot \u7C7B\u578B=" + acpToWide(g_adb.rootKind) +
             L"\uFF0CSELinux=" +
             (g_adb.selinux.empty() ? std::wstring(L"-") : acpToWide(g_adb.selinux)));
        if (g_adb.rootKind == "shell")
            println(L"\uFF08Enforcing \u662F\u6B63\u5E38\u72B6\u6001\uFF1B\u666E\u901A shell \u5DF2\u8DB3\u591F\u8BFB\u53D6\u53EA\u8BFB\u5C5E\u6027\u4E0E push \u6587\u4EF6\uFF09");
        else
            println(L"\uFF08\u68C0\u6D4B\u5230 root\uFF1B\u672C\u7A0B\u5E8F\u4ECD\u53EA\u7528\u53EA\u8BFB\u5C5E\u6027\uFF0C\u4E0D\u6539\u52A8\u624B\u673A\u7CFB\u7EDF\uFF09");
    }

    // 6) cached read-only property table (reused by steps 9 / 13 / 15)
    if (verbose) println(L"  5) \u91C7\u96C6\u53EA\u8BFB\u5C5E\u6027\uFF08\u7F13\u5B58\uFF0C\u4F9B\u6B65\u9AA4 9/13/15 \u590D\u7528\uFF09\uFF1A");
    collectAdbProps(verbose);

    g_adb.ok = true;
    if (verbose) {
        info(L"\u72B6\u6001\uFF1A" + stateName(AdbState::Online) +
             L"\uFF1B\u540E\u7EED\u6B65\u9AA4\u4F7F\u7528 adb\uFF1A9 \u673A\u578B\u4EE3\u53F7\u300113 VNDK/LLNDK\u300115 SDK\u300117 push");
        println(L"\u4E0D\u4F9D\u8D56 adb\uFF1A1-8\u300110-12\u300114\u300116\u300118\uFF08\u53EA\u7F16\u8F91 PC \u672C\u5730\u89E3\u5305\u6587\u4EF6\uFF09");
        info(L"[\u9884\u68C0] ADB \u72B6\u6001\u68C0\u6D4B\u5B8C\u6210");
    }
    return true;
}

std::string adbGetProp(const std::wstring& key, DWORD timeoutMs = 10000) {
    auto it = g_adb.props.find(key);
    if (it != g_adb.props.end()) return it->second;
    // If no preflight has run yet (e.g. a step is reused on its own), try
    // one quiet probe; if it was already attempted and failed, degrade fast.
    if (!g_adb.ok && !g_adb.preflightDone) probeAdb(false);
    if (!g_adb.ok) return "";
    const std::string v = trimAscii(adbRaw(L"shell getprop " + key, timeoutMs).out);
    g_adb.props[key] = v;
    return v;
}

std::wstring readDeviceCode() {
    // 0) Explicit override (also handy for unattended / test runs).
    if (const char* ov = std::getenv("HP_DEVICE_CODE")) {
        const std::wstring c = sanitizeCode(acpToWide(trimAscii(ov)));
        if (c.size() >= 2) {
            info(L"\u4F7F\u7528 HP_DEVICE_CODE \u6307\u5B9A\u673A\u578B\u4EE3\u53F7\uFF1A" + c);
            return c;
        }
    }

    std::string boardSeen;
    auto noteBoard = [&](const std::wstring& key, const std::string& v) {
        if (!looksBoardCode(v)) return;
        if (boardSeen.empty()) boardSeen = v;
        warn(L"  " + key + L" = " + acpToWide(v) +
             L" \u662F OPPO / \u4E00\u52A0 \u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx \u4E00\u7C7B\uFF09\uFF0C\u4E0D\u662F\u673A\u578B\u4EE3\u53F7\uFF0C\u5DF2\u8DF3\u8FC7");
    };

    if (g_adb.ok) {
        // Pre-scan: surface the OPPO board codename BEFORE Tier 1 can return
        // early, so the user always sees exactly what was rejected and why.
        static const std::vector<std::wstring> boardKeys = {
            L"ro.product.device", L"ro.build.product" };
        for (const auto& k : boardKeys)
            noteBoard(k, trimAscii(adbGetProp(k)));

        // Tier 1: the keys that actually carry the market model code.
        static const std::vector<std::wstring> t1 = {
            L"ro.product.mod_device", L"ro.product.model",
            L"ro.product.name", L"ro.product.vendor.device",
            L"ro.product.odm.device" };
        for (const auto& k : t1) {
            const std::string v = trimAscii(adbGetProp(k));
            if (v.empty()) continue;
            noteBoard(k, v);
            if (looksModelCode(v) && !looksBoardCode(v)) {
                const std::wstring code = sanitizeCode(acpToWide(v));
                if (code.size() >= 2) {
                    info(L"adb \u81EA\u52A8\u8BFB\u5230\u673A\u578B\u4EE3\u53F7\uFF1A" + code +
                         L"\uFF08\u6765\u6E90 " + k + L"\uFF09");
                    if (!boardSeen.empty())
                        info(L"  \u540C\u65F6\u8BFB\u5230\u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF1A" +
                             acpToWide(boardSeen) + L"\uFF08\u4E0D\u7528\u4E8E\u79FB\u690D\uFF09");
                    return code;
                }
            }
        }
        // Tier 2: extract from build strings (fingerprint / display.id / OTA id).
        static const std::vector<std::wstring> t2 = {
            L"ro.build.fingerprint", L"ro.build.display.id",
            L"ro.build.version.incremental" };
        for (const auto& k : t2) {
            const std::string v = trimAscii(adbGetProp(k));
            const std::string c = codeFromBuildString(v);
            if (!c.empty()) {
                info(L"\u4ECE " + k + L" \u63D0\u53D6\u5230\u673A\u578B\u4EE3\u53F7\uFF1A" + acpToWide(c));
                return sanitizeCode(acpToWide(c));
            }
        }
        // Tier 3: ro.product.device / ro.build.product. On non-OPPO devices
        // these really are the codename; on OPPO they are OP6xxxLx -> reject.
        static const std::vector<std::wstring> t3 = {
            L"ro.product.device", L"ro.build.product" };
        for (const auto& k : t3) {
            const std::string v = trimAscii(adbGetProp(k));
            if (v.empty()) continue;
            if (looksModelCode(v) && !looksBoardCode(v)) {
                info(L"adb \u81EA\u52A8\u8BFB\u5230\u673A\u578B\u4EE3\u53F7\uFF1A" + acpToWide(v) +
                     L"\uFF08\u6765\u6E90 " + k + L"\uFF09");
                return sanitizeCode(acpToWide(v));
            }
        }
        if (!boardSeen.empty())
            warn(L"\u53EA\u8BC6\u522B\u5230\u677F\u7EA7\u5185\u90E8\u4EE3\u53F7 " + acpToWide(boardSeen) +
                 L"\uFF1Bro.product.mod_device / ro.product.model \u4E5F\u6CA1\u6709\u53EF\u7528\u673A\u578B\u4EE3\u53F7\uFF0C\u8F6C\u4E3A\u624B\u52A8\u8F93\u5165");
        else
            warn(L"adb \u672A\u8BFB\u5230\u6709\u6548\u673A\u578B\u4EE3\u53F7\uFF0C\u8F6C\u4E3A\u624B\u52A8\u8F93\u5165");
    } else {
        warn(L"\u672A\u68C0\u6D4B\u5230\u5DF2\u6388\u6743\u7684 adb \u8BBE\u5907\uFF0C\u8F6C\u4E3A\u624B\u52A8\u8F93\u5165");
    }

    for (;;) {
        std::wstring hint = L"\u8BF7\u8F93\u5165\u4F60\u7684\u673A\u578B\u4EE3\u53F7\uFF08\u5982\u4E00\u52A0Ace6\u5BF9\u5E94 PLQ110\uFF09\uFF1A";
        if (!boardSeen.empty())
            hint = L"\u68C0\u6D4B\u5230\u677F\u7EA7\u4EE3\u53F7 " + acpToWide(boardSeen) +
                   L"\uFF0C\u8BF7\u52FF\u586B\u5B83\uFF1B\u8BF7\u8F93\u5165\u673A\u578B\u4EE3\u53F7\uFF08\u5982\u4E00\u52A0Ace6\u5BF9\u5E94 PLQ110\uFF09\uFF1A";
        const std::wstring s = readLine(hint);
        const std::wstring code = sanitizeCode(s);
        if (code.empty()) {
            warn(L"\u8F93\u5165\u65E0\u6548\uFF1A\u53BB\u9664\u7A7A\u683C\u7B49\u5B57\u7B26\u540E\u4E3A\u7A7A\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165");
            continue;
        }
        if (looksBoardCode(wideToUtf8(code))) {
            warn(L"\u8FD9\u770B\u8D77\u6765\u662F OPPO / \u4E00\u52A0 \u677F\u7EA7\u5185\u90E8\u4EE3\u53F7\uFF08OP6xxxLx\uFF09\uFF0C\u4E0D\u662F\u673A\u578B\u4EE3\u53F7\uFF0C\u8BF7\u91CD\u65B0\u8F93\u5165 PLQ110 \u4E00\u7C7B");
            continue;
        }
        info(L"\u5DF2\u91C7\u7528\u673A\u578B\u4EE3\u53F7\uFF1A" + code);
        return code;
    }
}

// ---------------------------------------------------------------- props
std::vector<fs::path> propCandidates(const fs::path& proj) {
    return {
        proj / L"system/build.prop",
        proj / L"system/system/build.prop",
        proj / L"system_ext/etc/build.prop",
        proj / L"product/etc/build.prop",
        proj / L"mi_ext/etc/build.prop",
        proj / L"system/mi_ext/etc/build.prop",
        proj / L"vendor/build.prop",
        proj / L"odm/build.prop"
    };
}
std::string findPropRegex(const fs::path& proj, const char* pattern) {
    const std::regex re(pattern);
    for (const auto& p : propCandidates(proj)) {
        std::string s;
        if (!readBytes(p, s)) continue;
        std::smatch m;
        if (std::regex_search(s, m, re)) return m[1].str();
    }
    return "";
}

// ---------------------------------------------------------------- setup.json
std::string jsonPattern(const std::string& key) {
    return "(\"" + key + "\"\\s*:\\s*)(\"[^\"]*\"|[^,\\r\\n}\\s]*)";
}
std::string jsonRaw(const std::string& s, const std::string& key) {
    std::regex re(jsonPattern(key));
    std::smatch m;
    if (!std::regex_search(s, m, re)) return "";
    std::string v = m[2].str();
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
        v = v.substr(1, v.size() - 2);
    return trimAscii(v);
}
bool setJsonValue(std::string& s, const std::string& key, const std::string& val) {
    std::regex re(jsonPattern(key));
    std::smatch m;
    if (!std::regex_search(s, m, re)) return false;
    const std::string old = m[2].str();
    const bool quoted = old.size() >= 2 && old.front() == '"';
    const std::string nw = quoted ? ("\"" + val + "\"") : val;
    const size_t pos = (size_t)m.position(2);
    const size_t len = (size_t)m.length(2);
    s.replace(pos, len, nw);
    return true;
}

// ---------------------------------------------------------------- LLNDK api level
// ro.vendor.api_level / ro.llndk.api_level are YYYYMM (Android 14 QPR3+),
// but older builds still expose a plain SDK int (<=35). Comparing a YYYYMM
// supply against an SDK-int demand directly would be nonsense, so normalise.
struct ApiLevel {
    long long raw = -1;
    long long norm = -1;
    bool valid = false;
    bool yyyyMm = false;
};

ApiLevel parseApiLevel(const std::string& raw) {
    ApiLevel a;
    std::string d;
    for (char c : raw) if (c >= '0' && c <= '9') d += c;
    if (d.empty()) return a;
    try { a.raw = std::stoll(d); } catch (...) { return a; }
    a.valid = true;
    if (a.raw >= 100000LL && a.raw <= 999999LL) {
        a.yyyyMm = true;
        a.norm = a.raw;                       // YYYYMM, compare as-is
    } else if (a.raw >= 1 && a.raw <= 60) {
        a.yyyyMm = false;                    // old SDK-int style
        // Conservative approximation; only used when the two sides use
        // DIFFERENT formats. Same-format values keep their raw value.
        if      (a.raw <= 30) a.norm = 202000;
        else if (a.raw == 31) a.norm = 202100;
        else if (a.raw == 32) a.norm = 202200;
        else if (a.raw == 33) a.norm = 202300;
        else if (a.raw == 34) a.norm = 202400;
        else if (a.raw == 35) a.norm = 202404;
        else                  a.norm = 202500;
    } else {
        a.valid = false;                     // out of range / not an api level
    }
    return a;
}

std::wstring apiLevelText(const ApiLevel& a) {
    if (!a.valid) return L"-";
    return std::to_wstring(a.raw) +
           (a.yyyyMm ? std::wstring() : L"\uFF08SDK\u6574\u6570\uFF0C\u5F52\u4E00\u5316 " +
                                        std::to_wstring(a.norm) + L"\uFF09");
}

// Returns true only when the automatic check PASSED. A failure must abort
// the step (and therefore write a FAILED resume checkpoint), not just print
// two numbers "for manual review".
bool checkLlndkCompatibility(const std::string& supplyRaw,
                             std::string demandRaw, bool& verified) {
    verified = false;
    ApiLevel supply = parseApiLevel(supplyRaw);
    ApiLevel demand = parseApiLevel(demandRaw);

    // Missing data: give the user a chance to type the missing value(s).
    if (!supply.valid || !demand.valid) {
        warn(L"\u7F3A\u5C11\u81EA\u52A8\u6821\u9A8C\u6240\u9700\u5C5E\u6027\uFF0C\u5C1D\u8BD5\u624B\u52A8\u8865\u9F50\uFF08\u76F4\u63A5\u56DE\u8F66\u8868\u793A\u653E\u5F03\uFF09");
        if (!supply.valid) {
            const std::wstring a = readLine(
                L"  \u8BF7\u8F93\u5165\u6E90\u5305 system \u7684 ro.llndk.api_level\uFF08YYYYMM\uFF0C\u5982 202404\uFF09\uFF1A");
            supply = parseApiLevel(wideToUtf8(sanitizeCode(a)));
        }
        if (!demand.valid) {
            const std::wstring a = readLine(
                L"  \u8BF7\u8F93\u5165\u76EE\u6807\u673A vendor \u7684 ro.vendor.api_level\uFF08YYYYMM\uFF0C\u5982 202404\uFF09\uFF1A");
            demand = parseApiLevel(wideToUtf8(sanitizeCode(a)));
        }
    }
    println(L"  LLNDK \u4F9B\u7ED9\uFF08system\uFF09 = " + apiLevelText(supply));
    println(L"  LLNDK \u9700\u6C42\uFF08vendor\uFF09 = " + apiLevelText(demand));

    if (!supply.valid || !demand.valid) {
        warn(L"LLNDK \u81EA\u52A8\u6821\u9A8C\u8DF3\u8FC7\uFF1A\u4F9B\u7ED9\u6216\u9700\u6C42\u503C\u7F3A\u5931 / \u975E\u6CD5\uFF0C\u65E0\u6CD5\u5224\u5B9A\u517C\u5BB9\u6027");
        warn(L"      \u8BF7\u4EBA\u5DE5\u6838\u5BF9\u4E0A\u9762\u4E24\u884C\u6570\u503C\uFF1B\u7F3A\u5C5E\u6027 != \u4E0D\u517C\u5BB9\uFF0C\u672C\u6B65\u4E0D\u7EC8\u6B62\u6D41\u7A0B");
        warn(L"      \u82E5\u8981\u5F3A\u5236\u5224\u5B9A\uFF0C\u53EF\u5728\u76EE\u6807\u673A\u8865\u5199\u5C5E\u6027\u6216\u91CD\u65B0\u8FD0\u884C\u672C\u6B65\u624B\u52A8\u8F93\u5165");
        return true;
    }

    if (supply.yyyyMm != demand.yyyyMm)
        warn(L"\u4E24\u4FA7 api_level \u683C\u5F0F\u4E0D\u540C\uFF08YYYYMM / SDK\u6574\u6570\uFF09\uFF0C\u5DF2\u6309\u8FD1\u4F3C\u6620\u5C04\u6BD4\u8F83\uFF0C\u7ED3\u8BBA\u4EC5\u4F5C\u53C2\u8003");

    const long long s = (supply.yyyyMm == demand.yyyyMm) ? supply.raw : supply.norm;
    const long long d = (supply.yyyyMm == demand.yyyyMm) ? demand.raw : demand.norm;
    verified = true;             // both values usable -> a real verdict was made
    if (s >= d) {
        info(L"LLNDK \u81EA\u52A8\u6821\u9A8C\u901A\u8FC7\uFF1A\u4F9B\u7ED9 " + std::to_wstring(s) +
             L" >= \u9700\u6C42 " + std::to_wstring(d) +
             L"\uFF0CLLNDK \u5411\u540E\u517C\u5BB9\uFF0C\u53EF\u5237\u5165");
        return true;
    }
    err(L"LLNDK \u7248\u672C\u4E0D\u517C\u5BB9\uFF1A\u4F9B\u7ED9 " + std::to_wstring(s) +
        L" < \u9700\u6C42 " + std::to_wstring(d) +
        L"\u3002system \u4FA7 LLNDK \u65E0\u6CD5\u6EE1\u8DB3 vendor\uFF0C\u5237\u5165\u53EF\u80FD\u8D77\u4E0D\u6765\uFF1B" +
        L"\u672C\u6B65\u7EC8\u6B62\uFF0C\u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF0C\u8BF7\u6362\u66F4\u9AD8\u7248\u672C\u6E90\u5305\u6216\u6838\u5BF9\u76EE\u6807\u673A\u5C5E\u6027");
    return false;
}

// ---------------------------------------------------------------- LLNDK check
// Shared by both routes that must NOT copy a VNDK apex:
//   * factory Android 15+ with HyperOS >= 2 (official rule)
//   * any VNDK version > 34 (VNDK is capped at 34; 15+ has no new snapshot)
// LLNDK is backwards compatible: system supply >= vendor demand is enough.
bool doLlndkCheck(const fs::path& proj, const fs::path& tools,
                  const fs::path& apexDir,
                  const std::string& sVendorApi,
                  const std::string& sLlndkApi,
                  const std::string& sFirstApi,
                  const std::wstring& reason) {
    std::error_code ec;
    info(reason + L" -> \u6539\u4E3A LLNDK \u68C0\u67E5\uFF08\u4E0D\u8865 VNDK APEX\uFF0C\u4E0D\u518D\u8BE2\u95EE VNDK \u6863\u4F4D\uFF09");
    const std::string supply = findPropRegex(proj,
        R"(ro\.llndk\.api_level\s*=\s*([0-9]+))");
    println(L"  \u76EE\u6807\u673A ro.llndk.api_level\uFF08\u53C2\u8003\uFF09 = " +
            (sLlndkApi.empty() ? L"-" : acpToWide(sLlndkApi)));
    println(L"  \u5224\u5B9A\u4F9D\u636E\uFF1AVNDK \u5C01\u9876 v34\uFF0CAndroid 15 \u8D77\u5E9F\u5F03 VNDK\uFF1BLLNDK \u5411\u540E\u517C\u5BB9\uFF0Csystem \u4F9B\u7ED9\u7EA7\u522B >= vendor \u9700\u6C42\u7EA7\u522B\u5373\u53EF\u5237\u5165");

    for (const auto& p : {
            proj / L"system/etc/llndk.libraries.txt",
            proj / L"system/system/etc/llndk.libraries.txt",
            proj / L"system_ext/etc/llndk.libraries.txt" }) {
        std::string s;
        if (!readBytes(p, s)) continue;
        const size_t n = std::count(s.begin(), s.end(), '\n') + 1;
        info(L"\u627E\u5230 LLNDK \u5E93\u6E05\u5355\uFF1A" + p.wstring() +
             L"\uFF08\u7EA6 " + std::to_wstring(n) + L" \u884C\uFF09");
    }
    // Optional: copy a matching LLNDK apex if one was provided in tools/.
    for (fs::directory_iterator it(tools, ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::wstring n = it->path().filename().wstring();
        const std::wstring lo = lowerAscii(n);
        if (lo.rfind(L"com.android.llndk.", 0) == 0 &&
            lo.size() > 5 && lo.substr(lo.size() - 5) == L".apex") {
            fs::copy_file(it->path(), apexDir / n,
                          fs::copy_options::overwrite_existing, ec);
            info(L"\u5DF2\u8865\u5165 LLNDK APEX\uFF1A" + n);
            ec.clear();
        }
    }
    // Demand fallback chain: ro.vendor.api_level -> ro.llndk.api_level ->
    // ro.product.first_api_level. Avoid asking the user for a value that the
    // device already reported under another property.
    std::string demand = sVendorApi;
    std::wstring demandSrc = L"ro.vendor.api_level";
    if (demand.empty()) {
        demand = sLlndkApi;
        demandSrc = L"ro.llndk.api_level";
    }
    if (demand.empty()) {
        demand = sFirstApi;
        demandSrc = L"ro.product.first_api_level";
    }
    if (!demand.empty())
        println(L"  LLNDK \u9700\u6C42\u6765\u6E90\uFF1A" + demandSrc + L" = " +
                acpToWide(demand));

    // AUTOMATIC verdict. supply < demand aborts step 13 -> FAILED checkpoint;
    // missing values degrade to a loud manual-check warning.
    bool verified = false;
    const bool ok = checkLlndkCompatibility(supply, demand, verified);
    if (ok && verified)
        info(L"LLNDK \u68C0\u67E5\u5B8C\u6210\uFF1A\u81EA\u52A8\u6821\u9A8C\u901A\u8FC7\uFF08\u4E0D\u518D\u9700\u8981\u4EBA\u5DE5\u6838\u5BF9\u4E24\u884C\u6570\u503C\uFF1B\u4E0D\u517C\u5BB9\u4F1A\u5728\u672C\u6B65\u76F4\u63A5\u62A5\u9519\u7EC8\u6B62\uFF09");
    else if (ok)
        warn(L"LLNDK \u68C0\u67E5\u5B8C\u6210\uFF1A\u81EA\u52A8\u6821\u9A8C\u672A\u6267\u884C\uFF08\u4F9B\u7ED9\u6216\u9700\u6C42\u5C5E\u6027\u7F3A\u5931\uFF09\uFF0C\u8BF7\u4EBA\u5DE5\u6838\u5BF9\u4E0A\u9762\u4E24\u884C\u6570\u503C\uFF1B\u672C\u6B65\u4E0D\u7EC8\u6B62\u6D41\u7A0B");
    return ok;
}

// ---------------------------------------------------------------- target sdk
struct TargetProfile {
    int sdk = 0;                  // VNDK tier for STEP 13 (source ROM / adb / manual)
    std::wstring source;
    bool isMiui = false;

    // SEPARATE gate for step-16 fastboot-vs-DSU. Only the TARGET device's
    // factory API (ro.product.first_api_level) or an explicit override may
    // set this. A source-ROM MIUI tier must NEVER decide this branch.
    int deviceFirstApi = 0;
    std::wstring deviceSource;
};
TargetProfile g_target;

const fs::path kTargetFile = L"./.hp_target";

// Resolve ONLY the device-side factory API used by the legacy gate.
// Deliberately DOES NOT read ro.build.version.sdk (changes after OTA),
// DOES NOT read the source ROM build.prop and DOES NOT use the MIUI table.
int resolveDeviceFirstApi() {
    auto fromEnv = [](const char* name, const wchar_t* label) -> int {
        if (const char* e = std::getenv(name)) {
            const int v = parseInt(e);
            if (v > 0) {
                g_target.deviceFirstApi = v;
                g_target.deviceSource = label;
                return v;
            }
        }
        return 0;
    };
    if (const int v = fromEnv("HP_DEVICE_FIRST_API",
                             L"\u663E\u5F0F HP_DEVICE_FIRST_API\uFF08\u76EE\u6807\u673A\u51FA\u5382 API\uFF09")) return v;
    if (const int v = fromEnv("HP_FIRST_API",
                             L"\u663E\u5F0F HP_FIRST_API\uFF08\u76EE\u6807\u673A\u51FA\u5382 API\uFF09")) return v;
    // Back-compat explicit override: in this build it means "device factory
    // API", NOT a source-package VNDK tier. Printed so nobody confuses them.
    if (const int v = fromEnv("HP_TARGET_SDK",
                             L"\u663E\u5F0F HP_TARGET_SDK\uFF08\u6309\u76EE\u6807\u673A\u51FA\u5382 API \u89E3\u91CA\uFF0C\u4EC5\u7528\u4E8E\u5206\u6D41\uFF09")) return v;
    if (g_adb.ok) {
        const int f = parseInt(adbGetProp(L"ro.product.first_api_level"));
        if (f > 0) {
            g_target.deviceFirstApi = f;
            g_target.deviceSource = L"adb ro.product.first_api_level\uFF08\u76EE\u6807\u673A\u51FA\u5382 API\uFF09";
            return f;
        }
    }
    return 0;
}

// Load the cached gate too (resume-safe). Returns the VNDK tier as before.
inline int targetSdkLoad();            // defined below (cache section)
int gateFirstApi() {
    if (g_target.deviceFirstApi > 0) return g_target.deviceFirstApi;
    targetSdkLoad();              // also fills deviceFirstApi / deviceSource
    if (g_target.deviceFirstApi > 0) return g_target.deviceFirstApi;
    return resolveDeviceFirstApi();
}

// Ask the operator for the receiving phone's factory API level. Used only
// when every automatic source (env / cache / adb) failed, so the SDK<25
// legacy route stays testable and usable on a bench without adb.
// Returns 0 when the operator leaves it empty (=> no merging at all).
// Strict integer parser for the MANUAL first_api_level input.
// Unlike parseInt() (which extracts the first digit run, so "v35" -> 35),
// this accepts NOTHING but a plain decimal integer: "13.5", "v13", "13abc",
// "-1", "+13" are all rejected. first_api_level starts at 1 (Android 1.0),
// is 37 today, 38 is expected next year, so the accepted range is 1..40.
bool parseStrictInt(const std::wstring& raw, int& out) {
    out = 0;
    size_t a = 0, b = raw.size();
    while (a < b && (raw[a] == L' ' || raw[a] == L'\t' ||
                     raw[a] == L'\r' || raw[a] == L'\n')) ++a;
    while (b > a && (raw[b-1] == L' ' || raw[b-1] == L'\t' ||
                     raw[b-1] == L'\r' || raw[b-1] == L'\n')) --b;
    if (a == b) return false;
    for (size_t i = a; i < b; ++i)
        if (raw[i] < L'0' || raw[i] > L'9') return false;
    if (b - a > 9) return false;
    long long v = 0;
    for (size_t i = a; i < b; ++i) v = v * 10 + (raw[i] - L'0');
    if (v > 2147483647LL) return false;
    out = (int)v;
    return true;
}

int askDeviceFirstApi() {
    constexpr int kMinApi = 1;    // Android 1.0
    constexpr int kMaxApi = 40;   // 37 today, 38 expected, headroom to 40
    for (int attempt = 0; attempt < 3; ++attempt) {
        print(L"  \u8BF7\u8F93\u5165\u63A5\u6536\u673A first_api_level\uFF08\u7EAF\u6574\u6570\uFF0C\u8303\u56F4 1..40\uFF0C\u76F4\u63A5\u56DE\u8F66 = \u4E0D\u5408\u5E76\uFF09\uFF1A");
        const std::wstring raw = readLine(L"");
        if (raw.empty()) return 0;
        int v = 0;
        if (!parseStrictInt(raw, v) || v < kMinApi || v > kMaxApi) {
            warn(L"  \u8F93\u5165\u65E0\u6548\uFF08\u5E94\u4E3A 1..40 \u7684\u7EAF\u6574\u6570\uFF0C\u4E0D\u63A5\u53D7\u5B57\u6BCD\u3001\u5C0F\u6570\u70B9\u3001\u8D1F\u53F7\uFF09\uFF0C\u8BF7\u91CD\u8F93\uFF1B\u4E5F\u53EF\u76F4\u63A5\u56DE\u8F66\u8DF3\u8FC7");
            continue;
        }
        return v;
    }
    warn(L"  \u8FDE\u7EED 3 \u6B21\u8F93\u5165\u65E0\u6548\uFF0C\u6309\u4E0D\u5408\u5E76\u5904\u7406");
    return 0;
}

// ---------------------------------------------------------------- MIUI tiers
// MIUI version -> mainstream SDK (== VNDK tier). Value is the CSV SDK range
// UPPER BOUND, except two documented exceptions:
//   MIUI 12.5 -> 30 (mainly Android 11), MIUI 13 -> 31 (mainly Android 12).
// VNDK was introduced with Android 8.0 (SDK 26); Android 15 (SDK 35) drops
// VNDK entirely and switches to LLNDK. APEX files are provided for 30-34
// only, so 26-29 pass the check but need no file copied.
struct MiuiTier { const wchar_t* key; int sdk; };
static const MiuiTier kMiuiTiers[] = {
    {L"1", 8},  {L"2", 10}, {L"3", 10}, {L"4", 16}, {L"5", 19},
    {L"6", 21}, {L"7", 23}, {L"8", 25}, {L"9", 27}, {L"10", 29},
    {L"11", 29}, {L"12", 30}, {L"12.5", 30}, {L"13", 31}, {L"14", 33}
};

int miuiTierLookup(const std::wstring& key) {
    for (const auto& t : kMiuiTiers)
        if (key == t.key) return t.sdk;
    return 0;
}

// "MIUI 12.5" / "V12.5" / "V14.0.2.0.XNAMIXM" -> tier SDK (0 if unknown).
// Only the first numeric run is used; a dotted suffix is kept for "12.5",
// otherwise it is dropped ("14.0.2.0" -> "14").
int miuiVersionToSdk(const std::wstring& raw) {
    const std::wstring low = lowerAscii(raw);
    size_t i = 0;
    while (i < low.size() && !(low[i] >= L'0' && low[i] <= L'9')) ++i;
    if (i == low.size()) return 0;
    std::wstring num;
    while (i < low.size() &&
           ((low[i] >= L'0' && low[i] <= L'9') || low[i] == L'.'))
        num += low[i++];
    while (!num.empty() && num.back() == L'.') num.pop_back();
    if (num.empty()) return 0;
    const size_t d = num.find(L'.');
    std::wstring cand = num;
    if (d != std::wstring::npos) {
        const size_t e = num.find(L'.', d + 1);
        cand = num.substr(0, e == std::wstring::npos ? num.size() : e);
        while (!cand.empty() && cand.back() == L'.') cand.pop_back();
    }
    int v = miuiTierLookup(cand);
    if (v == 0 && d != std::wstring::npos) v = miuiTierLookup(num.substr(0, d));
    return v;
}

bool hasAlphaAscii(const std::wstring& w) {
    for (wchar_t c : w)
        if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')) return true;
    return false;
}

// A pure number is an SDK/VNDK value, NOT a MIUI version: "13" must stay 13
// (parseInt), it must not be reinterpreted as "MIUI 13 -> 31".
// MIUI version names carry letters ("MIUI 13", "V14") or the ".5" suffix.
int tierFromUserInput(const std::wstring& raw) {
    if (hasAlphaAscii(raw) || raw.find(L'.') != std::wstring::npos) {
        const int m = miuiVersionToSdk(raw);
        if (m > 0) {
            info(L"\u6309 MIUI \u7248\u672C\u8868\u547D\u4E2D\uFF1ASDK / VNDK = " + std::to_wstring(m) +
                 L"\uFF08\u503C\u4E0E VNDK \u76F8\u7B49\uFF1BMIUI 12.5 \u6309\u5B89\u535311\u3001MIUI 13 \u6309\u5B89\u535312 \u53D6\u4E3B\u6D41\u503C\uFF09");
            g_target.isMiui = true;
            g_target.source = L"\u624B\u52A8\u8F93\u5165 MIUI \u7248\u672C\u67E5\u8868";
            return m;
        }
    }
    return parseInt(wideToUtf8(sanitizeCode(raw)));
}

// ---------------------------------------------------------------- ROM flavor
// Decide whether the SOURCE package is HyperOS or MIUI from the CONTENT of
// the system partition's own build.prop, and derive its major version level.
// Primary file (per the developer): <project>/system/system/build.prop.
// Other prop files are only fallbacks; every candidate is printed.
enum class RomFlavor { Unknown = 0, HyperOS = 1, MIUI = 2 };

struct RomFlavorInfo {
    RomFlavor flavor = RomFlavor::Unknown;
    int major = 0;                 // HyperOS 1/2/3 ; MIUI 8..14
    std::wstring majorText;        // "OS2.0.1.0.VNAMIXM" / "V14" / "MIUI 13"
    std::wstring matchedLine;      // exact "key=value" that decided it
    std::wstring file;             // which prop file supplied it
    std::wstring source;           // human-readable rule that decided it
    int miuiSdk = 0;               // MIUI version-table SDK / VNDK tier
    int buildSdk = 0;              // ro.build.version.sdk in the same file
    std::wstring release;          // ro.build.version.release
    bool bothSeen = false;         // HyperOS + MIUI keys in one package
};
RomFlavorInfo g_rom;
const fs::path kRomFile = L"./.hp_rom";

std::string lowerStr(const std::string& v) {
    std::string r;
    for (char c : v) r += (char)std::tolower((unsigned char)c);
    return r;
}

struct PropEntry { std::string key, val, raw; };
std::vector<PropEntry> parsePropLines(const std::string& bytes) {
    std::vector<PropEntry> r;
    size_t i = 0;
    for (;;) {
        const size_t e = bytes.find('\n', i);
        std::string line = bytes.substr(
            i, (e == std::string::npos ? bytes.size() : e) - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trimAscii(line);
        if (!t.empty() && t[0] != '#' && t[0] != '!') {
            const size_t eq = t.find('=');
            if (eq != std::string::npos) {
                PropEntry p;
                p.key = trimAscii(t.substr(0, eq));
                p.val = trimAscii(t.substr(eq + 1));
                p.raw = t;
                if (!p.key.empty()) r.push_back(p);
            }
        }
        if (e == std::string::npos) break;
        i = e + 1;
    }
    return r;
}

// Later lines override earlier ones (Android prop load order).
const PropEntry* propFind(const std::vector<PropEntry>& ls,
                          const std::string& key) {
    for (auto it = ls.rbegin(); it != ls.rend(); ++it)
        if (it->key == key) return &(*it);
    return nullptr;
}

std::wstring romFlavorName(const RomFlavorInfo& r) {
    if (r.flavor == RomFlavor::HyperOS)
        return L"HyperOS\uFF08\u5927\u7248\u672C OS" +
               (r.major > 0 ? std::to_wstring(r.major) : L"?") + L"\uFF09";
    if (r.flavor == RomFlavor::MIUI)
        return L"MIUI\uFF08\u5927\u7248\u672C " +
               (r.majorText.empty() ? L"\u672A\u77E5" : r.majorText) + L"\uFF09";
    return L"\u672A\u8BC6\u522B";
}

inline void romFlavorSave() {
    std::ofstream f(kRomFile, std::ios::binary | std::ios::trunc);
    if (!f) return;
    f << "flavor=" << (int)g_rom.flavor << "\n"
      << "major=" << g_rom.major << "\n"
      << "majorText=" << wideToUtf8(g_rom.majorText) << "\n"
      << "matchedLine=" << wideToUtf8(g_rom.matchedLine) << "\n"
      << "file=" << wideToUtf8(g_rom.file) << "\n"
      << "source=" << wideToUtf8(g_rom.source) << "\n"
      << "miuiSdk=" << g_rom.miuiSdk << "\n"
      << "buildSdk=" << g_rom.buildSdk << "\n"
      << "release=" << wideToUtf8(g_rom.release) << "\n"
      << "bothSeen=" << (g_rom.bothSeen ? 1 : 0) << "\n";
}
inline void romFlavorLoad() {
    std::ifstream f(kRomFile);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("flavor=", 0) == 0)
            g_rom.flavor = (RomFlavor)parseInt(line.substr(7));
        else if (line.rfind("major=", 0) == 0)
            g_rom.major = parseInt(line.substr(6));
        else if (line.rfind("majorText=", 0) == 0)
            g_rom.majorText = utf8ToWide(line.substr(10));
        else if (line.rfind("matchedLine=", 0) == 0)
            g_rom.matchedLine = utf8ToWide(line.substr(12));
        else if (line.rfind("file=", 0) == 0)
            g_rom.file = utf8ToWide(line.substr(5));
        else if (line.rfind("source=", 0) == 0)
            g_rom.source = utf8ToWide(line.substr(7));
        else if (line.rfind("miuiSdk=", 0) == 0)
            g_rom.miuiSdk = parseInt(line.substr(8));
        else if (line.rfind("buildSdk=", 0) == 0)
            g_rom.buildSdk = parseInt(line.substr(9));
        else if (line.rfind("release=", 0) == 0)
            g_rom.release = utf8ToWide(line.substr(8));
        else if (line.rfind("bothSeen=", 0) == 0)
            g_rom.bothSeen = (parseInt(line.substr(9)) == 1);
    }
}

// Classify ONE build.prop. Returns true when a HyperOS / MIUI signal was seen.
bool romFlavorFromFile(const fs::path& p, RomFlavorInfo& out) {
    std::string bytes;
    if (!readBytes(p, bytes)) return false;
    const auto ls = parsePropLines(bytes);
    println(L"  [ROM \u8BC6\u522B] \u6587\u4EF6\uFF1A" + p.wstring() +
            L"\uFF0C\u5927\u5C0F " + fmtSize(bytes.size()) +
            L"\uFF0C\u5C5E\u6027\u884C " + std::to_wstring(ls.size()));
    if (ls.empty()) return false;

    if (const PropEntry* e = propFind(ls, "ro.build.version.sdk")) {
        out.buildSdk = parseInt(e->val);
        println(L"  [ROM \u8BC6\u522B] \u547D\u4E2D " + acpToWide(e->raw));
    }
    if (const PropEntry* e = propFind(ls, "ro.build.version.release")) {
        out.release = acpToWide(e->val);
        println(L"  [ROM \u8BC6\u522B] \u547D\u4E2D " + acpToWide(e->raw));
    }

    const char* keys[] = {
        "ro.mi.os.version.name", "ro.mi.os.version.code",
        "ro.mi.os.version.incremental", "ro.build.version.incremental",
        "ro.miui.ui.version.name", "ro.miui.ui.version.code",
        "ro.miui.version.name" };
    bool sawHyper = false, sawMiui = false;
    for (const char* k : keys) {
        const PropEntry* e = propFind(ls, k);
        if (!e) continue;
        println(L"  [ROM \u8BC6\u522B] \u547D\u4E2D " + acpToWide(e->raw));
        const std::string key = lowerStr(e->key);
        const std::string val = lowerStr(e->val);
        const bool hyperKey = key.find("ro.mi.os.") != std::string::npos ||
                              val.find("hyperos") != std::string::npos ||
                              (val.rfind("os", 0) == 0 &&
                               key.find("incremental") != std::string::npos);
        const bool miuiKey  = key.find("ro.miui.") != std::string::npos ||
                              (val.rfind("v", 0) == 0 &&
                               key.find("incremental") != std::string::npos);
        if (hyperKey) {
            // version.name / incremental are mixed strings: take the FIRST
            // digit run explicitly. A pure-number version.code still works.
            const int m = firstNumberRun(e->val);
            if (m >= 1 && m <= 99 && !sawHyper) {
                println(L"  [ROM \u8BC6\u522B] \u4ECE " + acpToWide(e->key) +
                        L" \u63D0\u53D6\u9996\u4E2A\u6570\u5B57\u4E32\uFF1A" + std::to_wstring(m) +
                        L"\uFF08\u4E0D\u4F9D\u8D56 version.code \u515C\u5E95 / \u7B2C13\u6B65\u6B63\u5219\u8865\u6551\uFF09");
                sawHyper = true;
                out.flavor = RomFlavor::HyperOS;
                out.major = m;
                out.majorText = acpToWide(e->val);
                out.matchedLine = acpToWide(e->raw);
                out.file = p.wstring();
                out.source = L"ro.mi.os.version.name \u9996\u4E2A\u6570\u5B57\u4E32 / OS \u5F00\u5934\u7684 incremental\uFF08HyperOS \u4F18\u5148\uFF09";
            }
        } else if (miuiKey) {
            const int m = parseInt(e->val);
            if (!sawMiui) {
                sawMiui = true;
                if (out.flavor != RomFlavor::HyperOS) {
                    out.flavor = RomFlavor::MIUI;
                    out.major = (m > 0 && m <= 20) ? m : 0;
                    out.majorText = acpToWide(e->val);
                    out.matchedLine = acpToWide(e->raw);
                    out.file = p.wstring();
                    out.source = L"ro.miui.ui.version.* / V \u5F00\u5934\u7684 incremental\uFF08MIUI \u7248\u672C\u8868\uFF09";
                }
            }
        }
    }
    if (sawHyper && sawMiui) out.bothSeen = true;
    return sawHyper || sawMiui;
}

// Read system/system/build.prop FIRST, then the other prop files only if the
// primary file did not carry a ROM identifier. Every step is printed.
void readRomFlavor(const fs::path& proj) {
    println(L"  ------------------------------------------------------------");
    println(L"[ROM \u8BC6\u522B] \u6309 system/system/build.prop \u7684\u6587\u4EF6\u5185\u5BB9\u5224\u65AD HyperOS / MIUI \u4E0E\u5927\u7248\u672C");
    const std::vector<fs::path> cand = {
        proj / L"system/system/build.prop",       // primary (developer request)
        proj / L"system/build.prop",
        proj / L"system/mi_ext/etc/build.prop",   // moved by step 11
        proj / L"mi_ext/etc/build.prop",
        proj / L"product/etc/build.prop",         // step 6 pasted lines here
        proj / L"system_ext/etc/build.prop",
        proj / L"vendor/build.prop",
        proj / L"odm/build.prop" };
    std::error_code ec;
    for (const auto& p : cand) {
        if (!fs::exists(p, ec)) {
            println(L"  [ROM \u8BC6\u522B] \u8DF3\u8FC7\uFF08\u4E0D\u5B58\u5728\uFF09\uFF1A" + p.wstring());
            ec.clear();
            continue;
        }
        RomFlavorInfo one = g_rom;             // keep cross-file sdk/release
        if (romFlavorFromFile(p, one)) {
            g_rom = one;
            break;                             // primary / first hit wins
        }
        g_rom.buildSdk = one.buildSdk;         // still keep Android base info
        g_rom.release  = one.release;
    }
    if (g_rom.flavor == RomFlavor::MIUI) {
        g_rom.miuiSdk = miuiVersionToSdk(g_rom.majorText);
        if (g_rom.miuiSdk > 0)
            info(L"  [ROM \u8BC6\u522B] \u6309 MIUI \u7248\u672C\u8868\u67E5\u5F97 SDK / VNDK \u6863\u4F4D = " +
                 std::to_wstring(g_rom.miuiSdk) +
                 L"\uFF08\u503C\u4E0E VNDK \u76F8\u7B49\uFF1BMIUI 12.5 \u6309\u5B89\u535311\u3001MIUI 13 \u6309\u5B89\u535312 \u53D6\u4E3B\u6D41\u503C\uFF09");
        else
            warn(L"  [ROM \u8BC6\u522B] MIUI \u7248\u672C\u4E32 " + g_rom.majorText +
                 L" \u672A\u547D\u4E2D\u7248\u672C\u8868\uFF08\u53EF\u80FD\u662F\u7F16\u8BD1\u53F7\u800C\u975E\u5927\u7248\u672C\uFF09\uFF0C\u6863\u4F4D\u6539\u7531 adb / \u624B\u52A8\u8F93\u5165\u51B3\u5B9A");
    }
    println(L"  [ROM \u8BC6\u522B] \u5224\u5B9A\uFF1A" + romFlavorName(g_rom));
    println(L"  [ROM \u8BC6\u522B] \u4F9D\u636E\uFF1A" +
            (g_rom.matchedLine.empty() ? L"\u65E0\uFF08\u672A\u8BFB\u5230 ROM \u6807\u8BC6\uFF09"
                                       : g_rom.matchedLine) +
            L"\uFF1B\u6765\u6E90\u6587\u4EF6\uFF1A" +
            (g_rom.file.empty() ? L"\u65E0" : g_rom.file));
    if (g_rom.buildSdk > 0 || !g_rom.release.empty())
        println(L"  [ROM \u8BC6\u522B] \u540C\u6587\u4EF6\u8BFB\u5230\u5E95\u5C42 Android\uFF1ASDK = " +
                (g_rom.buildSdk > 0 ? std::to_wstring(g_rom.buildSdk) : L"\u672A\u77E5") +
                L"\uFF0Crelease = " +
                (g_rom.release.empty() ? L"\u672A\u77E5" : g_rom.release) +
                L"\uFF08\u539F\u6837\u8BFB\u53D6\uFF0C\u4E0D\u505A\u7248\u672C\u63A8\u65AD\uFF09");
    if (g_rom.bothSeen)
        warn(L"  [ROM \u8BC6\u522B] \u540C\u65F6\u8BFB\u5230 HyperOS \u4E0E MIUI \u6807\u8BC6\uFF1BHyperOS \u4F18\u5148\uFF08\u8FC7\u6E21\u5305\u5E38\u89C1\uFF09");
    if (g_rom.flavor == RomFlavor::HyperOS)
        info(L"  [ROM \u8BC6\u522B] \u7528\u9014\uFF1A\u7B2C13\u6B65\u7528\u5927\u7248\u672C OS" +
             std::to_wstring(g_rom.major) +
             L" \u5224\u65AD\u300C\u51FA\u5382\u5B89\u535315+ \u4E14 HyperOS>=2\u300D\u662F\u5426\u6539\u8D70 LLNDK");
    else if (g_rom.flavor == RomFlavor::MIUI)
        info(L"  [ROM \u8BC6\u522B] \u7528\u9014\uFF1AMIUI \u5305\u4E0D\u89E6\u53D1 HyperOS>=2 \u7684 LLNDK \u5206\u652F\uFF1B\u6309 VNDK \u6863\u4F4D\u68C0\u67E5\uFF08vndk26-29 \u4E0D\u8865\u6587\u4EF6\uFF09");
    else
        warn(L"  [ROM \u8BC6\u522B] \u672A\u80FD\u5224\u5B9A ROM \u7C7B\u578B\uFF1B\u7B2C13\u6B65\u5C06\u56DE\u9000\u5230\u539F\u6765\u7684\u5C5E\u6027\u67E5\u627E / \u624B\u52A8\u8F93\u5165");
    println(L"  ------------------------------------------------------------");
}

// Read-only auto resolution: env override -> adb factory SDK -> MIUI prop.
// NEVER asks the user (so step 16 can call it again after a resume).

// ---- MIUI source-package API floor ------------------------------------
// MIUI's first public build sat on Android 2.2 (API 8), so a MIUI source
// package can never legitimately declare an API < 8. A lower value means a
// wrong ROM, a broken build.prop, or a bogus manual tier: abort early.
// Only values actually read (>0) are checked; all-unknown stays a warning.
bool checkMiuiApiFloor(int srcSdk = 0, int srcMin = 0) {
    if (g_rom.flavor != RomFlavor::MIUI) return true;
    struct Ev { const wchar_t* name; int v; };
    const Ev ev[] = {
        {L"MIUI \u7248\u672C\u8868\u6863\u4F4D (miuiSdk)", g_rom.miuiSdk},
        {L"build.prop ro.build.version.sdk", g_rom.buildSdk},
        {L"MIUI \u6863\u4F4D / VNDK", g_target.isMiui ? g_target.sdk : 0},
        {L"\u6E90\u5305\u5168\u5206\u533A build.prop \u6700\u9AD8 SDK", srcSdk},
        {L"\u6E90\u5305\u5B9A\u7EA7\u6700\u4F4E API", srcMin},
    };
    int known = 0;
    for (const auto& e : ev) {
        if (e.v <= 0) continue;
        ++known;
        if (e.v < 8) {
            err(L"  [MIUI \u4E0B\u9650] \u5DF2\u7EC8\u6B62\uFF1A\u6E90\u5305\u8BC6\u522B\u4E3A " + romFlavorName(g_rom) +
                L"\uFF0C\u4F46 " + e.name + L" = " + std::to_wstring(e.v) +
                L" < 8\uFF08MIUI \u6700\u65E9\u57FA\u4E8E Android 2.2 / API 8\uFF0C\u6E90\u5305 API \u5FC5\u987B\u662F >=8 \u7684\u6574\u6570\uFF09\uFF1A" +
                L"\u8BF7\u786E\u8BA4\u6E90\u5305\u662F\u5426\u9009\u9519\u3001build.prop \u662F\u5426\u635F\u574F\u6216\u624B\u8F93\u6863\u4F4D\u662F\u5426\u5199\u9519\uFF1B\u672C\u6B21\u4E0D\u4FEE\u6539\u5DE5\u7A0B\u4EFB\u4F55\u6587\u4EF6");
            return false;
        }
    }
    if (known == 0)
        warn(L"  [MIUI \u4E0B\u9650] \u8BC6\u522B\u4E3A MIUI\uFF0C\u4F46\u8BFB\u4E0D\u5230\u4EFB\u4F55\u6E90\u5305 API\uFF08\u8981\u6C42\u4E3A >=8 \u7684\u6574\u6570\uFF09\uFF1A\u65E0\u6CD5\u81EA\u52A8\u6838\u9A8C\uFF0C\u8BF7\u624B\u5DE5\u786E\u8BA4\u6E90\u5305\u5B8C\u597D\uFF1B\u672C\u6B21\u4E0D\u7EC8\u6B62");
    else
        info(L"  [MIUI \u4E0B\u9650] \u901A\u8FC7\uFF1A\u5DF2\u8BFB\u5230 " + std::to_wstring(known) +
             L" \u4E2A\u6E90\u5305 API \u503C\uFF0C\u5747 >= 8 \u4E14\u4E3A\u6574\u6570");
    return true;
}

// Keep the console open when a gate aborts before the normal end-of-main
// pause (double-click on Windows would otherwise close immediately).
struct FatalPause {
    bool enabled = false, armed = false;
    void arm() { armed = true; }
    ~FatalPause() {
        if (!enabled || !armed) return;
        println(L"");
        print(L"\u6309\u56DE\u8F66\u952E\u9000\u51FA ... ");
        std::wstring dummy;
        std::getline(std::wcin, dummy);
    }
};

int resolveTargetSdkAuto(const fs::path& proj) {
    if (const char* e = std::getenv("HP_TARGET_SDK")) {
        const int v = parseInt(e);
        if (v > 0) { g_target.source = L"\u73AF\u5883\u53D8\u91CF HP_TARGET_SDK"; return v; }
    }
    const int first = parseInt(adbGetProp(L"ro.product.first_api_level"));
    if (first > 0) { g_target.source = L"adb ro.product.first_api_level"; return first; }
    const int cur = parseInt(adbGetProp(L"ro.build.version.sdk"));
    if (cur > 0)   { g_target.source = L"adb ro.build.version.sdk"; return cur; }
    // system/system/build.prop already classified the source ROM at startup.
    if (g_rom.flavor == RomFlavor::MIUI && g_rom.miuiSdk > 0) {
        g_target.isMiui = true;
        g_target.source = L"system/system/build.prop \u5224\u5B9A MIUI\uFF0C\u6309\u7248\u672C\u8868\uFF1A" +
                          g_rom.majorText;
        return g_rom.miuiSdk;
    }
    const std::string miui = findPropRegex(proj,
        R"(ro\.miui\.ui\.version\.name\s*=\s*([^\r\n#]+))");
    if (!miui.empty()) {
        const int v = miuiVersionToSdk(acpToWide(miui));
        if (v > 0) {
            g_target.isMiui = true;
            g_target.source = L"\u6E90\u5305 ro.miui.ui.version.name \u67E5 MIUI \u7248\u672C\u8868\uFF1A" +
                              acpToWide(miui);
            return v;
        }
    }
    const std::string inc = findPropRegex(proj,
        R"(ro\.build\.version\.incremental\s*=\s*V([0-9]+(?:\.[0-9]+)?)\.)");
    if (!inc.empty()) {
        const int v = miuiVersionToSdk(acpToWide(inc));
        if (v > 0) {
            g_target.isMiui = true;
            g_target.source = L"\u6E90\u5305 ro.build.version.incremental \u67E5 MIUI \u7248\u672C\u8868\uFF1AV" +
                              acpToWide(inc);
            return v;
        }
    }
    return 0;
}

inline void targetSdkSave(int sdk, const std::wstring& src) {
    std::ofstream f(kTargetFile, std::ios::binary | std::ios::trunc);
    if (!f) return;
    f << "sdk=" << sdk << "\n";
    f << "source=" << wideToUtf8(src) << "\n";
    f << "deviceFirstApi=" << g_target.deviceFirstApi << "\n";
    f << "deviceSource=" << wideToUtf8(g_target.deviceSource) << "\n";
}
inline int targetSdkLoad() {
    std::ifstream f(kTargetFile);
    if (!f) return 0;
    int ret = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("sdk=", 0) == 0) ret = parseInt(line.substr(4));
        else if (line.rfind("deviceFirstApi=", 0) == 0)
            g_target.deviceFirstApi = parseInt(line.substr(15));
        else if (line.rfind("deviceSource=", 0) == 0)
            g_target.deviceSource = utf8ToWide(line.substr(13));
    }
    return ret;
}

// ---------------------------------------------------------------- legacy arch
// SDK < 30 devices (partition table supplied by the user) come in four shapes:
//   1 onlyA / static   : physical  system, product            (no slot)
//   2 AB    / static   : physical  system_a, product_a        (slot needed)
//   3 onlyA / dynamic  : logical   system, product in super   (fastbootd)
//   4 AB    / dynamic  : logical   system_a, product_a in super (fastbootd)
// VAB (Xiaomi 11 etc.) is SDK>=30 -> zip / DSU path, not handled here.
// None of the four has system_ext; VAB does, but it never reaches this branch.
// findFastboot / fastbootCmd are defined just below this block.
ExecResult fastbootCmd(const std::wstring& exe, const std::wstring& args,
                       DWORD timeoutMs);

enum class LegacyArch {
    Unknown = 0, OnlyAStatic = 1, AbStatic = 2,
    OnlyADynamic = 3, AbDynamic = 4
};

struct LegacyArchInfo {
    LegacyArch arch = LegacyArch::Unknown;
    bool ab = false;
    bool dynamic = false;
    std::string slot;              // "_a" / "_b" / "" (A-only)
    std::wstring source;

    // ---- direct adb evidence (read BEFORE step 16, system mode) ----------
    int  firstApi = 0;             // ro.product.first_api_level
    std::wstring firstApiSource;
    std::string model;             // marketname / model / device / product
    std::string modelSeries;       // ONEPLUS7 / ONEPLUS8 / REALME_X50PRO / OTHER
    bool abSuspect = false;        // realme X50 Pro: AB status questionable
    std::vector<std::string> logicalParts;   // /dev/block/mapper/ contents
    bool superFound = false;       // super partition evidence
    std::string superEvidence;
    bool forceFastbootd = false;   // firstApi == 29 -> NEVER bootloader fastboot
    bool virtualAb = false;        // 5th layout: VAB (SDK>=30, zip/DSU route)
    std::string vabEvidence;
};
LegacyArchInfo g_arch;

const fs::path kArchFile = L"./.hp_arch";

std::wstring legacyArchName(LegacyArch a) {
    switch (a) {
        case LegacyArch::OnlyAStatic:  return L"1 onlyA \u9759\u6001\u5206\u533A\uFF08\u5982 \u5C0F\u7C733\uFF09\uFF1Asystem / product \u7269\u7406\u5206\u533A\uFF0C\u65E0\u69FD\u4F4D";
        case LegacyArch::AbStatic:    return L"2 AB \u9759\u6001\u5206\u533A\uFF08\u771F AB \u975E\u52A8\u6001\uFF0C\u5982\u4E00\u52A07\u7CFB\u5217\uFF09\uFF1Asystem_a / product_a \u7269\u7406\u5206\u533A\uFF0C\u9700\u69FD\u4F4D";
        case LegacyArch::OnlyADynamic:return L"3 onlyA \u52A8\u6001\u5206\u533A\uFF08\u5982 \u5C0F\u7C7310\uFF09\uFF1Asuper \u5185 system / product \u903B\u8F91\u5206\u533A\uFF0C\u9700 fastbootd";
        case LegacyArch::AbDynamic:   return L"4 AB \u52A8\u6001\u5206\u533A\uFF08\u771F AB \u52A8\u6001\uFF0C\u5982\u4E00\u52A08\u7CFB\u5217\uFF09\uFF1Asuper \u5185 system_a / product_a \u903B\u8F91\u5206\u533A\uFF0C\u9700 fastbootd + \u69FD\u4F4D";
        default:                      return L"\u672A\u77E5\u67B6\u6784";
    }
}

// OPPO / OnePlus / realme real-AB hint. Residue from the user's table:
// non-dynamic real AB is basically the OnePlus 7 series, dynamic real AB is
// the OnePlus 8 series. realme X50 Pro is left as "suspect" - we never force
// it to AB; the adb-measured ro.boot.slot_suffix is the authority.
std::string modelSeriesOf(const std::string& blob) {
    std::string t;
    for (char c : blob) t += (char)std::tolower((unsigned char)c);
    auto has = [&](const char* p) { return t.find(p) != std::string::npos; };
    if (has("oneplus 7") || has("oneplus7") || has("gm19") || has("hd19") ||
        has("guacamole") || has("hotdog"))
        return "ONEPLUS7";
    if (has("oneplus 8") || has("oneplus8") || has("in20") || has("kb20") ||
        has("instantnoodle") || has("kebab"))
        return "ONEPLUS8";
    if (has("realme x50 pro") || has("realme x50pro") ||
        has("realmex50pro") || has("rmx207"))
        return "REALME_X50PRO";
    return "OTHER";
}

std::wstring modelSeriesHint(const std::string& k) {
    if (k == "ONEPLUS7")
        return L"\u4E00\u52A07\u7CFB\u5217\uFF1A\u771F AB \u4E14\u975E\u52A8\u6001\uFF08\u9759\u6001\u7269\u7406\u5206\u533A\uFF09\uFF0Cbootloader fastboot \u5237 system_a / product_a";
    if (k == "ONEPLUS8")
        return L"\u4E00\u52A08\u7CFB\u5217\uFF1A\u771F AB \u4E14\u52A8\u6001\uFF08super \u903B\u8F91\u5206\u533A\uFF09\uFF0C\u51FA\u5382 API=29\uFF0C\u5FC5\u987B fastbootd \u5237 system_a / product_a";
    if (k == "REALME_X50PRO")
        return L"\u771F\u6211 X50 Pro\uFF1A\u662F\u5426\u771F AB \u5B58\u7591\uFF0C\u4E0D\u786C\u7F16\u7801\uFF1B\u6309 adb \u5B9E\u6D4B ro.boot.slot_suffix \u4E3A\u51C6";
    return L"\u975E\u4E00\u52A07/8\u7CFB\u5217\uFF1A\u5B8C\u5168\u6309 adb \u5B9E\u6D4B\u5C5E\u6027\u5224\u5B9A";
}

void legacyArchRecompute(LegacyArchInfo& a) {
    a.ab      = (a.arch == LegacyArch::AbStatic || a.arch == LegacyArch::AbDynamic);
    a.dynamic = (a.arch == LegacyArch::OnlyADynamic || a.arch == LegacyArch::AbDynamic);
    if (!a.ab) a.slot.clear();
    if (a.ab && a.slot.empty()) a.slot = "_a";   // conservative default
    // User rule: factory Android 10 (API 29) devices must be flashed in
    // fastbootd, never in bootloader fastboot - even if the adb-side guess
    // did not manage to prove the presence of super / logical partitions.
    a.forceFastbootd = (a.firstApi == 29);
}

inline void legacyArchSave() {
    std::ofstream f(kArchFile, std::ios::binary | std::ios::trunc);
    if (!f) return;
    std::string parts;
    for (const auto& p : g_arch.logicalParts) {
        if (!parts.empty()) parts += ",";
        parts += p;
    }
    f << "arch=" << (int)g_arch.arch << "\n"
      << "slot=" << g_arch.slot << "\n"
      << "source=" << wideToUtf8(g_arch.source) << "\n"
      << "firstApi=" << g_arch.firstApi << "\n"
      << "firstApiSource=" << wideToUtf8(g_arch.firstApiSource) << "\n"
      << "modelSeries=" << g_arch.modelSeries << "\n"
      << "abSuspect=" << (g_arch.abSuspect ? 1 : 0) << "\n"
      << "superFound=" << (g_arch.superFound ? 1 : 0) << "\n"
      << "logicalParts=" << parts << "\n"
      << "forceFastbootd=" << (g_arch.forceFastbootd ? 1 : 0) << "\n"
      << "virtualAb=" << (g_arch.virtualAb ? 1 : 0) << "\n"
      << "vabEvidence=" << g_arch.vabEvidence << "\n";
}
inline void legacyArchLoad() {
    std::ifstream f(kArchFile);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("arch=", 0) == 0)
            g_arch.arch = (LegacyArch)parseInt(line.substr(5));
        else if (line.rfind("slot=", 0) == 0) {
            g_arch.slot = line.substr(5);
            if (g_arch.slot.size() == 1)
                g_arch.slot = "_" + g_arch.slot;   // "a" -> "_a"
        } else if (line.rfind("source=", 0) == 0)
            g_arch.source = utf8ToWide(line.substr(7));
        else if (line.rfind("firstApi=", 0) == 0)
            g_arch.firstApi = parseInt(line.substr(9));
        else if (line.rfind("firstApiSource=", 0) == 0)
            g_arch.firstApiSource = utf8ToWide(line.substr(15));
        else if (line.rfind("modelSeries=", 0) == 0)
            g_arch.modelSeries = line.substr(12);
        else if (line.rfind("abSuspect=", 0) == 0)
            g_arch.abSuspect = (parseInt(line.substr(10)) == 1);
        else if (line.rfind("superFound=", 0) == 0)
            g_arch.superFound = (parseInt(line.substr(11)) == 1);
        else if (line.rfind("virtualAb=", 0) == 0)
            g_arch.virtualAb = (parseInt(line.substr(10)) == 1);
        else if (line.rfind("vabEvidence=", 0) == 0)
            g_arch.vabEvidence = line.substr(12);
        else if (line.rfind("logicalParts=", 0) == 0) {
            const std::string v = line.substr(13);
            g_arch.logicalParts.clear();
            std::string cur;
            for (char c : v) {
                if (c == ',') {
                    if (!cur.empty()) g_arch.logicalParts.push_back(cur);
                    cur.clear();
                } else cur += c;
            }
            if (!cur.empty()) g_arch.logicalParts.push_back(cur);
        }
    }
    legacyArchRecompute(g_arch);
}

bool strHasTrue(const std::string& v) {
    std::string t;
    for (char c : v) t += (char)std::tolower((unsigned char)c);
    return t.find("true") != std::string::npos || t == "yes" || t == "1";
}

std::vector<std::string> splitLsOutput(const std::string& out) {
    std::set<std::string> uniq;
    std::istringstream is(out);
    std::string line;
    while (std::getline(is, line)) {
        const std::string t = trimAscii(line);
        if (t.empty() || t.rfind("total", 0) == 0 || t[0] == '<') continue;
        std::istringstream ls(t);
        std::string tok;
        while (ls >> tok) {
            while (!tok.empty() && tok.back() == '/') tok.pop_back();
            if (!tok.empty()) uniq.insert(tok);
        }
    }
    return std::vector<std::string>(uniq.begin(), uniq.end());
}

std::vector<std::string> splitCommaList(const std::string& v) {
    std::vector<std::string> r;
    std::string cur;
    for (char c : v) {
        if (c == ',' || c == '|' || c == ' ' || c == '\t') {
            if (!cur.empty()) { r.push_back(cur); cur.clear(); }
        } else cur += c;
    }
    if (!cur.empty()) r.push_back(cur);
    return r;
}

// ------------------------------------------------- direct adb data analysis
// Reads and PRINTS everything: factory API, model series, slot suffix,
// dynamic-partition flags and the actual logical partition layout of super.
// Read-only, no root needed (getprop + ls /dev/block/mapper are world-readable).
void legacyArchReadAdb(LegacyArchInfo& a) {
    // Explicit overrides (useful when adb is unavailable or for testing).
    if (const char* e = std::getenv("HP_FIRST_API")) {
        const int v = parseInt(e);
        if (v > 0) {
            a.firstApi = v;
            a.firstApiSource = L"\u73AF\u5883\u53D8\u91CF HP_FIRST_API";
        }
    }
    if (const char* e = std::getenv("HP_MODEL_HINT")) {
        a.model = e;
        a.modelSeries = modelSeriesOf(a.model);
        a.abSuspect = (a.modelSeries == "REALME_X50PRO");
    }

    if (g_adb.ok) {
        if (a.firstApi == 0) {
            const int f = parseInt(adbGetProp(L"ro.product.first_api_level"));
            if (f > 0) {
                a.firstApi = f;
                a.firstApiSource = L"adb ro.product.first_api_level";
            } else {
                const int b = parseInt(adbGetProp(L"ro.board.api_level"));
                if (b >= 26) {
                    a.firstApi = b;
                    a.firstApiSource = L"adb ro.board.api_level \u515C\u5E95";
                }
            }
        }
        if (a.model.empty()) {
            const std::wstring keys[] = {
                L"ro.product.marketname", L"ro.product.model",
                L"ro.product.device", L"ro.build.product",
                L"ro.build.fingerprint" };
            for (const auto& k : keys) {
                const std::string v = trimAscii(adbGetProp(k));
                if (v.empty()) continue;
                if (a.model.find(v) == std::string::npos) {
                    if (!a.model.empty()) a.model += " / ";
                    a.model += v;
                }
            }
            a.modelSeries = modelSeriesOf(a.model);
            a.abSuspect = (a.modelSeries == "REALME_X50PRO");
        }
    }
    // Only trust the cached tier when it really came from first_api_level.
    // A MIUI table lookup or a manual VNDK value is NOT the factory API and
    // must never silently force fastbootd on a static device (e.g. OnePlus 7
    // with a tier-29 MIUI source package).
    if (a.firstApi == 0 && g_target.sdk > 0 &&
        g_target.source.find(L"first_api_level") != std::wstring::npos) {
        a.firstApi = g_target.sdk;
        a.firstApiSource = L"\u6863\u4F4D\u7F13\u5B58\uFF08\u6765\u6E90 adb ro.product.first_api_level\uFF09";
    }

    println(L"  [adb \u5B9E\u6D4B] \u51FA\u5382 API\uFF08first_api_level\uFF09= " +
            (a.firstApi > 0 ? std::to_wstring(a.firstApi) : L"\u672A\u77E5") +
            L"\uFF1B\u6765\u6E90\uFF1A" +
            (a.firstApiSource.empty() ? L"\u65E0" : a.firstApiSource));
    println(L"  [adb \u5B9E\u6D4B] \u673A\u578B\u5B57\u6BB5\uFF1A" +
            (a.model.empty() ? L"\uFF08\u672A\u8BFB\u5230\uFF09" : acpToWide(a.model)));
    println(L"  [adb \u5B9E\u6D4B] \u7CFB\u5217\u63D0\u793A\uFF1A" + modelSeriesHint(a.modelSeries));
    if (a.abSuspect)
        warn(L"  \u771F\u6211 X50 Pro \u662F\u5426\u4E3A\u771F AB \u5206\u533A\u5B58\u7591\uFF1A\u672C\u7A0B\u5E8F\u4E0D\u786C\u7F16\u7801\uFF0C\u6309 adb \u5B9E\u6D4B ro.boot.slot_suffix \u4E3A\u51C6\uFF1B\u82E5\u4F60\u786E\u8BA4\u662F\u771F AB\uFF0C\u53EF\u7528 HP_LEGACY_ARCH=2\uFF08\u9759\u6001\uFF09/4\uFF08\u52A8\u6001\uFF09\u4E0E HP_LEGACY_SLOT \u663E\u5F0F\u6307\u5B9A");

    std::string slotS, dyn, sup;
    if (g_adb.ok) {
        slotS = trimAscii(adbGetProp(L"ro.boot.slot_suffix"));
        dyn   = trimAscii(adbGetProp(L"ro.boot.dynamic_partitions"));
        sup   = trimAscii(adbGetProp(L"ro.boot.super"));
        println(L"  [adb \u5B9E\u6D4B] ro.boot.slot_suffix = " +
                (slotS.empty() ? L"\uFF08\u7A7A\uFF0CA-only\uFF09" : acpToWide(slotS)) +
                L"\uFF1Bro.boot.dynamic_partitions = " +
                (dyn.empty() ? L"\uFF08\u7A7A\uFF09" : acpToWide(dyn)) +
                L"\uFF1Bro.boot.super = " +
                (sup.empty() ? L"\uFF08\u7A7A\uFF09" : acpToWide(sup)));
    } else {
        warn(L"  [adb \u5B9E\u6D4B] adb \u672A\u5C31\u7EEA\uFF0C\u8DF3\u8FC7\u5C5E\u6027\u8BFB\u53D6\uFF1B\u67B6\u6784\u5224\u5B9A\u5C06\u4F9D\u8D56 fastboot getvar \u4E0E\u663E\u5F0F\u53C2\u6570");
    }

    // Dynamic-partition layout only exists on factory API >= 29 (Android 10,
    // where super was introduced). List the logical partitions from dm.
    if (a.firstApi >= 29) {
        std::vector<std::string> parts;
        if (const char* e = std::getenv("HP_ADB_MAPPER")) {
            parts = splitCommaList(e);
        } else if (g_adb.ok) {
            const auto ls = adbRaw(L"shell ls /dev/block/mapper/", 10000);
            parts = splitLsOutput(ls.out);
        }
        if (!parts.empty()) {
            a.logicalParts = parts;
            println(L"  [adb \u5B9E\u6D4B] \u51FA\u5382 API>=29\uFF0C\u52A8\u6001\u5206\u533A\u5212\u5206 /dev/block/mapper/\uFF08super \u903B\u8F91\u5206\u533A\uFF09\uFF1A");
            std::wstring one;
            for (size_t i = 0; i < parts.size(); ++i) {
                one += acpToWide(parts[i]);
                if (i + 1 < parts.size()) one += L", ";
                if (one.size() > 100 || i + 1 == parts.size()) {
                    println(L"      " + one);
                    one.clear();
                }
            }
        } else {
            println(L"  [adb \u5B9E\u6D4B] \u672A\u8BFB\u5230 /dev/block/mapper/ \u4E0B\u7684\u903B\u8F91\u5206\u533A\uFF08\u8BBE\u5907\u53EF\u80FD\u4ECD\u4E3A\u9759\u6001\u5206\u533A\uFF09");
        }
        std::string byName;
        if (g_adb.ok) {
            const auto bn = adbRaw(L"shell ls /dev/block/by-name/", 10000);
            byName = bn.out;
            for (const auto& t : splitLsOutput(byName))
                if (lowerAscii(acpToWide(t)).find(L"super") != std::wstring::npos)
                    a.superFound = true;
        }
        if (strHasTrue(dyn) || sup.find("super") != std::string::npos)
            a.superFound = true;
        if (a.superFound) {
            a.superEvidence = sup.empty() ? dyn : sup;
            println(L"  [adb \u5B9E\u6D4B] super \u5206\u533A\u8BC1\u636E\uFF1A" +
                    (a.superEvidence.empty() ? L"/dev/block/by-name/super \u5B58\u5728"
                                             : acpToWide(a.superEvidence)));
        } else {
            warn(L"  [adb \u5B9E\u6D4B] \u672A\u627E\u5230 super \u5206\u533A\u8BC1\u636E\uFF1B\u82E5\u51FA\u5382 API=29 \u4ECD\u6309\u89C4\u5219\u8FDB fastbootd\uFF0C\u5237\u5165\u62A5 partition not found \u65F6\u8BF7\u6838\u5BF9");
        }
    } else if (a.firstApi > 0) {
        println(L"  [adb \u5B9E\u6D4B] \u51FA\u5382 API<29\uFF1A\u6B64\u65F6\u5C1A\u65E0 super \u52A8\u6001\u5206\u533A\uFF0C\u4E0D\u8BFB\u53D6\u903B\u8F91\u5206\u533A\u5212\u5206");
    }

    legacyArchRecompute(a);
    if (a.forceFastbootd)
        info(L"  [\u89C4\u5219] \u51FA\u5382 API=29\uFF1A\u5237\u5165\u524D\u5F3A\u5236\u8FDB\u5165 fastbootd \u6A21\u5F0F\uFF0C\u4E0D\u8FDB\u5165 bootloader fastboot");
}

// 5th layout: Virtual A/B. It starts at factory API 30, so it never reaches
// the SDK<30 legacy fastboot branch - but the developer still needs to SEE it.
// Evidence: ro.virtual_ab.enabled / vendor_boot_a|b / system_ext_a|b in
// /dev/block/by-name (or dm mapper), plus an explicit HP_VAB=1 override.
void detectVirtualAb() {
    std::vector<std::string> ev;
    if (const char* e = std::getenv("HP_VAB")) {
        if (parseInt(e) == 1) ev.push_back("HP_VAB=1");
    }
    if (g_adb.ok) {
        const std::wstring keys[] = {
            L"ro.virtual_ab.enabled", L"ro.boot.virtual_ab.enabled",
            L"ro.boot.vab", L"ro.virtual_ab.retrofit" };
        for (const auto& k : keys) {
            const std::string v = trimAscii(adbGetProp(k));
            if (!v.empty() && (strHasTrue(v) || v == "true"))
                ev.push_back(wideToUtf8(k) + "=" + v);
        }
        const auto bn = adbRaw(L"shell ls /dev/block/by-name/", 10000);
        for (const auto& t : splitLsOutput(bn.out)) {
            const std::string lo = lowerStr(t);
            if (lo.find("vendor_boot_a") != std::string::npos ||
                lo.find("vendor_boot_b") != std::string::npos ||
                lo.find("system_ext_a") != std::string::npos ||
                lo.find("system_ext_b") != std::string::npos ||
                lo.find("vbmeta_system_a") != std::string::npos)
                ev.push_back("/dev/block/by-name/" + t);
        }
        const auto mp = adbRaw(L"shell ls /dev/block/mapper/", 10000);
        for (const auto& t : splitLsOutput(mp.out)) {
            const std::string lo = lowerStr(t);
            if (lo.find("vendor_boot_a") != std::string::npos ||
                lo.find("system_ext_a") != std::string::npos)
                ev.push_back("/dev/block/mapper/" + t);
        }
    }
    std::string joined;
    for (const auto& x : ev) {
        if (!joined.empty()) joined += ", ";
        joined += x;
    }
    if (ev.empty() && g_arch.virtualAb) {
        joined = "cached ./.hp_arch VAB verdict";
        ev.push_back(joined);
    }
    g_arch.virtualAb = !ev.empty();
    g_arch.vabEvidence = joined;
    println(L"  [VAB \u8BC6\u522B] \u68C0\u6D4B\u865A\u62DF A/B\uFF08\u7B2C 5 \u578B\uFF09\uFF1Aro.virtual_ab.enabled / vendor_boot_a,b / system_ext_a,b");
    if (g_arch.virtualAb) {
        for (const auto& x : ev)
            println(L"  [VAB \u8BC6\u522B] \u8BC1\u636E\uFF1A" + acpToWide(x));
        info(L"  [VAB \u8BC6\u522B] \u5224\u5B9A\uFF1A\u8FD9\u53F0\u662F VAB\uFF08\u865A\u62DF A/B\uFF0C\u7B2C 5 \u578B\uFF09\uFF1B\u51FA\u5382 API>=30\uFF0C\u8D70 zip / DSU \u5206\u652F\uFF0C\u4E0D\u8FDB\u5165 SDK<30 \u56DB\u7C7B legacy fastboot");
        const int gate = g_target.deviceFirstApi;
        if (gate > 0 && gate < 30)
            warn(L"  [VAB \u8BC6\u522B] \u51B2\u7A81\uFF1AVAB \u7279\u5F81\u4E0E\u663E\u5F0F\u51FA\u5382 API<30 \u540C\u65F6\u5B58\u5728\uFF0C\u8BF7\u6838\u5BF9 HP_DEVICE_FIRST_API / adb \u8BFB\u6570");
    } else {
        info(L"  [VAB \u8BC6\u522B] \u672A\u53D1\u73B0 VAB \u7279\u5F81\uFF08\u4E0D\u662F VAB\uFF1B\u82E5\u76EE\u6807\u673A\u662F SDK<30\uFF0C\u8D70\u56DB\u7C7B legacy \u5224\u5B9A\uFF09");
    }
}

// Read-only detection done BEFORE step 16 (adb props are available in system
// mode). Never asks the user here, so stdin order of other steps is unchanged.
void legacyArchDetectAdb() {
    int overrideArch = 0;
    if (const char* e = std::getenv("HP_LEGACY_ARCH")) {
        const int v = parseInt(e);
        if (v >= 1 && v <= 4) overrideArch = v;
    }
    // Always read and print the adb evidence, even under an explicit override:
    // factory API 29 / logical partition layout still drives fastbootd.
    legacyArchReadAdb(g_arch);

    if (overrideArch) {
        g_arch.arch = (LegacyArch)overrideArch;
        g_arch.source = L"\u73AF\u5883\u53D8\u91CF HP_LEGACY_ARCH";
        if (const char* sl = std::getenv("HP_LEGACY_SLOT")) {
            std::string x = sl;
            if (x == "a" || x == "A" || x == "_a") g_arch.slot = "_a";
            else if (x == "b" || x == "B" || x == "_b") g_arch.slot = "_b";
        }
        legacyArchRecompute(g_arch);
        return;
    }
    if (!g_adb.ok) return;
    const std::string slotS = trimAscii(adbGetProp(L"ro.boot.slot_suffix"));
    const std::string dyn   = trimAscii(adbGetProp(L"ro.boot.dynamic_partitions"));
    const std::string dyn2  = trimAscii(adbGetProp(L"ro.boot.super"));
    const bool ab = (slotS == "_a" || slotS == "_b" || slotS == "a" || slotS == "b");
    bool dynamic = strHasTrue(dyn) || strHasTrue(dyn2) || g_arch.superFound;
    // Series cross-check: OnePlus 8 is the dynamic real AB, OnePlus 7 the
    // static real AB. Only used as a hint when adb flags are silent.
    if (g_arch.modelSeries == "ONEPLUS8" && ab) dynamic = true;
    if (g_arch.modelSeries == "ONEPLUS7") dynamic = false;
    if (ab || dynamic || !slotS.empty()) {
        g_arch.arch = ab ? (dynamic ? LegacyArch::AbDynamic : LegacyArch::AbStatic)
                         : (dynamic ? LegacyArch::OnlyADynamic : LegacyArch::OnlyAStatic);
        g_arch.slot = (slotS == "a" || slotS == "b") ? "_" + slotS : slotS;
        g_arch.source = L"adb ro.boot.slot_suffix / ro.boot.dynamic_partitions / /dev/block/mapper";
        legacyArchRecompute(g_arch);
    }
    if (g_arch.modelSeries == "ONEPLUS7" && g_arch.arch == LegacyArch::AbStatic)
        info(L"  [\u4EA4\u53C9\u6821\u9A8C] \u4E00\u52A07\u7CFB\u5217\u4E0E\u300C\u771F AB \u975E\u52A8\u6001\u300D\u4E00\u81F4");
    else if (g_arch.modelSeries == "ONEPLUS8" && g_arch.arch == LegacyArch::AbDynamic)
        info(L"  [\u4EA4\u53C9\u6821\u9A8C] \u4E00\u52A08\u7CFB\u5217\u4E0E\u300C\u771F AB \u52A8\u6001\uFF08super\uFF09\u300D\u4E00\u81F4");
    else if (g_arch.modelSeries == "ONEPLUS7" || g_arch.modelSeries == "ONEPLUS8")
        warn(L"  [\u4EA4\u53C9\u6821\u9A8C] \u673A\u578B\u7CFB\u5217\u4E0E adb \u5C5E\u6027\u5224\u5B9A\u4E0D\u4E00\u81F4\uFF0C\u4EE5 adb \u5B9E\u6D4B\u4E3A\u51C6\uFF1B\u5FC5\u8981\u65F6\u7528 HP_LEGACY_ARCH \u8986\u76D6");
}

// Fastboot getvar re-check, done right before flashing (device is now in
// bootloader / fastbootd). Overrides the adb-side guess when it speaks.
std::string getvarValue(const std::string& out, const std::string& key) {
    std::istringstream is(out);
    std::string line;
    while (std::getline(is, line)) {
        const std::string t = trimAscii(line);
        if (t.rfind(key + ":", 0) == 0)
            return trimAscii(t.substr(key.size() + 1));
    }
    return "";
}

void legacyArchDetectFastboot(const std::wstring& fb, LegacyArchInfo& a) {
    const std::string sc = fastbootCmd(fb, L"getvar slot-count", 30000).out;
    const std::string cs = fastbootCmd(fb, L"getvar current-slot", 30000).out;
    const std::string lg = fastbootCmd(fb, L"getvar is-logical:system", 30000).out;
    const std::string lgA= fastbootCmd(fb, L"getvar is-logical:system_a", 30000).out;
    const std::string sp = fastbootCmd(fb, L"getvar super-partition-name", 30000).out;

    const std::string slotCount = getvarValue(sc, "slot-count");
    const std::string curSlot   = getvarValue(cs, "current-slot");
    const std::string logical   = getvarValue(lg, "is-logical:system");
    const std::string logicalA  = getvarValue(lgA, "is-logical:system_a");
    const std::string superName = getvarValue(sp, "super-partition-name");

    bool spoke = false;
    bool ab = a.ab, dynamic = a.dynamic;
    std::string slot = a.slot;
    if (slotCount == "2" || slotCount == "1") {
        ab = (slotCount == "2"); spoke = true;
    }
    if (curSlot == "a" || curSlot == "b") {
        slot = "_" + curSlot; ab = true; spoke = true;
    } else if (curSlot == "_a" || curSlot == "_b") {
        slot = curSlot; ab = true; spoke = true;
    }
    if (strHasTrue(logical) || strHasTrue(logicalA)) { dynamic = true; spoke = true; }
    if (superName == "super") { dynamic = true; spoke = true; }
    if (spoke) {
        a.arch = ab ? (dynamic ? LegacyArch::AbDynamic : LegacyArch::AbStatic)
                    : (dynamic ? LegacyArch::OnlyADynamic : LegacyArch::OnlyAStatic);
        a.slot = slot;
        a.source = L"fastboot getvar slot-count / current-slot / is-logical / super-partition-name";
        legacyArchRecompute(a);
    }
}

// Last resort: let the user pick one of the four rows from the table.
void legacyArchAsk(LegacyArchInfo& a) {
    println(L"  [\u67B6\u6784] \u65E0\u6CD5\u81EA\u52A8\u5224\u5B9A\u5206\u533A\u5E03\u5C40\uFF0C\u8BF7\u6309\u673A\u578B\u5BF9\u7167\u4E0B\u8868\u9009\u62E9\uFF1A");
    for (int i = 1; i <= 4; ++i)
        println(L"    [" + std::to_wstring(i) + L"] " + legacyArchName((LegacyArch)i));
    const std::wstring ans = readLine(
        L"  \u8BF7\u8F93\u5165 1-4\uFF08\u56DE\u8F66=1 onlyA \u9759\u6001\uFF09\uFF1A");
    const int v = parseInt(wideToUtf8(sanitizeCode(ans)));
    a.arch = (v >= 1 && v <= 4) ? (LegacyArch)v : LegacyArch::OnlyAStatic;
    a.source = L"\u7528\u6237\u6309\u5206\u533A\u5E03\u5C40\u8868\u9009\u62E9";
    legacyArchRecompute(a);
    if (a.ab) {
        const std::wstring sl = readLine(
            L"  \u68C0\u6D4B\u5230 AB \u69FD\u4F4D\uFF0C\u8BF7\u8F93\u5165\u5F53\u524D\u69FD\u4F4D a / b\uFF08\u56DE\u8F66 = a\uFF09\uFF1A");
        const std::string q = wideToUtf8(sanitizeCode(sl));
        if (!q.empty() && (q[0] == 'b' || q[0] == 'B')) a.slot = "_b";
        else a.slot = "_a";
    }
}

// ---------------------------------------------------------------- merge
// SDK<30: system_ext does not exist on these devices. Merge its contents
// into system/system BEFORE DNA repacks, then move the top-level folder out
// of the project so DNA only sees 4 partition folders -> 4 output images.
bool prepareLegacySystemExt(const fs::path& proj) {
    const fs::path se  = proj / L"system_ext";
    const fs::path dst = proj / L"system/system";
    const fs::path bak = proj.parent_path() /
        (L"_legacy_" + proj.filename().wstring() + L"_system_ext");
    std::error_code ec;
    if (!fs::exists(se, ec)) {
        if (fs::exists(bak, ec))
            info(L"\u7B2C16\u6B65\u524D\u9884\u68C0\uFF1A\u4E0A\u6B21\u5DF2\u5B8C\u6210 system_ext -> system/system \u5408\u5E76\uFF08\u5907\u4EFD\u5728 " +
                 bak.wstring() + L"\uFF09\uFF0C\u672C\u6B21\u8DF3\u8FC7\uFF0C\u4E0D\u91CD\u590D\u5408\u5E76");
        else
            warn(L"\u7B2C16\u6B65\u524D\u9884\u68C0\uFF1A\u5DE5\u7A0B\u5185\u672A\u53D1\u73B0 system_ext \u76EE\u5F55\uFF0C\u8DF3\u8FC7\u5408\u5E76\uFF08DNA \u53EF\u80FD\u672A\u89E3\u51FA\u8BE5\u5206\u533A\uFF09");
        return true;
    }
    size_t added = 0, replaced = 0;
    info(L"\u7B2C16\u6B65\u524D\u9884\u68C0\uFF1ASDK<30 \u56DB\u7C7B\u5206\u533A\u5E03\u5C40\u5747\u65E0 system_ext\uFF0C\u5F00\u59CB\u5408\u5E76 " +
         se.wstring() + L" -> " + dst.wstring());
    mergeDir(se, dst, added, replaced);
    info(L"\u5408\u5E76\u5B8C\u6210\uFF1A\u65B0\u589E " + std::to_wstring(added) +
         L", replaced " + std::to_wstring(replaced) +
         L" \u4E2A\u6587\u4EF6\uFF1B\u5305\u542B apex / etc / app \u7B49\u5168\u90E8\u5B50\u76EE\u5F55");

    if (fs::exists(bak, ec)) fs::remove_all(bak, ec);
    ec.clear();
    fs::rename(se, bak, ec);
    if (ec) {
        warn(L"\u79FB\u52A8\u5230\u5DE5\u7A0B\u5916\u5907\u4EFD\u5931\u8D25\uFF0C\u6539\u4E3A\u5220\u9664\u5DE5\u7A0B\u5185 system_ext \u76EE\u5F55\uFF08\u5185\u5BB9\u5DF2\u5408\u5E76\uFF09\uFF1A" +
             utf8ToWide(ec.message()));
        ec.clear();
        fs::remove_all(se, ec);
    } else {
        info(L"\u5DF2\u628A\u9876\u5C42 system_ext \u79FB\u51FA\u5DE5\u7A0B\u76EE\u5F55 -> " + bak.wstring() +
             L"\uFF0CDNA \u5C06\u53EA\u6253\u5305 4 \u4E2A\u955C\u50CF\uFF1Asystem / vendor / product / odm");
    }
    return true;
}

// ---------------------------------------------------------------- fastboot
std::wstring findFastboot() {
    for (const auto& c : {std::wstring(L"./tools/platform-tools/fastboot.exe"),
                          std::wstring(L"./tools/fastboot.exe"),
                          std::wstring(L"./fastboot.exe")}) {
        std::error_code ec;
        if (fs::exists(c, ec)) return fs::absolute(c, ec).lexically_normal().wstring();
    }
    return L"fastboot.exe";          // PATH fallback
}

ExecResult fastbootCmd(const std::wstring& exe, const std::wstring& args,
                       DWORD timeoutMs = 120000) {
    std::error_code ec;
    const bool found = fs::exists(exe, ec);
    const std::wstring app = found ? exe : std::wstring();
    const std::wstring cwd = found
        ? fs::path(exe).parent_path().wstring() : std::wstring();
    return execCapture(app, L"\"" + exe + L"\" " + args, timeoutMs, cwd);
}

// After "fastboot reboot fastboot" the device needs a few seconds to come
// back. Poll "fastboot devices" (default 2s x 15 = 30s) before re-checking
// is-logical, otherwise a transient empty device list produces a misleading
// "still no logical partitions" warning.
bool waitFastbootReonline(const std::wstring& fb) {
    auto envMs = [](const char* name, DWORD def) -> DWORD {
        if (const char* e = std::getenv(name)) {
            const int v = parseInt(e);
            if (v > 0) return (DWORD)v;
        }
        return def;
    };
    const DWORD stepMs  = envMs("HP_FB_POLL_MS", 2000);
    const DWORD totalMs = envMs("HP_FB_POLL_TOTAL_MS", 30000);
    const int tries = (int)(totalMs / (stepMs ? stepMs : 1));
    if (tries < 1) return false;
    for (int i = 1; i <= tries; ++i) {
        const auto d = fastbootCmd(fb, L"devices", 30000);
        std::string serial;
        std::istringstream is(d.out);
        std::string line;
        while (std::getline(is, line)) {
            const std::string t = trimAscii(line);
            if (t.empty() || t[0] == '*' || t.rfind("List of", 0) == 0) continue;
            std::istringstream ls(t);
            std::string x;
            ls >> x;
            if (!x.empty() && x != "?") { serial = x; break; }
        }
        if (!serial.empty()) {
            info(L"  [fastbootd] \u8BBE\u5907\u5DF2\u91CD\u65B0\u4E0A\u7EBF\uFF1A" + acpToWide(serial) +
                 L"\uFF08\u7B2C " + std::to_wstring(i) + L" \u6B21\u8F6E\u8BE2\uFF0C\u7EA6 " +
                 std::to_wstring((long long)i * stepMs) + L" ms\uFF09");
            return true;
        }
        println(L"  [fastbootd] \u7B49\u5F85\u8BBE\u5907\u91CD\u65B0\u4E0A\u7EBF\uFF1A\u7B2C " + std::to_wstring(i) +
                L" / " + std::to_wstring(tries) + L" \u6B21\uFF0C\u6BCF " +
                std::to_wstring((long long)stepMs) + L" ms\uFF0C\u6700\u591A " +
                std::to_wstring((long long)totalMs) + L" ms");
        if (i < tries) std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
    }
    warn(L"  [fastbootd] \u8D85\u8FC7\u8F6E\u8BE2\u4E0A\u9650\u8BBE\u5907\u4ECD\u672A\u91CD\u65B0\u4E0A\u7EBF\uFF1B\u4E0B\u9762\u7684\u590D\u6838\u53EF\u80FD\u53EA\u662F\u542F\u52A8\u5EF6\u8FDF\uFF0C\u8BF7\u5148\u6838\u5BF9 fastbootd \u662F\u5426\u771F\u7684\u8FDB\u5165");
    return false;
}

std::wstring partitionOf(const fs::path& img) {
    std::wstring n = img.filename().wstring();
    const std::wstring low = lowerAscii(n);
    if (low.size() > 4 && low.substr(low.size() - 4) == L".img")
        n = n.substr(0, n.size() - 4);
    return n;
}

// Android 10 (SDK 29) and below: DSU is not usable, so flash the repacked
// images over fastboot instead of building a zip. Returns false only on a
// real error; the user declining the flash is a normal successful outcome.
bool offerFastbootFlash(const std::vector<fs::path>& flashItems,
                        LegacyArchInfo arch) {
    println(L"  ------------------------------------------------------------");
    info(L"\u76EE\u6807 SDK <= 29\uFF08\u5B89\u535310\u53CA\u4EE5\u4E0B\uFF09\uFF1A\u4E0D\u6253\u5305 zip\uFF0CDSU Sideloader \u5728\u8FD9\u4E9B\u8BBE\u5907\u4E0A\u4E0D\u53EF\u7528");
    info(L"\u6539\u4E3A fastboot \u5237\u5165\u6D4B\u8BD5\uFF1B\u7B2C 17 / 18 \u6B65\uFF08\u63A8\u9001 DSU \u5B89\u88C5\u5305\u4E0E DSU \u6307\u5F15\uFF09\u5C06\u8DF3\u8FC7");
    println(L"  SDK<30 \u7684\u56DB\u7C7B\u5206\u533A\u5E03\u5C40\uFF08\u90FD\u65E0 system_ext\uFF0C\u5DF2\u5408\u5E76\u8FDB system/system\uFF09\uFF1A");
    for (int i = 1; i <= 4; ++i)
        println(L"    [" + std::to_wstring(i) + L"] " + legacyArchName((LegacyArch)i));

    const std::wstring fb = findFastboot();
    info(L"fastboot \u53EF\u6267\u884C\u6587\u4EF6\uFF1A" + fb);

    // Slot / dynamic-partition check MUST happen before any flash command.
    // The pre-step-16 adb guess is re-checked with the device in bootloader.
    legacyArchDetectFastboot(fb, arch);
    if (arch.arch == LegacyArch::Unknown) legacyArchAsk(arch);
    if (arch.ab && arch.slot.empty()) {
        const std::wstring sl = readLine(
            L"  AB \u8BBE\u5907\uFF1A\u8BF7\u8F93\u5165\u5F53\u524D\u69FD\u4F4D a / b\uFF08\u56DE\u8F66 = a\uFF09\uFF1A");
        const std::string q = wideToUtf8(sanitizeCode(sl));
        arch.slot = (!q.empty() && (q[0] == 'b' || q[0] == 'B')) ? "_b" : "_a";
    }
    println(L"  ------------------------------------------------------------");
    info(L"  \u5206\u533A\u5E03\u5C40\u5224\u5B9A\uFF1A" + legacyArchName(arch.arch));
    info(L"  \u5224\u5B9A\u6765\u6E90\uFF1A" + arch.source);
    info(L"  \u5F53\u524D\u69FD\u4F4D\uFF1A" +
         (arch.ab ? acpToWide(arch.slot) : L"\u65E0\uFF08A-only\uFF0C\u5206\u533A\u540D\u4E0D\u5E26\u540E\u7F00\uFF09"));
    // Direct adb evidence, repeated here so it is on screen at flash time.
    const bool needFastbootd = arch.forceFastbootd || arch.dynamic;
    println(L"  [adb \u5B9E\u6D4B\u6C47\u603B] \u51FA\u5382 API = " +
            (arch.firstApi > 0 ? std::to_wstring(arch.firstApi) : L"\u672A\u77E5") +
            L"\uFF1B\u673A\u578B\u7CFB\u5217 = " +
            acpToWide(arch.modelSeries.empty() ? "OTHER" : arch.modelSeries) +
            L"\uFF1Bsuper \u903B\u8F91\u5206\u533A = " +
            std::to_wstring(arch.logicalParts.size()) + L" \u9879");
    if (!arch.logicalParts.empty()) {
        std::wstring one;
        for (size_t i = 0; i < arch.logicalParts.size(); ++i) {
            one += acpToWide(arch.logicalParts[i]);
            if (i + 1 < arch.logicalParts.size()) one += L", ";
            if (one.size() > 100 || i + 1 == arch.logicalParts.size()) {
                println(L"      " + one);
                one.clear();
            }
        }
    }
    if (arch.forceFastbootd)
        warn(L"  \u51FA\u5382 API=29\uFF1A\u5F3A\u5236\u8FDB\u5165 fastbootd \u6A21\u5F0F\u5237\u5165\uFF0C\u4E0D\u8FDB\u5165 bootloader fastboot\uFF08\u7528\u6237\u89C4\u5219\uFF09");
    if (arch.dynamic)
        warn(L"  \u52A8\u6001\u5206\u533A\uFF08super\uFF09\uFF1Asystem / product \u662F\u903B\u8F91\u5206\u533A\uFF0C\u5FC5\u987B\u5728 fastbootd \u91CC\u5237\uFF1Bbootloader \u6A21\u5F0F\u7684 fastboot \u4F1A\u62A5 partition not found");
    else if (!arch.forceFastbootd)
        info(L"  \u9759\u6001\u5206\u533A\uFF1A\u5728 bootloader fastboot \u6A21\u5F0F\u5237\u7269\u7406\u5206\u533A\u5373\u53EF");
    info(L"  odm / vendor \u4E0D\u5237\u5165\uFF1A\u4FDD\u7559\u539F\u673A\u9A71\u52A8\u5206\u533A\uFF0C\u53EA\u5237 system / product");
    if (arch.virtualAb)
        warn(L"  \u68C0\u6D4B\u5230 VAB\uFF08\u865A\u62DF A/B\uFF09\u7279\u5F81\u5374\u8FDB\u5165 legacy fastboot \u5206\u652F\uFF1AVAB \u51FA\u5382 API>=30\uFF0C\u5E94\u8D70 zip / DSU\uFF1B\u8BF7\u6838\u5BF9\u76EE\u6807\u673A\u51FA\u5382 API \u4E0E HP_DEVICE_FIRST_API");

    auto partName = [&](const fs::path& p) {
        return partitionOf(p) +
               (arch.ab ? acpToWide(arch.slot) : std::wstring());
    };

    println(L"  \u5F85\u5237\u5165\u955C\u50CF\uFF08\u53EA 2 \u4E2A\uFF1Asystem / product\uFF1Bvendor / odm \u8DF3\u8FC7\uFF09\uFF1A");
    for (const auto& p : flashItems)
        println(L"    + " + p.wstring() + L"  -> " + partName(p) +
                L" \u5206\u533A  " + fmtSize(fs::file_size(p)));
    if (flashItems.empty()) {
        err(L"\u6CA1\u6709\u53EF\u5237\u5165\u7684\u975E\u7A7A\u955C\u50CF\uFF0C\u7EC8\u6B62");
        return false;
    }
    for (const auto& p : flashItems) {
        std::error_code e;
        const auto sz = fs::file_size(p, e);
        if (e || sz == 0) {
            err(L"\u5F85\u5237\u5165\u955C\u50CF\u4E3A\u7A7A\u6216\u4E0D\u53EF\u8BFB\uFF08DNA \u53EF\u80FD\u5C1A\u672A\u5199\u5B8C\uFF09\uFF1A" + p.wstring());
            return false;
        }
    }
    warn(L"\u5237\u673A\u98CE\u9669\uFF1A\u8BF7\u786E\u8BA4\u955C\u50CF\u4E0E\u673A\u578B\u5339\u914D\u3001BL \u5DF2\u89E3\u9501\u3001\u5DF2\u5907\u4EFD\u3001\u7535\u91CF\u5145\u8DB3\uFF1B\u5237\u9519\u5206\u533A\u6216\u5237\u9519\u69FD\u4F4D\u53EF\u80FD\u53D8\u7816");
    const std::wstring a = readLine(
        L"\u662F\u5426\u7528 fastboot \u5237\u5165\u4EE5\u4E0A\u955C\u50CF\u6D4B\u8BD5\uFF1F\uFF08\u56DE\u8F66 / y = \u662F\uFF0Cn = \u7A0D\u540E\u81EA\u5DF1\u5237\uFF09\uFF1A");
    const std::string sa = wideToUtf8(a);
    if (!sa.empty() && (sa[0] == 'n' || sa[0] == 'N')) {
        info(L"\u5DF2\u8DF3\u8FC7\u81EA\u52A8\u5237\u5165\uFF1B\u4E0B\u9762\u662F\u624B\u52A8\u547D\u4EE4\uFF0C\u8BF7\u5728\u6B63\u786E\u7684 fastboot \u6A21\u5F0F\u81EA\u884C\u6267\u884C\uFF1A");
        if (needFastbootd)
            println(L"    fastboot reboot fastboot    # \u51FA\u5382API=29 / \u52A8\u6001\u5206\u533A\uFF1A\u5148\u8FDB fastbootd\uFF0C\u975E bootloader fastboot");
        for (const auto& p : flashItems)
            println(L"    fastboot flash " + partName(p) + L" " +
                    toolLocalPath(p));
        println(L"    \u5168\u90E8\u5B8C\u6210\u540E\uFF1Afastboot reboot");
        return true;
    }

    println(std::wstring(L"  \u8BF7\u5148\u8BA9\u624B\u673A\u8FDB\u5165 ") +
            (needFastbootd ? L"fastbootd" : L"bootloader / fastboot") +
            L" \u6A21\u5F0F\u5E76\u8FDE\u63A5\u7535\u8111\uFF08adb reboot bootloader \u6216 \u97F3\u91CF\u4E0B+\u7535\u6E90\uFF09");

    const auto dev = fastbootCmd(fb, L"devices", 30000);
    bool hasDev = false;
    {
        std::istringstream is(dev.out);
        std::string line;
        while (std::getline(is, line)) {
            const std::string t = trimAscii(line);
            if (t.empty() || t[0] == '*' || t.rfind("List of", 0) == 0) continue;
            std::istringstream ls(t);
            std::string serial;
            ls >> serial;
            if (!serial.empty() && serial != "?") { hasDev = true; break; }
        }
    }
    if (dev.timedOut) warn(L"fastboot devices \u8D85\u65F6\uFF0C\u4ECD\u5C1D\u8BD5\u6309\u7528\u6237\u786E\u8BA4\u7EE7\u7EED");
    if (!hasDev) {
        warn(L"fastboot devices \u672A\u68C0\u6D4B\u5230\u8BBE\u5907");
        if (!dev.out.empty()) println(acpToWide(dev.out));
        readLine(L"\u8BF7\u8FDB\u5165 fastboot \u6A21\u5F0F\u540E\u6309\u56DE\u8F66\u91CD\u8BD5\u68C0\u6D4B\uFF08\u6216\u76F4\u63A5\u56DE\u8F66\u7EE7\u7EED\u5C1D\u8BD5\u5237\u5165\uFF09\uFF1A");
        const auto dev2 = fastbootCmd(fb, L"devices", 30000);
        {
            std::istringstream is(dev2.out);
            std::string line;
            while (std::getline(is, line)) {
                const std::string t = trimAscii(line);
                if (t.empty() || t[0] == '*') continue;
                std::istringstream ls(t);
                std::string serial;
                ls >> serial;
                if (!serial.empty() && serial != "?") { hasDev = true; break; }
            }
        }
        if (!hasDev) {
            warn(L"\u4ECD\u672A\u68C0\u6D4B\u5230 fastboot \u8BBE\u5907\uFF1B\u4E0B\u9762\u7684\u5237\u5165\u547D\u4EE4\u53EF\u80FD\u5931\u8D25\uFF0C\u8BF7\u6838\u5BF9\u8FDE\u63A5");
            if (!dev2.out.empty()) println(acpToWide(dev2.out));
        } else {
            info(L"\u5DF2\u68C0\u6D4B\u5230 fastboot \u8BBE\u5907");
        }
    } else {
        info(L"\u5DF2\u68C0\u6D4B\u5230 fastboot \u8BBE\u5907");
    }

    // factory API 29 (Android 10) OR dynamic partitions: super logical names
    // only exist in fastbootd. Enter it AUTOMATICALLY before the first flash
    // command - never in bootloader fastboot, and never ask the user to type f.
    if (needFastbootd) {
        println(L"  [fastbootd] \u51FA\u5382 API=29 / \u52A8\u6001\u5206\u533A\uFF1A\u81EA\u52A8\u8FDB\u5165 fastbootd \u5237\u903B\u8F91\u5206\u533A\uFF0C\u4E0D\u8FDB\u5165 bootloader fastboot");
        if (arch.forceFastbootd)
            info(L"  \u4F9D\u636E\uFF1Afirst_api_level = 29\uFF08API29 \u4E00\u5F8B fastbootd\uFF09");
        if (arch.dynamic)
            info(L"  \u4F9D\u636E\uFF1Asuper \u52A8\u6001\u5206\u533A / /dev/block/mapper \u903B\u8F91\u5206\u533A\u53EF\u89C1");
        auto alreadyInFastbootd = [&]() {
            const auto c1 = fastbootCmd(fb, L"getvar is-logical:system", 30000);
            if (strHasTrue(getvarValue(c1.out, "is-logical:system"))) return true;
            const auto c2 = fastbootCmd(fb, L"getvar is-logical:system_a", 30000);
            return strHasTrue(getvarValue(c2.out, "is-logical:system_a"));
        };
        if (alreadyInFastbootd()) {
            info(L"  fastboot \u5DF2\u5904\u4E8E fastbootd\uFF08\u903B\u8F91\u5206\u533A\u53EF\u89C1\uFF09\uFF0C\u65E0\u9700 reboot fastboot");
        } else {
            info(L"  \u81EA\u52A8\u6267\u884C\uFF1Afastboot reboot fastboot\uFF08\u8FDB\u5165 fastbootd \u6A21\u5F0F\uFF0C\u975E bootloader fastboot\uFF09");
            const auto r = fastbootCmd(fb, L"reboot fastboot", 120000);
            if (!r.out.empty()) println(acpToWide(r.out));
            const bool reonline = waitFastbootReonline(fb);
            legacyArchDetectFastboot(fb, arch);       // confirm is-logical
            if (!alreadyInFastbootd()) {
                if (!reonline)
                    warn(L"  \u8BBE\u5907\u5C1A\u672A\u91CD\u65B0\u4E0A\u7EBF\uFF0C\u672C\u6B21\u300C\u672A\u8BFB\u5230\u903B\u8F91\u5206\u533A\u300D\u53EF\u80FD\u53EA\u662F fastbootd \u542F\u52A8\u5EF6\u8FDF\uFF1B\u8BF7\u7B49\u5F85\u540E\u624B\u52A8\u590D\u6838\uFF0C\u4E0D\u8981\u636E\u6B64\u65AD\u5B9A\u5206\u533A\u4E0D\u5B58\u5728");
                else
                    warn(L"  \u590D\u68C0\u4ECD\u672A\u8BFB\u5230\u903B\u8F91\u5206\u533A\uFF1A\u5DF2\u6309 API29 / \u52A8\u6001\u5206\u533A\u89C4\u5219\u8FDB\u5165 fastbootd\uFF1B\u82E5\u5237\u5165\u62A5 partition not found\uFF0C\u8BF7\u6838\u5BF9\u8BBE\u5907\u662F\u5426\u4E3A\u9759\u6001\u5206\u533A\uFF08\u5982\u4E00\u52A07T \u51FA\u5382 API29 \u4F46\u65E0 super\uFF09");
            }
        }
    }

    // ---- 3-b: partition existence pre-check before ANY flash -------------
    struct FlashJob { fs::path img; std::wstring part; };
    std::vector<FlashJob> jobs;
    for (const auto& p : flashItems) {
        const std::wstring part = partName(p);
        const auto q = fastbootCmd(fb, L"getvar partition-size:" + part, 30000);
        const std::string lo = lowerStr(q.out);
        const bool exists = !q.timedOut && q.code == 0 &&
            lo.find("failed") == std::string::npos &&
            lo.find("not found") == std::string::npos &&
            (lo.find("partition-size") != std::string::npos ||
             lo.find("0x") != std::string::npos);
        if (!exists) {
            warn(L"  [\u5206\u533A\u9884\u68C0] getvar partition-size:" + part +
                 L" \u5931\u8D25\u6216\u65E0\u8F93\u51FA\uFF1A\u76EE\u6807\u673A\u4E0A\u4E0D\u5B58\u5728\u8BE5\u5206\u533A\uFF0C\u8DF3\u8FC7\u5237\u5165 " + part);
            if (lowerAscii(part).find(L"product") != std::wstring::npos)
                warn(L"  [\u5206\u533A\u9884\u68C0] \u65E9\u671F\u5B89\u53539/10 \u9759\u6001\u5206\u533A\u673A\u53EF\u80FD\u6CA1\u6709 product \u5206\u533A\uFF1B\u5EFA\u8BAE\u50CF system_ext \u4E00\u6837\uFF0C\u628A product \u5185\u5BB9\u5408\u5E76\u5230 /system/system \u4E0B\uFF0C\u91CD\u65B0\u6253\u5305 system.img \u540E\u518D\u5237\uFF08\u672C\u6B21\u4E0D\u5237 product\uFF0C\u907F\u514D FAILED\uFF09");
            else {
                err(L"  [\u5206\u533A\u9884\u68C0] \u5FC5\u9700\u5206\u533A " + part +
                    L" \u4E0D\u5B58\u5728\uFF0C\u65E0\u6CD5\u7EE7\u7EED\u5237\u5165\uFF1B\u8BF7\u6838\u5BF9\u5206\u533A\u8868\u4E0E\u69FD\u4F4D");
                return false;
            }
            continue;
        }
        info(L"  [\u5206\u533A\u9884\u68C0] " + part + L" \u5206\u533A\u5B58\u5728\uFF0C\u5141\u8BB8\u5237\u5165");
        jobs.push_back({p, part});
    }
    if (jobs.empty()) {
        err(L"\u6CA1\u6709\u4EFB\u4F55\u53EF\u5237\u5165\u7684\u76EE\u6807\u5206\u533A\uFF0C\u7EC8\u6B62\uFF08\u672A\u4E0B\u53D1 flash \u547D\u4EE4\uFF09");
        return false;
    }

    // ---- 3-c: real success verdict, abort on the FIRST failure -----------
    printPathFixNote();   // fastboot.exe has the SAME cwd issue as adb.exe
    for (size_t i = 0; i < jobs.size(); ++i) {
        const auto& j = jobs[i];
        const std::wstring cmd = L"flash " + j.part + L" " +
                                toolLocalPath(j.img);
        info(L"\u6267\u884C\uFF1Afastboot " + cmd);
        const auto r = fastbootCmd(fb, cmd, 1800000);
        if (!r.out.empty()) {
            if (r.out.size() > 400)
                println(acpToWide(r.out.substr(0, 400)) + L" ...");
            else
                println(acpToWide(r.out));
        }
        const std::string lo = lowerStr(r.out);
        const bool good = !r.timedOut && r.code == 0 &&
            lo.find("okay") != std::string::npos &&
            lo.find("failed") == std::string::npos &&
            lo.find("finished") != std::string::npos;
        if (!good) {
            err(L"\u5206\u533A " + j.part +
                L" \u5237\u5165\u5931\u8D25\uFF1A\u9000\u51FA\u7801 / \u8F93\u51FA\u672A\u540C\u65F6\u51FA\u73B0 OKAY \u4E0E finished\uFF08\u6216\u51FA\u73B0 FAILED / \u8D85\u65F6\uFF09\u3002\u672C\u6B65\u7EC8\u6B62\uFF1A\u4E0D\u518D\u5237\u5165\u540E\u7EED\u5206\u533A\uFF0C\u4E5F\u4E0D\u6267\u884C fastboot reboot");
            println(L"  \u4FDD\u7559\u7684\u624B\u52A8\u547D\u4EE4\uFF08\u6392\u67E5\u540E\u81EA\u884C\u6267\u884C\uFF09\uFF1A");
            for (size_t k = i; k < jobs.size(); ++k)
                println(L"    fastboot flash " + jobs[k].part + L" " +
                        toolLocalPath(jobs[k].img));
            if (needFastbootd)
                println(L"    fastboot reboot fastboot    # \u5982\u4ECD\u5728 bootloader fastboot \u6A21\u5F0F\uFF0C\u5148\u8FDB fastbootd");
            println(L"    fastboot reboot             # \u5168\u90E8\u6210\u529F\u540E\u624B\u52A8\u91CD\u542F");
            return false;
        }
        info(L"  -> \u5206\u533A " + j.part + L" \u5237\u5165\u6210\u529F\uFF08OKAY / finished\uFF0C\u9000\u51FA\u7801 " +
             std::to_wstring(r.code) + L"\uFF09");
    }
    info(L"fastboot \u5237\u5165\u547D\u4EE4\u5DF2\u5168\u90E8\u4E0B\u53D1\uFF1B\u6BCF\u6761\u5747\u5DF2\u6821\u9A8C OKAY / finished");
    info(L"\u672A\u5237\u5165 vendor / odm\uFF1A\u4FDD\u7559\u539F\u673A\u9A71\u52A8\u5206\u533A");
    const std::wstring rb = readLine(
        L"\u662F\u5426\u6267\u884C fastboot reboot \u91CD\u542F\uFF1F\uFF08\u56DE\u8F66 / y = \u662F\uFF0Cn = \u4FDD\u6301 fastboot \u6A21\u5F0F\uFF09\uFF1A");
    const std::string rbS = wideToUtf8(rb);
    if (rbS.empty() || (rbS[0] != 'n' && rbS[0] != 'N')) {
        info(L"\u6267\u884C\uFF1Afastboot reboot");
        const auto r = fastbootCmd(fb, L"reboot", 60000);
        if (!r.out.empty()) println(acpToWide(r.out));
    } else {
        println(L"\u4FDD\u6301 fastboot \u6A21\u5F0F\uFF1B\u5982\u9700\u91CD\u542F\u8BF7\u624B\u52A8\u6267\u884C fastboot reboot");
    }
    println(L"  ------------------------------------------------------------");
    info(L"\u79FB\u690D\u6D4B\u8BD5\u5DF2\u4EA4\u63A5\u5230 fastboot\uFF0Cport.exe \u5DE5\u4F5C\u7ED3\u675F");
    return true;
}

// ---------------------------------------------------------------- pre-step16
// Runs AFTER step 13 (which writes system_ext/apex) and BEFORE step 16 (DNA
// repack). Called once at the end of group 15 and again at the start of group
// 16, so a --resume 16 still gets the merge; both calls are idempotent.
void prepareLegacyBefore16(const fs::path& proj, bool fromResume) {
    // LEGACY GATE: only target factory API, never the source-ROM VNDK tier.
    const int sdk = gateFirstApi();
    if (sdk > 0 && sdk >= 30) {
        info(L"\u7B2C16\u6B65\u524D\u9884\u68C0\uFF1ASDK>=30\uFF0C\u4FDD\u7559 system_ext \u5206\u533A\uFF0CDNA \u6253\u5305 5 \u4E2A\u955C\u50CF\uFF0C\u65E0\u9700\u5408\u5E76");
        return;
    }
    if (sdk <= 0) return;                 // unknown tier: keep legacy 5-img path
    println(L"\n[\u9884\u68C0] \u7B2C16\u6B65\u4E4B\u524D\uFF1ASDK<30 \u5206\u533A\u5E03\u5C40\u51C6\u5907" +
            (fromResume ? L"\uFF08\u7EED\u8DD1\u8865\u505A\uFF09" : std::wstring()));
    info(L"\u56DB\u7C7B\u5E03\u5C40\u90FD\u65E0 system_ext\uFF1B\u5408\u5E76\u5230 system/system \u540E DNA \u53EA\u8F93\u51FA 4 \u4E2A\u955C\u50CF");
    prepareLegacySystemExt(proj);

    legacyArchLoad();
    legacyArchDetectAdb();
    legacyArchSave();
    info(L"  [\u7F13\u5B58] ./.hp_arch \u5DF2\u8BB0\u5F55\uFF1A\u51FA\u5382API=" +
         (g_arch.firstApi > 0 ? std::to_wstring(g_arch.firstApi) : L"\u672A\u77E5") +
         L"\uFF0C\u7CFB\u5217=" +
         acpToWide(g_arch.modelSeries.empty() ? "OTHER" : g_arch.modelSeries) +
         L"\uFF0Csuper\u903B\u8F91\u5206\u533A=" +
         std::to_wstring(g_arch.logicalParts.size()) + L" \u9879" +
         L"\uFF0CforceFastbootd=" +
         (g_arch.forceFastbootd ? L"\u662F" : L"\u5426") +
         L"\uFF08\u4E2D\u65AD / \u7EED\u8DD1\u65F6\u8BFB\u56DE\uFF0C\u6D41\u7A0B\u6B63\u5E38\u5B8C\u6210\u540E\u6E05\u9664\uFF09");
    info(L"  \u67B6\u6784\u521D\u5224\uFF1A" + legacyArchName(g_arch.arch) +
         L"\uFF1B\u6765\u6E90\uFF1A" + g_arch.source);
    info(L"  AB \u69FD\u4F4D\uFF1A" +
         (g_arch.ab ? acpToWide(g_arch.slot) : L"\u65E0\uFF08A-only\uFF09") +
         L"\uFF1B\u52A8\u6001\u5206\u533A(super)\uFF1A" + (g_arch.dynamic ? L"\u662F\uFF0C\u5237\u5165\u9700 fastbootd" : L"\u5426\uFF0Cbootloader fastboot"));
    info(L"  fastboot \u5237\u5165\u524D\u4F1A\u7528 getvar \u590D\u68C0\u69FD\u4F4D\uFF1Bodm / vendor \u4E0D\u5237\u5165\uFF0C\u53EA\u5237 system / product");
    if (g_arch.forceFastbootd)
        info(L"  \u51FA\u5382 API=29\uFF1A\u5237\u5165\u524D\u81EA\u52A8\u8FDB\u5165 fastbootd \u6A21\u5F0F\uFF0C\u4E0D\u8FDB\u5165 bootloader fastboot");
    if (!g_arch.logicalParts.empty())
        info(L"  \u5DF2\u8BFB\u5230 super \u903B\u8F91\u5206\u533A\u5212\u5206\u5171 " +
             std::to_wstring(g_arch.logicalParts.size()) +
             L" \u9879\uFF08\u8BE6\u89C1\u4E0A\u65B9 [adb \u5B9E\u6D4B]\uFF09");
    println(L"  \u6253\u5305\u8F93\u51FA\uFF1A4 \u4E2A\u955C\u50CF system / vendor / product / odm\uFF08system_ext \u5DF2\u5E76\u5165 system\uFF09");
}

// ---------------------------------------------------------------- step 13
int doStep13(const fs::path& proj, const fs::path& tools) {
    step(13, L"\u6253\u5F00 system_ext/apex\uFF0C\u8865\u9F50\u672C\u673A VNDK APEX\uFF08\u5B89\u535315+\u4E14HyperOS>=2 \u6539\u4E3A LLNDK \u68C0\u67E5\uFF09");
    const fs::path apexDir = proj / L"system_ext/apex";
    std::error_code ec;
    fs::create_directories(apexDir, ec);
    info(L"\u5DF2\u786E\u8BA4\u76EE\u5F55\uFF1A" + apexDir.wstring());

    // Resolve the target SDK tier once. This drives BOTH the VNDK check here
    // and the step-16 zip-vs-fastboot policy; cached to ./.hp_target.
    const int autoSdk = resolveTargetSdkAuto(proj);
    if (autoSdk > 0) {
        g_target.sdk = autoSdk;
        info(L"\u76EE\u6807 SDK / VNDK \u6863\u4F4D = " + std::to_wstring(autoSdk) +
             L"\uFF08\u503C\u4E0E VNDK \u76F8\u7B49\uFF1B\u6765\u6E90\uFF1A" + g_target.source + L"\uFF09");
    }
    // Step-16 fastboot/DSU gate uses a DIFFERENT source: only the target
    // device's factory API. The source-ROM MIUI tier above is step-13 only.
    gateFirstApi();
    println(L"  [\u5206\u6D41\u95E8\u7981] \u76EE\u6807\u673A\u51FA\u5382 API = " +
            (g_target.deviceFirstApi > 0
                 ? std::to_wstring(g_target.deviceFirstApi) : L"\u672A\u77E5") +
            L"\uFF1B\u6765\u6E90\uFF1A" +
            (g_target.deviceSource.empty() ? L"\u65E0" : g_target.deviceSource) +
            L"\uFF08\u6E90\u5305 MIUI / HyperOS \u6863\u4F4D\u4E0D\u53C2\u4E0E fastboot / DSU \u5206\u6D41\uFF09");

    const std::string sVndk     = adbGetProp(L"ro.vndk.version");
    const std::string sFirst    = adbGetProp(L"ro.product.first_api_level");
    const std::string sSdk      = adbGetProp(L"ro.build.version.sdk");
    const std::string sVendorApi= adbGetProp(L"ro.vendor.api_level");
    const std::string sLlndkApi = adbGetProp(L"ro.llndk.api_level");

    const int first = parseInt(sFirst);
    const int sdk   = parseInt(sSdk);
    const int vndk  = parseInt(sVndk);
    const bool a15  = (first >= 35) || (first == 0 && sdk >= 35);

    // Source-ROM flavor was classified at startup from system/system/build.prop.
    int hyperMajor = 0;
    if (g_rom.flavor == RomFlavor::HyperOS && g_rom.major > 0) {
        hyperMajor = g_rom.major;
        info(L"\u6E90\u5305 HyperOS \u5927\u7248\u672C\uFF1AOS" + std::to_wstring(hyperMajor) +
             L"\uFF08\u6765\u81EA " + g_rom.file + L" \u7684 " + g_rom.matchedLine + L"\uFF09");
    } else if (g_rom.flavor == RomFlavor::MIUI) {
        info(L"\u6E90\u5305\u4E3A MIUI " + g_rom.majorText +
             L"\uFF1AHyperOS>=2 \u7684 LLNDK \u5206\u652F\u4E0D\u9002\u7528\uFF0C\u6309 VNDK \u6863\u4F4D\u68C0\u67E5\uFF1B\u4E0D\u518D\u8BE2\u95EE HyperOS \u5927\u7248\u672C");
    } else {
        const int fromProp = parseInt(findPropRegex(proj,
            R"(ro\.mi\.os\.version\.name\s*=\s*OS(\d+)\.)"));
        if (fromProp > 0) {
            hyperMajor = fromProp;
            info(L"\u6E90\u5305 HyperOS \u5927\u7248\u672C\uFF1AOS" + std::to_wstring(hyperMajor));
        } else {
            warn(L"\u672A\u80FD\u4ECE build.prop \u81EA\u52A8\u8BC6\u522B HyperOS \u5927\u7248\u672C");
            const std::wstring a = readLine(
                L"\u8BF7\u8F93\u5165\u6E90\u5305 HyperOS \u5927\u7248\u672C\uFF081/2/3 \u6216 OS2\uFF0C\u76F4\u63A5\u56DE\u8F66\u8868\u793A\u672A\u77E5\uFF09\uFF1A");
            // Was d[0]-L'0': "OS2" produced 31. parseInt() tolerates the letters
            // sanitizeCode() keeps and extracts the 2.
            const int hm = parseInt(wideToUtf8(sanitizeCode(a)));
            if (hm > 0) {
                hyperMajor = hm;
                info(L"\u624B\u52A8\u8F93\u5165 HyperOS \u5927\u7248\u672C\uFF1AOS" + std::to_wstring(hyperMajor));
            }
        }
    }

    println(L"  \u51FA\u5382 API = " + (sFirst.empty() ? L"-" : acpToWide(sFirst)) +
            L"\uFF0C\u5F53\u524D API = " + (sSdk.empty() ? L"-" : acpToWide(sSdk)) +
            L"\uFF0CVNDK = " + (sVndk.empty() ? L"-" : acpToWide(sVndk)));

    if (a15 && g_rom.flavor == RomFlavor::MIUI)
        info(L"  MIUI \u6E90\u5305\uFF1A\u82E5\u4E4B\u540E\u8D70 LLNDK\uFF0C\u4F9D\u636E\u53EA\u4F1A\u662F\u76EE\u6807\u673A\u300C\u51FA\u5382 API35+ \u4E14\u65E0 ro.vndk.version\u300D\u5C5E\u6027\uFF0C\u5E76\u975E HyperOS \u7248\u672C\u6761\u4EF6");
    if (a15 && hyperMajor >= 2) {
        return doLlndkCheck(proj, tools, apexDir, sVendorApi, sLlndkApi,
                            sFirst,
                            L"\u5224\u5B9A\uFF1A\u51FA\u5382\u5B89\u535315+ \u4E14 HyperOS>=2\uFF08\u6E90\u5305 build.prop \u8BFB\u5F97 OS" +
                            std::to_wstring(hyperMajor) + L"\uFF09") ? 0 : 1;
    }

    int ver = vndk;
    bool manual = false;
    bool api35NoProp = false;
    if (ver <= 0 && first >= 35) {
        // Android 15+ REMOVES ro.vndk.version / ro.product.vndk.version.
        // VNDK is capped at v34, so clamping 35 -> 34 and copying a v34 apex
        // would be wrong: there is no new VNDK snapshot for this device.
        // Treat the missing property itself as ">34" -> LLNDK.
        ver = first;
        api35NoProp = true;
        info(L"\u51FA\u5382 API >= 35 \u4E14\u8BFB\u4E0D\u5230 ro.vndk.version\uFF08Android 15 \u8D77\u8BE5\u5C5E\u6027\u88AB\u79FB\u9664\uFF09\uFF0C\u7B49\u6548 >34\uFF0C\u6309 LLNDK \u5206\u652F\u5904\u7406");
    }
    if (ver <= 0 && first > 0) ver = std::clamp(first, 30, 34);
    if (ver <= 0 && sdk > 0)   ver = std::clamp(sdk, 30, 34);
    // A MIUI version-table hit (or adb factory SDK) already gives the tier:
    // do NOT ask the user a second time.
    if (ver <= 0 && g_target.sdk > 0) ver = g_target.sdk;
    if (ver <= 0) {
        const std::wstring a = readLine(
            L"adb \u672A\u7ED9\u51FA VNDK \u6863\u4F4D\uFF0C\u8BF7\u8F93\u5165\u672C\u673A VNDK \u7248\u672C\uFF0830-34 \u8865\u5BF9\u5E94 APEX\uFF1B35 / v35 / API15+ \u7B49 >34 \u76F4\u63A5\u6539\u8D70 LLNDK \u68C0\u67E5\uFF09\uFF1A");
        ver = tierFromUserInput(a);
        manual = true;
        if (ver > 0 && !g_target.isMiui)
            info(L"\u5DF2\u8BC6\u522B\u8F93\u5165\u4E2D\u7684\u6570\u5B57\uFF1A" + std::to_wstring(ver) +
                 L"\uFF08\u5B57\u6BCD/\u7A7A\u683C\u7B49\u5B57\u7B26\u5DF2\u5FFD\u7565\uFF09");
    }
    // A MIUI package cannot legitimately carry a VNDK/SDK tier < 8.
    if (g_rom.flavor == RomFlavor::MIUI && ver > 0 && ver < 8) {
        err(L"  [MIUI \u4E0B\u9650] \u5DF2\u7EC8\u6B62\uFF1A\u624B\u52A8\u8F93\u5165\u7684 VNDK / SDK \u6863\u4F4D = " +
            std::to_wstring(ver) +
            L" < 8\uFF0CMIUI \u6E90\u5305 API \u5FC5\u987B\u662F >=8 \u7684\u6574\u6570\uFF1B\u8BF7\u6838\u5BF9\u6E90\u5305\u548C\u8F93\u5165\uFF0C\u672C\u6B21\u4E0D\u4FEE\u6539\u5DE5\u7A0B\u4EFB\u4F55\u6587\u4EF6");
        return 1;
    }
    if (ver > 0 && g_target.sdk == 0) {
        g_target.sdk = ver;
        if (g_target.source.empty()) g_target.source = L"\u624B\u52A8\u8F93\u5165\u6863\u4F4D";
    }

    // VNDK is capped at v34. A value above 34 (manually entered OR read from
    // ro.vndk.version) means Android 15+ / LLNDK territory: there is no
    // v35+ snapshot to copy. Switch immediately; never fall through to the
    // "pick a VNDK apex" prompt, which is the repeated VNDK questioning.
    if (ver > 34) {
        const std::wstring how = manual
            ? L"\u5224\u5B9A\uFF1A\u624B\u52A8\u8F93\u5165 VNDK v" + std::to_wstring(ver) + L" > 34"
            : api35NoProp
                ? L"\u5224\u5B9A\uFF1A\u51FA\u5382 API35+ \u65E0 ro.vndk.version \u5C5E\u6027\uFF08\u7B49\u6548 > 34\uFF09"
                : L"\u5224\u5B9A\uFF1A\u8BFB\u5230 VNDK v" + std::to_wstring(ver) + L" > 34";
        info(how + L"\uFF0CVNDK \u5C01\u9876 v34\uFF0CAndroid 15 \u8D77\u5DF2\u5E9F\u5F03 VNDK\uFF1B" +
             L"\u4E0D\u518D\u8BE2\u95EE\u662F\u5426\u8FDB\u884C VNDK \u68C0\u67E5 / \u4E0D\u518D\u5217\u51FA VNDK APEX");
        return doLlndkCheck(proj, tools, apexDir, sVendorApi, sLlndkApi,
                            sFirst, how) ? 0 : 1;
    }
    if (ver <= 0) { warn(L"\u4ECD\u672A\u786E\u5B9A VNDK \u6863\u4F4D\uFF0C\u8DF3\u8FC7 APEX \u8865\u9F50"); return 0; }

    // Android 8.0 (SDK 26) introduced VNDK. Below that there is nothing to
    // align, and no apex exists for 26-29 yet: pass the check, copy nothing.
    if (ver < 26) {
        info(L"\u5224\u5B9A\uFF1AVNDK v" + std::to_wstring(ver) +
             L" < 26\uFF08\u5B89\u53538.0 \u4E4B\u524D\u5C1A\u65E0 VNDK\uFF09\uFF0C\u8DF3\u8FC7 VNDK \u68C0\u67E5\u4E0E APEX \u8865\u9F50");
        return 0;
    }
    if (ver >= 26 && ver <= 29) {
        info(L"\u5224\u5B9A\uFF1AVNDK \u8DEF\u7EBF\uFF0C\u76EE\u6807\u6863\u4F4D v" + std::to_wstring(ver) +
             L"\uFF08\u5B89\u53538.0-10\uFF0CSDK 26-29 \u8D70 VNDK \u68C0\u67E5\uFF09");
        info(L"vndk26-29 \u6682\u65E0\u5BF9\u5E94 APEX \u6587\u4EF6\uFF0C\u672C\u6B65\u4E0D\u8865\u6587\u4EF6\uFF1BVNDK \u68C0\u67E5\u5230\u6B64\u5B8C\u6210");
        return 0;
    }
    info(L"\u5224\u5B9A\uFF1AVNDK \u8DEF\u7EBF\uFF0C\u76EE\u6807\u6863\u4F4D v" + std::to_wstring(ver));

    const std::wstring fname =
        L"com.android.vndk.v" + std::to_wstring(ver) + L".apex";
    const fs::path src = tools / fname;
    if (fs::exists(src)) {
        fs::copy_file(src, apexDir / fname,
                      fs::copy_options::overwrite_existing, ec);
        info(L"\u5DF2\u590D\u5236 " + fname + L" \u5230 " + apexDir.wstring());
        return 0;
    }
    warn(L"\u672A\u627E\u5230 " + fname + L"\uFF08\u6587\u4EF6\u540E\u7EED\u4F1A\u653E\u5230 tools/ \u4E0B\uFF09");

    std::vector<fs::path> cands;
    for (fs::directory_iterator it(tools, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring n = it->path().filename().wstring();
        const std::wstring lo = lowerAscii(n);
        if (lo.rfind(L"com.android.vndk.v", 0) == 0 &&
            lo.size() > 5 && lo.substr(lo.size() - 5) == L".apex")
            cands.push_back(it->path());
    }
    if (cands.empty()) {
        warn(L"tools/ \u4E0B\u4E5F\u6CA1\u6709\u4EFB\u4F55 VNDK APEX\uFF0C\u8DF3\u8FC7\u672C\u6B65\uFF1B\u8865\u9F50\u540E\u8BF7\u624B\u52A8\u653E\u5165 " + apexDir.wstring());
        return 0;
    }
    for (size_t i = 0; i < cands.size(); ++i)
        println(L"  [" + std::to_wstring(i + 1) + L"] " + cands[i].filename().wstring());
    const std::wstring a =
        readLine(L"\u8BF7\u9009\u62E9\u8981\u8865\u5165\u7684 APEX \u7F16\u53F7\uFF08\u76F4\u63A5\u56DE\u8F66\u8DF3\u8FC7\uFF09\uFF1A");
    const int pick = parseInt(wideToUtf8(sanitizeCode(a)));
    if (pick >= 1 && pick <= (int)cands.size()) {
        fs::copy_file(cands[pick - 1], apexDir / cands[pick - 1].filename(),
                      fs::copy_options::overwrite_existing, ec);
        info(L"\u5DF2\u8865\u5165 " + cands[pick - 1].filename().wstring());
    } else {
        warn(L"\u672A\u9009\u62E9\uFF0C\u8DF3\u8FC7 APEX \u8865\u9F50");
    }
    return 0;
}

// ---------------------------------------------------------------- zip store
std::wstring psQuote(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) { r += c; if (c == L'\'') r += L'\''; }
    return r;
}
bool writeUtf8FileWithBom(const fs::path& p, const std::wstring& text) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
    f.write((const char*)bom, 3);
    const std::string u8 = wideToUtf8(text);
    f.write(u8.data(), (std::streamsize)u8.size());
    return true;
}

// --- Windows system tool lookup (no PATH dependency) ---------------------
std::wstring systemToolW(const std::wstring& rel) {
    std::error_code ec;
    // WOW64: "Sysnative" bypasses file-system redirection for 32-bit exes,
    // so a 32-bit build can still find System32\powershell.exe on Win10 x64.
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
    return rel;
}

// --- Minimal STORED ZIP writer (ZIP64 always valid, no external deps) -----
static unsigned long crc32Table[256];
static bool crc32Ready = false;
static void initCrc32() {
    if (crc32Ready) return;
    for (unsigned long i = 0; i < 256; ++i) {
        unsigned long c = i;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        crc32Table[i] = c;
    }
    crc32Ready = true;
}
static unsigned long crc32File(const fs::path& p) {
    initCrc32();
    unsigned long c = 0xFFFFFFFFUL;
    std::ifstream f(p, std::ios::binary);
    char buf[1 << 16];
    while (f) {
        f.read(buf, sizeof(buf));
        const std::streamsize n = f.gcount();
        for (std::streamsize i = 0; i < n; ++i)
            c = crc32Table[(c ^ (unsigned char)buf[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFUL;
}
static void zw16(std::ofstream& f, unsigned v) {
    const unsigned char b[2] = {(unsigned char)(v & 0xFF),
                                (unsigned char)((v >> 8) & 0xFF)};
    f.write((const char*)b, 2);
}
static void zw32(std::ofstream& f, unsigned long v) {
    const unsigned char b[4] = {
        (unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF),
        (unsigned char)((v >> 16) & 0xFF), (unsigned char)((v >> 24) & 0xFF)};
    f.write((const char*)b, 4);
}
static void zw64(std::ofstream& f, unsigned long long v) {
    for (int i = 0; i < 8; ++i)
        f.put((char)((unsigned char)(v >> (8 * i)) & 0xFF));
}

struct ZEnt {
    std::string name;
    unsigned long long size, offset;
    unsigned long crc;
    bool utf8;
};

// Pure C++ engine: method 0 (STORED), ZIP64 fields for any size.
bool zipStoreNative(const std::vector<fs::path>& items, const fs::path& zipPath) {
    std::error_code ec;
    fs::create_directories(zipPath.parent_path(), ec);
    ec.clear();
    fs::remove(zipPath, ec);
    ec.clear();
    std::ofstream f(zipPath, std::ios::binary | std::ios::trunc);
    if (!f) return false;

    std::vector<ZEnt> ents;
    for (const auto& src : items) {
        const auto sz = fs::file_size(src, ec);
        if (ec) return false;
        ec.clear();
        const unsigned long crc = crc32File(src);
        const unsigned long long off = (unsigned long long)f.tellp();
        const std::string name = wideToUtf8(src.filename().wstring());
        bool utf8 = false;
        for (unsigned char c : name) if (c >= 0x80) { utf8 = true; break; }

        // ----- local file header -----
        zw32(f, 0x04034B50UL);
        zw16(f, 45);                    // version needed: ZIP64
        zw16(f, utf8 ? 0x0800 : 0);    // general purpose flags
        zw16(f, 0);                    // method: STORED
        zw16(f, 0); zw16(f, 0);        // time / date
        zw32(f, crc);
        zw32(f, 0xFFFFFFFFUL);         // compressed size -> ZIP64
        zw32(f, 0xFFFFFFFFUL);         // uncompressed size -> ZIP64
        zw16(f, (unsigned)name.size());
        zw16(f, 20);                   // ZIP64 extra: 4 header + 16 bytes
        f.write(name.data(), (std::streamsize)name.size());
        zw16(f, 0x0001); zw16(f, 16);
        zw64(f, (unsigned long long)sz);   // uncompressed
        zw64(f, (unsigned long long)sz);   // compressed (same, stored)

        std::ifstream in(src, std::ios::binary);
        char buf[1 << 16];
        while (in) {
            in.read(buf, sizeof(buf));
            const std::streamsize n = in.gcount();
            if (n > 0) f.write(buf, n);
        }
        if (!in.eof() && in.fail()) return false;
        ents.push_back({name, (unsigned long long)sz, off, crc, utf8});
    }
    if (ents.empty()) return false;

    // ----- central directory -----
    const unsigned long long cdOff = (unsigned long long)f.tellp();
    for (const auto& e : ents) {
        zw32(f, 0x02014B50UL);
        zw16(f, 45);                    // version made by
        zw16(f, 45);                    // version needed
        zw16(f, e.utf8 ? 0x0800 : 0);
        zw16(f, 0);                    // method
        zw16(f, 0); zw16(f, 0);        // time / date
        zw32(f, e.crc);
        zw32(f, 0xFFFFFFFFUL);
        zw32(f, 0xFFFFFFFFUL);
        zw16(f, (unsigned)e.name.size());
        zw16(f, 28);                   // ZIP64 extra: 4 + 24
        zw16(f, 0);                    // comment length
        zw16(f, 0);                    // disk number start
        zw16(f, 0);                    // internal attrs
        zw32(f, 0);                    // external attrs
        zw32(f, 0xFFFFFFFFUL);         // local header offset -> ZIP64
        f.write(e.name.data(), (std::streamsize)e.name.size());
        zw16(f, 0x0001); zw16(f, 24);
        zw64(f, e.size);               // uncompressed
        zw64(f, e.size);               // compressed
        zw64(f, e.offset);             // local header offset
    }
    const unsigned long long cdSize = (unsigned long long)f.tellp() - cdOff;

    // ----- ZIP64 EOCD record + locator -----
    const unsigned long long z64Off = (unsigned long long)f.tellp();
    zw32(f, 0x06064B50UL);
    zw64(f, 44ULL);                    // size of remaining record
    zw16(f, 45); zw16(f, 45);
    zw32(f, 0); zw32(f, 0);            // this disk / CD start disk
    zw64(f, (unsigned long long)ents.size());
    zw64(f, (unsigned long long)ents.size());
    zw64(f, cdSize);
    zw64(f, cdOff);
    zw32(f, 0x07064B50UL);            // ZIP64 EOCD locator
    zw32(f, 0);
    zw64(f, z64Off);
    zw32(f, 1);                        // total number of disks

    // ----- classic EOCD (sentinel values -> use ZIP64) -----
    zw32(f, 0x06054B50UL);
    zw16(f, 0); zw16(f, 0);
    zw16(f, 0xFFFF); zw16(f, 0xFFFF);
    zw32(f, 0xFFFFFFFFUL); zw32(f, 0xFFFFFFFFUL);
    zw16(f, 0);
    f.flush();
    return f.good();
}

// Hardened PowerShell fallback (only used if the native writer fails).
bool zipStorePs(const std::vector<fs::path>& items, const fs::path& zipPath) {
    fs::create_directories(L"./.hp_tmp");
    std::error_code ec;
    fs::create_directories(zipPath.parent_path(), ec);
    fs::remove(zipPath, ec);

    std::wstring itemsBlock;
    for (size_t i = 0; i < items.size(); ++i) {
        itemsBlock += L"  '" + psQuote(items[i].wstring()) + L"'";
        if (i + 1 < items.size()) itemsBlock += L",";
        itemsBlock += L"\n";
    }
    const std::wstring body =
        std::wstring(LR"PS($ErrorActionPreference='Stop'
try { Add-Type -AssemblyName System.IO.Compression.FileSystem } catch { }
$zipPath = ')PS") + psQuote(zipPath.wstring()) + std::wstring(LR"PS('
$items = @(
)PS") + itemsBlock + std::wstring(LR"PS()
$z = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
foreach ($p in $items) {
  [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $p, [System.IO.Path]::GetFileName($p), [System.IO.Compression.CompressionLevel]::NoCompression) | Out-Null
}
$z.Dispose()
)PS");

    const fs::path ps1 = L"./.hp_tmp/zip_store.ps1";
    if (!writeUtf8FileWithBom(ps1, body)) {
        err(L"\u65E0\u6CD5\u5199\u5165\u4E34\u65F6 PowerShell \u811A\u672C");
        return false;
    }
    const std::wstring ps =
        systemToolW(L"WindowsPowerShell\\v1.0\\powershell.exe");
    const std::wstring cmd = L"\"" + ps +
        L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
        ps1.wstring() + L"\"";
    const int rc = runAndWait(ps, cmd);
    if (rc == kTimeoutExit)
        err(L"PowerShell \u538B\u7F29\u5B50\u8FDB\u7A0B\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\u5DF2\u5F3A\u5236\u7EC8\u6B62\uFF0C\u4E0D\u518D\u65E0\u9650\u7B49\u5F85");
    if (rc != 0 || !fs::exists(zipPath)) {
        err(L"\u4EC5\u5B58\u50A8\u538B\u7F29\u5931\u8D25\uFF08\u5185\u7F6E\u5199\u5165\u5668\u4E0E PowerShell \u5747\u672A\u6210\u529F\uFF09");
        return false;
    }
    return true;
}

bool zipStore(const std::vector<fs::path>& items, const fs::path& zipPath) {
    if (zipStoreNative(items, zipPath)) {
        info(L"\u5DF2\u7528\u5185\u7F6E ZIP \u5199\u5165\u5668\u751F\u6210\u4EC5\u5B58\u50A8\u538B\u7F29\u5305\uFF08ZIP64\uFF0C\u65E0\u9700 PowerShell\uFF09");
        return true;
    }
    warn(L"\u5185\u7F6E ZIP \u5199\u5165\u5668\u672A\u6210\u529F\uFF0C\u56DE\u9000 PowerShell ...");
    return zipStorePs(items, zipPath);
}

// ---------------------------------------------------------------- step 16
std::map<std::wstring, fs::path> collectImgs(const fs::path& root) {
    std::map<std::wstring, fs::path> m;
    std::error_code ec;
    if (!fs::exists(root, ec)) return m;
    for (fs::recursive_directory_iterator
             it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        const fs::path p = it->path();
        if (lowerAscii(p.extension().wstring()) != L".img") continue;
        const std::wstring key = lowerAscii(p.filename().wstring());
        auto old = m.find(key);
        if (old == m.end()) {
            m[key] = p;
        } else {
            std::error_code e1, e2;
            const auto t1 = fs::last_write_time(old->second, e1);
            const auto t2 = fs::last_write_time(p, e2);
            if (!e1 && !e2 && t2 > t1) old->second = p;
        }
        ec.clear();
    }
    return m;
}

// Top level only: legacy DNA builds drop packed imgs into the project root.
// DNA_input / DNA_output are never walked here.
std::map<std::wstring, fs::path> collectTopImgs(const fs::path& root) {
    std::map<std::wstring, fs::path> m;
    std::error_code ec;
    if (!fs::exists(root, ec)) return m;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) { ec.clear(); continue; }
        const fs::path p = it->path();
        if (lowerAscii(p.extension().wstring()) != L".img") continue;
        m[lowerAscii(p.filename().wstring())] = p;
        ec.clear();
    }
    return m;
}

// Scan EVERY candidate output folder, by name, every second. Some DNA
// builds write to DNA_out, others to DNA_output / output / out; a folder
// that does not exist yet may be created halfway through packing.
// Prefer the larger file, then the newer one, when names collide.
std::map<std::wstring, fs::path> collectOutputImgs(
        const fs::path& proj, const fs::path& primary) {
    std::map<std::wstring, fs::path> acc;
    auto newer = [](const fs::path& a, const fs::path& b) {
        std::error_code e1, e2;
        const auto ta = fs::last_write_time(a, e1);
        const auto tb = fs::last_write_time(b, e2);
        if (e1 || e2) return false;
        return tb > ta;
    };
    // DNA creates an EMPTY placeholder first and then streams data in.
    // If DNA_out holds a fresh 0-byte placeholder while DNA_output holds a
    // stale full image, preferring "larger" would hide the placeholder and
    // falsely report completion. Prefer the NEWER file first; only use size
    // as a tie-breaker.
    auto absorb = [&](const fs::path& dir) {
        for (const auto& kv : collectImgs(dir)) {
            auto it = acc.find(kv.first);
            if (it == acc.end()) { acc[kv.first] = kv.second; continue; }
            std::error_code e1, e2;
            const auto s1 = fs::file_size(it->second, e1);
            const auto s2 = fs::file_size(kv.second, e2);
            if (e2) continue;
            const bool isNewer = newer(it->second, kv.second);
            const bool sameTime = [&] {
                std::error_code t1, t2;
                const auto a = fs::last_write_time(it->second, t1);
                const auto b = fs::last_write_time(kv.second, t2);
                return !t1 && !t2 && a == b;
            }();
            if (e1 || isNewer || (sameTime && s2 > s1))
                it->second = kv.second;
        }
    };
    absorb(primary);                       // chosen output dir wins ties
    for (const auto& n : kOutNames) absorb(proj / n);
    for (const auto& kv : collectTopImgs(proj))
        if (!acc.count(kv.first)) acc[kv.first] = kv.second;
    return acc;
}

std::wstring describeOutDirs(const fs::path& proj) {
    std::wstring r;
    std::error_code ec;
    for (const auto& n : kOutNames) {
        if (fs::is_directory(proj / n, ec))
            r += (r.empty() ? L"" : L", ") + n;
        ec.clear();
    }
    return r.empty() ? std::wstring(L"(none yet)") : r;
}

using TimeMap = std::map<std::wstring, fs::file_time_type>;

TimeMap snapshotTimes(const std::map<std::wstring, fs::path>& imgs) {
    TimeMap t;
    for (const auto& kv : imgs) {
        std::error_code ec;
        const auto tp = fs::last_write_time(kv.second, ec);
        if (!ec) t[kv.first] = tp;
    }
    return t;
}

std::map<std::wstring, fs::path> mergeImgs(
        const std::map<std::wstring, fs::path>& preferred,
        const std::map<std::wstring, fs::path>& fallback) {
    std::map<std::wstring, fs::path> m = fallback;
    for (const auto& kv : preferred) m[kv.first] = kv.second;
    return m;
}

bool isFresh(const std::wstring& key, const fs::path& p, const TimeMap& baseline) {
    auto b = baseline.find(key);
    if (b == baseline.end()) return true;
    std::error_code ec;
    const auto tp = fs::last_write_time(p, ec);
    if (ec) return true;
    return tp > b->second;
}

// Read packed results from the output folder. A timestamp snapshot taken
// BEFORE run.exe starts prevents stale imgs (or the six source imgs living
// in the input folder) from triggering an instant "done".
// DNA creates each .img as an EMPTY placeholder first and then streams the
// data in. A fresh timestamp alone therefore does NOT mean "finished": the
// last image can still be 0 bytes. Require EVERY required image to be
// non-empty, with BOTH size and mtime stable for several consecutive seconds.
// Read packed results from the output folder. A timestamp snapshot taken
// BEFORE run.exe starts prevents stale imgs (or the six source imgs living
// in the input folder) from triggering an instant "done".
// DNA creates each .img as an EMPTY placeholder first and then streams the
// data in. A fresh timestamp alone therefore does NOT mean "finished".
//
// Step 11 MOVED mi_ext into system/, so DNA now packs FIVE images. Strict
// mode waits for those five (waiting for six used to time out forever).
// Lenient mode waits only for the three that go into the zip; DNA packs
// alphabetically (odm, product, system, system_ext, vendor), so all three
// are ready before vendor even starts. Non-required images are deliberately
// excluded from the stability stamp: vendor growing in the background must
// NOT keep resetting the quiet counter in lenient mode.
bool waitForPackedImgs(const fs::path& outDir, const fs::path& proj,
                       const std::wstring& outName, const TimeMap& baseline,
                       bool lenient3, int legacy4,
                       std::map<std::wstring, fs::path>& out) {
    // SDK>=30 / unknown : step 11 left 5 partitions; lenient = 3 zip items.
    // SDK<30           : system_ext was merged into system/system before
    //                    step 16, so DNA outputs only 4 images; lenient = 2
    //                    (system + product are the only flashed partitions).
    const std::vector<std::wstring> need5 = {
        L"system.img", L"vendor.img", L"system_ext.img",
        L"product.img", L"odm.img" };
    const std::vector<std::wstring> need3 = {
        L"system.img", L"system_ext.img", L"product.img" };
    const std::vector<std::wstring> need4 = {
        L"system.img", L"vendor.img", L"product.img", L"odm.img" };
    const std::vector<std::wstring> need2 = {
        L"system.img", L"product.img" };
    const std::vector<std::wstring>& need =
        legacy4 ? (lenient3 ? need2 : need4) : (lenient3 ? need3 : need5);
    const std::wstring modeLabel = lenient3
        ? (legacy4 ? L"2 \u955C\u50CF\u5BBD\u5BB9 " : L"3 \u955C\u50CF\u5BBD\u5BB9 ")
        : (legacy4 ? L"4 \u955C\u50CF\u5B8C\u6574 " : L"5 \u955C\u50CF\u5B8C\u6574 ");
    const std::wstring shortLabel = lenient3
        ? (legacy4 ? L"2\u955C\u50CF\u5BBD\u5BB9" : L"3\u955C\u50CF\u5BBD\u5BB9")
        : (legacy4 ? L"4\u955C\u50CF\u5B8C\u6574" : L"5\u955C\u50CF\u5B8C\u6574");
    const int kSizeQuietNeed = 5;      // consecutive ticks with no size/mtime change
    const auto start = std::chrono::steady_clock::now();
    std::uintmax_t lastTotal = 0;
    int quiet = 0, sizeQuiet = 0;
    struct Stamp {
        std::uintmax_t size = 0;
        fs::file_time_type mt{};
        bool operator==(const Stamp& o) const {
            return size == o.size && mt == o.mt;
        }
    };
    std::map<std::wstring, Stamp> prevStamps;
    bool stamped = false;

    info(L"[\u76D1\u63A7] \u8F93\u51FA\u76EE\u5F55\u5019\u9009\uFF1A" + describeOutDirs(proj) +
         L"\uFF1B\u4E3B\u76EE\u5F55\uFF1A" + outName);
    info(std::wstring(L"[\u76D1\u63A7] \u6A21\u5F0F\uFF1A") + modeLabel +
         L"\uFF0C\u9700 " + std::to_wstring(need.size()) + L" \u4E2A\u955C\u50CF");
    info(L"[\u76D1\u63A7] \u9632\u8BEF\u5224\uFF1A\u5FC5\u9700\u955C\u50CF\u5168\u90E8\u975E\u7A7A\u4E14\u5927\u5C0F\u8FDE\u7EED " +
         std::to_wstring(kSizeQuietNeed) +
         L" \u79D2\u4E0D\u53D8\uFF08DNA \u5148\u5EFA\u7A7A\u6587\u4EF6\u518D\u5199\u6570\u636E\uFF09");
    info(L"[\u76D1\u63A7] \u8D85\u65F6 1 \u5C0F\u65F6\uFF1B\u524D 30 \u5206\u949F\u6BCF 5 \u79D2\u5237\u65B0\uFF0C30-60 \u5206\u949F\u6BCF 15 \u79D2\u5237\u65B0\uFF08\u91C7\u6837\u4ECD\u6BCF\u79D2\uFF09");

    // Production tick = 1s. HP_MONITOR_TICK_MS only speeds up automated
    // tests; the stability requirement stays the same number of ticks.
    int tickMs = 1000;
    if (const char* e = std::getenv("HP_MONITOR_TICK_MS")) {
        const int v = std::atoi(e);
        if (v >= 10 && v <= 60000) tickMs = v;
    }
    for (int sec = 1;; ++sec) {
        std::this_thread::sleep_for(std::chrono::milliseconds(tickMs));
        const auto m = collectOutputImgs(proj, outDir);
        long long el = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - start).count();
        if (const char* fe = std::getenv("HP_MONITOR_FAKE_SEC"))
            el = std::atoll(fe) + sec;   // test hook: 30-60min monitor branch
        const bool slow = el > 30 * 60;   // 30-60 min: print far less often

        std::uintmax_t total = 0;         // ONLY the required images
        std::map<std::wstring, Stamp> stamps;
        std::vector<std::wstring> zero;
        int freshN = 0;
        for (const auto& s : need) {
            std::uintmax_t sz = 0;
            Stamp st;
            auto it = m.find(s);
            if (it != m.end()) {
                std::error_code e, e2;
                sz = fs::file_size(it->second, e);
                if (e) sz = 0;
                st.size = sz;
                st.mt = fs::last_write_time(it->second, e2);
                if (e2) st = Stamp{};   // unreadable mtime = never stable
                if (isFresh(s, it->second, baseline)) ++freshN;
            }
            stamps[s] = st;
            total += sz;
            if (sz == 0) zero.push_back(s);
        }
        const bool allNonEmpty = zero.empty();
        const bool sizesStable = stamped && (stamps == prevStamps);
        prevStamps = stamps;
        stamped = true;
        if (sizesStable && allNonEmpty && total > 0) ++sizeQuiet;
        else sizeQuiet = 0;
        if (total == lastTotal) ++quiet; else quiet = 0;
        lastTotal = total;

        std::wstring zeroTxt;
        for (const auto& z : zero) zeroTxt += (zeroTxt.empty() ? L"" : L", ") + z;
        const bool due = slow
            ? (sec % 15 == 0)
            : (sec % 5 == 0 || freshN == (int)need.size() || !zero.empty());
        if (due)
            println(L"  [\u76D1\u63A7] \u7B2C " + std::to_wstring(sec) +
                    L" \u79D2\uFF1A" + shortLabel +
                    L"\uFF0C\u65B0\u6253\u5305 img " + std::to_wstring(freshN) +
                    L"/" + std::to_wstring(need.size()) +
                    L"\uFF0C\u5408\u8BA1 " + fmtSize(total) +
                    L"\uFF0C\u5927\u5C0F\u7A33\u5B9A " + std::to_wstring(sizeQuiet) +
                    L"/" + std::to_wstring(kSizeQuietNeed) +
                    L"\uFF0C\u9759\u9ED8 " + std::to_wstring(quiet) + L"s" +
                    (slow ? L"\uFF0830-60\u5206\u949F\u6BB5\uFF0C\u6BCF15\u79D2\u5237\u65B0\uFF09" : std::wstring()) +
                    (zero.empty() ? std::wstring() :
                     L"\uFF0C0 \u5B57\u8282\uFF1A" + zeroTxt));

        // ALL required images must be freshly written. A loose
        // "3 fresh + 10s quiet" rule let stale images from a previous run
        // satisfy the count when DNA had errored out after a few files.
        const bool done = allNonEmpty &&
                          sizeQuiet >= kSizeQuietNeed &&
                          freshN == (int)need.size();
        if (done) {
            // Final re-read: never hand a half-written / 0-byte image to the
            // zip step, even if DNA re-opened one right at the verdict moment.
            const auto confirm = collectOutputImgs(proj, outDir);
            bool confirmed = true;
            for (const auto& s : need) {
                auto it = confirm.find(s);
                std::error_code e;
                if (it == confirm.end() ||
                    !isFresh(s, it->second, baseline) ||
                    (fs::file_size(it->second, e) == 0) || e) {
                    confirmed = false;
                    break;
                }
            }
            if (!confirmed) {
                warn(L"\u5224\u5B9A\u77AC\u95F4\u4ECD\u6709 0 \u5B57\u8282 / \u975E\u672C\u6B21\u5199\u51FA\u7684\u955C\u50CF\uFF0C\u7EE7\u7EED\u7B49\u5F85 DNA \u5199\u5B8C");
                sizeQuiet = 0;             // require a full fresh stability window
                stamped = false;
                continue;
            }
            info(L"\u5224\u5B9A\u6253\u5305\u5B8C\u6210\uFF1A" + std::to_wstring(need.size()) +
                 L" \u4E2A\u5FC5\u9700\u955C\u50CF\u5747\u975E\u7A7A\u3001\u5927\u5C0F\u4E0E\u4FEE\u6539\u65F6\u95F4\u8FDE\u7EED " +
                 std::to_wstring(kSizeQuietNeed) +
                 L" \u79D2\u672A\u53D8\u5316\uFF0C\u4E14\u4E3A\u672C\u6B21\u65B0\u5199\u51FA");
            out = confirm;
            return true;
        }
        if (el > 60 * 60) {
            err(L"\u7B49\u5F85\u6253\u5305\u8D85\u65F6\uFF081 \u5C0F\u65F6\uFF09\uFF1A\u8F93\u51FA\u76EE\u5F55\u4E2D\u672A\u51FA\u73B0 " +
                std::to_wstring(need.size()) +
                L" \u4E2A\u975E\u7A7A\u4E14\u5927\u5C0F\u7A33\u5B9A\u7684\u65B0\u955C\u50CF");
            out = m;
            return false;
        }
    }
}

// ---------------------------------------------------------------- step 17
std::wstring step17(const fs::path& tools, const fs::path& zipPath) {
    step(17, L"adb \u63A8\u9001 DSU Sideloader \u5B89\u88C5\u5305\uFF0C\u5E76\u5728\u624B\u673A\u5B58\u50A8\u521B\u5EFA HyperGSI \u76EE\u5F55\u540E\u590D\u5236\u538B\u7F29\u5305");

    std::vector<fs::path> apks;
    std::error_code ec;
    for (fs::directory_iterator it(tools, ec), end; !ec && it != end; it.increment(ec))
        if (lowerAscii(it->path().extension().wstring()) == L".apk")
            apks.push_back(it->path());
    std::sort(apks.begin(), apks.end(), [](const fs::path& a, const fs::path& b) {
        const std::wstring la = lowerAscii(a.filename().wstring());
        const std::wstring lb = lowerAscii(b.filename().wstring());
        const bool pa = la.find(L"dsu") != std::wstring::npos ||
                        la.find(L"sideload") != std::wstring::npos;
        const bool pb = lb.find(L"dsu") != std::wstring::npos ||
                        lb.find(L"sideload") != std::wstring::npos;
        if (pa != pb) return pa;
        return a < b;
    });

    if (!apks.empty() && g_adb.ok) {
        info(L"\u63A8\u9001 DSU Sideloader \u5B89\u88C5\u5305\uFF1A" + apks.front().filename().wstring());
        printPathFixNote();
        const std::wstring localApk = toolLocalPath(apks.front());
        info(L"  \u5B89\u88C5\u5305\u7EDD\u5BF9\u8DEF\u5F84\uFF1A" + localApk);
        const auto r = adbCmd(L"push " + localApk + L" /sdcard/",
                              600000);
        if (r.out.size() > 400) println(acpToWide(r.out.substr(0, 400)) + L" ...");
        else println(acpToWide(r.out));
    } else if (!apks.empty()) {
        warn(L"\u627E\u5230\u5B89\u88C5\u5305\u4F46 adb \u672A\u5C31\u7EEA\uFF0C\u8BF7\u624B\u52A8\u5B89\u88C5\uFF1A" + apks.front().wstring());
    } else {
        warn(L"tools/ \u4E0B\u672A\u627E\u5230 DSU Sideloader \u5B89\u88C5\u5305\uFF08\u540E\u7EED\u4F1A\u8865\u5145\uFF09\uFF0C\u8BF7\u81EA\u884C\u5B89\u88C5\u8BE5\u5E94\u7528");
    }
    readLine(L"\u8BF7\u5728\u624B\u673A\u4E0A\u5B8C\u6210 DSU Sideloader \u5B89\u88C5\u540E\uFF0C\u6309\u56DE\u8F66\u7EE7\u7EED\uFF1A");

    if (!g_adb.ok) probeAdb(false);
    if (!g_adb.ok) {
        err(L"\u4ECD\u65E0\u5DF2\u6388\u6743 adb \u8BBE\u5907\uFF0C\u8DF3\u8FC7\u81EA\u52A8\u63A8\u9001\uFF1B\u8BF7\u624B\u52A8\u628A " +
            toolLocalPath(zipPath) +
            L" \u590D\u5236\u5230\u624B\u673A /sdcard/HyperGSI/ \u4E0B");
        return L"\uFF08\u672A\u81EA\u52A8\u63A8\u9001\uFF09 /sdcard/HyperGSI/" + zipPath.filename().wstring();
    }

    const auto ls = adbCmd(L"shell ls /sdcard/");
    std::set<std::string> names;
    {
        std::istringstream is(ls.out);
        std::string line;
        while (std::getline(is, line)) {
            line = trimAscii(line);
            if (line.empty()) continue;
            std::istringstream ls2(line);
            std::string n;
            ls2 >> n;
            if (!n.empty()) names.insert(n);
        }
    }
    std::string folder = "HyperGSI";
    if (names.count(folder)) {
        for (int i = 1;; ++i) {
            const std::string c = "HyperGSI" + std::to_string(i);
            if (!names.count(c)) { folder = c; break; }
        }
    }
    const std::wstring wfolder = acpToWide(folder);
    adbCmd(L"shell mkdir -p /sdcard/" + wfolder);
    info(L"\u5DF2\u521B\u5EFA\u624B\u673A\u76EE\u5F55\uFF1A/sdcard/" + wfolder);

    const std::wstring localZip = toolLocalPath(zipPath);
    info(L"  \u538B\u7F29\u5305\u7EDD\u5BF9\u8DEF\u5F84\uFF1A" + localZip);
    const auto push = adbCmd(
        L"push " + localZip + L" /sdcard/" + wfolder + L"/",
        1800000);
    if (push.timedOut) warn(L"adb push \u8D85\u65F6\uFF0C\u8BF7\u786E\u8BA4\u538B\u7F29\u5305\u662F\u5426\u5B8C\u6574\u4F20\u8F93");
    if (push.out.size() > 400) println(acpToWide(push.out.substr(0, 400)) + L" ...");
    else println(acpToWide(push.out));
    const std::wstring remote =
        L"/sdcard/" + wfolder + L"/" + zipPath.filename().wstring();
    info(L"\u5DF2\u628A\u538B\u7F29\u5305\u590D\u5236\u5230\u624B\u673A\uFF1A" + remote);
    return remote;
}

// ---------------------------------------------------------------- cmdline
std::vector<std::wstring> parseCmdLine() {
    std::vector<std::wstring> out;
    const wchar_t* p = GetCommandLineW();
    if (!p) return out;
    while (*p) {
        while (*p == L' ' || *p == L'\t') ++p;
        if (!*p) break;
        std::wstring tok;
        if (*p == L'"') {
            ++p;
            while (*p && *p != L'"') tok += *p++;
            if (*p == L'"') ++p;
        } else {
            while (*p && *p != L' ' && *p != L'\t') tok += *p++;
        }
        out.push_back(tok);
    }
    return out;
}

fs::path resolveProject(const std::vector<std::wstring>& args) {
    if (args.size() >= 2 && !args[1].empty() && args[1][0] != L'-') {
        fs::path p(args[1]);
        if (fs::is_directory(p)) return p;
        warn(L"\u53C2\u6570\u7ED9\u51FA\u7684\u5DE5\u7A0B\u76EE\u5F55\u4E0D\u5B58\u5728\uFF1A" + p.wstring());
    }
    std::vector<fs::path> dirs;
    std::error_code ec;
    const fs::path base = L"./tools/DNA";
    if (fs::exists(base, ec)) {
        for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec) &&
                it->path().filename().wstring().rfind(L"DNA_", 0) == 0)
                dirs.push_back(it->path());
    }
    if (!dirs.empty()) {
        std::sort(dirs.begin(), dirs.end());
        println(L"\u68C0\u6D4B\u5230\u5DF2\u6709 DNA \u5DE5\u7A0B\uFF1A");
        for (size_t i = 0; i < dirs.size(); ++i)
            println(L"  [" + std::to_wstring(i + 1) + L"] " + dirs[i].wstring());
        const std::wstring a = readLine(L"\u8BF7\u9009\u62E9\u5DE5\u7A0B\u7F16\u53F7\uFF08\u9ED8\u8BA4 1\uFF09\uFF1A");
        const int pick = parseInt(wideToUtf8(sanitizeCode(a)));
        const size_t idx = (pick >= 1 && pick <= (int)dirs.size())
                               ? (size_t)(pick - 1) : 0;
        return dirs[idx];
    }
    const std::wstring a =
        readLine(L"\u8BF7\u8F93\u5165 DNA \u5DE5\u7A0B\u76EE\u5F55\uFF08\u5982 ./tools/DNA/DNA_test\uFF09\uFF1A");
    fs::path p(a);
    if (fs::is_directory(p)) return p;
    err(L"\u5DE5\u7A0B\u76EE\u5F55\u65E0\u6548\uFF1A" + p.wstring());
    return {};
}

} // namespace


// ---------------------------------------------------------------- resume state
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
        const size_t q = line.find('=');
        if (q == std::string::npos) continue;
        const std::string k = line.substr(0, q), v = line.substr(q + 1);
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
    return r;
}

inline bool ask(const State& s) {
    println(L"[\u6062\u590D] \u68C0\u6D4B\u5230\u4E0A\u6B21\u8FD0\u884C\u672A\u5B8C\u6210\uFF1A" + describe(s));
    println(L"      \u8BB0\u5F55\u6587\u4EF6\uFF1A" + kFile.wstring());
    println(L"      \u5982\u679C\u4E2D\u65AD\u53D1\u751F\u5728 port.exe\uFF0C\u91CD\u65B0\u70B9\u51FB\u4E3B\u7A0B\u5E8F\u4E5F\u4F1A\u63D0\u793A\u662F\u5426\u7EED\u8DD1");
    const std::wstring a = readLine(
        L"\u662F\u5426\u4ECE\u4E2D\u65AD\u5904\u7EE7\u7EED\uFF1F\uFF08\u56DE\u8F66=\u7EE7\u7EED\uFF0C\u8F93\u5165 n = \u4ECE\u7B2C\u4E00\u6B65\u91CD\u65B0\u5F00\u59CB\uFF09\uFF1A");
    return !(a == L"n" || a == L"N");
}

} // namespace resume

int g_curStep = 0;

// Lowercase an ASCII string (file-scope: usable before identityFix is defined).
inline std::string asciiLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Does the source package actually ship a super.img (as opposed to merely
// being detected dynamic from adb props of an already-flashed phone)?
inline bool siHasSuper(const fs::path&, const std::vector<fs::path>& inputs) {
    for (const auto& p : inputs) {
        const std::wstring n = lowerAscii(p.filename().wstring());
        if (n == L"super.img" || n == L"super_empty.img") return true;
    }
    return false;
}

// Does the TARGET phone use dynamic partitions? Reads what probeAdb() already
// fetched; unknown -> true (conservative, never tell the user to force-fit).
bool gateTargetDynamic() {
    if (const char* e = std::getenv("HP_DEVICE_DYNAMIC"); e && *e)
        return (std::string(e) == "1" || asciiLower(e) == "true");
    for (const auto& kv : g_adb.props) {
        const std::string key = asciiLower(wideToUtf8(kv.first));
        const std::string val = asciiLower(kv.second);
        if (key.find("dynamic_partitions") != std::string::npos)
            return (val == "true" || val == "1");
        if (val.find("/dev/block/mapper/") == 0) return true;
    }
    if (!g_adb.props.empty()) return false;    // probed, no marker -> static
    const char* e = std::getenv("HP_DEVICE_DYNAMIC");
    if (e && *e) return (std::string(e) == "1" || std::string(e) == "true");
    return true;
}

// ---------------------------------------------------------------- source API
// -- Verified partition-layout -> Android version table (see AOSP docs) --
// Source: AOSP "Partition layout" / Treble / product partition docs.
//   * Before Android 8.0 : framework + drivers both in /system, NO /vendor.
//   * Android 8.0 (API 26): Treble splits SoC stuff out into /vendor.
//   * Android 9   (API 28): /product partition introduced.
//   * Android 10  (API 29): dynamic partitions (system/vendor/product/odm
//                           become logical volumes inside "super").
//   * Android 11  (API 30): /system_ext introduced.
// So the SET of partitions a ROM ships is a lower/upper bound on its API:
//   only system                      -> API <= 25 (Android 7.1 and older)
//   system + vendor, no product      -> API 26..27 (Android 8.x)
//   + product, all static (no super) -> API 28..29 (Android 9 / 10-upgrade)
//   dynamic partitions (super)       -> API >= 29 (Android 10+)
// The HARD RULE: a ported package's Android API must be >= the receiving
// phone's first_api_level (ro.product.first_api_level). An older package
// cannot be force-fitted, and a dynamic-partition package must never be
// pushed onto a phone that has no dynamic partitions. When the API tier is
// too low we MERGE the extra partitions into /system/system so the package
// still installs on the older phone.
namespace srcApi {

// Layout inferred from the partition set actually present in the project.
enum class Layout {
    Empty = 0,      // nothing usable yet
    SystemOnly,     // system only                      -> API <= 25
    VendorNoProd,   // system + vendor, no product      -> API 26..27
    ProductStatic,  // + product, no super              -> API 28..29
    Dynamic,        // super / logical partitions       -> API >= 29
};

// One partition's own declaration, e.g. vendor/build.prop:
//   ro.build.version.sdk=26 / ro.product.first_api_level=26
struct Evidence {
    int sdk = 0;         // ro.build.version.sdk
    int firstApi = 0;    // ro.product.first_api_level / ro.board.api_level
    int strongest = 0;   // best API this partition claims
    fs::path from;
};

struct Info {
    Layout layout = Layout::Empty;
    int apiLo = 0, apiHi = 0;   // inclusive range implied by the layout
    int srcFirstApi = 0;        // strongest first_api_level found in the package
    int srcSdk = 0;             // strongest ro.build.version.sdk found
    bool dynamic = false;
    std::vector<std::wstring> present, missing;
    std::vector<Evidence> evi;
    std::wstring summary;
};

inline std::wstring layoutName(Layout l) {
    switch (l) {
        case Layout::SystemOnly:    return L"system-only";
        case Layout::VendorNoProd:  return L"vendor-no-product";
        case Layout::ProductStatic: return L"product-static";
        case Layout::Dynamic:       return L"dynamic";
        default:                    return L"empty";
    }
}

// A partition counts as present when its directory exists in the project or
// its .img sits in DNA_input (pre-unpack state).
inline bool partPresent(const fs::path& proj, const std::vector<fs::path>& inputs,
                        const std::wstring& name) {
    std::error_code ec;
    if (fs::is_directory(proj / name, ec)) return true;
    ec.clear();
    for (const auto& p : inputs)
        if (lowerAscii(p.filename().wstring()) == name + L".img") return true;
    return false;
}

inline bool hasDynamicImage(const std::vector<fs::path>& inputs) {
    for (const auto& p : inputs) {
        const std::wstring n = lowerAscii(p.filename().wstring());
        if (n == L"super.img" || n == L"super_empty.img") return true;
    }
    return false;
}

// ro.boot.dynamic_partitions / ro.boot.slot_suffix style marker: a logical
// partition mount path or a super block device seen on the target phone.
inline bool dynamicFromProps(const std::map<std::wstring, std::string>& props) {
    for (const auto& kv : props) {
        const std::string v = asciiLower(kv.second);
        if (asciiLower(wideToUtf8(kv.first)).find("dynamic_partitions") != std::string::npos) {
            if (v == "true" || v == "1") return true;
        }
        if (asciiLower(wideToUtf8(kv.first)).find("virtual_ab") != std::string::npos && v == "true") return true;
        if (v.find("/dev/block/mapper/") == 0) return true;
        if (v.find("dm-") == 0) return true;
    }
    return false;
}

// Read ONE build.prop for API evidence. Vendor is the most trustworthy source:
// on Treble devices vendor/build.prop carries the vendor-side SDK/first_api.
inline Evidence readEvidence(const fs::path& p) {
    Evidence e;
    std::string raw;
    if (!readBytes(p, raw)) return e;
    e.from = p;
    for (const auto& l : splitRaw(raw)) {
        const std::string body = trimAscii(l.body);
        if (body.empty() || body[0] == '#') continue;
        const size_t q = body.find('=');
        if (q == std::string::npos) continue;
        const std::string k = asciiLower(body.substr(0, q));
        const int v = parseInt(body.substr(q + 1));
        if (k == "ro.build.version.sdk") { if (v > 0) e.sdk = v; }
        else if (k == "ro.product.first_api_level" ||
                 k == "ro.board.api_level" ||
                 k == "ro.vendor.api_level") { if (v > 0) e.firstApi = v; }
    }
    e.strongest = e.firstApi > 0 ? e.firstApi : e.sdk;
    return e;
}

// Collect API evidence from EVERY build.prop in the project (vendor included),
// so the layout inference is cross-checked against what the ROM itself says.
inline std::vector<Evidence> collectEvidence(const fs::path& proj) {
    std::vector<Evidence> out;
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator
             it(proj, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) &&
            lowerAscii(it->path().filename().wstring()) == L"build.prop")
            files.push_back(it->path());
        ec.clear();
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        Evidence e = readEvidence(f);
        if (e.strongest > 0) out.push_back(e);
    }
    return out;
}

// ---- mi_ext ownership probe (unpack the image, do NOT trust the name) -----
// A mi_ext folder/image exists on BOTH MIUI 14 and HyperOS, so the name alone
// cannot tell them apart. Read the content instead:
//   * DNA already unpacked it      -> <proj>/mi_ext/... or system/mi_ext/...
//   * PD / raw image left an .img  -> unpack it with unpackimg next to the
//     manifest, then read the same prop files.
// Returns true when a HyperOS marker was found IN mi_ext itself.
enum class MiExtVerdict { Absent = 0, HyperOS = 1, NotHyperOS = 2, Unreadable = 3 };

inline bool propBytesLookHyper(const std::string& bytes) {
    const std::string low = lowerStr(bytes);
    const char* kA[] = { "ro.mi.os.version", "ro.mi.os.version.incremental",
                         "ro.mi.os.version.name", "ro.system.build.version.os" };
    for (const char* k : kA)
        if (low.find(k) != std::string::npos) return true;
    // "incremental=OS1.0.3.0.UNCNFAL" style value without the os.* key
    if (low.find("=os") != std::string::npos) return true;
    return false;
}

inline bool propBytesLookMiui(const std::string& bytes) {
    const std::string low = lowerStr(bytes);
    return low.find("ro.miui.version") != std::string::npos ||
           low.find("ro.miui.ui.version") != std::string::npos;
}

inline MiExtVerdict scanMiExtTree(const fs::path& root, bool& hyper, bool& miui,
                                  std::wstring& hit) {
    static const wchar_t* kRel[] = {
        L"etc/build.prop", L"system/etc/build.prop",
        L"product/etc/build.prop", L"system_ext/etc/build.prop" };
    bool any = false;
    for (const wchar_t* rel : kRel) {
        const fs::path f = root / rel;
        std::error_code ec;
        if (!fs::is_regular_file(f, ec)) continue;
        ec.clear();
        std::string bytes;
        if (!readBytes(f, bytes)) continue;
        any = true;
        if (!hyper && propBytesLookHyper(bytes)) { hyper = true; hit = f.wstring(); }
        if (!miui && propBytesLookMiui(bytes)) { miui = true; }
    }
    if (hyper) return MiExtVerdict::HyperOS;
    if (any) return MiExtVerdict::NotHyperOS;
    return MiExtVerdict::Unreadable;
}

inline MiExtVerdict miExtProbe(const fs::path& proj,
                               const std::vector<fs::path>& inputs,
                               std::wstring& detail) {
    std::error_code ec;
    bool hyper = false, miui = false;
    // 1) already unpacked on disk (DNA "unpack fully into folders", or step 11)
    for (const wchar_t* rel : { L"mi_ext", L"system/mi_ext" }) {
        const fs::path d = proj / rel;
        if (!fs::is_directory(d, ec)) { ec.clear(); continue; }
        ec.clear();
        std::wstring hit;
        const MiExtVerdict v = scanMiExtTree(d, hyper, miui, hit);
        if (v == MiExtVerdict::HyperOS) {
            detail = std::wstring(L"\u76EE\u5F55 ") + d.wstring() +
                     L"\uFF08\u547D\u4E2D " + hit + L"\uFF09";
            return MiExtVerdict::HyperOS;
        }
        if (v == MiExtVerdict::NotHyperOS) {
            detail = std::wstring(L"\u76EE\u5F55 ") + d.wstring() +
                     L"\u5185\u5BB9\u662F MIUI\uFF0C\u4E0D\u662F HyperOS";
            return MiExtVerdict::NotHyperOS;
        }
    }
    // 2) only an image: unpack it next to the manifest, then read it
    bool hasImg = false;
    for (const auto& p : inputs)
        if (lowerAscii(p.filename().wstring()) == L"mi_ext.img") hasImg = true;
    if (!hasImg && fs::is_regular_file(proj / L"mi_ext.img", ec)) hasImg = true;
    ec.clear();
    if (!hasImg) return MiExtVerdict::Absent;
    const fs::path outDir = proj / L"mi_ext";
    if (!fs::is_directory(outDir, ec)) {
        ec.clear();
        // Never unpack implicitly here: DNA is an interactive GUI step in this
        // project (see useDNA.cpp). Asking the caller to run it keeps this
        // probe free of a second, hidden DNA instance fighting over proj.
        detail = std::wstring(L"\u53EA\u627E\u5230 mi_ext.img\uFF0C\u8FD8\u6CA1\u89E3\u5305\uFF08PD \u7ED3\u675F\u540E\u8BF7\u7528 DNA \u628A\u5B83\u89E3\u5230 ") +
                 outDir.wstring() + L"\uFF0C\u6216\u76F4\u63A5\u89E3\u5F7B\u5230\u76EE\u5F55\uFF09";
        return MiExtVerdict::Unreadable;
    }
    ec.clear();
    std::wstring hit;
    const MiExtVerdict v = scanMiExtTree(outDir, hyper, miui, hit);
    if (v == MiExtVerdict::HyperOS) {
        detail = std::wstring(L"\u89E3\u5305 mi_ext.img \u540E\u547D\u4E2D ") + hit;
        return MiExtVerdict::HyperOS;
    }
    if (v == MiExtVerdict::NotHyperOS) {
        detail = std::wstring(L"\u89E3\u5305 mi_ext.img \u540E\u5185\u5BB9\u662F MIUI\uFF0C\u4E0D\u662F HyperOS\uFF08") +
                 outDir.wstring() + L"\uFF09";
        return MiExtVerdict::NotHyperOS;
    }
    detail = std::wstring(L"mi_ext.img \u5DF2\u89E3\u5305\u5230 ") + outDir.wstring() +
             L"\uFF0C\u4F46\u91CC\u9762\u627E\u4E0D\u5230\u53EF\u8BFB\u7684 build.prop";
    return MiExtVerdict::Unreadable;
}

inline Info detect(const fs::path& proj, const std::vector<fs::path>& inputs,
                   const std::map<std::wstring, std::string>& adbProps) {
    Info i;
    i.evi = collectEvidence(proj);
    for (const auto& e : i.evi) {
        if (e.firstApi > i.srcFirstApi) i.srcFirstApi = e.firstApi;
        if (e.sdk > i.srcSdk) i.srcSdk = e.sdk;
    }
    const bool dyn = hasDynamicImage(inputs) || dynamicFromProps(adbProps);
    const bool system  = partPresent(proj, inputs, L"system");
    const bool vendor  = partPresent(proj, inputs, L"vendor");
    const bool product = partPresent(proj, inputs, L"product");
    i.dynamic = dyn;
    if (dyn) {
        i.layout = Layout::Dynamic;
        i.apiLo = 29; i.apiHi = 0;              // open-ended upwards
    } else if (!system && !vendor && !product) {
        i.layout = Layout::Empty;
    } else if (!system) {
        // Vendor without a system half is not a portable ROM layout at all.
        i.layout = Layout::Empty;
    } else if (!vendor && !product) {
        i.layout = Layout::SystemOnly;
        i.apiLo = 0; i.apiHi = 25;
    } else if (vendor && !product) {
        i.layout = Layout::VendorNoProd;
        i.apiLo = 26; i.apiHi = 27;
    } else {
        i.layout = Layout::ProductStatic;
        i.apiLo = 28; i.apiHi = 29;
    }
    // Cross-check with what the ROM declares about itself. Evidence wins when
    // it disagrees with the layout heuristic (e.g. a vendor-less Android 8
    // GSI, or an Android 10 build still shipping without a product image).
    if (i.srcFirstApi > 0) {
        if (i.srcFirstApi > i.apiHi) i.apiHi = i.srcFirstApi;
        if (i.apiLo > 0 && i.srcFirstApi < i.apiLo) i.apiLo = i.srcFirstApi;
    } else if (i.srcSdk > 0 && i.srcSdk > i.apiHi) {
        i.apiHi = i.srcSdk;
    }
    // Android 7.1 and older ship ONLY system (vendor came in with API 26,
    // product with API 28), so "system" is the sole required partition here.
    for (const auto& n : {L"system",
                          L"system_ext", L"mi_ext"})
        if (partPresent(proj, inputs, n)) i.present.push_back(n);
    for (const auto& n : {L"system"})
        if (!partPresent(proj, inputs, n)) i.missing.push_back(n);
    std::wstring ps;
    for (size_t k = 0; k < i.present.size(); ++k) {
        if (k) ps += L"/";
        ps += i.present[k];
    }
    std::wstring range;
    if (i.apiHi == 0) range = std::to_wstring(i.apiLo) + L"+";
    else if (i.apiLo == 0) range = L"<= " + std::to_wstring(i.apiHi);
    else range = std::to_wstring(i.apiLo) + L".." + std::to_wstring(i.apiHi);
    std::wstring parts = ps.empty() ? std::wstring(L"none") : ps;
    parts += i.dynamic ? L", dynamic" : L", static";
    i.summary = layoutName(i.layout) + L" (API " + range + L", parts: " + parts + L")";
    if (i.srcFirstApi > 0 || i.srcSdk > 0) {
        std::wstring ev;
        for (const auto& e : i.evi) {
            if (!ev.empty()) ev += L" ";
            ev += e.from.filename().wstring() + L":sdk" +
                  std::to_wstring(e.sdk) + L"/first" +
                  std::to_wstring(e.firstApi);
        }
        i.summary += L" [prop first=" + std::to_wstring(i.srcFirstApi) +
                     L" sdk=" + std::to_wstring(i.srcSdk) + L" " + ev + L"]";
    } else {
        i.summary += L" [prop: none, layout-only]";
    }
    return i;
}

// ---- per-partition merge preconditions -------------------------------------
// A partition may ONLY be folded into /system/system when the RECEIVING phone's
// first_api_level predates that partition, i.e. the parcel really cannot be
// flashed as a separate image on that phone (AOSP partition introduction):
//   vendor   introduced in API 26 (Android 8.0) -> fold when target <= 25
//   product  introduced in API 28 (Android 9)   -> fold when target <= 27
//   system_ext introduced in API 29 (Android 10)-> fold when target <= 28
// The user's rule "vendor merges only when first_api<=25" is the vendor line.
//
// Source-vs-target is a SEPARATE check and must never be silently repaired by
// merging: if the package itself needs a newer Android than the phone shipped
// with, foldNone() reports it and main() aborts.
inline int partIntroApi(const std::wstring& n) {
    if (n == L"vendor") return 26;
    if (n == L"product") return 28;
    if (n == L"system_ext") return 29;
    return 100;
}
inline bool foldAllowedFor(int tgtFirstApi, const std::wstring& n) {
    return tgtFirstApi > 0 && tgtFirstApi < partIntroApi(n);
}
// Lowest API the package can still run on: the strongest first_api_level it
// declares itself, else the floor implied by its partition layout.
inline int srcMinApi(const Info& i) {
    if (i.srcFirstApi > 0) return i.srcFirstApi;
    return i.apiLo;
}
// Why folding <part> onto a target at <tgtFirstApi> is not allowed.
inline std::wstring foldBlockReason(int tgtFirstApi, const std::wstring& n,
                                    int srcMin) {
    if (tgtFirstApi <= 0)
        return n + L": target first_api_level unknown, refuse to guess";
    if (srcMin > 0 && srcMin >= partIntroApi(n))
        return n + L": source package already requires API " +
               std::to_wstring(srcMin) + L" (>= " + n +
               L" introduction API " + std::to_wstring(partIntroApi(n)) +
               L"), it cannot be folded into system";
    if (tgtFirstApi >= partIntroApi(n))
        return n + L": target first_api_level=" + std::to_wstring(tgtFirstApi) +
               L" already has a dedicated " + n + L" partition (since API " +
               std::to_wstring(partIntroApi(n)) + L"), keep it separate";
    return std::wstring();
}

// What must be folded into /system/system for this source layout.
inline std::vector<std::wstring> mergePlan(Layout l) {
    switch (l) {
        case Layout::VendorNoProd:  return {L"vendor"};
        case Layout::ProductStatic: return {L"vendor", L"product"};
        default:                    return {};
    }
}
inline bool needsMerge(Layout l) { return !mergePlan(l).empty(); }

} // namespace srcApi

static srcApi::Info g_srcInfo;    // set in main(); source-package layout/API tier
static std::vector<std::wstring> g_mergePlan;   // decided by the first_api gate

// --------------------------------------------------------------- real merge
// Fold a top-level partition directory into /system/system, then get it out of
// the way so DNA cannot pack it as a separate image. Contents win over
// system/system's own files (vendor/product override framework/res/app).
static bool foldPartitionIntoSystem(const fs::path& proj, const std::wstring& part,
                                   const IoDirs& io) {
    const fs::path src = proj / part;
    const fs::path dst = proj / L"system" / L"system";
    std::error_code ec;
    if (!fs::is_directory(src, ec)) {
        warn(L"  [merge] " + part + L" dir missing, skip");
        return false;
    }
    fs::create_directories(dst, ec);
    if (ec) {
        err(L"  [merge] create " + dst.wstring() + L" failed: " + acpToWide(ec.message()));
        return false;
    }
    size_t added = 0, replaced = 0;
    mergeDir(src, dst, added, replaced);
    info(L"  [merge] " + part + L" -> system/system: added " +
         std::to_wstring(added) + L", replaced " +
         std::to_wstring(replaced) + L" files");

    // Move the folded directory out of the project (same trick as the
    // system_ext legacy merge) instead of deleting it: recoverable.
    const fs::path bak = io.in.empty() ? proj / (L"_merged_" + part)
                                       : io.in / (L"__merged_" + part);
    fs::remove_all(bak, ec);
    ec.clear();
    std::rename(src.string().c_str(), bak.string().c_str());
    if (fs::exists(src, ec)) {
        fs::remove_all(src, ec);      // rename across devices: fall back to delete
        info(L"  [merge] " + part + L" removed (cross-device)");
    } else {
        info(L"  [merge] " + part + L" moved out: " + bak.wstring());
    }
    // A leftover DNA_input/<part>.img would let DNA re-emit the partition.
    if (!io.in.empty()) {
        for (fs::directory_iterator it(io.in, ec), end; it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            if (lowerAscii(it->path().filename().wstring()) != part + L".img") continue;
            const fs::path dead = io.in / (L"__" + part + L"_merged__.img");
            fs::remove_all(dead, ec);
            ec.clear();
            std::rename(it->path().string().c_str(), dead.string().c_str());
            if (fs::exists(it->path(), ec)) fs::remove(it->path(), ec);
            info(L"  [merge] neutralized input img: " + it->path().filename().wstring());
            ec.clear();
        }
        ec.clear();
    }
    return true;
}

// Run the first_api-driven merge BEFORE DNA packs images. Idempotent: a second
// call finds no vendor/product directory and becomes a no-op, so --resume 16
// after a completed merge stays correct.
static int runSrcApiMerge(const fs::path& proj, bool dry) {
    if (g_mergePlan.empty()) {
        info(L"  [merge] plan empty, layout kept");
        return 0;
    }
    std::error_code ec;
    if (!fs::is_directory(proj / L"system" / L"system", ec)) {
        err(L"  [merge] system/system missing, unpack first");
        return 1;
    }
    if (dry) {
        for (const auto& m : g_mergePlan)
            info(L"  [merge] dry-run: " + m + L" -> system/system");
        return 0;
    }
    const IoDirs io = resolveIoDirs(proj);
    int failed = 0;
    for (const auto& m : g_mergePlan) {
        if (!foldPartitionIntoSystem(proj, m, io)) ++failed;
    }
    if (failed) {
        err(L"  [merge] " + std::to_wstring(failed) +
            L" partition(s) failed, packing aborted");
        return 1;
    }
    info(L"  [merge] done; system/system top dirs:");
    size_t shown = 0;
    for (fs::directory_iterator it(proj / L"system" / L"system", ec), end;
         it != end && shown < 40; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        println(L"      " + it->path().filename().wstring());
        ++shown;
        ec.clear();
    }
    return 0;
}
static std::string g_srcDevCode;  // source ROM codename (missi/ossi...), 1st scan

// ---------------------------------------------------------------- device identity
// The Settings "device model" page is fed by the WHOLE ro.product.* family,
// resolved in the order declared by
//   ro.product.property_source_order=odm,vendor,product,system_ext,system
// i.e. a leftover Xiaomi codename in odm/product beats anything in system.
// Steps 8-10 used to touch only ro.product.mod_device, and step 5 even pastes
// mi_ext's trailing lines into product/etc/build.prop (higher priority).
// Therefore rewrite EVERY build.prop in the project, and also replace the
// source codename tokens inside fingerprint / description / flavor.
namespace identityFix {

// ---- device identity profile: the 14 parameters of bugfix item 3 -----
// fix3 used to ask the user for the ORIGINAL odm.img AFTER the port, then
// overwrite 14 build.prop lines on it. With the system-first property order
// those values must instead be settled DURING the port itself: read them
// from adb / env, and ASK whenever a value is missing or looks like an
// internal codename (ossi / missi / OP6xxxLx). Saved so a resume never asks
// twice; the source ROM's own props are never trusted as target identity.
struct DeviceProfile {
    std::string code, market, model, inc, brand, manu;
    // Build identity of the TARGET phone (e.g. ColorOS on the OnePlus).
    // These must NOT come from the HyperOS/MIUI source package.
    std::string bid, display, desc, fp;
    std::wstring srcMarket, srcModel, srcInc, srcBrand, srcManu;
    std::wstring srcBid, srcDisplay, srcDesc, srcFp;
    bool ready = false;
};
static DeviceProfile g_devProfile;
static const fs::path kIdentityFile = L"./.hp_identity";

static std::string identTrim(const std::string& s) {
    std::string r = trimAscii(s);
    while (!r.empty() && (r.back() == '\r' || r.back() == '\n')) r.pop_back();
    return r;
}
static bool profileLoad(DeviceProfile& p) {
    std::string raw;
    if (!readBytes(kIdentityFile, raw)) return false;
    std::istringstream is(raw);
    std::string ln;
    while (std::getline(is, ln)) {
        ln = identTrim(ln);
        if (ln.empty() || ln[0] == '#') continue;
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
    p.ready = !p.code.empty();
    return p.ready;
}
static void profileSave(const DeviceProfile& p) {
    const std::string s =
        "code="   + p.code   + "\n" + "market=" + p.market + "\n" +
        "model="  + p.model  + "\n" + "inc="    + p.inc    + "\n" +
        "brand="  + p.brand  + "\n" + "manu="   + p.manu   + "\n" +
        "bid="    + p.bid    + "\n" + "display="+ p.display + "\n" +
        "desc="   + p.desc   + "\n" + "fp="     + p.fp     + "\n";
    writeBytes(kIdentityFile, s);
}

struct KV { std::string key, val; };

bool parseKV(const std::string& line, KV& kv) {
    if (line.empty() || line[0] == '#' || line[0] == '!' || line[0] == ' ') return false;
    const size_t q = line.find('=');
    if (q == std::string::npos) return false;
    kv.key = trimAscii(line.substr(0, q));
    kv.val = trimAscii(line.substr(q + 1));
    return !kv.key.empty();
}
std::string lowerCopy(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool endsWith(const std::string& s, const char* suf) {
    const size_t n = std::string(suf).size();
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}
// 0 none / 1 code / 2 marketname / 3 brand / 4 manufacturer / 5 build string
int kindOf(const std::string& key) {
    const std::string k = lowerCopy(key);
    if (k == "ro.product.mod_device" || k == "ro.build.product") return 1;
    if (k == "ro.product.property_source_order") return 0;
    if (k.rfind("ro.product.", 0) == 0) {
        if (endsWith(k, ".marketname")) return 2;
        if (k.find("_for_attestation") != std::string::npos) {
            if (k.find("brand") != std::string::npos) return 3;
            if (k.find("manufacturer") != std::string::npos) return 4;
            return 1;
        }
        if (endsWith(k, ".device") || endsWith(k, ".name") ||
            endsWith(k, ".model") || endsWith(k, ".mod_device")) return 1;
        if (endsWith(k, ".brand")) return 3;
        if (endsWith(k, ".manufacturer")) return 4;
        return 0;
    }
    if (k == "ro.build.fingerprint" || endsWith(k, ".build.fingerprint") ||
        k == "ro.build.description" || endsWith(k, ".build.description") ||
        k == "ro.build.flavor" || endsWith(k, ".build.flavor")) return 5;
    return 0;
}
bool alnumOnly(const std::string& s) {
    if (s.empty()) return false;
    for (const unsigned char c : s) if (!std::isalnum(c)) return false;
    return true;
}
std::string firstAlnumToken(const std::string& s) {
    std::string cur;
    for (const unsigned char c : s) {
        if (std::isalnum(c)) cur += (char)c;
        else if (!cur.empty()) break;
    }
    return cur;
}
std::string fingerprintField(const std::string& s, int idx) {
    std::vector<std::string> f;
    std::string cur;
    for (const char c : s) {
        if (c == '/') { f.push_back(cur); cur.clear(); }
        else cur += c;
    }
    f.push_back(cur);
    return idx >= 0 && idx < (int)f.size() ? f[idx] : std::string();
}
bool validSourceToken(const std::string& t, const std::string& code) {
    if (t.size() < 3 || t.size() > 12 || !alnumOnly(t)) return false;
    if (lowerCopy(t) == lowerCopy(code)) return false;
    static const std::set<std::string> stop = {
        "xiaomi", "qualcomm", "oneplus", "oppo", "realme", "qcom",
        "android", "rel", "user", "userdebug", "release", "keys",
        "arm64", "v8a", "armeabi", "miui", "hyperos", "qssi", "system" };
    return !stop.count(lowerCopy(t));
}
std::string replaceToken(std::string s, const std::string& from,
                         const std::string& to) {
    if (from.empty() || from == to) return s;
    const std::string lo = lowerCopy(from);
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (i + from.size() <= s.size() &&
            lowerCopy(s.substr(i, from.size())) == lo) {
            const bool leftOk = (i == 0) ||
                !std::isalnum((unsigned char)s[i - 1]);
            const bool rightOk = (i + from.size() == s.size()) ||
                !std::isalnum((unsigned char)s[i + from.size()]);
            if (leftOk && rightOk) { out += to; i += from.size(); continue; }
        }
        out += s[i++];
    }
    return out;
}

std::vector<fs::path> allBuildProps(const fs::path& proj) {
    std::vector<fs::path> v;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(proj,
             fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path p = it->path();
        bool skip = false;
        for (const auto& seg : p)
            if (isIoName(seg.wstring())) { skip = true; break; }
        if (skip) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file(ec) &&
            lowerAscii(p.filename().wstring()) == L"build.prop")
            v.push_back(p);
        ec.clear();
    }
    std::sort(v.begin(), v.end());
    return v;
}

std::set<std::string> sourceTokens(const std::vector<fs::path>& props,
                                   const std::string& code) {
    std::set<std::string> tokens;
    for (const auto& p : props) {
        std::string raw;
        if (!readBytes(p, raw)) continue;
        for (const auto& l : splitRaw(raw)) {
            KV kv;
            if (!parseKV(l.body, kv)) continue;
            const int k = kindOf(kv.key);
            std::vector<std::string> cand;
            if (k == 1 || k == 2) cand.push_back(kv.val);
            const std::string key = lowerCopy(kv.key);
            if (endsWith(key, ".build.flavor") || key == "ro.build.flavor")
                cand.push_back(firstAlnumToken(kv.val));
            if (endsWith(key, ".build.description") ||
                key == "ro.build.description")
                cand.push_back(firstAlnumToken(kv.val));
            if (endsWith(key, ".build.fingerprint") ||
                key == "ro.build.fingerprint")
                cand.push_back(firstAlnumToken(fingerprintField(kv.val, 1)));
            for (const auto& t : cand)
                if (validSourceToken(t, code)) tokens.insert(t);
        }
    }
    return tokens;
}

// A GSI-style source build.prop often has NO unprefixed ro.product.model
// (only ro.product.system.model=missi). With
//   ro.product.property_source_order=odm,vendor,product,system_ext,system
// the phone then falls back to the ORIGINAL vendor's
// ro.product.vendor.model=ossi and Settings shows "ossi". Besides rewriting
// every prefixed key, make sure the plain keys exist in system/product too.
int ensureGenericIdentity(const std::vector<fs::path>& props,
                          const std::string& code, const std::string& market) {
    static const char* kKeys[] = {
        "ro.product.model", "ro.product.marketname", "ro.product.device",
        "ro.product.name", "ro.product.mod_device", "ro.build.product" };
    int added = 0;
    for (const auto& p : props) {
        const std::wstring wp = lowerAscii(p.wstring());
        const bool isSystem = wp.find(L"/system/") != std::wstring::npos ||
                              wp.find(L"/system_ext/") != std::wstring::npos;
        const bool isProduct = wp.find(L"/product/") != std::wstring::npos;
        if (!isSystem && !isProduct) continue;
        std::string raw;
        if (!readBytes(p, raw)) continue;
        auto lines = splitRaw(raw);
        std::set<std::string> have;
        for (const auto& l : lines) {
            KV kv;
            if (parseKV(l.body, kv)) {
                have.insert(lowerCopy(kv.key));
                if (kindOf(kv.key) == 1 && g_srcDevCode.empty() &&
                    validSourceToken(kv.val, code)) g_srcDevCode = kv.val;
            }
        }
        bool changed = false;
        for (const char* k : kKeys) {
            if (have.count(k)) continue;
            const std::string val = (std::string(k).find("marketname") !=
                                     std::string::npos) ? market : code;
            const std::string eol = dominantEol(lines);
            if (!lines.empty() && lines.back().eol.empty()) lines.back().eol = eol;
            lines.push_back({std::string(k) + "=" + val, eol});
            have.insert(k);
            ++added; changed = true;
            println(L"    " + p.filename().wstring() + L": +" +
                    acpToWide(std::string(k) + "=" + val));
        }
        if (changed && writeBytes(p, joinRaw(lines)))
            info(L"  \u5DF2\u8865\u9F50\u901A\u7528\u8BBE\u5907\u8EAB\u4EFD\u952E\uFF1A" + p.wstring());
    }
    return added;
}


// ---------------------------------------------------------------- system-first
static const char* kSystemFirstOrder =
    "system,system_ext,product,vendor,odm";

std::wstring topSeg(const fs::path& proj, const fs::path& p) {
    const fs::path r = p.lexically_relative(proj);
    if (r.empty() || r.begin() == r.end()) return L"";
    return lowerAscii(r.begin()->wstring());
}
// Only these partitions are shipped in the DSU zip / repacked images.
// vendor and odm belong to the ORIGINAL phone and are NOT replaced.
bool isPackedPart(const fs::path& proj, const fs::path& p) {
    const std::wstring t = topSeg(proj, p);
    return t == L"system" || t == L"system_ext" ||
           t == L"product"  || t == L"mi_ext";
}
bool isSystemMain(const fs::path& proj, const fs::path& p) {
    const std::wstring t = topSeg(proj, p);
    if (t != L"system") return false;
    const std::wstring w = lowerAscii(p.filename().wstring());
    (void)w;
    // Prefer system/system/build.prop when both exist.
    return true;
}
fs::path systemMainProp(const fs::path& proj,
                        const std::vector<fs::path>& props) {
    fs::path best;
    for (const auto& p : props) {
        if (!isSystemMain(proj, p)) continue;
        const std::wstring w = lowerAscii(p.wstring());
        if (!best.empty() && w.find(L"/system/system/") == std::wstring::npos)
            continue;
        if (best.empty() || w.find(L"/system/system/") != std::wstring::npos)
            best = p;
    }
    return best;
}
bool setPropLine(std::vector<Line>& lines, const std::string& key,
                 const std::string& val, int& shown) {
    bool found = false, changed = false;
    for (auto& l : lines) {
        KV kv;
        if (!parseKV(l.body, kv)) continue;
        if (lowerCopy(kv.key) != lowerCopy(key)) continue;
        found = true;
        if (kv.val == val) continue;
        const std::string old = l.body;
        l.body = kv.key + "=" + val;
        ++shown; changed = true;
        println(std::wstring(L"    ") + acpToWide(old) + L"  ->  " + acpToWide(l.body));
    }
    if (!found) {
        const std::string eol = dominantEol(lines);
        if (!lines.empty() && lines.back().eol.empty()) lines.back().eol = eol;
        lines.push_back({key + "=" + val, eol});
        println(std::wstring(L"    +") + acpToWide(key + "=" + val));
        ++shown; changed = true;
    }
    return changed;
}
// (1) Make the GSI's own system partition win the ro.product.* resolution.
int setSystemFirstOrder(const fs::path& proj,
                        const std::vector<fs::path>& props,
                        const std::wstring& tag) {
    int n = 0, shown = 0;
    for (const auto& p : props) {
        if (!isPackedPart(proj, p)) continue;
        std::string raw;
        if (!readBytes(p, raw)) continue;
        auto lines = splitRaw(raw);
        bool has = false;
        for (const auto& l : lines) {
            KV kv;
            if (parseKV(l.body, kv) &&
                lowerCopy(kv.key) == "ro.product.property_source_order")
                { has = true; break; }
        }
        if (!has && p != systemMainProp(proj, props)) continue;
        if (setPropLine(lines, "ro.product.property_source_order",
                        kSystemFirstOrder, shown)) {
            if (writeBytes(p, joinRaw(lines))) ++n;
        }
    }
    info(tag + L"\uFF1A\u5DF2\u628A ro.product.property_source_order \u8BBE\u4E3A " +
         acpToWide(kSystemFirstOrder) +
         L"\uFF08system \u4F18\u5148\uFF1B\u6D89\u53CA " + std::to_wstring(n) + L" \u4E2A\u6253\u5305\u5206\u533A\u6587\u4EF6\uFF09");
    return n;
}
// (2) Make the system partition's own identity correct.
// A build string taken from the TARGET phone is authoritative, but when the
// same unpacked pack is re-targeted (bugfix "one pack, many devices") it may
// still carry the previous device code or a source-side codename (missi/ossi).
// Replace only those tokens; the Android version, build id, date and keys are
// preserved byte-for-byte.
static std::string targetBuildValue(const std::vector<fs::path>& props,
                                    const std::string& code,
                                    const std::string& v) {
    if (v.empty()) return v;
    std::string r = v;
    const std::set<std::string> tok = sourceTokens(props, code);
    for (const auto& t : tok) r = replaceToken(r, t, code);
    if (!g_srcDevCode.empty() && g_srcDevCode != code &&
        !tok.count(g_srcDevCode))
        r = replaceToken(r, std::string(g_srcDevCode), code);
    return r;
}

int ensureSystemIdentity(const fs::path& proj,
                         const std::vector<fs::path>& props,
                         const std::string& code, const std::string& market,
                         bool doBrand, const std::string& brand,
                         const std::string& manu, const std::wstring& tag,
                         const DeviceProfile& prof) {
    const fs::path p = systemMainProp(proj, props);
    if (p.empty()) {
        warn(tag + L"\uFF1A\u672A\u627E\u5230 system \u5206\u533A build.prop\uFF0C\u8DF3\u8FC7 system \u8EAB\u4EFD\u8865\u9F50");
        return 0;
    }
    std::string raw;
    if (!readBytes(p, raw)) return 0;
    auto lines = splitRaw(raw);
    int shown = 0, n = 0;
    auto put = [&](const char* k, const std::string& v) {
        if (setPropLine(lines, k, v, shown)) ++n;
    };
    put("ro.product.system.device", code);
    put("ro.product.system.model", code);
    put("ro.product.system.name", code);
    put("ro.product.system.marketname", market);
    if (doBrand && !brand.empty()) put("ro.product.system.brand", brand);
    if (doBrand && !manu.empty()) put("ro.product.system.manufacturer", manu);
    // Plain keys: set before partition mapping, so they win on any AOSP build.
    // fix3's 14 lines, mapped to keys the SYSTEM partition can actually
    // provide. odm.* / ro.odm.* stay on the phone and are covered by the
    // system-first property order instead of being rewritten here.
    const std::string model = prof.model.empty() ? code : prof.model;
    put("ro.product.model", model);
    put("ro.product.marketname", market);
    put("ro.product.device", code);
    put("ro.product.name", code);
    put("ro.product.mod_device", code);
    put("ro.build.product", code);
    put("ro.product.name_for_attestation", code);
    put("ro.product.device_for_attestation", code);
    put("ro.product.model_for_attestation", code);
    if (!prof.brand.empty()) {
        put("ro.product.brand_for_attestation", prof.brand);
        put("ro.product.brand", prof.brand);
    }
    if (!prof.manu.empty()) {
        put("ro.product.manufacturer_for_attestation", prof.manu);
        put("ro.product.manufacturer", prof.manu);
    }
    // Build identity: the TARGET phone's own values. The source package's
    // HyperOS/MIUI incremental/id/description/fingerprint must NOT survive.
    if (!prof.inc.empty())
        put("ro.build.version.incremental",
            targetBuildValue(props, code, prof.inc));
    if (!prof.bid.empty())
        put("ro.build.id", targetBuildValue(props, code, prof.bid));
    if (!prof.display.empty())
        put("ro.build.display.id", targetBuildValue(props, code, prof.display));
    if (!prof.desc.empty())
        put("ro.build.description", targetBuildValue(props, code, prof.desc));
    if (!prof.fp.empty())
        put("ro.build.fingerprint", targetBuildValue(props, code, prof.fp));
    if (n && writeBytes(p, joinRaw(lines)))
        info(tag + L"\uFF1Asystem \u4E3B build.prop \u5DF2\u8865\u9F50/\u7EA0\u6B63 " +
             std::to_wstring(n) + L" \u884C\u8EAB\u4EFD\u952E\uFF1A" + p.wstring());
    return n;
}

// Simulate Android's ro.product.model resolution. Plain keys are set first,
// then ro.product.property_source_order partitions are visited in order and
// ro.product.<part>.model is mapped to ro.product.model (first wins).
std::string resolvedModel(const fs::path& proj,
                          const std::vector<fs::path>& props) {
    std::string order;
    std::map<std::string, std::string> plain;
    std::map<std::wstring, std::map<std::string, std::string>> per;
    const fs::path sys = systemMainProp(proj, props);
    for (const auto& p : props) {
        std::string raw;
        if (!readBytes(p, raw)) continue;
        const std::wstring part = topSeg(proj, p);
        const bool fromSystem = (p == sys);
        for (const auto& l : splitRaw(raw)) {
            KV kv;
            if (!parseKV(l.body, kv)) continue;
            const std::string k = lowerCopy(kv.key);
            if (k == "ro.product.property_source_order" && fromSystem &&
                order.empty()) order = kv.val;
            if (k.rfind("ro.product.", 0) != 0) continue;
            if (k == "ro.product.property_source_order") continue;
            if (k.find('.', 11) == std::string::npos) {
                if (fromSystem && !plain.count(k)) plain[k] = kv.val;
                continue;
            }
            const std::string suffix = k.substr(k.find('.', 11) + 1);
            if (!per[part].count(suffix)) per[part][suffix] = kv.val;
        }
    }
    if (order.empty()) order = "odm,vendor,product,system_ext,system";
    auto pm = plain.find("ro.product.model");
    if (pm != plain.end() && !pm->second.empty()) return pm->second;
    std::string cur;
    for (size_t i = 0; i <= order.size(); ++i) {
        if (i == order.size() || order[i] == ',') {
            const std::wstring w(cur.begin(), cur.end());
            auto it = per.find(lowerAscii(w));
            if (it != per.end()) {
                auto m = it->second.find("model");
                if (m != it->second.end() && !m->second.empty())
                    return m->second;
            }
            cur.clear();
        } else cur += order[i];
    }
    return {};
}
bool orderIsSystemFirst(const fs::path& proj,
                        const std::vector<fs::path>& props) {
    const fs::path sys = systemMainProp(proj, props);
    if (sys.empty()) return false;
    std::string raw;
    if (!readBytes(sys, raw)) return false;
    for (const auto& l : splitRaw(raw)) {
        KV kv;
        if (parseKV(l.body, kv) &&
            lowerCopy(kv.key) == "ro.product.property_source_order")
            return kv.val == kSystemFirstOrder;
    }
    return false;
}

struct Issue { std::wstring file; std::string line; };

// Audit ONLY the identity family. Brand/manufacturer/abi/version keys are
// deliberately excluded (oplus / Xiaomi / 202604 are all legitimate).
int audit(const std::vector<fs::path>& props, const std::string& code,
          const std::set<std::string>& tokens, std::vector<Issue>& out,
          const fs::path& proj, const std::string* expectModel = nullptr) {
    const std::string wantModel = expectModel ? *expectModel : code;
    int n = 0;
    for (const auto& p : props) {
        // vendor / odm stay on the phone and are NOT shipped; a leftover
        // ossi there is harmless once system is first in the source order.
        if (!isPackedPart(proj, p)) continue;
        std::string raw;
        if (!readBytes(p, raw)) continue;
        for (const auto& l : splitRaw(raw)) {
            KV kv;
            if (!parseKV(l.body, kv)) continue;
            const int k = kindOf(kv.key);
            bool bad = false;
            if (k == 1) {
                const std::string kl = lowerCopy(kv.key);
                // Only the plain key carries the operator-confirmed model;
                // ro.product.system.model / *_for_attestation stay == code.
                const bool isModel = (kl == "ro.product.model");
                bad = (kv.val != (isModel ? wantModel : code));
            }
            else if (k == 2 || k == 5) {
                const std::string lo = lowerCopy(kv.val);
                for (const auto& t : tokens)
                    if (lo.find(lowerCopy(t)) != std::string::npos) { bad = true; break; }
            }
            if (!bad) continue;
            ++n;
            if (out.size() < 12)
                out.push_back({p.wstring(), l.body});
        }
    }
    return n;
}

// A value is "unclear" when it is empty, an OPPO board codename, or a
// short all-lowercase internal codename (ossi / missi). Those must never be
// silently accepted as the target device's market name or model.
static bool unclearValue(const std::string& v) {
    if (v.empty()) return true;
    if (looksBoardCode(v)) return true;
    bool hasDigit = false, hasUpper = false;
    for (const unsigned char c : v) {
        if (c >= '0' && c <= '9') hasDigit = true;
        else if (c >= 'A' && c <= 'Z') hasUpper = true;
        else if (!((c >= 'a' && c <= 'z') || c == ' ' || c == '-' ||
                   c == '_' || c == '.')) return false;   // punctuation: trust it
    }
    if (!hasDigit && !hasUpper && v.size() <= 8) return true;
    return false;
}

// env override -> adb (first clear value among the candidate keys).
static std::string autoRead(const char* env,
                            const std::vector<std::wstring>& keys,
                            std::wstring& src) {
    if (env) {
        if (const char* e = std::getenv(env)) {
            const std::string v = trimAscii(e);
            if (!v.empty() && !unclearValue(v)) {
                src = std::wstring(L"\u73AF\u5883\u53D8\u91CF ") + acpToWide(env);
                return v;
            }
        }
    }
    for (const auto& k : keys) {
        const std::string v = trimAscii(adbGetProp(k));
        if (!v.empty() && !unclearValue(v)) {
            src = std::wstring(L"adb ") + k;
            return v;
        }
    }
    return std::string();
}

// Ask only when the auto value is unclear (or a re-confirm was requested).
// HP_IDENTITY_ASSUME=1 suppresses every prompt for unattended test runs.
static std::string askIdent(const std::wstring& label, const std::string& cur,
                            const std::string& fallback, bool ask,
                            bool assume, std::wstring& src) {
    if (ask && !assume) {
        for (int i = 0; i < 3; ++i) {
            const std::wstring prompt =
                label + (cur.empty()
                    ? std::wstring(L"\uFF1A\u672A\u80FD\u81EA\u52A8\u8BFB\u53D6\uFF0C\u8BF7\u8F93\u5165\uFF08\u56DE\u8F66\u7528\u9ED8\u8BA4\u503C ") + acpToWide(fallback) + L"\uFF09\uFF1A"
                    : std::wstring(L"\uFF1A\u81EA\u52A8\u8BFB\u5230 ") + acpToWide(cur) +
                      L"\uFF08\u56DE\u8F66\u786E\u8BA4\uFF0C\u6216\u8F93\u5165\u65B0\u503C\uFF09\uFF1A");
            const std::wstring a = readLine(prompt);
            if (a.empty()) break;
            const std::string v = trimAscii(wideToUtf8(a));
            if (!v.empty()) { src = L"\u624B\u52A8\u8F93\u5165"; return v; }
        }
    }
    if (!cur.empty()) return cur;
    src = L"\u9ED8\u8BA4\u503C";
    return fallback;
}

// The exact 14 lines of bugfix item 3, expanded with the confirmed values.
static void print14(const DeviceProfile& p) {
    const std::string brand = p.brand.empty() ? std::string("Xiaomi") : p.brand;
    const std::string manu  = p.manu.empty()  ? std::string("Xiaomi") : p.manu;
    const std::string name  = p.market.empty() ? p.code : p.market;
    const std::string model = p.model.empty()  ? p.code : p.model;
    const std::string inc   = p.inc;
    struct R { const char* k; std::string v; };
    const std::vector<R> rows = {
        {"ro.product.odm.brand",                       brand},
        {"ro.product.odm.device",                      p.code},
        {"ro.product.odm.manufacturer",                manu},
        {"ro.product.odm.marketname",                  name},
        {"ro.product.odm.name",                        p.code},
        {"ro.product.brand_for_attestation",           brand},
        {"ro.product.name_for_attestation",            p.code},
        {"ro.product.device_for_attestation",          p.code},
        {"ro.product.manufacturer_for_attestation",    manu},
        {"ro.odm.build.version.incremental",           inc},
        {"ro.product.manufacturer",                    manu},
        {"ro.product.brand",                           brand},
        {"ro.product.model",                           model},
        {"ro.product.name",                            p.code}
    };
    println(std::wstring(L"  ---- 14 \u884C\u8BBE\u5907\u53C2\u6570\u6838\u5BF9\u8868\uFF08\u5BF9\u5E94 bugfix \u7B2C 3 \u9879\uFF09----"));
    for (const auto& r : rows)
        println(std::wstring(L"    ") + acpToWide(std::string(r.k) + "=" + r.v));
    println(L"  \u5176\u4E2D odm.* / ro.odm.* \u7531\u539F\u673A odm \u4FDD\u7559\uFF0C\u4E0D\u968F\u5305\u5237\u5165\uFF1B\u4E0B\u9762\u4F1A\u628A plain \u952E\u4E0E *_for_attestation \u5199\u8FDB system \u4E3B build.prop\uFF0C\u914D system \u4F18\u5148\u7684\u5C5E\u6027\u6E90\u987A\u5E8F\u751F\u6548");
    // Extra 5 lines: the TARGET phone's build identity, not the source ROM's.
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
    println(L"  \u8BFB\u53D6\u65F6\u673A\uFF1A\u5237\u5165 / DSU \u5B89\u88C5\u4E4B\u524D\u7684\u539F\u673A\uFF08adb shell getprop ro.build.version.incremental \u7B49\uFF09\uFF1B\u5DF2\u5237\u8FC7\u79FB\u690D\u5305\u5219\u8BF7\u624B\u52A8\u8F93\u5165");
}

static void fillBuildAuto(DeviceProfile& p);

static void fillAuto(DeviceProfile& p) {
    static const std::vector<std::wstring> kMarket = {
        L"ro.product.marketname", L"ro.product.odm.marketname",
        L"ro.product.vendor.marketname", L"ro.product.system.marketname" };
    static const std::vector<std::wstring> kModel = {
        L"ro.product.model", L"ro.product.odm.model", L"ro.product.vendor.model" };
    static const std::vector<std::wstring> kInc = {
        L"ro.build.version.incremental", L"ro.odm.build.version.incremental",
        L"ro.vendor.build.version.incremental" };
    static const std::vector<std::wstring> kBrand = {
        L"ro.product.brand", L"ro.product.odm.brand", L"ro.product.system.brand" };
    static const std::vector<std::wstring> kManu = {
        L"ro.product.manufacturer", L"ro.product.odm.manufacturer",
        L"ro.product.system.manufacturer" };
    p.market = autoRead("HP_DEVICE_MARKETNAME", kMarket, p.srcMarket);
    p.model  = autoRead("HP_DEVICE_MODEL",       kModel,  p.srcModel);
    p.inc    = autoRead("HP_DEVICE_INC",         kInc,    p.srcInc);
    p.brand  = autoRead("HP_IDENTITY_BRAND",     kBrand,  p.srcBrand);
    p.manu   = autoRead("HP_IDENTITY_MANUFACTURER", kManu, p.srcManu);
    fillBuildAuto(p);
}

// Build identity of the TARGET phone (e.g. ColorOS on a OnePlus), read
// BEFORE the DSU / zip is installed: once the ported system boots,
// ro.build.* becomes the SOURCE package's value and must not be trusted.
// Old ./.hp_identity caches (14-line era) lack these keys, so refresh them
// without prompting; an explicit env / adb value still wins.
static void fillBuildAuto(DeviceProfile& p) {
    static const std::vector<std::wstring> kId = {
        L"ro.build.id", L"ro.system.build.id" };
    static const std::vector<std::wstring> kDisplay = {
        L"ro.build.display.id", L"ro.system.build.display.id" };
    static const std::vector<std::wstring> kDesc = {
        L"ro.build.description", L"ro.system.build.description" };
    static const std::vector<std::wstring> kFp = {
        L"ro.build.fingerprint", L"ro.system.build.fingerprint" };
    if (p.inc.empty()) {
        static const std::vector<std::wstring> kInc2 = {
            L"ro.build.version.incremental",
            L"ro.odm.build.version.incremental",
            L"ro.vendor.build.version.incremental" };
        p.inc = autoRead("HP_DEVICE_INC", kInc2, p.srcInc);
    }
    if (p.bid.empty())     p.bid     = autoRead("HP_DEVICE_BUILD_ID", kId, p.srcBid);
    if (p.display.empty()) p.display = autoRead("HP_DEVICE_BUILD_DISPLAY", kDisplay, p.srcDisplay);
    if (p.desc.empty())    p.desc    = autoRead("HP_DEVICE_BUILD_DESC", kDesc, p.srcDesc);
    if (p.fp.empty())      p.fp      = autoRead("HP_DEVICE_BUILD_FP", kFp, p.srcFp);
    // Keep the whole set consistent: a fingerprint from the source package
    // must never be paired with a target incremental. Source-side markers
    // are swapped for the target device code below (rewrite + print14).
}

// Interactive, called once at steps 8-10 (and only if a resume has no cache).
static DeviceProfile& confirmDeviceProfile(const std::wstring& devCode) {
    const std::wstring code = devCode;
    const std::string  cstr = wideToUtf8(code);
    DeviceProfile cached;
    const bool had = profileLoad(cached) && cached.code == cstr;
    const bool reconfirm = std::getenv("HP_IDENTITY_RECONFIRM") != nullptr;
    const bool assume    = std::getenv("HP_IDENTITY_ASSUME")    != nullptr;
    DeviceProfile p;
    p.code = cstr;
    if (had && !reconfirm) {
        p = cached;
        p.code = cstr;
        fillBuildAuto(p);   // old 14-line cache had no build identity
        info(std::wstring(L"  [\u8BBE\u5907\u4FE1\u606F] \u6CBF\u7528\u4E0A\u6B21\u5DF2\u786E\u8BA4\u7684\u53C2\u6570\uFF08./.hp_identity\uFF09\uFF1B\u5982\u9700\u91CD\u65B0\u6838\u5BF9\u8BBE HP_IDENTITY_RECONFIRM=1"));
    } else {
        fillAuto(p);
        info(L"  [\u8BBE\u5907\u4FE1\u606F] \u79FB\u690D\u524D\u5148\u6838\u5BF9 14 \u884C\u53C2\u6570 + 5 \u884C\u6784\u5EFA\u6807\u8BC6\uFF1A\u80FD\u81EA\u52A8\u8BFB\u53D6\u7684\u5C31\u786E\u8BA4\uFF0C\u8BFB\u4E0D\u6E05\u695A\u7684\u624D\u63D0\u95EE\uFF08\u6E90\u5305 build.prop \u91CC\u7684 Xiaomi/missi \u4E0D\u4F1A\u88AB\u5F53\u6210\u76EE\u6807\u673A\u4FE1\u606F\uFF09");
        println(L"  [\u6784\u5EFA\u6807\u8BC6] incremental / id / display.id / description / fingerprint \u5FC5\u987B\u586B\u63A5\u6536\u673A\uFF08\u76EE\u6807\u624B\u673A\uFF09\u7684\u539F\u503C\uFF0C\u4E0D\u662F\u6E90\u5305 HyperOS/MIUI \u7684\u503C");
        println(L"  [\u6784\u5EFA\u6807\u8BC6] \u8BF7\u5728\u5237\u5165 / DSU \u5B89\u88C5\u4E4B\u524D\u8BFB\uFF1Aadb shell getprop ro.build.version.incremental\uFF08\u4EE5\u53CA id / display.id / description / fingerprint\uFF09");
        println(L"  [\u6784\u5EFA\u6807\u8BC6] \u82E5\u624B\u673A\u5DF2\u7ECF\u5237\u8FC7\u79FB\u690D\u5305\uFF0Cadb \u8BFB\u5230\u7684\u4F1A\u662F\u6E90\u5305\u503C\uFF0C\u8BF7\u624B\u52A8\u8F93\u5165\u539F\u673A ColorOS \u7684\u503C\uFF1B\u7559\u7A7A\u5219\u4E0D\u5199\u5165");
        struct F { const wchar_t* label; std::string* val; std::wstring* src;
                   const char* fallback; };
        const std::vector<F> fs = {
            {L"\u8BBE\u5907\u540D\u79F0 (marketname)", &p.market, &p.srcMarket, nullptr},
            {L"\u673A\u5668\u578B\u53F7 (model)",      &p.model,  &p.srcModel,  nullptr},
            {L"\u7CFB\u7EDF\u7248\u672C (incremental)", &p.inc,   &p.srcInc,    ""},
            {L"\u54C1\u724C (brand)",                    &p.brand,  &p.srcBrand,  ""},
            {L"\u5236\u9020\u5546 (manufacturer)",      &p.manu,   &p.srcManu,   ""},
            {L"\u6784\u5EFA ID (ro.build.id)",           &p.bid,   &p.srcBid,    ""},
            {L"\u663E\u793A\u7248\u672C (display.id)",   &p.display, &p.srcDisplay, ""},
            {L"\u6784\u5EFA\u63CF\u8FF0 (description)",  &p.desc,  &p.srcDesc,   ""},
            {L"\u6307\u7EB9 (fingerprint)",              &p.fp,    &p.srcFp,     ""} };
        for (const auto& f : fs) {
            const std::string fb = (f.fallback == nullptr) ? cstr : std::string(f.fallback);
            const bool ask = reconfirm || unclearValue(*f.val);
            *f.val = askIdent(f.label, *f.val, fb, ask, assume, *f.src);
            const std::wstring shown = (*f.val).empty()
                ? std::wstring(L"(\u4E0D\u5199\u5165)") : acpToWide(*f.val);
            println(std::wstring(L"    ") + f.label + L" = " + shown +
                    L"  [\u6765\u6E90 " + *f.src + L"]");
        }
    }
    if (p.market.empty()) p.market = cstr;
    if (p.model.empty())  p.model  = cstr;
    print14(p);
    profileSave(p);
    p.ready = true;
    g_devProfile = p;
    return g_devProfile;
}

// Non-interactive accessor: rewrite() / self-check / packing all use this.
// Loads ./.hp_identity; if missing, auto-fills without ever prompting.
static const DeviceProfile& deviceProfile(const std::wstring& devCode) {
    const std::string cstr = wideToUtf8(devCode);
    if (g_devProfile.ready && g_devProfile.code == cstr) return g_devProfile;
    DeviceProfile cached;
    if (profileLoad(cached) && cached.code == cstr) {
        fillBuildAuto(cached);
        g_devProfile = cached;
    } else {
        DeviceProfile p;
        p.code = cstr;
        fillAuto(p);
        if (p.market.empty()) p.market = cstr;
        if (p.model.empty())  p.model  = cstr;
        p.ready = true;
        g_devProfile = p;
        warn(L"  [\u8BBE\u5907\u4FE1\u606F] \u672A\u627E\u5230\u5DF2\u786E\u8BA4\u7684 14 \u884C\u53C2\u6570\uFF0C\u672C\u6B21\u7528\u81EA\u52A8\u503C\u4E0D\u63D0\u95EE\uFF1B\u5EFA\u8BAE\u4ECE\u7B2C 8 \u6B65\u8DD1\u4E00\u6B21\u4EE5\u5B8C\u6210\u6838\u5BF9");
    }
    g_devProfile.ready = true;
    return g_devProfile;
}

static std::string expectedModel(const std::wstring& devCode) {
    const DeviceProfile& p = deviceProfile(devCode);
    return p.model.empty() ? wideToUtf8(devCode) : p.model;
}
static bool profileReady() { return g_devProfile.ready; }

// Returns number of changed lines. Idempotent: safe to call at step 10 AND
// again before step 16 (which also covers --resume 11..16).
int rewrite(const fs::path& proj, const std::wstring& devCode,
            const std::wstring& tag) {
    if (devCode.empty()) {
        warn(tag + L"\uFF1A\u6CA1\u6709\u673A\u578B\u4EE3\u53F7\uFF0C\u8DF3\u8FC7\u5168\u5206\u533A\u8EAB\u4EFD\u91CD\u5199");
        return 0;
    }
    const std::string code = wideToUtf8(devCode);
    // Use the profile checked at steps 8-10 (or read back from ./.hp_identity
    // on a resume). rewrite() itself NEVER prompts.
    const DeviceProfile& prof = deviceProfile(devCode);
    const std::string market = prof.market.empty() ? code : prof.market;
    const char* eb = std::getenv("HP_IDENTITY_BRAND");
    const char* em = std::getenv("HP_IDENTITY_MANUFACTURER");
    const bool doBrand = !prof.brand.empty() || !prof.manu.empty() ||
                         (eb && *eb) || (em && *em);
    const std::string brand = !prof.brand.empty() ? prof.brand
                            : (eb && *eb ? trimAscii(eb) : std::string());
    const std::string manu  = !prof.manu.empty()  ? prof.manu
                            : (em && *em ? trimAscii(em) : std::string());

    const auto props = allBuildProps(proj);
    info(tag + L"\uFF1A\u626B\u63CF\u5DE5\u7A0B\u5185 " + std::to_wstring(props.size()) +
         L" \u4E2A build.prop\uFF1B\u53EA\u4FEE\u6539\u4F1A\u968F DSU / zip \u5237\u5165\u7684 system / system_ext / product");
    info(tag + L"\uFF1A\u76EE\u6807\u673A\u578B\u4EE3\u53F7 = " + devCode +
         L"\uFF0C\u5E02\u573A\u540D\u79F0 = " + acpToWide(market) +
         L"\uFF0C\u673A\u5668\u578B\u53F7 = " +
         acpToWide(prof.model.empty() ? code : prof.model) +
         L"\uFF08\u5DF2\u6838\u5BF9\u7684 14 \u884C\u53C2\u6570\uFF09");
    println(L"  [\u5173\u952E] \u539F\u673A vendor / odm \u4E0D\u968F\u5305\u5237\u5165\uFF0C\u91CC\u9762\u7684 ossi \u4E0D\u9700\u8981\u4F60\u63D0\u4F9B\u3001\u4E5F\u4E0D\u9700\u8981\u6539\uFF1B");
    println(L"         \u6539 system \u91CC\u7684 ro.product.property_source_order \u4E3A system \u4F18\u5148\u5373\u53EF\u8986\u76D6\u5B83");
    if (!doBrand)
        warn(tag + L"\uFF1A\u54C1\u724C / \u5236\u9020\u5546\u9ED8\u8BA4\u4FDD\u7559\u539F\u503C\uFF08\u4E0D\u5F71\u54CD\u8BBE\u5907\u578B\u53F7\uFF09\uFF1B\u5982\u9700\u4E00\u5E76\u6539\uFF0C\u8BBE\u7F6E HP_IDENTITY_BRAND / HP_IDENTITY_MANUFACTURER");

    // (1) + (2): the authoritative fix, independent of vendor/odm.
    const int ord = setSystemFirstOrder(proj, props, tag);
    const int sys = ensureSystemIdentity(proj, props, code, market,
                                         doBrand, brand, manu, tag, prof);
    (void)ord; (void)sys;

    std::set<std::string> tokens = sourceTokens(props, code);
    if (!g_srcDevCode.empty() && g_srcDevCode != code && !tokens.count(g_srcDevCode))
        tokens.insert(std::string(g_srcDevCode));
    if (!tokens.empty()) {
        std::wstring t;
        for (const auto& x : tokens) t += (t.empty() ? L"" : L", ") + acpToWide(x);
        info(tag + L"\uFF1A\u8BC6\u522B\u5230\u6E90\u5305\uFF08\u5C0F\u7C73\uFF09\u5185\u90E8\u4EE3\u53F7\uFF1A" + t +
             L"\uFF1B\u5C06\u5728\u6240\u6709 build.prop \u7684\u8EAB\u4EFD\u952E\u4E0E fingerprint/description/flavor \u4E2D\u66FF\u6362\u6389");
    } else {
        warn(tag + L"\uFF1A\u672A\u8BC6\u522B\u5230\u6E90\u5305\u5185\u90E8\u4EE3\u53F7\uFF0C\u4ECD\u4F1A\u628A\u6240\u6709\u8EAB\u4EFD\u952E\u7EDF\u4E00\u4E3A\u76EE\u6807\u503C");
    }

    // Pass 2: rewrite.
    int totalChanged = 0, totalFiles = 0;
    const bool touchVendor =
        (std::getenv("HP_IDENTITY_TOUCH_VENDOR") != nullptr);
    for (const auto& p : props) {
        if (!isPackedPart(proj, p) && !touchVendor) continue;
        std::string raw;
        if (!readBytes(p, raw)) continue;
        auto lines = splitRaw(raw);
        int changed = 0, shown = 0;
        for (auto& l : lines) {
            KV kv;
            if (!parseKV(l.body, kv)) continue;
            const int k = kindOf(kv.key);
            std::string newVal = kv.val;
            if (k == 1) {
                // The operator-confirmed model may differ from the device
                // code; Pass 2 must NOT undo ensureSystemIdentity()'s write.
                newVal = (lowerCopy(kv.key) == "ro.product.model")
                       ? (prof.model.empty() ? code : prof.model) : code;
            }
            else if (k == 2) newVal = market;
            else if (k == 3 && doBrand && !brand.empty()) newVal = brand;
            else if (k == 4 && doBrand && !manu.empty()) newVal = manu;
            else if (k == 5) {
                // ensureSystemIdentity() already wrote the TARGET phone's
                // real description/fingerprint; leave those alone.
                if ((lowerCopy(kv.key) == "ro.build.description" &&
                     !prof.desc.empty() &&
                     kv.val == targetBuildValue(props, code, prof.desc)) ||
                    (lowerCopy(kv.key) == "ro.build.fingerprint" &&
                     !prof.fp.empty() &&
                     kv.val == targetBuildValue(props, code, prof.fp)))
                    continue;
                std::string nv = kv.val;
                for (const auto& t : tokens) nv = replaceToken(nv, t, code);
                // plain ro.build.flavor carries no partition prefix, so its
                // value is a product/device name, not a codename token: only
                // accept the rewrite when it actually matched a known source
                // token or the literal source device code.
                if (kv.key == "ro.build.flavor" || kv.key == "ro.build.description") {
                    const std::string l = lowerCopy(kv.val);
                    bool related = false;
                    for (const auto& t : tokens)
                        if (l.find(lowerCopy(t)) != std::string::npos) { related = true; break; }
                    if (!related && !l.empty() &&
                        l.find(lowerCopy(g_srcDevCode)) == std::string::npos) {
                        warn(L"  [\u8EAB\u4EFD] \u4FDD\u7559\u539F\u503C\uFF0C\u672A\u8BC6\u522B\u4E3A\u6E90\u5305\u4EE3\u53F7\uFF1A" +
                             acpToWide(kv.key + "=" + kv.val));
                        continue;
                    }
                }
                newVal = nv;
            } else continue;
            if (newVal == kv.val) continue;
            const std::string old = l.body;
            l.body = kv.key + "=" + newVal;
            ++changed;
            if (shown < 22) {
                println(L"    " + p.filename().wstring() + L": " +
                        acpToWide(old) + L"  ->  " + acpToWide(l.body));
                ++shown;
            } else if (shown == 22) {
                println(L"    ... \u5176\u4F59\u540C\u7C7B\u4FEE\u6539\u4E0D\u9010\u884C\u6253\u5370");
                ++shown;
            }
        }
        if (!changed) continue;
        if (!writeBytes(p, joinRaw(lines))) {
            err(tag + L"\uFF1A\u5199\u5165\u5931\u8D25 " + p.wstring());
            continue;
        }
        ++totalFiles;
        totalChanged += changed;
        info(tag + L"\uFF1A\u5DF2\u4FDD\u5B58 " + p.wstring() +
             L"\uFF08\u6539\u52A8 " + std::to_wstring(changed) + L" \u884C\uFF09");
    }
    const int added = ensureGenericIdentity(props, code, market);
    if (added > 0)
        info(tag + L"\uFF1A\u8865\u5145\u4E86 " + std::to_wstring(added) +
             L" \u884C\u901A\u7528\u8EAB\u4EFD\u952E");
    const std::string willShow = resolvedModel(proj, allBuildProps(proj));
    info(tag + std::wstring(L"\uFF1A\u6309\u65B0\u7684\u5C5E\u6027\u6E90\u987A\u5E8F\u6A21\u62DF\u89E3\u6790\uFF0C\u8BBE\u5907\u578B\u53F7\u5C06\u663E\u793A = ") +
         (willShow.empty() ? std::wstring(L"-") : acpToWide(willShow)) +
         (willShow == code ? L"\uFF08\u6B63\u786E\uFF09" : L"\uFF08\u4ECD\u4E0D\u5BF9\uFF0C\u8BF7\u6838\u5BF9\uFF09"));
    info(tag + L"\uFF1A\u5B8C\u6210\uFF0C\u5171 " + std::to_wstring(totalFiles) +
         L" \u4E2A\u6587\u4EF6 / " + std::to_wstring(totalChanged) +
         L" \u884C\u8EAB\u4EFD\u5C5E\u6027\u7EDF\u4E00\u4E3A " + devCode);
    return totalChanged;
}

} // namespace identityFix


// ---------------------------------------------------------------- post-port audit
// Runs after all 18 steps. LOCAL build.props are authoritative and fixable;
// adb runtime props are evidence only (the phone usually has NOT rebooted
// into the new system yet when port.exe finishes).
void postPortIdentityCheck(const fs::path& proj, const std::wstring& devCode,
                           bool noPause) {
    println(L"");
    println(L"==================== \u8BBE\u5907\u53C2\u6570\u81EA\u68C0 ====================");
    if (devCode.empty()) {
        warn(L"\u672C\u6B21\u6CA1\u6709\u673A\u578B\u4EE3\u53F7\uFF0C\u8DF3\u8FC7\u81EA\u68C0\uFF08\u5982\u9700\u4FEE\u590D\u8BBE\u5907\u578B\u53F7\u8BF7\u4ECE\u7B2C 8 \u6B65\u7EED\u8DD1\uFF09");
        return;
    }
    const std::string code = wideToUtf8(devCode);
    const auto props = identityFix::allBuildProps(proj);
    const auto tokens = identityFix::sourceTokens(props, code);
    if (!tokens.empty()) {
        std::wstring t;
        for (const auto& x : tokens) t += (t.empty() ? L"" : L", ") + acpToWide(x);
        info(L"\u81EA\u68C0\u8BC6\u522B\u5230\u7684\u6E90\u5305/\u539F\u673A\u5185\u90E8\u4EE3\u53F7\uFF1A" + t +
             L"\uFF08\u8FD9\u4E9B\u503C\u4E0D\u5E94\u51FA\u73B0\u5728\u8BBE\u5907\u578B\u53F7\u91CC\uFF09");
    }
    std::vector<identityFix::Issue> issues;
    const std::string want1 = identityFix::expectedModel(devCode);
    const int localBad =
        identityFix::audit(props, code, tokens, issues, proj, &want1);
    info(L"\u672C\u5730\u5DE5\u7A0B\uFF1A\u626B\u63CF " + std::to_wstring(props.size()) +
         L" \u4E2A build.prop\uFF1B\u53EA\u5BA1\u8BA1\u4F1A\u968F\u5305\u5237\u5165\u7684 system / system_ext / product\uFF0C\u53D1\u73B0 " +
         std::to_wstring(localBad) + L" \u5904\u8EAB\u4EFD\u53C2\u6570\u4E0D\u4E00\u81F4");
    println(L"  vendor / odm \u662F\u539F\u673A\u5206\u533A\u3001\u4E0D\u968F DSU / zip \u5237\u5165\uFF1B\u91CC\u9762\u7684 ossi \u4E0D\u9700\u8981\u4F60\u63D0\u4F9B\uFF0C\u4E5F\u4E0D\u9700\u8981\u4FEE\u6539");
    for (const auto& i : issues)
        println(L"    ! " + i.file + L" : " + acpToWide(i.line));

    // Runtime evidence (read-only). Do NOT treat a stale value as a hard fail.
    int runtimeBad = 0;
    if (g_adb.ok) {
        static const std::vector<std::wstring> rk = {
            L"ro.product.model", L"ro.product.marketname",
            L"ro.product.device", L"ro.product.mod_device",
            L"ro.product.vendor.model", L"ro.product.vendor.device" };
        bool showedHeader = false;
        for (const auto& k : rk) {
            const std::string v = trimAscii(adbGetProp(k));
            if (v.empty()) continue;
            if (!showedHeader) {
                println(L"  [\u8FD0\u884C\u65F6 adb \u5C5E\u6027] \u4EC5\u4F5C\u8BC1\u636E\uFF0C\u65B0\u7CFB\u7EDF\u672A\u91CD\u542F\u524D\u53EF\u80FD\u4ECD\u662F\u65E7\u503C\uFF1A");
                showedHeader = true;
            }
            bool bad = false;
            const std::string lo = identityFix::lowerCopy(v);
            for (const auto& t : tokens)
                if (lo.find(identityFix::lowerCopy(t)) != std::string::npos)
                    { bad = true; break; }
            if (bad) ++runtimeBad;
            println(L"    " + k + L" = " + acpToWide(v) +
                    (bad ? L"  <-- \u4ECD\u662F\u5185\u90E8\u4EE3\u53F7" : std::wstring()));
        }
        if (!showedHeader) warn(L"adb \u5728\u7EBF\u4F46\u672A\u8BFB\u5230\u8BBE\u5907\u5C5E\u6027\uFF0C\u8FD0\u884C\u65F6\u8BC1\u636E\u7565\u8FC7");
    } else {
        warn(L"\u672A\u8FDE\u63A5\u5DF2\u6388\u6743 adb\uFF0C\u8DF3\u8FC7\u8FD0\u884C\u65F6\u5C5E\u6027\u8BFB\u53D6\uFF08\u4EE5\u672C\u5730\u5DE5\u7A0B\u6587\u4EF6\u4E3A\u51C6\uFF09");
    }

    // ---- Authoritative verdict: simulate the runtime resolution ----------
    const bool sysFirst =
        identityFix::orderIsSystemFirst(proj, props);
    const std::string willShow =
        identityFix::resolvedModel(proj, props);
    info(std::wstring(L"\u5C5E\u6027\u6E90\u987A\u5E8F\uFF1A") +
         (sysFirst
             ? L"system \u4F18\u5148\uFF08system,system_ext,product,vendor,odm\uFF09\uFF0C\u7531\u968F\u5305\u5237\u5165\u7684 system/build.prop \u63D0\u4F9B"
             : L"\u4ECD\u662F\u6E90\u5305\u987A\u5E8F\uFF08odm,vendor,product,system_ext,system\uFF09\uFF0C\u539F\u673A vendor \u4F1A\u76D6\u6389 system"));
    info(std::wstring(L"\u6309\u8BE5\u987A\u5E8F\u6A21\u62DF Android \u89E3\u6790\uFF1Aro.product.model = ") +
         (willShow.empty() ? std::wstring(L"-") : acpToWide(willShow)) +
         (willShow == identityFix::expectedModel(devCode) ? L"\uFF08\u8BBE\u5907\u578B\u53F7\u6B63\u786E\uFF09" : L"\uFF08\u8BBE\u5907\u578B\u53F7\u4E0D\u5BF9\uFF09"));

    if (sysFirst && willShow == identityFix::expectedModel(devCode)) {
        info(L"\u8BBE\u5907\u53C2\u6570\u81EA\u68C0\u901A\u8FC7\uFF1Asystem \u4F18\u5148 + system \u8EAB\u4EFD\u952E\u6B63\u786E\uFF1B\u539F\u673A vendor \u91CC\u7684 ossi \u4F1A\u88AB\u8986\u76D6\uFF0C\u4E0D\u9700\u8981\u4F60\u63D0\u4F9B\u6216\u91CD\u5237 vendor");
        if (runtimeBad > 0)
            warn(L"\u5F53\u524D\u624B\u673A\u4ECD\u8FD0\u884C\u65E7\u7CFB\u7EDF\uFF08adb \u8BFB\u5230\u65E7\u503C\u5C5E\u6B63\u5E38\uFF09\uFF1B\u91CD\u65B0 DSU \u5B89\u88C5\u672C\u6B21\u751F\u6210\u7684\u5305\u540E\u751F\u6548");
        (void)noPause;
        return;
    }

    // Only when the system-first path did not take effect: repair locally.
    warn(L"system \u4F18\u5148\u672A\u751F\u6548\u6216\u6A21\u62DF\u578B\u53F7\u4E0D\u5BF9\uFF0C\u5F00\u59CB\u81EA\u52A8\u4FEE\u590D\uFF08\u53EA\u6539\u6253\u5305\u5206\u533A\uFF0C\u65E0\u9700\u63D0\u4F9B vendor\uFF09");
    identityFix::rewrite(proj, devCode, L"\u81EA\u68C0\u81EA\u52A8\u4FEE\u590D");

    const auto props2 = identityFix::allBuildProps(proj);
    const std::string afterShow = identityFix::resolvedModel(proj, props2);
    const bool afterFirst = identityFix::orderIsSystemFirst(proj, props2);
    std::vector<identityFix::Issue> left;
    const std::string want2 = identityFix::expectedModel(devCode);
    const int after = identityFix::audit(props2, code, tokens, left, proj, &want2);
    if (afterFirst && afterShow == identityFix::expectedModel(devCode) && after == 0)
        info(L"\u81EA\u68C0\u590D\u6838\uFF1A\u8BBE\u5907\u578B\u53F7\u5C06\u663E\u793A " + devCode +
             L"\uFF1Bvendor / odm \u4FDD\u6301\u539F\u6837\u5373\u53EF");
    else {
        warn(L"\u81EA\u68C0\u590D\u6838\uFF1A\u4ECD\u6709 " + std::to_wstring(after) +
             L" \u5904\u4E0D\u4E00\u81F4\uFF0C\u6A21\u62DF\u578B\u53F7 = " +
             (afterShow.empty() ? std::wstring(L"-") : acpToWide(afterShow)) +
             L"\uFF1B\u5982\u9700\u624B\u52A8\u8865 odm\uFF0C\u53EF\u5728\u5F00\u53D1\u8005\u9009\u9879 3 \u91CC\u9009\u7B2C 3 \u9879\uFF08\u53EF\u9009\uFF0C\u4E0D\u662F\u5FC5\u9700\uFF09");
        for (const auto& i : left) println(L"    ! " + i.file + L" : " + acpToWide(i.line));
    }
    if (runtimeBad > 0)
        warn(L"\u5F53\u524D\u624B\u673A\u8FD0\u884C\u7684\u4ECD\u662F\u65E7\u5305\uFF08adb \u8BFB\u5230\u5185\u90E8\u4EE3\u53F7\uFF09\uFF1B\u91CD\u65B0 DSU \u5B89\u88C5\u6216\u5237\u5165\u672C\u6B21\u751F\u6210\u7684\u5305\u540E\u518D\u770B\u8BBE\u7F6E\u9875");
    (void)noPause;
}

int main() {
    _setmode(_fileno(stdout), _O_U16TEXT);
    _setmode(_fileno(stdin),  _O_U16TEXT);

    const auto args = parseCmdLine();
    bool noPause = false, fresh = false;
    int resumeArg = 0;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--notepad") g_openNotepad = true;
        else if (args[i] == L"--no-pause") noPause = true;
        else if (args[i] == L"--fresh") fresh = true;
        else if (args[i] == L"--resume" && i + 1 < args.size()) {
            try { resumeArg = std::stoi(wideToUtf8(args[i + 1])); }
            catch (...) { resumeArg = 0; }
        }
    }

    println(L"===== HyperPort \u79FB\u690D\u6B65\u9AA4\uFF1Aport.exe =====");

    const fs::path proj = resolveProject(args);
    if (proj.empty()) { if (!noPause) { print(L"\u6309\u56DE\u8F66\u952E\u9000\u51FA ... "); std::wstring d; std::getline(std::wcin, d); } return 1; }
    const fs::path dnaDir = proj.parent_path();
    const fs::path tools  = L"./tools";
    const fs::path runExe = dnaDir / L"run.exe";
    const fs::path setup  = dnaDir / L"local/set/setup.json";
    const std::wstring projName = proj.filename().wstring();
    const std::wstring userName =
        (projName.rfind(L"DNA_", 0) == 0) ? projName.substr(4) : projName;

    info(L"\u5DE5\u7A0B\u76EE\u5F55\uFF1A" + proj.wstring());
    info(L"\u5DE5\u7A0B\u540D\uFF1A" + userName);
    println(L"\u8BF4\u660E\uFF1A\u6240\u6709\u7528\u8BB0\u4E8B\u672C\u6253\u5F00\u7684\u6B65\u9AA4\u5747\u6309\u7EAF\u6587\u672C\u6587\u4EF6\u5904\u7406\uFF1B\u5982\u9700\u81EA\u52A8\u5F39\u51FA\u8BB0\u4E8B\u672C\uFF0C\u8FD0\u884C\u65F6\u52A0 --notepad");

    // ---- resume decision ----
    resume::State st = resume::load();
    int startStep = 1;
    if (resumeArg > 0) {
        startStep = resumeArg;
        println(L"[\u6062\u590D] \u4E3B\u7A0B\u5E8F\u5DF2\u6307\u5B9A\u4ECE\u7B2C " + std::to_wstring(startStep) +
                L" \u6B65\u7EED\u8DD1\uFF08\u4E0D\u518D\u91CD\u590D\u8BE2\u95EE\uFF09");
    } else if (fresh) {
        println(L"[\u6062\u590D] \u672C\u6B21\u4E3A\u65B0\u6D41\u7A0B\uFF08useDNA \u4EA4\u63A5\uFF09\uFF0C\u4ECE\u7B2C 1 \u6B65\u5F00\u59CB");
        st = resume::State{};
    } else if (st.exists && st.phase == L"PORT" && st.status != L"DONE" &&
               st.status != L"NEW") {
        if (resume::ask(st)) {
            startStep = st.step > 0 ? st.step : 1;
            println(L"[\u6062\u590D] \u5C06\u4ECE\u7B2C " + std::to_wstring(startStep) +
                    L" \u6B65\u7EE7\u7EED\uFF0C\u4E4B\u524D\u7684\u6B65\u9AA4\u8DF3\u8FC7");
        } else {
            println(L"[\u6062\u590D] \u9009\u62E9\u4ECE\u7B2C 1 \u6B65\u91CD\u65B0\u5F00\u59CB\uFF0C\u5DF2\u6E05\u9664\u65E7\u7684\u4E2D\u65AD\u8BB0\u5F55");
            resume::clear();
            st = resume::State{};
        }
    } else if (st.exists && st.status == L"NEW") {
        println(L"[\u6062\u590D] \u4E0A\u6B21\u521A\u542F\u52A8 port.exe\uFF0C\u672C\u6B21\u4ECE\u7B2C 1 \u6B65\u5F00\u59CB");
        st = resume::State{};
    }
    if (startStep > 18) startStep = 18;

    FatalPause fatalPause;
    fatalPause.enabled = !noPause;

    // ---- ADB preflight: first thing the port steps do (read-only) ----
    println(L"");
    probeAdb(true);
    if (!g_adb.ok)
        warn(L"ADB \u4E0D\u53EF\u7528\uFF1A\u672C\u5730\u6587\u4EF6\u7F16\u8F91\u7167\u5E38\u8FDB\u884C\uFF1B\u6B65\u9AA4 9/13/15 \u4F1A\u8BF7\u624B\u52A8\u8F93\u5165\uFF0C\u6B65\u9AA4 17 \u4F1A\u7ED9\u51FA\u624B\u52A8\u590D\u5236\u6307\u5F15");

    // ---- ROM classification: read system/system/build.prop BEFORE steps ----
    // Runs at startup so even --resume 16 shows the HyperOS / MIUI verdict.
    if (fresh) {
        std::error_code fe;
        fs::remove(kRomFile, fe);
        fs::remove(identityFix::kIdentityFile, fe);
        identityFix::g_devProfile = identityFix::DeviceProfile{};
        g_rom = RomFlavorInfo{};
    }
    romFlavorLoad();
    if (g_rom.flavor == RomFlavor::Unknown) {
        readRomFlavor(proj);
        romFlavorSave();
        info(L"[ROM \u8BC6\u522B] \u7ED3\u8BBA\u5DF2\u5199\u5165 ./.hp_rom\uFF0C\u4E2D\u65AD\u7EED\u8DD1\u65F6\u8BFB\u56DE\uFF08\u6D41\u7A0B\u6B63\u5E38\u5B8C\u6210\u540E\u6E05\u9664\uFF09");
    } else {
        info(L"[ROM \u8BC6\u522B] \u4ECE ./.hp_rom \u8BFB\u56DE\u4E0A\u6B21\u7ED3\u8BBA\uFF1A" + romFlavorName(g_rom) +
             L"\uFF1B\u4F9D\u636E\uFF1A" + g_rom.matchedLine);
    }
    // Also print the 5th (VAB) layout verdict on SDK>=30 devices, where
    // prepareLegacyBefore16() would otherwise return early without a word.
    legacyArchLoad();
    detectVirtualAb();
    legacyArchSave();
    println(L"");

    // MIUI source packages cannot be older than API 8.
    if (!checkMiuiApiFloor()) {
        fatalPause.arm();
        return 1;
    }

    // ---- Source-package API gate (BEFORE any editing / packing) ----------
    // Hard rule: the ported package Android API must be >= the receiving
    // phone's first_api_level. The partition SET reveals the source tier, so
    // refuse early instead of packing something that can never boot.
    {
        std::vector<fs::path> srcImgs;
        {
            std::error_code ec;
            for (fs::directory_iterator it(proj, ec), end; it != end; it.increment(ec)) {
                if (ec) { ec.clear(); continue; }
                if (it->is_regular_file(ec)) srcImgs.push_back(it->path());
                ec.clear();
            }
            std::sort(srcImgs.begin(), srcImgs.end());
        }
        const srcApi::Info si = srcApi::detect(proj, srcImgs, g_adb.props);
        g_srcInfo = si;
        info(L"  [\u6E90\u5305\u5B9A\u7EA7] " + si.summary);
        info(L"  [\u6E90\u5305\u5B9A\u7EA7] \u5BF9\u7167\u8868\uFF1A\u4EC5 system => API<=25\uFF08\u5B89\u53537.1\u53CA\u66F4\u65E7\uFF09\uFF1B\u6709 vendor \u65E0 product => API26..27\uFF08\u5B89\u53538.x\uFF09\uFF1B\u6709 product \u4E14\u9759\u6001 => API28..29\uFF08\u5B89\u53539/10\uFF09\uFF1B\u51FA\u73B0 super/\u52A8\u6001\u5206\u533A => API>=29\uFF08\u5B89\u535310+\uFF09");
        if (si.layout == srcApi::Layout::Empty)
            warn(L"  [\u6E90\u5305\u5B9A\u7EA7] \u8FD8\u6CA1\u770B\u5230 system \u5206\u533A\uFF1A\u8BF7\u5148\u628A\u7EBF\u5237\u5305\u89E3\u5F00\u3001\u7528 DNA \u89E3\u51FA\u955C\u50CF\u540E\u518D\u8DD1\uFF0C\u5B9A\u7EA7\u624D\u51C6\u786E");
        const int tgtGate = gateFirstApi();
        const bool tgtDyn = gateTargetDynamic();
        const bool srcDyn = si.dynamic && siHasSuper(proj, srcImgs);
        const int srcMin = srcApi::srcMinApi(si);
        // Re-check with the full-partition evidence from detect(): a
        // vendor/odm build.prop can reveal a lower (broken) MIUI SDK.
        if (!checkMiuiApiFloor(si.srcSdk, srcMin)) {
            fatalPause.arm();
            return 1;
        }
        info(std::wstring(L"  [\u517C\u5BB9\u6027] \u6E90\u5305\u6700\u4F4E\u8981\u6C42 API ") +
             (srcMin > 0 ? std::to_wstring(srcMin)
                         : std::wstring(L"?\uFF08\u65E0 prop \u8BC1\u636E\uFF0C\u53EA\u6309\u5206\u533A\u5E03\u5C40\uFF09")).c_str() +
             L"\uFF0C\u63A5\u6536\u673A first_api_level=" +
             (tgtGate > 0 ? std::to_wstring(tgtGate)
                          : std::wstring(L"?\uFF08\u672A\u8BFB\u5230\uFF09")).c_str() +
             L"\uFF0C\u52A8\u6001\u5206\u533A\uFF1A\u6E90\u5305 " + std::wstring(srcDyn ? L"\u6709" : L"\u65E0") +
             L" / \u624B\u673A " + std::wstring(tgtDyn ? L"\u6709" : L"\u65E0"));
        // Hard rule 1: the package's Android API must be >= the receiving
        // phone's first_api_level. Merging is NOT a downgrade tool: it only
        // folds partitions that predated the phone's API, never repairs a
        // package that is simply too new for the target.
        if (tgtGate > 0 && srcMin > 0 && tgtGate < srcMin) {
            err(L"  [\u517C\u5BB9\u6027] \u4E0D\u901A\u8FC7\uFF1A\u6E90\u5305\u6700\u4F4E\u9700\u8981 API " +
                std::to_wstring(srcMin) + L"\uFF0C\u9AD8\u4E8E\u63A5\u6536\u673A first_api_level=" +
                std::to_wstring(tgtGate) + L"\uFF08" + srcApi::layoutName(si.layout) +
                L"\uFF09\u3002\u8BF7\u6362\u4E0E\u624B\u673A API \u76F8\u5339\u914D\u6216\u66F4\u4F4E\u7684\u6E90\u5305\uFF1B\u672C\u6B21\u4E0D\u4FEE\u6539\u5DE5\u7A0B\u4EFB\u4F55\u6587\u4EF6");
            return 1;
        }
        // Hard rule 2: a dynamic (super) package must never go onto a phone
        // without dynamic partitions -- no amount of merging fixes that.
        if (srcDyn && !tgtDyn) {
            err(L"  [\u517C\u5BB9\u6027] \u4E0D\u901A\u8FC7\uFF1A\u6E90\u5305\u662F\u52A8\u6001\u5206\u533A\uFF08super\uFF09\uFF0C\u63A5\u6536\u673A\u6CA1\u6709\u52A8\u6001\u5206\u533A\uFF0C\u4E0D\u80FD\u786C\u585E\uFF1B\u8BF7\u6539\u7528\u9759\u6001\u5206\u533A\u7684\u6E90\u5305");
            return 1;
        }
        // Merge list: only partitions the target's first_api_level predates.
        g_mergePlan.clear();
        for (const auto& n : {L"vendor", L"product", L"system_ext"}) {
            if (!srcApi::partPresent(proj, srcImgs, n)) continue;
            if (srcApi::foldAllowedFor(tgtGate, n)) {
                g_mergePlan.push_back(n);
                info(std::wstring(L"    [\u5408\u5E76] ") + n +
                     L" -> /system/system\uFF1A\u63A5\u6536\u673A first_api_level=" +
                     std::to_wstring(tgtGate) + L" < " +
                     std::to_wstring(srcApi::partIntroApi(n)) +
                     L"\uFF08" + n + L" \u5F15\u5165\u7248 API " +
                     std::to_wstring(srcApi::partIntroApi(n)) +
                     L"\uFF09\uFF0C\u624B\u673A\u4E0A\u8FD8\u6CA1\u6709\u8FD9\u4E2A\u5206\u533A");
            } else {
                const std::wstring why = srcApi::foldBlockReason(tgtGate, n, srcMin);
                warn(std::wstring(L"    [\u4FDD\u7559] ") + n + L" \u72EC\u7ACB\u5206\u533A\u4E0D\u5408\u5E76\uFF1A" + std::wstring(why));
            }
        }
        if (tgtGate <= 0) {
            // Auto-read failed: ask the operator instead of silently
            // clearing the plan. Empty input still means "no merging".
            info(L"  [\u517C\u5BB9\u6027] \u6CA1\u8BFB\u5230\u63A5\u6536\u673A first_api_level\uFF08adb \u672A\u8FDE\u3001\u5C5E\u6027\u7F3A\u5931\u6216\u8BFB\u53D6\u8D85\u65F6\uFF09\uFF0C\u6539\u4E3A\u624B\u52A8\u8F93\u5165");
            println(L"  \u555C\u7528\u624B\u673A\u67E5\uFF1Aadb shell getprop ro.product.first_api_level");
            println(L"  \u5BF9\u7167\u8868\uFF1A7.0=24\uFF0C7.1=25\uFF0C8.0=26\uFF0C8.1=27\uFF0C9=28\uFF0C10=29\uFF0C11=30\uFF0C12=31\uFF0C13=33\uFF0C14=34\uFF0C15=35\uFF0C16/17=36/37");
            println(L"  \u53EF\u8F93\u5165 1..40 \u5185\u4EFB\u610F\u7EAF\u6574\u6570\uFF08\u542B 13 \u8FD9\u7C7B\u8001 API\uFF0C\u4EE5\u53CA\u672A\u6765\u7684 38/39/40\uFF09\uFF1B\u4E0D\u63A5\u53D7\u5B57\u6BCD\u3001\u5C0F\u6570\u70B9\u3001\u8D1F\u53F7");
            const int manual = askDeviceFirstApi();
            if (manual > 0) {
                g_target.deviceFirstApi = manual;
                g_target.deviceSource =
                    L"\u624B\u52A8\u8F93\u5165\uFF08\u81EA\u52A8\u8BFB\u53D6\u5931\u8D25\uFF09";
                info(L"  [\u517C\u5BB9\u6027] \u91C7\u7528\u624B\u52A8\u503C first_api_level=" +
                     std::to_wstring(manual) + L"\uFF0C\u91CD\u7B97\u5408\u5E76\u6E05\u5355");
                // Recompute the merge list against the manual value.
                g_mergePlan.clear();
                for (const auto& n : {L"vendor", L"product", L"system_ext"}) {
                    if (!srcApi::partPresent(proj, srcImgs, n)) continue;
                    if (srcApi::foldAllowedFor(manual, n)) {
                        g_mergePlan.push_back(n);
                        info(std::wstring(L"    [\u5408\u5E76] ") + n +
                             L" -> /system/system\uFF1A\u624B\u52A8 first_api_level=" +
                             std::to_wstring(manual) + L" < " +
                             std::to_wstring(srcApi::partIntroApi(n)));
                    } else {
                        warn(std::wstring(L"    [\u4FDD\u7559] ") + n +
                             L" \u72EC\u7ACB\u5206\u533A\u4E0D\u5408\u5E76\uFF08\u624B\u52A8\u503C\uFF09\uFF1A" +
                             srcApi::foldBlockReason(manual, n, srcMin));
                    }
                }
            } else {
                warn(L"  [\u517C\u5BB9\u6027] \u672A\u63D0\u4F9B first_api_level\uFF1A\u5408\u5E76\u6E05\u5355\u65E0\u6CD5\u5224\u5B9A\uFF0C\u672C\u6B21\u4E0D\u505A\u4EFB\u4F55\u5408\u5E76\uFF1B\u8BF7\u8FDE\u4E0A adb \u6216\u8BBE HP_DEVICE_FIRST_API \u540E\u91CD\u8DD1");
                g_mergePlan.clear();
            }
        }
        if (g_mergePlan.empty())
            info(L"  [\u517C\u5BB9\u6027] \u901A\u8FC7\uFF1A\u6E90\u5305 API " +
                 (si.apiHi == 0 ? std::to_wstring(si.apiLo) + L"+"
                                : std::to_wstring(si.apiLo) + L".." + std::to_wstring(si.apiHi)) +
                 L" \u9002\u914D\u63A5\u6536\u673A first_api_level=" +
                 std::to_wstring(tgtGate <= 0 ? srcMin : tgtGate) +
                 L"\uFF0C\u4E0D\u9700\u8981\u5408\u5E76\uFF0C\u5206\u533A\u5E03\u5C40\u4FDD\u6301\u4E0D\u53D8");
        else
            info(L"  [\u517C\u5BB9\u6027] \u901A\u8FC7\uFF08\u5E26\u5408\u5E76\uFF09\uFF1A\u6253\u5305\u524D\u4F9D\u6B21\u628A " +
                 std::to_wstring(g_mergePlan.size()) + L" \u4E2A\u5206\u533A\u5E76\u5165 /system/system");
        // ---- HyperOS mi_ext gate (content-based, NOT name-based) ----------
        // MIUI 14 -> HyperOS transition builds carry mi_ext as well, so the
        // name proves nothing; unpacked content decides. A HyperOS package
        // without a genuine mi_ext boots no further than the HyperOS splash.
        {
            std::wstring miExtWhy;
            const srcApi::MiExtVerdict miExtV =
                srcApi::miExtProbe(proj, srcImgs, miExtWhy);
            const bool romHyper =
                (g_rom.flavor == RomFlavor::HyperOS && g_rom.major > 0);
            if (!miExtWhy.empty())
                info(L"  [mi_ext \u5224\u5B9A] " + miExtWhy);
            if (miExtV == srcApi::MiExtVerdict::HyperOS && romHyper) {
                info(L"  [mi_ext] HyperOS mi_ext \u5DF2\u786E\u8BA4\uFF08\u5185\u5BB9\u4E3A HyperOS\uFF0C\u4E0E ROM \u8BC6\u522B\u4E00\u81F4\uFF09");
            } else if (miExtV == srcApi::MiExtVerdict::HyperOS && !romHyper) {
                warn(L"  [mi_ext] mi_ext \u5185\u5BB9\u662F HyperOS\uFF0C\u4F46 ROM \u8BC6\u522B\u662F " +
                     romFlavorName(g_rom) +
                     L"\uFF1AMIUI14 \u8FC7\u6E21\u5305\uFF1F\u8BF7\u5148\u786E\u8BA4\u6E90\u5305\u5230\u5E95\u662F\u54EA\u4E00\u4EE3\uFF0C\u4E0D\u8981\u76F4\u63A5\u7EE7\u7EED");
            } else if (miExtV == srcApi::MiExtVerdict::NotHyperOS && romHyper) {
                err(L"  [mi_ext] \u5DF2\u7EC8\u6B62\uFF1AROM \u8BC6\u522B\u4E3A " + romFlavorName(g_rom) +
                    L"\uFF0C\u4F46 mi_ext \u91CC\u9762\u8BFB\u5230\u7684\u662F MIUI \u5185\u5BB9\uFF08\u7591\u4E3A MIUI14 \u8FC7\u6E21\u5305\uFF09\uFF1A\u6DF7\u7528\u4F1A\u5361\u5728 HyperOS \u5F00\u673A\u753B\u9762\u4E0D\u8FDB\u7CFB\u7EDF\uFF0C\u8BF7\u6362\u5B8C\u6574 HyperOS \u6E90\u5305");
                return 1;
            } else if (miExtV == srcApi::MiExtVerdict::Unreadable && romHyper) {
                err(L"  [mi_ext] \u5DF2\u7EC8\u6B62\uFF1AROM \u8BC6\u522B\u4E3A " + romFlavorName(g_rom) +
                    L"\uFF0C\u4F46 mi_ext \u5185\u5BB9\u8BFB\u4E0D\u51FA\u6765\uFF08" + miExtWhy +
                    L"\uFF09\uFF1A\u672A\u9A8C\u8BC1\u7684 mi_ext \u4E0D\u80FD\u5F53\u4F5C HyperOS \u5206\u533A\u7528\uFF0C\u7F3A\u4E86\u4F1A\u5361\u5728 HyperOS \u753B\u9762\u4E0A");
                return 1;
            } else if (miExtV == srcApi::MiExtVerdict::Absent && romHyper) {
                err(L"  [mi_ext] \u5DF2\u7EC8\u6B62\uFF1AROM \u8BC6\u522B\u4E3A " + romFlavorName(g_rom) +
                    L"\uFF0C\u4F46\u5B8C\u6574\u89E3\u5305\u7ED3\u679C\u91CC\u627E\u4E0D\u5230 mi_ext\uFF08\u76EE\u5F55\u548C mi_ext.img \u90FD\u6CA1\u6709\uFF09\uFF1A" +
                    L"HyperOS \u7F3A mi_ext \u4F1A\u76F4\u63A5\u5361\u5728\u5F00\u673A\u753B\u9762\u4E0D\u8FDB\u7CFB\u7EDF\uFF0C\u8BF7\u5148\u6392\u9664\u89E3\u5305\u4E0D\u5B8C\u6574\u6216\u5DE5\u7A0B\u76EE\u5F55\u9009\u9519\uFF1B" +
                    L"\u786E\u9700\u5F3A\u884C\u7EE7\u7EED\u53EF\u8BBE HP_MIEXT_REQUIRED=0\uFF08\u4EC5\u4F9B\u8BCA\u65AD\uFF0C\u4E0D\u4FDD\u8BC1\u80FD\u5F00\u673A\uFF09");
                return 1;
            } else {
                info(L"  [mi_ext] \u975E HyperOS \u6E90\u5305\uFF08" + romFlavorName(g_rom) +
                     L"\uFF09\uFF0Cmi_ext \u4E0D\u4F5C\u5F3A\u5236\u8981\u6C42");
            }
        }
        // Cross-check the layout against the identified ROM version
        if ((si.layout == srcApi::Layout::SystemOnly ||
             si.layout == srcApi::Layout::VendorNoProd) && g_rom.major > 0) {
            warn(L"  [\u7248\u672C\u6838\u5BF9] \u5206\u533A\u5E03\u5C40\u662F " + si.summary +
                 L"\uFF0C\u5C5E\u4E8E\u5B89\u53537.1\u53CA\u66F4\u65E7\uFF0F\u5B89\u53538.x \u90A3\u4E00\u4EE3\uFF0C\u4F46\u6E90\u5305\u8BC6\u522B\u4E3A " +
                 romFlavorName(g_rom) + L"\uFF1B\u8BE5\u4EE3\u673A\u578B\u4E0D\u53EF\u80FD\u9884\u88C5\u8FD9\u4E2A\u7248\u672C\uFF0C\u8BF7\u6838\u5BF9\u6E90\u5305\u662F\u5426\u9009\u9519\u6216\u89E3\u5305\u65F6\u6DF7\u4E86\u76EE\u5F55");
        }
        if (!g_mergePlan.empty()) {
            std::wstring list;
            for (size_t k = 0; k < g_mergePlan.size(); ++k) {
                if (k) list += L" + ";
                list += g_mergePlan[k];
            }
            info(L"  [merge plan] fold before packing: " + list +
                 L" -> /system/system (target first_api_level=" +
                 std::to_wstring(tgtGate) + L")");
        } else {
            info(L"  [merge plan] empty: no folding");
        }
    }

    // ---- Pre-step: put pre-edit source images into the input folder ----
    const IoDirs io = resolveIoDirs(proj);
    println(L"\n[\u6574\u7406] \u786e\u8ba4 input / output \u6587\u4ef6\u5939");
    println(L"  input\uFF08\u7F16\u8F91\u524D\u955C\u50CF\uFF09\uFF1A" + io.in.wstring());
    println(L"  output\uFF08\u6253\u5305\u7ED3\u679C\uFF09  \uFF1A" + io.out.wstring());
    {
        size_t moved = 0;
        const std::vector<std::wstring> six = {
            L"system.img", L"vendor.img", L"system_ext.img",
            L"mi_ext.img", L"product.img", L"odm.img" };
        for (const auto& n : six) {
            const fs::path src = proj / n;
            if (!fs::exists(src)) continue;
            const fs::path dst = io.in / n;
            std::error_code ec;
            if (fs::exists(dst)) fs::remove(dst, ec);
            ec.clear();
            fs::rename(src, dst, ec);
            if (ec) {
                ec.clear();
                fs::copy_file(src, dst,
                              fs::copy_options::overwrite_existing, ec);
                if (!ec) fs::remove(src, ec);
                ec.clear();
            }
            if (!fs::exists(src)) {
                ++moved;
                println(L"    -> " + n + L" \u5DF2\u79FB\u5165 " + io.inName);
            } else {
                warn(L"\u79FB\u52A8\u5931\u8D25\uFF0C\u4ECD\u7559\u5728\u5DE5\u7A0B\u6839\u76EE\u5F55\uFF1A" + std::wstring(n));
            }
        }
        if (moved)
            info(L"\u5DF2\u628A " + std::to_wstring(moved) +
                 L" \u4E2A\u7F16\u8F91\u524D\u955C\u50CF\u5F52\u5165 " + io.inName);
        else
            info(L"\u5DE5\u7A0B\u6839\u76EE\u5F55\u65E0\u9057\u7559\u955C\u50CF\uFF08\u5E94\u5DF2\u5728 input \u6587\u4EF6\u5939\u4E2D\uFF09");
    }

    // Hoisted state shared across step groups (restored from checkpoint on resume).
    fs::path miProp, prodProp, zipPath;
    bool legacyFlash = false;
    std::string kMarker;
    std::wstring devCode, remoteZip;
    if (!st.code.empty())   devCode   = st.code;
    if (!st.zipOut.empty()) zipPath   = st.zipOut;
    if (!st.note.empty())   remoteZip = st.note;

    struct Group { int first; std::function<int()> fn; };
    std::vector<Group> groups;
    groups.push_back({1, [&]() -> int {
    // ---- steps 1-3 : merge mi_ext subfolders ----
    step(1, L"\u628A mi_ext/product \u7684\u5185\u5BB9\u5408\u5E76\u5230 product");
    { size_t a = 0, b = 0; mergeDir(proj / L"mi_ext/product", proj / L"product", a, b); }
        return 0;
    }});

    groups.push_back({2, [&]() -> int {
    step(2, L"\u628A mi_ext/system \u7684\u5185\u5BB9\u5408\u5E76\u5230 system/system");
    { size_t a = 0, b = 0; mergeDir(proj / L"mi_ext/system", proj / L"system/system", a, b); }
        return 0;
    }});

    groups.push_back({3, [&]() -> int {
    step(3, L"\u628A mi_ext/system_ext \u7684\u5185\u5BB9\u5408\u5E76\u5230 system_ext");
    { size_t a = 0, b = 0; mergeDir(proj / L"mi_ext/system_ext", proj / L"system_ext", a, b); }

        return 0;
    }});

    groups.push_back({4, [&]() -> int {
    // ---- steps 4-7 : cut / paste / delete ----
    miProp   = proj / L"mi_ext/etc/build.prop";
    prodProp = proj / L"product/etc/build.prop";
    kMarker  = "ro.miui.support.system.app.uninstall.v2=true";

    step(4, L"\u6309\u6587\u672C\u6587\u4EF6\u6253\u5F00 mi_ext/etc/build.prop\uFF0C\u5B9A\u4F4D ro.miui.support.system.app.uninstall.v2=true \u8FD9\u4E00\u884C");
    maybeNotepad(miProp);
    std::string miRaw;
    if (!readBytes(miProp, miRaw)) {
        err(L"\u65E0\u6CD5\u8BFB\u53D6 " + miProp.wstring() + L"\uFF0C\u6B65\u9AA4 4-10 \u8DF3\u8FC7");
    } else {
        auto miLines = splitRaw(miRaw);
        int marker = -1;
        for (size_t i = 0; i < miLines.size(); ++i)
            if (miLines[i].body.find(kMarker) != std::string::npos) {
                marker = (int)i; break;
            }
        if (marker >= 0)
            info(L"\u5728\u7B2C " + std::to_wstring(marker + 1) + L" \u884C\u627E\u5230\u6807\u8BB0\u884C");
        else
            warn(L"\u672A\u627E\u5230\u6807\u8BB0\u884C\uFF0C\u8DF3\u8FC7\u6B65\u9AA4 5-7 \u7684\u526A\u5207\u4E0E\u5220\u9664");

        step(5, L"\u526A\u5207\u6807\u8BB0\u884C\u4EE5\u4E0B\u7684\u5168\u90E8\u5185\u5BB9");
        step(6, L"\u628A\u526A\u5207\u5185\u5BB9\u8FFD\u52A0\u5230 product/etc/build.prop \u7684\u672B\u5C3E");
        std::string prodRaw;
        std::vector<Line> cut;
        if (marker >= 0) cut.assign(miLines.begin() + marker + 1, miLines.end());
        if (marker >= 0 && readBytes(prodProp, prodRaw)) {
            maybeNotepad(prodProp);
            auto prodLines = splitRaw(prodRaw);
            const std::string eol = dominantEol(prodLines);
            if (!prodLines.empty() && prodLines.back().eol.empty())
                prodLines.back().eol = eol;
            for (auto& l : cut) {
                l.eol = eol;   // normalize pasted lines to the target file style
                prodLines.push_back(l);
            }
            if (writeBytes(prodProp, joinRaw(prodLines)))
                info(L"\u5DF2\u628A " + std::to_wstring(cut.size()) +
                     L" \u884C\u7C98\u8D34\u5230 " + prodProp.wstring() + L" \u672B\u5C3E");
            else err(L"\u5199\u5165 product/etc/build.prop \u5931\u8D25");
        } else {
            warn(L"\u672A\u6267\u884C\u7C98\u8D34\uFF1A\u7F3A\u5C11\u6807\u8BB0\u884C\u6216 product/etc/build.prop \u4E0D\u5B58\u5728");
        }

        step(7, L"\u5220\u9664 mi_ext/etc/build.prop \u4E2D\u7684\u6807\u8BB0\u884C\uFF0C\u4FDD\u5B58\u4E24\u4E2A build.prop");
        if (marker >= 0) {
            miLines.assign(miLines.begin(), miLines.begin() + marker);
            if (writeBytes(miProp, joinRaw(miLines)))
                info(L"\u5DF2\u5220\u9664\u6807\u8BB0\u884C\u5E76\u4FDD\u5B58\uFF1A" + miProp.wstring());
            else err(L"\u5199\u5165 mi_ext/etc/build.prop \u5931\u8D25");
        } else {
            info(L"\u65E0\u6807\u8BB0\u884C\u53EF\u5220\uFF0C\u4E24\u4E2A\u6587\u4EF6\u4FDD\u6301\u539F\u6837");
        }
    }

        return 0;
    }});

    groups.push_back({8, [&]() -> int {
    // ---- steps 8-10 : ro.product.mod_device ----
    step(8, L"\u5728 mi_ext/etc/build.prop \u4E2D\u641C\u7D22 ro.product.mod_device= \u8FD9\u4E00\u884C");
    step(9, L"\u8BE2\u95EE\u7528\u6237\u673A\u578B\u4EE3\u53F7\uFF0C\u6216\u4ECE adb \u81EA\u52A8\u8BFB\u53D6");
    devCode = readDeviceCode();
    // Verify the 14 device-identity parameters BEFORE any rewrite. Values
    // that adb cannot supply (or that look like ossi / missi / OP6xxxLx)
    // are asked here, once; the answer is cached in ./.hp_identity.
    if (!devCode.empty()) identityFix::confirmDeviceProfile(devCode);
    step(10, L"\u628A ro.product.mod_device= \u6539\u6210\u7528\u6237\u6307\u5B9A\u503C\uFF08\u4EC5\u4FDD\u7559\u7EAF\u5B57\u6BCD\u6570\u5B57\uFF09");
    {
        std::string s;
        if (readBytes(miProp, s)) {
            auto lines = splitRaw(s);
            int idx = -1;
            for (size_t i = 0; i < lines.size(); ++i)
                if (lines[i].body.find("ro.product.mod_device") != std::string::npos) {
                    idx = (int)i; break;
                }
            const std::string val = wideToUtf8(devCode);
            if (idx >= 0) {
                const size_t pos = lines[idx].body.find("ro.product.mod_device");
                lines[idx].body = lines[idx].body.substr(0, pos) +
                                  "ro.product.mod_device=" + val;
                info(L"\u5DF2\u6539\u5199\u7B2C " + std::to_wstring(idx + 1) +
                     L" \u884C\uFF1Aro.product.mod_device=" + devCode);
            } else {
                const std::string eol = dominantEol(lines);
                if (!lines.empty() && lines.back().eol.empty()) lines.back().eol = eol;
                lines.push_back({"ro.product.mod_device=" + val, eol});
                warn(L"\u672A\u627E\u5230\u539F\u884C\uFF0C\u5DF2\u5728\u6587\u4EF6\u672B\u5C3E\u8FFD\u52A0 ro.product.mod_device=" + devCode);
            }
            if (writeBytes(miProp, joinRaw(lines)))
                info(L"\u5DF2\u4FDD\u5B58 " + miProp.wstring());
            else err(L"\u4FDD\u5B58 mi_ext/etc/build.prop \u5931\u8D25");
        } else {
            warn(L"mi_ext/etc/build.prop \u4E0D\u5B58\u5728\uFF0C\u8DF3\u8FC7\u6B65\u9AA4 8-10 \u7684\u5199\u5165");
        }
    }

    // Fix for "device model = ossi/missi": one mod_device line is NOT enough.
    // Runs AFTER steps 4-7 (which pasted mi_ext's trailing lines into
    // product/etc/build.prop), so those higher-priority Xiaomi identity
    // lines are caught too.
    identityFix::rewrite(proj, devCode, L"\u6B65\u9AA4 8-10 \u5168\u5206\u533A\u8BBE\u5907\u8EAB\u4EFD\u7EDF\u4E00");

        return 0;
    }});

    groups.push_back({11, [&]() -> int {
    // ---- step 11 : move mi_ext into system ----
    step(11, L"\u628A mi_ext \u6574\u4E2A\u79FB\u52A8\u5230 system \u7684\u5B50\u76EE\u5F55\u4E0B\uFF08system/mi_ext\uFF09");
    {
        const fs::path from = proj / L"mi_ext";
        const fs::path to   = proj / L"system/mi_ext";
        std::error_code ec;
        fs::create_directories(proj / L"system", ec);
        bool ok = false;
        if (fs::exists(from)) {
            fs::rename(from, to, ec);
            ok = !ec;
            if (!ok) {
                warn(L"\u76F4\u63A5\u79FB\u52A8\u5931\u8D25\uFF0C\u6539\u7528\u590D\u5236+\u5220\u9664\uFF1A" + utf8ToWide(ec.message()));
                size_t a = 0, b = 0;
                mergeDir(from, to, a, b);
                fs::remove_all(from, ec);
                ok = !fs::exists(from);
            }
        }
        if (ok) info(L"\u5DF2\u79FB\u52A8\u5230 " + to.wstring());
        else warn(L"mi_ext \u79FB\u52A8\u672A\u6210\u529F\uFF0C\u8BF7\u68C0\u67E5\u76EE\u5F55\u6743\u9650");
    }

        return 0;
    }});

    groups.push_back({12, [&]() -> int {
    // ---- step 12 : remove vkpipeline line ----
    step(12, L"\u6309\u6587\u672C\u6587\u4EF6\u6253\u5F00 product/etc/build.prop\uFF0C\u5220\u9664 persist.sys.enhance_vkpipelinecache.enable=true");
    {
        maybeNotepad(prodProp);
        std::string s;
        if (readBytes(prodProp, s)) {
            auto lines = splitRaw(s);
            const std::string key =
                "persist.sys.enhance_vkpipelinecache.enable=true";
            size_t removed = 0;
            std::vector<Line> kept;
            for (const auto& l : lines) {
                if (l.body.find(key) != std::string::npos) { ++removed; continue; }
                kept.push_back(l);
            }
            if (removed == 0) info(L"\u672A\u627E\u5230\u8BE5\u884C\uFF0C\u6309\u6B65\u9AA4\u8981\u6C42\u8DF3\u8FC7");
            else {
                writeBytes(prodProp, joinRaw(kept));
                info(L"\u5DF2\u5220\u9664 " + std::to_wstring(removed) + L" \u884C\u5E76\u4FDD\u5B58");
            }
        } else warn(L"product/etc/build.prop \u4E0D\u5B58\u5728\uFF0C\u8DF3\u8FC7\u672C\u6B65");
    }

        return 0;
    }});

    groups.push_back({13, [&]() -> int {
    // ---- step 13 ----
    // Non-zero (LLNDK incompatible / undeterminable) breaks the group loop,
    // which writes a FAILED resume checkpoint automatically.
    const int rc = doStep13(proj, tools);
    targetSdkSave(g_target.sdk, g_target.source);
    if (g_target.sdk > 0)
        info(L"[\u6863\u4F4D\u7F13\u5B58] SDK / VNDK = " + std::to_wstring(g_target.sdk) +
             L" \u5DF2\u5199\u5165 ./.hp_target\uFF0C\u7EED\u8DD1\u5230\u7B2C 16 \u6B65\u4ECD\u53EF\u5224\u5B9A\u6253\u5305\u7B56\u7565");
    return rc;
    }});

    groups.push_back({14, [&]() -> int {
    // ---- step 14 : odm imports ----
    step(14, L"\u6309\u6587\u672C\u6587\u4EF6\u6253\u5F00 odm/build.prop\uFF0C\u5220\u9664\u4E24\u6761 import \u884C");
    {
        const fs::path odmProp = proj / L"odm/build.prop";
        maybeNotepad(odmProp);
        std::string s;
        if (readBytes(odmProp, s)) {
            auto lines = splitRaw(s);
            const std::string k1 =
                "import /odm/etc/${ro.boot.prjname}/build.prop";
            const std::string k2 =
                "import /mnt/vendor/my_manifest/build.prop";
            size_t removed = 0;
            std::vector<Line> kept;
            for (const auto& l : lines) {
                if (l.body.find(k1) != std::string::npos ||
                    l.body.find(k2) != std::string::npos) { ++removed; continue; }
                kept.push_back(l);
            }
            if (removed == 0) warn(L"\u672A\u627E\u5230\u4E24\u6761 import \u884C\uFF0C\u8BF7\u4EBA\u5DE5\u786E\u8BA4 odm/build.prop");
            else {
                writeBytes(odmProp, joinRaw(kept));
                info(L"\u5DF2\u5220\u9664 " + std::to_wstring(removed) +
                     L" \u884C import \u914D\u7F6E\uFF1B\u5339\u914D\u76EE\u6807\u4E3A import /odm/etc/${ro.boot.prjname}/build.prop \u4E0E import /mnt/vendor/my_manifest/build.prop");
            }
        } else warn(L"odm/build.prop \u4E0D\u5B58\u5728\uFF0C\u8DF3\u8FC7\u672C\u6B65");
    }

        return 0;
    }});

    groups.push_back({15, [&]() -> int {
    // ---- step 15 : setup.json ----
    step(15, L"\u6309\u6587\u672C\u6587\u4EF6\u6253\u5F00 tools/DNA/local/set/setup.json\uFF0C\u5199\u5165 ANDROID_SDK \u4E0E DEVICE_CODE \u5E76\u4FDD\u5B58");
    {
        maybeNotepad(setup);
        std::string js;
        if (!readBytes(setup, js)) {
            warn(L"\u672A\u627E\u5230 setup.json\uFF1A" + setup.wstring());
        } else {
            std::string sdk = adbGetProp(L"ro.build.version.sdk");
            if (sdk.empty()) {
                sdk = wideToUtf8(sanitizeCode(
                    readLine(L"adb \u672A\u8BFB\u5230 SDK\uFF0C\u8BF7\u8F93\u5165\u624B\u673A ANDROID_SDK\uFF08\u5982 35\uFF09\uFF1A")));
            }
            println(L"  \u539F ANDROID_SDK = " + acpToWide(jsonRaw(js, "ANDROID_SDK")) +
                    L"\uFF0C\u539F DEVICE_CODE = " + acpToWide(jsonRaw(js, "DEVICE_CODE")));
            const bool a = setJsonValue(js, "ANDROID_SDK", sdk);
            const bool b = setJsonValue(js, "DEVICE_CODE", wideToUtf8(devCode));
            if (writeBytes(setup, js))
                info(L"\u5DF2\u4FDD\u5B58\uFF1AANDROID_SDK=" + acpToWide(sdk) +
                     L"\uFF0CDEVICE_CODE=" + devCode);
            else err(L"\u4FDD\u5B58 setup.json \u5931\u8D25");
            if (!a) warn(L"setup.json \u4E2D\u672A\u627E\u5230 ANDROID_SDK \u952E");
            if (!b) warn(L"setup.json \u4E2D\u672A\u627E\u5230 DEVICE_CODE \u952E");
        }
    }
    // Still before step 16, and after step 13 wrote system_ext/apex.
    prepareLegacyBefore16(proj, false);
        return 0;
    }});

    groups.push_back({16, [&]() -> int {
    // ---- step 16 : pack + store-only zip ----
    step(16, L"\u518D\u6B21\u8C03\u7528 run.exe \u6253\u5305 img\uFF0C\u5E76\u6309 SDK \u6863\u4F4D\u9009\u62E9 zip \u538B\u7F29\u6216 fastboot \u5237\u5165\u6D4B\u8BD5");
    zipPath.clear();

    // Idempotent re-check BEFORE DNA packs the images. This also covers
    // --resume 11..16, where the step 8-10 group was skipped. The confirmed
    // profile is read back from ./.hp_identity; only a resume that never
    // confirmed it will ask (once) for the unclear values.
    if (!devCode.empty()) {
        if (!identityFix::profileReady())
            identityFix::confirmDeviceProfile(devCode);
        identityFix::rewrite(proj, devCode, L"\u6253\u5305\u524D\u590D\u6838\u8BBE\u5907\u8EAB\u4EFD");
    }
    else
        warn(L"\u7EED\u8DD1\u72B6\u6001\u672A\u643A\u5E26\u673A\u578B\u4EE3\u53F7\uFF0C\u8DF3\u8FC7\u6253\u5305\u524D\u8EAB\u4EFD\u590D\u6838\uFF1B\u5982\u9700\u4FEE\u590D\u8BBE\u5907\u578B\u53F7\u8BF7\u4ECE\u7B2C 8 \u6B65\u7EED\u8DD1");

    // ---- first_api-driven partition merge (must precede DNA packing) -----
    if (runSrcApiMerge(proj, false) != 0) {
        err(L"\u7B2C16\u6B65\uFF1A\u6309\u63A5\u6536\u673A first_api_level \u5408\u5E76\u5206\u533A\u5931\u8D25\uFF0C\u7EC8\u6B62\u6253\u5305");
        return 1;
    }

    // ---- Packaging policy (resume-safe) ----------------------------------
    // g_target.sdk  = VNDK tier for step 13 (may come from the SOURCE ROM).
    // gate          = target device factory API, the ONLY input of this gate.
    if (g_target.sdk == 0) {
        g_target.sdk = targetSdkLoad();
        if (g_target.sdk == 0) {
            const int again = resolveTargetSdkAuto(proj);
            if (again > 0) g_target.sdk = again;
        }
    }
    const int gate = gateFirstApi();
    const bool legacy4 = (gate > 0 && gate < 30);
    legacyFlash = legacy4;
    println(L"  \u76EE\u6807 SDK / VNDK \u6863\u4F4D = " +
            (g_target.sdk > 0 ? std::to_wstring(g_target.sdk) : L"\u672A\u77E5") +
            L"\uFF08\u4EC5\u7528\u4E8E\u7B2C13\u6B65 VNDK \u68C0\u67E5\uFF1B\u6765\u6E90\uFF1A" + g_target.source + L"\uFF09");
    println(L"  [\u5206\u6D41\u95E8\u7981] \u76EE\u6807\u673A\u51FA\u5382 API = " +
            (gate > 0 ? std::to_wstring(gate) : L"\u672A\u77E5") +
            L"\uFF1B\u6765\u6E90\uFF1A" +
            (g_target.deviceSource.empty() ? L"\u65E0" : g_target.deviceSource) +
            L"\uFF1B\u6253\u5305\u7B56\u7565\uFF1A" +
            (legacyFlash ? L"SDK<30\uFF08\u5B89\u535310\u53CA\u4EE5\u4E0B\uFF09-> \u4E0D\u6253\u5305 zip\uFF0C\u8BE2\u95EE fastboot \u5237\u5165\u6D4B\u8BD5"
                         : L"SDK>=30\uFF08\u5B89\u535311\u53CA\u4EE5\u4E0A\uFF09-> \u6253\u5305 zip\uFF0C\u4F9B DSU Sideloader \u4F7F\u7528"));
    if (legacy4)
        info(L"  SDK<30\uFF1Asystem_ext \u5DF2\u5408\u5E76\u8FDB system/system\uFF0CDNA \u53EA\u6253\u5305 4 \u4E2A\u955C\u50CF\uFF1B\u5B8C\u6574\u6A21\u5F0F\u7B49 4 \u4E2A\u3001\u5BBD\u5BB9\u6A21\u5F0F\u7B49 2 \u4E2A");
    if (gate == 0)
        warn(L"\u672A\u8BFB\u5230\u76EE\u6807\u673A\u51FA\u5382 API\uFF08first_api_level\uFF09\uFF1A\u6E90\u5305\u6863\u4F4D\u6309\u53E3\u5F84\u62C6\u5206\u540E\u4E0D\u53C2\u4E0E\u5206\u6D41\uFF1B\u672C\u6B21\u4FDD\u5B88\u6309 SDK>=30 \u8D70 zip / DSU\u3002\u82E5\u76EE\u6807\u673A\u662F\u5B89\u535310\u53CA\u4EE5\u4E0B\uFF0C\u8BF7\u8FDE\u63A5 adb \u8BFB\u53D6 first_api_level\uFF0C\u6216\u8BBE HP_DEVICE_FIRST_API=29 \u540E\u91CD\u8DD1");
    // Idempotent: also covers --resume 16 where group 15 was skipped.
    prepareLegacyBefore16(proj, true);

    // ---- Pack mode (asked at the very start of step 16) ------------------
    bool lenient3 = false, killDna = false;
    {
        if (const char* e = std::getenv("HP_PACK_MODE")) {
            if (*e == '3' || *e == 'l' || *e == 'L') lenient3 = true;
            if (*e == '5') lenient3 = false;
        }
        for (const auto& a : args) {
            if (a == L"--lenient3") lenient3 = true;
            if (a == L"--strict5")  lenient3 = false;
            if (a == L"--kill-dna") killDna = true;
        }
        if (const char* e = std::getenv("HP_KILL_DNA"))
            if (std::atoi(e) != 0) killDna = true;

        println(L"  ------------------------------------------------------------");
        if (legacy4) {
            println(L"  \u7B2C 16 \u6B65\u6253\u5305\u6A21\u5F0F\uFF08SDK<30\uFF1Asystem_ext \u5DF2\u5408\u5E76\uFF0C\u672C\u6B21\u53EA\u6253\u5305 4 \u4E2A\u955C\u50CF\uFF09\uFF1A");
            println(L"    [\u56DE\u8F66 / 1] \u5B8C\u6574\u6A21\u5F0F\uFF1A\u7B49 system,vendor,product,odm \u5171 4 \u4E2A");
            println(L"    [3 / 2]   2 \u955C\u50CF\u5BBD\u5BB9\u6A21\u5F0F\uFF1Asystem,product \u9F50\u5168\u5C31\u7EE7\u7EED\uFF08\u53EA\u5237\u8FD9 2 \u4E2A\uFF09");
            println(L"              DNA \u6309\u9996\u5B57\u6BCD\u6392\u5E8F\u6253\u5305 odm,product,system,vendor\uFF0C");
            println(L"              system / product \u90FD\u65E9\u4E8E vendor\uFF0C\u53EF\u4E0D\u5FC5\u7B49 vendor \u5199\u5B8C");
        } else {
            println(L"  \u7B2C 16 \u6B65\u6253\u5305\u6A21\u5F0F\uFF08\u7B2C 11 \u6B65\u5DF2\u628A mi_ext \u79FB\u5165 system\uFF0C\u672C\u6B21\u5B9E\u9645\u53EA\u6253\u5305 5 \u4E2A\u955C\u50CF\uFF09\uFF1A");
            println(L"    [\u56DE\u8F66 / 1] \u5B8C\u6574\u6A21\u5F0F\uFF1A\u7B49 system,vendor,system_ext,product,odm \u5171 5 \u4E2A");
            println(L"    [3 / 2]   3 \u955C\u50CF\u5BBD\u5BB9\u6A21\u5F0F\uFF1Asystem,system_ext,product \u9F50\u5168\u5C31\u76F4\u63A5\u538B\u7F29");
            println(L"              DNA \u6309\u9996\u5B57\u6BCD\u6392\u5E8F\u6253\u5305 odm,product,system,system_ext,vendor\uFF0C");
            println(L"              \u8FD9 3 \u4E2A\u6838\u5FC3\u955C\u50CF\u90FD\u65E9\u4E8E vendor\uFF0C\u53EF\u4E0D\u5FC5\u7B49 vendor \u5199\u5B8C");
        }
        const std::wstring ans =
            readLine(L"  \u8BF7\u9009\u62E9\uFF08\u56DE\u8F66=\u5B8C\u6574\u6A21\u5F0F\uFF0C\u8F93\u5165 3=\u5BBD\u5BB9\u6A21\u5F0F\uFF09\uFF1A");
        const std::string sa = wideToUtf8(sanitizeCode(ans));
        if (sa == "3" || sa == "2" || sa == "y" || sa == "Y" ||
            sa == "l" || sa == "L") lenient3 = true;
        else if (sa == "1" || sa == "5" || sa == "n" || sa == "N")
            lenient3 = false;
        info(lenient3
            ? (legacy4 ? L"\u5DF2\u9009\u62E9\uFF1A2 \u955C\u50CF\u5BBD\u5BB9\u6A21\u5F0F\uFF08system / product \u5C31\u7EEA\u5373\u7EE7\u7EED\uFF0Cvendor / odm \u4E0D\u5237\u5165\uFF09"
                       : L"\u5DF2\u9009\u62E9\uFF1A3 \u955C\u50CF\u5BBD\u5BB9\u6A21\u5F0F\uFF08vendor / odm \u672A\u5199\u5B8C\u4E5F\u4F1A\u7EE7\u7EED\uFF09")
            : (legacy4 ? L"\u5DF2\u9009\u62E9\uFF1A\u5B8C\u6574\u6A21\u5F0F\uFF08\u7B49\u5F85 4 \u4E2A\u955C\u50CF\uFF09"
                       : L"\u5DF2\u9009\u62E9\uFF1A\u5B8C\u6574\u6A21\u5F0F\uFF08\u7B49\u5F85 5 \u4E2A\u955C\u50CF\uFF09"));
        if (killDna)
            warn(L"\u5DF2\u542F\u7528 --kill-dna\uFF1A\u5BBD\u5BB9\u6A21\u5F0F\u5B8C\u6210\u540E\u4F1A\u7ED3\u675F\u672C\u5DE5\u7A0B run.exe \u8FDB\u7A0B");
    }
    {
        const std::wstring dnaAbs = resolveDnaExe({runExe});
        if (dnaAbs.empty()) {
            err(L"\u672A\u627E\u5230 " + runExe.wstring() + L"\uFF0C\u65E0\u6CD5\u6253\u5305");
            return 1;
        }
        // Snapshot BEFORE run.exe starts: old results and the six source imgs
        // in the input folder must never be counted as freshly packed.
        const auto before = collectOutputImgs(proj, io.out);
        const TimeMap baseline = snapshotTimes(before);
        info(L"DNA run.exe \u7EDD\u5BF9\u8DEF\u5F84\uFF1A" + dnaAbs);
        info(L"\u5DE5\u4F5C\u76EE\u5F55\uFF08run.exe \u540C\u7EA7\uFF09\uFF1A" +
             fs::path(dnaAbs).parent_path().wstring());

        // ---- Decide whether to launch a NEW run.exe --------------------
        // ./.hp_dna_window only means "a window was opened once" and is never
        // removed. Trusting it made step 16 skip launching after the part-1
        // window had been closed (user sees DNA "error" / nothing happens),
        // or start a second instance while DNA's single-instance lock was
        // still held. Query the real process table instead.
        std::error_code mec;
        const bool marker = fs::exists(L"./.hp_dna_window", mec);
        const DnaProcInfo live = countDnaProcesses(dnaAbs);
        info(L"[run.exe] \u8FDB\u7A0B\u68C0\u6D4B\uFF1A" + live.note);
        if (marker)
            println(L"      \u68C0\u6D4B\u5230\u7B2C\u4E00\u90E8\u5206\u7684\u7A97\u53E3\u6807\u8BB0 ./.hp_dna_window\uFF08\u4EC5\u4F9B\u53C2\u8003\uFF0C\u4E0D\u51B3\u5B9A\u662F\u5426\u542F\u52A8\uFF09");

        bool forceNew = false, forceReuse = false;
        if (const char* e = std::getenv("HP_DNA_LAUNCH")) {
            if (*e == 'n' || *e == 'N') forceNew = true;
            if (*e == 'r' || *e == 'R') forceReuse = true;
        }
        for (const auto& a : args) {
            if (a == L"--new-dna")   forceNew = true;
            if (a == L"--reuse-dna") forceReuse = true;
        }

        // Enumeration can fail on hardened / restricted Win10 boxes. Blindly
        // starting a second instance there is the classic DNA "error". Give
        // the user a chance to say "the old window is still open, reuse it".
        // Non-interactive callers (redirected stdin / EOF) simply get "".
        if (!live.queryOk && !forceNew && !forceReuse) {
            println(L"      [\u8BCA\u65AD] \u8FDB\u7A0B\u679A\u4E3E\u5931\u8D25\uFF0C\u65E0\u6CD5\u786E\u8BA4\u662F\u5426\u5DF2\u6709 DNA \u7A97\u53E3");
            println(L"      \u82E5\u7B2C\u4E00\u90E8\u5206\u7684 DNA \u7A97\u53E3\u4ECD\u5F00\u7740\uFF0C\u518D\u542F\u52A8\u4E00\u4E2A\u4F1A\u89E6\u53D1\u5355\u5B9E\u4F8B\u9501\u5E76\u6253\u5370 error");
            const std::wstring a = readLine(
                L"      \u8F93\u5165 r = \u590D\u7528\u5DF2\u6709\u7A97\u53E3\uFF08\u4E0D\u542F\u52A8\u65B0\u5B9E\u4F8B\uFF09\uFF1B\u56DE\u8F66 / n = \u542F\u52A8\u65B0\u5B9E\u4F8B\uFF1A");
            if (a == L"r" || a == L"R") {
                forceReuse = true;
                info(L"      \u6309\u7528\u6237\u9009\u62E9\uFF1A\u590D\u7528\u5DF2\u6709\u7A97\u53E3\uFF0C\u4E0D\u542F\u52A8\u7B2C\u4E8C\u4E2A run.exe");
            }
        }

        bool launchNew;
        if (forceNew) {
            launchNew = true;
            info(L"[run.exe] \u53C2\u6570\u5F3A\u5236\u542F\u52A8\u65B0\u5B9E\u4F8B\uFF1B\u82E5\u5DF2\u6709\u7A97\u53E3\u8BF7\u5148\u5173\u6389\uFF0C\u907F\u514D DNA \u62A5 error");
        } else if (forceReuse) {
            launchNew = false;
            info(L"[run.exe] \u6307\u5B9A\u590D\u7528\u5DF2\u6709\u7A97\u53E3\uFF0C\u4E0D\u542F\u52A8\u65B0\u5B9E\u4F8B");
        } else if (live.queryOk && live.count > 0) {
            launchNew = false;
            info(L"[run.exe] \u5DF2\u6709\u5B58\u6D3B\u7684 run.exe\uFF0C\u590D\u7528\u8BE5\u7A97\u53E3\uFF0C\u4E0D\u518D\u542F\u52A8\u7B2C\u4E8C\u4E2A\u5B9E\u4F8B\uFF08\u907F\u514D DNA \u62A5 error\uFF09");
            if (live.count > 1)
                warn(L"      \u68C0\u6D4B\u5230\u591A\u4E2A run.exe \u5B9E\u4F8B\uFF1ADNA \u6709\u5355\u5B9E\u4F8B\u9501\uFF0C\u91CD\u590D\u542F\u52A8\u4F1A\u6253\u5370 error\uFF1B\u8BF7\u53EA\u4FDD\u7559\u4E00\u4E2A\uFF0C\u5176\u4F59\u5168\u90E8\u5173\u95ED");
        } else {
            launchNew = true;
            if (marker)
                info(L"[run.exe] \u7B2C\u4E00\u90E8\u5206\u7A97\u53E3\u6807\u8BB0\u5B58\u5728\uFF0C\u4F46\u8FDB\u7A0B\u8868\u4E2D\u5DF2\u65E0 run.exe\uFF08\u7A97\u53E3\u5DF2\u5173\u95ED\uFF09\uFF0C\u5C06\u91CD\u65B0\u542F\u52A8");
            else
                info(L"[run.exe] \u672A\u68C0\u6D4B\u5230\u5B58\u6D3B\u7684 run.exe\uFF0C\u542F\u52A8\u65B0\u5B9E\u4F8B");
            if (!live.queryOk)
                warn(L"      \u8FDB\u7A0B\u679A\u4E3E\u4E0D\u53EF\u7528\uFF1B\u82E5\u7A97\u53E3\u91CC\u51FA\u73B0 error\uFF0C\u8BF7\u5173\u95ED\u6240\u6709 run.exe \u540E\u52A0 --new-dna \u91CD\u8BD5");
        }

        if (!launchNew) {
            println(L"      \u8BF7\u76F4\u63A5\u5728\u90A3\u4E2A\u7A97\u53E3\u91CC\u8F93\u5165 1 \u8FDB\u5165\u5DE5\u7A0B\uFF0C\u7136\u540E\u8F93\u5165 6 \u6253\u5305");
            println(L"      \u82E5\u90A3\u4E2A\u7A97\u53E3\u5176\u5B9E\u5DF2\u7ECF\u5173\u95ED\uFF1A\u52A0 --new-dna\uFF08\u6216\u73AF\u5883\u53D8\u91CF HP_DNA_LAUNCH=n\uFF09\u91CD\u65B0\u542F\u52A8");
        } else {
            const fs::path dnaDirAbs = fs::path(dnaAbs).parent_path();
            const fs::path setupAbs = dnaDirAbs / L"local/set/setup.json";
            println(L"      [\u9884\u68C0] setup.json\uFF1A" +
                    std::wstring(fs::exists(setupAbs, mec) ? L"OK" : L"MISSING"));
            println(L"      [\u9884\u68C0] \u5DE5\u7A0B\u76EE\u5F55\uFF1A" +
                    std::wstring(fs::is_directory(proj, mec) ? L"OK" : L"MISSING"));

            const DnaLaunch lr = launchDna(dnaAbs);
            if (!lr.started) {
                warn(L"run.exe \u81EA\u52A8\u542F\u52A8\u5931\u8D25\uFF1AGetLastError=" +
                     std::to_wstring(lr.lastError) + L"\uFF0C" +
                     dnaErrText(lr.lastError));
                warn(L"      \u5404\u65B9\u5F0F\u9519\u8BEF\u7801\uFF1A" + lr.attempts);
                warn(L"      \u5DF2\u5C1D\u8BD5 \u76F4\u63A5\u542F\u52A8 / cmd /k / ShellExecute / runas\uFF0C\u8BF7\u624B\u52A8\u53CC\u51FB run.exe");
                println(L"      \u6216\u5728 DNA \u76EE\u5F55\u6253\u5F00 cmd \u6267\u884C run.exe\uFF0C\u7136\u540E\u8F93\u5165 1 -> 6 \u6253\u5305");
                println(L"      \u672C\u7A0B\u5E8F\u4E0D\u4F1A\u7EC8\u6B62\uFF0C\u4F1A\u7EE7\u7EED\u7B49\u5F85\u8F93\u51FA\u76EE\u5F55\u91CC\u7684\u65B0\u6253\u5305\u955C\u50CF ...");
                println(L"      [\u8BCA\u65AD] \u82E5\u7A97\u53E3\u91CC\u51FA\u73B0 error\uFF0C\u8BF7\u5148\u5173\u6389\u5176\u5B83 run.exe \u5B9E\u4F8B\uFF08\u91CD\u590D\u542F\u52A8\u6700\u5E38\u89C1\uFF09");
            } else {
                info(L"\u5DF2\u5728\u72EC\u7ACB\u7A97\u53E3\u542F\u52A8 run.exe\uFF08\u65B9\u5F0F\uFF1A" + lr.method + L"\uFF09");
                if (lr.lastError != 0) {
                    // A fallback succeeded, but the first attempt failed for a
                    // real reason (bad PE / access denied / ...). Surface it:
                    // otherwise the user only sees a possibly cryptic "error"
                    // in the DNA window with no clue what went wrong.
                    warn(L"\u76F4\u63A5\u542F\u52A8 run.exe \u5931\u8D25\uFF08" +
                         dnaErrText(lr.lastError) + L"\uFF09\uFF0C\u5DF2\u6539\u7528 " +
                         lr.method + L" \u65B9\u5F0F\u542F\u52A8");
                    println(L"      \u5404\u65B9\u5F0F\u9519\u8BEF\u7801\uFF1A" + lr.attempts);
                }
                if (lr.windowKept)
                    info(L"      \u5DF2\u7528 cmd /k \u542F\u52A8\uFF1A\u5373\u4F7F DNA \u62A5\u9519\u9000\u51FA\uFF0C\u7A97\u53E3\u4E5F\u4F1A\u4FDD\u7559\u4F9B\u67E5\u770B");
                if (lr.exitedEarly) {
                    warn(L"DNA \u7A97\u53E3\u5728 1.5 \u79D2\u5185\u9000\u51FA\uFF0C\u9000\u51FA\u7801=" +
                         std::to_wstring(lr.exitCode) +
                         L"\uFF0C\u8BF7\u67E5\u770B\u7A97\u53E3\u91CC\u7684 error \u5185\u5BB9");
                    warn(L"      \u5E38\u89C1\u539F\u56E0\uFF1A\u53E6\u4E00\u4E2A run.exe \u5B9E\u4F8B\u672A\u5173\u95ED / setup.json \u7F3A\u5931 / \u9700\u8981\u7BA1\u7406\u5458\u6743\u9650");
                }
                // Refresh the hint file (content is informational only).
                std::ofstream mf("./.hp_dna_window",
                                 std::ios::binary | std::ios::trunc);
                if (mf) {
                    mf << "DNA_WINDOW_LAUNCHED_BY_PORT "
                        << "method=" << wideToUtf8(lr.method) << "\n";
                    mf.close();
                }
            }
        }
        println(L"\u8BF7\u5728 DNA \u7A97\u53E3\u8F93\u5165 1 \u8FDB\u5165\u4E4B\u524D\u521B\u5EFA\u7684\u5DE5\u7A0B " + userName +
                L"\uFF0C\u786E\u8BA4\u4EE5\u540E\u8F93\u5165 6 \u6253\u5305 img");
        println(L"      \u8F93\u51FA\u76EE\u5F55\u5019\u9009\uFF08\u6BCF\u79D2\u5168\u90E8\u626B\u63CF\uFF0C\u517C\u5BB9 DNA_out / DNA_output / output / out\uFF09\uFF1A" +
                describeOutDirs(proj) + L"\uFF1B\u5F53\u524D\u4E3B\u76EE\u5F55\uFF1A" + io.outName);
        println(L"      \u7A97\u53E3\u82E5\u5DF2\u5173\u95ED\uFF0C\u52A0 --new-dna\uFF08\u6216 HP_DNA_LAUNCH=n\uFF09\u91CD\u65B0\u542F\u52A8\uFF0C\u4E0D\u8981\u91CD\u590D\u8FD0\u884C\u6574\u4E2A\u7A0B\u5E8F");
    }
        return 0;
    }});

    size_t gi = 0;
    while (gi + 1 < groups.size() && groups[gi + 1].first <= startStep) ++gi;
    if (startStep > 1) {
        for (size_t k = 0; k < gi; ++k)
            println(L"[\u6062\u590D] \u8DF3\u8FC7\u5DF2\u5B8C\u6210\u6B65\u9AA4\u7EC4\uFF0C\u8D77\u59CB\u7B2C " +
                    std::to_wstring(groups[k].first) + L" \u6B65");
        println(L"[\u6062\u590D] \u771F\u6B63\u5F00\u59CB\u6267\u884C\uFF1A\u7B2C " +
                std::to_wstring(groups[gi].first) + L" \u6B65");
    }

    int rc = 0;
    try {
        for (; gi < groups.size(); ++gi) {
            g_curStep = groups[gi].first;
            resume::State cur;
            cur.phase = L"PORT"; cur.stage = L"PORT_STEP";
            cur.step = g_curStep; cur.status = L"RUNNING";
            cur.project = proj.wstring(); cur.code = devCode;
            cur.zipOut = zipPath.wstring(); cur.note = remoteZip;
            resume::save(cur);
            rc = groups[gi].fn();
            if (rc != 0) break;
        }
    } catch (const std::exception& e) {
        err(L"\u7A0B\u5E8F\u53D1\u751F\u5F02\u5E38\uFF1A" + utf8ToWide(e.what()));
        rc = 1;
    } catch (...) {
        err(L"\u7A0B\u5E8F\u53D1\u751F\u672A\u77E5\u5F02\u5E38");
        rc = 1;
    }

    if (rc == 0) {
        postPortIdentityCheck(proj, devCode, noPause);
        resume::clear();
        std::error_code ec;
        fs::remove(L"./.hp_dna_window", ec);
        fs::remove(kTargetFile, ec);
        fs::remove(kArchFile, ec);
        fs::remove(kRomFile, ec);
        fs::remove(identityFix::kIdentityFile, ec);
        println(L"[\u6062\u590D] \u79FB\u690D\u6B65\u9AA4\u5B8C\u6210\uFF0C\u5DF2\u6E05\u9664\u4E2D\u65AD\u8BB0\u5F55");
        println(L"===== 18 \u4E2A\u6B65\u9AA4\u5168\u90E8\u6267\u884C\u5B8C\u6BD5 =====");
    } else {
        resume::State bad = resume::load();
        bad.phase = L"PORT"; bad.stage = L"PORT_STEP";
        bad.step = g_curStep > 0 ? g_curStep : startStep;
        bad.status = L"FAILED"; bad.project = proj.wstring();
        bad.code = devCode; bad.zipOut = zipPath.wstring();
        bad.note = remoteZip;
        resume::save(bad);
        err(L"[\u6062\u590D] \u672C\u6B21\u672A\u5B8C\u6210\uFF0C\u5DF2\u8BB0\u5F55\u4E2D\u65AD\u70B9\uFF08\u7B2C " +
            std::to_wstring(bad.step) +
            L" \u6B65\uFF09\uFF1B\u4E0B\u6B21\u8FD0\u884C port.exe \u6216\u4E3B\u7A0B\u5E8F\u90FD\u4F1A\u8BE2\u95EE\u662F\u5426\u7EED\u8DD1");
    }

    if (!noPause) {
        println(L"");
        print(L"\u6309\u56DE\u8F66\u952E\u9000\u51FA ... ");
        std::wstring dummy;
        std::getline(std::wcin, dummy);
    }
    return rc;
}

