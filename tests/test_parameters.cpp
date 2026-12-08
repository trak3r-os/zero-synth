#include "core/parameter.h"
#include "test_framework.h"
#include <cmath>
#include <limits>

using namespace zero;

ZERO_TEST(Parameters, DefineAndNormalize) {
    ParameterSet ps;
    ps.define({1, "CUTOFF", ParameterType::Continuous, 20.0f, 18000.0f, 1000.0f, "Hz"});
    ZERO_CHECK(ps.has(1));
    ZERO_CHECK(!ps.has(2));
    ZERO_CHECK_NEAR(ps.getReal(1), 1000.0f, 0.5f);
    ps.setNormalized(1, 0.5f);
    ZERO_CHECK_NEAR(ps.getReal(1), 20.0f + 0.5f * (18000.0f - 20.0f), 1.0f);
}

ZERO_TEST(Parameters, Clamp) {
    ParameterSet ps;
    ps.define({1, "VOL", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    ps.setNormalized(1, 5.0f);
    ZERO_CHECK_NEAR(ps.getNormalized(1), 1.0f, 1e-6f);
    ps.setNormalized(1, -3.0f);
    ZERO_CHECK_NEAR(ps.getNormalized(1), 0.0f, 1e-6f);
}

ZERO_TEST(Parameters, EnumeratedMapping) {
    ParameterSet ps;
    ps.define({2, "WAVE", ParameterType::Enumerated, 0.0f, 3.0f, 0.0f, "", {"SIN", "TRI", "SAW", "SQ"}});
    ps.setNormalized(2, 1.0f);
    ZERO_CHECK_NEAR(ps.getReal(2), 3.0f, 1e-6f);
    ps.setNormalized(2, 0.0f);
    ZERO_CHECK_NEAR(ps.getReal(2), 0.0f, 1e-6f);
    ps.setReal(2, 2.0f);
    ZERO_CHECK_NEAR(ps.getNormalized(2), 2.0f / 3.0f, 1e-6f);
}

ZERO_TEST(Parameters, ResetAll) {
    ParameterSet ps;
    ps.define({1, "A", ParameterType::Continuous, 0.0f, 10.0f, 2.0f, ""});
    ps.define({2, "B", ParameterType::Continuous, 0.0f, 10.0f, 8.0f, ""});
    ps.setNormalized(1, 1.0f);
    ps.setNormalized(2, 0.0f);
    ps.resetAll();
    ZERO_CHECK_NEAR(ps.getReal(1), 2.0f, 1e-4f);
    ZERO_CHECK_NEAR(ps.getReal(2), 8.0f, 1e-4f);
}

ZERO_TEST(Parameters, NanIsIgnoredAndInfiniteIsClamped) {
    // std::clamp passes NaN through; a NaN reaching an engine smoother or filter
    // coefficient poisons it until the next reset. NaN must keep the old value.
    ParameterSet ps;
    ps.define({1, "X", ParameterType::Continuous, 0.0f, 10.0f, 5.0f, ""});
    ps.setNormalized(1, 0.25f);
    ps.setNormalized(1, std::numeric_limits<float>::quiet_NaN());
    ZERO_CHECK_NEAR(ps.getNormalized(1), 0.25f, 1e-6f);
    ps.setNormalized(1, std::numeric_limits<float>::infinity());
    ZERO_CHECK_NEAR(ps.getNormalized(1), 1.0f, 1e-6f);
    ps.setNormalized(1, -std::numeric_limits<float>::infinity());
    ZERO_CHECK_NEAR(ps.getNormalized(1), 0.0f, 1e-6f);
    ps.setReal(1, std::numeric_limits<float>::quiet_NaN());
    ZERO_CHECK(std::isfinite(ps.getReal(1)));
    ZERO_CHECK(std::isfinite(mapNormalizedToReal(*ps.descriptor(1), std::numeric_limits<float>::quiet_NaN())));
}
