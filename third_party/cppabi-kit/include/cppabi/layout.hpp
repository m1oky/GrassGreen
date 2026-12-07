#ifndef CPPABI_LAYOUT_HPP
#define CPPABI_LAYOUT_HPP

#include "cppabi/types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppabi {

/// Layout description for a single non-static data member inside a record.
struct FieldLayout {
    std::string name;
    Type type;
    std::size_t offset = 0;
    std::size_t size = 0;
    std::size_t alignment = 1;
};

/// Role of an entry inside the callable part of a virtual table.
enum class VTableSlotKind {
    CompleteDtor,       ///< Itanium D1 destructor slot
    DeletingDtor,       ///< Itanium D0 deleting destructor slot
    ScalarDeletingDtor, ///< MSVC scalar deleting destructor slot (`??_G`)
    VirtualMethod       ///< Regular virtual member function
};

/// Description of one virtual dispatch slot indexed from the subobject's `vptr` address point.
struct VTableSlot {
    std::size_t slot_index = 0;
    std::size_t byte_offset = 0;
    VTableSlotKind kind = VTableSlotKind::VirtualMethod;
    std::string method_name;
    std::string defining_class_name;
    std::shared_ptr<const RecordDecl> defining_class;
    MethodDecl method;
    std::string mangled_symbol;
    bool is_override = false;
    std::int64_t this_adjustment = 0;               ///< Delta applied to `this` when called via this vtable
    std::optional<std::int64_t> vcall_offset;       ///< Itanium vcall slot byte offset relative to vptr (e.g. -24, -32)
    std::optional<std::int64_t> vtordisp_offset;    ///< MSVC vtordisp offset if present
    std::string thunk_symbol;                       ///< Mangled `this`-adjusting thunk symbol if `this_adjustment != 0`
};

/// Virtual method table layout and associated ABI symbols.
struct VTableLayout {
    bool has_vtable = false;
    std::string vtable_symbol;
    std::string rtti_symbol;
    std::int64_t offset_to_top = 0;
    std::vector<std::int64_t> vbase_offsets;        ///< Itanium virtual base offsets above `offset_to_top`
    std::vector<std::int64_t> vcall_offsets;        ///< Itanium virtual call offsets for vbase subobjects
    std::size_t metadata_prefix_slots = 0;          ///< Prefix slots before `vptr` address point
    std::size_t address_point_byte_offset = 0;      ///< Byte offset of `vptr` inside full vtable
    std::vector<VTableSlot> slots;

    /// Finds the 0-based virtual slot index for a virtual method (optionally matching full signature).
    [[nodiscard]] std::optional<std::size_t> find_method_slot(
        std::string_view name,
        const MethodDecl* signature = nullptr) const noexcept;
};

/// Secondary vtable belonging to a non-primary or virtual base subobject.
struct SecondaryVTableLayout {
    std::string base_name;
    std::size_t base_offset = 0;
    bool is_virtual_base = false;
    std::int64_t offset_to_top = 0;
    std::vector<std::int64_t> vbase_offsets;
    std::vector<std::int64_t> vcall_offsets;
    VTableLayout vtable;
};

/// Entry inside an MSVC virtual base table (`??_8...`).
struct VBTableEntry {
    std::string target_base_name;
    std::int64_t offset_from_vbptr = 0;
};

/// MSVC virtual base table (`vbtable`) associated with one `vbptr` field in the object.
struct VBTableLayout {
    std::string owner_subobject_name;
    std::string vbtable_symbol;
    std::size_t vbptr_offset_in_object = 0;
    std::vector<VBTableEntry> entries;
};

struct ClassLayout;

/// Placement description for a direct non-virtual base or virtual base subobject.
struct BaseLayout {
    std::string base_name;
    std::shared_ptr<const RecordDecl> base_decl;
    std::size_t offset = 0;
    std::size_t size = 0;
    bool is_virtual = false;
    bool is_primary = false;
    std::optional<std::size_t> vbptr_offset;
    std::optional<std::size_t> vtordisp_offset;
    std::shared_ptr<const ClassLayout> layout;
};

/// Memory layout of a C++ struct, class, or union under a specific ABI.
struct ClassLayout {
    std::string record_name;
    std::size_t size = 1;
    std::size_t alignment = 1;
    std::size_t data_size = 0;        ///< `dsize` in Itanium; rounded size in MSVC
    std::size_t non_virtual_size = 0; ///< Non-virtual subobject size (`nvsize`)
    bool is_empty = false;
    bool has_vptr = false;
    std::size_t vptr_offset = 0;
    bool has_vbptr = false;
    std::size_t vbptr_offset = 0;
    bool has_base = false;
    std::string base_name;
    std::size_t base_offset = 0;
    std::size_t base_size = 0;
    std::shared_ptr<const ClassLayout> base_layout;
    std::vector<BaseLayout> base_layouts;
    std::vector<FieldLayout> fields;
    VTableLayout vtable;
    std::vector<SecondaryVTableLayout> secondary_vtables;
    std::vector<VBTableLayout> vbtables;
};

/// Kind of Itanium C++ ABI `std::type_info` runtime descriptor.
enum class ItaniumRttiKind {
    FundamentalOrOther,
    Pointer,
    ClassTypeInfo,    ///< `abi::__class_type_info` (16 bytes on x64)
    SiClassTypeInfo,  ///< `abi::__si_class_type_info` (24 bytes on x64)
    VmiClassTypeInfo  ///< `abi::__vmi_class_type_info` (24 + 16*N bytes on x64)
};

/// One base entry in Itanium `__vmi_class_type_info::__base_info[]`.
struct ItaniumVmiBaseInfo {
    std::string base_name;
    std::string base_rtti_symbol;
    std::int64_t offset_flags = 0;
    std::int64_t offset_or_vbase_vtable_offset = 0;
    bool is_virtual = false;
    bool is_public = true;
};

/// Static RTTI and exception metadata layout for a C++ type under Itanium or MSVC ABI.
struct RttiLayout {
    LayoutKind layout_kind = LayoutKind::Itanium;
    std::string rtti_symbol;              ///< `_ZTI...` (Itanium) or `??_R0...` (MSVC TypeDescriptor)
    std::string name_symbol;              ///< `_ZTS...` (Itanium) or `??_R0...` (MSVC)
    std::string name_string;              ///< Payload string (e.g. `"2MI"` or `".?AUMI@@"`)
    std::string typeinfo_vtable_symbol;   ///< `_ZTVN10__cxxabiv1...` or `??_7type_info@@6B@`
    std::size_t size = 0;
    std::size_t alignment = 8;

    // Itanium-specific metadata
    ItaniumRttiKind itanium_kind = ItaniumRttiKind::ClassTypeInfo;
    std::string single_base_rtti_symbol;
    std::uint32_t vmi_flags = 0;          ///< 0x1 = non-diamond repeated bases, 0x2 = diamond-shaped
    std::vector<ItaniumVmiBaseInfo> vmi_bases;

    // MSVC-specific metadata (`RTTICompleteObjectLocator` & hierarchy symbols)
    std::string msvc_base_array_symbol;      ///< `??_R2...@@8`
    std::string msvc_hierarchy_symbol;       ///< `??_R3...@@8`
    std::string msvc_locator_symbol;         ///< `??_R4...@@6B@`
    std::size_t msvc_locator_size = 24;
    std::size_t msvc_locator_alignment = 4;
};

/// Computes the byte size and alignment of any ABI type.
[[nodiscard]] std::pair<std::size_t, std::size_t> compute_type_size_align(
    const Type& type,
    LayoutKind layout_kind,
    DataModel data_model);

/// Computes size and alignment for a target ABI shorthand.
[[nodiscard]] std::pair<std::size_t, std::size_t> compute_type_size_align(
    const Type& type,
    TargetAbi target);

/// Computes full class memory layout (single, multiple, and virtual inheritance) and vtables.
[[nodiscard]] ClassLayout compute_class_layout(
    const RecordDecl& record,
    LayoutKind layout_kind,
    DataModel data_model);

/// Computes full class memory layout and virtual table layout for a target ABI.
[[nodiscard]] ClassLayout compute_class_layout(
    const RecordDecl& record,
    TargetAbi target = TargetAbi::ItaniumX64);

/// Computes static RTTI / exception metadata layout for a record.
[[nodiscard]] RttiLayout compute_rtti_layout(
    const RecordDecl& record,
    LayoutKind layout_kind,
    DataModel data_model);

/// Computes static RTTI / exception metadata layout for any C++ type.
[[nodiscard]] RttiLayout compute_rtti_layout(
    const Type& type,
    LayoutKind layout_kind,
    DataModel data_model);

/// Convenience overload deriving layout and data model from `TargetAbi`.
[[nodiscard]] RttiLayout compute_rtti_layout(
    const RecordDecl& record,
    TargetAbi target = TargetAbi::ItaniumX64);

} // namespace cppabi

#endif // CPPABI_LAYOUT_HPP
