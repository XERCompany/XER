#include "builder.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include "deps_config.h"
#include "xer_raw_registry.h"
#include "process_util.h"
#include "state.h"

namespace xer_sync_dev {
namespace {

bool DepSelected(const Options& o, const Dependency& d) {
    return o.dep_filter.empty() || o.dep_filter == d.name;
}

}  // namespace

// Builds every synced dep through its generated xer-<name>.cmake patch
// in one umbrella CMake project rooted at third_party/.xersync-build.
// A single project (rather than per-dep builds) lets the patches'
// `if(TARGET XER-<dep>)` inter-dep links actually resolve — targets
// from earlier manifest entries are visible to later ones. Deps whose
// patch is flagged XER_<NAME>_REQUIRES_CONFIGURE (autotools-only
// upstream — the generated skeleton cannot produce config.h) are
// skipped with a report line; everything else configures and builds
// with ninja keep-going so one broken dep does not sink the rest.
// Static-export fixup: upstream *-targets.cmake reference sibling
// imported targets by name ($<LINK_ONLY:Deflate::Deflate>, ZSTD::ZSTD,
// WebP::webp...) without find_dependency — every static consumer errors
// at generate time. Rewrite those references inside INTERFACE_LINK_*
// properties to concrete library paths from the prefix.
void RewriteExportTargetRefs(const fs::path& prefix) {
    std::error_code ec;
    const fs::path libdir = prefix / "lib";
    const fs::path cmakedir = libdir / "cmake";
    if (!fs::is_directory(cmakedir, ec)) return;
    std::map<std::string, std::string> libs;  // lowercase stem -> path
    for (const auto& le : fs::directory_iterator(libdir, ec)) {
        if (le.path().extension() != ".a") continue;
        std::string stem = le.path().filename().string();
        stem = stem.substr(0, stem.size() - 2);
        std::string low;
        for (char c : stem) low += static_cast<char>(std::tolower(c));
        libs[low] = GenericPath(le.path());
    }
    if (libs.empty()) return;
    auto lookup = [&](const std::string& target) -> std::string {
        std::string t = target;
        const size_t p = t.rfind("::");
        if (p != std::string::npos) t = t.substr(p + 2);
        std::string low;
        for (char c : t) low += static_cast<char>(std::tolower(c));
        // Variant closure of the target basename: archive stems keep their
        // unix "lib" prefix (libz.a), cmake target names usually do not
        // (ZLIB::ZLIB) — and some do the reverse (liblzma::liblzma -> lzma).
        std::set<std::string> variants{low};
        if (low.rfind("lib", 0) == 0) variants.insert(low.substr(3));
        if (low.size() > 3 && low.compare(low.size() - 3, 3, "lib") == 0)
            variants.insert(low.substr(0, low.size() - 3));
        std::set<std::string> more;
        for (const auto& v : variants) {
            more.insert("lib" + v);
            if (v.rfind("lib", 0) == 0) more.insert(v.substr(3));
        }
        variants.insert(more.begin(), more.end());
        for (const auto& cand : variants) {
            auto it = libs.find(cand);
            if (it != libs.end()) return it->second;
        }
        return "";
    };
    auto is_tok_char = [](char c) {
        return isalnum(c) || c == '_' || c == '-' || c == '.' || c == ':';
    };
    for (const auto& fe :
         fs::recursive_directory_iterator(cmakedir, ec)) {
        if (fe.path().extension() != ".cmake") continue;
        std::ifstream in(fe.path());
        if (!in) continue;
        std::string body((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
        std::string out;
        out.reserve(body.size());
        bool changed = false;
        size_t pos = 0;
        while (pos < body.size()) {
            size_t nl = body.find('\n', pos);
            const size_t lend = nl == std::string::npos ? body.size() : nl;
            std::string line = body.substr(pos, lend - pos);
            if (line.find("INTERFACE_LINK") != std::string::npos &&
                line.find("::") != std::string::npos) {
                // Only rewrite inside the property VALUE: the command's
                // target argument (set_target_properties(Foo::Bar ...))
                // must stay a target name, or cmake errors on a path.
                const size_t scan_start = line.find("INTERFACE_LINK");
                std::string nline = line.substr(0, scan_start);
                size_t lp = scan_start;
                while (lp < line.size()) {
                    // match genex refs first — upstream exports escape the
                    // '$' as '\$', so accept both spellings and consume the
                    // whole construct including the closing '>'.
                    size_t gstart = lp;
                    bool escaped = false;
                    if (line.compare(lp, 13, "\\$<LINK_ONLY:") == 0) {
                        escaped = true;
                    } else if (line.compare(lp, 12, "$<LINK_ONLY:") != 0) {
                        gstart = std::string::npos;
                    }
                    if (gstart != std::string::npos) {
                        const size_t hdr = escaped ? 13 : 12;
                        size_t close = line.find('>', lp);
                        if (close == std::string::npos) break;
                        const std::string ref =
                            line.substr(lp + hdr, close - lp - hdr);
                        const std::string lib = lookup(ref);
                        if (!lib.empty()) {
                            nline += lib;
                            changed = true;
                        } else {
                            nline += line.substr(lp, close - lp + 1);
                        }
                        lp = close + 1;
                        continue;
                    }
                    // match a namespaced token
                    if (isalpha(line[lp]) || line[lp] == '_') {
                        size_t te = lp;
                        while (te < line.size() && is_tok_char(line[te]))
                            ++te;
                        const std::string tok = line.substr(lp, te - lp);
                        if (tok.find("::") != std::string::npos) {
                            const std::string lib = lookup(tok);
                            if (!lib.empty()) {
                                nline += lib;
                                changed = true;
                                lp = te;
                                continue;
                            }
                        }
                        nline += line.substr(lp, te - lp);
                        lp = te;
                        continue;
                    }
                    nline += line[lp];
                    ++lp;
                }
                if (lp < line.size()) nline += line.substr(lp);
                out += nline;
            } else {
                out += line;
            }
            if (nl == std::string::npos) break;
            out += '\n';
            pos = nl + 1;
        }
        if (changed) {
            std::ofstream o(fe.path(), std::ios::trunc);
            o << out;
        }
    }
}

// Mirror stamps inside the shared prefix: CI caches the prefix only
// (the build tree with gigabytes of objects is disposable), so
// prefix/.stamps/<dep>.ok is what makes cross-run incremental resume
// possible. The projdir stamp still short-circuits in-tree rebuilds.
namespace {
fs::path PrefixStampPath(const fs::path& prefix,
                         const std::string& name) {
    return prefix / ".stamps" / (name + ".ok");
}
bool HasOkStamp(const fs::path& projstamp, const fs::path& prefix,
                const std::string& name, bool force) {
    if (force) return false;
    std::error_code ec;
    if (fs::is_regular_file(projstamp, ec)) return true;
    return fs::is_regular_file(PrefixStampPath(prefix, name), ec);
}
void WriteOkStamp(const fs::path& projstamp, const fs::path& prefix,
                  const std::string& name) {
    {
        std::ofstream st(projstamp);
        st << "ok\n";
    }
    std::error_code ec;
    fs::create_directories(prefix / ".stamps", ec);
    std::ofstream st(PrefixStampPath(prefix, name));
    st << "ok\n";
}
#ifdef _WIN32
// Windows posix driver: autotools configure/make need a posix shell and
// unix userland. The supported provider is the busybox layer shipped
// inside the llvm-mingw dep itself (win32-native bash, GNU make, sed,
// awk, grep - no MSYS2 anywhere). Posix command lines are written to a
// .sh script and executed with that bash, which sidesteps the cmd.exe
// quoting layer entirely (RunProcess uses _popen -> cmd /c).
fs::path BusyboxBash(const fs::path& output_dir) {
    std::error_code ec;
    const fs::path bb =
        output_dir / "llvm-mingw" / "busybox" / "bin" / "bash.exe";
    if (fs::is_regular_file(bb, ec)) return bb;
    return {};
}
#endif
}  // namespace

int DepBuilder::BuildAll(const Manifest& m, const Options& o) {
    const DepsConfig extcfg =
        LoadDepsConfig(m.manifest_path.empty() ? fs::path("3RD.xersyunc")
                                               : fs::path(m.manifest_path),
                       o.deps_config);
    if (extcfg.loaded)
        std::printf("deps-config: external configuration loaded\n");
    const auto merged_ovr = extcfg.MergedOverrides();
    const auto merged_hints = extcfg.MergedOrderHints();
    const auto merged_custom = extcfg.MergedCustomBuild();

    // Per-dep isolated builds under third_party/.xersync-build/<dep>/:
    //   <dep>/CMakeLists.txt  — generated mini-project including the patch
    //   <dep>/build/          — cmake -B build tree
    //   <dep>/.ok             — stamp written after a successful build
    // Isolation beats the single umbrella project here: one dep's
    // configure error (SDL2 probing system X11, opencv, ...) must not
    // abort a hundred unrelated deps, and a re-run resumes — deps with
    // a stamp are skipped unless --force. The cost is inter-dep
    // if(TARGET XER-<dep>) links not resolving across projects; static
    // archives still link fine at final consumption time.
    const fs::path root = m.output_dir / ".xersync-build";
    std::error_code ec;
    fs::create_directories(root, ec);

// cmake binary: XER_CMAKE env override, else PATH. Recent deps need
    // cmake >= 3.24 (openvdb & co) — apt's 3.22 is too old, a pip
    // cmake in ~/.local/bin works.
    const char* env_cmake = std::getenv("XER_CMAKE");
    const std::string cmake_bin =
        env_cmake && *env_cmake ? env_cmake : "cmake";

    int built = 0, failed = 0, skipped = 0, stamped = 0;
    std::vector<std::string> failed_names;

    // --- include-graph build order --------------------------------------
    // Analyze every present dep (libclang include scan when available,
    // textual fallback) and topologically sort so that the libraries
    // other deps include come first — inter-dep static archives must
    // exist before their consumers configure against them. Cyclic or
    // unresolved rests keep manifest order at the end.
    std::vector<const Dependency*> ordered;
    {
        std::set<std::string> manifest_names;
        for (const auto& d : m.deps) manifest_names.insert(d.name);

        std::map<std::string, std::set<std::string>> needs;
        std::map<std::string, const Dependency*> by_name;
        // Binary-tarball deps (llvm-mingw, w64devkit, cuda, ...) are not
        // build units — their include dirs only *resolve* other deps'
        // system headers, so they show up as edges everywhere and would
        // poison the ordering. Toolchain/sysroot resolution is not a
        // build dependency: drop binary-kind targets from the graph.
        std::set<std::string> binary_deps;
        for (const auto& d : m.deps)
            if (d.kind == DepKind::kBinary) binary_deps.insert(d.name);
        // Edge source of truth: the cmake-gen patch header
        // ("# Inter-dep includes detected: foo xN barxM" — tokens carry
        // their hit-count suffix). cmake-gen already ran the libclang /
        // textual analysis; re-probing ~150 dep trees here costs many
        // minutes for zero new information. Deps whose patch lacks the
        // line are treated as edge-less.
        for (const auto& d : m.deps) {
            if (!DepSelected(o, d)) continue;
            std::error_code dec;
            if (!fs::is_directory(DepDir(m, d), dec)) continue;
            const fs::path patch = PatchPath(m, d);
            if (!fs::is_regular_file(patch, dec)) continue;
            by_name[d.name] = &d;
            std::ifstream pin(patch);
            std::string line;
            while (std::getline(pin, line)) {
                if (!StartsWith(line, "# Inter-dep includes detected:"))
                    continue;
                if (line.size() > 2000) break;  // truncated in gen
                std::istringstream iss(
                    line.substr(std::string("# Inter-dep includes detected:").size()));
                std::string tok;
                while (iss >> tok) {
                    // strip the x<count> suffix cmake-gen appends
                    const size_t x = tok.rfind('x');
                    if (x != std::string::npos && x > 0 &&
                        tok.find_first_not_of("0123456789", x + 1) ==
                            std::string::npos) {
                        tok = tok.substr(0, x);
                    }
                    if (tok != d.name && manifest_names.count(tok) &&
                        !binary_deps.count(tok))
                        needs[d.name].insert(tok);
                }
                break;
            }
            const auto hint = merged_hints.find(d.name);
            if (hint != merged_hints.end()) {
                for (const auto& n : hint->second)
                    if (manifest_names.count(n)) needs[d.name].insert(n);
            }
            if (o.verbose && needs.count(d.name)) {
                std::string edges;
                for (const auto& n : needs[d.name]) edges += " " + n;
                std::printf("graph %-14s needs:%s\n", d.name.c_str(),
                            edges.c_str());
            }
        }
        // Kahn: emit deps with all needs already emitted.
        std::set<std::string> emitted;
        bool progress = true;
        while (progress) {
            progress = false;
            for (const auto& d : m.deps) {  // manifest order = tiebreak
                const auto it = by_name.find(d.name);
                if (it == by_name.end() || emitted.count(d.name)) continue;
                bool ready = true;
                for (const auto& n : needs[d.name]) {
                    if (by_name.count(n) && !emitted.count(n)) {
                        ready = false;
                        break;
                    }
                }
                if (ready) {
                    ordered.push_back(it->second);
                    emitted.insert(d.name);
                    progress = true;
                }
            }
        }
        // cycles / leftovers: force-emit in manifest order but still
        // preferring nodes whose needs are satisfied — a strict Kahn
        // deadlocks whole chains when any transitive need sits in a
        // cycle (e.g. shaderc waited on glslang because spirv-cross is
        // cyclic elsewhere), which then emitted shaderc BEFORE glslang.
        {
            std::vector<const Dependency*> rest;
            for (const auto& d : m.deps) {
                const auto it = by_name.find(d.name);
                if (it != by_name.end() && !emitted.count(d.name))
                    rest.push_back(it->second);
            }
            while (!rest.empty()) {
                size_t pick = 0;
                for (size_t i = 0; i < rest.size(); ++i) {
                    bool ready = true;
                    for (const auto& n : needs[rest[i]->name]) {
                        if (by_name.count(n) && !emitted.count(n)) {
                            ready = false;
                            break;
                        }
                    }
                    if (ready) { pick = i; break; }
                }
                ordered.push_back(rest[pick]);
                emitted.insert(rest[pick]->name);
                rest.erase(rest.begin() + pick);
            }
        }
        if (o.verbose) {
            std::string ord;
            for (const auto* d : ordered) ord += " " + d->name;
            std::printf("build order:%s\n", ord.c_str());
        }
    }

    for (const auto& dref : ordered) {
        const Dependency& d = *dref;
        if (!DepSelected(o, d)) continue;
        std::error_code dec;
        if (!fs::is_directory(DepDir(m, d), dec)) {
            if (o.verbose)
                std::printf("%-14s skip — not synced\n", d.name.c_str());
            ++skipped;
            continue;
        }
        // --- autotools driver -------------------------------------------
        // Deps whose upstream build is configure+make (ffmpeg, x264,
        // openssl…) carry REQUIRES_CONFIGURE in their generated patch or
        // build_driver: autotools in their XERRaw. Instead of skipping,
        // drive the standard pipeline with prefix-chained pkg-config so
        // they resolve sibling deps from the shared prefix.
        fs::path prefix_early = root / "prefix";
        if (!o.install_dir_deps.empty()) prefix_early = o.install_dir_deps;
        if (o.sandbox) prefix_early = root / d.name / "prefix";

        // --- binary-tarball deps ---------------------------------------
        // Prebuilt distributions (ffmpeg-builds, onnxruntime, fftw, cef…)
        // have nothing to compile: install their conventional payload
        // layout straight into the shared prefix so consumers resolve
        // headers/libs/.pc files there. Toolchain packages (llvm-mingw,
        // w64devkit, pkg-config-lite) are NOT project dependencies — they
        // must never leak CRT headers or compiler runtime archives into
        // the consumer prefix, so they are skipped here.
        if (d.kind == DepKind::kBinary) {
            const fs::path projdir = root / d.name;
            const fs::path stamp = projdir / ".ok";
            if (HasOkStamp(stamp, prefix_early, d.name, o.force)) {
                ++stamped;
                if (o.verbose)
                    std::printf("%-14s already installed (.ok)\n", d.name.c_str());
                continue;
            }
            static const std::set<std::string> kToolchainDeps = {
                "llvm-mingw", "w64devkit", "pkg-config-lite",
            };
            if (kToolchainDeps.count(d.name)) {
                ++skipped;
                if (o.verbose)
                    std::printf("%-14s skip — toolchain package, not a project dependency\n",
                                d.name.c_str());
                continue;
            }
            const fs::path depdir = DepDir(m, d);
            auto has_artifacts = [](const fs::path& dir) {
                std::error_code e2;
                for (const char* c : {"include", "lib", "lib64", "bin"}) {
                    if (fs::is_directory(dir / c, e2)) return true;
                }
                return false;
            };
            fs::path payload = depdir;
            if (!has_artifacts(payload)) {
                std::error_code e2;
                for (const auto& e : fs::directory_iterator(payload, e2)) {
                    if (e.is_directory(e2) && has_artifacts(e.path())) {
                        payload = e.path();
                        break;
                    }
                }
            }
            int copied_dirs = 0;
            std::error_code cec;
            const std::pair<const char*, const char*> kLayout[] = {
                {"include", "include"},
                {"lib", "lib"},
                {"lib64", "lib"},
                {"bin", "bin"},
            };
            for (const auto& [src_name, dst_name] : kLayout) {
                const fs::path src = payload / src_name;
                if (!fs::is_directory(src, cec)) continue;
                const fs::path dst = prefix_early / dst_name;
                fs::create_directories(dst, cec);
                // Copy the CONTENTS of include/lib/bin into the prefix —
                // fs::copy of the directory itself would nest it as
                // prefix/include/include.
                bool ok = true;
                for (const auto& entry : fs::directory_iterator(src, cec)) {
                    fs::copy(entry.path(), dst / entry.path().filename(),
                             fs::copy_options::recursive |
                                 fs::copy_options::overwrite_existing,
                             cec);
                    if (cec) { ok = false; break; }
                }
                if (ok && !cec) ++copied_dirs;
            }
            fs::create_directories(projdir, cec);
            if (copied_dirs > 0) {
                WriteOkStamp(stamp, prefix_early, d.name);
                ++built;
                std::printf("%-14s installed (binary, %d dirs -> prefix)\n",
                            d.name.c_str(), copied_dirs);
                continue;
            }
            // No include/lib/bin payload: this is a SOURCE tarball
            // (sqlite amalgamation, boost/fftw3 source zip), not a
            // prebuilt binary — fall through to the cmake/autotools
            // build path instead of skipping.
        }

        // Header-only tarball deps (boost): no compilation at all —
        // copy the configured include tree into the prefix verbatim.
        {
            const DepsConfig hcfg = LoadDepsConfig(
                m.manifest_path.empty() ? fs::path("3RD.xersyunc")
                                        : fs::path(m.manifest_path),
                o.deps_config);
            const auto hc = hcfg.header_copy.find(d.name);
            if (hc != hcfg.header_copy.end()) {
                const fs::path projdir2 = root / d.name;
                const fs::path stamp2 = projdir2 / ".ok";
                if (HasOkStamp(stamp2, prefix_early, d.name, o.force)) {
                    ++stamped;
                    continue;
                }
                const fs::path depdir = DepDir(m, d);
                fs::path tree;
                std::error_code hec;
                for (const fs::path& base : {depdir, depdir / fs::path()}) {
                    if (fs::is_directory(base / hc->second, hec)) {
                        tree = base / hc->second;
                        break;
                    }
                }
                if (tree.empty()) {
                    // one level deep (boost_1_88_0/boost style)
                    for (const auto& e : fs::directory_iterator(depdir, hec)) {
                        if (e.is_directory(hec) &&
                            fs::is_directory(e.path() / hc->second, hec)) {
                            tree = e.path() / hc->second;
                            break;
                        }
                    }
                }
                if (tree.empty()) {
                    ++failed;
                    failed_names.push_back(d.name + " (header_copy missing)");
                    std::printf("%-14s HEADER_COPY FAILED\n", d.name.c_str());
                    continue;
                }
                fs::create_directories(prefix_early / "include", hec);
                fs::copy(tree, prefix_early / "include" / hc->second,
                         fs::copy_options::recursive |
                             fs::copy_options::overwrite_existing,
                         hec);
                if (hec) {
                    ++failed;
                    failed_names.push_back(d.name + " (header_copy)");
                    std::printf("%-14s HEADER_COPY FAILED\n", d.name.c_str());
                    continue;
                }
                fs::create_directories(projdir2, hec);
                WriteOkStamp(stamp2, prefix_early, d.name);
                ++built;
                std::printf("%-14s installed (header-only)\n", d.name.c_str());
                continue;
            }
        }

        // Script driver: xer-shims/<dep>/build.py next to the manifest
        // overrides both the cmake and autotools paths. Needed by deps
        // whose native build system is not cmake at all (skia/gn): the
        // script receives argv <prefix> <depdir> <builddir> <manifestdir>
        // and exits nonzero on failure. Output/stamp handling mirrors the
        // other drivers.
        {
            const fs::path scriptdrv =
                fs::path(m.manifest_path).parent_path() / "xer-shims" /
                d.name / "build.py";
            std::error_code scdec;
            if (!m.manifest_path.empty() &&
                fs::is_regular_file(scriptdrv, scdec)) {
                const fs::path projdir = root / d.name;
                const fs::path stamp = projdir / ".ok";
                if (HasOkStamp(stamp, prefix_early, d.name, o.force)) {
                    ++stamped;
                    if (o.verbose)
                        std::printf("%-14s already built (.ok)\n",
                                    d.name.c_str());
                    continue;
                }
                fs::create_directories(projdir, scdec);
                std::string py = "python";
                const char* pyenv = std::getenv("XER_SYNC_DEV_PYTHON");
                if (pyenv && *pyenv) py = pyenv;
                const std::string cmdline =
                    py + " " + ShellQuote(GenericPath(scriptdrv)) + " " +
                    ShellQuote(GenericPath(prefix_early)) + " " +
                    ShellQuote(GenericPath(DepDir(m, d))) + " " +
                    ShellQuote(GenericPath(projdir)) + " " +
                    ShellQuote(GenericPath(
                        fs::path(m.manifest_path).parent_path()));
                ProcResult pr = RunProcess(cmdline, true, 5400000);
                if (pr.exit_code != 0) {
                    ++failed;
                    failed_names.push_back(d.name + " (script driver)");
                    std::printf("%-14s SCRIPT DRIVER FAILED\n", d.name.c_str());
                    if (!pr.output.empty()) {
                        std::istringstream iss(pr.output);
                        std::string line;
                        std::vector<std::string> lines;
                        while (std::getline(iss, line)) lines.push_back(line);
                        const size_t tailn = 12;
                        const size_t start =
                            lines.size() > tailn ? lines.size() - tailn : 0;
                        std::printf("---- %s driver tail ----\n", d.name.c_str());
                        for (size_t i = start; i < lines.size(); ++i)
                            std::printf("%s\n", lines[i].c_str());
                    }
                    continue;
                }
                fs::create_directories(projdir, scdec);
                WriteOkStamp(stamp, prefix_early, d.name);
                ++built;
                std::printf("%-14s built (script driver)\n", d.name.c_str());
                continue;
            }
        }

        bool autotools_dep = false;
        {
            XerRaw xr;
            if (FetchXerRaw(d.name, &xr) && xr.build_driver == "autotools")
                autotools_dep = true;
        }
        const fs::path patch0 = PatchPath(m, d);
        if (!autotools_dep && fs::is_regular_file(patch0, dec)) {
            std::ifstream pin(patch0);
            const std::string head((std::istreambuf_iterator<char>(pin)),
                                   std::istreambuf_iterator<char>());
            if (head.find("REQUIRES_CONFIGURE") != std::string::npos)
                autotools_dep = true;
        }
        if (autotools_dep) {
            const fs::path projdir = root / d.name;
            const fs::path bdir = projdir / "build";
            const fs::path stamp = projdir / ".ok";
            if (HasOkStamp(stamp, prefix_early, d.name, o.force)) {
                ++stamped;
                if (o.verbose)
                    std::printf("%-14s already built (.ok)\n", d.name.c_str());
                continue;
            }
            const fs::path srcdir = DepDir(m, d);
            fs::create_directories(bdir, dec);
            // run_posix: execute a posix shell command line. Linux/macOS
            // popen already runs under /bin/sh; on Windows the line is
            // written to a script and run with the llvm-mingw busybox
            // bash (see BusyboxBash). A missing busybox layer fails the
            // command - surfaced as a configure failure below.
            auto run_posix = [&](const std::string& cmdline,
                                 long timeout_ms) -> ProcResult {
#ifdef _WIN32
                const fs::path bash = BusyboxBash(m.output_dir);
                if (bash.empty()) return ProcResult{};
                const fs::path script = bdir / "xsd-posix-driver.sh";
                {
                    std::ofstream sf(script, std::ios::binary);
                    sf << cmdline << "\n";
                }
                // cmd.exe /c mangles command lines that chain several
                // quoted tokens (its quote-stripping rules) — observed
                // as "The filename, directory name, or volume label
                // syntax is incorrect" before bash even starts. A .bat
                // wrapper carries the exact invocation; cmd executes
                // batch files verbatim.
                const fs::path wrapper = bdir / "xsd-posix-driver.bat";
                {
                    std::ofstream bf(wrapper, std::ios::binary);
                    bf << "@echo off\r\n"
                       << ShellQuote(GenericPath(bash)) << " "
                       << ShellQuote(GenericPath(script)) << "\r\n";
                }
                return RunProcess(ShellQuote(GenericPath(wrapper)),
                                  true, timeout_ms);
#else
                return RunProcess(cmdline, true, timeout_ms);
#endif
            };
            std::string env =
                "PKG_CONFIG_PATH=" + ShellQuote(GenericPath(prefix_early / "lib" / "pkgconfig")) +
                " CPPFLAGS=-I" + ShellQuote(GenericPath(prefix_early / "include")) +
                " LDFLAGS=-L" + ShellQuote(GenericPath(prefix_early / "lib"));
#ifdef _WIN32
            // busybox-w32 uses ';' as PATH separator; the busybox posix
            // layer and the llvm-mingw compiler binaries go first so
            // configure probes clang (never a host gcc/MSVC) and finds
            // GNU make plus the unix userland.
            // perl-driven Configure scripts (openssl) need a perl the
            // busybox layer does not ship; the only supported provider
            // is the perl of a git-for-windows install (preinstalled on
            // every CI runner and most dev machines). It goes LAST on
            // PATH: a fallback for perl.exe only, never shadowing the
            // busybox userland or the toolchain.
            // Probe order: the manifest strawberry-perl dep first
            // (self-contained, synced by xer_sync_dev itself), then a
            // machine-wide Strawberry install, then git-for-windows perl
            // as last resort.
            std::string gitbin;
            const std::string sp_manifest = GenericPath(
                m.output_dir / "strawberry-perl" / "perl" / "bin");
            const char* gcands[] = {
                "C:/Program Files/Git/usr/bin",
                "C:/Program Files (x86)/Git/usr/bin",
                sp_manifest.c_str(), "C:/Strawberry/perl/bin"};
            for (const char* gcand : gcands) {
                std::error_code gec;
                if (fs::is_regular_file(fs::path(gcand) / "perl.exe", gec)) {
                    gitbin = std::string(";") + gcand;
                    break;
                }
            }
            env += " PATH=" + ShellQuote(
                GenericPath(prefix_early / "bin") + ";" +
                GenericPath(m.output_dir / "llvm-mingw" / "busybox" / "bin") + ";" +
                GenericPath(m.output_dir / "llvm-mingw" / "bin") +
                gitbin + ";$PATH");
            {
                std::error_code plec;
                const fs::path perloverlay =
                    fs::path(m.manifest_path).parent_path() /
                    "xer-shims" / "perl-core";
                if (fs::is_directory(perloverlay, plec)) {
                    std::string plstr = GenericPath(perloverlay);
                    // msys perl reads C:/x as relative — export
                    // the overlay in /c/x drive-less form.
                    if (plstr.size() > 2 && plstr[1] == ':' &&
                        plstr[2] == '/')
                        plstr = "/" +
                                std::string(1, (char)tolower(plstr[0])) +
                                plstr.substr(2);
                    env += " PERL5LIB=" + ShellQuote(plstr);
                }
            }
            env += " CC=clang CXX=clang++ AR=llvm-ar RANLIB=llvm-ranlib"
                   " NM=llvm-nm STRIP=llvm-strip DLLTOOL=llvm-dlltool"
                   " WINDRES=windres RC=windres"
                   " CFLAGS=-O2 CXXFLAGS=-O2";
#else
            env += " PATH=" + ShellQuote(GenericPath(prefix_early / "bin")) + ":$PATH";
#endif
            // Case-sensitive probe: on Windows is_regular_file()
            // matches "Configure" for a "configure" query, which would
            // misroute openssl into the autoconf branch.
            bool has_configure = false, has_Configure = false;
            for (const auto& de : fs::directory_iterator(srcdir, dec)) {
                const std::string fn = de.path().filename().string();
                if (fn == "configure") has_configure = true;
                if (fn == "Configure") has_Configure = true;
            }
            // no configure yet but autogen/bootstrap present → generate it
            if (!has_configure && !has_Configure) {
                for (const char* gen : {"autogen.sh", "bootstrap", "bootstrap.sh"}) {
                    if (fs::is_regular_file(srcdir / gen, dec)) {
                        run_posix("cd " + ShellQuote(GenericPath(srcdir)) +
                                   " && " + env + " sh ./" + gen, 600000);
                        break;
                    }
                }
            }
            // openssl-style trees ship a perl Configure instead of an
            // autoconf configure — same prefix semantics, no autoconf
            // flags though (--disable-shared is spelled "no-shared").
            bool perl_configure = false;
            if (!has_configure && has_Configure) {
                perl_configure = true;
            }
            if (!has_configure && !perl_configure) {
                if (o.verbose)
                    std::printf("%-14s skip — no configure script\n", d.name.c_str());
                ++skipped;
                continue;
            }
            std::string args;
            std::string cfgprog;
            if (perl_configure) {
#ifdef _WIN32
                // msys perl (git-for-windows) reads C:/x as a
                // RELATIVE path — Configure then misresolves its
                // own module lib and rejects --prefix as not
                // absolute. Feed it /x/... drive-less paths.
                // Path form negotiation: cygwin/git perl accepts
                // BOTH c:/x and /c/x as absolute, but the busybox-w32
                // posix tools (cp/install in install recipes) only
                // understand the drive-letter form. c:/x is the only
                // spelling both sides accept — /c/x makes busybox cp
                // fail to create install targets.
                auto msys = [](std::string s) {
                    if (s.size() > 2 && s[1] == ':' && s[2] == '/' &&
                        s[0] >= 'A' && s[0] <= 'Z')
                        s[0] = (char)tolower(s[0]);
                    return s;
                };
                args = "--prefix=" + msys(GenericPath(prefix_early)) +
                       " no-shared";
                // Invoke Configure by its RELATIVE path from the
                // build dir: every path openssl records in the
                // generated Makefile then stays drive-less and
                // relative, so neither msys perl nor busybox-w32
                // make ever trips over C:/ vs /c/ semantics.
                std::error_code relec;
                fs::path relcfg = fs::relative(srcdir / "Configure",
                                               bdir, relec);
                if (relec) relcfg = srcdir / "Configure";
                cfgprog = "perl " +
                          ShellQuote(msys(GenericPath(relcfg)));
#else
                args = "--prefix=" + GenericPath(prefix_early) + " no-shared";
                cfgprog = "perl " + ShellQuote(GenericPath(srcdir / "Configure"));
#endif
            } else {
                args = "--prefix=" + ShellQuote(GenericPath(prefix_early)) +
                       " --disable-shared --enable-static";
                cfgprog = ShellQuote(GenericPath(srcdir / "configure"));
            }
            const auto aa = extcfg.autotools_args.find(d.name);
            if (aa != extcfg.autotools_args.end()) args += " " + aa->second;
            const std::string cfr =
                "cd " + ShellQuote(GenericPath(bdir)) + " && " + env +
                " " + cfgprog + " " + args;
            const ProcResult cfgr = run_posix(cfr, 1800000);
            if (!cfgr.ran || cfgr.exit_code != 0) {
                ++failed;
                failed_names.push_back(d.name + " (configure)");
                std::printf("%-14s CONFIGURE FAILED\n", d.name.c_str());
                if (o.verbose) {
                    const std::string& t = cfgr.output;
                    const size_t tl = t.size() > 1500 ? t.size() - 1500 : 0;
                    std::printf("---- %s configure tail ----\n%s\n",
                                d.name.c_str(), t.substr(tl).c_str());
                }
                continue;
            }
            // AUTOCONF/AUTOMAKE/ACLOCAL/AUTOHEADER overrides: tarball
            // timestamps often make make try to regenerate the autotools
            // chain (aclocal-1.16 &co missing on bare machines) — the
            // shipped configure is authoritative.
            const std::string nomaint =
                " AUTOCONF=true AUTOMAKE=true ACLOCAL=true AUTOHEADER=true"
                " M4=m4 MAKEINFO=true";
            const ProcResult mr = run_posix(
                "cd " + ShellQuote(GenericPath(bdir)) + " && " + env +
                " make -j" + std::to_string(std::max(2u, std::thread::hardware_concurrency() / 2)) +
                nomaint,
                3600000);
            if (!mr.ran || mr.exit_code != 0) {
                ++failed;
                failed_names.push_back(d.name + " (build)");
                std::printf("%-14s BUILD FAILED\n", d.name.c_str());
                if (o.verbose) {
                    const std::string& t = mr.output;
                    const size_t tl = t.size() > 1500 ? t.size() - 1500 : 0;
                    std::printf("---- %s build tail ----\n%s\n",
                                d.name.c_str(), t.substr(tl).c_str());
                }
                continue;
            }
            if (!o.no_install_targetdeps) {
                const ProcResult ir = run_posix(
                    "cd " + ShellQuote(GenericPath(bdir)) + " && " + env +
                    " make install" + nomaint, 900000);
                if (!ir.ran || ir.exit_code != 0) {
                    ++failed;
                    failed_names.push_back(d.name + " (install)");
                    std::printf("%-14s INSTALL FAILED\n", d.name.c_str());
                    if (o.verbose) {
                        const std::string& t = ir.output;
                        const size_t tl = t.size() > 1200 ? t.size() - 1200 : 0;
                        std::printf("---- %s install tail ----\n%s\n",
                                    d.name.c_str(), t.substr(tl).c_str());
                    }
                    continue;
                }
            }
            WriteOkStamp(stamp, prefix_early, d.name);
            ++built;
            std::printf("%-14s built\n", d.name.c_str());
            continue;
        }

        const fs::path patch = PatchPath(m, d);
        if (!fs::is_regular_file(patch, dec)) {
            if (o.verbose)
                std::printf("%-14s skip — no patch (cmake-gen)\n",
                            d.name.c_str());
            ++skipped;
            continue;
        }
        std::string pbody;
        {
            std::ifstream pin(patch);
            pbody.assign((std::istreambuf_iterator<char>(pin)),
                         std::istreambuf_iterator<char>());
            if (pbody.find("REQUIRES_CONFIGURE") != std::string::npos) {
                if (o.verbose)
                    std::printf("%-14s skip — autotools-only\n",
                                d.name.c_str());
                ++skipped;
                continue;
            }
            // Deps that cannot be built by the generated per-dep
            // mini-project at all: llvm-project's cmake lives in llvm/
            // with its own LLVM_ENABLE_PROJECTS driver (the static-lib
            // patch tries to compile compiler-rt/clang into one archive
            // and cannot work), and rav1e/dovi are Rust/cargo projects.
            if (merged_custom.count(d.name)) {
                if (o.verbose)
                    std::printf("%-14s skip — needs custom build driver\n",
                                d.name.c_str());
                ++skipped;
                continue;
            }
        }

        const fs::path projdir = root / d.name;
        const fs::path bdir = projdir / "build";
        const fs::path stamp = projdir / ".ok";
        if (HasOkStamp(stamp, prefix_early, d.name, o.force)) {
            ++stamped;
            if (o.verbose)
                std::printf("%-14s already built (.ok)\n", d.name.c_str());
            continue;
        }

        fs::create_directories(projdir, ec);
        {
            std::ofstream out(projdir / "CMakeLists.txt");
            out << "cmake_minimum_required(VERSION 3.21)\n"
                << "project(xerdep_" << d.name << " C CXX ASM)\n"
                << "# generated by xer_sync_dev cmake-build-all\n"
                << "set(CMAKE_CXX_STANDARD 23)\n"
                << "set(CMAKE_C_STANDARD 11)\n"
                << "set(CMAKE_POSITION_INDEPENDENT_CODE ON)\n"
                << "set(XER_DEP_STANDALONE ON)\n";
            // compile_flags go INTO the generated mini-project rather
            // than the configure command line: cmd.exe strips the quotes
            // around -DCMAKE_C_FLAGS="..." values, so multi-token flags
            // silently fell off the configure line (observed: -msse4.1
            // never reached mupdf's cache). Inside CMakeLists they are
            // quoting-proof.
            {
                const auto cf0 = extcfg.compile_flags.find(d.name);
                if (cf0 != extcfg.compile_flags.end()) {
                    std::string fl = cf0->second;
                    const std::string tp = GenericPath(m.output_dir);
                    for (size_t p = fl.find("{TP}"); p != std::string::npos;
                         p = fl.find("{TP}"))
                        fl.replace(p, 4, tp);
                    out << "string(APPEND CMAKE_C_FLAGS \" " << fl << "\")\n"
                        << "string(APPEND CMAKE_CXX_FLAGS \" " << fl << "\")\n";
                }
            }
            out << "include(\"" << patch.generic_string() << "\")\n"
                << "add_custom_target(xerdep_all ALL)\n"
                << "if(TARGET XER-" << d.name << ")\n"
                << "  add_dependencies(xerdep_all XER-" << d.name << ")\n"
                << "endif()\n";
        }

        // Install-prefix chaining: every dep configures with
        // CMAKE_PREFIX_PATH + CMAKE_INSTALL_PREFIX pointed at the shared
        // <root>/prefix and is `cmake --install`ed after building. Deps
        // are processed in include-graph order, so when re2's upstream
        // CMakeLists runs find_package(absl), abseil-cpp's exported
        // config is already installed there — per-dep isolation no
        // longer blinds siblings to each other. Generated static-lib and
        // header-only patches carry their own install rules (archive +
        // headers), so every dep lands in the shared prefix.
        fs::path prefix = root / "prefix";
        if (!o.install_dir_deps.empty())
            prefix = o.install_dir_deps;
        if (o.sandbox)
            prefix = root / d.name / "prefix";
        // The mini-project is ALWAYS the configure source: only there
        // does the wrapper patch run (noise-off cache pre-seed, werror
        // strip, XER-<dep> aliasing). Configuring the upstream dep dir
        // directly bypasses all of it — upstream then enables its
        // tests/benchmarks (PROJECT_IS_TOP_LEVEL logic), FetchContents
        // googletest/benchmark and drowns in -Werror. Subdirectory
        // install rules still install into the shared prefix.
        fs::path srcdir = projdir;
        std::string cfg =
            cmake_bin + " -S " + ShellQuote(GenericPath(srcdir)) +
            " -B " + ShellQuote(GenericPath(bdir)) +
            " -G Ninja -DCMAKE_BUILD_TYPE=Release"
            " -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
            " -DCMAKE_INSTALL_PREFIX=" + ShellQuote(GenericPath(prefix)) +
            " -DCMAKE_PREFIX_PATH=" + ShellQuote(GenericPath(prefix));
        // Many upstreams gate their install rules behind an option that
        // defaults to PROJECT_IS_TOP_LEVEL (e.g. ABSL_ENABLE_INSTALL,
        // VULKAN_HEADERS_ENABLE_INSTALL). As a subproject those rules
        // vanish and downstream deps never see the exports. Scan the
        // upstream CMakeLists for such options and force them ON: an
        // existing cache entry wins over option().
        {
            const fs::path up = m.output_dir / d.name / "CMakeLists.txt";
            std::ifstream cin(up);
            if (cin) {
                std::string ctext((std::istreambuf_iterator<char>(cin)),
                                  std::istreambuf_iterator<char>());
                const std::string upper = ctext;  // options are case-sensitive
                size_t pos = 0;
                while ((pos = upper.find("option(", pos)) != std::string::npos) {
                    size_t end = upper.find_first_not_of(
                        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_", pos + 7);
                    if (end != std::string::npos) {
                        const std::string name = upper.substr(pos + 7, end - pos - 7);
                        if (name.find("INSTALL") != std::string::npos)
                            cfg += " -D" + name + "=ON";
                    }
                    pos += 7;
                }
            }
        }
        cfg += " -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF"
           " -DCMAKE_POSITION_INDEPENDENT_CODE=ON"
           " -DCMAKE_CXX_STANDARD=23";
        // Expose the shared prefix headers to the compiler: deps built
        // from generated static-lib patches (no upstream cmake package
        // config) still need sibling headers — including nested layouts
        // like freetype's include/freetype2. One -I per direct subdir.
        {
            std::string incflags;
            std::error_code iec;
            const fs::path incroot = prefix / "include";
            if (fs::is_directory(incroot, iec))
                incflags = "-I" + GenericPath(incroot);
            for (const auto& sub : extcfg.include_subdirs) {
                const fs::path sd = incroot / sub;
                if (fs::is_directory(sd, iec))
                    incflags += " -I" + GenericPath(sd);
            }
            const auto cf = extcfg.compile_flags.find(d.name);
            std::string extra;
            if (cf != extcfg.compile_flags.end()) {
                extra = " " + cf->second;
                const std::string tp = GenericPath(m.output_dir);
                for (size_t p = extra.find("{TP}"); p != std::string::npos;
                     p = extra.find("{TP}"))
                    extra.replace(p, 4, tp);
            }
            // link_flags go into *_STANDARD_LIBRARIES: they must land at
            // the END of the link line (after the dep's own objects) —
            // *_{EXE,SHARED}_LINKER_FLAGS appear too early for static
            // symbol resolution.
            const auto lf = extcfg.link_flags.find(d.name);
            if (lf != extcfg.link_flags.end()) {
                const std::string lfval =
                    "-L" + GenericPath(prefix / "lib") + " " + lf->second;
                cfg += " -DCMAKE_C_STANDARD_LIBRARIES=\"" + lfval + "\""
                       " -DCMAKE_CXX_STANDARD_LIBRARIES=\"" + lfval + "\"";
            }
            if (!incflags.empty() || !extra.empty()) {
                cfg += " -DCMAKE_C_FLAGS=\"" + incflags + extra + "\""
                       " -DCMAKE_CXX_FLAGS=\"" + incflags + extra + "\"";
            }
        }
        // registry defines (XERRaw "defines" list) apply as cmake -D
        // flags on top of deps-config overrides.
        {
            XerRaw xr;
            if (FetchXerRaw(d.name, &xr)) {
                for (const auto& df : xr.defines) {
                    if (df.find('=') != std::string::npos)
                        cfg += " -D" + df;
                }
            }
        }
        const auto ovr = merged_ovr.find(d.name);
        if (ovr != merged_ovr.end()) {
            std::string x = ovr->second;
            const std::string tp = GenericPath(m.output_dir);
            for (size_t p = x.find("{TP}"); p != std::string::npos;
                 p = x.find("{TP}"))
                x.replace(p, 4, tp);
            cfg += " " + x;
        }
        // Cross-compile and other caller-controlled configure arguments are
        // appended last so they can override generated defaults (notably the
        // Android NDK toolchain/ABI for tools/native CI). This keeps the
        // dependency acquisition and build orchestration inside xer_sync_dev
        // instead of introducing a second package/build system.
        if (const char* extra_args = std::getenv("XER_SYNC_DEV_CMAKE_ARGS");
            extra_args != nullptr && *extra_args != '\0') {
            cfg += " ";
            cfg += extra_args;
        }
        const ProcResult cr = RunProcess(cfg, true);
        if (!cr.ran || cr.exit_code != 0) {
            ++failed;
            failed_names.push_back(d.name + " (configure)");
            std::printf("%-14s CONFIGURE FAILED\n", d.name.c_str());
            if (o.verbose) {
                const std::string& t = cr.output;
                const size_t tail = t.size() > 1500 ? t.size() - 1500 : 0;
                std::printf("---- %s configure tail ----\n%s\n",
                            d.name.c_str(), t.substr(tail).c_str());
            }
            continue;
        }
        const std::string build =
            cmake_bin + " --build " + ShellQuote(GenericPath(bdir)) +
            " -j -- -k 0";
        const ProcResult br = RunProcess(build, true);
        if (!br.ran || br.exit_code != 0) {
            ++failed;
            failed_names.push_back(d.name + " (build)");
            std::printf("%-14s BUILD FAILED\n", d.name.c_str());
            if (o.verbose) {
                const std::string& t = br.output;
                const size_t tail = t.size() > 1500 ? t.size() - 1500 : 0;
                std::printf("---- %s build tail ----\n%s\n",
                            d.name.c_str(), t.substr(tail).c_str());
            }
            continue;
        }
        // Best-effort install into the shared prefix — deps without
        // install rules simply have nothing to export.
        const std::string inst =
            cmake_bin + " --install " + ShellQuote(GenericPath(bdir)) +
            " --prefix " + ShellQuote(GenericPath(prefix));
        ProcResult ir;
        ir.ran = true;
        ir.exit_code = 0;
        if (!o.no_install_targetdeps)
            ir = RunProcess(inst, true);
        if (!ir.ran || ir.exit_code != 0) {
            if (o.verbose)
                std::printf("%-14s note: install step failed/absent — "
                            "no prefix export\n", d.name.c_str());
        }
        // Upstreams increasingly guard their install rules behind
        // PROJECT_IS_TOP_LEVEL logic — as a subdirectory build (the
        // mini-project flow) nothing reaches the prefix even though the
        // libraries compiled fine (curl 8.x). Fall back to a heuristic
        // export: every static archive in the build tree -> prefix/lib,
        // the upstream include/ tree -> prefix/include.
        {
            std::error_code imfec;
            const fs::path manifest = bdir / "install_manifest.txt";
            bool installed_any = false;
            if (fs::is_regular_file(manifest, imfec)) {
                std::ifstream mf(manifest);
                installed_any =
                    !mf.peek() || mf.peek() != std::ifstream::traits_type::eof();
                std::string first;
                if (std::getline(mf, first)) installed_any = true;
            }
            if (!installed_any) {
                std::error_code fbec;
                int copied_libs = 0;
                for (const auto& le :
                     fs::recursive_directory_iterator(bdir, fbec)) {
                    const std::string ext =
                        ToLower(le.path().extension().string());
                    if (ext != ".a" && ext != ".lib") continue;
                    fs::create_directories(prefix / "lib", fbec);
                    fs::copy_file(le.path(),
                                  prefix / "lib" / le.path().filename(),
                                  fs::copy_options::overwrite_existing,
                                  fbec);
                    ++copied_libs;
                }
                int copied_hdrs = 0;
                const fs::path upinc =
                    fs::path(DepDir(m, d)) / "include";
                if (fs::is_directory(upinc, fbec)) {
                    for (const auto& he :
                         fs::recursive_directory_iterator(upinc, fbec)) {
                        if (!fs::is_regular_file(he.path(), fbec)) continue;
                        const fs::path rel =
                            fs::relative(he.path(), upinc, fbec);
                        const fs::path dst =
                            prefix / "include" / rel;
                        fs::create_directories(dst.parent_path(), fbec);
                        fs::copy_file(he.path(), dst,
                                      fs::copy_options::overwrite_existing,
                                      fbec);
                        ++copied_hdrs;
                    }
                }
                if (o.verbose)
                    std::printf(
                        "%-14s fallback export: %d libs, %d headers\n",
                        d.name.c_str(), copied_libs, copied_hdrs);
            }
        }
        RewriteExportTargetRefs(prefix);
        {
            // upstreams sometimes generate but don't install pkg-config
            // files (libwebp's sharpyuv) — copy stragglers so consumers
            // linking statically resolve transitive Requires.private.
            std::error_code pec;
            const fs::path pcdir = prefix / "lib" / "pkgconfig";
            for (const auto& pe :
                 fs::recursive_directory_iterator(bdir, pec)) {
                if (pe.path().extension() != ".pc") continue;
                const fs::path dst = pcdir / pe.path().filename();
                if (!fs::exists(dst, pec)) {
                    fs::create_directories(pcdir, pec);
                    fs::copy_file(pe.path(), dst, pec);
                }
            }
        }
        WriteOkStamp(stamp, prefix_early, d.name);
        // Registry-driven static archive merges (deps-config.json
        // merge_static_libs): fold companion objects into the main
        // archive so find_library-style consumers link cleanly.
        {
            const auto it = extcfg.merge_static.find(d.name);
            if (it != extcfg.merge_static.end()) {
                for (const auto& aux : it->second) {
                    // dep names often already carry the "lib" prefix
                    // (libwebp -> libwebp.a, not liblibwebp.a)
                    fs::path main_a = prefix / "lib" / (d.name + ".a");
                    if (!fs::is_regular_file(main_a))
                        main_a = prefix / "lib" / ("lib" + d.name + ".a");
                    fs::path aux_a = prefix / "lib" / (aux + ".a");
                    if (!fs::is_regular_file(aux_a))
                        aux_a = prefix / "lib" / ("lib" + aux + ".a");
                    if (!fs::is_regular_file(main_a) ||
                        !fs::is_regular_file(aux_a)) continue;
                    const std::string mri =
                        "create /tmp/xer-merge-" + d.name + ".a\n"
                        "addlib " + main_a.string() + "\n"
                        "addlib " + aux_a.string() + "\n"
                        "save\nend\n";
                    std::ofstream("/tmp/xer-merge.mri") << mri;
                    const ProcResult mr =
                        RunProcess("ar -M < /tmp/xer-merge.mri");
                    if (mr.exit_code != 0 && o.verbose)
                        std::printf("  ar merge failed: %s\n",
                                    mr.output.c_str());
                    if (fs::is_regular_file("/tmp/xer-merge-" + d.name + ".a")) {
                        fs::copy_file("/tmp/xer-merge-" + d.name + ".a", main_a,
                                      fs::copy_options::overwrite_existing);
                        if (o.verbose)
                            std::printf("  merged %s into %s\n",
                                        aux.c_str(),
                                        main_a.filename().c_str());
                    }
                }
            }
        }
        ++built;
        std::printf("%-14s built\n", d.name.c_str());
    }

    // Even when nothing new installed this pass, older prefix exports may
    // still carry unresolvable target refs — rewrite unconditionally.
    {
        fs::path final_prefix = root / "prefix";
        if (!o.install_dir_deps.empty()) final_prefix = o.install_dir_deps;
        RewriteExportTargetRefs(final_prefix);
    }
    std::printf("cmake-build-all: %d built, %d already-ok, %d failed, "
                "%d skipped — tree at %s\n",
                built, stamped, failed, skipped,
                GenericPath(root).c_str());
    for (const auto& f : failed_names)
        std::printf("  failed: %s\n", f.c_str());
    return failed ? 1 : 0;
}

}  // namespace xer_sync_dev
