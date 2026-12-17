#include <doctest/doctest.h>
#include <te/core/math/all.h>

using namespace te;

TEST_CASE("vec: basic") {
    const float3 a{1, 2, 3}, b{4, 5, 6};
    CHECK(dot(a, b) == doctest::Approx(32.0f));
    CHECK(cross(float3::unitX(), float3::unitY()) == float3::unitZ());
    CHECK(length(normalize(b)) == doctest::Approx(1.0f));
    CHECK(approxEqual(lerp(a, b, 0.5f), float3{2.5f, 3.5f, 4.5f}));
}

TEST_CASE("quat: rotate & matrix consistency") {
    const quat q = quat::fromAxisAngle(float3::unitY(), kHalfPi);
    const float3 v = rotate(q, float3::unitX());
    CHECK(approxEqual(v, float3{0, 0, -1}, 1e-5f));
    const float4x4 m = float4x4::rotation(q);
    CHECK(approxEqual(transformVector(m, float3::unitX()), v, 1e-5f));
    const quat qi = q * inverse(q);
    CHECK(approxEqual(qi.w, 1.0f, 1e-5f));
    const quat s = slerp(quat::identity(), q, 0.5f);
    CHECK(approxEqual(rotate(s, float3::unitX()), normalize(float3{1, 0, -1}), 1e-4f));
}

TEST_CASE("float4x4: trs, inverse, mul") {
    const float3 t{1, 2, 3};
    const quat r = quat::fromEulerYXZ(0.3f, 1.1f, -0.4f);
    const float3 s{2, 0.5f, 3}; // non-uniform
    const float4x4 m = float4x4::trs(t, r, s);
    const float4x4 inv = inverse(m);
    CHECK(approxEqual(m * inv, float4x4::identity(), 1e-4f));
    CHECK(approxEqual(inverseAffine(m), inv, 1e-4f));
    const float3 p{0.7f, -1.2f, 4.0f};
    CHECK(approxEqual(transformPoint(inv, transformPoint(m, p)), p, 1e-4f));
}

TEST_CASE("float3x4: khop float4x4, inverse, normal matrix") {
    const float3 t{-3, 1, 2};
    const quat r = quat::fromAxisAngle(normalize(float3{1, 1, 0}), 0.8f);
    const float3 s{1, 2, 4};
    const float4x4 m4 = float4x4::trs(t, r, s);
    const float3x4 m3 = float3x4::trs(t, r, s);
    const float3 p{1, 2, 3};
    CHECK(approxEqual(transformPoint(m3, p), transformPoint(m4, p), 1e-4f));
    CHECK(approxEqual(m3.toFloat4x4(), m4, 1e-5f));
    const float3x4 inv = inverse(m3);
    CHECK(approxEqual(transformPoint(inv, transformPoint(m3, p)), p, 1e-4f));
    // a*b khop float4x4
    const float3x4 b = float3x4::trs(float3{1, 0, 0}, quat::fromAxisAngle(float3::unitZ(), 0.3f), float3(1.0f));
    CHECK(approxEqual((m3 * b).toFloat4x4(), m4 * b.toFloat4x4(), 1e-4f));
    // normal matrix: phap tuyen cua mat phang vuong goc voi tiep tuyen da bien doi
    const float3 n = normalize(float3{0, 1, 0});
    const float3 tangent = float3{1, 0, 0};
    const float3 nt = normalize(transformVector(normalMatrix(m3), n));
    const float3 tt = transformVector(m3, tangent);
    CHECK(te::abs(dot(nt, tt)) < 1e-4f);
}

TEST_CASE("perspective: depth mapping [0,1] & reverse-Z") {
    const float4x4 p = float4x4::perspective(radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    CHECK(projectPoint(p, float3{0, 0, -0.1f}).z == doctest::Approx(0.0f).epsilon(1e-4));
    CHECK(projectPoint(p, float3{0, 0, -100.0f}).z == doctest::Approx(1.0f).epsilon(1e-4));
    const float4x4 rz = float4x4::perspectiveReverseZInfinite(radians(60.0f), 1.0f, 0.1f);
    CHECK(projectPoint(rz, float3{0, 0, -0.1f}).z == doctest::Approx(1.0f).epsilon(1e-4));
    CHECK(projectPoint(rz, float3{0, 0, -10000.0f}).z == doctest::Approx(0.0f).epsilon(1e-3));
}

TEST_CASE("AABB: expand, transform") {
    AABB b;
    CHECK_FALSE(b.isValid());
    b.expand(float3{-1, -1, -1});
    b.expand(float3{1, 1, 1});
    CHECK(b.isValid());
    CHECK(b.center() == float3::zero());
    const float3x4 m = float3x4::trs(float3{10, 0, 0}, quat::fromAxisAngle(float3::unitY(), kPi / 4.0f), float3(1.0f));
    const AABB tb = transform(m, b);
    CHECK(tb.center().x == doctest::Approx(10.0f));
    CHECK(tb.extents().x == doctest::Approx(te::sqrt(2.0f)).epsilon(1e-4));
    CHECK(tb.extents().y == doctest::Approx(1.0f));
}
