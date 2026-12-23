#include "mve_engine.h"
#include "mve_cctv.h"
#include "mve_clip_tokenizer.h"
#include "mve_sentencepiece.h"
#include "mve_wordpiece.h"
#include "mve_grounding.h"
#include "mve_gallery.h"

#include <array>
#include <cmath>
#include <limits>
#include <iostream>
#include <string_view>

using namespace XER::MVE;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "MVE ONNX test failed at " << __LINE__ << ": " #expr << " " << error << '\n'; \
    return 1; \
} } while (false)

static int TestModeration() {
    std::string error;
    VisionEngine engine({InferenceProvider::Cpu});
    RgbaImage image(8, 8);
    CHECK(!engine.CheckNsfw(image).allowed && !engine.CheckNsfw(image).error.empty());
    CHECK(engine.LoadNsfwFilter("allow.onnx", &error));
    CHECK(engine.Providers().nsfw.selected == "CPU");
    CHECK(!engine.LoadNsfwFilter("bad_logits.onnx", &error) && !error.empty());
    CHECK(!engine.LoadNsfwFilter("nan_logits.onnx", &error) && !error.empty());
    const auto safe = engine.CheckNsfw(image);
    CHECK(safe.allowed && safe.error.empty() && std::abs(safe.score - 0.119203f) < 1e-5f);
    CHECK(!engine.CheckNsfw(image, 0.1f).allowed);
    CHECK(!engine.CheckNsfw({}, 0.2f).error.empty());
    CHECK(!engine.CheckNsfw(image, std::numeric_limits<float>::quiet_NaN()).error.empty());
    CHECK(engine.LoadNsfwFilter("tie.onnx", &error));
    CHECK(!engine.CheckNsfw(image).allowed && engine.CheckNsfw(image, 0.6f).allowed);

    CctvOptions options;
    options.inference.provider = InferenceProvider::Cpu;
    options.nsfw_path = "missing.onnx";
    CHECK(!CctvStream::Open(options, &error) && !error.empty());
    options.nsfw_path = "block.onnx";
    options.detector_path = "objects.onnx";
    auto stream = CctvStream::Open(options, &error);
    CHECK(stream && stream->Submit(image));
    stream->Stop();
    auto snapshot = stream->Snapshot();
    CHECK(snapshot.blocked == 1 && snapshot.failures == 0 && snapshot.latest);
    CHECK(!snapshot.latest->image.Valid() && snapshot.latest->objects.empty());
    CHECK(snapshot.latest->moderation && snapshot.latest->moderation->score == 1);
    options.nsfw_path = "allow.onnx";
    stream = CctvStream::Open(options, &error);
    CHECK(stream && stream->Providers().nsfw.selected == "CPU" && stream->Submit(RgbaImage(240, 120)));
    stream->Stop();
    snapshot = stream->Snapshot();
    CHECK(snapshot.latest && snapshot.latest->image.Valid() && snapshot.latest->moderation->allowed);
    CHECK(!snapshot.latest->objects.empty() && snapshot.latest->objects.front().track_id != 0);
    return 0;
}

static int TestClip() {
    std::string error;
    detail::ClipTokenizer tokenizer;
    CHECK(!tokenizer.Load("clip.json", "bad.txt", &error) && !error.empty());
    CHECK(tokenizer.Load("clip.json", "merges.txt", &error));
    CHECK(tokenizer.Encode("  DOG \tCat!12", 7, &error) ==
          std::vector<int64_t>({516, 513, 515, 289, 305, 306, 517}));
    CHECK(tokenizer.Encode("dog's", 5, &error) == std::vector<int64_t>({516, 513, 39, 371, 517}));
    CHECK(tokenizer.Encode("\xd0\xaf", 4, &error) == std::vector<int64_t>({516, 209, 399, 517}));
    CHECK(tokenizer.Encode("dog cat", 3, &error).empty() && !error.empty());
    CHECK(tokenizer.Encode(std::string(513, 'a'), 77, &error).empty() && !error.empty());
    CHECK(tokenizer.Encode("\xed\xa0\x80", 77, &error).empty() && !error.empty());
    CHECK(tokenizer.Encode("\xf0\x90", 77, &error).empty() && !error.empty());

    VisionEngine engine({InferenceProvider::Cpu});
    ClipModelFiles files{"vision.onnx", "masked.onnx", "clip.json", "merges.txt"};
    auto search = engine.OpenClipSearch(files, &error);
    CHECK(search && error.empty());
    CHECK(search->TextProvider().selected == "CPU" && search->VisionProvider().selected == "CPU");
    CHECK(search->SearchText("dog", 1, &error).empty() && error.empty());
    CHECK(search->EmbedText("cat dog", &error) == std::vector<float>({0.6f, 0.8f, 0}));
    CHECK(search->EmbedText("unknown", &error).empty() && !error.empty());
    CHECK(search->EmbedText("fox", &error).empty() && !error.empty());  // zero vector
    CHECK(search->EmbedText(" \t ", &error).empty() && !error.empty());

    RgbaImage red(2, 2), green(2, 2), wide(6, 2);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 6; ++x) {
            wide.Pixel(x, y)[x == 2 || x == 3 ? 0 : 1] = 255;
            if (x < 2) {
                red.Pixel(x, y)[0] = 255;
                green.Pixel(x, y)[1] = 255;
            }
        }
    }
    CHECK(search->EmbedImage(wide, &error) == search->EmbedImage(red, &error));
    const RgbaImage photos[] = {wide, green, red};
    auto serial = search->EmbedImages(photos, 2, &error);
    CHECK(serial.size() == 3 && serial.front() == serial.back() && serial[0] != serial[1]);
    auto batched = ClipSearch::Open({"batch.onnx", "masked.onnx", "clip.json", "merges.txt"},
                                   {InferenceProvider::Cpu, 0, true, true}, &error);
    CHECK(batched && batched->EmbedImages(photos, 2, &error) == serial);
    CHECK(batched->EmbedImages(photos, 0, &error).empty() && !error.empty());
#ifdef XER_MVE_HAS_GALLERY
    auto gallery = PhotoGallery::Open(":memory:", "fixture", 3, &error);
    CHECK(gallery && gallery->IndexImage(*batched, {"dog"}, wide, {}, &error));
    CHECK(gallery->IndexImage(*batched, {"cat"}, green, {}, &error));
    GalleryQuery query;
    query.embedding = batched->EmbedText("dog", &error);
    query.limit = 1;
    const auto found = gallery->Search(query, &error);
    CHECK(found.size() == 1 && found.front().id == "dog");
#endif
    CHECK(!search->IndexImage("", red, &error) && !error.empty());
    CHECK(search->IndexImage("first", wide, &error));
    CHECK(search->IndexImage("second", green, &error));
    CHECK(!search->IndexImage("first", {}, &error) && !error.empty());
    auto hits = search->SearchText("DOG", 10, &error);
    CHECK(hits.size() == 2 && hits[0].name == "first" && hits[0].similarity > hits[1].similarity);
    hits = search->SearchImage(green, 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "second" && hits[0].similarity > 0.999f);
    CHECK(search->SearchText("dog", 0, &error).empty() && error.empty());
    CHECK(search->SearchText("fox", 2, &error).empty() && !error.empty());

    const std::vector<std::string> labels{"Dog", "Cat"};
    CHECK(search->SetLabels(labels, &error));
    CHECK(!search->SetLabels(std::vector<std::string>{"Cat", "Cat"}, &error) && !error.empty());
    CHECK(!search->SetLabels(std::vector<std::string>{"Cat", "fox"}, &error) && !error.empty());
    hits = search->ClassifyIndexed("first", 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "Dog" && error.empty());
    CHECK(search->IndexImage("first", green, &error) && search->ImageCount() == 2);
    hits = search->SearchIndexed("second", 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "first" && hits[0].similarity > 0.999f);
    hits = search->SearchIndexed("first", std::numeric_limits<size_t>::max(), &error);
    CHECK(hits.size() == 1 && hits[0].name == "second");
    hits = search->ClassifyIndexed("first", 2, &error);
    CHECK(hits.size() == 2 && hits[0].name == "Cat");
    CHECK(search->RemoveImage("first") && !search->RemoveImage("first"));
    CHECK(search->SearchIndexed("second", 1, &error).empty() && error.empty());
    CHECK(search->SearchIndexed("first", 1, &error).empty() && !error.empty());
    CHECK(search->ClassifyIndexed("first", 1, &error).empty() && !error.empty());
    hits = search->ClassifyIndexed("second", 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "Cat");
    search->ClearImages();
    CHECK(search->ImageCount() == 0);
    hits = search->Classify(red, 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "Dog");
    CHECK(search->SetLabels({}, &error) && search->Classify(red, 1, &error).empty() && error.empty());

    files.text = "unmasked.onnx";
    search = engine.OpenClipSearch(files, &error);
    CHECK(search && search->SetLabels(labels, &error));
    hits = search->Classify(green, 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "Cat");
    files.vision = "wrong_width.onnx";
    search = engine.OpenClipSearch(files, &error);
    CHECK(search && search->IndexImage("a", green, &error));
    CHECK(search->SearchText("dog", 1, &error).empty() && !error.empty());
    files.text = "decoder.onnx";
    CHECK(!engine.OpenClipSearch(files, &error) && !error.empty());
    return 0;
}


static int TestWordPiece() {
    std::string error;
    detail::WordPieceTokenizer wp;
    CHECK(!wp.Load("missing.txt", &error) && !error.empty());
    CHECK(wp.Load("wordpiece.txt", &error) && error.empty());
    CHECK(wp.pad_id() == 0 && wp.cls_id() == 2 && wp.sep_id() == 3);
    // Uncased folding covers ASCII and Cyrillic capitals in the shared path.
    CHECK(wp.Encode("red car", 8, &error) == std::vector<int64_t>({2, 4, 5, 3}));
    CHECK(wp.Encode("Red CAR", 8, &error) == std::vector<int64_t>({2, 4, 5, 3}));
    // Greedy longest-match-first continues a word with a "##" piece.
    CHECK(wp.Encode("playing", 8, &error) == std::vector<int64_t>({2, 9, 10, 3}));
    // A word without a full cover collapses into one [UNK].
    CHECK(wp.Encode("xerox", 8, &error) == std::vector<int64_t>({2, 1, 3}));
    CHECK(wp.Encode("red xerox car", 8, &error) == std::vector<int64_t>({2, 4, 1, 5, 3}));
    // Phrase spans split at the separator, which tokenizes outside the spans.
    std::vector<std::pair<size_t, size_t>> spans;
    auto ids = wp.EncodePhrases("red car. blue cat", '.', spans, 12, &error);
    CHECK(ids == std::vector<int64_t>({4, 5, 11, 6, 7}));
    CHECK(spans.size() == 2 && spans[0].first == 0 && spans[0].second == 2 &&
          spans[1].first == 3 && spans[1].second == 5);
    CHECK(wp.Encode("red car", 3, &error).empty() && !error.empty());
    CHECK(wp.Encode("", 8, &error).empty() && !error.empty());
    return 0;
}

static int TestMultilingualClip() {
    std::string error;
    detail::SentencePieceTokenizer sp;
    CHECK(!sp.Load("unigram.model", &error) && !error.empty());  // only BPE is supported
    CHECK(!sp.Load("corrupt.model", &error) && !error.empty());
    CHECK(!sp.Load("missing.model", &error) && !error.empty());
    CHECK(sp.Load("sp.model", &error) && error.empty());
    CHECK(sp.pad_id() == 1);
    // The Russian word merges into one piece, the Latin one into two tokens.
    CHECK(sp.Encode("кошка", 16, &error) == std::vector<int64_t>({0, 19, 2}));
    CHECK(sp.Encode("cat", 16, &error) == std::vector<int64_t>({0, 4, 21, 2}));
    CHECK(sp.Encode("кошка cat", 16, &error) == std::vector<int64_t>({0, 19, 4, 21, 2}));
    // Case is preserved: uppercase Cyrillic is absent and groups into one <unk>.
    CHECK(sp.Encode("КОШКА", 16, &error) == std::vector<int64_t>({0, 4, 3, 2}));
    // Unknown punctuation follows the merged word as a single <unk>.
    CHECK(sp.Encode("кошка!", 16, &error) == std::vector<int64_t>({0, 19, 3, 2}));
    // Extra whitespace collapses away; fullwidth Latin folds to ASCII.
    CHECK(sp.Encode("  кошка   cat  ", 16, &error) == std::vector<int64_t>({0, 19, 4, 21, 2}));
    CHECK(sp.Encode("ｃａｔ", 16, &error) == std::vector<int64_t>({0, 4, 21, 2}));
    // A whitespace-only prompt is the whitespace piece alone.
    CHECK(sp.Encode("   ", 16, &error) == std::vector<int64_t>({0, 4, 2}));
    CHECK(sp.Encode("кошка cat", 5, &error).size() == 5);
    CHECK(sp.Encode("кошка cat", 4, &error).empty() && !error.empty());
    CHECK(sp.Encode("", 16, &error).empty() && !error.empty());
    CHECK(sp.Encode("\xed\xa0\x80", 16, &error).empty() && !error.empty());

    VisionEngine engine({InferenceProvider::Cpu});
    auto search = engine.OpenClipSearch({"vision.onnx", "sp_text.onnx", "sp.model", ""}, &error);
    CHECK(search && error.empty());
    CHECK(search->EmbedText("кошка", &error) == std::vector<float>({1, 0, 0}));
    CHECK(search->EmbedText("cat", &error) == std::vector<float>({0, 1, 0}));
    const auto both = search->EmbedText("cat dog", &error);
    CHECK(both.size() == 3 && both[0] == 0 && std::abs(both[1] - 0.624695f) < 1e-4f &&
          std::abs(both[2] - 0.780869f) < 1e-4f);

    // End to end: the red channel aligns with the Russian piece row.
    RgbaImage red(2, 2), green(2, 2);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            red.Pixel(x, y)[0] = 255;
            green.Pixel(x, y)[1] = 255;
        }
    }
    CHECK(search->IndexImage("red-id", red, &error));
    CHECK(search->IndexImage("green-id", green, &error));
    // Channel normalization keeps cross-modal cosines below one even for a
    // perfect toy alignment, so compare the ranking against the other photo.
    auto hits = search->SearchText("кошка", 2, &error);
    CHECK(hits.size() == 2 && hits[0].name == "red-id" && hits[0].similarity > hits[1].similarity);
    hits = search->SearchText("cat", 2, &error);
    CHECK(hits.size() == 2 && hits[0].name == "green-id" && hits[0].similarity > hits[1].similarity);
    const std::vector<std::string> labels{"кошка", "cat"};
    CHECK(search->SetLabels(labels, &error));
    hits = search->Classify(red, 1, &error);
    CHECK(hits.size() == 1 && hits[0].name == "кошка");
    return 0;
}

static int TestGrounding() {
    std::string error;
    auto dino = GroundingDino::Open({"gdino.onnx", "wordpiece.txt"}, {InferenceProvider::Cpu}, &error);
    CHECK(dino && error.empty());
    CHECK(dino->Providers().selected == "CPU");
    RgbaImage image(8, 8);
    auto objects = dino->Detect(image, "cat", 0.25f, 100, &error);
    CHECK(error.empty() && objects.size() == 1);
    CHECK(objects[0].phrase == "cat" && objects[0].score > 0.9f);
    // cx 0.5 cy 0.5 w 0.4 h 0.4 on 8x8 maps to [2.4, 2.4, 5.6, 5.6].
    CHECK(std::abs(objects[0].x0 - 2.4f) < 0.01f && std::abs(objects[0].x1 - 5.6f) < 0.01f);
    objects = dino->Detect(image, "cat. dog", 0.25f, 100, &error);
    CHECK(objects.size() == 2);
    bool cat = false, dog = false;
    for (const auto& object : objects) {
        cat = cat || object.phrase == "cat";
        dog = dog || object.phrase == "dog";
    }
    CHECK(cat && dog);
    objects = dino->Detect(image, "car", 0.25f, 100, &error);
    CHECK(objects.empty() && error.empty());
    CHECK(dino->Detect(image, "cat", 1.0f, 100, &error).empty() && error.empty());
    CHECK(dino->Detect({}, "cat", 0.25f, 100, &error).empty() && !error.empty());
    CHECK(dino->Detect(image, "", 0.25f, 100, &error).empty() && !error.empty());
    CHECK(!GroundingDino::Open({"relu.onnx", "wordpiece.txt"}, {InferenceProvider::Cpu}, &error) && !error.empty());
    return 0;
}

int main(int argc, char** argv) {
    if (TestModeration() || TestClip() || TestMultilingualClip() || TestWordPiece() || TestGrounding()) return 1;
    std::string error;
    XER::AI::Onnx::Session session;
    const std::array<float, 12> values = {-1, 2, 3, -4};
    const XER::AI::Onnx::Input input{"", {1, 3, 2, 2}, values.data()};
    std::vector<XER::AI::Onnx::TensorView> out;
    for (auto model : {"half.onnx", "int8.onnx"}) {
        CHECK(session.LoadWithOptions(model, {InferenceProvider::Cpu, 0, true, true}, &error));
        for (int i = 0; i < 3; ++i) {
            CHECK(session.Run({input}, &out, &error));
            CHECK(out.size() == 1 && out[0].data[1] == 2);
            CHECK(out[0].data[0] == (std::string_view(model) == "half.onnx" ? 0 : -1));
        }
    }
    for (const auto ep : {InferenceProvider::Cpu, InferenceProvider::Auto,
                          InferenceProvider::Cuda, InferenceProvider::DirectML}) {
        CHECK(session.LoadWithOptions("relu.onnx", {ep}, &error));
        CHECK(error.empty() && session.IsLoaded());
        CHECK(session.Run({input}, &out, &error));
        CHECK(out.size() == 1 && out[0].ElementCount() == 12 && out[0].data[0] == 0 && out[0].data[1] == 2);
        const auto report = session.Providers();
        CHECK(!report.selected.empty());
        if (ep == InferenceProvider::Cpu) CHECK(report.selected == "CPU" && report.failures.empty());
        if (ep != InferenceProvider::Cpu && report.selected == "CPU") CHECK(!report.failures.empty());
        std::cout << "ORT primary provider " << report.selected << '\n';
        for (const auto& failure : report.failures) std::cout << "  " << failure << '\n';
    }
    for (const auto ep : {InferenceProvider::Cuda, InferenceProvider::DirectML}) {
        CHECK(!session.LoadWithOptions("relu.onnx", {ep, 999999, false}, &error));
        CHECK(!session.IsLoaded() && !error.empty() && session.Providers().selected.empty());
        CHECK(session.Providers().failures.size() == 1);
    }
    CHECK(!session.LoadWithOptions("relu.onnx", {InferenceProvider::Auto, -1}, &error));
    CHECK(!error.empty());
    CHECK(session.Load("relu.onnx", "onnxruntime", &error));
    CHECK(session.Run({input}, &out, &error) && error.empty());

    // An explicitly requested CI device must run this graph without CPU fallback.
    if (argc > 1) {
        const std::string_view name(argv[1]);
        CHECK(name == "CUDA" || name == "DirectML");
        const auto ep = name == "CUDA" ? InferenceProvider::Cuda : InferenceProvider::DirectML;
        CHECK(session.LoadWithOptions("relu.onnx", {ep, 0, false, true}, &error));
        CHECK(session.Providers().selected == name && session.Providers().failures.empty());
        CHECK(session.Run({input}, &out, &error));
        CHECK(out[0].data[0] == 0 && out[0].data[1] == 2);
    }

    VisionEngine engine({InferenceProvider::Cpu});
    CHECK(engine.LoadObjectDetector("objects.onnx", &error));
    CHECK(engine.LoadOcr("det.onnx", "rec.onnx", "dictionary.txt", &error));
    CHECK(engine.Providers().objects.selected == "CPU");
    CHECK(engine.Providers().text_detector.selected == "CPU");
    CHECK(engine.Providers().text_recognizer.selected == "CPU");
    CHECK(!engine.LoadOcr("det.onnx", "missing.onnx", "dictionary.txt", &error));
    const RgbaImage image(240, 120);
    auto photo = engine.AnalyzePhoto(image);
    error = photo.ocr.error + " lines=" + std::to_string(photo.ocr.lines.size());
    CHECK(photo.objects_enabled && photo.objects.size() == 1);
    CHECK(photo.ocr_enabled && photo.ocr.error.empty() && photo.ocr.lines.size() == 1);
    CHECK(photo.ocr.lines[0].text == "\xd0\xaf A");
    CHECK(photo.ocr.lines[0].confidence == 1.0f);
    CHECK(engine.LoadOcr("irregular.onnx", "rec.onnx", "dictionary.txt", &error));
    auto read = engine.ReadText(image);
    CHECK(read.error.empty() && read.lines.size() == 1);
    CHECK(read.Layout().text == photo.ocr.lines[0].text);
    CHECK(read.lines[0].corners[2][1] - read.lines[0].corners[0][1] > 70);
    CHECK(photo.objects[0].track_id == 0);
    auto first = engine.ProcessFrame(image);
    auto second = engine.ProcessFrame(image);
    CHECK(first.objects.size() == 1 && second.objects.size() == 1);
    CHECK(first.objects[0].track_id && first.objects[0].track_id == second.objects[0].track_id);
    CHECK(second.objects[0].track_hits == 2);
    LiveOptions live;
    live.track_objects = false;
    auto disabled = engine.ProcessFrame(image, live);
    CHECK(disabled.objects.size() == 1 && disabled.objects[0].track_id == 0);
    auto restarted = engine.ProcessFrame(image);
    CHECK(restarted.objects.size() == 1 && restarted.objects[0].track_hits == 1);

    CHECK(engine.LoadObjectDetector("end_to_end.onnx", &error));
    auto detections = engine.DetectObjects(image, &error);
    CHECK(error.empty() && detections.size() == 1 && detections[0].label == "dog");
    CHECK(std::abs(detections[0].x0 - 60) < 0.001f && std::abs(detections[0].y0 - 7.5f) < 0.001f);
    CHECK(engine.LoadObjectDetector("no_objects.onnx", &error));
    CHECK(engine.DetectObjects(image, &error).empty() && error.empty());
    CHECK(session.LoadWithOptions("no_objects.onnx", {InferenceProvider::Cpu}, &error));
    const std::array<float, 3 * 32 * 32> blank{};
    CHECK(session.Run({{"", {1, 3, 32, 32}, blank.data()}}, &out, &error));
    CHECK(out.size() == 1 && out[0].ElementCount() == 0 && !out[0].data);

    RgbaImage texture(9, 7);
    for (size_t i = 0; i < texture.pixels.size(); ++i) texture.pixels[i] = static_cast<uint8_t>(i);
    auto model = engine.OpenImageModel("tile.onnx", {}, &error);
    CHECK(model && model->Providers().selected == "CPU");
    CHECK(model->Enhance(texture, &error, 6, 1).pixels == texture.pixels && error.empty());
    CHECK(!model->Enhance(texture, &error, 6, 3).Valid() && !error.empty());
    CHECK(!model->Enhance({}, &error).Valid());
    ImageModelOptions opts;
    opts.output = "missing";
    CHECK(!engine.OpenImageModel("tile.onnx", opts, &error) && !error.empty());
    opts.output = "Y";
    opts.stddev[1] = 0;
    CHECK(!engine.OpenImageModel("tile.onnx", opts, &error));
    opts.stddev[1] = 2;
    model = engine.OpenImageModel("tile.onnx", opts, &error);
    CHECK(model);
    auto normalized = model->Enhance(texture, &error, 6, 1);
    CHECK(normalized.Valid() && normalized.Pixel(1, 0)[1] == 3);
    model = engine.OpenImageModel("double.onnx", {}, &error);
    CHECK(model);
    auto upscaled = model->Enhance(texture, &error, 2, 0);
    CHECK(upscaled.width == 18 && upscaled.height == 14 && upscaled.Valid());
    CHECK(upscaled.Pixel(17, 13)[0] == 255 && upscaled.Pixel(17, 13)[2] == 0);
    CHECK(upscaled.Pixel(17, 13)[3] == texture.Pixel(8, 6)[3]);

    model = engine.OpenImageModel("seg.onnx", {}, &error);
    CHECK(model);
    CHECK(!model->Matte(image, &error).Valid() && !error.empty());
    auto classes = model->Segment(image, &error);
    CHECK(classes.Valid() && classes.width == 240 && classes.height == 120);
    CHECK(classes.At(119, 0) == 0 && classes.At(120, 119) == 1);
    CHECK(!model->Depth(image, &error).Valid() && !error.empty());
    model = engine.OpenImageModel("depth.onnx", {}, &error);
    CHECK(model);
    const auto matte = model->Matte(image, &error);
    CHECK(matte.Valid() && error.empty() && matte.width == 240 && matte.height == 120);
    CHECK(matte.At(0, 0) == 64 && matte.At(239, 119) == 191);
    CHECK(matte.At(120, 1) >= 126 && matte.At(120, 1) <= 129);
    auto depth = model->Depth(texture, &error);
    CHECK(depth.Valid() && depth.width == 2 && depth.height == 1 && depth.At(1, 0) == 0.75f);
    auto mask = model->Segment(image, &error);
    CHECK(mask.Valid() && mask.At(119, 0) == 0 && mask.At(120, 0) == 255);
    CHECK(model->Embed(image, &error).empty() && !error.empty());

    model = engine.OpenImageModel("vector.onnx", {}, &error);
    CHECK(model);
    auto query = model->Embed(image, &error);
    CHECK(query.size() == 3 && query[0] == 0.6f && query[1] == 0.8f);
    std::vector<std::vector<float>> gallery{{0, 0, 0}, {1}, {0, 1, 0}, {3, 4, 0},
                                            {std::numeric_limits<float>::infinity(), 0, 0}, {0, -1, 0}};
    auto matches = SearchImages(query, gallery, 2);
    CHECK(matches.size() == 2 && matches[0].index == 3 && matches[1].index == 2);
    CHECK(std::abs(matches[0].similarity - 1.f) < 1e-6f && matches[1].similarity == 0.8f);
    CHECK(SearchImages(query, gallery).size() == 3 && SearchImages({}, gallery).empty());

    // The dynamic input uses the configured tile dimensions in place of
    // the tile_size argument. A 3-pixel margin is too large for a 6x8 tile.
    ImageModelOptions dynamic;
    dynamic.dynamic_width = 6;
    dynamic.dynamic_height = 8;
    model = engine.OpenImageModel("dynamic.onnx", dynamic, &error);
    CHECK(model && !model->Enhance(texture, &error, 32, 3).Valid() && !error.empty());
    CHECK(model->Enhance(texture, &error, 32, 1).pixels == texture.pixels);
    dynamic.dynamic_height = 4097;
    CHECK(!engine.OpenImageModel("dynamic.onnx", dynamic, &error) && !error.empty());

    // Request a non-first output, then all outputs on the same session.
    CHECK(session.LoadWithOptions("decoder.onnx", {InferenceProvider::Cpu}, &error));
    const int64_t token = 0;
    const float features[6]{};
    const std::vector<XER::AI::Onnx::Input> prefix = {
        {"input_ids", {1, 1}, nullptr, &token}, {"encoder_hidden_states", {1, 2, 3}, features}};
    XER::AI::Onnx::TensorView logits;
    CHECK(session.RunOutput(prefix, "logits", &logits, &error));
    CHECK(logits.name == "logits" && logits.ElementCount() == 5 && logits.data[1] == 1);
    CHECK(!session.RunOutput(prefix, "missing", &logits, &error));
    CHECK(!error.empty() && !logits.data);
    CHECK(session.RunOutput(prefix, "cache", &logits, &error) && error.empty());
    CHECK(logits.name == "cache" && logits.ElementCount() == 6);
    CHECK(session.Run(prefix, &out, &error));
    CHECK(out.size() == 2 && out[0].name == "cache" && out[1].name == "logits");

    CHECK(!engine.DescribeImage(image).error.empty());
    CHECK(engine.LoadCaptioner("encoder.onnx", "decoder.onnx", "vocab.json", &error));
    CHECK(engine.Providers().caption_encoder.selected == "CPU");
    CHECK(engine.Providers().caption_decoder.selected == "CPU");
    auto caption = engine.DescribeImage(image);
    CHECK(caption.error.empty() && caption.text == "a dog \xd0\xaf");
    CHECK(!caption.truncated && caption.token_count == 4);
    auto fragment = engine.DescribeImage(image, 3);
    CHECK(fragment.truncated && fragment.token_count == 3 && fragment.text == "a dog ");
    CHECK(!engine.DescribeImage({}, 8).error.empty());
    CHECK(!engine.DescribeImage(image, 0).error.empty());
    CHECK(!engine.DescribeImage(image, 65).error.empty());
    CHECK(!engine.LoadCaptioner("encoder.onnx", "decoder.onnx", "duplicate.json", &error));
    CHECK(!engine.LoadCaptioner("encoder.onnx", "relu.onnx", "vocab.json", &error));
    CHECK(!engine.LoadCaptioner("relu.onnx", "decoder.onnx", "vocab.json", &error));
    CHECK(engine.DescribeImage(image).text == caption.text);
    CHECK(engine.LoadCaptioner("encoder.onnx", "decoder.onnx", "short.json", &error));
    CHECK(!engine.DescribeImage(image).error.empty());
    return 0;
}
