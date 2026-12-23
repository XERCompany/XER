#include "mve_gallery.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <random>
#include <set>

using namespace XER::MVE;
using Clock = std::chrono::steady_clock;
static std::string error;
#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __LINE__ << ": " #expr << " " << error << '\n'; std::exit(1); \
} } while (false)

static void Persistence() {
    const auto path = std::filesystem::temp_directory_path() /
        ("mve-test-" + std::to_string(Clock::now().time_since_epoch().count()) + ".db");
    auto gallery = PhotoGallery::Open(path.string(), "clip-a", 3, &error);
    CHECK(gallery);
    RgbaImage full(128, 128), crop(96, 96);
    std::mt19937 rng(42);
    for (auto& v : full.pixels) v = static_cast<uint8_t>(rng());
    for (int y = 0; y < 96; ++y) std::copy_n(full.Pixel(16, y + 16), 96 * 4, crop.Pixel(0, y));
    GalleryPhoto a{"a", {4, 0, 0}, "КАССА", "cat\ncat", "red", "Москва", 100, DescribePhoto(full)};
    GalleryPhoto b{"b", {0, 0, 3}, "office", "dog", "crop", "Москва", 120, DescribePhoto(crop)};
    GalleryPhoto c{"c", {1, .01f, 0}, "note", "cat", "red", "London", 50000};
    GalleryPhoto batch[] = {a, b, c};
    CHECK(gallery->Upsert(batch, &error));
    CHECK(gallery->Size() == 3 && gallery->Find("a")->embedding[0] == 1);
    CHECK(a.features.center_hash == b.features.hash);
    batch[0].metadata = "bad";
    batch[1].embedding = {0, 0, 0};
    CHECK(!gallery->Upsert(batch, &error));
    CHECK(gallery->Find("a")->metadata == "red");
    gallery.reset();
    CHECK(!PhotoGallery::Open(path.string(), "clip-b", 3, &error));
    CHECK(!PhotoGallery::Open(path.string(), "clip-a", 4, &error));
    gallery = PhotoGallery::Open(path.string(), "clip-a", 3, &error);
    CHECK(gallery && gallery->Size() == 3 && gallery->Find("a")->metadata == "red");
    auto matches = gallery->Duplicates("a");
    CHECK(matches.size() == 2 && matches.front().id == "b" && matches.front().hash_distance == 0);
    CHECK(matches.back().id == "c" && matches.back().cosine > 0.99f);
    GalleryQuery q;
    q.text = "касса";
    auto results = gallery->Search(q, &error);
    CHECK(results.size() == 1 && results.front().id == "a");
    q.text = "red";
    q.embedding = {.9f, 0, 1};
    q.place = "москва";
    q.from = 100;
    q.until = 121;
    q.color = a.features.rgb;
    results = gallery->Search(q, &error);
    CHECK(results.size() == 2 && results.front().id == "a");
    q.object = "DOG";
    results = gallery->Search(q, &error);
    CHECK(results.size() == 1 && results.front().id == "b");
    q.until = 120;
    CHECK(gallery->Search(q, &error).empty());
    q = {};
    q.embedding = {0, 1};
    CHECK(gallery->Search(q, &error).empty() && !error.empty());
    auto albums = gallery->Albums();
    CHECK(albums.size() == 4);
    q.embedding = {1, 0, 0};
    q.limit = 1;
    CHECK(gallery->Search(q, &error).at(0).id == "a");
    CHECK(gallery->Remove("a", &error));
    CHECK(gallery->Search(q, &error).at(0).id == "c");
    b.embedding = {1, 0, 0};
    CHECK(gallery->Upsert({&b, 1}, &error));
    CHECK(gallery->Search(q, &error).at(0).id == "b");
    gallery.reset();
    gallery = PhotoGallery::Open(path.string(), "clip-a", 3, &error);
    CHECK(gallery && !gallery->Find("a") && gallery->Size() == 2 && gallery->Find("b")->embedding[0] == 1);
    gallery.reset();
    CHECK(std::filesystem::remove(path));
}

#ifdef XER_MVE_HAS_HNSW
static void Recall(size_t size) {
    auto gallery = PhotoGallery::Open(":memory:", "generated", 32, &error);
    CHECK(gallery);
    std::mt19937 rng(2026);
    std::normal_distribution<float> normal;
    auto vector = [&] {
        std::vector<float> v(32);
        for (auto& x : v) x = normal(rng);
        return v;
    };
    std::vector<GalleryPhoto> photos;
    for (size_t i = 0; i < size; ++i) photos.push_back({std::to_string(i), vector()});
    CHECK(gallery->Upsert(photos, &error));
    const auto start = Clock::now();
    CHECK(gallery->BuildIndex(&error));
    const auto built = Clock::now();
    double exact_us = 0, ann_us = 0;
    size_t common = 0;
    for (size_t i = 0; i < 50; ++i) {
        GalleryQuery q;
        q.embedding = vector();
        const auto t0 = Clock::now();
        auto ann = gallery->Search(q, &error);
        const auto t1 = Clock::now();
        q.exact = true;
        auto exact = gallery->Search(q, &error);
        const auto t2 = Clock::now();
        ann_us += std::chrono::duration<double, std::micro>(t1 - t0).count();
        exact_us += std::chrono::duration<double, std::micro>(t2 - t1).count();
        CHECK(ann.size() == 10 && exact.size() == 10);
        std::set<std::string> ids;
        for (const auto& hit : exact) ids.insert(hit.id);
        for (const auto& hit : ann) common += ids.contains(hit.id);
    }
    std::cout << "N=" << size << " build=" << std::chrono::duration<double>(built - start).count()
              << "s recall@10=" << common / 500. << " HNSW=" << ann_us / 50
              << "us exact=" << exact_us / 50 << "us\n";
    CHECK(common >= 450);
}
#endif

int main(int argc, char**) {
    Persistence();
#ifdef XER_MVE_HAS_HNSW
    Recall(argc > 1 ? 100000 : 1500);
#endif
}
