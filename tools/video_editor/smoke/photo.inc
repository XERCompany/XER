// ---------------------------------------------------------------------------
// photo_m1 — the critical M1 correctness property: stroke -> undo ->
// redo must be pixel-exact through the tile-memento path, and tile
// copy-on-write must isolate clones. Headless; the only file touched
// is a throwaway PNG in SmokeTempDir.
// ---------------------------------------------------------------------------
std::string CheckPhotoM1() {
    namespace ph = Photo;

    // 1) Tile copy-on-write: clones share tiles, writes isolate.
    {
        ph::TiledDevice dev(200, 140);
        dev.WritePixel(10, 10, ph::Pixel::RGBA(255, 0, 0));
        auto snap = dev.Clone();
        dev.WritePixel(20, 10, ph::Pixel::RGBA(0, 255, 0));
        if (snap->ReadPixel(20, 10) != ph::Pixel::Transparent()) {
            return "COW: write to source leaked into clone";
        }
        snap->WritePixel(10, 10, ph::Pixel::RGBA(0, 0, 255));
        if (dev.ReadPixel(10, 10) != ph::Pixel::RGBA(255, 0, 0)) {
            return "COW: write to clone leaked into source";
        }
    }

    // 2) Transaction memento -> rollback / re-apply pixel-exact.
    {
        ph::TiledDevice dev(200, 140);
        dev.Fill({0, 0, 20, 20}, ph::Pixel::RGBA(200, 200, 200));
        const auto before = dev.ReadRegion(dev.Bounds());
        dev.BeginTransaction();
        dev.Fill({0, 0, 64, 64}, ph::Pixel::RGBA(9, 9, 9));
        auto m = dev.EndTransaction();
        const auto after_fill = dev.ReadRegion(dev.Bounds());
        if (before == after_fill) {
            return "fill produced no change inside transaction";
        }
        auto inv = dev.ApplyMemento(*m);
        if (dev.ReadRegion(dev.Bounds()) != before) {
            return "memento undo not pixel-exact";
        }
        dev.ApplyMemento(*inv);
        if (dev.ReadRegion(dev.Bounds()) != after_fill) {
            return "memento redo not pixel-exact";
        }
    }

    // 3) Document: fill -> brush stroke -> undo -> redo, all
    //    pixel-exact via PhotoHistory + tile mementos.
    ph::Document doc(192, 128);
    ph::PhotoHistory hist(doc);
    ph::LayerNode& layer = doc.AddRasterLayer("paint");
    ph::TiledDevice* dev = doc.LayerDevice(layer.Id());
    if (dev == nullptr) return "raster layer has no device";

    if (!ph::FillLayer(doc, layer.Id(), ph::Pixel::RGBA(250, 250, 250),
                       &hist)) {
        return "FillLayer failed";
    }
    const auto pre_stroke = dev->ReadRegion(dev->Bounds());

    ph::BrushParams params;
    params.diameter_px = 18.0f;
    params.hardness = 0.9f;
    params.spacing = 0.3f;
    params.flow = 0.8f;
    params.jitter_pos = 0.15f;   // jitter on — must still round-trip
    params.rng_seed = 7;         // deterministic
    params.color = ph::Pixel::RGBA(30, 80, 220, 255);
    ph::BrushEngine brush(params);
    const std::vector<ph::StrokePoint> pts = {
        {30.0f, 40.0f, 1.0f}, {60.0f, 60.0f, 0.9f},
        {90.0f, 45.0f, 0.7f}, {120.0f, 70.0f, 1.0f},
    };
    ph::IntRect dirty;
    if (!brush.PaintStrokeOnLayer(doc, layer.Id(), pts, &hist, &dirty)) {
        return "PaintStrokeOnLayer failed";
    }
    if (dirty.IsEmpty()) return "stroke reported empty dirty rect";
    const auto post_stroke = dev->ReadRegion(dev->Bounds());
    if (pre_stroke == post_stroke) return "stroke changed no pixels";

    if (!hist.Undo()) return "undo of stroke failed";
    if (dev->ReadRegion(dev->Bounds()) != pre_stroke) {
        return "stroke undo not pixel-exact";
    }
    if (!hist.Redo()) return "redo of stroke failed";
    if (dev->ReadRegion(dev->Bounds()) != post_stroke) {
        return "stroke redo not pixel-exact";
    }
    // Undo the fill too (it was recorded before the stroke).
    if (!hist.Undo() || !hist.Undo()) return "undo chain broken";
    if (dev->ReadRegion(dev->Bounds()) !=
        std::vector<uint8_t>(
            static_cast<size_t>(dev->Bounds().w) * dev->Bounds().h * 4,
            0)) {
        return "fill undo did not restore transparent layer";
    }
    if (!hist.Redo() || !hist.Redo()) return "redo chain broken";
    if (dev->ReadRegion(dev->Bounds()) != post_stroke) {
        return "fill+stroke redo not pixel-exact";
    }

    // 4) Eraser variant — alpha must drop where the stroke passes.
    {
        ph::BrushParams er;
        er.eraser = true;
        er.diameter_px = 24.0f;
        er.hardness = 0.95f;
        er.rng_seed = 3;
        ph::BrushEngine eraser(er);
        const std::vector<ph::StrokePoint> epts = {
            {10.0f, 10.0f, 1.0f}, {50.0f, 10.0f, 1.0f},
        };
        if (!eraser.PaintStrokeOnLayer(doc, layer.Id(), epts, &hist,
                                       nullptr)) {
            return "eraser stroke failed";
        }
        if (dev->ReadPixel(30, 10).a >= 250) {
            return "eraser did not reduce alpha";
        }
    }

    // 5) PNG round trip through src/image loader/saver.
    {
        const std::string path =
            Utf8Path(SmokeTempDir() / "photo_m1.png");
        std::string err;
        if (!doc.SavePng(path, &err)) {
            return "SavePng failed: " + err;
        }
        auto back = ph::Document::OpenPng(path, &err);
        if (!back) return "OpenPng failed: " + err;
        if (back->CanvasWidth() != 192 || back->CanvasHeight() != 128) {
            return "PNG round trip changed canvas size";
        }
    }

    // 6) Gradient fill sanity + flatten produces a valid buffer.
    {
        XER::Bridge::Skia::GradientStops stops = {
            {0.0f, ph::Pixel::RGBA(255, 0, 0).PackedU32()},
            {1.0f, ph::Pixel::RGBA(0, 0, 255).PackedU32()},
        };
        ph::LayerNode& g = doc.AddRasterLayer("grad");
        if (!ph::FillLinearGradient(doc, g.Id(), 0, 0, 192, 0, stops,
                                    &hist)) {
            return "FillLinearGradient failed";
        }
        const image::ImageBuffer flat = doc.Flatten();
        if (!flat.IsValid() || flat.Width() != 192 ||
            flat.Height() != 128) {
            return "Flatten produced invalid buffer";
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// photo_m2 — group isolation composite (group blend/opacity apply to
// the composited children as one unit), merge/flatten/move/duplicate
// as undoable commands, .xerphoto round-trip, and transform undo.
// Headless; only throwaway files in SmokeTempDir are touched.
// ---------------------------------------------------------------------------
namespace {

// u8 channel helpers for the bridge-packed u32 (R<<24|G<<16|B<<8|A).
int U32R(uint32_t v) { return static_cast<int>((v >> 24) & 0xFF); }
int U32G(uint32_t v) { return static_cast<int>((v >> 16) & 0xFF); }
int U32B(uint32_t v) { return static_cast<int>((v >> 8) & 0xFF); }
int U32A(uint32_t v) { return static_cast<int>(v & 0xFF); }

bool NearU8(int got, int want, int tol = 3) {
    return std::abs(got - want) <= tol;
}

// Structural + pixel equality of two subtrees (ids may differ —
// .xerphoto reloads with fresh ids).
bool TreesEquivalent(const Photo::LayerNode& a,
                     const Photo::LayerNode& b, std::string* why) {
    if (a.Kind() != b.Kind() || a.Name() != b.Name() ||
        a.Visible() != b.Visible() || a.Locked() != b.Locked() ||
        std::abs(a.Opacity() - b.Opacity()) > 1e-6f ||
        a.BlendMode() != b.BlendMode()) {
        *why = "attribute mismatch on layer '" + a.Name() + "'";
        return false;
    }
    if (a.Adjustment() != b.Adjustment()) {
        *why = "adjustment spec differs on '" + a.Name() + "'";
        return false;
    }
    const Photo::TiledDevice* da = a.Device();
    const Photo::TiledDevice* db = b.Device();
    if ((da == nullptr) != (db == nullptr)) {
        *why = "device presence mismatch on '" + a.Name() + "'";
        return false;
    }
    if (da != nullptr && !da->IdenticalPixels(*db)) {
        *why = "pixels differ on '" + a.Name() + "'";
        return false;
    }
    // M4: A8 layer masks must round-trip too.
    const Photo::TiledDevice* ma = a.Mask();
    const Photo::TiledDevice* mb = b.Mask();
    if ((ma == nullptr) != (mb == nullptr)) {
        *why = "mask presence mismatch on '" + a.Name() + "'";
        return false;
    }
    if (ma != nullptr && !ma->IdenticalPixels(*mb)) {
        *why = "mask pixels differ on '" + a.Name() + "'";
        return false;
    }
    if (a.Children().size() != b.Children().size()) {
        *why = "child count differs on '" + a.Name() + "'";
        return false;
    }
    for (size_t i = 0; i < a.Children().size(); ++i) {
        if (!TreesEquivalent(*a.Children()[i], *b.Children()[i],
                             why)) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::string CheckPhotoM2() {
    namespace ph = Photo;
    using ph::Pixel;

    // 1) Group isolation: a group blends its composited children as
    //    one unit — dstOut erases what is below the group.
    {
        ph::Document doc(96, 64);
        ph::LayerNode& bg = doc.AddRasterLayer("bg");
        if (!ph::FillLayer(doc, bg.Id(), Pixel::RGBA(255, 255, 255),
                           nullptr)) {
            return "isolation: bg fill failed";
        }
        ph::LayerNode& g = doc.AddGroup("g");
        g.SetBlendMode("dstOut");  // erase group
        ph::LayerNode& c = doc.AddRasterLayer("c", &g);
        ph::FillLayer(doc, c.Id(), Pixel::RGBA(0, 0, 0), nullptr);
        const auto flat = doc.FlattenU32();
        if (U32A(flat[0]) != 0 || U32A(flat.back()) != 0) {
            return "group isolation: dstOut group did not erase";
        }
        // Control: same doc, group back to srcOver -> fully opaque.
        g.SetBlendMode("srcOver");
        const auto flat2 = doc.FlattenU32();
        if (U32A(flat2[0]) != 255) {
            return "group isolation: srcOver group not opaque";
        }
    }

    // 1b) Isolation vs passthrough on overlapping children: group at
    //     50% opacity composites (red full, blue right-half) into ONE
    //     buffer first -> right stays a uniform blue-over-white blend
    //     (G=127). Passthrough would blend blue-at-0.5 over
    //     red-at-0.5 over white (G=63).
    {
        ph::Document doc(96, 64);
        ph::LayerNode& bg = doc.AddRasterLayer("bg");
        ph::FillLayer(doc, bg.Id(), Pixel::RGBA(255, 255, 255),
                      nullptr);
        ph::LayerNode& g = doc.AddGroup("g");
        g.SetOpacity(0.5f);
        ph::LayerNode& red = doc.AddRasterLayer("red", &g);
        ph::FillLayer(doc, red.Id(), Pixel::RGBA(255, 0, 0), nullptr);
        ph::LayerNode& blue = doc.AddRasterLayer("blue", &g);
        // Right half only.
        std::vector<uint8_t> bp(48 * 64 * 4, 0);
        for (size_t i = 0; i < bp.size(); i += 4) {
            bp[i + 2] = 255;
            bp[i + 3] = 255;
        }
        blue.Device()->WriteRegion({48, 0, 48, 64}, bp.data());
        const auto flat = doc.FlattenU32();
        const uint32_t right = flat[30 * 96 + 60];
        const uint32_t left = flat[30 * 96 + 10];
        if (!NearU8(U32R(right), 127) || !NearU8(U32G(right), 127) ||
            !NearU8(U32B(right), 255)) {
            return "isolated group overlap produced wrong blend";
        }
        if (!NearU8(U32R(left), 255) || !NearU8(U32G(left), 127) ||
            !NearU8(U32B(left), 127)) {
            return "isolated group opacity produced wrong blend";
        }
    }

    // 2) Locked attribute: undoable via SetLayerAttributesCommand and
    //    enforced by the pixel ops.
    {
        ph::Document doc(64, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& l = doc.AddRasterLayer("l");
        ph::SetLayerAttributesCommand::Attributes attrs;
        attrs.name = "l";
        attrs.locked = true;
        if (!hist.Execute(
                std::make_unique<ph::SetLayerAttributesCommand>(
                    l.Id(), attrs))) {
            return "lock attribute command failed";
        }
        if (!l.Locked()) return "lock attribute not applied";
        if (ph::FillLayer(doc, l.Id(), Pixel::RGBA(9, 9, 9), &hist)) {
            return "fill touched a locked layer";
        }
        if (!hist.Undo() || l.Locked()) {
            return "lock attribute undo failed";
        }
        if (!ph::FillLayer(doc, l.Id(), Pixel::RGBA(9, 9, 9), &hist)) {
            return "fill on unlocked layer failed";
        }
    }

    // 3) MergeDown: flatten image preserved, undo restores both
    //    layers pixel-exact.
    {
        ph::Document doc(96, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& lower = doc.AddRasterLayer("lower");
        ph::FillLayer(doc, lower.Id(), Pixel::RGBA(0, 200, 0), &hist);
        ph::LayerNode& upper = doc.AddRasterLayer("upper");
        // Opaque red square in the middle of the upper layer.
        std::vector<uint8_t> sq(20 * 20 * 4);
        for (size_t i = 0; i < sq.size(); i += 4) {
            sq[i] = 255;
            sq[i + 3] = 255;
        }
        {
            ph::TiledDevice* udev = upper.Device();
            udev->BeginTransaction();
            udev->WriteRegion({30, 20, 20, 20}, sq.data());
            auto m = udev->EndTransaction();
            hist.PushApplied(std::make_unique<ph::TileMementoCommand>(
                upper.Id(), "paint square", std::move(m)));
        }
        const auto pre_merge_flat = doc.FlattenU32();
        const auto lower_before =
            lower.Device()->ReadRegion(lower.Device()->Bounds());
        const ph::LayerId upper_id = upper.Id();
        if (!ph::MergeDown(doc, upper_id, &hist)) {
            return "MergeDown failed";
        }
        if (doc.FindLayer(upper_id) != nullptr) {
            return "MergeDown left the upper layer in the tree";
        }
        if (doc.FlattenU32() != pre_merge_flat) {
            return "MergeDown changed the flattened image";
        }
        if (!hist.Undo()) return "MergeDown undo failed";
        if (doc.FindLayer(upper_id) == nullptr) {
            return "MergeDown undo did not restore the layer";
        }
        if (lower.Device()->ReadRegion(lower.Device()->Bounds()) !=
            lower_before) {
            return "MergeDown undo not pixel-exact on lower";
        }
        if (doc.FlattenU32() != pre_merge_flat) {
            return "MergeDown undo changed the flattened image";
        }
        if (!hist.Redo() || doc.FindLayer(upper_id) != nullptr) {
            return "MergeDown redo failed";
        }
    }

    // 4) MoveLayer: reorder changes the composite; undo restores.
    //    Also covers reparenting into a group and the cycle guard.
    {
        ph::Document doc(64, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& a = doc.AddRasterLayer("a");
        ph::FillLayer(doc, a.Id(), Pixel::RGBA(255, 0, 0), nullptr);
        ph::LayerNode& b = doc.AddRasterLayer("b");
        ph::FillLayer(doc, b.Id(), Pixel::RGBA(0, 0, 255), nullptr);
        const auto flat_ab = doc.FlattenU32();  // blue on top
        // Move b to the bottom of the root stack.
        if (!ph::MoveLayer(doc, b.Id(), ph::kInvalidLayerId, 0,
                           &hist)) {
            return "MoveLayer (reorder) failed";
        }
        const auto flat_ba = doc.FlattenU32();  // red on top
        if (flat_ba == flat_ab || U32R(flat_ba[0]) != 255) {
            return "MoveLayer did not reorder the composite";
        }
        // Reparent a under a new group.
        ph::LayerNode& g = doc.AddGroup("g");
        const ph::LayerId a_id = a.Id();
        if (!ph::MoveLayer(doc, a_id, g.Id(), 0, &hist)) {
            return "MoveLayer (reparent) failed";
        }
        if (doc.FindLayer(a_id) == nullptr ||
            doc.FindLayer(a_id)->Parent() != &g) {
            return "MoveLayer reparent landed wrong";
        }
        // Cycle guard: moving g under itself must fail.
        if (ph::MoveLayer(doc, g.Id(), g.Id(), 0, &hist)) {
            return "MoveLayer allowed a cycle";
        }
        if (!hist.Undo() || !hist.Undo()) return "MoveLayer undo failed";
        if (doc.FlattenU32() != flat_ab) {
            return "MoveLayer undo did not restore order";
        }
    }

    // 5) DuplicateLayer: COW copy above the source, undo removes it.
    {
        ph::Document doc(64, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& src = doc.AddRasterLayer("src");
        ph::FillLayer(doc, src.Id(), Pixel::RGBA(10, 20, 30), nullptr);
        const ph::LayerId dup_id =
            ph::DuplicateLayer(doc, src.Id(), &hist);
        if (dup_id == ph::kInvalidLayerId || dup_id == src.Id()) {
            return "DuplicateLayer failed";
        }
        ph::LayerNode* dup = doc.FindLayer(dup_id);
        if (dup == nullptr || dup->Device() == nullptr ||
            !dup->Device()->IdenticalPixels(*src.Device())) {
            return "duplicate pixels differ from source";
        }
        // The duplicate sits directly above the source.
        if (dup->Parent() != src.Parent() ||
            doc.ChildIndex(*dup->Parent(), dup_id) !=
                doc.ChildIndex(*src.Parent(), src.Id()) + 1) {
            return "duplicate did not land above the source";
        }
        if (!hist.Undo() || doc.FindLayer(dup_id) != nullptr) {
            return "duplicate undo failed";
        }
    }

    // 6) FlattenImage: collapses the tree to one raster layer holding
    //    the same composite; undo restores the whole tree.
    {
        ph::Document doc(96, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& base = doc.AddRasterLayer("base");
        ph::FillLayer(doc, base.Id(), Pixel::RGBA(40, 40, 40), nullptr);
        ph::LayerNode& g = doc.AddGroup("g");
        ph::LayerNode& c = doc.AddRasterLayer("c", &g);
        ph::FillLayer(doc, c.Id(), Pixel::RGBA(80, 160, 240), nullptr);
        const auto flat_before = doc.FlattenU32();
        const size_t children_before = doc.Root().Children().size();
        if (!ph::FlattenImage(doc, &hist)) return "FlattenImage failed";
        if (doc.Root().Children().size() != 1 ||
            doc.Root().Children()[0]->Kind() != ph::LayerKind::kRaster) {
            return "FlattenImage did not leave a single raster layer";
        }
        if (doc.FlattenU32() != flat_before) {
            return "FlattenImage changed the composite";
        }
        if (!hist.Undo()) return "FlattenImage undo failed";
        if (doc.Root().Children().size() != children_before ||
            doc.FindLayer(g.Id()) == nullptr) {
            return "FlattenImage undo did not restore the tree";
        }
        if (doc.FlattenU32() != flat_before) {
            return "FlattenImage undo changed the composite";
        }
    }

    // 7) Transform (pixel move) undo: translate a painted rect, then
    //    undo restores pixels exactly through the tile memento.
    {
        ph::Document doc(96, 64);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& l = doc.AddRasterLayer("l");
        std::vector<uint8_t> sq(10 * 10 * 4);
        for (size_t i = 0; i < sq.size(); i += 4) {
            sq[i] = 255;
            sq[i + 3] = 255;
        }
        l.Device()->WriteRegion({5, 5, 10, 10}, sq.data());
        const auto before =
            l.Device()->ReadRegion(l.Device()->Bounds());
        if (!ph::MoveLayerPixels(doc, l.Id(), 4.0, 2.0, &hist)) {
            return "MoveLayerPixels failed";
        }
        if (l.Device()->ReadPixel(9, 7) != Pixel::RGBA(255, 0, 0) ||
            l.Device()->ReadPixel(5, 5) != Pixel::Transparent()) {
            return "pixel move landed wrong";
        }
        if (!hist.Undo()) return "transform undo failed";
        if (l.Device()->ReadRegion(l.Device()->Bounds()) != before) {
            return "transform undo not pixel-exact";
        }
    }

    // 8) .xerphoto: save -> load reproduces the layer tree, all
    //    attributes, pixels, and the flattened composite.
    {
        ph::Document doc(96, 64);
        ph::LayerNode& bg = doc.AddRasterLayer("bg");
        ph::FillLayer(doc, bg.Id(), Pixel::RGBA(200, 30, 30), nullptr);
        ph::LayerNode& g = doc.AddGroup("grp");
        g.SetOpacity(0.75f);
        g.SetBlendMode("multiply");
        ph::LayerNode& c = doc.AddRasterLayer("c", &g);
        ph::FillLayer(doc, c.Id(), Pixel::RGBA(30, 200, 30), nullptr);
        c.SetLocked(true);
        ph::LayerNode& top = doc.AddRasterLayer("top");
        top.SetVisible(false);
        ph::FillLayer(doc, top.Id(), Pixel::RGBA(0, 0, 200), nullptr);
        const auto flat_before = doc.FlattenU32();

        const std::string path =
            Utf8Path(SmokeTempDir() / "photo_m2.xerphoto");
        std::string err;
        if (!ph::SaveDocument(doc, path, &err)) {
            return "SaveDocument failed: " + err;
        }
        auto back = ph::LoadDocument(path, &err);
        if (!back) return "LoadDocument failed: " + err;
        if (back->CanvasWidth() != 96 || back->CanvasHeight() != 64) {
            return ".xerphoto changed canvas size";
        }
        std::string why;
        if (!TreesEquivalent(doc.Root(), back->Root(), &why)) {
            return ".xerphoto round trip: " + why;
        }
        if (back->FlattenU32() != flat_before) {
            return ".xerphoto round trip changed the composite";
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// photo_m4 — A8/Gray8 coverage devices, layer masks, workspace-style
// selections (rect/invert/feather + stroke clipping), adjustment
// layers (composite-of-below evaluation, undoable params, merge-down
// bake), retouch ops, and the .xerphoto v2 round trip. Headless.
// ---------------------------------------------------------------------------
std::string CheckPhotoM4() {
    namespace ph = Photo;
    using ph::Pixel;

    // 1) Gray8 device: coverage I/O + COW + transaction memento.
    {
        ph::TiledDevice m(80, 60, image::PixelFormat::Gray8,
                          Pixel::Transparent());
        if (m.BytesPerPixel() != 1) {
            return "Gray8 device not 1 byte/px";
        }
        m.WriteCoverage(5, 5, 200);
        if (m.ReadCoverage(5, 5) != 200 ||
            m.ReadPixel(5, 5).a != 200) {
            return "Gray8 coverage read/write mismatch";
        }
        auto clone = m.Clone();
        m.WriteCoverage(6, 5, 90);
        if (clone->ReadCoverage(6, 5) != 0) {
            return "Gray8 COW: write leaked into clone";
        }
        m.FillCoverage({0, 0, 20, 20}, 255);
        const auto cov0 = m.ReadRegionCoverage(m.Bounds());
        m.BeginTransaction();
        m.FillCoverage({0, 0, 30, 30}, 40);
        auto mem = m.EndTransaction();
        const auto cov1 = m.ReadRegionCoverage(m.Bounds());
        m.ApplyMemento(*mem);
        if (m.ReadRegionCoverage(m.Bounds()) != cov0) {
            return "Gray8 memento undo not pixel-exact";
        }
        (void)cov1;
    }

    // 2) Layer mask: attach -> black paint hides pixels; undo +
    //    detach ride PhotoHistory.
    {
        ph::Document doc(64, 48);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& l = doc.AddRasterLayer("l");
        if (!ph::FillLayer(doc, l.Id(), Pixel::RGBA(255, 0, 0),
                           &hist)) {
            return "mask: fill failed";
        }
        if (!ph::AttachLayerMask(doc, l.Id(), &hist)) {
            return "AttachLayerMask failed";
        }
        if (!l.HasMask() || l.Mask() == nullptr ||
            l.Mask()->Format() != image::PixelFormat::Gray8) {
            return "mask: attached device is not Gray8";
        }
        if (l.Mask()->ReadCoverage(10, 10) != 255) {
            return "fresh mask is not fully opaque coverage";
        }
        const auto flat_white = doc.FlattenU32();
        if (!hist.ExecuteDeviceOp(*l.Mask(), "Paint Mask",
                                  [](ph::TiledDevice& d) {
                                      d.FillCoverage({0, 0, 32, 48},
                                                     0);
                                  })) {
            return "mask paint op failed";
        }
        const auto flat_masked = doc.FlattenU32();
        if (U32A(flat_masked[10 * 64 + 10]) != 0) {
            return "mask coverage 0 did not hide the layer";
        }
        if (U32A(flat_masked[10 * 64 + 50]) != 255) {
            return "mask hid pixels outside its coverage";
        }
        if (!hist.Undo() || doc.FlattenU32() != flat_white) {
            return "mask paint undo did not restore coverage";
        }
        if (!hist.Redo() || doc.FlattenU32() != flat_masked) {
            return "mask paint redo failed";
        }
        if (!ph::DetachLayerMask(doc, l.Id(), &hist) || l.HasMask()) {
            return "DetachLayerMask failed";
        }
        if (doc.FlattenU32() != flat_white) {
            return "detached mask still affects the composite";
        }
        if (!hist.Undo() || !l.HasMask()) {
            return "mask detach undo did not restore the mask";
        }
    }

    // 3) Selection: rect marquee + invert through ExecuteDeviceOp,
    //    then a stroke clipped to coverage.
    {
        ph::Document doc(64, 48);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& l = doc.AddRasterLayer("l");
        ph::TiledDevice sel(64, 48, image::PixelFormat::Gray8,
                            Pixel::Transparent());
        if (!hist.ExecuteDeviceOp(
                sel, "Rect Select", [](ph::TiledDevice& d) {
                    ph::SelectRect(d, {0, 0, 32, 48},
                                   ph::SelectionCombine::kReplace);
                })) {
            return "rect selection op failed";
        }
        if (ph::SelectionIsEmpty(sel) ||
            sel.ReadCoverage(10, 10) != 255 ||
            sel.ReadCoverage(40, 10) != 0) {
            return "rect selection coverage wrong";
        }
        if (!hist.ExecuteDeviceOp(sel, "Invert",
                                  [](ph::TiledDevice& d) {
                                      ph::InvertSelection(d);
                                  }) ||
            sel.ReadCoverage(40, 10) != 255 ||
            sel.ReadCoverage(10, 10) != 0) {
            return "invert selection failed";
        }
        if (!hist.Undo() || sel.ReadCoverage(10, 10) != 255 ||
            sel.ReadCoverage(40, 10) != 0) {
            return "selection undo not pixel-exact";
        }
        // Stroke across the canvas clipped to the left-half selection.
        ph::BrushParams p;
        p.diameter_px = 14.0f;
        p.hardness = 1.0f;
        p.color = Pixel::RGBA(0, 0, 255, 255);
        p.rng_seed = 1;
        ph::BrushEngine eng(p);
        const std::vector<ph::StrokePoint> pts = {
            {8.0f, 24.0f, 1.0f}, {56.0f, 24.0f, 1.0f}};
        if (!eng.PaintStrokeOnLayer(doc, l.Id(), pts, &hist, nullptr,
                                    &sel)) {
            return "clipped stroke failed";
        }
        if (l.Device()->ReadPixel(8, 24).a == 0) {
            return "clip blocked paint inside the selection";
        }
        if (l.Device()->ReadPixel(56, 24).a != 0) {
            return "clip leaked paint outside the selection";
        }
        const auto stroked =
            l.Device()->ReadRegion(l.Device()->Bounds());
        if (!hist.Undo() ||
            l.Device()->ReadRegion(l.Device()->Bounds()) == stroked) {
            return "clipped stroke undo failed";
        }
        // Feather must stay coverage-valued and undoable.
        hist.ExecuteDeviceOp(sel, "Feather",
                             [](ph::TiledDevice& d) {
                                 ph::FeatherSelection(d, 2.0f);
                             });
        const uint8_t edge = sel.ReadCoverage(31, 24);
        if (edge == 0 || edge == 255) {
            return "feather produced no soft edge";
        }
        // Refine Edge (Select → Refine Edge) — shift maps onto
        // GrowMaskInPlace so a positive shift must grow the coverage
        // extent; the whole apply stays undoable like every other
        // selection mutator.
        {
            const ph::IntRect ext0 = ph::SelectionExtent(sel);
            ph::RefineEdgeParams rp;
            rp.shift_px = 3.0f;
            if (!hist.ExecuteDeviceOp(sel, "Refine Edge",
                                      [&rp](ph::TiledDevice& d) {
                                          ph::RefineSelectionEdge(d, rp);
                                      })) {
                return "refine-edge op failed";
            }
            const ph::IntRect ext1 = ph::SelectionExtent(sel);
            if (ext1.x + ext1.w <= ext0.x + ext0.w) {
                return "refine shift did not grow the edge";
            }
            if (!hist.Undo() || !(ph::SelectionExtent(sel) == ext0)) {
                return "refine shift undo failed";
            }
            // Contrast is a deterministic ramp about the 50% point:
            // at +0.5 the gain is 10^0.5 (~3.16), so a written 200
            // polarizes to 255 and a 60 collapses to 0.
            if (!hist.ExecuteDeviceOp(
                    sel, "Refine Edge", [](ph::TiledDevice& d) {
                        d.WriteCoverage(2, 2, 200);
                        d.WriteCoverage(62, 2, 60);
                        ph::RefineEdgeParams cp;
                        cp.contrast = 0.5f;
                        ph::RefineSelectionEdge(d, cp);
                    })) {
                return "refine-contrast op failed";
            }
            if (sel.ReadCoverage(2, 2) != 255 ||
                sel.ReadCoverage(62, 2) != 0) {
                return "refine contrast did not polarize the ramp";
            }
            if (!hist.Undo() || sel.ReadCoverage(2, 2) != 255 ||
                sel.ReadCoverage(62, 2) != 0) {
                return "refine contrast undo failed";
            }
            // All-zero params are a documented bit-exact no-op.
            const auto cov_pre = sel.ReadRegionCoverage(sel.Bounds());
            hist.ExecuteDeviceOp(sel, "Refine Edge",
                                 [](ph::TiledDevice& d) {
                                     ph::RefineSelectionEdge(
                                         d, ph::RefineEdgeParams{});
                                 });
            if (sel.ReadRegionCoverage(sel.Bounds()) != cov_pre) {
                return "zero-param refine changed coverage";
            }
        }
    }

    // 4) Adjustment layer: invert evaluates the composite-of-below;
    //    spec edits ride SetLayerAttributesCommand (undoable).
    {
        ph::Document doc(64, 48);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& base = doc.AddRasterLayer("base");
        ph::FillLayer(doc, base.Id(), Pixel::RGBA(0, 200, 0), &hist);
        ph::LayerNode& adj = doc.AddLayer(
            ph::LayerKind::kAdjustment, "inv");
        adj.SetAdjustment(ph::DefaultAdjustmentSpec("invert"));
        const auto flat = doc.FlattenU32();
        const uint32_t c = flat[10 * 64 + 10];
        if (!NearU8(U32R(c), 255) || !NearU8(U32B(c), 255)) {
            return "invert adjustment produced wrong pixel math";
        }
        // Only content below is adjusted: a red layer ABOVE the
        // adjustment must stay red.
        ph::LayerNode& top = doc.AddRasterLayer("top");
        ph::FillLayer(doc, top.Id(), Pixel::RGBA(255, 0, 0), nullptr);
        const auto flat2 = doc.FlattenU32();
        if (!NearU8(U32R(flat2[10 * 64 + 10]), 255) ||
            !NearU8(U32G(flat2[10 * 64 + 10]), 0)) {
            return "adjustment leaked onto the layer above it";
        }
        doc.DetachLayer(top.Id());
        // Param change through the attributes command is undoable.
        ph::SetLayerAttributesCommand::Attributes a{
            adj.Name(), true, false, 1.0f, "srcOver",
            ph::DefaultAdjustmentSpec("grayscale")};
        if (!hist.Execute(
                std::make_unique<ph::SetLayerAttributesCommand>(
                    adj.Id(), a, "Adjustment Params"))) {
            return "adjustment param command failed";
        }
        if (adj.Adjustment().op != "grayscale") {
            return "adjustment spec not applied";
        }
        if (!hist.Undo() || adj.Adjustment().op != "invert" ||
            !hist.Redo() || adj.Adjustment().op != "grayscale") {
            return "adjustment param undo/redo failed";
        }
        // Registry: the full Skia suite must be present.
        for (const char* op :
             {"brightness_contrast", "hsl", "exposure", "levels",
              "curves", "color_balance", "vibrance", "channel_mixer",
              "opacity", "selective_color", "invert", "grayscale",
              "sepia", "threshold", "posterize"}) {
            if (ph::FindAdjustmentOp(op) == nullptr) {
                return std::string("adjustment op missing: ") + op;
            }
        }
    }

    // 5) MergeDown bakes an adjustment into the lower raster layer.
    {
        ph::Document doc(64, 48);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& base = doc.AddRasterLayer("base");
        ph::FillLayer(doc, base.Id(), Pixel::RGBA(0, 200, 0), &hist);
        ph::LayerNode& adj = doc.AddLayer(
            ph::LayerKind::kAdjustment, "inv");
        adj.SetAdjustment(ph::DefaultAdjustmentSpec("invert"));
        const ph::LayerId adj_id = adj.Id();
        const auto flat_pre = doc.FlattenU32();
        if (!ph::MergeDown(doc, adj_id, &hist)) {
            return "adjustment MergeDown failed";
        }
        if (doc.FindLayer(adj_id) != nullptr) {
            return "MergeDown left the adjustment node";
        }
        const uint32_t c = doc.FlattenU32()[10 * 64 + 10];
        if (!NearU8(U32R(c), 255) || !NearU8(U32B(c), 255)) {
            return "MergeDown did not bake the adjustment";
        }
        if (!hist.Undo() || doc.FindLayer(adj_id) == nullptr ||
            doc.FlattenU32() != flat_pre) {
            return "adjustment MergeDown undo failed";
        }
    }

    // 6) Retouch: clone stamp copies a painted square, undo is
    //    pixel-exact; spot remove fills from the border ring.
    {
        ph::Document doc(64, 48);
        ph::PhotoHistory hist(doc);
        ph::LayerNode& l = doc.AddRasterLayer("l");
        ph::FillLayer(doc, l.Id(), Pixel::RGBA(10, 60, 200), nullptr);
        const auto before =
            l.Device()->ReadRegion(l.Device()->Bounds());
        if (!ph::CloneStampAt(doc, l.Id(), {16, 24}, {48, 24}, 6,
                              &hist)) {
            return "CloneStampAt failed";
        }
        if (!hist.Undo() ||
            l.Device()->ReadRegion(l.Device()->Bounds()) != before) {
            return "clone stamp undo not pixel-exact";
        }
        if (!hist.Redo()) return "clone stamp redo failed";
        if (!ph::SpotRemoveAt(doc, l.Id(), {30, 24}, 5, &hist)) {
            return "SpotRemoveAt failed";
        }
    }

    // 7) .xerphoto v2: mask + adjustment survive the round trip;
    //    the flattened composite is preserved.
    {
        ph::Document doc(64, 48);
        ph::LayerNode& base = doc.AddRasterLayer("base");
        ph::FillLayer(doc, base.Id(), Pixel::RGBA(200, 30, 30),
                      nullptr);
        ph::AttachLayerMask(doc, base.Id(), nullptr);
        if (base.Mask() == nullptr) {
            return "xerphoto: mask attach failed";
        }
        base.Mask()->FillCoverage({0, 0, 32, 48}, 60);
        ph::LayerNode& adj = doc.AddLayer(
            ph::LayerKind::kAdjustment, "Adj");
        adj.SetAdjustment(ph::DefaultAdjustmentSpec("sepia"));
        adj.SetOpacity(0.8f);
        const auto flat_before = doc.FlattenU32();

        const std::string path =
            Utf8Path(SmokeTempDir() / "photo_m4.xerphoto");
        std::string err;
        if (!ph::SaveDocument(doc, path, &err)) {
            return "SaveDocument(v2) failed: " + err;
        }
        auto back = ph::LoadDocument(path, &err);
        if (!back) return "LoadDocument(v2) failed: " + err;
        std::string why;
        if (!TreesEquivalent(doc.Root(), back->Root(), &why)) {
            return ".xerphoto v2 round trip: " + why;
        }
        if (back->FlattenU32() != flat_before) {
            return ".xerphoto v2 changed the composite";
        }
        const ph::LayerNode* loaded =
            back->Root().Children().size() > 1
                ? back->Root().Children().back().get()
                : nullptr;
        if (loaded == nullptr ||
            loaded->Kind() != ph::LayerKind::kAdjustment ||
            loaded->Adjustment().op != "sepia") {
            return ".xerphoto v2 lost the adjustment spec";
        }
    }
    return {};
}
