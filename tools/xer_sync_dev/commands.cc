/**
 * This file is part of XER, Tools open source project.
 * Copyright (C) 2026 Yoshi A.
 */
#include "commands.h"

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
struct DepsConfig {
    std::map<std::string, std::string> overrides;
    std::map<std::string, std::vector<std::string>> order_hints;
    std::set<std::string> custom_build;
    bool loaded = false;
};

inline DepsConfig LoadDepsConfig(const fs::path& manifest_path,
                                 const std::string& explicit_path) {
    DepsConfig cfg;
    std::vector<fs::path> cands;
    if (!explicit_path.empty()) cands.push_back(explicit_path);
    if (const char* e = std::getenv("XER_SYNC_DEV_CONFIG"))
        cands.push_back(e);
    cands.push_back(manifest_path.parent_path() / "deps-config.json");
    std::error_code ec;
    fs::path use;
    for (const auto& c : cands)
        if (fs::is_regular_file(c, ec)) { use = c; break; }
    if (use.empty()) return cfg;
    std::ifstream in(use);
    if (!in) return cfg;
    Json::Value root;
    Json::CharReaderBuilder rb;
    std::string errs;
    if (!Json::parseFromStream(rb, in, &root, &errs)) return cfg;
    cfg.loaded = true;
    if (root.isMember("configure_overrides"))
        for (const auto& k : root["configure_overrides"].getMemberNames())
            cfg.overrides[k] = root["configure_overrides"][k].asString();
    if (root.isMember("order_hints"))
        for (const auto& k : root["order_hints"].getMemberNames())
            for (const auto& v : root["order_hints"][k])
                cfg.order_hints[k].push_back(v.asString());
    if (root.isMember("custom_build_deps"))
        for (const auto& k : root["custom_build_deps"].getMemberNames())
            cfg.custom_build.insert(k);
    return cfg;
}

// Built-in tables are intentionally EMPTY: all library build
// configuration lives in XERCompany/XERSyncDevRaw (deps-config.json +
// per-library XERRaw.txt). These accessors only shape the merge.
const std::map<std::string, std::string>& DepConfigureOverrides() {
    static const std::map<std::string, std::string> k = {};
    return k;
}

// Manual ordering edges the include scan cannot see (runtime-generated
// dispatch tables, find_package-only consumption). dep -> must build
// after these.
const std::map<std::string, std::vector<std::string>>& DepOrderHints() {
    static const std::map<std::string, std::vector<std::string>> k = {};
    return k;
}


inline std::map<std::string, std::string> MergedOverrides(const DepsConfig& ext) {
    auto k = DepConfigureOverrides();
    for (const auto& kv : ext.overrides) k[kv.first] = kv.second;
    return k;
}
inline std::map<std::string, std::vector<std::string>> MergedOrderHints(
        const DepsConfig& ext) {
    auto k = DepOrderHints();
    for (const auto& kv : ext.order_hints) {
        auto& v = k[kv.first];
        for (const auto& x : kv.second)
            if (std::find(v.begin(), v.end(), x) == v.end()) v.push_back(x);
    }
    return k;
}
struct XerRaw {
    bool ok = false;
    std::string target, mode, url, build_driver;
    std::vector<std::string> deps;
    std::vector<std::string> defines;  // cmake -D flags or gn args
};

inline bool FetchXerRaw(const std::string& name, XerRaw* out) {
    const std::string cache = "/tmp/xerraw-cache-" + name + ".txt";
    std::error_code ec;
    if (!fs::is_regular_file(cache, ec)) {
        const std::string raw_url =
            "https://raw.githubusercontent.com/XERCompany/XERSyncDevRaw/"
            "main/libraries/" + name + "/XERRaw.txt";
        std::string err;
        DownloadOptions dl;
        if (!HttpDownload(raw_url, cache, &err, dl)) return false;
    }
    std::ifstream in(cache);
    if (!in) return false;
    const std::string body((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    auto field = [&](const std::string& key) -> std::string {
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
    out->target = field("target");
    out->mode = field("mode");
    out->url = field("github_url");
    if (out->url.empty()) out->url = field("url");
    out->deps.clear();
    size_t dp = body.find("\"deps\"");
    if (dp != std::string::npos) {
        size_t ob = body.find('{', dp);
        size_t cb = body.find('}', dp);
        if (ob != std::string::npos && cb != std::string::npos && cb > ob) {
            const std::string inside = body.substr(ob + 1, cb - ob - 1);
            for (size_t q = inside.find('"'); q != std::string::npos;
                 q = inside.find('"', q)) {
                size_t qe = inside.find('"', q + 1);
                if (qe == std::string::npos) break;
                out->deps.push_back(inside.substr(q + 1, qe - q - 1));
                q = qe + 1;
            }
        }
    }
    out->build_driver = field("build_driver");
    // reuse the list parser for "defines"
    {
        size_t dp2 = body.find("\"defines\"");
        if (dp2 != std::string::npos) {
            size_t ob = body.find('{', dp2);
            size_t cb = body.find('}', dp2);
            if (ob != std::string::npos && cb != std::string::npos && cb > ob) {
                const std::string inside = body.substr(ob + 1, cb - ob - 1);
                for (size_t q = inside.find('"'); q != std::string::npos;
                     q = inside.find('"', q)) {
                    size_t qe = inside.find('"', q + 1);
                    if (qe == std::string::npos) break;
                    out->defines.push_back(inside.substr(q + 1, qe - q - 1));
                    q = qe + 1;
                }
            }
        }
    }
    out->ok = !out->mode.empty();
    return out->ok;
}

inline std::set<std::string> MergedCustomBuild(const DepsConfig& ext) {
    std::set<std::string> k = {};  // all in XERSyncDevRaw
    for (const auto& x : ext.custom_build) k.insert(x);
    return k;
}


    

// Builds every synced dep through its generated xer-<name>.cmake patch
// in one umbrella CMake project rooted at third_party/.xersync-build.
// A single project (rather than per-dep builds) lets the patches'
// `if(TARGET XER-<dep>)` inter-dep links actually resolve — targets
// from earlier manifest entries are visible to later ones. Deps whose
// patch is flagged XER_<NAME>_REQUIRES_CONFIGURE (autotools-only
// upstream — the generated skeleton cannot produce config.h) are
// skipped with a report line; everything else configures and builds
// with ninja keep-going so one broken dep does not sink the rest.
int CmdCmakeBuildAll(const Manifest& m, const Options& o) {
    const DepsConfig extcfg =
        LoadDepsConfig(m.manifest_path.empty() ? fs::path("3RD.xersyunc")
                                               : fs::path(m.manifest_path),
                       o.deps_config);
    if (extcfg.loaded)
        std::printf("deps-config: external configuration loaded\n");
    const auto merged_ovr = MergedOverrides(extcfg);
    const auto merged_hints = MergedOrderHints(extcfg);
    const auto merged_custom = MergedCustomBuild(extcfg);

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
        if (!o.force && fs::is_regular_file(stamp, dec)) {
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
                << "set(XER_DEP_STANDALONE ON)\n"
                << "include(\"" << patch.generic_string() << "\")\n"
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
        // longer blinds siblings to each other. Deps without install
        // rules (generated static-lib patches) install nothing; that is
        // fine, they are leaf libraries consumed by path.
        fs::path prefix = root / "prefix";
        if (!o.install_dir_deps.empty())
            prefix = o.install_dir_deps;
        if (o.sandbox)
            prefix = root / d.name / "prefix";
        fs::path srcdir = projdir;
        if (pbody.find("Upstream CMakeLists.txt detected") !=
            std::string::npos) {
            srcdir = m.output_dir / d.name;
            // nested upstream layout (expat/expat, x265/source): the
            // wrapper records it in the add_subdirectory path.
            const std::string sub_marker =
                "add_subdirectory(\"${CMAKE_CURRENT_LIST_DIR}/";
            size_t sp = pbody.find(sub_marker);
            if (sp != std::string::npos) {
                size_t ep = pbody.find('\"', sp + sub_marker.size());
                if (ep != std::string::npos)
                    srcdir /= pbody.substr(sp + sub_marker.size(),
                                           ep - sp - sub_marker.size());
            }
        }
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
        if (srcdir != projdir)
            cfg += " -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF"
                   " -DCMAKE_POSITION_INDEPENDENT_CODE=ON"
                   " -DCMAKE_CXX_STANDARD=23";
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
        {
            std::ofstream st(stamp);
            st << "ok\n";
        }
        ++built;
        std::printf("%-14s built\n", d.name.c_str());
    }

    std::printf("cmake-build-all: %d built, %d already-ok, %d failed, "
                "%d skipped — tree at %s\n",
                built, stamped, failed, skipped,
                GenericPath(root).c_str());
    for (const auto& f : failed_names)
        std::printf("  failed: %s\n", f.c_str());
    return failed ? 1 : 0;
}

// --- addfromgit / addopensource -----------------------------------------

namespace {

// Shared tail of both add commands: run the dep's full pipeline
// (clone or download+extract, then cmake-gen) and persist state.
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
    if (!LoadManifest(manifest_path, &m, &err)) {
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

}  // namespace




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

// --- v8 special build driver --------------------------------------------
// The driver logic lives in the registry: libraries/v8/BUILD.sh (or
// BUILD.ps1 on Windows) next to XERRaw.txt. xer_sync_dev downloads the
// script and executes it; no build knowledge is embedded here.
inline int BuildV8(const fs::path& root, const Options& o) {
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
        "libraries/v8/" + script_name;
    const fs::path script = root / script_name;
    std::string err;
    DownloadOptions dl;
    if (!HttpDownload(url, GenericPath(script), &err, dl)) {
        std::fprintf(stderr, "v8: driver download failed: %s\n",
                     err.c_str());
        return 1;
    }
    // XERRaw.txt next to the script supplies the gn defines.
    XerRaw xr;
    if (FetchXerRaw("v8", &xr)) {
        std::ifstream cached("/tmp/xerraw-cache-v8.txt");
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
    const std::string cmdline =
        ShellQuote(GenericPath(script)) + " " + ShellQuote(GenericPath(root));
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
    // resolve closure
    std::set<std::string> seen;
    std::vector<std::pair<std::string, XerRaw>> plan;
    std::vector<std::string> queue = seeds;
    {
        std::string names;
        for (const auto& x : seeds)
            names += (names.empty() ? "[" : ",[") + x + "]";
        std::printf("[Find Deps]: %s\n", names.c_str());
    }
    while (!queue.empty()) {
        const std::string n = queue.back();
        queue.pop_back();
        if (!seen.insert(n).second) continue;
        std::printf("[Name]: %s\n", n.c_str());
        XerRaw xr;
        if (!FetchXerRaw(n, &xr)) {
            std::fprintf(stderr, "install: '%s' not in XERSyncDevRaw\n",
                         n.c_str());
            continue;
        }
        std::printf("[URL Downloader]: %s\n", xr.url.c_str());
        plan.push_back({n, xr});
        for (const auto& dep : xr.deps) {
            if (!seen.count(dep) && dep != n) queue.push_back(dep);
        }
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
    // special targets
    for (const auto& n : seeds) {
        if (n == "v8") {
            const int r = BuildV8(m.output_dir.parent_path() / ".v8-build", o);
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
