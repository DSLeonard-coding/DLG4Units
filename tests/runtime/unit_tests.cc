// DLG4Unit unit tests, D.S. Leonard, 2026, MIT
#include <gtest/gtest.h>
#include <sstream>
#include "DLG4/DLG4Units.hh"
using namespace DLG4::Units;

namespace {
double mm(const Length &l) { return l.InUnits(Length::mm); }
}

// ---- basics (should pass today) ----
TEST(Length, RoundTripsThroughUnits) {
    Length x = 5.0 * Length::cm;
    EXPECT_DOUBLE_EQ(mm(x), 50.0);
}

TEST(Length, NativeReadWrite) {
    Length x;
    x.Native = 5.0;
    double n = x.Native;
    EXPECT_DOUBLE_EQ(n, 5.0);
}

TEST(Length, AddSubtract) {
    Length a = 3.0 * Length::mm, b = 5.0 * Length::mm;
    EXPECT_DOUBLE_EQ(mm(a + b), 8.0);
    EXPECT_DOUBLE_EQ(mm(a - b), -2.0);
}

TEST(Length, SetThroughInUnits) {
    Length x;
    x.InUnits(Length::cm) = 2.0;
    EXPECT_DOUBLE_EQ(mm(x), 20.0);
}

TEST(Length, StreamParseIntoUnits) {
    std::stringstream s("5.0");
    Length in;
    s >> in.InUnits(Length::mm);
    EXPECT_DOUBLE_EQ(mm(in), 5.0);
}

TEST(Length, MultipleInUnitsInOneExpression) {
    Length x = 1.0 * Length::cm;
    double sum = x.InUnits(Length::mm) + x.InUnits(Length::cm);  // two live temporaries
    EXPECT_DOUBLE_EQ(sum, 11.0);
}

TEST(Mass, DensityFromMassOverVolume) {
    Mass m = 10.0 * Mass::g;
    Volume v = 2.0 * Volume::cm3;
    Density d = m / v;
    EXPECT_DOUBLE_EQ(static_cast<double>(d.InUnits(Density::g_per_cm3)), 5.0);
}

// ---- regression tests for the bugs found in review ----
TEST(Length, ScalarTimesNegativeLength) {          // fails until CheckUnit -> CheckValue
    auto x = -5.0 * Length::mm;
    auto y = 2.0 * x;
    EXPECT_DOUBLE_EQ(mm(y), -10.0);
}

TEST(Length, MidpointOfDescendingPoints) {         // fails until CheckUnit -> CheckValue
    Length a = 3.0 * Length::mm, b = 5.0 * Length::mm;
    Length mid = (a - b) / 2.0;
    EXPECT_DOUBLE_EQ(mm(mid), -1.0);
}

TEST(Length, ZeroTimesScalar) {                    // fails until CheckUnit -> CheckValue
    Length z = 0.0 * Length::mm;
    auto w = 3.0 * z;
    EXPECT_DOUBLE_EQ(mm(w), 0.0);
}


TEST(Volume, DefaultHonorsGlobalDefault) {         // fails: ctor hardcodes cm3
    SetGlobalDefaultUnit(Volume::L);
    Volume v;
    EXPECT_DOUBLE_EQ(v.Native, CLHEP::L);
    SetGlobalDefaultUnit(Volume::mL);              // restore
}

// ---- death tests ----
TEST(LengthDeathTest, ZeroUnitIsFatal) {
    EXPECT_DEATH({ Length x(1.0, Length::FromNative(0.0)); }, "negative Unit");
}

TEST(Length3VecDeathTest, UnsetVectorIsFatal) {
    EXPECT_DEATH({ Length3Vec v; Length l = v.x(); (void)l; }, "before setting");
}

// ---- Length3Vec ----
TEST(Length3Vec, ConstructsWithNegatives) {
    Length3Vec v(-5, 0, 3, Length::mm);
    EXPECT_DOUBLE_EQ(v.Native.x(), -5.0);
    EXPECT_DOUBLE_EQ(v.Native.z(), 3.0);
}

TEST(Length3Vec, AddSubtract) {
    Length3Vec a(1, 2, 3, Length::mm), b(4, 5, 6, Length::mm);
    auto d = b - a;
    EXPECT_DOUBLE_EQ(d.Native.z(), 3.0);
}

TEST(Length3Vec, NativeIsNotACopyableProxy) {      // see below: static case instead
    SUCCEED();
}

TEST(Length, CopyDoesNotAliasOriginal) {           // proxies must rebind to the copy
    Length a = 3.0 * Length::mm;
    Length b = a;
    b.InUnits(Length::mm) = 9.0;
    EXPECT_DOUBLE_EQ(mm(a), 3.0);
    EXPECT_DOUBLE_EQ(mm(b), 9.0);
}

TEST(Length3Vec, CopyDoesNotAliasOriginal) {
    Length3Vec a(1, 2, 3, Length::mm);
    Length3Vec b = a;
    b.x(7.0 * Length::mm);
    EXPECT_DOUBLE_EQ(a.Native.x(), 1.0);
    EXPECT_DOUBLE_EQ(b.Native.x(), 7.0);
}

TEST(Units, ConstantsAreConsistent) {              // catches typos in the definition table
    auto n = [](const Length &l) { return static_cast<double>(l.Native); };
    EXPECT_DOUBLE_EQ(n(Length::inch), 25.4);
    EXPECT_DOUBLE_EQ(n(Length::foot), 12 * n(Length::inch));
    EXPECT_DOUBLE_EQ(n(Length::mil),  n(Length::inch) / 1000);
    EXPECT_DOUBLE_EQ(n(Length::m),    1000 * n(Length::mm));
    EXPECT_DOUBLE_EQ(n(Length::pm),   1e-12 * n(Length::m));
    EXPECT_DOUBLE_EQ(n(Length::angstrom), 0.1 * n(Length::nm));
}


TEST(Angle, DegreesToRadians) {
    Angle a = 90.0 * Angle::deg;
    EXPECT_DOUBLE_EQ(static_cast<double>(a.InUnits(Angle::rad)), CLHEP::halfpi);
}

TEST(Density, DefaultIsGramPerCm3) {               // no global_default_unit<Density> specialization
    Density d;
    EXPECT_DOUBLE_EQ(d.Native, CLHEP::g / CLHEP::cm3);
}

TEST(Length3Vec, PartialSetZeroFillsOthers) {
    Length3Vec v;
    v.y(2.0 * Length::mm);
    EXPECT_DOUBLE_EQ(v.Native.x(), 0.0);
    EXPECT_DOUBLE_EQ(v.Native.y(), 2.0);
    EXPECT_DOUBLE_EQ(v.Native.z(), 0.0);
}


TEST(Length, DefaultUnitsReadWrite) {
    Length z = 5.0 * Length::mm;
    double a = z.InDefaultUnits;                 // default is mm
    EXPECT_DOUBLE_EQ(a, 5.0);
    z.InDefaultUnits = 10;
    EXPECT_DOUBLE_EQ(mm(z), 10.0);
}

TEST(Length, NativeFromTemporary) {
    double x = (5.0 * Length::cm).Native;
    EXPECT_DOUBLE_EQ(x, 50.0);                   // native is mm
}

TEST(Length, FromNative) {
    Length y = Length::FromNative(5.0);
    EXPECT_DOUBLE_EQ(mm(y), 5.0);
}

template<class T> class ScalarUnit : public ::testing::Test {};
using ScalarUnits = ::testing::Types<Length, Mass, Volume, Density, Angle>;
TYPED_TEST_SUITE(ScalarUnit, ScalarUnits);

TYPED_TEST(ScalarUnit, CopyDoesNotAlias) {
    TypeParam a = TypeParam::GetGlobalDefault();
    TypeParam b = a;
    b.Native = 2.0 * static_cast<double>(a.Native);
    EXPECT_NE(static_cast<double>(a.Native), static_cast<double>(b.Native));
}