#ifndef CPPABI_MSVC_MANGLER_HPP
#define CPPABI_MSVC_MANGLER_HPP

#include "cppabi/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cppabi {

/// Name mangler implementing the MSVC x64 C++ ABI (`?...`),
/// including reverse scope encoding, name/type backreference tables (`0`..`9`),
/// x64 `__ptr64` (`E`) qualifiers, access & virtual tags (`QEAA`, `QEBA`, `UEAA`, `SA`, ...),
/// constructors (`??0`), destructors (`??1`), scalar deleting destructors (`??_G`),
/// templates (`?$...`), overloaded operators, adjustor thunks, `vbtable` (`??_8`),
/// `vftable` (`??_7`), and RTTI descriptors (`??_R0`..`??_R4`).
class MsvcMangler {
public:
    MsvcMangler() = default;

    /// Mangles a free function, member function, static method, constructor, destructor,
    /// overloaded operator, or function template specialization.
    [[nodiscard]] std::string mangle_function(const FunctionDecl& fn) const;

    /// Mangles a standalone type using MSVC x64 type encoding.
    [[nodiscard]] std::string mangle_type(const Type& type) const;

    /// Mangles a `this`-adjusting thunk (`W...` or `$4...` vtordisp thunk).
    [[nodiscard]] std::string mangle_adjustor_thunk(
        const FunctionDecl& fn,
        std::int64_t this_adjustment,
        std::optional<std::int64_t> vtordisp_offset = std::nullopt) const;

    /// Mangles the primary class vftable symbol (`??_7...@@6B@`).
    [[nodiscard]] std::string mangle_vtable(const RecordDecl& record) const;

    /// Mangles a secondary/subobject vftable symbol (`??_7Derived@@6BSubBase@@@`).
    [[nodiscard]] std::string mangle_vtable_for_base(
        const RecordDecl& derived,
        const std::vector<std::string>& base_path) const;

    /// Mangles a virtual base table symbol (`??_8Derived@@7B@` or `??_8Derived@@7BSubBase@@@`).
    [[nodiscard]] std::string mangle_vbtable(
        const RecordDecl& record,
        const std::vector<std::string>& base_path = {}) const;

    /// Mangles an RTTI Type Descriptor symbol (`??_R0?A...@@8` / `??_R0H@8`).
    [[nodiscard]] std::string mangle_rtti_type_descriptor(const Type& type) const;
    [[nodiscard]] std::string mangle_rtti_type_descriptor(const RecordDecl& record) const;

    /// Returns the internal C-string payload stored in `RTTITypeDescriptor::name` (e.g. `".?AUA@@"`, `".H"`).
    [[nodiscard]] std::string mangle_rtti_name_string(const Type& type) const;

    /// Mangles an RTTI Base Class Array symbol (`??_R2...@@8`).
    [[nodiscard]] std::string mangle_rtti_base_class_array(const RecordDecl& record) const;

    /// Mangles an RTTI Class Hierarchy Descriptor symbol (`??_R3...@@8`).
    [[nodiscard]] std::string mangle_rtti_class_hierarchy(const RecordDecl& record) const;

    /// Mangles a primary RTTI Complete Object Locator symbol (`??_R4...@@6B@`).
    [[nodiscard]] std::string mangle_rtti_locator(const RecordDecl& record) const;

    /// Mangles an RTTI Complete Object Locator for a specific base subobject vftable.
    [[nodiscard]] std::string mangle_rtti_locator_for_base(
        const RecordDecl& derived,
        const std::vector<std::string>& base_path) const;
};

} // namespace cppabi

#endif // CPPABI_MSVC_MANGLER_HPP
