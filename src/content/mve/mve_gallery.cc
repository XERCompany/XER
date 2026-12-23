#include "mve_gallery.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>
#include <numeric>
#include <unordered_map>

#ifdef XER_MVE_HAS_GALLERY
#include "mve_clip_tokenizer.h"
#include "sql/storage/sqlite_database.h"
#ifdef XER_MVE_HAS_HNSW
#include <hnswlib/hnswlib.h>
#endif
#endif

namespace XER::MVE {
namespace {

// Separable 32x32 DCT. Skip DC so a global brightness change cancels out.
uint64_t Hash(const RgbaImage& image, bool border, std::array<uint8_t, 3>* color) {
    static const auto basis = [] {
        std::array<std::array<double, 32>, 8> b{};
        for (int k = 0; k < 8; ++k)
            for (int x = 0; x < 32; ++x)
                b[k][x] = std::cos(std::numbers::pi * k * (x + 0.5) / 32);
        return b;
    }();
    double rows[32][8]{};
    unsigned sums[3]{};
    auto sample = [border](int x, int length) {
        const int offset = border ? length / 8 : 0;
        return offset + static_cast<int>((2 * x + 1) * int64_t(length - 2 * offset) / 64);
    };
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const auto p = image.Pixel(sample(x, image.width), sample(y, image.height));
            for (int c = 0; c < 3; ++c) sums[c] += p[c];
            double gray = (77 * p[0] + 150 * p[1] + 29 * p[2]) / 256.0;
            for (int u = 0; u < 8; ++u) rows[y][u] += gray * basis[u][x];
        }
    }
    if (color) for (int c = 0; c < 3; ++c) (*color)[c] = static_cast<uint8_t>(sums[c] / 1024);
    std::array<double, 63> ac{};
    for (int i = 1; i < 64; ++i) {
        for (int y = 0; y < 32; ++y) ac[i - 1] += rows[y][i % 8] * basis[i / 8][y];
        if (std::abs(ac[i - 1]) < 1e-7) ac[i - 1] = 0;
    }
    auto sorted = ac;
    std::nth_element(sorted.begin(), sorted.begin() + 31, sorted.end());
    uint64_t bits = 0;
    for (double value : ac) bits = (bits << 1) | (value > sorted[31]);
    return bits;
}

}  // namespace

PhotoFeatures DescribePhoto(const RgbaImage& image) {
    PhotoFeatures result;
    if (!image.Valid()) return result;
    result.hash = Hash(image, false, &result.rgb);
    result.center_hash = Hash(image, true, nullptr);
    result.valid = true;
    return result;
}

#ifdef XER_MVE_HAS_GALLERY
namespace {
using SQL::Storage::SQLiteDatabase;
using SQL::Storage::SQLiteStatement;
using SQL::Content::Blob;
using SQL::Content::Value;

bool Fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}

bool Normalize(std::vector<float>& v, size_t dimension) {
    if (v.size() != dimension) return false;
    const double norm = std::sqrt(std::inner_product(v.begin(), v.end(), v.begin(), 0.0,
        std::plus<>(), [](double a, double b) { return a * b; }));
    if (!(norm > 0) || !std::isfinite(norm)) return false;
    for (auto& x : v) x = static_cast<float>(x / norm);
    return true;
}

float Cosine(const std::vector<float>& a, const std::vector<float>& b) {
    return std::clamp(std::inner_product(a.begin(), a.end(), b.begin(), 0.f), -1.f, 1.f);
}

int ColorDistance(const std::array<uint8_t, 3>& a, const std::array<uint8_t, 3>& b) {
    int sum = 0;
    for (int i = 0; i < 3; ++i) sum += std::abs(int(a[i]) - b[i]);
    return sum;
}

struct Transaction {
    SQLiteDatabase& db;
    bool pending = false;
    bool Begin(std::string* error) { return pending = db.Execute("BEGIN IMMEDIATE", {}, error); }
    bool Commit(std::string* error) {
        if (!db.Execute("COMMIT", {}, error)) return false;
        pending = false;
        return true;
    }
    ~Transaction() { if (pending) db.Execute("ROLLBACK"); }
};
}  // namespace

struct PhotoGallery::Impl {
    std::unique_ptr<SQLiteDatabase> db;
    size_t dimension = 0;
    std::vector<GalleryPhoto> rows;
    std::unordered_map<std::string, size_t> offsets;
#ifdef XER_MVE_HAS_HNSW
    std::unique_ptr<hnswlib::InnerProductSpace> space;
    std::unique_ptr<hnswlib::HierarchicalNSW<float>> graph;
#endif
    void Invalidate() {
#ifdef XER_MVE_HAS_HNSW
        graph.reset();
#endif
    }
    void Put(GalleryPhoto photo) {
        const auto [it, added] = offsets.emplace(photo.id, rows.size());
        if (added) rows.push_back(std::move(photo));
        else rows[it->second] = std::move(photo);
    }
};

PhotoGallery::PhotoGallery() : impl_(std::make_unique<Impl>()) {}
PhotoGallery::~PhotoGallery() = default;

std::unique_ptr<PhotoGallery> PhotoGallery::Open(const std::string& path, const std::string& checkpoint,
                                                size_t dimension, std::string* error) {
    if (error) error->clear();
    if (path.empty() || path.contains('\0') || checkpoint.empty() || !dimension || dimension > 8192) {
        Fail(error, "expected a database path, checkpoint and dimension 1 to 8192");
        return {};
    }
    std::unique_ptr<PhotoGallery> gallery(new PhotoGallery);
    auto& state = *gallery->impl_;
    state.dimension = dimension;
    state.db = SQLiteDatabase::Open(path, error);
    if (!state.db) return {};
    auto& db = *state.db;
    Transaction tx{db};
    if (!tx.Begin(error) ||
        !db.Execute("CREATE TABLE IF NOT EXISTS mve_space (id INTEGER PRIMARY KEY CHECK(id=1), "
                    "version INTEGER, checkpoint TEXT, dimension INTEGER)", {}, error) ||
        !db.Execute("INSERT OR IGNORE INTO mve_space VALUES(1,1,?,?)", {checkpoint, int64_t(dimension)}, error))
        return {};
    std::vector<SQL::Storage::Row> spaces;
    if (!db.Query("SELECT version,checkpoint,dimension FROM mve_space", {}, spaces, error)) return {};
    if (spaces.size() != 1 || spaces[0].columns != std::vector<Value>{int64_t(1), checkpoint, int64_t(dimension)}) {
        Fail(error, "incompatible gallery schema, checkpoint or embedding dimension");
        return {};
    }
    if (!db.Execute("CREATE TABLE IF NOT EXISTS mve_photos (id TEXT PRIMARY KEY NOT NULL, "
                    "embedding BLOB NOT NULL, ocr TEXT, objects TEXT, metadata TEXT, place TEXT, "
                    "captured INTEGER, hash INTEGER, center_hash INTEGER, rgb BLOB)", {}, error) ||
        !tx.Commit(error)) return {};
    auto read = SQLiteStatement::Prepare(db, "SELECT id,embedding,ocr,objects,metadata,place,captured,"
                                             "hash,center_hash,rgb FROM mve_photos ORDER BY rowid", error);
    if (!read) return {};
    while (read->Step(error)) {
        GalleryPhoto p;
        auto text = [&](int i, std::string& out) {
            auto v = read->ColumnValue(i);
            auto s = std::get_if<std::string>(&v);
            if (s) out = std::move(*s);
            return s != nullptr;
        };
        auto vec = read->ColumnValue(1), at = read->ColumnValue(6), hash = read->ColumnValue(7);
        auto center = read->ColumnValue(8), rgb = read->ColumnValue(9);
        auto bytes = std::get_if<Blob>(&vec), color = std::get_if<Blob>(&rgb);
        if (!text(0, p.id) || p.id.empty() || !text(2, p.ocr) || !text(3, p.objects) ||
            !text(4, p.metadata) || !text(5, p.place) || !bytes || bytes->size() != dimension * sizeof(float) ||
            !std::get_if<int64_t>(&at) || !std::get_if<int64_t>(&hash) || !std::get_if<int64_t>(&center) ||
            !color || (!color->empty() && color->size() != 3)) {
            Fail(error, "malformed gallery record");
            return {};
        }
        p.embedding.resize(dimension);
        std::memcpy(p.embedding.data(), bytes->data(), bytes->size());
        if (!Normalize(p.embedding, dimension)) {
            Fail(error, "invalid stored embedding");
            return {};
        }
        p.captured_at = std::get<int64_t>(at);
        p.features.hash = std::bit_cast<uint64_t>(std::get<int64_t>(hash));
        p.features.center_hash = std::bit_cast<uint64_t>(std::get<int64_t>(center));
        p.features.valid = !color->empty();
        std::copy(color->begin(), color->end(), p.features.rgb.begin());
        state.Put(std::move(p));
    }
    if (!read->IsDone()) return {};
    return gallery;
}

size_t PhotoGallery::Size() const { return impl_->rows.size(); }

const GalleryPhoto* PhotoGallery::Find(const std::string& id) const {
    auto it = impl_->offsets.find(id);
    return it == impl_->offsets.end() ? nullptr : &impl_->rows[it->second];
}

bool PhotoGallery::Upsert(std::span<const GalleryPhoto> photos, std::string* error) {
    if (error) error->clear();
    if (photos.empty()) return true;
    auto& db = *impl_->db;
    Transaction tx{db};
    if (!tx.Begin(error)) return false;
    auto stmt = SQLiteStatement::Prepare(db, "INSERT OR REPLACE INTO mve_photos "
        "(id,embedding,ocr,objects,metadata,place,captured,hash,center_hash,rgb) VALUES(?,?,?,?,?,?,?,?,?,?)", error);
    if (!stmt) return false;
    std::vector<GalleryPhoto> batch(photos.begin(), photos.end());
    for (auto& p : batch) {
        if (p.id.empty() || p.id.size() > 4096 || !Normalize(p.embedding, impl_->dimension))
            return Fail(error, "invalid image id or embedding");
        Blob vec(p.embedding.size() * sizeof(float)), rgb;
        std::memcpy(vec.data(), p.embedding.data(), vec.size());
        if (p.features.valid) rgb.assign(p.features.rgb.begin(), p.features.rgb.end());
        stmt->Reset();
        if (!stmt->BindAll({p.id, vec, p.ocr, p.objects, p.metadata, p.place, p.captured_at,
                            std::bit_cast<int64_t>(p.features.hash), std::bit_cast<int64_t>(p.features.center_hash),
                            rgb}, error) || stmt->Step(error) || !stmt->IsDone()) return false;
    }
    if (!tx.Commit(error)) return false;
    impl_->Invalidate();
    for (auto& p : batch) impl_->Put(std::move(p));
    return true;
}

bool PhotoGallery::IndexImage(ClipSearch& clip, GalleryPhoto photo, const RgbaImage& image,
                              const VisionAnalysis& analysis, std::string* error) {
    photo.embedding = clip.EmbedImage(image, error);
    if (photo.embedding.empty()) return false;
    photo.features = DescribePhoto(image);
    photo.ocr = analysis.ocr.Layout().text;
    for (const auto& box : analysis.objects) {
        if (box.label.empty()) continue;
        if (!photo.objects.empty()) photo.objects += '\n';
        photo.objects += box.label;
    }
    return Upsert({&photo, 1}, error);
}

bool PhotoGallery::Remove(const std::string& id, std::string* error) {
    if (error) error->clear();
    auto it = impl_->offsets.find(id);
    if (it == impl_->offsets.end()) return Fail(error, "unknown image id");
    if (!impl_->db->Execute("DELETE FROM mve_photos WHERE id=?", {id}, error)) return false;
    impl_->Invalidate();
    const size_t i = it->second;
    auto& rows = impl_->rows;
    if (i + 1 != rows.size()) {
        rows[i] = std::move(rows.back());
        impl_->offsets.at(rows[i].id) = i;
    }
    rows.pop_back();
    impl_->offsets.erase(it);
    return true;
}

bool PhotoGallery::BuildIndex(std::string* error) {
    if (error) error->clear();
#ifdef XER_MVE_HAS_HNSW
    if (!Size() || impl_->graph) return true;
    try {
        impl_->space = std::make_unique<hnswlib::InnerProductSpace>(impl_->dimension);
        auto graph = std::make_unique<hnswlib::HierarchicalNSW<float>>(impl_->space.get(), Size(), 16, 120);
        for (size_t i = 0; i < Size(); ++i) graph->addPoint(impl_->rows[i].embedding.data(), i);
        graph->setEf(96);
        impl_->graph = std::move(graph);
        return true;
    } catch (const std::exception& e) {
        return Fail(error, e.what());
    }
#else
    return Fail(error, "HNSW was not built");
#endif
}

std::vector<GalleryHit> PhotoGallery::Search(const GalleryQuery& query, std::string* error) {
    if (error) error->clear();
    if (!query.limit || !Size()) return {};
    auto embedding = query.embedding;
    if (!embedding.empty() && !Normalize(embedding, impl_->dimension)) {
        Fail(error, "invalid query embedding");
        return {};
    }
    const auto text = detail::FoldText(query.text), object = detail::FoldText(query.object);
    const auto place = detail::FoldText(query.place);
    if ((!query.text.empty() && text.empty()) || (!query.object.empty() && object.empty()) ||
        (!query.place.empty() && place.empty()) || (query.from && query.until && *query.from >= *query.until)) {
        Fail(error, "invalid search text or time interval");
        return {};
    }
    const auto limit = std::min(query.limit, Size());
    std::vector<GalleryHit> hits;
    auto better = [](const GalleryHit& a, const GalleryHit& b) {
        return a.score == b.score ? a.id < b.id : a.score > b.score;
    };
    auto visit = [&](const GalleryPhoto& p) {
        if ((query.from || query.until) && !p.captured_at) return;
        if ((query.from && p.captured_at < *query.from) || (query.until && p.captured_at >= *query.until)) return;
        if (!place.empty() && detail::FoldText(p.place) != place) return;
        if (!object.empty() && !detail::FoldText(p.objects).contains(object)) return;
        float sum = 0, weight = 0, cosine = 0;
        if (!embedding.empty()) {
            cosine = Cosine(embedding, p.embedding);
            sum += 2 * (1 + cosine);
            weight += 4;
        }
        if (!text.empty()) {
            const bool in_ocr = detail::FoldText(p.ocr).contains(text);
            const bool in_meta = detail::FoldText(p.metadata).contains(text);
            const bool in_labels = detail::FoldText(p.objects).contains(text);
            if (!in_ocr && !in_meta && !in_labels && embedding.empty()) return;
            sum += in_ocr ? 2.f : in_labels ? 1.75f : in_meta ? 1.5f : 0.f;
            weight += 2;
        }
        if (query.color) {
            if (!p.features.valid) return;
            sum += 1 - ColorDistance(p.features.rgb, *query.color) / 765.f;
            weight += 1;
        }
        const float score = weight ? sum / weight : 1.f;
        if (hits.size() == limit) {
            if (score < hits.front().score || (score == hits.front().score && p.id >= hits.front().id)) return;
            std::pop_heap(hits.begin(), hits.end(), better);
            hits.pop_back();
        }
        hits.push_back({p.id, score, cosine});
        std::push_heap(hits.begin(), hits.end(), better);
    };
#ifdef XER_MVE_HAS_HNSW
    // Hard filters and hybrid signals can promote results outside the ANN shortlist.
    if (!query.exact && !embedding.empty() && !query.from && !query.until && !query.color &&
        text.empty() && place.empty() && object.empty() && limit < Size()) {
        if (!BuildIndex(error)) return {};
        auto candidates = impl_->graph->searchKnn(embedding.data(), limit);
        while (!candidates.empty()) {
            visit(impl_->rows[candidates.top().second]);
            candidates.pop();
        }
    } else
#endif
    {
        for (const auto& p : impl_->rows) visit(p);
    }
    std::sort_heap(hits.begin(), hits.end(), better);
    return hits;
}

std::vector<DuplicateMatch> PhotoGallery::Duplicates(const std::string& id, int max_bits, float min_cosine) const {
    const auto* ref = Find(id);
    std::vector<DuplicateMatch> matches;
    if (!ref || max_bits < 0 || max_bits > 63 || !std::isfinite(min_cosine)) return matches;
    for (const auto& p : impl_->rows) {
        if (p.id == id) continue;
        const auto& a = ref->features;
        const auto& b = p.features;
        int bits = 64;
        if (a.valid && b.valid && ColorDistance(a.rgb, b.rgb) <= 100) {
            bits = std::min({std::popcount(a.hash ^ b.hash), std::popcount(a.hash ^ b.center_hash),
                             std::popcount(a.center_hash ^ b.hash)});
        }
        const float cosine = Cosine(ref->embedding, p.embedding);
        if (bits <= max_bits || cosine >= min_cosine) matches.push_back({p.id, bits, cosine});
    }
    std::sort(matches.begin(), matches.end(), [](const DuplicateMatch& a, const DuplicateMatch& b) {
        if (a.hash_distance != b.hash_distance) return a.hash_distance < b.hash_distance;
        return a.cosine == b.cosine ? a.id < b.id : a.cosine > b.cosine;
    });
    return matches;
}

std::vector<PhotoAlbum> PhotoGallery::Albums(int64_t gap, float min_cosine) {
    std::map<std::string, std::vector<std::string>> groups;
    std::vector<const GalleryPhoto*> ordered;
    for (const auto& p : impl_->rows) {
        if (!p.place.empty()) groups["place/" + p.place].push_back(p.id);
        if (p.captured_at > 0) ordered.push_back(&p);
        for (size_t i = 0; i < p.objects.size();) {
            auto end = p.objects.find('\n', i);
            auto label = p.objects.substr(i, end - i);
            if (!label.empty()) {
                auto& ids = groups["object/" + label];
                if (ids.empty() || ids.back() != p.id) ids.push_back(p.id);
            }
            if (end == std::string::npos) break;
            i = end + 1;
        }
    }
    std::sort(ordered.begin(), ordered.end(), [](auto a, auto b) { return a->captured_at < b->captured_at; });
    int64_t last = 0, start = 0;
    for (const auto* p : ordered) {
        if (!last || p->captured_at - last > gap) start = p->captured_at;
        groups["event/" + std::to_string(start)].push_back(p->id);
        last = p->captured_at;
    }
    std::vector<size_t> parent(Size());
    std::iota(parent.begin(), parent.end(), size_t(0));
    auto root = [&](size_t n) {
        while (parent[n] != n) n = parent[n] = parent[parent[n]];
        return n;
    };
    for (size_t i = 0; i < Size(); ++i) {
        GalleryQuery q;
        q.embedding = impl_->rows[i].embedding;
        for (const auto& hit : Search(q)) {
            if (hit.cosine >= min_cosine) parent[root(i)] = root(impl_->offsets.at(hit.id));
        }
    }
    for (size_t i = 0; i < Size(); ++i)
        groups["visual/" + impl_->rows[root(i)].id].push_back(impl_->rows[i].id);
    std::vector<PhotoAlbum> albums;
    for (auto& [name, ids] : groups) {
        if (ids.size() < 2) continue;
        std::sort(ids.begin(), ids.end());
        albums.push_back({name, std::move(ids)});
    }
    return albums;
}
#endif

}  // namespace XER::MVE
