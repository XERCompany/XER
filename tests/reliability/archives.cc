#include "tz/tz.h"
#include "cef/cef_ext_scheme.h"
#include "packaging/pe_imports.h"
#include "check.h"
#include <filesystem>
#include <fstream>
#include <iterator>

int main() {
    using namespace XER::Tz;
    using namespace XER::Cef;
    using namespace XER::Packaging;
    using Bytes = std::vector<std::uint8_t>;
    const std::string path = "reliability-fixture.tz";
    std::string error;
    CHECK(TzNormalizeName("./ui\\./panel//index.html") == "ui/panel/index.html");
    for (auto name : {"", ".", "/abs", "\\abs", "./C:/x", "../x", "a/\nb"})
        CHECK(!TzIsSafeName(name) && TzNormalizeName(name).empty());
    CHECK(!TzWrite({{"path/a", {1}}, {"path\\a", {2}}}, path, &error));
    const std::string member = "ui/desktop shell.html";
    const Bytes payload{0, 42, 0};
    CHECK(TzWrite({{member, payload}}, path, &error));
    CHECK(TzVerify(path, {member}).ok && !TzVerify(path, {"missing"}).ok);
    auto archive = TzArchive::Open(path, &error);
    CHECK(archive && archive->Has(member));
    ExtSchemeRegister("test", std::move(archive));
    Bytes data;
    auto registered = ExtSchemeLookup("test");
    CHECK(registered && registered->Read(member, &data) && data == payload);
    ExtSchemeUnregister("test");
    CHECK(!ExtSchemeLookup("test") && registered->Has(member));

    std::ifstream in(path, std::ios::binary);
    Bytes blob(std::istreambuf_iterator<char>(in), {});
    in.close();
    const auto save = [&](const Bytes& bytes) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        out.close();
        return out.good();
    };
    for (std::size_t n = 0; n < blob.size(); ++n)
        CHECK(!TzArchive::FromMemory(Bytes(blob.begin(), blob.begin() + n), &error));
    // First character of the generated manifest's numeric field.
    blob.at(24 + payload.size()) = 'z';
    CHECK(save(blob) && !TzVerify(path).ok);

    PeImportInfo imports;
    imports.imports.push_back("stale");
    Bytes pe(64 + 24 + 112);
    pe[0] = 'M';
    pe[1] = 'Z';
    pe[60] = 64;
    pe[64] = 'P';
    pe[65] = 'E';
    pe[84] = 96;
    pe[88] = 11;
    pe[89] = 2;
    CHECK(save(pe) && !ReadPeImports(path, &imports, &error));
    CHECK(imports.imports.empty() && !error.empty());
    pe[84] = 112;
    CHECK(save(pe) && ReadPeImports(path, &imports, &error) && error.empty());
    std::filesystem::remove(path);
}
