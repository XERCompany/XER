#include "ecosystem/ecosystem_manifest_args.h"
#include "error_handler/err_log_filter.h"
#include "flowscript/flow_script_env.h"
#include "sql/modern/query_builder.h"
#include "ui/motion/motion.h"
#include "watch/watch_change_detector.h"
#include "platform/xer_hypecore.h"
#include "runtime_safety/safe_memory_guard.h"
#include "check.h"
#include <algorithm>
#include <limits>
#include <thread>

int main() {
    CHECK(EcoSystemManifestArgs::Split(" one\t\"\" ' a ' x\" y\" ") ==
          std::vector<std::string>{"one", "", " a ", "x y"});
    XER::FlowScriptEnvData env;
    env.env["key"] = "original";
    XER::FlowScriptEnv copy(&env);
    env.env.clear();
    CHECK(copy.data().env.at("key") == "original" && XER::FlowScriptEnv(nullptr).data().env.empty());

    using XER::SQL::Modern::QueryBuilder;
    std::string error;
    CHECK(!QueryBuilder::InsertInto("t").Set("x", 1.0).Limit(1).Build(&error));
    CHECK(!error.empty());
    auto query = QueryBuilder::Select("t").Where("x", "=", {}).Where("y", "!=", {}).Build(&error);
    CHECK(query && error.empty() && query->parameters.size() == 2);
    CHECK(query->text == "SELECT * FROM \"t\" WHERE \"x\" IS ? AND \"y\" IS NOT ?");

    XER::RuntimeSafety::MemoryGuardSnapshot limits;
    limits.warn_limit_mib = limits.hard_limit_mib = 128;
    CHECK(!ValidateMemoryGuardSnapshot(limits, &error) && !error.empty());
    limits.warn_limit_mib = 64;
    CHECK(ValidateMemoryGuardSnapshot(limits, &error) && error.empty());
    limits.check_interval_ms = 0;
    CHECK(!ValidateMemoryGuardSnapshot(limits, nullptr));

    using Watch = WatchChangeDetector;
    const auto before = Watch::BuildMap({{"a", 1, 2}});
    const auto after = Watch::BuildMap({{"a", 1, 2}, {"a", 1, 3}});
    CHECK(Watch::HasChanges(before, after, &error) && error == "modified file: a");
    CHECK(!Watch::HasChanges(after, after, &error) && error.empty());
    CHECK(Watch::HasChanges(after, {}, &error) && error == "deleted file: a");

    using namespace XER::UI::Motion;
    Spring spring;
    spring.target = 10;
    spring.Update(std::numeric_limits<float>::quiet_NaN());
    CHECK(spring.pos == 0 && !spring.Update(std::numeric_limits<float>::max()));
    CHECK(spring.pos == 10);
    Tween tween;
    tween.t = 0.5f;
    tween.Update(-1.0f);
    tween.Update(std::numeric_limits<float>::infinity());
    CHECK(tween.t == 0.5f);

    using namespace XER::ErrorHandler;
    auto& filter = LogFilter::Instance();
    DiagnosticData event;
    event.level = "warn";
    event.component = "core";
    std::thread writer([&] {
        for (int i = 0; i < 1000; ++i) {
            filter.Reset();
            filter.AllowComponent("core");
        }
    });
    for (int i = 0; i < 1000; ++i) (void)filter.ShouldPass(event);
    writer.join();
    CHECK(filter.ShouldPass(event));
    filter.DenyComponent("core");
    CHECK(!filter.ShouldPass(event));
    filter.Reset();

    CHECK(!xer::hypecore::AllocPages(0) && !xer::hypecore::AllocPages(17));
    auto* page = static_cast<unsigned char*>(xer::hypecore::AllocPages(1));
    CHECK(page && std::all_of(page, page + 4096, [](auto v) { return v == 0; }));
    CHECK(xer::hypecore::FreePages(page, 1) == 1);
}
