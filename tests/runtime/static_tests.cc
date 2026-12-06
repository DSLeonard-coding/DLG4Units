// DLG4Unit unit tests, D.S. Leonard, 2026, MIT
#include <gtest/gtest.h>
#include <type_traits>
#include <utility>
#include "DLG4/DLG4Units.hh"
using namespace DLG4::Units;

// One line per check; failures show up as failed tests, not build errors.
#define STATIC_CHECK(name, ...)                         \
TEST(StaticChecks, name) {                          \
constexpr bool ok = (__VA_ARGS__);              \
EXPECT_TRUE(ok) << #__VA_ARGS__;                \
}

template<class A, class B, class = void> struct can_add : std::false_type {};
template<class A, class B>
struct can_add<A, B, std::void_t<decltype(std::declval<A>() + std::declval<B>())>> : std::true_type {};

template<class A, class B, class = void> struct can_mul : std::false_type {};
template<class A, class B>
struct can_mul<A, B, std::void_t<decltype(std::declval<A>() * std::declval<B>())>> : std::true_type {};

template<class P> using Plain = std::remove_reference_t<P>;

STATIC_CHECK(NoLengthPlusMass,   !can_add<Length, Mass>::value)
STATIC_CHECK(NoLengthPlusDouble, !can_add<Length, double>::value)
STATIC_CHECK(LengthPlusLength,    can_add<Length, Length>::value)
STATIC_CHECK(NoLengthTimesLength,!can_mul<Length, Length>::value)
STATIC_CHECK(DoubleTimesLength,   can_mul<double, Length>::value)
STATIC_CHECK(NoImplicitFromDouble, !std::is_convertible_v<double, Length>)
STATIC_CHECK(NoPublicCtorFromDouble, !std::is_constructible_v<Length, double>)
STATIC_CHECK(NativeProxyNotCopyable,
    !std::is_copy_constructible_v<Plain<decltype(std::declval<Length&>().Native)>>)
STATIC_CHECK(Vec3NativeProxyNotCopyable,
    !std::is_copy_constructible_v<Plain<decltype(std::declval<Length3Vec&>().Native)>>)
STATIC_CHECK(MassOverVolumeIsDensity,
    std::is_same_v<decltype(std::declval<Mass>() / std::declval<Volume>()), Density>)
STATIC_CHECK(ConstInUnitsNotAssignable,
    !std::is_assignable_v<decltype(std::declval<const Length&>().InUnits(Length::mm)), double>)


template<class A, class B, class = void> struct can_lt : std::false_type {};
template<class A, class B>
struct can_lt<A, B, std::void_t<decltype(std::declval<A>() < std::declval<B>())>> : std::true_type {};

template<class A, class = void> struct can_neg : std::false_type {};
template<class A>
struct can_neg<A, std::void_t<decltype(-std::declval<A>())>> : std::true_type {};

template<class A, class B, class = void> struct can_div : std::false_type {};
template<class A, class B>
struct can_div<A, B, std::void_t<decltype(std::declval<A>() / std::declval<B>())>> : std::true_type {};

STATIC_CHECK(LengthComparable,     can_lt<Length, Length>::value)
STATIC_CHECK(LengthNegatable,      can_neg<Length>::value)
STATIC_CHECK(LengthRatioIsScalar,  can_div<Length, Length>::value)
STATIC_CHECK(NoLengthLessThanMass, !can_lt<Length, Mass>::value)   // should already pass


template<class P> using Plain = std::remove_reference_t<P>;   // skip if already defined

STATIC_CHECK(DefaultProxyNotCopyable,
    !std::is_copy_constructible_v<Plain<decltype(std::declval<Length&>().InDefaultUnits)>>)
STATIC_CHECK(DefaultProxyNotMovable,
    !std::is_move_constructible_v<Plain<decltype(std::declval<Length&>().InDefaultUnits)>>)
STATIC_CHECK(EvaluatorNotCopyable,
    !std::is_copy_constructible_v<Plain<decltype(std::declval<Length&>().InUnits(Length::mm))>>)
STATIC_CHECK(EvaluatorNotMovable,
    !std::is_move_constructible_v<Plain<decltype(std::declval<Length&>().InUnits(Length::mm))>>)
STATIC_CHECK(ConstEvaluatorNotMovable,
    !std::is_move_constructible_v<Plain<decltype(std::declval<const Length&>().InUnits(Length::mm))>>)
STATIC_CHECK(NoDoublePlusLength, !can_add<double, Length>::value)