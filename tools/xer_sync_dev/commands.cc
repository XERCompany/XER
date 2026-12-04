/**
 * This file is part of XER, Tools open source project.
 * Copyright (C) 2026 Yoshi A.
 */
#include "commands.h"
#include "builder.h"
#include "deps_config.h"
#include "xer_raw_registry.h"

#include <json/json.h>
#include <cstdlib>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <vector>

#include "analyzer.h"
#include <sstream>
#include "archive_manager.h"
#include "cmake_gen.h"
#include "common.h"
#include "git_ops.h"
#include "process_util.h"
#include "state.h"

namespace xer_sync_dev {
namespace {

const char* KindName(DepKind k) {
    return k == DepKind::kGit ? "github" : "binary";
}

std::string StatePathFor(const Manifest& m) {
    return GenericPath(m.output_dir / ".xersync-state.json");
}

bool DepSelected(const Options& o, const Dependency& d) {
    return o.dep_filter.empty() || o.dep_filter == d.name;
}

// Candidate include dirs a dep exposes to the others (existence
// checked — cheap fs probes, used both for -I flags and edge match).
std::vector<fs::path> CandidateIncludeDirs(const fs::path& root,
                                           const std::string& name) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const fs::path& c : {root / "include", root / "inc",
                              root / "includes", root / "src", root,
                              root / "include" / name}) {
        if (fs::is_directory(c, ec)) out.push_back(c);
    }
    return out;
}

std::string FirstLineOf(const std::string& s) {
    const size_t nl = s.find('\n');
    return Trim(s.substr(0, nl));
}

// CA bundle candidates for ResolveCaBundle(): the linked MSYS2
// OpenSSL curl has a compiled-in default path that's meaningless to a
// native Windows exe, so we probe real locations — msys roots, the
// POSIX spellings (harmless when missing) and a repo-local
// third_party/cacert.pem escape hatch.
std::vector<std::string> DefaultCaCandidates(const Manifest& m) {
    return {
        "C:/tools/msys64/usr/ssl/certs/ca-bundle.crt",
        "C:/tools/msys64/clang64/etc/ssl/certs/ca-bundle.crt",
        "C:/tools/msys64/etc/ssl/certs/ca-bundle.crt",
        "C:/Program Files/Git/usr/ssl/certs/ca-bundle.crt",
        "C:/Program Files/Git/mingw64/etc/ssl/certs/ca-bundle.crt",
        "/etc/ssl/certs/ca-bundle.crt",
        "/usr/ssl/certs/ca-bundle.crt",
        GenericPath(m.output_dir / "cacert.pem"),
    };
}

// RAII chdir — restored even when the guarded call throws/returns
// early. Needed because ArchiveManager::Extract pipes every entry
// through ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS: the destination it
// prepends must therefore be *relative*, with the CWD as the anchor.
struct ScopedCwd {
    fs::path prev;
    explicit ScopedCwd(const fs::path& to) {
        std::error_code ec;
        prev = fs::current_path(ec);
        fs::current_path(to, ec);
    }
    ~ScopedCwd() {
        std::error_code ec;
        fs::current_path(prev, ec);
    }
    ScopedCwd(const ScopedCwd&) = delete;
    ScopedCwd& operator=(const ScopedCwd&) = delete;
};

std::string AppliedVersion(const Manifest& m, const GitProbe& p) {
    // For vendored dirs the applied version is the outer repo's sha —
    // "XER-<hash>" is shorter than "XER-vendored@<hash>".
    std::string v = p.vendored ? p.head : p.describe;
    if (v.empty() && !p.head.empty()) {
        v = p.head.substr(0, std::min<size_t>(10, p.head.size()));
    }
    if (v.empty()) v = "unknown";
    return m.prefix_new_version_all_dependencies + v;
}

void PrintDepLine(const Dependency& d, const std::string& status,
                  const std::string& rev, const std::string& staleness,
                  const std::string& pending) {
    std::printf("%-14s %-7s %-9s %-22s %-14s %s\n", d.name.c_str(),
                KindName(d.kind), status.c_str(), rev.c_str(),
                staleness.c_str(), pending.c_str());
}

}  // namespace

std::map<std::string, std::vector<fs::path>> BuildIncludeDirsOfDeps(
    const Manifest& m) {
    std::map<std::string, std::vector<fs::path>> out;
    for (const auto& d : m.deps) {
        const fs::path root = DepDir(m, d);
        std::error_code ec;
        if (fs::is_directory(root, ec)) {
            out[d.name] = CandidateIncludeDirs(root, d.name);
        }
    }
    return out;
}

fs::path DepDir(const Manifest& m, const Dependency& d) {
    return m.output_dir / d.name;
}

fs::path PatchPath(const Manifest& m, const Dependency& d) {
    return DepDir(m, d) / ("xer-" + d.name + ".cmake");
}

// --- status ------------------------------------------------------------

int CmdStatus(const Manifest& m, const Options& o) {
    SyncState state;
    std::string serr;
    state.Load(StatePathFor(m), &serr);
    if (!serr.empty()) std::cerr << "note: " << serr << "\n";

    std::printf("manifest : %s\n", GenericPath(m.manifest_path).c_str());
    std::printf("output   : %s\n", GenericPath(m.output_dir).c_str());
    std::printf("policy   : auto_update=%s interval=%dd check_on_start=%s "
                "auto_cmake_patch=%s prefix=%s\n",
                m.automatic_update ? "on" : "off",
                m.automatic_update_interval_days,
                m.automatic_update_check_on_start ? "on" : "off",
                m.automatic_create_patch_for_cmake_all_dependencies
                    ? "on" : "off",
                m.prefix_new_version_all_dependencies.c_str());
    std::printf("\n%-14s %-7s %-9s %-22s %-14s %s\n", "dep", "kind",
                "present", "upstream rev", "check", "pending actions");
    std::printf("%s\n", std::string(96, '-').c_str());

    int missing = 0;
    for (const auto& d : m.deps) {
        if (!DepSelected(o, d)) continue;
        const fs::path dir = DepDir(m, d);
        std::error_code ec;
        const bool present = fs::is_directory(dir, ec);

        std::string rev = "-", staleness = "-";
        std::vector<std::string> pending;

        if (!present) {
            pending.push_back(d.kind == DepKind::kGit ? "clone"
                                                      : "download");
            ++missing;
        } else {
            const GitProbe p = d.kind == DepKind::kGit
                                   ? ProbeRepo(dir)
                                   : GitProbe{};
            if (d.kind == DepKind::kGit) {
                rev = p.is_repo ? p.describe : "(not a git repo)";
                if (!d.ref.empty() && p.is_repo) {
                    rev += " [pin " + d.ref + "]";
                    const std::string resolved =
                        GitResolveRef(dir, d.ref);
                    if (resolved.empty()) {
                        pending.push_back("pin-fetch");
                    } else if (resolved != p.head) {
                        pending.push_back("re-pin");
                    }
                }
            } else {
                rev = state.GetString(d.name, "version");
                if (rev.empty()) rev = "(binary)";
            }

            const std::string last = state.GetString(d.name, "last_check");
            const int days = DaysSinceIso(last);
            if (days < 0) {
                staleness = "never checked";
                pending.push_back("update-check");
            } else if (days >= m.automatic_update_interval_days) {
                staleness = "stale " + std::to_string(days) + "d";
                pending.push_back("update-check");
            } else {
                staleness = "fresh " + std::to_string(days) + "d";
            }

            const int pend = state.GetInt(d.name, "pending_updates", 0);
            if (pend > 0) {
                pending.push_back(std::to_string(pend) +
                                  " upstream commit(s)");
            }
            std::error_code ec2;
            if (!fs::exists(PatchPath(m, d), ec2)) {
                pending.push_back("cmake-gen");
            }
            const std::string av = state.GetString(d.name,
                                                   "applied_version");
            if (!av.empty()) rev += " [" + av + "]";
        }

        PrintDepLine(d, present ? "yes" : "NO", rev, staleness,
                     [&] {
                         std::string s;
                         for (size_t i = 0; i < pending.size(); ++i) {
                             s += (i ? ", " : "") + pending[i];
                         }
                         return s;
                     }());
        if (!d.notes.empty()) {
            std::printf("%-14s %s\n", "", d.notes.c_str());
        }
    }
    std::printf("\n%d dep(s) missing from %s\n", missing,
                GenericPath(m.output_dir).c_str());
    return 0;
}

// --- sync --------------------------------------------------------------

namespace {

struct SyncOutcome {
    std::string status;   // one-liner for the report
    bool hard_error = false;
};

SyncOutcome SyncGitDep(const Manifest& m, const Dependency& d,
                       const Options& o, SyncState* state) {
    SyncOutcome r;
    const fs::path dir = DepDir(m, d);
    std::error_code ec;
    const bool present = fs::is_directory(dir, ec);

    if (!present) {
        if (o.check_only) {
            r.status = "missing — would clone " + d.url +
                       (d.ref.empty() ? "" : " @ " + d.ref);
            return r;
        }
        std::string log;
        bool cloned = false;
        // Chromium subtree libraries never clone the whole chromium/src
        // (15+ GB): the registry entry's chromium_path selects a gitiles
        // per-directory archive — a few MB with exactly the library's own
        // sources, extracted at the dep root.
        {
            XerRaw rr;
            if (XerRawRegistry::Fetch(d.name, &rr) && rr.ok &&
                !rr.chromium_path.empty()) {
                const std::string archive_url =
                    rr.url + "/+archive/refs/heads/main/" +
                    rr.chromium_path + ".tar.gz";
                const fs::path tgz = dir.parent_path() /
                    (d.name + "-chromium-archive.tar.gz");
                std::printf("  chromium sparse archive %s -> %s ...\n",
                            archive_url.c_str(), GenericPath(dir).c_str());
                DownloadOptions dl;
                std::string err;
                if (HttpDownload(archive_url, GenericPath(tgz), &err, dl)) {
                    fs::create_directories(dir, ec);
                    const ProcResult x = RunProcess(
                        "tar xzf " + ShellQuote(GenericPath(tgz)) +
                        " -C " + ShellQuote(GenericPath(dir)));
                    fs::remove(tgz, ec);
                    if (x.exit_code == 0) {
                        // chromium sources include root-relative
                        // ("base/logging.h", "third_party/blink/...") —
                        // materialize the chromium_path as a symlink chain
                        // inside the dep so -I<dep> resolves them:
                        //   chromium-base/base -> .
                        //   chromium-blink/third_party/blink -> ../..
                        {
                            fs::path cp(rr.chromium_path);
                            fs::path link_dir = dir;
                            fs::path acc;
                            const size_t ncomp =
                                std::distance(cp.begin(), cp.end());
                            size_t idx = 0;
                            for (const auto& comp : cp) {
                                ++idx;
                                if (idx == ncomp) {
                                    // last component becomes the symlink
                                    fs::path link = link_dir / comp;
                                    std::string target;
                                    for (size_t u = 1; u < ncomp; ++u)
                                        target += "../";
                                    target += ".";
                                    if (!fs::exists(link, ec))
                                        fs::create_directory_symlink(
                                            fs::path("."), link, ec);
                                } else {
                                    link_dir /= comp;
                                    fs::create_directories(link_dir, ec);
                                }
                            }
                        }
                        state->SetString(d.name, "kind", "chromium-archive");
                        state->SetString(d.name, "url", rr.url);
                        state->SetString(d.name, "chromium_path",
                                         rr.chromium_path);
                        state->SetString(d.name, "last_check", NowIso8601());
                        state->SetInt(d.name, "pending_updates", 0);
                        r.status = "chromium sparse archive " +
                                   rr.chromium_path;
                        return r;
                    }
                    std::fprintf(stderr, "  archive extract failed: %s\n",
                                 x.output.substr(0, 200).c_str());
                } else {
                    std::fprintf(stderr, "  archive download failed: %s\n",
                                 err.c_str());
                }
                r.status = "CHROMIUM ARCHIVE FAILED";
                r.hard_error = true;
                return r;
            }
        }
        // Shallow clones die often enough on flaky networks that one
        // immediate retry is cheap insurance; a failed clone leaves a
        // partial dir behind, so it is removed before the retry.
        for (int attempt = 1; attempt <= 2 && !cloned; ++attempt) {
            std::printf("  cloning %s%s -> %s ...%s\n", d.url.c_str(),
                        d.ref.empty() ? ""
                                      : (" @ " + d.ref).c_str(),
                        GenericPath(dir).c_str(),
                        attempt > 1 ? " (retry)" : "");
            cloned = d.ref.empty()
                         ? GitClone(d.url, dir, /*shallow=*/true, &log)
                         : GitCloneRef(d.url, d.ref, dir, &log);
            if (!cloned) fs::remove_all(dir, ec);
        }
        if (!cloned) {
            r.status = "CLONE FAILED";
            r.hard_error = true;
            std::cerr << log;
            return r;
        }
        // Repos with submodules (libjxl skcms/sjpeg/brotli, zxing-cpp
        // zint, mupdf mujs/cmark) are unusable without them — shallow
        // init right after clone.
        if (fs::is_regular_file(dir / ".gitmodules", ec)) {
            std::string sublog;
            const ProcResult sr = RunProcess(
                "git -C " + ShellQuote(GenericPath(dir)) +
                " submodule update --init --depth 1");
            if (sr.exit_code != 0)
                std::printf("  warning: submodule init failed: %s\n",
                            sr.output.substr(0, 200).c_str());
        }
        const GitProbe p = ProbeRepo(dir);
        state->SetString(d.name, "kind", "github");
        state->SetString(d.name, "url", d.url);
        if (!d.ref.empty()) state->SetString(d.name, "ref", d.ref);
        state->SetString(d.name, "head", p.head);
        state->SetString(d.name, "version", p.describe);
        state->SetString(d.name, "applied_version",
                         AppliedVersion(m, p));
        state->SetString(d.name, "last_check", NowIso8601());
        state->SetInt(d.name, "pending_updates", 0);
        r.status = "cloned (" + p.describe + ") applied=" +
                   AppliedVersion(m, p);
        return r;
    }

    const GitProbe p = ProbeRepo(dir);
    if (!p.is_repo) {
        // Vendored subtree (no own .git) — nothing to fetch, but record
        // what we saw so status/state stay accurate.
        state->SetString(d.name, "kind", "github");
        state->SetString(d.name, "url", d.url);
        state->SetString(d.name, "last_check", NowIso8601());
        state->SetInt(d.name, "pending_updates", 0);
        if (p.vendored) {
            state->SetString(d.name, "head", p.head);
            state->SetString(d.name, "version", p.describe);
            state->SetString(d.name, "applied_version",
                             AppliedVersion(m, p));
            r.status = "vendored " + p.describe +
                       " — no repo metadata, fetch n/a";
        } else {
            r.status = "present but not a git repo — skipped";
        }
        return r;
    }

    // Pinned dep ("ref"): the pin wins over the update machinery — no
    // fetch/behind-count pass. Drift (HEAD != ref) is re-checked out.
    if (!d.ref.empty()) {
        state->SetString(d.name, "kind", "github");
        state->SetString(d.name, "url", d.url);
        state->SetString(d.name, "ref", d.ref);
        const std::string resolved = GitResolveRef(dir, d.ref);
        if (resolved == p.head) {
            state->SetString(d.name, "last_check", NowIso8601());
            state->SetInt(d.name, "pending_updates", 0);
            r.status = "pinned " + p.describe + " (ref " + d.ref + ")";
            return r;
        }
        if (o.check_only) {
            r.status = resolved.empty()
                           ? "pinned ref " + d.ref +
                                 " not fetched — would fetch + checkout"
                           : "pin drift — would re-checkout " + d.ref;
            return r;
        }
        if (resolved.empty()) {
            std::string log;
            const ProcResult fr = RunProcess(
                "git -C " + ShellQuote(GenericPath(dir)) +
                    " fetch --quiet --depth 1 origin " + ShellQuote(d.ref),
                true);
            if (!fr.ran || fr.exit_code != 0) {
                r.status = "PIN FETCH FAILED: " + FirstLineOf(fr.output);
                r.hard_error = true;
                return r;
            }
        }
        std::string log;
        if (GitCheckout(dir, d.ref, &log) ||
            GitCheckout(dir, "FETCH_HEAD", &log)) {
            const GitProbe np = ProbeRepo(dir);
            state->SetString(d.name, "head", np.head);
            state->SetString(d.name, "version", np.describe);
            state->SetString(d.name, "applied_version",
                             AppliedVersion(m, np));
            state->SetString(d.name, "last_check", NowIso8601());
            state->SetInt(d.name, "pending_updates", 0);
            r.status = "re-pinned to " + d.ref + " (" + np.describe + ")";
            return r;
        }
        r.status = "PIN CHECKOUT FAILED: " + FirstLineOf(log);
        r.hard_error = true;
        return r;
    }

    const std::string last = state->GetString(d.name, "last_check");
    const int days = DaysSinceIso(last);
    const bool due = days < 0 ||
                     days >= m.automatic_update_interval_days ||
                     o.force;
    if (!due) {
        r.status = "fresh (checked " + std::to_string(days) +
                   "d ago) — skipped per interval";
        return r;
    }
    if (o.check_only) {
        r.status = "would fetch + count upstream commits";
        return r;
    }

    std::string log;
    if (!GitFetch(dir, &log)) {
        r.status = "fetch FAILED: " + FirstLineOf(log);
        r.hard_error = true;
        return r;
    }
    const int behind = CountBehindUpstream(dir);
    state->SetString(d.name, "last_check", NowIso8601());
    state->SetInt(d.name, "pending_updates", std::max(behind, 0));
    state->SetString(d.name, "head", p.head);
    state->SetString(d.name, "version", p.describe);
    state->SetString(d.name, "applied_version", AppliedVersion(m, p));
    if (behind > 0) {
        r.status = std::to_string(behind) +
                   " upstream commit(s) available (fetch done, pull is "
                   "a manual decision)";
    } else if (behind == 0) {
        r.status = "up to date";
    } else {
        r.status = "fetched (count n/a)";
    }
    return r;
}

SyncOutcome SyncBinaryDep(const Manifest& m, const Dependency& d,
                              const Options& o, SyncState* state) {
    SyncOutcome r;
    const fs::path dir = DepDir(m, d);
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
        state->SetString(d.name, "kind", "binary");
        state->SetString(d.name, "url", d.url);
        state->SetString(d.name, "last_check", NowIso8601());
        r.status = "present — binary deps are not update-checked";
        return r;
    }
    if (o.check_only) {
        r.status = "missing — would download " + d.url;
        return r;
    }

    const fs::path dl_dir = m.output_dir / ".xersync-downloads";
    const fs::path staging = dl_dir / ("extract-" + d.name);
    fs::create_directories(dl_dir, ec);
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);

    // URL chain: the canonical `url` first, then `mirrors` in order.
    std::vector<std::string> urls{d.url};
    urls.insert(urls.end(), d.mirrors.begin(), d.mirrors.end());

    fs::path tarball;
    std::string fname;
    std::string err;
    bool got = false;
    for (const std::string& u : urls) {
        std::string f = u.substr(u.find_last_of('/') + 1);
        const size_t q = f.find_first_of("?#");
        if (q != std::string::npos) f.resize(q);
        const fs::path cand = dl_dir / f;
        // A finished download gets a sibling ".done" marker; a bare
        // file may be a partial from a killed run — HttpDownload
        // resumes it via CURLOPT_RESUME_FROM_LARGE.
        const fs::path done_marker =
            fs::path(cand.string() + ".done");
        if (fs::is_regular_file(cand, ec) &&
            fs::is_regular_file(done_marker, ec)) {
            std::printf("  using cached %s\n",
                        GenericPath(cand).c_str());
            tarball = cand;
            fname = f;
            got = true;
            break;
        }

        std::printf("  downloading %s ...\n", u.c_str());
        DownloadOptions dopt;
        dopt.cacert = o.cacert;
        dopt.ca_candidates = DefaultCaCandidates(m);
        dopt.max_retries = 3;
        if (o.verbose) {
            dopt.progress = [](double total, double now) {
                if (total > 0) {
                    std::printf("\r    %.1f / %.1f MB", now / 1e6,
                                total / 1e6);
                    std::fflush(stdout);
                }
            };
        }
        if (!HttpDownload(u, GenericPath(cand), &err, dopt)) {
            if (o.verbose && dopt.progress) std::printf("\n");
            std::printf("  source failed: %s\n", err.c_str());
            continue;  // next mirror
        }
        if (o.verbose && dopt.progress) std::printf("\n");
        {
            std::ofstream mark(done_marker, std::ios::binary |
                                                std::ios::trunc);
            mark << NowIso8601() << "\n";
        }
        tarball = cand;
        fname = f;
        got = true;
        break;
    }
    if (!got) {
        r.status = "DOWNLOAD FAILED: " + err;
        r.hard_error = true;
        return r;
    }

    std::printf("  extracting -> %s ...\n",
                GenericPath(staging).c_str());
    int64_t extracted = 0;
    err.clear();
    {
        // Extract needs a *relative* dest (absolute paths are blocked
        // by SECURE_NOABSOLUTEPATHS) — anchor the CWD at the download
        // dir so "extract-<name>" lands in `staging`.
        const ScopedCwd cwd(dl_dir);
        if (!XER::Content::Archive::ArchiveManager::Extract(
                GenericPath(tarball), "extract-" + d.name, {},
                &extracted, &err)) {
            r.status = "EXTRACT FAILED: " + err;
            r.hard_error = true;
            return r;
        }
    }

    fs::create_directories(dir.parent_path(), ec);
    if (fs::exists(dir, ec)) fs::remove_all(dir, ec);

    if (!d.extract_map.empty()) {
        // NuGet-style payload: only the mapped subtrees land in the
        // dep dir (<dep>/<to>/...).
        if (!ApplyExtractMap(staging, dir, d.extract_map, &err)) {
            r.status = "EXTRACT-MAP FAILED: " + err;
            r.hard_error = true;
            return r;
        }
        fs::remove_all(staging, ec);
    } else {
        // Typical tarballs have one top-level dir; move it into place.
        fs::path payload = staging;
        {
            int nentries = 0;
            fs::path single;
            for (const auto& e : fs::directory_iterator(staging, ec)) {
                ++nentries;
                single = e.path();
            }
            if (nentries == 1 && fs::is_directory(single, ec)) {
                payload = single;
            }
        }
        if (payload == staging) {
            fs::rename(staging, dir, ec);
        } else {
            fs::rename(payload, dir, ec);
            fs::remove_all(staging, ec);
        }
        if (ec) {
            r.status = "MOVE FAILED: " + ec.message();
            r.hard_error = true;
            return r;
        }
    }

    std::string ver = fname;
    state->SetString(d.name, "kind", "binary");
    state->SetString(d.name, "url", d.url);
    state->SetString(d.name, "version", ver);
    state->SetString(d.name, "applied_version",
                     m.prefix_new_version_all_dependencies + ver);
    state->SetString(d.name, "last_check", NowIso8601());
    r.status = "extracted " + std::to_string(extracted) +
               " entries -> " + GenericPath(dir);
    return r;
}

}  // namespace

// Moves the extracted subtree `staging/<from>` (or
// `staging/<single-top-dir>/<from>`) — contents flattened — into
// `<dep_dir>/<to>/`, per entry. `from` missing in the staging tree is
// a hard error; the staging top-level listing is included for
// debugging.
bool ApplyExtractMap(const fs::path& staging, const fs::path& dep_dir,
                     const std::vector<ExtractMapEntry>& entries,
                     std::string* error) {
    auto fail = [error](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    auto norm = [](std::string s) {
        std::replace(s.begin(), s.end(), '\\', '/');
        while (!s.empty() && s.front() == '/') s.erase(s.begin());
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    };

    std::error_code ec;
    for (const auto& e : entries) {
        const std::string from = norm(e.from);
        const std::string to = norm(e.to);
        if (from.empty() || to.empty()) {
            return fail("ApplyExtractMap: empty from/to in entry '" +
                        e.from + "' -> '" + e.to + "'");
        }

        fs::path src = staging / fs::path(from);
        if (!fs::exists(src, ec)) {
            // Tarballs usually wrap everything in one top dir — probe
            // one level down before giving up.
            for (const auto& top : fs::directory_iterator(staging, ec)) {
                if (ec) break;
                if (!top.is_directory()) continue;
                const fs::path cand = top.path() / fs::path(from);
                if (fs::exists(cand, ec)) {
                    src = cand;
                    break;
                }
            }
        }
        if (!fs::exists(src, ec)) {
            std::string listing;
            std::error_code lec;
            for (const auto& t : fs::directory_iterator(staging, lec)) {
                listing += " " + t.path().filename().string();
            }
            if (listing.empty()) listing = " <empty>";
            return fail("ApplyExtractMap: '" + e.from +
                        "' not found under staging — top-level:" +
                        listing);
        }

        const fs::path dst_dir = dep_dir / fs::path(to);
        fs::create_directories(dst_dir, ec);
        if (ec) {
            return fail("ApplyExtractMap: cannot create " +
                        GenericPath(dst_dir) + ": " + ec.message());
        }

        if (fs::is_regular_file(src, ec)) {
            const fs::path dst = dst_dir / src.filename();
            fs::remove_all(dst, ec);
            ec.clear();
            fs::rename(src, dst, ec);
            if (ec) {
                ec.clear();
                fs::copy_file(
                    src, dst, fs::copy_options::overwrite_existing, ec);
                fs::remove(src, ec);
            }
            if (ec) {
                return fail("ApplyExtractMap: move " +
                            GenericPath(src) + " -> " +
                            GenericPath(dst) + ": " + ec.message());
            }
            continue;
        }

        for (const auto& child : fs::directory_iterator(src, ec)) {
            if (ec) break;
            const fs::path dst = dst_dir / child.path().filename();
            fs::remove_all(dst, ec);
            ec.clear();
            fs::rename(child.path(), dst, ec);
            if (ec) {
                // rename across dirs should be same-volume, but fall
                // back to a recursive copy so partial moves still win.
                ec.clear();
                fs::copy(child.path(), dst,
                         fs::copy_options::recursive |
                             fs::copy_options::overwrite_existing,
                         ec);
                if (ec) {
                    return fail("ApplyExtractMap: move " +
                                GenericPath(child.path()) + " -> " +
                                GenericPath(dst) + ": " + ec.message());
                }
                fs::remove_all(child.path(), ec);
            }
        }
    }
    return true;
}

int CmdSync(const Manifest& m, const Options& o) {
    SyncState state;
    std::string serr;
    state.Load(StatePathFor(m), &serr);
    if (!serr.empty()) std::cerr << "note: " << serr << "\n";

    if (!o.check_only && !GitAvailable() &&
        !DepsOfKind(m, DepKind::kGit).empty()) {
        std::cerr << "warning: git not found on PATH — git deps cannot "
                     "be cloned/fetched\n";
    }

    int errors = 0;
    for (const auto& d : m.deps) {
        if (!DepSelected(o, d)) continue;
        const SyncOutcome r =
            d.kind == DepKind::kGit ? SyncGitDep(m, d, o, &state)
                                    : SyncBinaryDep(m, d, o, &state);
        std::printf("%-14s %s\n", d.name.c_str(), r.status.c_str());
        if (r.hard_error) ++errors;
    }

    if (!o.check_only) {
        std::string werr;
        if (!state.Save(&werr)) {
            std::cerr << "warning: " << werr << "\n";
        }
    }
    std::printf("%s sync %s: %d dep(s), %d error(s)\n",
                o.check_only ? "[check-only]" : "", "done",
                static_cast<int>(o.dep_filter.empty() ? m.deps.size() : 1),
                errors);
    return errors ? 1 : 0;
}

// --- cmake-gen ---------------------------------------------------------

int RunCmakeGenForDep(const Manifest& m, const Dependency& d,
                      const Options& o, std::string* detail) {
    const fs::path dir = DepDir(m, d);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        if (detail) *detail = "dep dir missing — sync it first";
        return 1;
    }

    AnalyzeOptions ao;
    ao.include_dirs_of_deps = BuildIncludeDirsOfDeps(m);
    ao.extra_include_dirs = o.extra_includes;
    ao.target_platform =
        o.target_platform.empty() ? "windows" : o.target_platform;
    if (o.no_libclang) ao.use_libclang = false;
    if (o.libclang_max_headers > 0)
        ao.max_libclang_headers = o.libclang_max_headers;
#ifdef XER_SYNC_DEV_SYSROOT_INCLUDE
    ao.sysroot_include = XER_SYNC_DEV_SYSROOT_INCLUDE;
#endif

    DepAnalysis a;
    AnalyzeDep(d, dir, ao, &a);

    GitProbe p;
    std::string rev = "binary";
    std::string binary_version;
    if (d.kind == DepKind::kGit) {
        p = ProbeRepo(dir);
        rev = p.describe.empty() ? "(no rev)" : p.describe;
    } else {
        // Version from the tarball filename: first \d+.\d+ run
        // (cef_binary_158.0.6+..._windows64.tar.bz2 -> "158.0.6").
        std::string fname = d.url.substr(d.url.find_last_of('/') + 1);
        static const std::regex ver_re(R"((\d+\.\d+[\d.]*))");
        std::smatch vm;
        if (std::regex_search(fname, vm, ver_re)) {
            binary_version = vm[1].str();
            rev = binary_version;
        }
    }

    GenContext ctx;
    ctx.manifest = &m;
    ctx.upstream_url = d.url;
    ctx.upstream_rev = rev;
    ctx.applied_version =
        d.kind == DepKind::kGit
            ? AppliedVersion(m, p)
            : m.prefix_new_version_all_dependencies +
                  (binary_version.empty() ? "binary" : binary_version);
    ctx.generated_at = NowIso8601();
    ctx.libclang_used = a.libclang_used;

    const std::string content = GeneratePatch(d, a, ctx);
    fs::path written;
    std::string err;
    if (!WritePatch(dir, d.name, content, &written, &err)) {
        if (detail) *detail = err;
        return 1;
    }
    if (detail) {
        *detail = GenericPath(written) +
                  (a.libclang_used ? " [libclang]" : " [fs-scan]") +
                  (a.has_upstream_cmake  ? " [wrapper]" :
                   a.header_only         ? " [interface]" :
                   d.kind == DepKind::kBinary ? " [binary-shim]"
                                              : " [static-lib]");
        if (!a.inter_dep_includes.empty()) {
            *detail += " edges:";
            for (const auto& [dd, n] : a.inter_dep_includes) {
                *detail += " " + dd;
            }
        }
        if (!a.warning.empty()) *detail += " warn:" + a.warning;
    }
    return 0;
}

int CmdCmakeGen(const Manifest& m, const Options& o) {
    int errors = 0, generated = 0;
    for (const auto& d : m.deps) {
        if (!DepSelected(o, d)) continue;
        const fs::path patch = PatchPath(m, d);
        std::error_code ec;
        // Bulk runs skip existing patches unless --force; an explicit
        // --dep request always regenerates.
        if (!o.force && o.dep_filter.empty() && fs::exists(patch, ec)) {
            if (o.verbose) {
                std::printf("%-14s patch exists — skipped (--force to "
                            "regenerate)\n", d.name.c_str());
            }
            continue;
        }
        std::string detail;
        const int rc = RunCmakeGenForDep(m, d, o, &detail);
        if (rc == 0) {
            ++generated;
            std::printf("%-14s %s\n", d.name.c_str(), detail.c_str());
        } else {
            ++errors;
            std::printf("%-14s FAILED: %s\n", d.name.c_str(),
                        detail.c_str());
        }
    }
    std::printf("cmake-gen: %d generated, %d skipped/failed\n",
                generated, errors);
    return errors ? 1 : 0;
}

// --- verify ------------------------------------------------------------

int CmdVerify(const Manifest& m, const Options& o) {
    int checked = 0, failed = 0, missing = 0;
    for (const auto& d : m.deps) {
        if (!DepSelected(o, d)) continue;
        const fs::path patch = PatchPath(m, d);
        std::error_code ec;
        if (!fs::exists(patch, ec)) {
            ++missing;
            std::printf("%-14s no patch (run cmake-gen)\n",
                        d.name.c_str());
            continue;
        }
        ++checked;
        std::vector<std::string> problems;
        const bool ok = VerifyPatch(patch, &problems);
        if (ok) {
            std::printf("%-14s OK  %s\n", d.name.c_str(),
                        GenericPath(patch).c_str());
        } else {
            ++failed;
            std::printf("%-14s FAIL %s\n", d.name.c_str(),
                        GenericPath(patch).c_str());
            for (const auto& p : problems) {
                std::printf("    - %s\n", p.c_str());
            }
        }
    }
    std::printf("verify: %d checked, %d failed, %d without patch\n",
                checked, failed, missing);
    return failed ? 1 : 0;
}

// --- auto --------------------------------------------------------------

int CmdAuto(const Manifest& m, const Options& o) {
    SyncState state;
    std::string serr;
    state.Load(StatePathFor(m), &serr);
    if (!serr.empty()) std::cerr << "note: " << serr << "\n";

    std::printf("auto: check_on_start=%s auto_update=%s interval=%dd "
                "auto_cmake_patch=%s\n",
                m.automatic_update_check_on_start ? "on" : "off",
                m.automatic_update ? "on" : "off",
                m.automatic_update_interval_days,
                m.automatic_create_patch_for_cmake_all_dependencies
                    ? "on" : "off");

    // 1) Cheap version check — what `check_on_start` means: report
    //    presence + recorded revision; no network.
    if (m.automatic_update_check_on_start) {
        std::printf("\n[start check]\n");
        for (const auto& d : m.deps) {
            if (!DepSelected(o, d)) continue;
            std::error_code ec;
            const bool present = fs::is_directory(DepDir(m, d), ec);
            const std::string ver =
                state.GetString(d.name, "applied_version");
            std::printf("  %-14s %s%s\n", d.name.c_str(),
                        present ? "present" : "MISSING",
                        ver.empty() ? "" : ("  " + ver).c_str());
        }
    }

    // 2) Interval-elapsed update pass.
    const int days = DaysSinceIso(state.last_auto_run());
    const bool interval_due =
        days < 0 || days >= m.automatic_update_interval_days;
    if (m.automatic_update) {
        if (!interval_due) {
            std::printf("\n[update] skipped — last run %dd ago "
                        "(interval %dd)\n", days,
                        m.automatic_update_interval_days);
        } else {
            std::printf("\n[update] interval elapsed — checking deps\n");
            for (const auto& d : m.deps) {
                if (!DepSelected(o, d)) continue;
                std::error_code ec;
                const bool present = fs::is_directory(DepDir(m, d), ec);
                if (!present) {
                    if (o.fetch && d.kind == DepKind::kGit) {
                        const SyncOutcome r =
                            SyncGitDep(m, d, o, &state);
                        std::printf("  %-14s %s\n", d.name.c_str(),
                                    r.status.c_str());
                    } else if (o.fetch) {
                        const SyncOutcome r =
                            SyncBinaryDep(m, d, o, &state);
                        std::printf("  %-14s %s\n", d.name.c_str(),
                                    r.status.c_str());
                    } else {
                        std::printf(
                            "  %-14s MISSING (clone needs --fetch)\n",
                            d.name.c_str());
                    }
                    continue;
                }
                if (d.kind == DepKind::kGit) {
                    const SyncOutcome r = SyncGitDep(m, d, o, &state);
                    std::printf("  %-14s %s\n", d.name.c_str(),
                                r.status.c_str());
                } else {
                    std::printf("  %-14s present (binary)\n",
                                d.name.c_str());
                }
            }
            state.set_last_auto_run(NowIso8601());
        }
    }

    // 3) automatic_create_patch_for_cmake_all_dependencies.
    if (m.automatic_create_patch_for_cmake_all_dependencies) {
        std::printf("\n[cmake patches]\n");
        for (const auto& d : m.deps) {
            if (!DepSelected(o, d)) continue;
            std::error_code ec;
            if (!fs::is_directory(DepDir(m, d), ec)) continue;
            std::string detail;
            if (RunCmakeGenForDep(m, d, o, &detail) == 0) {
                std::printf("  %-14s %s\n", d.name.c_str(),
                            detail.c_str());
            } else {
                std::printf("  %-14s FAILED: %s\n", d.name.c_str(),
                            detail.c_str());
            }
        }
    }

    std::string werr;
    if (!state.Save(&werr)) std::cerr << "warning: " << werr << "\n";
    std::printf("auto: done\n");
    return 0;
}

// --- cmake-build-all -----------------------------------------------------
// Per-dep configure overrides for upstream build-system quirks that
// cannot be inferred from sources. Key: dep name; value: extra cmake
// -D args appended to the configure command line.
//   fp16/fxdiv/pthreadpool: CONFU-style deps download googlebenchmark/
//   googletest at configure time when their *_BUILD_BENCHMARKS/TESTS
//   stay ON — the downloads pin cmake<3.5 projects that cmake 4.x
//   rejects. The wrapper already forces BUILD_TESTING OFF but these
//   upstreams use their own option names.

// External library build configuration (XERCompany/XERSyncDevRaw:
// deps-config.json). Entries extend/override the built-in tables below —
// the configuration data lives in the config repo, the tool only
// carries fallback defaults.


    

int CmdCmakeBuildAll(const Manifest& m, const Options& o) {
    return DepBuilder::BuildAll(m, o);
}

int RunDepPipeline(const Manifest& m, const Dependency& d,
                   const Options& o) {
    SyncState state;
    std::string serr;
    state.Load(StatePathFor(m), &serr);
    if (!serr.empty()) std::cerr << "note: " << serr << "\n";

    const SyncOutcome r =
        d.kind == DepKind::kGit ? SyncGitDep(m, d, o, &state)
                                : SyncBinaryDep(m, d, o, &state);
    std::printf("%-14s %s\n", d.name.c_str(), r.status.c_str());
    int errors = r.hard_error ? 1 : 0;

    if (!r.hard_error) {
        std::string detail;
        if (RunCmakeGenForDep(m, d, o, &detail) == 0) {
            std::printf("%-14s %s\n", d.name.c_str(), detail.c_str());
        } else {
            std::printf("%-14s cmake-gen FAILED: %s\n", d.name.c_str(),
                        detail.c_str());
            ++errors;
        }
    }

    std::string werr;
    if (!state.Save(&werr)) std::cerr << "warning: " << werr << "\n";
    return errors ? 1 : 0;
}

int CmdAddImpl(const std::string& manifest_arg, const Options& o,
               DepKind kind) {
    const std::string manifest_path =
        manifest_arg.empty() ? "third_party/3RD.xersyunc" : manifest_arg;
    const std::string url = o.add_url;
    if (url.empty()) {
        std::fprintf(stderr, "add: url argument required\n");
        return 2;
    }
    const std::string name =
        o.dep_name.empty() ? DefaultNameFromUrl(url, kind) : o.dep_name;
    if (name.empty()) {
        std::fprintf(stderr,
                     "add: cannot derive a dep name from '%s' — pass "
                     "--name\n",
                     url.c_str());
        return 2;
    }

    Manifest m;
    std::string err;
    if (!LoadManifest(manifest_path, &m, &err, /*allow_empty=*/true)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 2;
    }

    const Dependency* dep = FindDep(m, name);
    if (dep) {
        if (dep->kind != kind || dep->url != url) {
            std::fprintf(stderr,
                         "add: dep '%s' already in manifest with a "
                         "different kind/url — not overwriting\n",
                         name.c_str());
            return 2;
        }
        std::printf("dep '%s' already in manifest — running pipeline\n",
                    name.c_str());
    } else {
        Dependency d;
        d.kind = kind;
        d.name = name;
        d.url = url;
        if (kind == DepKind::kGit) d.ref = o.ref;
        if (kind == DepKind::kBinary) d.extract_map = o.extract_map;
        if (!AppendDepToManifest(m.manifest_path, d, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        std::printf("manifest: appended '%s' to %s\n", name.c_str(),
                    GenericPath(m.manifest_path).c_str());
        // Re-read so `dep` points at the on-disk truth.
        Manifest m2;
        if (!LoadManifest(manifest_path, &m2, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 2;
        }
        m = std::move(m2);
        dep = FindDep(m, name);
        if (!dep) {
            std::fprintf(stderr,
                         "add: appended dep '%s' but reload can't see "
                         "it\n",
                         name.c_str());
            return 1;
        }
    }
    return RunDepPipeline(m, *dep, o);
}




// Searches the XERSyncDevRaw registry for libraries matching the term.
// The repo is cloned once into <output>/../.xersyncdev-raw (or $HOME)
// and re-pulled on subsequent searches.
// --- XERRaw registry (github.com/XERCompany/XERSyncDevRaw) --------------


int CmdSearch(const Manifest& m, const Options& o) {
    (void)m;
    // No registry clone: fetch the XERRaw file for the exact library
    // name straight from github raw.
    XerRaw xr;
    if (!FetchXerRaw(o.search_term, &xr)) {
        std::printf("search '%s': not found in XERSyncDevRaw\n",
                    o.search_term.c_str());
        return 1;
    }
    std::printf("target : %s\n", xr.target.c_str());
    std::printf("mode   : %s\n", xr.mode.c_str());
    std::printf("url    : %s\n", xr.url.c_str());
    std::string deps;
    for (const auto& d : xr.deps) deps += (deps.empty() ? "" : "; ") + d;
    std::printf("deps   : { %s }\n", deps.c_str());
    return 0;
}

// Resolves the dependency closure of the manifest against the XERSyncDevRaw
// registry: every dep in XERRaw `deps` that is missing from the manifest
// gets appended (github/gitlab/tarball modes), iterating until no new
// library is pulled in. This is what makes the registry the primary
// source of truth — the XER manifest only needs seed entries.
int CmdRawResolve(const std::string& manifest_arg, const Options& o) {
    const std::string manifest_path =
        manifest_arg.empty() ? "third_party/3RD.xersyunc" : manifest_arg;
    int total_added = 0;
    for (int pass = 0; pass < 8; ++pass) {
        Manifest m;
        std::string err;
        if (!LoadManifest(manifest_path, &m, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 2;
        }
        int added = 0;
        std::vector<std::string> names;
        for (const auto& d : m.deps) names.push_back(d.name);
        std::set<std::string> seen(names.begin(), names.end());
        std::vector<std::pair<std::string, XerRaw>> to_add;
        std::vector<std::string> queue = names;
        std::set<std::string> visited;
        while (!queue.empty()) {
            const std::string n = queue.back();
            queue.pop_back();
            if (!visited.insert(n).second) continue;
            XerRaw xr;
            if (!FetchXerRaw(n, &xr)) continue;
            for (const auto& dep : xr.deps) {
                if (seen.count(dep) || dep == n) continue;
                XerRaw xd;
                if (!FetchXerRaw(dep, &xd)) continue;
                if (xd.mode == "apt" || xd.mode == "pacman" ||
                    xd.mode == "choco")
                    continue;
                if (xd.url.empty()) continue;
                // vcpkg tarball templates with unexpanded ${...} are not
                // fetchable as-is.
                if (xd.url.find("${") != std::string::npos) continue;
                seen.insert(dep);
                to_add.push_back({dep, xd});
                queue.push_back(dep);
            }
        }
        for (const auto& kv : to_add) {
            Options sub = o;
            sub.add_url = kv.second.url;
            sub.dep_name = kv.first;
            const int rc = CmdAddImpl(
                manifest_path, sub,
                kv.second.mode == "tarball" ? DepKind::kBinary
                                            : DepKind::kGit);
            if (rc == 0) ++added;
        }
        total_added += added;
        std::printf("raw-resolve pass %d: %d added\n", pass, added);
        if (added == 0) break;
    }
    std::printf("raw-resolve: %d total added\n", total_added);
    return 0;
}

// Fetches libraries/<name>/XERRaw.txt from the XERSyncDevRaw github repo
// and registers the library in the manifest. XERRaw format:
//   (
//   "target" -> "<name>"
//   "deps" -> { "a"; "b" }
//   "mode" -> "github"            (github|gitlab|tarball|apt|pacman|choco)
//   "github_url" -> "<url>"       (or "url" for non-github modes)
//   )
// Modes github/gitlab/tarball become manifest deps; apt/pacman/choco are
// system-package modes — reported but not synced (the project libraries
// policy is xer_sync_dev-only).

// --- registry script build driver (v8, skia, ...) ------------------------
// The driver logic lives in the registry: libraries/<target>/BUILD.sh (or
// BUILD.ps1 on Windows) next to XERRaw.txt. xer_sync_dev downloads the
// script and executes it; no build knowledge is embedded here.
inline int BuildScriptDriver(const fs::path& root, const Options& o,
                             const std::string& target,
                             const fs::path& install_prefix) {
    (void)o;
    std::error_code ec;
    fs::create_directories(root, ec);
#ifdef _WIN32
    const std::string script_name = "BUILD.ps1";
#else
    const std::string script_name = "BUILD.sh";
#endif
    const std::string url =
        "https://raw.githubusercontent.com/XERCompany/XERSyncDevRaw/main/"
        "libraries/" + target + "/" + script_name;
    const fs::path script = root / script_name;
    std::string err;
    DownloadOptions dl;
    if (!HttpDownload(url, GenericPath(script), &err, dl)) {
        std::fprintf(stderr, "%s: driver download failed: %s\n",
                     target.c_str(), err.c_str());
        return 1;
    }
    // XERRaw.txt next to the script supplies the gn defines.
    XerRaw xr;
    if (FetchXerRaw(target, &xr)) {
        std::ifstream cached("/tmp/xerraw-cache-" + target + ".txt");
        std::ofstream out(root / "XERRaw.txt");
        out << cached.rdbuf();
    }
#ifdef _WIN32
    const std::string cmdline =
        "powershell -ExecutionPolicy Bypass -File " +
        ShellQuote(GenericPath(script)) + " " + ShellQuote(GenericPath(root));
#else
    fs::permissions(script, fs::perms::owner_exec | fs::perms::owner_read |
                            fs::perms::owner_write, ec);
    std::string env_pfx;
    if (!install_prefix.empty())
        env_pfx = "XER_INSTALL_PREFIX=" + ShellQuote(GenericPath(install_prefix)) + " ";
    const std::string cmdline =
        env_pfx + ShellQuote(GenericPath(script)) + " " + ShellQuote(GenericPath(root));
#endif
    const ProcResult r = RunProcess(cmdline, false);
    return r.ran && r.exit_code == 0 ? 0 : 1;
}

// --install name1;name2 — resolve each target's dependency closure through
// direct raw.githubusercontent.com XERRaw fetches (no registry clone),
// register everything missing in the manifest, sync, generate patches
// and build. v8 gets the GN driver above instead of the cmake flow.
int CmdInstall(const std::string& manifest_arg, const Options& o) {
    const std::string manifest_path =
        manifest_arg.empty() ? "third_party/3RD.xersyunc" : manifest_arg;
    // Standalone use (fresh folder): seed an empty manifest so the
    // closure can be registered — install is often the first command.
    {
        std::error_code iec;
        if (!fs::is_regular_file(manifest_path, iec)) {
            fs::create_directories(fs::path(manifest_path).parent_path(), iec);
            std::ofstream seed(manifest_path);
            seed << "{\n  \"output_directory\": \"third_party\",\n"
                    "  \"build_mode\": \"static\",\n"
                    "  \"dependencies-from-github\": [],\n"
                    "  \"dependencies-opensource\": []\n}\n";
            std::printf("[Installer]: created empty manifest %s\n",
                        manifest_path.c_str());
        }
    }
    std::printf("[Sync Fetch]: XERSyncDevRaw registry\n");
    std::vector<std::string> seeds;
    {
        std::string cur;
        for (char c : o.install_targets) {
            if (c == ';' || c == ',') {
                if (!cur.empty()) { seeds.push_back(cur); cur.clear(); }
            } else cur += c;
        }
        if (!cur.empty()) seeds.push_back(cur);
    }
    if (seeds.empty()) {
        std::fprintf(stderr, "install: no targets\n");
        return 2;
    }
    // Recursive dependency resolution — Target::findDeps walks the
    // XERRaw graph depth-first and returns the closure deps-first.
    {
        std::string names;
        for (const auto& x : seeds)
            names += (names.empty() ? "[" : ",[") + x + "]";
        std::printf("[Find Deps]: %s\n", names.c_str());
    }
    const std::vector<std::string> closure = Target::Closure(seeds);
    std::vector<std::pair<std::string, XerRaw>> plan;
    for (const auto& n : closure) {
        std::printf("[Name]: %s\n", n.c_str());
        XerRaw xr;
        if (!FetchXerRaw(n, &xr)) {
            std::fprintf(stderr, "install: '%s' not in XERSyncDevRaw\n",
                         n.c_str());
            continue;
        }
        std::printf("[URL Downloader]: %s\n", xr.url.c_str());
        plan.push_back({n, xr});
    }
    std::printf("[List Deps Info]:\n");
    {
        int idx = 0;
        for (const auto& kv : plan) {
            ++idx;
            std::printf("  -- %d. [Deps]: Name: %s , URL: %s\n", idx,
                        kv.first.c_str(), kv.second.url.c_str());
        }
    }
    std::printf("install plan: %zu libraries\n", plan.size());
    // register + sync + gen in plan order (leaves first is fine: FetchXerRaw
    // ordering is depth-first-ish; cmake-build-all reorders anyway)
    std::printf("[Installer]: registering + syncing\n");
    int rc = 0;
    Options sub = o;
    for (const auto& kv : plan) {
        const std::string& n = kv.first;
        const XerRaw& xr = kv.second;
        if (n == "v8") continue;  // special driver below
        if (xr.mode == "apt" || xr.mode == "pacman" || xr.mode == "choco")
            continue;
        if (xr.url.empty() ||
            xr.url.find("${") != std::string::npos)
            continue;
        sub.add_url = xr.url;
        sub.dep_name = n;
        const int r = CmdAddImpl(manifest_path, sub,
                                 xr.mode == "tarball" ? DepKind::kBinary
                                                      : DepKind::kGit);
        if (r != 0) rc = r;
    }
    // build everything requested through the standard tree builder
    Manifest m;
    std::string err;
    if (LoadManifest(manifest_path, &m, &err)) {
        sub.force = false;
        const int r = xer_sync_dev::CmdCmakeBuildAll(m, sub);
        if (r != 0) rc = r;
    }
    // script-driven targets (v8, skia, ...): registry BUILD.sh driver
    for (const auto& n : seeds) {
        XerRaw xr;
        if (!FetchXerRaw(n, &xr)) continue;
        if (xr.mode == "gn" || !xr.build_driver.empty()) {
            const int r = BuildScriptDriver(
                m.output_dir.parent_path() / ("." + n + "-build"), o, n,
                m.output_dir / ".xersync-build" / "prefix");
            if (r != 0) rc = r;
        }
    }
    return rc;
}

int CmdAddFromRaw(const std::string& manifest_arg, const Options& o) {
    const std::string name = o.dep_name.empty() ? o.add_url : o.dep_name;
    if (name.empty()) {
        std::fprintf(stderr, "addfromraw: library name required\n");
        return 2;
    }
    const std::string raw_url =
        "https://raw.githubusercontent.com/XERCompany/XERSyncDevRaw/main/"
        "libraries/" + name + "/XERRaw.txt";
    const std::string tmp = "/tmp/xerraw-" + name + ".txt";
    std::string err;
    DownloadOptions dl;
    if (!HttpDownload(raw_url, tmp, &err, dl)) {
        std::fprintf(stderr, "addfromraw: %s\n", err.c_str());
        return 2;
    }
    std::ifstream in(tmp);
    const std::string body((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    auto field = [&](const std::string& key) -> std::string {
        const std::string pat = "\"" + key + "\"\\s*->\\s*\"([^\"]+)\"";
        // cheap scan: find "key" -> "value"
        const std::string tag = "\"" + key + "\"";
        size_t p = body.find(tag);
        if (p == std::string::npos) return "";
        p = body.find("->", p + tag.size());
        if (p == std::string::npos) return "";
        p = body.find('"', p + 2);
        if (p == std::string::npos) return "";
        size_t e = body.find('"', p + 1);
        if (e == std::string::npos) return "";
        return body.substr(p + 1, e - p - 1);
    };
    const std::string mode = field("mode");
    std::string url = field("github_url");
    if (url.empty()) url = field("url");
    if (mode.empty()) {
        std::fprintf(stderr, "addfromraw: no mode in %s\n", raw_url.c_str());
        return 2;
    }
    std::printf("XERRaw %s: mode=%s url=%s\n", name.c_str(), mode.c_str(),
                url.c_str());
    if (mode == "apt" || mode == "pacman" || mode == "choco") {
        std::printf("addfromraw: '%s' is a system-package mode — not "
                    "synced (xer_sync_dev-only policy)\n", mode.c_str());
        return 0;
    }
    if (url.empty()) {
        std::fprintf(stderr, "addfromraw: no url for mode %s\n",
                     mode.c_str());
        return 2;
    }
    Options sub = o;
    sub.add_url = url;
    sub.dep_name = name;
    return CmdAddImpl(manifest_arg, sub,
                      mode == "tarball" ? DepKind::kBinary : DepKind::kGit);
}

int CmdAddFromGit(const std::string& manifest_arg, const Options& o) {
    return CmdAddImpl(manifest_arg, o, DepKind::kGit);
}

int CmdAddOpenSource(const std::string& manifest_arg, const Options& o) {
    return CmdAddImpl(manifest_arg, o, DepKind::kBinary);
}

}  // namespace xer_sync_dev
