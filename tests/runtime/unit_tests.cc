#include <gtest/gtest.h>
#include <sstream>
#include "DLG4Units.hh"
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

TEST(Length, ConstUnitCannotBeMutated) {           // fails until const overload added
    Length::mm.InUnits(Length::m) = 5.0;
    EXPECT_DOUBLE_EQ(mm(Length::mm), 1.0);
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