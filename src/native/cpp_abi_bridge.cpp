#include "cpp_abi_bridge.hpp"
#include "GrassNativeOOP.h"

#include <sstream>

namespace grass::codegen {

using grass::native::OOPClassDef;
using grass::native::OOPMethod;

cppabi::TargetAbi resolve_cppabi_target(TargetABI abi, CppAbiMode mode, bool use_gcc) {
    switch (mode) {
        case CppAbiMode::Itanium: return cppabi::TargetAbi::ItaniumX64;
        case CppAbiMode::Msvc:    return cppabi::TargetAbi::MsvcX64;
        case CppAbiMode::MinGW:   return cppabi::TargetAbi::MinGWX64;
        case CppAbiMode::Auto:
        default:
            if (abi == TargetABI::SysV64) {
                return cppabi::TargetAbi::ItaniumX64;
            }
            if (use_gcc) {
                return cppabi::TargetAbi::MinGWX64;
            }
            return cppabi::TargetAbi::MsvcX64;
    }
}

cppabi::TargetAbi resolve_cppabi_target(const NativeCodegenOptions& opts) {
    CppAbiMode resolved = NativeCompiler::resolve_cpp_abi(opts);
    return resolve_cppabi_target(opts.abi, resolved, opts.use_gcc);
}

CppAbiBridge::CppAbiBridge(cppabi::TargetAbi target)
    : ctx_(target) {}

void CppAbiBridge::set_target(cppabi::TargetAbi target) {
    if (ctx_.target() == target) return;
    ctx_ = cppabi::AbiContext(target);
    // Re-compute layouts & lowered methods for all already-registered classes on target switch
    std::vector<std::string> keys;
    keys.reserve(class_cache_.size());
    for (const auto& kv : class_cache_) {
        keys.push_back(kv.first);
    }
    for (const auto& name : keys) {
        auto rec_it = records_.find(name);
        if (rec_it == records_.end()) continue;
        BridgedClassAbi& cached = class_cache_[name];
        cached.layout = ctx_.layout_class(*rec_it->second);
        cached.flattened_fields.clear();
        flatten_layout_fields(cached.layout, 0, cached.flattened_fields);
        cached.vtables.clear();
        if (cached.layout.vtable.has_vtable) {
            StaticVTableInfo pv;
            pv.symbol_name = cached.layout.vtable.vtable_symbol;
            pv.class_name = name;
            pv.subobject_offset = cached.layout.vptr_offset;
            pv.address_point_byte_offset = cached.layout.vtable.address_point_byte_offset;
            pv.offset_to_top = cached.layout.vtable.offset_to_top;
            pv.rtti_symbol = cached.layout.vtable.rtti_symbol;
            pv.metadata_prefix_slots = cached.layout.vtable.metadata_prefix_slots;
            pv.slots = cached.layout.vtable.slots;
            pv.is_secondary = false;
            cached.vtables.push_back(std::move(pv));
            for (const auto& sec : cached.layout.secondary_vtables) {
                StaticVTableInfo sv;
                sv.symbol_name = sec.vtable.vtable_symbol;
                sv.class_name = name;
                sv.base_name = sec.base_name;
                sv.subobject_offset = sec.base_offset;
                sv.address_point_byte_offset = sec.vtable.address_point_byte_offset;
                sv.offset_to_top = sec.vtable.offset_to_top;
                sv.rtti_symbol = sec.vtable.rtti_symbol;
                sv.metadata_prefix_slots = sec.vtable.metadata_prefix_slots;
                sv.slots = sec.vtable.slots;
                sv.is_secondary = true;
                cached.vtables.push_back(std::move(sv));
            }
        }
        cached.thunks = ctx_.collect_thunks(*rec_it->second);
    }
}

void CppAbiBridge::split_qualified_name(
    const std::string& qualified,
    std::vector<cppabi::ScopeEntry>& out_scopes,
    std::string& out_leaf) {
    out_scopes.clear();
    size_t pos = 0;
    while (true) {
        size_t next = qualified.find("::", pos);
        if (next == std::string::npos) {
            out_leaf = qualified.substr(pos);
            break;
        }
        std::string ns = qualified.substr(pos, next - pos);
        if (!ns.empty()) {
            out_scopes.push_back(cppabi::ScopeEntry{ns, cppabi::ScopeKind::Namespace});
        }
        pos = next + 2;
    }
}

static cppabi::Type convert_primitive_by_name(const ir::IRType* type, const std::string& type_name) {
    if (!type_name.empty()) {
        if (type_name == "void") return cppabi::Type::void_t();
        if (type_name == "bool") return cppabi::Type::bool_t();
        if (type_name == "char") return cppabi::Type::char_t();
        if (type_name == "i8" || type_name == "int8" || type_name == "int8_t" || type_name == "byte") return cppabi::Type::i8();
        if (type_name == "u8" || type_name == "uint8" || type_name == "uint8_t") return cppabi::Type::u8();
        if (type_name == "i16" || type_name == "int16" || type_name == "int16_t" || type_name == "short") return cppabi::Type::i16();
        if (type_name == "u16" || type_name == "uint16" || type_name == "uint16_t") return cppabi::Type::u16();
        if (type_name == "int" || type_name == "i32" || type_name == "int32" || type_name == "int32_t") return cppabi::Type::i32();
        if (type_name == "u32" || type_name == "uint32" || type_name == "uint32_t") return cppabi::Type::u32();
        if (type_name == "i64" || type_name == "int64" || type_name == "int64_t" || type_name == "long_long") return cppabi::Type::i64();
        if (type_name == "u64" || type_name == "uint64" || type_name == "uint64_t" || type_name == "size_t" || type_name == "usize") return cppabi::Type::u64();
        if (type_name == "f32") return cppabi::Type::f32();
        if (type_name == "double" || type_name == "f64" || type_name == "float") return cppabi::Type::f64();
    }
    if (!type) return cppabi::Type::void_t();
    switch (type->kind) {
        case ir::TypeKind::Void: return cppabi::Type::void_t();
        case ir::TypeKind::I1:   return cppabi::Type::bool_t();
        case ir::TypeKind::I8:   return cppabi::Type::i8();
        case ir::TypeKind::I16:  return cppabi::Type::i16();
        case ir::TypeKind::I32:  return cppabi::Type::i32();
        case ir::TypeKind::I64:  return cppabi::Type::i64();
        case ir::TypeKind::F32:  return cppabi::Type::f32();
        case ir::TypeKind::F64:  return cppabi::Type::f64();
        default: return cppabi::Type::void_t();
    }
}

cppabi::Type CppAbiBridge::convert_ir_type(const ir::IRType* type, const CppTypeQual* qual) const {
    if (!type) return cppabi::Type::void_t();

    // Handle C++ lvalue/rvalue reference types lowered in IR as pointer-to-pointee
    if (qual && qual->ref_kind != 0) {
        const ir::IRType* pointee_ir = type->is_pointer() && type->element_type ? type->element_type : type;
        CppTypeQual inner_q;
        inner_q.type_name = qual->type_name;
        inner_q.is_const = qual->is_pointee_const || qual->is_const;
        inner_q.is_volatile = qual->is_volatile;
        cppabi::Type inner = convert_ir_type(pointee_ir, &inner_q);
        if (inner_q.is_const) inner = cppabi::Type::const_(std::move(inner));
        if (qual->ref_kind == 2) return cppabi::Type::rvalue_ref(std::move(inner));
        return cppabi::Type::lvalue_ref(std::move(inner));
    }

    switch (type->kind) {
        case ir::TypeKind::Void:
        case ir::TypeKind::I1:
        case ir::TypeKind::I8:
        case ir::TypeKind::I16:
        case ir::TypeKind::I32:
        case ir::TypeKind::I64:
        case ir::TypeKind::F32:
        case ir::TypeKind::F64: {
            cppabi::Type t = convert_primitive_by_name(type, qual ? qual->type_name : std::string{});
            if (qual && qual->is_const) t = cppabi::Type::const_(std::move(t));
            return t;
        }
        case ir::TypeKind::Ptr: {
            if (!type->element_type || type->element_type->is_void()) {
                cppabi::Type pt = cppabi::Type::void_t();
                if (qual && qual->is_pointee_const) pt = cppabi::Type::const_(std::move(pt));
                return cppabi::Type::pointer(std::move(pt));
            }
            CppTypeQual sub_q;
            if (qual) {
                sub_q.type_name = qual->type_name;
                sub_q.is_const = qual->is_pointee_const;
                sub_q.is_volatile = qual->is_volatile;
            }
            cppabi::Type pt = convert_ir_type(type->element_type, qual ? &sub_q : nullptr);
            if (qual && qual->is_pointee_const && !type->element_type->is_pointer()) {
                pt = cppabi::Type::const_(std::move(pt));
            }
            cppabi::Type ptr_t = cppabi::Type::pointer(std::move(pt));
            if (qual && qual->is_const) ptr_t = cppabi::Type::const_(std::move(ptr_t));
            return ptr_t;
        }
        case ir::TypeKind::Array: {
            cppabi::Type elem = type->element_type ? convert_ir_type(type->element_type) : cppabi::Type::i8();
            return cppabi::Type::array(std::move(elem), static_cast<std::size_t>(type->array_len));
        }
        case ir::TypeKind::Vec: {
            cppabi::Type elem = type->element_type ? convert_ir_type(type->element_type) : cppabi::Type::f32();
            std::size_t lanes = type->array_len > 0 ? static_cast<std::size_t>(type->array_len) : 1;
            return cppabi::Type::array(std::move(elem), lanes);
        }
        case ir::TypeKind::Struct: {
            if (!type->struct_name.empty()) {
                auto it = records_.find(type->struct_name);
                if (it != records_.end()) {
                    return cppabi::Type::record(it->second);
                }
            }
            std::vector<cppabi::ScopeEntry> scopes;
            std::string leaf = type->struct_name.empty() ? "AnonStruct" : type->struct_name;
            split_qualified_name(leaf, scopes, leaf);
            auto rec = cppabi::RecordDecl::create(leaf, cppabi::RecordKind::Struct, std::move(scopes));
            for (const auto& sf : type->struct_fields) {
                if (sf.name == "__vptr") {
                    rec->special_members.has_virtual_dtor = true;
                    continue;
                }
                rec->add_field(sf.name, convert_ir_type(sf.type), cppabi::AccessSpecifier::Public);
            }
            return cppabi::Type::record(rec);
        }
    }
    return cppabi::Type::void_t();
}

cppabi::MethodDecl CppAbiBridge::build_method_decl(
    const std::shared_ptr<const cppabi::RecordDecl>& owner,
    const OOPMethod& method,
    bool is_user_provided) const {
    cppabi::MethodDecl md;
    if (method.is_constructor) {
        md.kind = cppabi::FunctionKind::Constructor;
        md.name = owner ? owner->name : method.name;
        md.return_type = cppabi::Type::void_t();
    } else if (method.is_destructor) {
        md.kind = cppabi::FunctionKind::Destructor;
        md.name = "~" + (owner ? owner->name : std::string("dtor"));
        md.return_type = cppabi::Type::void_t();
    } else if (method.is_static) {
        md.kind = cppabi::FunctionKind::StaticMember;
        md.name = method.name;
        md.return_type = convert_ir_type(method.return_type, &method.ret_qual);
    } else {
        md.kind = cppabi::FunctionKind::Member;
        md.name = method.name;
        md.return_type = convert_ir_type(method.return_type, &method.ret_qual);
    }

    md.is_virtual = method.is_virtual;
    md.is_override = method.is_override;
    md.is_user_provided = is_user_provided;
    md.this_cv.is_const = method.is_const;
    md.access = cppabi::AccessSpecifier::Public;
    md.params.reserve(method.param_types.size());
    for (size_t i = 0; i < method.param_types.size(); ++i) {
        const CppTypeQual* pq = (i < method.param_quals.size()) ? &method.param_quals[i] : nullptr;
        md.params.push_back(convert_ir_type(method.param_types[i], pq));
    }
    return md;
}

cppabi::FunctionDecl CppAbiBridge::build_function_decl(
    const std::shared_ptr<const cppabi::RecordDecl>& owner,
    const OOPMethod& method,
    bool is_user_provided) const {
    cppabi::MethodDecl md = build_method_decl(owner, method, is_user_provided);
    return cppabi::FunctionDecl::from_method(owner, md, cppabi::CtorDtorVariant::Complete);
}

void CppAbiBridge::flatten_layout_fields(
    const cppabi::ClassLayout& layout,
    uint64_t base_offset,
    std::vector<BridgedFieldOffset>& out) {
    for (const auto& bl : layout.base_layouts) {
        if (bl.layout) {
            flatten_layout_fields(*bl.layout, base_offset + bl.offset, out);
        }
    }
    for (const auto& f : layout.fields) {
        BridgedFieldOffset bfo;
        bfo.name = f.name;
        bfo.owner_class = layout.record_name;
        bfo.offset = base_offset + f.offset;
        bfo.size = f.size;
        bfo.alignment = f.alignment;
        out.push_back(std::move(bfo));
    }
}

const BridgedClassAbi& CppAbiBridge::synchronize_class(const OOPClassDef& cls) {
    std::vector<cppabi::ScopeEntry> scopes = cls.scopes;
    std::string leaf = cls.name;
    if (scopes.empty() && cls.name.find("::") != std::string::npos) {
        split_qualified_name(cls.name, scopes, leaf);
    } else if (size_t col = leaf.rfind("::"); col != std::string::npos) {
        leaf = leaf.substr(col + 2);
    }

    auto rec = cppabi::RecordDecl::create(
        leaf,
        cls.is_class ? cppabi::RecordKind::Class : cppabi::RecordKind::Struct,
        scopes);

    // Register base classes in order (supports single & multiple inheritance)
    std::vector<std::string> base_names = cls.base_classes;
    if (base_names.empty() && !cls.base_name.empty()) {
        base_names.push_back(cls.base_name);
    }
    for (const auto& bname : base_names) {
        auto bit = records_.find(bname);
        if (bit != records_.end()) {
            rec->add_base(bit->second, /*is_virtual=*/false, cppabi::AccessSpecifier::Public);
        }
    }

    // Add own (non-inherited, non-synthetic-vptr) fields
    for (const auto& f : cls.fields) {
        if (f.is_inherited || f.name == "__vptr") continue;
        rec->add_field(f.name, convert_ir_type(f.type, &f.cpp_qual), cppabi::AccessSpecifier::Public);
    }

    // Add own methods, constructors, destructors
    for (const auto& m : cls.methods) {
        if (m.is_inherited) continue;
        if (m.is_destructor && !cls.has_explicit_destructor && !cls.has_destructor) continue;

        cppabi::MethodDecl md = build_method_decl(rec, m, m.is_user_provided);
        if (m.is_destructor) {
            if (m.is_virtual) rec->special_members.has_virtual_dtor = true;
            if (m.is_user_provided) rec->special_members.has_non_trivial_dtor = true;
        }
        if (m.is_constructor && m.is_user_provided) {
            rec->special_members.has_non_trivial_ctor = true;
        }
        rec->add_method(std::move(md));
    }

    records_[cls.name] = rec;
    if (!cls.qualified_name.empty()) records_[cls.qualified_name] = rec;
    if (leaf != cls.name && !records_.count(leaf)) records_[leaf] = rec;

    BridgedClassAbi result;
    result.record = rec;
    result.layout = ctx_.layout_class(*rec);
    flatten_layout_fields(result.layout, 0, result.flattened_fields);

    if (result.layout.vtable.has_vtable) {
        StaticVTableInfo pv;
        pv.symbol_name = result.layout.vtable.vtable_symbol;
        pv.class_name = cls.name;
        pv.subobject_offset = result.layout.vptr_offset;
        pv.address_point_byte_offset = result.layout.vtable.address_point_byte_offset;
        pv.offset_to_top = result.layout.vtable.offset_to_top;
        pv.rtti_symbol = result.layout.vtable.rtti_symbol;
        pv.metadata_prefix_slots = result.layout.vtable.metadata_prefix_slots;
        pv.slots = result.layout.vtable.slots;
        pv.is_secondary = false;
        result.vtables.push_back(std::move(pv));

        for (const auto& sec : result.layout.secondary_vtables) {
            StaticVTableInfo sv;
            sv.symbol_name = sec.vtable.vtable_symbol;
            sv.class_name = cls.name;
            sv.base_name = sec.base_name;
            sv.subobject_offset = sec.base_offset;
            sv.address_point_byte_offset = sec.vtable.address_point_byte_offset;
            sv.offset_to_top = sec.vtable.offset_to_top;
            sv.rtti_symbol = sec.vtable.rtti_symbol;
            sv.metadata_prefix_slots = sec.vtable.metadata_prefix_slots;
            sv.slots = sec.vtable.slots;
            sv.is_secondary = true;
            result.vtables.push_back(std::move(sv));
        }
    }

    result.thunks = ctx_.collect_thunks(*rec);

    for (const auto& m : cls.methods) {
        if (m.is_destructor && !cls.has_explicit_destructor && !cls.has_destructor) continue;
        std::shared_ptr<const cppabi::RecordDecl> owner = rec;
        if (m.is_inherited && !m.defining_class.empty()) {
            auto dit = records_.find(m.defining_class);
            if (dit != records_.end()) owner = dit->second;
        }
        cppabi::FunctionDecl fdecl = build_function_decl(owner, m, m.is_user_provided);
        result.lowered_methods[m.name] = ctx_.lower_function(fdecl);
        if (m.is_constructor || m.is_destructor) {
            CtorDtorVariants cv;
            cv.complete_sym = result.lowered_methods[m.name].mangled_name;
            cppabi::MethodDecl md = build_method_decl(owner, m, m.is_user_provided);
            if (ctx_.layout_kind() == cppabi::LayoutKind::Itanium) {
                auto base_fd = cppabi::FunctionDecl::from_method(owner, md, cppabi::CtorDtorVariant::BaseSubobject);
                cv.base_sym = ctx_.mangle_function(base_fd);
                if (m.is_destructor && m.is_virtual) {
                    auto del_fd = cppabi::FunctionDecl::from_method(owner, md, cppabi::CtorDtorVariant::Deleting);
                    cv.deleting_sym = ctx_.mangle_function(del_fd);
                }
            } else {
                if (m.is_destructor && result.layout.has_vptr) {
                    auto del_fd = cppabi::FunctionDecl::from_method(owner, md, cppabi::CtorDtorVariant::Deleting);
                    cv.scalar_deleting_sym = ctx_.mangle_function(del_fd);
                }
            }
            result.method_variants[m.name] = std::move(cv);
        }
    }

    class_cache_[cls.name] = std::move(result);
    return class_cache_[cls.name];
}

const BridgedClassAbi* CppAbiBridge::get_class_abi(const std::string& name) const {
    auto it = class_cache_.find(name);
    return (it != class_cache_.end()) ? &it->second : nullptr;
}

std::shared_ptr<cppabi::RecordDecl> CppAbiBridge::get_record(const std::string& name) const {
    auto it = records_.find(name);
    return (it != records_.end()) ? it->second : nullptr;
}

cppabi::LoweredFunction CppAbiBridge::lower_free_function(
    const std::string& name,
    const ir::IRType* ret_type,
    const std::vector<const ir::IRType*>& param_types,
    const std::vector<cppabi::ScopeEntry>& scopes,
    bool is_variadic,
    const CppTypeQual* ret_qual,
    const std::vector<CppTypeQual>* param_quals) const {
    std::vector<cppabi::Type> cparams;
    cparams.reserve(param_types.size());
    for (size_t i = 0; i < param_types.size(); ++i) {
        const CppTypeQual* pq = (param_quals && i < param_quals->size()) ? &(*param_quals)[i] : nullptr;
        cparams.push_back(convert_ir_type(param_types[i], pq));
    }
    cppabi::FunctionDecl fd = cppabi::FunctionDecl::free(
        name, convert_ir_type(ret_type, ret_qual), std::move(cparams), scopes, is_variadic);
    return ctx_.lower_function(fd);
}

cppabi::LoweredVirtualCall CppAbiBridge::lower_virtual_call(
    const std::string& receiver_class,
    const OOPMethod& method) const {
    auto it = records_.find(receiver_class);
    if (it == records_.end()) {
        throw std::invalid_argument("CppAbiBridge::lower_virtual_call: unknown class " + receiver_class);
    }
    cppabi::MethodDecl md = build_method_decl(it->second, method, method.is_user_provided);
    return ctx_.lower_virtual_call(it->second, md);
}

bool CppAbiBridge::return_type_uses_sret(const ir::IRType* ret_type, bool is_member_fn) const {
    if (!ret_type || ret_type->is_void()) return false;
    if (!ret_type->is_struct()) return false;
    cppabi::Type ct = convert_ir_type(ret_type);
    cppabi::FunctionDecl fd;
    if (is_member_fn) {
        auto dummy_owner = cppabi::RecordDecl::create("__QueryOwner", cppabi::RecordKind::Class);
        fd.kind = cppabi::FunctionKind::Member;
        fd.owner = dummy_owner;
    } else {
        fd.kind = cppabi::FunctionKind::Free;
    }
    fd.name = "__query";
    fd.return_type = std::move(ct);
    cppabi::CallAbiInfo info = ctx_.calling_convention(fd);
    return info.return_loc.uses_sret;
}

} // namespace grass::codegen
