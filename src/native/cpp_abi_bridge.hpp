#pragma once

#include "cppabi/abi.hpp"
#include "GrassIR.h"
#include "GrassNativeCodegen.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace grass::native {
struct OOPClassDef;
struct OOPMethod;
}

namespace grass::codegen {

/// Resolves GrassGreen TargetABI + CppAbiMode into cppabi::TargetAbi.
cppabi::TargetAbi resolve_cppabi_target(TargetABI abi, CppAbiMode mode, bool use_gcc = false);
cppabi::TargetAbi resolve_cppabi_target(const NativeCodegenOptions& opts);

/// Flattened field placement extracted from cppabi::ClassLayout (primary + base subobjects).
struct BridgedFieldOffset {
    std::string name;
    std::string owner_class;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t alignment = 1;
};

/// Static vtable metadata ready for COFF/ELF .rodata emission.
struct StaticVTableInfo {
    std::string symbol_name;
    std::string class_name;
    std::string base_name;
    uint64_t subobject_offset = 0;          ///< Byte offset of the object's vptr field inside owner
    uint64_t address_point_byte_offset = 0; ///< Byte offset within vtable symbol where vptr points
    int64_t offset_to_top = 0;
    std::string rtti_symbol;
    std::size_t metadata_prefix_slots = 0;  ///< Itanium: 2 slots before address point; MSVC: 0
    std::vector<cppabi::VTableSlot> slots;
    bool is_secondary = false;
};

/// Optional C++-specific type qualifiers preserved across GrassGreen IR lowering.
struct CppTypeQual {
    bool is_const = false;
    bool is_volatile = false;
    bool is_pointee_const = false;
    uint8_t ref_kind = 0; // 0 = None, 1 = LValue (&), 2 = RValue (&&)
    std::string type_name;
};

/// Constructor / destructor ABI variant symbol names (C1/C2, D1/D2/D0, MSVC ??0/??1/??_G).
struct CtorDtorVariants {
    std::string complete_sym;
    std::string base_sym;
    std::string deleting_sym;
    std::string scalar_deleting_sym;
};

/// Complete C++ ABI lowering result for a class or struct.
struct BridgedClassAbi {
    std::shared_ptr<cppabi::RecordDecl> record;
    cppabi::ClassLayout layout;
    std::vector<BridgedFieldOffset> flattened_fields;
    std::vector<StaticVTableInfo> vtables;
    std::vector<cppabi::ThunkDescriptor> thunks;
    std::unordered_map<std::string, cppabi::LoweredFunction> lowered_methods;
    std::unordered_map<std::string, CtorDtorVariants> method_variants;
};

/// Bridge between GrassGreen AST/IR/OOP declarations and cppabi-kit.
class CppAbiBridge {
public:
    explicit CppAbiBridge(cppabi::TargetAbi target = cppabi::TargetAbi::MsvcX64);

    void set_target(cppabi::TargetAbi target);
    cppabi::TargetAbi target() const noexcept { return ctx_.target(); }
    cppabi::AbiContext& context() noexcept { return ctx_; }
    const cppabi::AbiContext& context() const noexcept { return ctx_; }

    /// Converts an IRType to a cppabi::Type, resolving known struct/class RecordDecls and optional C++ qualifiers.
    cppabi::Type convert_ir_type(const ir::IRType* type, const CppTypeQual* qual = nullptr) const;

    /// Converts an OOPMethod + owner RecordDecl into cppabi::FunctionDecl.
    cppabi::FunctionDecl build_function_decl(
        const std::shared_ptr<const cppabi::RecordDecl>& owner,
        const grass::native::OOPMethod& method,
        bool is_user_provided = true) const;

    /// Synchronizes an OOPClassDef into cppabi::RecordDecl, computes ClassLayout,
    /// static vtable layouts, thunks, and lowered method ABIs.
    const BridgedClassAbi& synchronize_class(const grass::native::OOPClassDef& cls);

    const BridgedClassAbi* get_class_abi(const std::string& name) const;
    std::shared_ptr<cppabi::RecordDecl> get_record(const std::string& name) const;

    /// Lowers a free/namespace-scoped function into cppabi::LoweredFunction.
    cppabi::LoweredFunction lower_free_function(
        const std::string& name,
        const ir::IRType* ret_type,
        const std::vector<const ir::IRType*>& param_types,
        const std::vector<cppabi::ScopeEntry>& scopes = {},
        bool is_variadic = false,
        const CppTypeQual* ret_qual = nullptr,
        const std::vector<CppTypeQual>* param_quals = nullptr) const;

    /// Lowers a virtual dispatch on receiver class for a given method.
    cppabi::LoweredVirtualCall lower_virtual_call(
        const std::string& receiver_class,
        const grass::native::OOPMethod& method) const;

    /// Returns true if returning `ret_type` uses hidden `sret` pointer on active TargetAbi.
    bool return_type_uses_sret(const ir::IRType* ret_type, bool is_member_fn = false) const;

    /// Parses "A::B::Name" into {ScopeEntry("A", Namespace), ScopeEntry("B", Namespace)} + leaf "Name".
    static void split_qualified_name(
        const std::string& qualified,
        std::vector<cppabi::ScopeEntry>& out_scopes,
        std::string& out_leaf);

private:
    cppabi::AbiContext ctx_;
    std::unordered_map<std::string, std::shared_ptr<cppabi::RecordDecl>> records_;
    std::unordered_map<std::string, BridgedClassAbi> class_cache_;

    cppabi::MethodDecl build_method_decl(
        const std::shared_ptr<const cppabi::RecordDecl>& owner,
        const grass::native::OOPMethod& method,
        bool is_user_provided = true) const;

    static void flatten_layout_fields(
        const cppabi::ClassLayout& layout,
        uint64_t base_offset,
        std::vector<BridgedFieldOffset>& out);
};

} // namespace grass::codegen
