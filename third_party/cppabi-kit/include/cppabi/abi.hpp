#ifndef CPPABI_ABI_HPP
#define CPPABI_ABI_HPP

#include "cppabi/calling_conv.hpp"
#include "cppabi/itanium_mangler.hpp"
#include "cppabi/layout.hpp"
#include "cppabi/msvc_mangler.hpp"
#include "cppabi/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cppabi {

/// Combined ABI lowering result for a C++ function or method.
struct LoweredFunction {
    TargetAbi target = TargetAbi::ItaniumX64;
    std::string mangled_name;
    CallAbiInfo call_abi;

    [[nodiscard]] bool uses_sret() const noexcept {
        return call_abi.return_loc.uses_sret;
    }

    [[nodiscard]] const ArgLocation* sret_arg() const noexcept {
        for (const auto& arg : call_abi.args) {
            if (arg.role == ArgRole::SRet) {
                return &arg;
            }
        }
        return nullptr;
    }

    [[nodiscard]] const ArgLocation* this_arg() const noexcept {
        for (const auto& arg : call_abi.args) {
            if (arg.role == ArgRole::This) {
                return &arg;
            }
        }
        return nullptr;
    }
};

/// Combined ABI lowering result for dispatching a virtual method call through a vtable.
struct LoweredVirtualCall {
    TargetAbi target = TargetAbi::ItaniumX64;
    std::size_t vptr_offset = 0;
    std::size_t slot_index = 0;
    std::size_t vtable_byte_offset = 0;
    std::string mangled_slot_symbol;
    CallAbiInfo call_abi;
};

/// Descriptor for a `this`-adjusting thunk emitted in secondary or virtual-base vtables.
struct ThunkDescriptor {
    MethodDecl target_method;
    std::string target_symbol;
    std::string thunk_symbol;
    std::int64_t this_adjustment = 0;              ///< Byte delta applied to `this` (e.g. -16, -32)
    std::optional<std::int64_t> vcall_offset;      ///< Itanium vtable slot offset holding vcall adjustment
    std::optional<std::int64_t> vtordisp_offset;   ///< MSVC vtordisp field offset if applicable
    std::string subobject_name;
    std::size_t subobject_offset = 0;
    bool is_virtual_base_thunk = false;
};

/// Unified facade tying together name mangling, class layout, vtables, thunks, RTTI,
/// and calling conventions for `ItaniumX64`, `MsvcX64`, and `MinGWX64`.
class AbiContext {
public:
    explicit AbiContext(TargetAbi target = TargetAbi::ItaniumX64) noexcept
        : target_(target),
          data_model_(data_model_for(target)),
          layout_kind_(layout_kind_for(target)),
          calling_conv_(calling_conv_for(target)),
          itanium_mangler_(data_model_) {}

    [[nodiscard]] TargetAbi target() const noexcept { return target_; }
    [[nodiscard]] DataModel data_model() const noexcept { return data_model_; }
    [[nodiscard]] LayoutKind layout_kind() const noexcept { return layout_kind_; }
    [[nodiscard]] CallingConvKind calling_conv() const noexcept { return calling_conv_; }

    /// Produces the exact mangled symbol name for a function, method, constructor, destructor,
    /// overloaded operator, or function template specialization.
    [[nodiscard]] std::string mangle_function(const FunctionDecl& fn) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_function(fn);
        }
        return itanium_mangler_.mangle_function(fn);
    }

    /// Produces the mangled encoding for a standalone type.
    [[nodiscard]] std::string mangle_type(const Type& type) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_type(type);
        }
        return itanium_mangler_.mangle_type(type);
    }

    /// Produces the mangled vtable / vftable symbol for a polymorphic record.
    [[nodiscard]] std::string mangle_vtable(const RecordDecl& record) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_vtable(record);
        }
        return itanium_mangler_.mangle_vtable(record);
    }

    /// Produces the mangled RTTI / TypeDescriptor symbol (`_ZTI...` or `??_R0...`).
    [[nodiscard]] std::string mangle_typeinfo(const RecordDecl& record) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_rtti_type_descriptor(record);
        }
        return itanium_mangler_.mangle_typeinfo(record);
    }

    /// Produces the mangled RTTI / TypeDescriptor symbol for any C++ type.
    [[nodiscard]] std::string mangle_typeinfo(const Type& type) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_rtti_type_descriptor(type);
        }
        return itanium_mangler_.mangle_typeinfo(type);
    }

    /// Produces the mangled RTTI name symbol (`_ZTS...` for Itanium) or TypeDescriptor for MSVC.
    [[nodiscard]] std::string mangle_typeinfo_name(const Type& type) const {
        if (layout_kind_ == LayoutKind::Msvc) {
            return msvc_mangler_.mangle_rtti_name_string(type);
        }
        return itanium_mangler_.mangle_typeinfo_name(type);
    }

    /// Computes full memory layout and virtual/secondary table layouts for `record`.
    [[nodiscard]] ClassLayout layout_class(const RecordDecl& record) const {
        return compute_class_layout(record, layout_kind_, data_model_);
    }

    /// Computes static RTTI / exception metadata layout for `record`.
    [[nodiscard]] RttiLayout rtti_layout(const RecordDecl& record) const {
        return compute_rtti_layout(record, layout_kind_, data_model_);
    }

    /// Computes static RTTI / exception metadata layout for any C++ type.
    [[nodiscard]] RttiLayout rtti_layout(const Type& type) const {
        return compute_rtti_layout(type, layout_kind_, data_model_);
    }

    /// Collects all `this`-adjusting thunks required across secondary and virtual-base vtables of `record`.
    [[nodiscard]] std::vector<ThunkDescriptor> collect_thunks(const RecordDecl& record) const {
        const ClassLayout layout = layout_class(record);
        std::vector<ThunkDescriptor> thunks;
        for (const auto& sec : layout.secondary_vtables) {
            for (const auto& slot : sec.vtable.slots) {
                if (slot.this_adjustment == 0 && !slot.vcall_offset.has_value()) {
                    continue;
                }
                ThunkDescriptor td;
                td.target_method = slot.method;
                td.target_symbol = slot.mangled_symbol;
                td.thunk_symbol = slot.thunk_symbol;
                td.this_adjustment = slot.this_adjustment;
                td.vcall_offset = slot.vcall_offset;
                td.vtordisp_offset = slot.vtordisp_offset;
                td.subobject_name = sec.base_name;
                td.subobject_offset = sec.base_offset;
                td.is_virtual_base_thunk = sec.is_virtual_base;
                thunks.push_back(std::move(td));
            }
        }
        return thunks;
    }

    /// Computes byte size and alignment for `type`.
    [[nodiscard]] std::pair<std::size_t, std::size_t> size_and_align(const Type& type) const {
        return compute_type_size_align(type, layout_kind_, data_model_);
    }

    /// Computes register / stack slot / `this` / `sret` lowering for `fn`.
    [[nodiscard]] CallAbiInfo calling_convention(const FunctionDecl& fn) const {
        return compute_call_abi(fn, calling_conv_, layout_kind_, data_model_);
    }

    /// Computes both the mangled symbol name and low-level calling convention lowering for `fn`.
    [[nodiscard]] LoweredFunction lower_function(const FunctionDecl& fn) const {
        LoweredFunction lowered;
        lowered.target = target_;
        lowered.mangled_name = mangle_function(fn);
        lowered.call_abi = calling_convention(fn);
        return lowered;
    }

    /// Resolves vtable slot index, byte offset, and call lowering for a virtual method call.
    [[nodiscard]] LoweredVirtualCall lower_virtual_call(
        const std::shared_ptr<const RecordDecl>& receiver,
        const MethodDecl& method) const {
        if (!receiver) {
            throw std::invalid_argument("lower_virtual_call requires non-null receiver RecordDecl");
        }
        const ClassLayout layout = layout_class(*receiver);
        if (!layout.has_vptr || !layout.vtable.has_vtable) {
            throw std::invalid_argument("Receiver class has no vtable");
        }

        std::optional<std::size_t> slot_idx;
        if (method.kind == FunctionKind::Destructor) {
            for (const auto& slot : layout.vtable.slots) {
                if (slot.kind == VTableSlotKind::CompleteDtor ||
                    slot.kind == VTableSlotKind::ScalarDeletingDtor) {
                    slot_idx = slot.slot_index;
                    break;
                }
            }
        } else {
            slot_idx = layout.vtable.find_method_slot(method.name, &method);
        }

        if (!slot_idx.has_value()) {
            throw std::invalid_argument("Virtual method not found in vtable: " + method.name);
        }

        const VTableSlot& slot = layout.vtable.slots[*slot_idx];
        LoweredVirtualCall call;
        call.target = target_;
        call.vptr_offset = layout.vptr_offset;
        call.slot_index = slot.slot_index;
        call.vtable_byte_offset = slot.byte_offset;
        call.mangled_slot_symbol = slot.mangled_symbol;
        call.call_abi = calling_convention(FunctionDecl::from_method(receiver, method));
        return call;
    }

private:
    TargetAbi target_;
    DataModel data_model_;
    LayoutKind layout_kind_;
    CallingConvKind calling_conv_;
    ItaniumMangler itanium_mangler_;
    MsvcMangler msvc_mangler_;
};

} // namespace cppabi

#endif // CPPABI_ABI_HPP
