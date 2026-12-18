// renderer: QualityGovernor (quality.h) - do phan giai dong theo ms/frame, tran nhiet, ap luc bo nho; goi y tier theo GPU.
#include <te/core/cvar.h>
#include <te/renderer/quality.h>
#include <te/rhi/rhi.h>

#include <doctest/doctest.h>

#include <cstdio>

using namespace te;
using namespace te::renderer;
using platform::ThermalStatus;

namespace {
f32 dynScale() { return CVarRegistry::find("r.dynamicScale")->asFloat(); }
i32 cellBudget() { return CVarRegistry::find("r.cellBudget")->asInt(); }
} // namespace

TEST_CASE("renderer: governor - ha scale khi vuot muc tieu, tang lai khi du thap, tran nhiet, bo nho") {
    CVarRegistry::set("r.governor", "1");
    CVarRegistry::set("r.cellBudget", "25");
    QualityGovernor g;
    GovernorConfig cfg;
    cfg.targetMs = 30.0f;
    cfg.settleFrames = 5;
    cfg.upFrames = 10;
    cfg.warmupFrames = 0;
    cfg.memoryBudgetBytes = 100u << 20;
    g.init(cfg);
    CHECK(dynScale() == doctest::Approx(1.0f));

    // 40 ms (GPU) lien tuc -> ha tung buoc 0,08 den san 0,5
    u32 changes = 0;
    for (u32 i = 0; i < 200; ++i) {
        if (g.update(16.0f, 40.0f, 0, ThermalStatus::None)) ++changes;
    }
    CHECK(dynScale() == doctest::Approx(0.5f));
    CHECK(g.stats().downs >= 6);
    CHECK(g.stats().msAvg == doctest::Approx(40.0f).epsilon(0.01));
    CHECK(changes == g.stats().downs);
    // gpuMs 0 -> dung frameMs: 10 ms (< 80 % muc tieu) du upFrames -> tang lai den 1
    for (u32 i = 0; i < 600; ++i) g.update(10.0f, 0.0f, 0, ThermalStatus::None);
    CHECK(dynScale() == doctest::Approx(1.0f));
    CHECK(g.stats().ups >= 10);
    // Nhiet Severe -> tran 0,8 ngay lap tuc; ve None -> tang lai
    g.update(10.0f, 0.0f, 0, ThermalStatus::Severe);
    CHECK(dynScale() == doctest::Approx(0.8f));
    CHECK(g.stats().thermalCap == doctest::Approx(0.8f));
    for (u32 i = 0; i < 100; ++i) g.update(10.0f, 0.0f, 0, ThermalStatus::Severe);
    CHECK(dynScale() == doctest::Approx(0.8f)); // khong vuot tran
    for (u32 i = 0; i < 300; ++i) g.update(10.0f, 0.0f, 0, ThermalStatus::None);
    CHECK(dynScale() == doctest::Approx(1.0f));
    // Bo nho: RSS 150 MB > 100 MB -> r.cellBudget 4 + memoryPressure; ve 50 MB -> tra 25
    CHECK(g.update(10.0f, 0.0f, 150u << 20, ThermalStatus::None));
    CHECK(g.stats().memoryPressure);
    CHECK(cellBudget() == 4);
    g.update(10.0f, 0.0f, 90u << 20, ThermalStatus::None); // 90 % ngan sach: van giu
    CHECK(cellBudget() == 4);
    g.update(10.0f, 0.0f, 50u << 20, ThermalStatus::None);
    CHECK_FALSE(g.stats().memoryPressure);
    CHECK(cellBudget() == 25);
    // Tat governor -> reset ve 1
    for (u32 i = 0; i < 100; ++i) g.update(16.0f, 40.0f, 0, ThermalStatus::None);
    CHECK(dynScale() < 1.0f);
    CVarRegistry::set("r.governor", "0");
    CHECK_FALSE(g.update(16.0f, 40.0f, 0, ThermalStatus::None));
    CHECK(dynScale() == doctest::Approx(1.0f));
    CHECK_FALSE(g.stats().enabled);
    CVarRegistry::set("r.governor", "1");
    CVarRegistry::set("r.dynamicScale", "1");
}

TEST_CASE("renderer: governor - tran nhiet theo trang thai, goi y tier theo ten GPU") {
    CHECK(QualityGovernor::thermalScaleCap(ThermalStatus::Unknown) == doctest::Approx(1.0f));
    CHECK(QualityGovernor::thermalScaleCap(ThermalStatus::Light) == doctest::Approx(1.0f));
    CHECK(QualityGovernor::thermalScaleCap(ThermalStatus::Moderate) == doctest::Approx(0.9f));
    CHECK(QualityGovernor::thermalScaleCap(ThermalStatus::Critical) == doctest::Approx(0.7f));
    CHECK(QualityGovernor::thermalScaleCap(ThermalStatus::Shutdown) == doctest::Approx(0.6f));
    CHECK(isLowTierGpu("Adreno (TM) 610"));
    CHECK(isLowTierGpu("Mali-G52 MC2"));
    CHECK(isLowTierGpu("PowerVR Rogue GE8320"));
    CHECK_FALSE(isLowTierGpu("Adreno (TM) 730"));
    CHECK_FALSE(isLowTierGpu("NVIDIA GeForce RTX 3060"));
    CHECK_FALSE(isLowTierGpu(""));
    rhi::DeviceCaps caps;
    caps.backend = rhi::Backend::Vulkan;
    std::snprintf(caps.gpuName, sizeof(caps.gpuName), "%s", "Adreno (TM) 610");
    CHECK(suggestQualityTier(8ull << 30, caps) == QualityTier::Low); // GPU yeu thang RAM 8 GB
    std::snprintf(caps.gpuName, sizeof(caps.gpuName), "%s", "Adreno (TM) 730");
    CHECK(suggestQualityTier(8ull << 30, caps) == QualityTier::High);
    CHECK(suggestQualityTier(3ull << 30, caps) == QualityTier::Low);
}
