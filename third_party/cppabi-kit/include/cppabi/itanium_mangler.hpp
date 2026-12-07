#ifndef CPPABI_ITANIUM_MANGLER_HPP
#define CPPABI_ITANIUM_MANGLER_HPP

#include "cppabi/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace cppabi {

/// Name mangler implementing the Itanium C++ ABI specification (`_Z...`),
/// including nested names (`N...E`), `std::` shorthand (`St`), CV/ref qualifiers,
/// constructors (`C1`/`C2`), destructors (`D0`/`D1`/`D2`), templates (`I...E`),
/// overloaded operators, non-virtual/virtual thunks (`_ZTh`, `_ZTv`), RTTI symbols,
/// and base-36 substitution dictionary (`S_`, `S0_`, `S1_`, ...).
class ItaniumMangler {
public:
    explicit ItaniumMangler(DataModel data_model = DataModel::LP64) noexcept
        : data_model_(data_model) {}

    [[nodiscard]] DataModel data_model() const noexcept { return data_model_; }

    /// Mangles a free function, member function, static method, constructor, destructor,
    /// overloaded operator, or function template specialization.
    [[nodiscard]] std::string mangle_function(const FunctionDecl& fn) const;

    /// Mangles a standalone type using Itanium type encoding.
    [[nodiscard]] std::string mangle_type(const Type& type) const;

    /// Mangles a non-virtual `this`-adjusting thunk (`_ZTh...`).
    [[nodiscard]] std::string mangle_non_virtual_thunk(
        const FunctionDecl& fn,
        std::int64_t this_offset) const;

    /// Mangles a virtual-base `this`-adjusting thunk (`_ZTv...`).
    [[nodiscard]] std::string mangle_virtual_thunk(
        const FunctionDecl& fn,
        std::int64_t vcall_offset,
        std::int64_t this_offset = 0) const;

    /// Mangles a class vtable symbol (`_ZTV...`).
    [[nodiscard]] std::string mangle_vtable(const RecordDecl& record) const;

    /// Mangles a class typeinfo (RTTI) symbol (`_ZTI...`).
    [[nodiscard]] std::string mangle_typeinfo(const RecordDecl& record) const;

    /// Mangles a typeinfo (RTTI) symbol (`_ZTI...`) for any C++ type.
    [[nodiscard]] std::string mangle_typeinfo(const Type& type) const;

    /// Mangles a class typeinfo name symbol (`_ZTS...`).
    [[nodiscard]] std::string mangle_typeinfo_name(const RecordDecl& record) const;

    /// Mangles a typeinfo name symbol (`_ZTS...`) for any C++ type.
    [[nodiscard]] std::string mangle_typeinfo_name(const Type& type) const;

    /// Returns the string literal payload stored in `_ZTS...` (e.g. `"1A"`, `"PK1A"`).
    [[nodiscard]] std::string mangle_rtti_name_string(const Type& type) const;

    /// Formats a substitution index into Itanium form (`S_`, `S0_`, `S1_`, ..., `SZ_`, `S10_`, ...).
    [[nodiscard]] static std::string format_substitution(std::size_t index);

private:
    DataModel data_model_;
};

} // namespace cppabi

#endif // CPPABI_ITANIUM_MANGLER_HPP
