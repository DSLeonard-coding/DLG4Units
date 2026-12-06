// DLG4Units.hh
// Created by D.S. Leonard on 5/10/26.  MIT License
//
#ifndef DLG4MODUSIM_DLG4UNITS_HH
#define DLG4MODUSIM_DLG4UNITS_HH
#include "G4Types.hh"
#include "G4ExceptionSeverity.hh" // For FatalException, JustWarning, etc.
#include "globals.hh"             // For G4Exception and G4double
#include <CLHEP/Units/SystemOfUnits.h>
#include <G4ThreeVector.hh>
#include <G4Transform3D.hh>
#include <optional>
//#include <VolumeBuilderConfigs.hh>


/**
 * @file DLG4Units.hh
 * @brief Type-safe units for VolumeBuilders, Geant4 and friends.
 *
 * Quantities (Length, Mass, Volume, Density, Angle, Length3Vec) can't be built
 * from, or silently converted to, a bare double. The only ways in and out are
 * through a named unit, so mixing up mm and cm, or adding a Length to a Mass,
 * is a compile error rather than a geometry that is quietly wrong.
 *
 * @code
 * using namespace DLG4::Units;
 *
 * Length r = 2.5 * Length::cm;               // make one from a unit
 * double mm_value = r.InUnits(Length::mm);   // read it back in any unit (25.0)
 * r.InUnits(Length::inch) = 1.0;             // or assign in any unit
 *
 * Length bad = 5.0;                          // won't compile
 * auto also_bad = r + 3.0 * Mass::g;         // won't compile
 * @endcode
 *
 * Internally every value is stored in the Geant4/CLHEP system of units
 * (mm, g, radian, ...), which is what `Native` exposes.
 *
 * Main repo and documentation moved to https://www.github.com/DSLeonard-coding/DLG4Units
 * and possibly https://dsleonard-coding.github.io:DLG4Units  */

/**
 * @defgroup Units Type-safe units
 * @brief Dimensioned quantities and the operators that connect them.
 */

// TODO, doxygen all this.


/**
 * @brief Everything in the type-safe units library lives here.
 * @ingroup Units
 */
namespace DLG4::Units {
    template<typename T, class NativeType>
    class UnitBase;
    struct UnitTag;
    class Length;
    class Mass;
    class Volume;
    class Density;
    class Angle;
    class Length3Vec;
    template<typename Dimension>
    using Unit = UnitBase<Dimension, G4double>;

    /// @copydoc DLG4::Units::Length3Vec
    using Length3Vec = Length3Vec;
    class ThreeVecDimensioner;

    /**
     * @brief The unit that `InDefaultUnits` and default-constructed objects use,
     *        stored in native (CLHEP) value.
     *
     * One per quantity type. Defaults are mm, g, mL, rad and g/cm3. Change them
     * with SetGlobalDefaultUnit().
     */
    template<typename T>
    inline G4double global_default_unit = 1.0;


    /**
     * @brief Choose the default unit for a quantity type, e.g.
     *        `SetGlobalDefaultUnit(Length::cm)`.
     *
     * This is a plain global. It isn't thread safe, so set it once at startup
     * before anything else is running.
     * @ingroup Units
     */
    template<typename T>
    inline void SetGlobalDefaultUnit(T unit) {
        static_assert(std::is_base_of_v<DLG4::Units::UnitTag, T>,
                "\n\n ERROR: SetGlobalDefaultUnit only accepts DLG4Unit types! \n"
                " You tried to pass a type that does not inherit from UnitTag.\n");
        DLG4::Units::global_default_unit<T> = unit.Native;
    }

    // Set the default value for the global default unit.
    //  (The default for the default for the default).
    template<>
    inline G4double global_default_unit<Units::Length> = CLHEP::mm;
    template<>
    inline G4double global_default_unit<Units::Mass> = CLHEP::g;
    template<>
    inline G4double global_default_unit<Units::Volume> = CLHEP::mL;
    template<>
    inline G4double global_default_unit<Units::Length3Vec> = CLHEP::mm;
    template<>
    inline G4double global_default_unit<Units::Angle> = CLHEP::radian;
    template<>
    inline G4double global_default_unit<Units::Density> = CLHEP::g / CLHEP::cm3;

    /**
     * Effectively a property setter for units
     */
    template<typename U, typename V>
    class UnitProperties_ {
    protected:
    };

    /// Empty marker base. Lets the operators ask "is this one of ours?" via SFINAE.
    struct UnitTag {
    };

    /**
     * @brief CRTP base shared by every quantity type.
     * @ingroup Units
     *
     * Holds the value (in native units, or nothing if it hasn't been set yet)
     * and the three public accessors that make up the API:
     *
     *  - `InUnits(unit)`: read or assign in an explicit unit.
     *  - `InDefaultUnits`: read or assign in the global default unit.
     *  - `Native`: read or assign the raw internal value, no conversion.
     *
     * Each accessor is a small proxy object rather than a plain function, which
     * is what lets the same spelling work for both reading and writing:
     * @code
     * double x = len.InUnits(Length::cm);
     * len.InUnits(Length::cm) = 12.0;
     * std::cin >> len.InUnits(Length::cm);
     * @endcode
     * The proxies deliberately can't be copied, so `auto p = len.InUnits(...)`
     * is a compile error instead of a dangling reference.
     *
     * Using a value before it has been set is a fatal G4Exception.
     *
     * @tparam T           The derived quantity (CRTP).
     * @tparam NativeType  What it stores: G4double for scalars, G4ThreeVector for vectors.
     */
    template<class T, typename NativeType>
    class UnitBase : public UnitTag {
        using Derived = T;

    protected:
        // Raw access to the Native value through a public.
        //  We could convert it to a proxy if needed later.
        std::optional<NativeType> NativeValue_;

        // Transient temporary calculation handler
        struct Evaluator {
            UnitBase &parent;
            G4double scale;

            // Explicit constructor required for emplace / standard initialization
            Evaluator(UnitBase &p, G4double s)
                : parent(p), scale(s) {
            }

            Evaluator(const Evaluator &) = delete;
            Evaluator(Evaluator &&) = delete;
            Evaluator &operator=(const Evaluator &) = delete;
            Evaluator &operator=(Evaluator &&) = delete;

            // Assignment operator
            // Evaluator is always a temporary rvalue proxy returned by operator(),
            // but assignment passes through to the permanent parent.
            // This allows to block auto x =    because x is an l-value, and we don't
            // define l-value assignment!
            void operator=(NativeType val) && { parent.NativeValue_ = val * scale; }
            // conversion operator
            operator NativeType() const {
                parent.CheckValue_("Evaluator");
                return *(parent.NativeValue_) / scale;
            }

            friend std::istream &operator>>(std::istream &is, Evaluator &&ev) {
                NativeType temp_val;
                if (is >> temp_val) {
                    // Use existing rvalue assignment mechanism to update the parent
                    std::move(ev) = temp_val;
                }
                return is;
            }
        };

        // Read-only twin of Evaluator: reads only, no operator=, no operator>>.
        // Used when the owning object (or unit constant) is const.
        struct ConstEvaluator {
            const UnitBase &parent;
            G4double scale;

            ConstEvaluator(const UnitBase &p, G4double s) : parent(p), scale(s) {}
            ConstEvaluator(const ConstEvaluator &) = delete;
            ConstEvaluator(ConstEvaluator &&) = delete;
            ConstEvaluator &operator=(const ConstEvaluator &) = delete;
            ConstEvaluator &operator=(ConstEvaluator &&) = delete;

            operator NativeType() const {
                parent.CheckValue_("ConstEvaluator");
                return *(parent.NativeValue_) / scale;
            }
        };

        template<typename X>
        struct ScalableProxy {
            // A callable proxy, returns a temporary Evaluator that handles both get and set
            UnitBase &parent;

            ScalableProxy(UnitBase &p) : parent(p) { }

            // delete copy and move ctor to protect the proxy.
            ScalableProxy(const ScalableProxy &) = delete;
            ScalableProxy(ScalableProxy &&) = delete;

            // Assignment is handled by the temporary Evaluator
            ScalableProxy &operator=(const ScalableProxy &) = delete;

            // We return by r-value temporary so we can block the move operator and
            // prevent auto x = y.InuUnits(...)
            // But the cost is we need temp storage, and if we have multiple temps in a calculation
            // we need multiple/separate storage.
            // An empty token whose only job is to force the C++ compiler to
            // reserve a dedicated slot on the local stack frame for this exact call.
            struct ExpressionToken {
                mutable std::optional<Evaluator> storage;
            };
            struct ConstExpressionToken {
                mutable std::optional<ConstEvaluator> storage;
            };

            // Called on the lvalue member:
            // Enables obj.InDefaultUnits = 20.0; // and...
            // double x = obj.InUnits(cm)
            // Non-const proxy (non-const owner): read/write
            Evaluator &&operator()(const X &unit, const ExpressionToken &token = ExpressionToken{}) {
                token.storage.emplace(parent, unit.Native);
                unit.CheckUnit_("Evaluator");
                return std::move(*token.storage);
            }
            // Const proxy (const owner, e.g. Length::mm): read-only
            ConstEvaluator &&operator()(const X &unit, const ConstExpressionToken &token = ConstExpressionToken{}) const {
                token.storage.emplace(static_cast<const UnitBase &>(parent), unit.Native);
                unit.CheckUnit_("ConstEvaluator");
                return std::move(*token.storage);
            }
        };

        struct DefaultUnitsProxy {
            // Non-callable field-like proxy with assignment and conversion operators
            // Gets a default value for unit conversion
            UnitBase &parent;

            DefaultUnitsProxy(UnitBase &p): parent(p) { }

            // delete copy and move
            DefaultUnitsProxy(const DefaultUnitsProxy &) = delete;
            DefaultUnitsProxy(DefaultUnitsProxy &&) = delete;

            // Enables obj.InDefaultUnits = 20.0;
            void operator=(NativeType val) { Evaluator{parent, GetGlobalDefault().NativeValue_.value()} = val; }
            // double x = obj.InDefaultUnits
            operator NativeType() const { return Evaluator{parent, GetGlobalDefault().NativeValue_.value()}; }

            friend std::istream &operator>>(std::istream &is, DefaultUnitsProxy &proxy) {
                NativeType temp_val;
                if (is >> temp_val) {
                    proxy = temp_val; // Reuses your assignment operator above safely
                }
                return is;
            }
        };

        struct NativeProxy {
            // Non-callable field-like proxy with assignment and conversion operators
            // Assigns to or reads the native internal value, no conversion value.
            UnitBase &parent;

            NativeProxy(UnitBase &p) : parent(p) { }

            //delete copy and move
            NativeProxy(const NativeProxy &) = delete;
            NativeProxy(NativeProxy &&) = delete;

            // obj.Native = 10.0;
            void operator=(NativeType val) { parent.NativeValue_ = val; }
            // double x = obj.Native
            operator NativeType() const {
                parent.CheckValue_("NativeProxy");
                return *(parent.NativeValue_);
            }

            friend std::istream &operator>>(std::istream &is, NativeProxy &proxy) {
                NativeType temp_val;
                if (is >> temp_val) {
                    proxy = temp_val; // Reuses your assignment operator above safely
                }
                return is;
            }
        };

    public:
        /**
         * @brief Read or assign the value expressed in the given unit.
         *
         * The argument must be a unit of the same kind (a Length for a Length).
         * On a const object this is read-only.
         * @warning The result is a temporary tied to the full expression. Use it
         *          directly, don't bind it to `auto&&` or return it.
         */
        ScalableProxy<T> InUnits{*this};

        /// Read or assign the value in the global default unit (see SetGlobalDefaultUnit()).
        DefaultUnitsProxy InDefaultUnits{*this};

        /// The raw internal value in Geant4/CLHEP units. No conversion happens, so
        /// this is mainly for handing values to Geant4 calls.
        NativeProxy Native{*this};

        /// One native unit as a typed object. Mostly used internally by the operators.
        static inline T native{1.0};

        /// Wrap an already-native number (mm, g, rad, ...) in the typed quantity.
        static T FromNative(NativeType native_value) { return T(native_value); }

        /// Makes an unset quantity. Using it before assigning is a fatal error.
        UnitBase()
            : NativeValue_(std::nullopt) {
        }

        /// Copies the value and rebinds the proxies to the new object.
        UnitBase(const UnitBase &other)
        // Binds the new proxies to the new objects
            : NativeValue_(other.NativeValue_),
              InUnits(*this),
              InDefaultUnits(*this),
              Native(*this) {
        }


        virtual ~UnitBase() = default;


        /// Copies the value only; the proxies stay bound to this object.
        UnitBase &operator=(const UnitBase &other) {
            this->NativeValue_ = other.NativeValue_;
            return *this;
        }

        /// Value times unit. Backs the `5.0 * Length::mm` spelling.
        explicit UnitBase(double f, Derived u)
            : NativeValue_(f * u.Native) {u.CheckUnit_("UnitBase");}

        /// A quantity holding one default unit (see SetGlobalDefaultUnit()).
        static T GetGlobalDefault() { return T(global_default_unit<T>); }

         //
         // @brief Abort with a G4Exception if this hasn't been given a value yet.
         // @param context  Shown as the origin in the exception message.
         //
        void CheckValue_(const G4String &context) const {
            // volatile may help with debugging dangling references.
            volatile bool engagement_flag = NativeValue_.has_value();
            if (!engagement_flag) {
                //if (!NativeValue_.has_value()) {
                G4Exception(context, "InvalidScale", FatalException,
                        "\n Attempted to use a Unit (or measure) before setting it;\n");
                exit(1);
            }
        }

        //
        // @brief Like CheckValue(), and also aborts if the value isn't strictly positive.
        //
        // Use this on the thing acting as the unit. A unit has to be positive,
        // but a quantity can be zero or negative, so operands of `*` and `/`
        // only get CheckValue().
        //
        void CheckUnit_(const G4String &context) const {
            CheckValue_(context);
            if (!(NativeValue_ > 0.0)) {
                G4Exception(context, "InvalidScale", FatalException,
                        "\n Attempted to apply a negative Unit\n");
                exit(1);
            }
        }

    protected:

    protected:
        // The public can only make units from existing units, not doubles!!
        explicit UnitBase(G4double f)
            : NativeValue_(f) {
        };
    };


    //#########################################################################//
    //*********************************Length***************************#
    //#########################################################################//

    /**
     * @brief A length. Native unit is mm.
     * @ingroup Units
     *
     * The static members are the named units: `5.0 * Length::cm`.
     */
    class Length : public UnitBase<Length, G4double> {
        friend UnitBase;
        friend Length3Vec;

    private:
        explicit Length(double Native)
            : UnitBase(Native) {
        }

    public:
        /// Value times unit, e.g. `Length(5.0, Length::cm)`. Same as `5.0 * Length::cm`.
        explicit Length(double raw, Length u)
            : UnitBase(raw, u) {
        }

        /// Starts out as one default unit (1 mm unless SetGlobalDefaultUnit() changed it).
        Length() { NativeValue_ = GetGlobalDefault().NativeValue_; };

        // Declare essentially named singleton factories:
        static const Length fermi;
        static const Length angstrom;
        static const Length nm;
        static const Length pm;
        static const Length um;
        static const Length micron;
        static const Length mm;
        static const Length cm;
        static const Length dm;
        static const Length m;
        static const Length km;

        // Imperial
        static const Length mil;   ///< 1/1000 inch
        static const Length inch;
        static const Length foot;
        static const Length feet;  ///< Same as foot
    };

    //#########################################################################//
    // ******************Mass Class
    //#########################################################################//

    /**
     * @brief A mass. Native unit is g.
     * @ingroup Units
     */
    class Mass : public UnitBase<Mass, G4double> {
        friend UnitBase<Mass, G4double>;

    private:
        explicit Mass(double Native)
            : UnitBase(Native) {
        }

    public:
        /// Starts out as one default unit (1 g unless changed).
        Mass() { NativeValue_ = GetGlobalDefault().NativeValue_; };

        /// Value times unit, e.g. `Mass(2.0, Mass::kg)`.
        explicit Mass(double raw, Mass u)
            : UnitBase(raw, u) {
        }

        static const Mass g, mg, kg;
    };

    //#########################################################################//
    // ******************Volume Class
    //#########################################################################//

    /**
     * @brief A volume. Native unit is mm3.
     * @ingroup Units
     */
    class Volume : public UnitBase<Volume, G4double> {
        friend UnitBase<Volume, G4double>;

    private:
        explicit Volume(double Native)
            : UnitBase(Native) {
        }

    public:
        /// Starts out as one default unit (1 mL, which is 1 cm3, unless changed).
        Volume() { NativeValue_ = GetGlobalDefault().NativeValue_; };
//        Volume() { NativeValue_ = CLHEP::cm3; };

        /// Value times unit, e.g. `Volume(2.0, Volume::L)`.
        explicit Volume(double raw, Volume u)
            : UnitBase(raw, u) {
        }

        static const Volume cm3, mL, L;
    };


    //#########################################################################//
    // ******************Density Class
    //#########################################################################//

    /**
     * @brief A density. Usually comes from dividing a Mass by a Volume.
     * @ingroup Units
     */
    class Density : public UnitBase<Density, G4double> {
        friend UnitBase<Density, G4double>;

    private:
        explicit Density(double Native)
            : UnitBase(Native) {
        }

    public:
        /// Starts out as one default unit (1 g/cm3 unless changed).
        Density() { NativeValue_ = GetGlobalDefault().NativeValue_; };

        /// Value times unit, e.g. `Density(2.7, Density::g_per_cm3)`.
        explicit Density(double raw, Density u)
            : UnitBase(raw, u) {
        }

        static const Density g_per_cm3;
        static const Density g_per_L; // Same as mg_cm3
        static const Density mg_per_cm3;
    };

    //#########################################################################//
    //*********************************Angle***************************#
    //#########################################################################//

    /**
     * @brief An angle. Native unit is the radian.
     * @ingroup Units
     */
    class Angle : public UnitBase<Angle, G4double> {
        friend UnitBase<Angle, G4double>;

    private:
        explicit Angle(double Native)
            : UnitBase(Native) {
        }

    public:
        /// Starts out as one default unit (1 rad unless changed).
        Angle() { NativeValue_ = GetGlobalDefault().NativeValue_; };

        /// Value times unit, e.g. `Angle(90.0, Angle::deg)`.
        explicit Angle(double raw, Angle u)
            : UnitBase(raw, u) {
        }

        static const Angle rad;
        static const Angle radian;
        static const Angle mrad;
        static const Angle milliradian;
        static const Angle deg;
        static const Angle degree;
    };

    /**
     * @brief Mass over volume gives a density.
     * @ingroup Units
     */
    inline Density operator/(const Mass &m, const Volume &v) {
        Density x = Density::FromNative(m.Native / v.Native);
        return x;
    }


    /**
     * @brief A 3-vector of lengths, e.g. a position or a displacement.
     * @ingroup Units
     *
     * Built from numbers plus a Length unit, or from three Lengths:
     * @code
     * Length3Vec pos(1.0, 2.0, -3.0, Length::cm);
     * Length3Vec same(1.0 * Length::cm, 2.0 * Length::cm, -3.0 * Length::cm);
     * Length z = pos.z();
     * @endcode
     *
     * Setting a single component on an unset vector fills the other two with
     * zero, so `v.x(1.0 * Length::mm)` gives (1, 0, 0). Reading an unset vector
     * is still a fatal error.
     *
     * `Native` here gives the underlying G4ThreeVector (in mm), and `InUnits`
     * takes a Length, not a vector.
     */
    class Length3Vec : public UnitBase<Length3Vec, G4ThreeVector> {
        //    class Length3Vec : public Length {
        friend UnitBase<Length, G4ThreeVector>;
        //        friend Length;
    private:
        //obj.Native.x() doesn't work without casting obj.Native to the vector first.
        // This proxy wraps the casts to give us direct .Native.x() methods.'
        struct NativeVectorProxy {
            Length3Vec &parent;
            explicit NativeVectorProxy(Length3Vec &p) : parent(p) {}
            NativeVectorProxy(const NativeVectorProxy &) = delete;
            NativeVectorProxy(NativeVectorProxy &&) = delete;

            void operator=(const G4ThreeVector &val) { parent.NativeValue_ = val; }

            operator G4ThreeVector() const {
                return static_cast<G4ThreeVector>(static_cast<const UnitBase &>(parent).Native);
            }

            G4double x() const { return static_cast<G4ThreeVector>(parent.Native).x(); }
            G4double y() const { return static_cast<G4ThreeVector>(parent.Native).y(); }
            G4double z() const { return static_cast<G4ThreeVector>(parent.Native).z(); }

            friend std::istream &operator>>(std::istream &is, NativeVectorProxy &proxy) {
                G4ThreeVector temp_val;
                if (is >> temp_val) {
                    // Invokes Geant4's native stream parser, then
                    // routes straight into proxy assignment operator
                    proxy = temp_val;
                }
                return is;
            }
        };

    public:
        // Shadow the base class member variable
        /// Raw G4ThreeVector in native units, with `.x()`, `.y()`, `.z()` shortcuts.
        NativeVectorProxy Native{*this};

        // shadow Scalable Proxy to scale with a length, not a vector
        /// Read or assign the whole vector in a given Length unit.
        ScalableProxy<Length> InUnits{*this};

        /// Makes an unset vector.
        Length3Vec()
            : Native{*this} {
        }

        //Copy Constructor
        Length3Vec(const Length3Vec &other)
            : UnitBase(other),
              Native{*this},
              InUnits{*this},
              default_length_(other.default_length_) {
        }

        // Move Constructor
        Length3Vec(Length3Vec &&other) noexcept
            : UnitBase(std::move(other)),
              Native{*this},
              InUnits{*this},
              default_length_(std::move(other.default_length_)) {
        }

        // Copy Assignment Operator
        Length3Vec &operator=(const Length3Vec &other) {
            if (this != &other) {
                UnitBase::operator=(other); // Safely copies the unified base NativeValue_
                this->default_length_ = other.default_length_;
            }
            return *this;
        }

        // Move Assignment Operator
        Length3Vec &operator=(Length3Vec &&other) noexcept {
            if (this != &other) {
                UnitBase::operator=(std::move(other)); // Safely moves the unified base NativeValue_
                this->default_length_ = std::move(other.default_length_);
            }
            return *this;
        }

        /// Length3Vec from plain value components, all in unit `u`. Negatives are fine.
        Length3Vec(double x, double y, double z, const Length &u) {
            u.CheckUnit_("Length3Vec(x,y,z,u)");
            NativeValue_ = G4ThreeVector(x, y, z) * u.NativeValue_.value();
        }

        /// Construct Length3Vec from existing G4ThreeVector interpreted in unit `u`.
        Length3Vec(const G4ThreeVector &v, const Length &u) {
            u.CheckUnit_("Length3Vec(x,y,z,u)");
            NativeValue_ = v * u.NativeValue_.value();
        }

        /// Wrap a G4ThreeVector that is already in native units (mm).
        static Length3Vec FromNative(const G4ThreeVector &v) {
            return Length3Vec(v, Length::native);
        }


        // components as Length types...
        /// @name Component getters
        /// Each returns a Length. Fatal if the vector is unset.
        /// @{
        Length x() const {
            CheckValue_("Length3Vec");
            return Length::FromNative(NativeValue_.value().x());
        }

        Length y() const {
            CheckValue_("Length3Vec");
            return Length::FromNative(NativeValue_.value().y());
        }

        Length z() const {
            CheckValue_("Length3Vec");
            return Length::FromNative(NativeValue_.value().z());
        }
        /// @}

        /// @name Component setters
        /// If the vector was unset, the other two components become zero.
        /// @{
        void x(const Length &val) {
            val.CheckValue_("Length3Vec, x");
            EnsureInternalVec().setX(val.NativeValue_.value());
        }

        void y(const Length &val) {
            val.CheckValue_("Length3Vec, x");
            EnsureInternalVec().setY(val.NativeValue_.value());
        }

        void z(const Length &val) {
            val.CheckValue_("Length3Vec, x");
            EnsureInternalVec().setZ(val.NativeValue_.value());
        }
        /// @}

        /// Build from three Lengths, which can use different units.
        Length3Vec(const Length &x, const Length &y, const Length &z) {
            x.CheckValue_("Length3Vec");
            y.CheckValue_("Length3Vec");
            z.CheckValue_("Length3Vec");
            NativeValue_ = G4ThreeVector(x.NativeValue_.value(), y.NativeValue_.value(), z.NativeValue_.value());
        }

    protected:
        Length default_length_{Length::native};

    private:


        // Helper to ensure the optional is initialized before we write to it
        G4ThreeVector &EnsureInternalVec() {
            if (!NativeValue_.has_value()) {
                NativeValue_ = G4ThreeVector(0, 0, 0);
            }
            return *NativeValue_;
        }
    };


    //********************************************************************//
    //                Unit Definitions
    //********************************************************************//

    // Definitions
    inline const Length Length::fermi{CLHEP::fermi};
    inline const Length Length::angstrom{CLHEP::angstrom};
    inline const Length Length::nm{CLHEP::nanometer};
    inline const Length Length::pm{1e-9 * CLHEP::mm};
    inline const Length Length::um{CLHEP::micrometer};
    inline const Length Length::micron{CLHEP::micrometer}; // Safe alias to um
    inline const Length Length::mm{CLHEP::mm};
    inline const Length Length::cm{CLHEP::cm};
    inline const Length Length::m{CLHEP::m};
    inline const Length Length::km{CLHEP::kilometer};

    // Imperial Logic: 1 inch = 25.4 mm
    inline const Length Length::mil{0.0254}; // 1/1000 of an inch
    inline const Length Length::inch{25.4}; // CLHEP::inch
    inline const Length Length::foot{304.8}; // 12 inches
    inline const Length Length::feet{304.8}; // 12 inches

    inline const Mass Mass::mg{CLHEP::mg};
    inline const Mass Mass::g{CLHEP::g};
    inline const Mass Mass::kg{CLHEP::kg};

    inline const Volume Volume::mL{CLHEP::mL};
    inline const Volume Volume::cm3{CLHEP::mL};
    inline const Volume Volume::L{CLHEP::L};

    inline const Density Density::g_per_cm3{CLHEP::g / CLHEP::cm3};
    inline const Density Density::g_per_L{CLHEP::g / CLHEP::liter};
    inline const Density Density::mg_per_cm3{CLHEP::mg / CLHEP::cm3};

    inline const Angle Angle::rad{CLHEP::radian};
    inline const Angle Angle::radian{CLHEP::radian};
    inline const Angle Angle::mrad{CLHEP::milliradian};
    inline const Angle Angle::milliradian{CLHEP::milliradian};
    inline const Angle Angle::deg{CLHEP::degree};
    inline const Angle Angle::degree{CLHEP::degree};

    /**
     * @brief Strips a unit or a number down to a bare double. BYPASSES TYPE SAFETY!!
     *
     * Internal plumbing for the arithmetic operators. Only needs the operand to
     * hold a value, so negative and zero quantities are fine.
     */
    template<class T, class NativeType>
    struct UnitOrValue {
        G4double val;

        UnitOrValue(const UnitBase<T, NativeType> &u)
            : val(u.Native) { u.CheckValue_("UnitOrValue"); }
        // Catch any numeric value (int, float, etc.)
        template<typename Scalar, typename = std::enable_if_t<std::is_arithmetic_v<Scalar> > >
        UnitOrValue(Scalar d)
            : val(static_cast<G4double>(d)) {
        }
    };

    //********************************************************************//
    //                Math Operators
    //********************************************************************//


    // Multiplication and division of value and unit create Unit.
    // Which one is the Unit?
    template<typename T, typename U>
    using ResultType = std::conditional_t<std::is_base_of_v<UnitTag, T>, T, U>;
    template<typename T>
    using NativeType = std::conditional_t<std::is_base_of_v<Length3Vec, T>, G4ThreeVector,
        std::conditional_t<std::is_base_of_v<UnitTag, T>, G4double,
            T> >;

    /**
     * @brief Number times quantity, either order: `2.0 * Length::cm`, `len * 3`.
     * @ingroup Units
     *
     * Exactly one side must be a quantity. Quantity times quantity doesn't
     * compile, since the result would be a different dimension.
     */
    template<typename T, typename U,
        typename = std::enable_if_t<std::is_base_of_v<UnitTag, T> != std::is_base_of_v<UnitTag, U>> >
    inline auto operator*(const T &a, const U &b) {
        using R = ResultType<T, U>;
        return R(UnitOrValue<T, NativeType<T> >(a).val * UnitOrValue<U, NativeType<U> >(b).val, R::native);
    }

    /**
     * @brief Quantity divided by a plain number.
     * @ingroup Units
     */
    template<typename T, typename U,
        typename = std::enable_if_t<std::is_base_of_v<UnitTag, T> && !std::is_base_of_v<UnitTag, U>> >
    inline auto operator/(const T &a, const U &b) {
        // T is the Unit, U is the Scalar
        return T(UnitOrValue<T, NativeType<T> >(a).val / static_cast<double>(b), T::native);
    }

    /**
     * @brief Add two quantities of the same type.
     * @ingroup Units
     */
    template<typename T, typename = std::enable_if_t<std::is_base_of_v<UnitTag, T> > >
    inline T operator+(const T &a, const T &b) {
        // Uses the protected constructor/FromNative to return a new dimensioned object
        return T::FromNative(static_cast<NativeType<T>>(a.Native) + static_cast<NativeType<T>>(b.Native));
    }

    /**
     * @brief Subtract two quantities of the same type. The result can be negative.
     * @ingroup Units
     */
    template<typename T, typename = std::enable_if_t<std::is_base_of_v<UnitTag, T> > >
    inline T operator-(const T &a, const T &b) {
        return T::FromNative(static_cast<NativeType<T>>(a.Native) - static_cast<NativeType<T>>(b.Native));
    }

    /// True for the scalar quantity types, false for Length3Vec and non-units.
    template<typename T>
    inline constexpr bool is_scalar_unit_v =
        std::is_base_of_v<UnitTag, T> && !std::is_base_of_v<Length3Vec, T>;

    /// @name Ordering
    /// Same-type comparisons for scalar quantities. A vector has no ordering.
    /// @ingroup Units
    /// @{
    template<typename T, typename = std::enable_if_t<is_scalar_unit_v<T>>>
    inline bool operator<(const T &a, const T &b) {
        return static_cast<G4double>(a.Native) < static_cast<G4double>(b.Native);
    }
    template<typename T, typename = std::enable_if_t<is_scalar_unit_v<T>>>
    inline bool operator>(const T &a, const T &b) { return b < a; }
    template<typename T, typename = std::enable_if_t<is_scalar_unit_v<T>>>
    inline bool operator<=(const T &a, const T &b) { return !(b < a); }
    template<typename T, typename = std::enable_if_t<is_scalar_unit_v<T>>>
    inline bool operator>=(const T &a, const T &b) { return !(a < b); }
    /// @}

    /// @name Equality
    /// Works for every quantity type, including Length3Vec. This is an exact
    /// floating-point compare, so values reached by different unit conversions
    /// can differ in the last bit.
    /// @ingroup Units
    /// @{
    template<typename T, typename = std::enable_if_t<std::is_base_of_v<UnitTag, T>>>
    inline bool operator==(const T &a, const T &b) {
        return static_cast<NativeType<T>>(a.Native) == static_cast<NativeType<T>>(b.Native);
    }
    template<typename T, typename = std::enable_if_t<std::is_base_of_v<UnitTag, T>>>
    inline bool operator!=(const T &a, const T &b) { return !(a == b); }
    /// @}

    /**
     * @brief Negate a quantity.
     * @ingroup Units
     */
    template<typename T, typename = std::enable_if_t<std::is_base_of_v<UnitTag, T>>>
    inline T operator-(const T &a) {
        return T::FromNative(-static_cast<NativeType<T>>(a.Native));
    }

    /**
     * @brief Ratio of two like quantities, as a plain number.
     * @ingroup Units
     */
    template<typename T, typename = std::enable_if_t<is_scalar_unit_v<T>>>
    inline G4double operator/(const T &a, const T &b) {
        return static_cast<G4double>(a.Native) / static_cast<G4double>(b.Native);
    }
    using UnitlessG4Transform3D = G4Transform3D;

    template<typename T, typename = void>
    struct is_valid_expr : std::false_type {
    };

    template<typename T>
    struct is_valid_expr<T, std::void_t<decltype(std::declval<T>()())> > : std::true_type {
    };

    // Syntactic sugar variable template
    template<typename F>
    inline constexpr bool is_invalid_expression = !is_valid_expr<F>::value;

};

#endif //DLG4MODUSIM_DLG4UNITS_HH