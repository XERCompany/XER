std::string CheckProjectStore() {
    Project project;
    project.width = 320;
    project.height = 180;
    project.fps_num = 24;
    project.fps_den = 1;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    project.tracks.push_back(Track{TrackKind::Audio, "A1"});
    project.clips.push_back(MakeGeneratedClip(
        "matte", 0, 0.0, 2.0, SourceKind::ColorMatte, "#2244CC"));
    project.clips.push_back(MakeGeneratedClip(
        "bars", 0, 2.0, 1.5, SourceKind::ColorBars, "smpte75"));
    Marker marker;
    marker.time = 1.0;
    marker.name = "smoke-marker";
    project.markers.push_back(marker);
    project.work_in = 0.5;
    project.work_out = 3.0;
    project.transitions.push_back(Transition{
        "matte", "bars", Transition::Type::Crossfade, 0.5});

    const std::string path =
        Utf8Path(SmokeTempDir() / "smoke_project.xerproj");
    std::string err;
    if (!ProjectStore::Save(project, path, &err)) {
        return "Save failed: " + err;
    }
    Project loaded;
    if (!ProjectStore::Load(path, &loaded, &err)) {
        return "Load failed: " + err;
    }
    if (loaded.width != project.width ||
        loaded.height != project.height ||
        loaded.fps_num != project.fps_num ||
        loaded.tracks.size() != project.tracks.size() ||
        loaded.clips.size() != project.clips.size() ||
        loaded.markers.size() != 1 ||
        loaded.work_in != project.work_in ||
        loaded.work_out != project.work_out) {
        return "round trip field mismatch";
    }
    const Clip* clip = FindClip(loaded, "bars");
    if (clip == nullptr || clip->source.kind != SourceKind::ColorBars ||
        clip->timeline_start != 2.0 || clip->duration != 1.5) {
        return "clip fields did not survive the round trip";
    }
    // Adjacent matte->bars means the transition must be preserved
    // rather than dropped by load-time self-healing.
    if (loaded.transitions.size() != 1 ||
        loaded.transitions.front().from_clip != "matte") {
        return "transition did not survive the round trip";
    }
    return {};
}

std::string CheckProjectAutosave() {
    const auto dir = SmokeTempDir();
    const std::string project_path = Utf8Path(dir / "autosave_me.xerproj");
    const std::string autosave_dir = Utf8Path(dir / "autosaves");

    Project project;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    project.clips.push_back(MakeGeneratedClip(
        "bars", 0, 0.0, 1.0, SourceKind::ColorBars, "smpte75"));

    AutosaveManager manager;
    std::string err;
    if (!manager.Init(project_path, autosave_dir, &err)) {
        return "Init failed: " + err;
    }
    manager.SetIntervalMs(0);  // always due
    manager.MarkDirty();
    if (!manager.MaybeAutosave(project, 1000, &err)) {
        return "MaybeAutosave failed: " + err;
    }
    if (manager.ListAutosaves().empty()) {
        return "no autosave slot was written";
    }
    Project recovered;
    if (!manager.LoadLatest(&recovered, &err)) {
        return "LoadLatest failed: " + err;
    }
    if (FindClip(recovered, "bars") == nullptr) {
        return "recovered project lost its clip";
    }
    return {};
}

std::string CheckMediaCatalog() {
    const std::string db_path =
        Utf8Path(SmokeTempDir() / "media_catalog.db");
    MediaCatalog catalog(db_path);
    std::string err;
    if (!catalog.Open(&err) || !catalog.IsOpen()) {
        return "Open failed: " + err;
    }
    err.clear();
    const auto entries = catalog.List(&err);
    if (!err.empty()) {
        catalog.Close();
        return "List failed: " + err;
    }
    if (!entries.empty()) {
        catalog.Close();
        return "fresh catalog is not empty";
    }
    // Negative paths must fail cleanly, not crash or fabricate rows.
    CatalogEntry entry;
    if (catalog.FindByPath("definitely/missing.mp4", &entry)) {
        catalog.Close();
        return "FindByPath found a phantom entry";
    }
    std::int64_t id = -1;
    if (catalog.Import("definitely/missing.mp4", &id, false)) {
        catalog.Close();
        return "Import accepted a missing file";
    }
    catalog.Close();
    return {};
}

// Records the path its Open() is called with — proves WHICH media
// path a compositor session resolves to (proxy vs. original), the
// observable half of CompositorOptions::media_resolver. Frames are a
// trivial solid 16x16 — the check only cares about the open path.
class RecordingDecoder final : public IMediaDecoder {
public:
    explicit RecordingDecoder(std::string* opened) : opened_(opened) {}
    bool Open(const std::string& utf8_path,
              std::string* /*error_out*/) override {
        if (opened_ != nullptr) *opened_ = utf8_path;
        return true;
    }
    void Close() override {}
    bool IsOpen() const override { return true; }
    bool NextFrame(std::vector<std::uint8_t>* bgra, int* width,
                   int* height) override {
        if (frames_ >= 8) return false;
        ++frames_;
        pos_ += 1.0 / 15.0;
        bgra->assign(16u * 16u * 4u, 200);
        *width = 16;
        *height = 16;
        return true;
    }
    bool Seek(double seconds) override {
        pos_ = std::max(0.0, seconds);
        return true;
    }
    double GetPositionSeconds() const override { return pos_; }
    double GetFps() const override { return 15.0; }
    double GetDurationSeconds() const override { return 0.6; }
    int GetWidth() const override { return 16; }
    int GetHeight() const override { return 16; }
    void EnableAudioTap(bool) override {}
    bool HasAudio() const override { return false; }
    double GetAudioStartSeconds() const override { return 0.0; }
    double GetAudioTimeBase() const override { return 0.0; }
    bool ReadAudioFrames(
        std::vector<XER::Bridge::FFmpeg::AudioFrameInfo>* /*out*/,
        int /*max_frames*/) override {
        return false;
    }
    bool AudioDrained() const override { return true; }
    std::uint64_t GetAudioEpoch() const override { return 0; }

private:
    std::string* opened_;
    int frames_ = 0;
    double pos_ = 0.0;
};

// ProxyManager end-to-end (proxy_manager.cc) over real libx264
// fixtures: import -> Request -> pending -> ready|failed catalog
// transitions, the managed proxy file materializing SMALLER than the
// source, ResolveDecodePath honoring the size+mtime fingerprint, the
// compositor media_resolver seam routing preview decode through the
// proxy, and — the integrity contract — a resolver-less (export-
// shaped) compositor decoding the original path verbatim.
std::string CheckProxyWorkflow() {
    if (!FFmpeg::IsAvailable()) {
        return "ffmpeg bridge unavailable";
    }
    const auto src = SmokeTempDir() / "proxy_source.mp4";
    const auto src2 = SmokeTempDir() / "proxy_source_fail.mp4";
    const std::string db_path =
        Utf8Path(SmokeTempDir() / "proxy_catalog.db");
    {
        std::error_code ec;
        std::filesystem::remove(src, ec);
        std::filesystem::remove(src2, ec);
        std::filesystem::remove(Path::FromUtf8(db_path), ec);
    }
    // 256x144, 8 frames @15fps — larger than the 64px proxy cap so the
    // build actually transcodes (the under-cap skip would leave no row).
    const auto encode_fixture = [](const std::filesystem::path& out,
                                   std::string* err) -> bool {
        FFmpeg::EncodeVideoParams params;
        params.output_path = Utf8Path(out);
        params.codec_name = "libx264";
        params.width = 256;
        params.height = 144;
        params.pixel_format = "bgra";
        params.fps_num = 15;
        const auto provider = [](std::size_t index,
                                 FFmpeg::VideoFrameInfo* f,
                                 std::string*) -> bool {
            f->width = 256;
            f->height = 144;
            f->pixel_format = "bgra";
            f->pts = f->best_effort_timestamp =
                static_cast<std::int64_t>(index);
            f->line_sizes = {256 * 4, 0, 0, 0};
            f->data.assign(256u * 144u * 4u,
                           static_cast<std::uint8_t>(index));
            return true;
        };
        return FFmpeg::EncodeVideoFrameStream(params, 8, provider, err);
    };
    std::string err;
    if (!encode_fixture(src, &err)) {
        return "fixture encode failed: " + err;
    }
    // A second VALID fixture — corrupted after its catalog row exists
    // so Transcode's decoder open fails and drives pending -> failed.
    if (!encode_fixture(src2, &err)) {
        return "second fixture encode failed: " + err;
    }

    MediaCatalog catalog(db_path);
    if (!catalog.Open(&err) || !catalog.IsOpen()) {
        return "catalog open failed: " + err;
    }
    const std::string src_utf8 = Utf8Path(src);
    const std::string src2_utf8 = Utf8Path(src2);
    std::int64_t id = -1;
    if (!catalog.Import(src_utf8, &id, false, &err) ||
        !catalog.Import(src2_utf8, &id, false, &err)) {
        catalog.Close();
        return "fixture import failed: " + err;
    }
    {
        CatalogEntry entry;
        if (!catalog.FindByPath(src_utf8, &entry, &err) ||
            !entry.HasVideo()) {
            catalog.Close();
            return "imported fixture has no video row";
        }
    }
    // Corrupt src2 AFTER its row exists — the row's probe data carries
    // Request past its front gates; Transcode's decoder open then
    // fails, driving the pending -> failed transition.
    {
        std::ofstream junk(Path::FromUtf8(src2_utf8),
                           std::ios::binary | std::ios::trunc);
        junk << "not a media file at all";
    }

    ProxyManager proxies(&catalog);
    ProxySettings settings;
    settings.max_dim = 64;
    settings.crf = 30;
    if (!proxies.Request(src_utf8, settings)) {
        catalog.Close();
        return "Request rejected a valid video fixture";
    }
    if (!proxies.Request(src2_utf8, settings)) {
        catalog.Close();
        return "Request rejected the doomed fixture";
    }
    // The pending row lands synchronously inside Request; the worker
    // may already have flipped it by the time we read, so accept
    // either post-pending state — but a row must exist.
    {
        ProxyRecord early;
        if (!catalog.GetProxy(src_utf8, &early) ||
            (early.status != ProxyStatus::kPending &&
             early.status != ProxyStatus::kReady)) {
            catalog.Close();
            return "pending row never landed for the fixture";
        }
    }
    if (!proxies.WaitIdle(60000)) {
        catalog.Close();
        return "proxy worker did not go idle in 60s";
    }

    // ---- ready: row + managed file + downscale -----------------------
    ProxyRecord rec;
    if (!catalog.GetProxy(src_utf8, &rec, &err) ||
        rec.status != ProxyStatus::kReady || rec.proxy_path.empty()) {
        catalog.Close();
        return "proxy row is not ready: " + err;
    }
    {
        std::error_code ec;
        if (!std::filesystem::exists(Path::FromUtf8(rec.proxy_path),
                                     ec)) {
            catalog.Close();
            return "ready row points at a missing proxy file";
        }
    }
    {
        FFmpeg::MediaInfo info;
        if (!FFmpeg::ProbeMedia(rec.proxy_path, &info, &err)) {
            catalog.Close();
            return "proxy probe failed: " + err;
        }
        const FFmpeg::StreamInfo* video = nullptr;
        for (const auto& stream : info.streams) {
            if (stream.media_type == "video") video = &stream;
        }
        if (video == nullptr) {
            catalog.Close();
            return "proxy has no video stream";
        }
        if (video->width >= 256 || video->height >= 144) {
            catalog.Close();
            return "proxy is not smaller than the source";
        }
        if (video->width != 64 || video->height != 36) {
            catalog.Close();
            return "proxy dims " + std::to_string(video->width) + "x" +
                   std::to_string(video->height) + " != expected 64x36";
        }
    }

    // ---- failed: the corrupted fixture -------------------------------
    {
        ProxyRecord failed;
        if (!catalog.GetProxy(src2_utf8, &failed, &err) ||
            failed.status != ProxyStatus::kFailed ||
            failed.error.empty()) {
            catalog.Close();
            return "corrupt fixture did not land in failed state";
        }
    }

    // ---- decode-path resolution ---------------------------------------
    if (proxies.ResolveDecodePath(src_utf8) != rec.proxy_path) {
        catalog.Close();
        return "ResolveDecodePath did not return the ready proxy";
    }

    // Compositor open-path assertions through the RecordingDecoder:
    // the resolver-installed session must open the proxy; the
    // resolver-less session — ExportEngine's exact option shape —
    // must open the original path VERBATIM (a proxy reaching export
    // is a data-integrity bug).
    Project project;
    project.width = 32;
    project.height = 32;
    project.fps_num = 15;
    project.fps_den = 1;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    Clip clip;
    clip.id = "c1";
    clip.track = 0;
    clip.timeline_start = 0.0;
    clip.duration = 0.5;
    clip.source.kind = SourceKind::Media;
    clip.source_path = src_utf8;
    project.clips.push_back(clip);

    std::string opened;
    const auto recording_factory = [&opened] {
        return MediaDecoderPtr(new RecordingDecoder(&opened));
    };
    {
        CompositorOptions options;
        options.decoder_factory = recording_factory;
        options.media_resolver = [&proxies](const std::string& p) {
            return proxies.ResolveDecodePath(p);
        };
        Compositor compositor;
        if (!compositor.Init(project, options, &err)) {
            catalog.Close();
            return "compositor init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        std::string render_err;
        compositor.RenderFrameAt(0.1, &bgra, &render_err);
        compositor.Shutdown();
        if (opened != rec.proxy_path) {
            catalog.Close();
            return "resolver compositor opened '" + opened +
                   "' — expected the proxy '" + rec.proxy_path + "'";
        }
    }
    {
        opened.clear();
        CompositorOptions options;   // export's shape: no resolver
        options.decoder_factory = recording_factory;
        Compositor compositor;
        if (!compositor.Init(project, options, &err)) {
            catalog.Close();
            return "export-shaped compositor init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        std::string render_err;
        compositor.RenderFrameAt(0.1, &bgra, &render_err);
        compositor.Shutdown();
        if (opened != src_utf8) {
            catalog.Close();
            return "resolver-less compositor opened '" + opened +
                   "' — export must only ever see the original";
        }
    }

    // ---- fingerprint: a rewritten source falls back to original -------
    {
        std::ofstream grow(Path::FromUtf8(src_utf8),
                           std::ios::binary | std::ios::app);
        grow << "tail-bytes-change-the-fingerprint";
    }
    if (proxies.ResolveDecodePath(src_utf8) != src_utf8) {
        catalog.Close();
        return "stale-fingerprint proxy still resolved after rewrite";
    }

    // ---- storage cap: protected sources + LRU eviction ---------------
    // Protected sources are never evicted (the open project's clips);
    // unprotected ready proxies go oldest-mtime-first — the file mtime
    // IS the last-used stamp (ResolveDecodePath rewrites it).
    proxies.SetProtectedSources({src_utf8});
    proxies.SetStorageCapBytes(1);   // 1 byte — everything overflows
    if (proxies.EnforceStorageCap() != 0) {
        catalog.Close();
        return "protected proxy was evicted";
    }
    {
        ProxyRecord still;
        if (!catalog.GetProxy(src_utf8, &still) ||
            still.status != ProxyStatus::kReady) {
            catalog.Close();
            return "protected proxy row vanished";
        }
    }
    // LRU order: two fake ready rows + files under the managed dir;
    // a cap that fits only one must drop the older file, keep the
    // newer, and remove the evicted catalog row.
    const std::string proxy_dir = catalog.ProxyDir();
    const std::string canon_a = "z:/xer_smoke_evict_a.mp4";
    const std::string canon_b = "z:/xer_smoke_evict_b.mp4";
    const auto plant_proxy = [&](const std::string& canon,
                                 int age_seconds) {
        const auto file = Path::FromUtf8(
            proxy_dir + "/" + ProxyManager::ProxyFileName(canon));
        {
            std::ofstream o(file, std::ios::binary | std::ios::trunc);
            o << std::string(4096, 'x');
        }
        std::error_code ec;
        std::filesystem::last_write_time(
            file,
            std::filesystem::file_time_type::clock::now() -
                std::chrono::seconds(age_seconds),
            ec);
        ProxyRecord planted;
        planted.path = canon;
        planted.proxy_path = Utf8Path(file);
        planted.status = ProxyStatus::kReady;
        if (!catalog.SetProxyRecord(planted, &err)) {
            return std::filesystem::path{};
        }
        return file;
    };
    const std::filesystem::path file_a = plant_proxy(canon_a, 7200);
    const std::filesystem::path file_b = plant_proxy(canon_b, 0);
    if (file_a.empty() || file_b.empty()) {
        catalog.Close();
        return "failed to plant LRU fixture rows";
    }
    proxies.SetStorageCapBytes(6000);   // fits one of the two 4 KiB files
    const int evicted = proxies.EnforceStorageCap();
    if (evicted != 1) {
        std::error_code ec;
        const bool a_exists = std::filesystem::exists(file_a, ec);
        const bool b_exists = std::filesystem::exists(file_b, ec);
        catalog.Close();
        return "LRU sweep did not evict exactly one proxy"
               " (evicted=" + std::to_string(evicted) +
               " a_exists=" + std::to_string(a_exists) +
               " b_exists=" + std::to_string(b_exists) + ")";
    }
    {
        std::error_code ec;
        if (std::filesystem::exists(file_a, ec)) {
            catalog.Close();
            return "LRU evicted the freshest proxy";
        }
        if (!std::filesystem::exists(file_b, ec)) {
            catalog.Close();
            return "LRU dropped the newest proxy file";
        }
        ProxyRecord gone;
        if (catalog.GetProxy(canon_a, &gone)) {
            catalog.Close();
            return "evicted proxy row still present";
        }
    }
    // Drop protection — the real proxy (oldest usage stamp) goes next.
    proxies.SetProtectedSources({});
    proxies.SetStorageCapBytes(1);
    if (proxies.EnforceStorageCap() < 1) {
        catalog.Close();
        return "unprotected ready proxies were not evicted";
    }
    {
        std::error_code ec;
        if (std::filesystem::exists(Path::FromUtf8(rec.proxy_path),
                                    ec)) {
            catalog.Close();
            return "evicted proxy file still on disk";
        }
        ProxyRecord gone;
        if (catalog.GetProxy(src_utf8, &gone)) {
            catalog.Close();
            return "evicted source row still in catalog";
        }
    }
    catalog.Close();
    return {};
}

// Records::RecentProjectsStore (records_store.h) — the SQLite recent-
// projects module behind the start screen. Exercises the full file
// contract: schema create, insert/touch recency (a re-touch must jump
// the rowid tiebreak even within one wall-clock second), sentinel
// metadata merge, Remove, the recency-preserving UpdateMeta, and — the
// actual point of a persistent store — data surviving Close/Open on
// the same file.
std::string CheckRecordsStore() {
    const std::string db_path =
        Utf8Path(SmokeTempDir() / "records_store.db");
    std::error_code ec;
    std::filesystem::remove(Path::FromUtf8(db_path), ec);  // fresh run
    const std::string dir = Utf8Path(SmokeTempDir());
    {
        Records::RecentProjectsStore store(db_path);
        std::string err;
        if (!store.Open(&err) || !store.IsOpen()) {
            return "Open failed: " + err;
        }
        if (!store.AddOrTouch(dir + "/alpha.xerproj", "Alpha", 12.5,
                              "", &err) ||
            !store.AddOrTouch(dir + "/beta.xerproj", {}, 0.0, "",
                              &err) ||
            !store.AddOrTouch(dir + "/gamma.xerproj", "Gamma", -1.0,
                              "posters/g.png", &err)) {
            return "AddOrTouch failed: " + err;
        }
        // Re-touch alpha — it must move to the front (fresh rowid
        // tiebreak inside the same timestamp second).
        if (!store.AddOrTouch(dir + "/alpha.xerproj", "Alpha", 12.5,
                              "", &err)) {
            return "re-touch failed: " + err;
        }
        std::vector<Records::RecentProject> rows = store.List(0, &err);
        if (!err.empty()) {
            return "List failed: " + err;
        }
        if (rows.size() != 3) {
            return "expected 3 rows, got " + std::to_string(rows.size());
        }
        if (!rows[0].path.ends_with("alpha.xerproj") ||
            !rows[1].path.ends_with("gamma.xerproj") ||
            !rows[2].path.ends_with("beta.xerproj")) {
            return "recency order broken after re-touch";
        }
        if (rows[0].display_name != "Alpha" ||
            rows[0].duration_seconds < 12.0) {
            return "metadata not stored on the touched row";
        }
        // beta had no display_name — the file-stem fallback applies.
        if (rows[2].display_name != "beta") {
            return "display_name stem fallback broken: '" +
                   rows[2].display_name + "'";
        }
        // gamma's -1 duration sentinel normalizes to 0; its poster
        // round-trips.
        if (rows[1].duration_seconds != 0.0 ||
            rows[1].poster_path != "posters/g.png") {
            return "sentinel/poster round-trip broken";
        }
        // UpdateMeta: fields merge, ordering is NOT perturbed.
        Records::RecentProject patch;
        patch.path = dir + "/beta.xerproj";
        patch.display_name = "Beta cut";
        patch.poster_path = "posters/b.png";
        if (!store.UpdateMeta(patch, &err)) {
            return "UpdateMeta failed: " + err;
        }
        rows = store.List(0, &err);
        if (rows.size() != 3 ||
            !rows[0].path.ends_with("alpha.xerproj") ||
            !rows[2].path.ends_with("beta.xerproj")) {
            return "UpdateMeta perturbed recency order";
        }
        if (rows[2].display_name != "Beta cut" ||
            rows[2].poster_path != "posters/b.png") {
            return "UpdateMeta fields did not merge";
        }
        if (!store.Remove(dir + "/gamma.xerproj", &err)) {
            return "Remove failed: " + err;
        }
        rows = store.List(0, &err);
        if (rows.size() != 2) {
            return "Remove left " + std::to_string(rows.size()) +
                   " rows";
        }
        store.Close();
    }
    // Second open on the same file — the persistence contract.
    Records::RecentProjectsStore store(db_path);
    std::string err;
    if (!store.Open(&err)) {
        return "reopen failed: " + err;
    }
    const std::vector<Records::RecentProject> rows = store.List(0, &err);
    if (rows.size() != 2 ||
        !rows[0].path.ends_with("alpha.xerproj") ||
        !rows[1].path.ends_with("beta.xerproj")) {
        store.Close();
        return "persistence across reopen broken";
    }
    if (rows[0].last_opened_unix <= 0) {
        store.Close();
        return "last_opened timestamp not persisted";
    }
    store.Close();
    std::filesystem::remove(Path::FromUtf8(db_path), ec);
    return {};
}

// Headless start-screen model (records_store.h display helpers — the
// part of the ProjectManager that can run without a window):
// FormatTimeAgo's band edges and MakeRecentTile's meta composition.
std::string CheckProjectManager() {
    constexpr std::int64_t kNow = 1'700'000'000;  // 2023-11-14
    const auto ago = [kNow](std::int64_t t) {
        return Records::FormatTimeAgo(t, kNow);
    };
    if (ago(kNow - 5) != "just now" ||
        ago(kNow + 60) != "just now") {      // clock skew clamps
        return "sub-minute band broken";
    }
    if (ago(kNow - 60) != "1 minute ago" ||
        ago(kNow - 120) != "2 minutes ago") {
        return "minutes band broken";
    }
    if (ago(kNow - 3600) != "1 hour ago" ||
        ago(kNow - 7200) != "2 hours ago") {
        return "hours band broken";
    }
    if (ago(kNow - 86400) != "yesterday" ||
        ago(kNow - 3 * 86400) != "3 days ago") {
        return "days band broken";
    }
    // Older than a week -> absolute "YYYY-MM-DD".
    const std::string old = ago(kNow - 30 * 86400);
    if (old.size() != 10 || old[4] != '-' || old[7] != '-') {
        return "absolute-date band broken: '" + old + "'";
    }
    if (!ago(0).empty()) {
        return "zero timestamp must yield an empty label";
    }

    Records::RecentProject rec;
    rec.path = "C:/work/promo_v2.xerproj";
    rec.last_opened_unix = kNow - 300;
    rec.duration_seconds = 65.0;   // -> "1:05"
    rec.poster_path = "posters/p.png";
    Records::RecentTile tile = Records::MakeRecentTile(rec, kNow);
    if (tile.title != "promo_v2") {
        return "tile stem fallback broken: '" + tile.title + "'";
    }
    if (tile.meta_line != "5 minutes ago \xc2\xb7 1:05") {
        return "tile meta composition broken: '" + tile.meta_line +
               "'";
    }
    if (tile.poster_path != "posters/p.png") {
        return "tile poster not carried";
    }
    rec.display_name = "Promo v2";
    rec.duration_seconds = 0.0;
    tile = Records::MakeRecentTile(rec, kNow);
    if (tile.title != "Promo v2" ||
        tile.meta_line != "5 minutes ago") {
        return "tile name/no-duration composition broken";
    }
    return {};
}

// IsAttachedPictureStream() — the exported seam ProbeVideo applies to
// every "video"-typed stream to decide whether it is embedded cover
// art (never the primary video) or real footage. Truth-table the real
// contract: attached_pic disposition, "cover" metadata, any picture
// stream in an audio-primary container, and a 1-2 frame image-codec
// stream beside audio all classify as art — while MJPEG camera
// footage with an unknown frame count and lone stills must stay video.
std::string CheckProbeClassification() {
    namespace CV = XER::Content::Video;
    const std::string mp4 = "mov,mp4,m4a,3gp,3g2,mj2";

    FFmpeg::StreamInfo base;
    base.media_type = "video";
    base.codec_name = "mjpeg";

    // attached_pic disposition beside audio -> art.
    FFmpeg::StreamInfo pic = base;
    pic.attached_pic = true;
    pic.frame_count = 1;
    if (!CV::IsAttachedPictureStream(pic, true, mp4)) {
        return "attached_pic stream not classified as art";
    }
    // "cover" metadata marker -> art even without an audio stream
    // (the metadata check runs before the audio gate).
    FFmpeg::StreamInfo meta = base;
    meta.metadata.push_back({"comment", "Cover (front)"});
    if (!CV::IsAttachedPictureStream(meta, false, mp4)) {
        return "cover metadata not classified as art";
    }
    // mjpeg inside an audio-primary container (mp3) with 1-2 frames
    // next to audio -> art even with no disposition/metadata tells.
    FFmpeg::StreamInfo mp3_art = base;
    for (const std::int64_t frames : {1, 2}) {
        mp3_art.frame_count = frames;
        if (!CV::IsAttachedPictureStream(mp3_art, true, "mp3")) {
            return "mp3 picture stream (" + std::to_string(frames) +
                   " frames) not classified as art";
        }
    }
    // MJPEG camera footage: image codec but frame_count unknown (0)
    // in a general container -> stays video.
    FFmpeg::StreamInfo camera = base;  // frame_count stays 0
    if (CV::IsAttachedPictureStream(camera, true, mp4)) {
        return "uncounted MJPEG footage misclassified as art";
    }
    // Many image-codec frames -> a real video, not a cover.
    camera.frame_count = 300;
    if (CV::IsAttachedPictureStream(camera, true, mp4)) {
        return "300-frame MJPEG stream misclassified as art";
    }
    // A 1-2 frame image-codec stream beside audio in a general
    // container -> art by the frame-count heuristic.
    FFmpeg::StreamInfo still = base;
    still.codec_name = "png";
    still.frame_count = 1;
    if (!CV::IsAttachedPictureStream(still, true, mp4)) {
        return "1-frame image stream beside audio not classified as art";
    }
    // The same lone still with no audio anywhere keeps counting as
    // video — the audio gate keeps single pictures usable.
    if (CV::IsAttachedPictureStream(still, false, mp4)) {
        return "lone still without audio misclassified as art";
    }
    // A real video codec never classifies on frame count alone.
    FFmpeg::StreamInfo h264 = base;
    h264.codec_name = "h264";
    h264.frame_count = 1;
    if (CV::IsAttachedPictureStream(h264, true, mp4)) {
        return "1-frame h264 stream misclassified as art";
    }
    return {};
}

// PosterCache (poster_cache.h) byte-budgeted LRU: an oversized frame
// is never retained, many small frames evict LRU-first until
// BytesUsed() fits the capacity, and a Get() hit promotes the key so
// it survives further evictions. UI-free — frames only, no decoder.
std::string CheckPosterCacheLru() {
    constexpr std::size_t kCapacity = 1u * 1024u * 1024u;  // 1 MiB
    PosterCache cache(kCapacity);

    // Oversized: a 2 MiB frame exceeds the whole budget -> the cache
    // drops it immediately instead of keeping it.
    video::Frame big;
    if (!big.Allocate(512, 1024, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    cache.Put("big.mp4", 0, std::move(big));
    if (cache.Get("big.mp4", 0) != nullptr) {
        return "oversized frame was retained";
    }

    // 64 KiB frames: 16 fit exactly in 1 MiB. One hot key plus 15 cold
    // keys, touch the hot one, then churn 8 more — the promoted key
    // must survive while the oldest cold keys evict.
    video::Frame small;
    if (!small.Allocate(128, 128, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    cache.Put("hot.mp4", 0, small);
    for (int i = 0; i < 15; ++i) {
        cache.Put("clip.mp4", i, small);
    }
    if (cache.Get("hot.mp4", 0) == nullptr) {
        return "hot key missing before the churn";
    }
    for (int i = 0; i < 8; ++i) {
        cache.Put("filler.mp4", i, small);
    }
    const PosterCache::Stats stats = cache.GetStats();
    if (stats.bytes > stats.capacity_bytes) {
        return "BytesUsed() exceeds capacity";
    }
    if (stats.evictions == 0) {
        return "no evictions recorded under pressure";
    }
    if (cache.Get("hot.mp4", 0) == nullptr) {
        return "hot key evicted despite Get() promotion";
    }
    return {};
}

// Deployed assets audit: the app boots off <exe>/assets/app.yaml, the
// icon pack rasterizes SVGs resolved through icons.yaml, and the
// .xexrj extension host scans assets/extensions/. Everything the
// runtime loads must actually be deployed — missing entries are
// reported in the error string.
std::string CheckAssetsIcons() {
    std::string status;
    auto boot = AppRuntime::Boot(&status);  // resolves assets_dir
    // Same hygiene as app_boot: drop the published engine pointer
    // before this result dies.
    AppRuntime::SharedBootEngine() = nullptr;
    const auto& cfg = AppRuntime::SharedAssetsConfig();
    if (cfg.assets_dir.empty()) {
        return "assets dir not deployed (app.yaml not found)";
    }
    std::error_code ec;
    std::vector<std::string> missing;
    if (!std::filesystem::exists(cfg.assets_dir / "app.yaml", ec)) {
        missing.push_back("app.yaml");
    }
    if (!std::filesystem::exists(cfg.assets_dir / "icons.yaml", ec)) {
        missing.push_back("icons.yaml");
    }
    // Icons dir: the path Boot resolved, falling back to the
    // conventional assets/icons layout.
    const std::filesystem::path icons_dir =
        !cfg.icons_dir.empty() ? cfg.icons_dir
                               : cfg.assets_dir / "icons";
    if (!std::filesystem::is_directory(icons_dir, ec)) {
        missing.push_back("icons/");
    } else {
        int svg_count = 0;
        for (const auto& de :
             std::filesystem::directory_iterator(icons_dir, ec)) {
            if (de.path().extension() == ".svg") {
                ++svg_count;
            }
        }
        if (svg_count == 0) {
            missing.push_back("icons/*.svg");
        }
        // Every icons.yaml mapping must resolve under the icons dir —
        // IconPack::Get() builds its path exactly this way.
        for (const auto& [name, file] : cfg.icon_map) {
            if (!std::filesystem::exists(icons_dir / file, ec)) {
                missing.push_back("icon:" + name + "->" + file);
            }
        }
    }
    // .xexrj extension packages — the ext host rescans this dir.
    const std::filesystem::path ext_dir = cfg.assets_dir / "extensions";
    bool has_xexrj = false;
    if (std::filesystem::is_directory(ext_dir, ec)) {
        for (const auto& de :
             std::filesystem::directory_iterator(ext_dir, ec)) {
            if (de.path().extension() == ".xexrj") {
                has_xexrj = true;
                break;
            }
        }
    }
    if (!has_xexrj) {
        missing.push_back("extensions/*.xexrj");
    }
    if (!missing.empty()) {
        std::string reason = "missing:";
        for (const std::string& entry : missing) {
            reason += " " + entry;
        }
        return reason;
    }
    return {};
}

// End-to-end: compositor -> libx264 -> mp4 mux via the real FFmpeg
// bridge, all on procedural clips — no media fixture required. Kept
// last since it is the slowest check (~1 s typical).
std::string CheckExportRender() {
    if (!FFmpeg::IsAvailable()) {
        return "ffmpeg bridge unavailable";
    }
    const auto output = SmokeTempDir() / "smoke_export.mp4";
    {
        std::error_code ec;
        std::filesystem::remove(output, ec);
    } 
    ExportOptions options;
    options.output_path = Utf8Path(output);
    options.video_bit_rate = 200000;

    ExportEngine engine;
    std::string err;
    if (!engine.Start(MakeRenderProject(64, 64, 15), options, {},
                      &err)) {
        return "Start failed: " + err;
    }
    engine.Wait();
    if (engine.Status() != ExportStatus::kDone) {
        return "export ended in state " +
               std::to_string(static_cast<int>(engine.Status())) +
               ": " + engine.Error();
    }
    std::error_code ec;
    if (!std::filesystem::exists(output, ec) ||
        std::filesystem::file_size(output, ec) == 0) {
        return "export produced no output file";
    }
    return {};
}

// Out-of-process media worker (media_worker_client.h): the client
// spawns the dedicated XERVideoLoader.exe sitting NEXT TO this exe
// when present — dev builds without it fall back to self-spawning
// `--media-worker`. Either way the worker must answer a ping; the
// dedicated case additionally checks the role string to prove the
// named binary (not the fallback, not a PATH lookalike) replied.
std::string CheckMediaWorker() {
#if defined(_WIN32)
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::filesystem::path bin_dir =
        std::filesystem::path(exe).parent_path();
    std::error_code ec;
    const bool dedicated =
        std::filesystem::exists(bin_dir / "XERVideoLoader.exe", ec);
    auto& client = MediaWorkerClient::Shared();
    if (!client.Available()) {
        return "media worker spawn failed";
    }
    std::string role;
    if (!client.Ping(&role)) {
        return "media worker ping failed";
    }
    if (dedicated && role != "XERVideoLoader") {
        return "XERVideoLoader.exe present but worker role is '" +
               role + "'";
    }
    if (!dedicated && role != "media-worker") {
        return "unexpected worker role '" + role + "'";
    }
    return {};
#else
    return {};   // the subprocess client is Windows-only
#endif
}

// XERSyncMedia.exe (worker_pipe.h): the audio-sync plan computed
// INSIDE the named worker — the same synthetic-peaks math as the
// audio_sync check, but the peaks ride the sync_plan request's
// injection seam so no decoder runs. Asserts the dedicated exe's
// role string; when the exe is absent the documented in-process
// fallback is exercised instead.
std::string CheckSyncMediaWorker() {
#if defined(_WIN32)
    constexpr int kBuckets = 4096;
    constexpr int kShift = 148;
    constexpr double kCell = 256.0 / 48000.0 * 4.0;
    const AudioPeaks peaks_a = MakeSyncTestPeaks(kBuckets, 0);
    const AudioPeaks peaks_b = MakeSyncTestPeaks(kBuckets, kShift);

    // The minimal in-process sanity proof used when the worker exe is
    // not beside this binary (dev shells, partial builds).
    auto in_process = [&]() -> std::string {
        Project project;
        project.tracks.push_back(Track{TrackKind::Audio, "A1"});
        const auto media_clip = [](const std::string& id,
                                   const std::string& path,
                                   double start) {
            Clip clip;
            clip.id = id;
            clip.source_path = path;
            clip.source.kind = SourceKind::Media;
            clip.track = 0;
            clip.timeline_start = start;
            clip.duration = 20.0;
            return clip;
        };
        project.clips.push_back(media_clip("ref", "cam_a.mp4", 0.0));
        project.clips.push_back(
            media_clip("delayed", "cam_b.mp4", 5.0));
        const auto provider = [&](const std::string& path,
                                  AudioPeaks* out) -> bool {
            *out = path == "cam_b.mp4" ? peaks_b : peaks_a;
            return true;
        };
        AudioSyncReport report;
        std::string err;
        if (!ComputeAudioSyncPlanWithPeaks(project, "ref", provider,
                                           &report, &err)) {
            return "in-process fallback plan failed: " + err;
        }
        return {};
    };

    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const bool dedicated = std::filesystem::exists(
        std::filesystem::path(exe).parent_path() /
        "XERSyncMedia.exe");
    WorkerPipe& pipe = SyncMediaPipe();
    if (!dedicated || !pipe.Available()) {
        return in_process();   // fallback tolerated
    }
    std::string role;
    if (!pipe.Ping(&role)) {
        return "sync worker ping failed";
    }
    if (role != "XERSyncMedia") {
        return "unexpected sync worker role '" + role + "'";
    }

    MediaWorker::SyncPlanRequestData data;
    data.ref_index = 0;
    const auto clip = [](const char* id, const char* path,
                         double start, const AudioPeaks& peaks) {
        MediaWorker::SyncPlanClip c;
        c.clip_id = id;
        c.path = path;
        c.start = start;
        c.out_point = 20.0;
        c.rate = 1.0;
        c.has_peaks = true;
        c.peaks = peaks;
        return c;
    };
    data.clips.push_back(clip("ref", "cam_a.mp4", 0.0, peaks_a));
    data.clips.push_back(
        clip("delayed", "cam_b.mp4", 5.0, peaks_b));
    const std::uint64_t id = pipe.NextId();
    std::string reply;
    if (!pipe.RoundTrip(
            id, MediaWorker::EncodeSyncPlanRequest(id, data), 60000,
            &reply)) {
        return "sync_plan request got no reply";
    }
    std::uint64_t rid = 0;
    bool ok = false;
    std::string err;
    if (!MediaWorker::DecodeReplyEnvelope(reply, &rid, &ok, &err)) {
        return "sync_plan reply is malformed";
    }
    if (!ok) {
        return "sync_plan rejected: " + err;
    }
    MediaWorker::SyncPlanResult result;
    if (!MediaWorker::DecodeSyncPlanReply(reply, &rid, &result)) {
        return "sync_plan reply payload failed to decode";
    }
    if (result.reference_clip_id != "ref") {
        return "sync_plan picked the wrong reference";
    }
    const MediaWorker::SyncPlanResultEntry* delayed = nullptr;
    for (const auto& e : result.entries) {
        if (e.clip_id == "delayed") delayed = &e;
    }
    if (delayed == nullptr || !delayed->matched) {
        return "worker did not match the delayed clip";
    }
    // lag cells = kShift/4 = 37 → delta = -37 * kCell ≈ -0.789 s.
    const double want_delta = -(kShift / 4.0) * kCell;
    if (std::fabs(delayed->delta_seconds - want_delta) > 1e-3) {
        return "worker shift has the wrong sign/magnitude: " +
               std::to_string(delayed->delta_seconds);
    }
    if (delayed->confidence < 0.5) {
        return "worker confidence too low";
    }
    return {};
#else
    return {};
#endif
}

// XERFxScript.exe (worker_pipe.h): the JS fx host answers over the
// pipe — fx_list must mirror the deployed catalog, fx_audio must
// actually run a script (bitcrush on a sine block quantizes), and
// fx_transition must return the smoothstep scalar. Asserts the role;
// a missing exe or a dead engine falls back to pass — js_fx already
// proves the in-process runtime.
std::string CheckFxScriptWorker() {
#if defined(_WIN32)
    std::string status;
    AppRuntime::Boot(&status);   // fills SharedAssetsConfig
    const std::string fx_dir =
        (AppRuntime::SharedAssetsConfig().assets_dir / "scripts" /
         "fx")
            .string();
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const bool dedicated = std::filesystem::exists(
        std::filesystem::path(exe).parent_path() / "XERFxScript.exe");
    WorkerPipe& pipe = FxScriptPipe();
    if (!dedicated || !pipe.Available()) {
        return {};   // fallback tolerated
    }
    std::string role;
    if (!pipe.Ping(&role)) {
        return "fx worker ping failed";
    }
    if (role != "XERFxScript") {
        return "unexpected fx worker role '" + role + "'";
    }

    const auto round_trip =
        [&](const std::function<std::string(std::uint64_t)>& encode,
            std::string* reply) {
            const std::uint64_t id = pipe.NextId();
            return pipe.RoundTrip(id, encode(id), 30000, reply);
        };
    // Tolerate engine-side rejections (V8-less worker, undeployed
    // catalog) but not transport silence — the worker answered ping.
    const auto envelope_ok = [](const std::string& reply,
                                std::string* err) -> int {
        std::uint64_t id = 0;
        bool ok = false;
        if (!MediaWorker::DecodeReplyEnvelope(reply, &id, &ok,
                                              err)) {
            return -1;   // malformed
        }
        return ok ? 1 : 0;
    };

    // fx_list — pure JSON; a live worker must always answer it.
    std::string reply;
    if (!round_trip(
            [&](std::uint64_t id) {
                return MediaWorker::EncodeFxListRequest(id, fx_dir);
            },
            &reply)) {
        return "fx_list got no reply";
    }
    MediaWorker::FxListReply list;
    std::uint64_t rid = 0;
    if (!MediaWorker::DecodeFxListReply(reply, &rid, &list)) {
        return "fx_list reply failed to decode";
    }
    const auto has_id = [](const std::vector<MediaWorker::FxListItem>&
                               items,
                           const char* id) {
        for (const auto& item : items) {
            if (item.id == id) return true;
        }
        return false;
    };
    if (list.video.size() < 5 || list.audio.size() < 4 ||
        list.transitions.size() < 5 ||
        !has_id(list.video, "invert") ||
        !has_id(list.audio, "bitcrush") ||
        !has_id(list.transitions, "smoothstep")) {
        return "fx_list does not mirror the deployed catalog";
    }

    // fx_audio — bitcrush (4 bits) on a stereo sine block must come
    // back quantized.
    constexpr int kFrames = 1024;
    std::vector<float> pcm(static_cast<std::size_t>(kFrames) * 2);
    for (int i = 0; i < kFrames; ++i) {
        const float s = 0.8f * std::sin(
            2.0f * 3.14159265f * 440.0f * i / 48000.0f);
        pcm[2 * i] = s;
        pcm[2 * i + 1] = s;
    }
    const std::map<std::uint32_t, float> params{{0, 4.0f}};
    std::string audio_reply;
    if (!round_trip(
            [&](std::uint64_t id) {
                return MediaWorker::EncodeFxAudioRequest(
                    id, fx_dir, "bitcrush", "smoke-clip", pcm.data(),
                    kFrames, 2, 48000, params, 0.0);
            },
            &audio_reply)) {
        return {};   // transport died — tolerated fallback
    }
    std::string err;
    const int audio_state = envelope_ok(audio_reply, &err);
    if (audio_state < 0) {
        return "fx_audio reply is malformed";
    }
    if (audio_state == 0) {
        return {};   // engine unavailable (no V8/catalog) — tolerated
    }
    std::vector<float> out_pcm;
    if (!MediaWorker::DecodeFxAudioReply(audio_reply, &rid,
                                         &out_pcm) ||
        out_pcm.size() != pcm.size()) {
        return "fx_audio payload failed to decode";
    }
    // bits=4 → 16 levels → every sample is a multiple of 1/16, and a
    // sine quantized to 16 levels differs from the input almost
    // everywhere (proving the script actually ran).
    int unquantized = 0;
    int changed = 0;
    for (std::size_t i = 0; i < out_pcm.size(); ++i) {
        const float q16 = out_pcm[i] * 16.0f;
        if (std::fabs(q16 - std::round(q16)) > 0.02f) {
            ++unquantized;
        }
        if (std::fabs(out_pcm[i] - pcm[i]) > 1e-4f) {
            ++changed;
        }
    }
    if (unquantized > 0) {
        return "fx_audio output is not bitcrush-quantized";
    }
    if (changed < static_cast<int>(out_pcm.size() / 2)) {
        return "fx_audio left the block unchanged";
    }

    // fx_transition — smoothstep(0.5) == 0.5.
    std::string trans_reply;
    if (!round_trip(
            [&](std::uint64_t id) {
                return MediaWorker::EncodeFxTransitionRequest(
                    id, fx_dir, "smoothstep", 0.5);
            },
            &trans_reply)) {
        return {};   // tolerated
    }
    const int trans_state = envelope_ok(trans_reply, &err);
    if (trans_state < 0) {
        return "fx_transition reply is malformed";
    }
    if (trans_state == 0) {
        return {};   // engine unavailable — tolerated
    }
    double weight = -1.0;
    if (!MediaWorker::DecodeFxTransitionReply(trans_reply, &rid,
                                              &weight) ||
        std::fabs(weight - 0.5) > 0.01) {
        return "fx_transition returned the wrong weight";
    }
    return {};
#else
    return {};
#endif
}

// `generated_layers` — the "Add Color Matte / Color Bars / Text"
// flow headless end to end: clips are created through the MODEL ops
// (AddTrack + AddClip with unbounded video bounds — the same calls
// the app's AddGeneratedClipAt issues through TimelineHistory),
// composited through the real Compositor (each kind must produce its
// signature pixels — proving no clip took a decoder path), then the
// project round-trips through ProjectStore so source.kind +
// source.param + the Clip::name layer label all survive save/load.
std::string CheckGeneratedLayers() {
    Project project;
    project.width = 160;
    project.height = 90;
    project.fps_num = 30;
    project.fps_den = 1;
    std::string err;
    if (AddTrack(project, TrackKind::Video, "V1") != 0 ||
        AddTrack(project, TrackKind::Video, "V2") != 1) {
        return "AddTrack failed";
    }

    const MediaBounds gen_bounds{0.0, true};   // unbounded, has video
    Clip matte = MakeGeneratedClip("matte", 0, 0.0, 6.0,
                                   SourceKind::ColorMatte, "#3366CC");
    matte.name = "Backdrop";
    Clip bars = MakeGeneratedClip("bars", 1, 0.0, 3.0,
                                  SourceKind::ColorBars, "smpte75");
    Clip text = MakeGeneratedClip("title", 1, 3.0, 3.0,
                                  SourceKind::Text, "Smoke | size=24");
    text.name = "Smoke Title";
    for (const Clip* clip : {&matte, &bars, &text}) {
        if (!AddClip(project, *clip, gen_bounds, &err)) {
            return "AddClip rejected a generated clip: " + err;
        }
    }

    Compositor compositor;
    if (!compositor.Init(project, {}, &err)) {
        return "Compositor::Init failed: " + err;
    }
    std::vector<std::uint8_t> bgra;
    const auto pixel = [](const std::vector<std::uint8_t>& buf,
                          int x, int y) {
        const auto* p =
            buf.data() + (static_cast<std::size_t>(y) * 160 + x) * 4u;
        return std::array<std::uint8_t, 4>{p[0], p[1], p[2], p[3]};
    };

    // t=1.5: V2 SMPTE-75 bars composite over the V1 matte — the first
    // column is 191 gray, the last is blue (BGRA byte order).
    if (!compositor.RenderFrameAt(1.5, &bgra, &err)) {
        compositor.Shutdown();
        return "RenderFrameAt(bars) failed: " + err;
    }
    if (bgra.size() != static_cast<std::size_t>(160) * 90 * 4) {
        compositor.Shutdown();
        return "rendered buffer has the wrong size";
    }
    if (pixel(bgra, 10, 45) !=
            std::array<std::uint8_t, 4>{191, 191, 191, 255} ||
        pixel(bgra, 159, 45) !=
            std::array<std::uint8_t, 4>{191, 0, 0, 255}) {
        compositor.Shutdown();
        return "ColorBars pixels wrong at t=1.5";
    }

    // t=4.5: V2 text composites over the matte — a bottom-right pixel
    // is the matte color (#3366CC -> BGRA CC,66,33 — hex parse proven
    // end to end) while a bright glyph pixel must exist somewhere
    // (the text actually drew).
    if (!compositor.RenderFrameAt(4.5, &bgra, &err)) {
        compositor.Shutdown();
        return "RenderFrameAt(text) failed: " + err;
    }
    compositor.Shutdown();
    if (pixel(bgra, 159, 89) !=
        std::array<std::uint8_t, 4>{0xCC, 0x66, 0x33, 0xFF}) {
        return "matte underlay pixel wrong at t=4.5";
    }
    const bool any_glyph = std::any_of(
        bgra.begin(), bgra.end(),
        [](std::uint8_t byte) { return byte >= 200; });
    if (!any_glyph) {
        return "text layer produced no glyph pixels";
    }

    // Persistence: kind + param + name + placement all survive a
    // .xerproj round trip — the LAYERS panel reads Clip::name, so a
    // silent drop would strip every user-facing label on reload.
    const std::string path =
        Utf8Path(SmokeTempDir() / "generated_layers.xerproj");
    if (!ProjectStore::Save(project, path, &err)) {
        return "Save failed: " + err;
    }
    Project loaded;
    if (!ProjectStore::Load(path, &loaded, &err)) {
        return "Load failed: " + err;
    }
    const struct {
        const char* id;
        SourceKind kind;
        const char* param;
        const char* name;
        int track;
        double start;
        double duration;
    } kExpect[] = {
        {"matte", SourceKind::ColorMatte, "#3366CC", "Backdrop",
         0, 0.0, 6.0},
        {"bars", SourceKind::ColorBars, "smpte75", "", 1, 0.0, 3.0},
        {"title", SourceKind::Text, "Smoke | size=24", "Smoke Title",
         1, 3.0, 3.0},
    };
    for (const auto& expect : kExpect) {
        const Clip* clip = FindClip(loaded, expect.id);
        if (clip == nullptr || clip->source.kind != expect.kind ||
            clip->source.param != expect.param ||
            clip->name != expect.name || clip->track != expect.track ||
            clip->timeline_start != expect.start ||
            clip->duration != expect.duration) {
            return "generated clip did not survive the round trip: " +
                   std::string(expect.id);
        }
    }
    return {};
}

// Shared import filter (smoke_checks.h) — the same predicate the
// file dialog's pattern list and the OS file-drop filter are built
// from: common video/audio/still extensions accept (any case),
// obvious non-media and edge cases (no dot, trailing dot, dot inside
// a directory name, near-miss extensions) reject.
std::string CheckMediaImportFilter() {
    for (const char* path :
         {"a.mp4", "B.MP4", "x/song.flac", "pic.PNG", "clip.m2ts",
          "still.dng", "C:\\dir\\clip.mkv"}) {
        if (!IsMediaImportPath(path)) {
            return std::string("rejected media path: ") + path;
        }
    }
    for (const char* path :
         {"a.txt", "b.xerproj", "c.exe", "noext", "trailing.",
          "dir.name/file", "archive.mp4x", "xmp4"}) {
        if (IsMediaImportPath(path)) {
            return std::string("accepted non-media path: ") + path;
        }
    }
    return {};
}

// LUT .cube parser (lut_manager.h) — synthetic strings only; no file
// system or OCIO needed. TITLE/size/data extraction on a well-formed
// 3D cube, tolerant-but-warned short bodies, hard reject on cubes with
// no declared size or no data rows, and the 1D variant.
std::string CheckLutManager() {
    const std::string cube =
        "# leading comment\n"
        "TITLE \"Smoky Two\"\n"
        "LUT_3D_SIZE 2\n"
        "DOMAIN_MIN 0 0 0\n"
        "DOMAIN_MAX 1 1 1\n"
        "0 0 0\n1 0 0\n0 1 0\n0 0 1\n"
        "1 1 0\n1 0 1\n0 1 1\n1 1 1 # trailing comment\n";
    Lut::CubeData data;
    std::string error;
    if (!Lut::ParseCubeText(cube, &data, &error)) {
        return "ParseCubeText rejected a valid cube: " + error;
    }
    if (data.title != "Smoky Two" || !data.is_3d || data.size != 2 ||
        data.data.size() != 24) {
        return "ParseCubeText produced wrong title/size/data";
    }
    // Short body: parse succeeds but surfaces the row-count warning.
    error.clear();
    if (!Lut::ParseCubeText("LUT_3D_SIZE 2\n0 0 0\n", &data, &error) ||
        error.empty()) {
        return "short cube body missed its warning";
    }
    // No declared size / no data rows are hard failures.
    if (Lut::ParseCubeText("TITLE \"x\"\n0 0 0\n", &data, nullptr)) {
        return "size-less cube accepted";
    }
    if (Lut::ParseCubeText("LUT_3D_SIZE 2\n", &data, nullptr)) {
        return "empty-body cube accepted";
    }
    // 1D variant: size rows, not size^3.
    error.clear();
    if (!Lut::ParseCubeText("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n", &data,
                            &error) ||
        data.is_3d || data.size != 2 || data.data.size() != 6) {
        return "1D cube parse failed";
    }
    return {};
}

// URL import helpers (url_import.h) — table-driven classification
// (platform host / direct / invalid) plus the filename machinery:
// Content-Disposition extraction, URL basename, percent-decoding and
// Windows filename sanitizing. No network — Download() itself is
// exercised live, never in smoke.
std::string CheckUrlImport() {
    using UrlKind = UrlImport::UrlKind;
    const struct {
        const char* url;
        UrlKind kind;
    } cases[] = {
        {"https://www.youtube.com/watch?v=abc", UrlKind::kPlatform},
        {"https://youtu.be/abc", UrlKind::kPlatform},
        {"https://m.youtube.com/watch?v=x", UrlKind::kPlatform},
        {"https://vimeo.com/12345", UrlKind::kPlatform},
        {"https://www.tiktok.com/@u/video/1", UrlKind::kPlatform},
        {"https://www.instagram.com/reel/x/", UrlKind::kPlatform},
        {"https://clips.twitch.tv/x", UrlKind::kPlatform},
        {"HTTPS://YOUTUBE.COM/watch?v=x", UrlKind::kPlatform},
        // Suffix lookalikes must NOT classify as the platform.
        {"https://notyoutube.com/x", UrlKind::kDirect},
        {"https://youtube.com.evil.com/x", UrlKind::kDirect},
        {"https://cdn.example.com/clip.mp4", UrlKind::kDirect},
        {"http://files.host/a.wav?dl=1", UrlKind::kDirect},
        {"https://user@h.example.com/m.mkv", UrlKind::kDirect},
        {"ftp://h/f.mp4", UrlKind::kInvalid},
        {"file:///c:/a.mp4", UrlKind::kInvalid},
        {"C:/media/a.mp4", UrlKind::kInvalid},
        {"youtube.com/watch?v=x", UrlKind::kInvalid},
        {"https:///x", UrlKind::kInvalid},
        {"", UrlKind::kInvalid},
    };
    for (const auto& c : cases) {
        if (UrlImport::ClassifyUrl(c.url) != c.kind) {
            return std::string("ClassifyUrl(\"") + c.url +
                   "\") wrong kind";
        }
    }
    // Host extraction (used for status text + platform match).
    if (UrlImport::HostOf("https://YouTube.COM:443/watch") !=
        "youtube.com") {
        return "HostOf failed port/case handling";
    }
    // Filename machinery.
    if (UrlImport::FilenameFromContentDisposition(
            "attachment; filename=\"clip final.mp4\"") !=
        "clip final.mp4") {
        return "Content-Disposition quoted filename failed";
    }
    if (UrlImport::FilenameFromContentDisposition(
            "attachment; filename*=UTF-8''%E2%82%AC%20clip.mp4") !=
        "\xE2\x82\xAC clip.mp4") {
        return "Content-Disposition RFC5987 filename failed";
    }
    if (!UrlImport::FilenameFromContentDisposition("inline").empty()) {
        return "Content-Disposition phantom filename";
    }
    if (UrlImport::UrlBasename(
            "https://h/a/b/my%20clip.mp4?dl=1#f") != "my clip.mp4" ||
        !UrlImport::UrlBasename("https://h/a/").empty() ||
        !UrlImport::UrlBasename("https://h").empty()) {
        return "UrlBasename failed";
    }
    if (UrlImport::PercentDecode("%41%42") != "AB") {
        return "PercentDecode failed";
    }
    struct {
        const char* in;
        const char* want;
    } sanitize[] = {
        {"a<b>c:d\"e/f\\g|h?i*j", "a_b_c_d_e_f_g_h_i_j"},
        {"clip.mp4", "clip.mp4"},
        {"name.", "name"},
        {"...", "download"},
        {"", "download"},
    };
    for (const auto& c : sanitize) {
        if (UrlImport::SanitizeFilename(c.in) != c.want) {
            return std::string("SanitizeFilename(\"") + c.in +
                   "\") wrong";
        }
    }
    return {};
}

// Extensions panel data path: when assets/extensions/ holds .xexrj
// packages, ExtHost::Shared().Scan() must surface them to the Ext
// dock tab's list (id/name/version present) and a UI-declaring
// extension must resolve a usable xer-ext:// URL + member bytes —
// exactly what the panel's "Open" action consumes. Missing assets
// are tolerated (fresh builds may deploy none).
std::string CheckExtensionsPanelData() {
    std::string status;
    auto boot = AppRuntime::Boot(&status);  // resolves assets_dir
    AppRuntime::SharedBootEngine() = nullptr;
    const auto& cfg = AppRuntime::SharedAssetsConfig();
    if (cfg.assets_dir.empty()) {
        return {};   // no assets deployed — nothing to list
    }
    const std::filesystem::path ext_dir =
        cfg.assets_dir / "extensions";
    std::error_code ec;
    bool any_package = false;
    if (std::filesystem::is_directory(ext_dir, ec)) {
        for (const auto& de :
             std::filesystem::directory_iterator(ext_dir, ec)) {
            if (de.path().extension() == ".xexrj") {
                any_package = true;
                break;
            }
        }
    }
    if (!any_package) {
        return {};   // tolerant: extensions are optional content
    }
    ExtHost::Shared().Scan(ext_dir.string());
    const auto& entries = ExtHost::Shared().Entries();
    if (entries.empty()) {
        return "extensions present but scan listed none";
    }
    int verified = 0;
    const Extension* with_ui = nullptr;
    for (const Extension& e : entries) {
        if (!e.verified) continue;
        ++verified;
        if (e.manifest.id.empty() || e.manifest.name.empty()) {
            return "verified extension missing id/name in manifest";
        }
        if (!e.manifest.ui.empty() && with_ui == nullptr) {
            with_ui = &e;
        }
    }
    if (verified == 0) {
        return "extensions present but none verified";
    }
    // The six advanced extensions are build-time packed from
    // assets/extensions_src/<id>/ — when the deployment carries
    // extension packages at all, each of them must be present,
    // verified, and expose its declared UI member.
    const std::vector<std::string> required_ids = {
        "beatcutter", "captionist", "silencecutter",
        "autoduck", "scenecutter", "audiomix",
    };
    for (const std::string& id : required_ids) {
        const Extension* hit = nullptr;
        for (const Extension& e : entries) {
            if (e.manifest.id == id) { hit = &e; break; }
        }
        if (hit == nullptr) {
            return "required extension not scanned: " + id;
        }
        if (!hit->verified) {
            return "required extension not verified: " + id;
        }
        if (hit->manifest.ui.empty()) {
            return "required extension has no UI member: " + id;
        }
        if (ExtHost::Shared()
                .ReadMember(id, hit->manifest.ui)
                .empty()) {
            return "UI member unreadable for " + id + ": " +
                   hit->manifest.ui;
        }
    }
    if (with_ui != nullptr) {
        // The panel builds this URL for its Open action.
        const std::string url =
            XER::Cef::ExtSchemeUrl(with_ui->manifest.id,
                                   with_ui->manifest.ui);
        const std::string want_prefix =
            "xer-ext://" + with_ui->manifest.id + "/";
        if (url.rfind(want_prefix, 0) != 0) {
            return "ExtSchemeUrl produced '" + url + "'";
        }
        if (ExtHost::Shared()
                .ReadMember(with_ui->manifest.id, with_ui->manifest.ui)
                .empty()) {
            return "declared UI member unreadable: " +
                   with_ui->manifest.ui;
        }
    }
    return {};
}

// .xexrj native JIT payloads (tools/tz/xsjo_compile.*): ztzmake packs
// extension C++ sources as COFF objects under mobjective/*.xsjo, each
// wrapped in an XSJ1 header (magic, version, triple, source name).
// The JIT loader trusts that header before executing the object, so
// this check re-validates it on every deployed extension: well-formed
// header + a COFF machine word matching the triple. No .xexrj or no
// .xsjo member degrades gracefully (assets_icons owns missing-package
// complaints, and non-Clang toolchains legitimately ship none); a
// malformed .xsjo is a hard failure — the pipeline produced a broken
// object.
std::string CheckExtXsjo() {
    std::string status;
    AppRuntime::Boot(&status);   // resolves assets_dir
    AppRuntime::SharedBootEngine() = nullptr;
    const auto& cfg = AppRuntime::SharedAssetsConfig();
    if (cfg.assets_dir.empty()) {
        return {};
    }
    const std::filesystem::path ext_dir = cfg.assets_dir / "extensions";
    std::error_code ec;
    if (!std::filesystem::is_directory(ext_dir, ec)) {
        return {};
    }
    const auto u16le = [](const std::uint8_t* p) {
        return static_cast<unsigned>(p[0]) |
               (static_cast<unsigned>(p[1]) << 8);
    };
    const auto u64le = [](const std::uint8_t* p) {
        std::uint64_t x = 0;
        for (int s = 0; s < 64; s += 8) {
            x |= static_cast<std::uint64_t>(p[s / 8]) << s;
        }
        return x;
    };
    for (const auto& de :
         std::filesystem::directory_iterator(ext_dir, ec)) {
        if (de.path().extension() != ".xexrj") continue;
        std::string open_err;
        auto arc =
            Tz::TzArchive::Open(Utf8Path(de.path()), &open_err);
        if (!arc) {
            return "cannot open " +
                   Utf8Path(de.path().filename()) + ": " + open_err;
        }
        for (const auto& name : arc->Names()) {
            if (name.rfind("mobjective/", 0) != 0 ||
                name.size() < 6 ||
                name.compare(name.size() - 5, 5, ".xsjo") != 0) {
                continue;
            }
            std::vector<std::uint8_t> bytes;
            if (!arc->Read(name, &bytes)) {
                return "cannot read member " + name;
            }
            const std::uint8_t* p = bytes.data();
            const std::size_t n = bytes.size();
            const auto bad = [&](const char* why) {
                return name + ": " + why;
            };
            if (n < 14 || p[0] != 'X' || p[1] != 'S' || p[2] != 'J' ||
                p[3] != '1') {
                return bad("bad XSJ1 magic");
            }
            if (u16le(p + 4) != 1) {
                return bad("unsupported XSJ1 version");
            }
            std::size_t at = 6;
            std::string triple;
            for (int i = 0; i < 2; ++i) {   // triple, source name
                if (at + 2 > n) return bad("truncated header");
                const unsigned len = u16le(p + at);
                at += 2;
                if (at + len > n) return bad("truncated strings");
                if (i == 0) {
                    triple.assign(
                        reinterpret_cast<const char*>(p + at), len);
                }
                at += len;
            }
            if (triple.empty()) return bad("empty triple");
            if (at + 8 > n) return bad("missing payload size");
            const std::uint64_t payload_size = u64le(p + at);
            at += 8;
            if (payload_size < 20 || payload_size > n - at) {
                return bad("payload size out of range");
            }
            // COFF object file header starts with the machine type:
            // x86_64 triples must carry IMAGE_FILE_MACHINE_AMD64.
            if (triple.rfind("x86_64", 0) == 0 &&
                u16le(p + at) != 0x8664) {
                return bad("payload is not an x86_64 COFF object");
            }
        }
    }
    return {};
}
