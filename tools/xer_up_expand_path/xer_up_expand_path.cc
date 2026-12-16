// xer_up_expand_path — expand / un-expand environment variables inside
// paths and path lists for the build system.
//
//   xer_up_expand_path [--unexpand] [--list] [<string> ...]
//   xer_up_expand_path --expand-path-list <a;b;c>     (default for PATH)
//
// Modes:
//   (default)      ExpandEnvironmentStringsA on every argument (or on
//                  each stdin line when no arguments are given).
//   --unexpand, -u PathUnExpandEnvStringsA — fold known prefixes back
//                  into %VAR% form.
//   --list, -l     treat each argument as a ';'-separated path list:
//                  expand every entry, drop entries that still contain
//                  unexpanded %VAR%, print the re-joined list.
//
// Exit codes: 0 ok, 1 expansion failed, 2 bad usage.
//
// Why this exists: toolchain env blocks carry PATH entries such as
// "%SystemDrive%\Program Files\..." verbatim; busybox/msys tools then
// happily create a literal directory named "%SystemDrive%" in the
// repo root. The build scripts route PATH through this tool first so
// every entry is fully expanded before any child process sees it.

#include <windows.h>
#include <shlwapi.h>

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr DWORD kBuf = 32768; // ExpandEnvironmentStrings max documented.

bool Expand(const std::string& in, std::string& out) {
    std::vector<char> buf(kBuf);
    DWORD n = ExpandEnvironmentStringsA(in.c_str(), buf.data(), kBuf);
    if (n == 0 || n > kBuf) return false;
    out.assign(buf.data(), n - 1);
    return true;
}

bool Unexpand(const std::string& in, std::string& out) {
    std::vector<char> buf(kBuf);
    if (!PathUnExpandEnvStringsA(in.c_str(), buf.data(),
                                 static_cast<UINT>(kBuf)))
        return false;
    out.assign(buf.data());
    return true;
}

// Expand one ';'-separated list; drop empty entries and entries whose
// %VAR% refused to expand (still containing '%' afterwards).
bool ExpandList(const std::string& in, std::string& out) {
    out.clear();
    size_t pos = 0;
    while (pos <= in.size()) {
        size_t sep = in.find(';', pos);
        std::string item = in.substr(
            pos, sep == std::string::npos ? std::string::npos : sep - pos);
        pos = (sep == std::string::npos) ? in.size() + 1 : sep + 1;
        if (item.empty()) continue;
        std::string ex;
        if (!Expand(item, ex)) return false;
        if (ex.empty() || ex.find('%') != std::string::npos) continue;
        if (!out.empty()) out += ';';
        out += ex;
    }
    return true;
}

int Run(bool unexpand, bool list, const std::vector<std::string>& inputs) {
    auto emit = [&](const std::string& s) -> bool {
        std::string out;
        bool ok = unexpand ? Unexpand(s, out)
                 : list     ? ExpandList(s, out)
                            : Expand(s, out);
        if (!ok) {
            std::fprintf(stderr, "xer_up_expand_path: failed: %s\n",
                         s.c_str());
            return false;
        }
        std::cout << out << "\n";
        return true;
    };

    bool ok = true;
    if (inputs.empty()) {
        std::string line;
        while (std::getline(std::cin, line))
            ok = emit(line) && ok;
    } else {
        for (const auto& s : inputs) ok = emit(s) && ok;
    }
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    bool unexpand = false, list = false;
    std::vector<std::string> inputs;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--unexpand" || a == "-u") unexpand = true;
        else if (a == "--list" || a == "-l" || a == "--expand-path-list")
            list = true;
        else if (a == "--help" || a == "-h") {
            std::puts("xer_up_expand_path [--unexpand] [--list] "
                      "[<string> ...]");
            return 0;
        } else {
            inputs.push_back(a);
        }
    }
    if (unexpand && list) {
        std::fputs("xer_up_expand_path: --unexpand and --list are "
                   "mutually exclusive\n", stderr);
        return 2;
    }
    return Run(unexpand, list, inputs);
}
