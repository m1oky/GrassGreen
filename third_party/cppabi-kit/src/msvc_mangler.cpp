#include "cppabi/msvc_mangler.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace cppabi {
namespace {

char encode_pointee_cv(CvQualifiers cv) noexcept {
    if (cv.is_const && cv.is_volatile) {
        return 'D';
    }
    if (cv.is_volatile) {
        return 'C';
    }
    if (cv.is_const) {
        return 'B';
    }
    return 'A';
}

char encode_pointer_cv_prefix(CvQualifiers cv) noexcept {
    if (cv.is_const && cv.is_volatile) {
        return 'S';
    }
    if (cv.is_volatile) {
        return 'R';
    }
    if (cv.is_const) {
        return 'Q';
    }
    return 'P';
}

char encode_record_tag(RecordKind kind) noexcept {
    switch (kind) {
    case RecordKind::Union:
        return 'T';
    case RecordKind::Struct:
        return 'U';
    case RecordKind::Class:
        return 'V';
    }
    return 'U';
}

std::string encode_primitive(PrimitiveKind kind) {
    switch (kind) {
    case PrimitiveKind::Void:
        return "X";
    case PrimitiveKind::Bool:
        return "_N";
    case PrimitiveKind::Char:
        return "D";
    case PrimitiveKind::I8:
        return "C";
    case PrimitiveKind::U8:
        return "E";
    case PrimitiveKind::I16:
        return "F";
    case PrimitiveKind::U16:
        return "G";
    case PrimitiveKind::I32:
        return "H";
    case PrimitiveKind::U32:
        return "I";
    case PrimitiveKind::Long:
        return "J";
    case PrimitiveKind::ULong:
        return "K";
    case PrimitiveKind::I64:
    case PrimitiveKind::ISize:
    case PrimitiveKind::LongLong:
        return "_J";
    case PrimitiveKind::U64:
    case PrimitiveKind::USize:
    case PrimitiveKind::ULongLong:
        return "_K";
    case PrimitiveKind::F32:
        return "M";
    case PrimitiveKind::F64:
        return "N";
    case PrimitiveKind::WChar:
        return "_W";
    }
    return "X";
}

std::string encode_operator_prefix(OperatorKind op) {
    switch (op) {
    case OperatorKind::New:
        return "?2";
    case OperatorKind::Delete:
        return "?3";
    case OperatorKind::NewArray:
        return "?_U";
    case OperatorKind::DeleteArray:
        return "?_V";
    case OperatorKind::Assign:
        return "?4";
    case OperatorKind::Plus:
        return "?H";
    case OperatorKind::Minus:
        return "?G";
    case OperatorKind::Mul:
    case OperatorKind::Deref:
        return "?D";
    case OperatorKind::Div:
        return "?K";
    case OperatorKind::Eq:
        return "?8";
    case OperatorKind::Ne:
        return "?9";
    case OperatorKind::Lt:
        return "?M";
    case OperatorKind::Le:
        return "?N";
    case OperatorKind::Gt:
        return "?O";
    case OperatorKind::Ge:
        return "?P";
    case OperatorKind::Call:
        return "?R";
    case OperatorKind::Subscript:
        return "?A";
    case OperatorKind::Arrow:
        return "?C";
    case OperatorKind::AddrOf:
        return "?I";
    case OperatorKind::Cast:
        return "?B";
    }
    return {};
}

std::string encode_msvc_number(std::uint64_t n) {
    // MSVC dimension / integer encoding:
    // 1..10 -> single digit '0'..'9' representing (n - 1);
    // 0 or >= 11 -> uppercase hex using 'A'..'P' + '@'.
    if (n >= 1 && n <= 10) {
        return std::string(1, static_cast<char>('0' + (n - 1)));
    }
    if (n == 0) {
        return "A@";
    }
    std::string hex;
    std::uint64_t v = n;
    while (v > 0) {
        hex.push_back(static_cast<char>('A' + (v & 0xF)));
        v >>= 4;
    }
    std::reverse(hex.begin(), hex.end());
    hex.push_back('@');
    return hex;
}

std::string encode_msvc_hex32(std::int32_t value) {
    std::uint32_t v = static_cast<std::uint32_t>(value);
    if (v == 0) {
        return "A@";
    }
    std::string hex;
    while (v > 0) {
        hex.push_back(static_cast<char>('A' + (v & 0xF)));
        v >>= 4;
    }
    std::reverse(hex.begin(), hex.end());
    hex.push_back('@');
    return hex;
}

std::string encode_msvc_signed_template_int(std::int64_t value) {
    if (value >= 0) {
        return "$0" + encode_msvc_number(static_cast<std::uint64_t>(value));
    }
    const std::uint64_t abs_val = std::uint64_t{0} - static_cast<std::uint64_t>(value);
    return "$0?" + encode_msvc_number(abs_val);
}

std::string encode_array_cv_prefix(CvQualifiers cv) {
    if (cv.is_const && cv.is_volatile) {
        return "$$CD";
    }
    if (cv.is_volatile) {
        return "$$CC";
    }
    if (cv.is_const) {
        return "$$CB";
    }
    return {};
}

class MsvcEncoder {
public:
    std::string encode_function(
        const FunctionDecl& fn,
        std::optional<std::int64_t> thunk_adjustment = std::nullopt,
        std::optional<std::int64_t> vtordisp_offset = std::nullopt) {
        std::string out = "?";
        out += encode_function_unqualified_and_scope(fn);
        out += encode_member_access_and_cc(fn, thunk_adjustment, vtordisp_offset);

        if (fn.kind == FunctionKind::Constructor ||
            (fn.kind == FunctionKind::Destructor && fn.ctor_dtor_variant != CtorDtorVariant::Deleting)) {
            out += "@";
            out += encode_param_list(fn.params, fn.is_variadic);
            return out;
        }

        if (fn.kind == FunctionKind::Destructor && fn.ctor_dtor_variant == CtorDtorVariant::Deleting) {
            const Type void_ptr = Type::pointer(Type::void_t());
            out += encode_type(void_ptr, /*in_return=*/true, /*record_param_backref=*/false);
            out += encode_param_list({Type::u32()}, false);
            return out;
        }

        out += encode_type(fn.return_type, /*in_return=*/true, /*record_param_backref=*/false);
        out += encode_param_list(fn.params, fn.is_variadic);
        return out;
    }

    std::string encode_standalone_type(const Type& type, bool in_return = false) {
        return encode_type(type, in_return, /*record_param_backref=*/false);
    }

    std::string encode_vtable(const RecordDecl& record, const std::vector<std::string>& base_path = {}) {
        std::string out = "??_7";
        out += encode_record_scope_only(record);
        out += "6B";
        out += encode_subobject_tail(base_path);
        return out;
    }

    std::string encode_vbtable(const RecordDecl& record, const std::vector<std::string>& base_path = {}) {
        std::string out = "??_8";
        out += encode_record_scope_only(record);
        out += "7B";
        out += encode_subobject_tail(base_path);
        return out;
    }

    std::string encode_rtti_locator(const RecordDecl& record, const std::vector<std::string>& base_path = {}) {
        std::string out = "??_R4";
        out += encode_record_scope_only(record);
        out += "6B";
        out += encode_subobject_tail(base_path);
        return out;
    }

    std::string encode_rtti_suffix_tag(std::string_view prefix, const RecordDecl& record) {
        std::string out(prefix);
        out += encode_record_scope_only(record);
        out += "8";
        return out;
    }

    std::string encode_rtti_type_descriptor(const Type& type) {
        return "??_R0" + encode_type(type, /*in_return=*/true, /*record_param_backref=*/false) + "@8";
    }

    std::string encode_rtti_name_string(const Type& type) {
        return "." + encode_type(type, /*in_return=*/true, /*record_param_backref=*/false);
    }

private:
    static constexpr std::size_t kMaxBackrefs = 10;
    std::vector<std::string> name_backrefs_;
    std::vector<std::string> type_backrefs_;

    std::string encode_subobject_tail(const std::vector<std::string>& base_path) {
        if (base_path.empty()) {
            return "@";
        }
        std::string out;
        for (auto it = base_path.rbegin(); it != base_path.rend(); ++it) {
            out += encode_name_fragment(*it);
        }
        out += "@@";
        return out;
    }

    std::string encode_name_fragment(std::string_view ident) {
        for (std::size_t i = 0; i < name_backrefs_.size(); ++i) {
            if (name_backrefs_[i] == ident) {
                return std::string(1, static_cast<char>('0' + i));
            }
        }
        if (name_backrefs_.size() < kMaxBackrefs) {
            name_backrefs_.emplace_back(ident);
        }
        return std::string(ident) + "@";
    }

    std::string build_template_fragment(
        std::string_view base_name,
        const std::vector<TemplateArg>& template_args) {
        // MSVC template specialization names use an isolated local backreference table for template args.
        MsvcEncoder inner_encoder;
        std::string out = "?$";
        out += base_name;
        out += "@";
        for (const auto& arg : template_args) {
            out += inner_encoder.encode_template_arg(arg);
        }
        out += "@";
        return out;
    }

    std::string encode_template_arg(const TemplateArg& arg) {
        switch (arg.kind) {
        case TemplateArg::Kind::Type:
            return encode_type(arg.type, /*in_return=*/false, /*record_param_backref=*/true);
        case TemplateArg::Kind::Int:
            return encode_msvc_signed_template_int(arg.int_value);
        case TemplateArg::Kind::Pointer:
            if (arg.pointer_is_null) {
                return "$0A@";
            }
            return "$1" + encode_pointer_target_symbol(arg);
        }
        return "$0A@";
    }

    std::string encode_pointer_target_symbol(const TemplateArg& arg) {
        if (arg.pointer_symbol_is_mangled) {
            return arg.pointer_symbol;
        }
        MsvcEncoder sym_encoder;
        std::string out = "?";
        out += sym_encoder.encode_name_fragment(arg.pointer_symbol);
        out += sym_encoder.encode_reverse_scopes(arg.pointer_scopes);
        out += "3";
        Type pointee_type = arg.type.is_pointer() ? arg.type.pointee() : arg.type;
        out += sym_encoder.encode_type(pointee_type, /*in_return=*/false, /*record_param_backref=*/false);
        out += "A";
        return out;
    }

    std::string encode_record_name_fragment(const RecordDecl& record) {
        if (record.template_args.empty()) {
            return encode_name_fragment(record.name);
        }
        const std::string tmpl_frag = build_template_fragment(record.name, record.template_args);
        for (std::size_t i = 0; i < name_backrefs_.size(); ++i) {
            if (name_backrefs_[i] == tmpl_frag) {
                return std::string(1, static_cast<char>('0' + i));
            }
        }
        if (name_backrefs_.size() < kMaxBackrefs) {
            name_backrefs_.push_back(tmpl_frag);
        }
        return tmpl_frag;
    }

    std::string encode_reverse_scopes(const std::vector<ScopeEntry>& scopes) {
        std::string out;
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
            out += encode_name_fragment(it->name);
        }
        out += "@";
        return out;
    }

    std::string encode_record_scope_only(const RecordDecl& record) {
        std::string out = encode_record_name_fragment(record);
        out += encode_reverse_scopes(record.scopes);
        return out;
    }

    std::string encode_function_unqualified_and_scope(const FunctionDecl& fn) {
        if (fn.kind == FunctionKind::Free) {
            std::string out;
            if (fn.op_kind.has_value()) {
                out = encode_operator_prefix(*fn.op_kind);
            } else if (!fn.template_args.empty()) {
                // Function template specialization `?$name@args@` does not enter outer name_backrefs_.
                out = build_template_fragment(fn.name, fn.template_args);
            } else {
                out = encode_name_fragment(fn.name);
            }
            out += encode_reverse_scopes(fn.scopes);
            return out;
        }
        if (!fn.owner) {
            throw std::invalid_argument("Member/constructor/destructor FunctionDecl requires non-null owner");
        }
        std::string out;
        if (fn.kind == FunctionKind::Constructor) {
            out = "?0";
        } else if (fn.kind == FunctionKind::Destructor) {
            out = (fn.ctor_dtor_variant == CtorDtorVariant::Deleting) ? "?_G" : "?1";
        } else if (fn.op_kind.has_value()) {
            out = encode_operator_prefix(*fn.op_kind);
        } else if (!fn.template_args.empty()) {
            out = build_template_fragment(fn.name, fn.template_args);
        } else {
            out = encode_name_fragment(fn.name);
        }
        out += encode_record_name_fragment(*fn.owner);
        out += encode_reverse_scopes(fn.owner->scopes);
        return out;
    }

    static std::string encode_member_access_and_cc(
        const FunctionDecl& fn,
        std::optional<std::int64_t> thunk_adjustment,
        std::optional<std::int64_t> vtordisp_offset) {
        if (fn.kind == FunctionKind::Free) {
            return "YA";
        }
        if (fn.kind == FunctionKind::StaticMember) {
            switch (fn.access) {
            case AccessSpecifier::Private:
                return "CA";
            case AccessSpecifier::Protected:
                return "KA";
            case AccessSpecifier::Public:
                return "SA";
            }
            return "SA";
        }

        std::string out;
        if (vtordisp_offset.has_value()) {
            const std::uint64_t adj = thunk_adjustment.has_value()
                                          ? (*thunk_adjustment < 0
                                                 ? (std::uint64_t{0} - static_cast<std::uint64_t>(*thunk_adjustment))
                                                 : static_cast<std::uint64_t>(*thunk_adjustment))
                                          : 0;
            out = "$4" + encode_msvc_hex32(static_cast<std::int32_t>(*vtordisp_offset)) + encode_msvc_number(adj);
        } else if (thunk_adjustment.has_value()) {
            const std::uint64_t adj = *thunk_adjustment < 0
                                          ? (std::uint64_t{0} - static_cast<std::uint64_t>(*thunk_adjustment))
                                          : static_cast<std::uint64_t>(*thunk_adjustment);
            out = "W" + encode_msvc_number(adj);
        } else {
            char access_code = 'Q';
            switch (fn.access) {
            case AccessSpecifier::Private:
                access_code = fn.is_virtual ? 'E' : 'A';
                break;
            case AccessSpecifier::Protected:
                access_code = fn.is_virtual ? 'M' : 'I';
                break;
            case AccessSpecifier::Public:
                access_code = fn.is_virtual ? 'U' : 'Q';
                break;
            }
            out.push_back(access_code);
        }

        out.push_back('E'); // __ptr64 on x64
        if (fn.ref_qualifier == RefQualifier::LValue) {
            out.push_back('G');
        } else if (fn.ref_qualifier == RefQualifier::RValue) {
            out.push_back('H');
        }
        out.push_back(encode_pointee_cv(fn.this_cv));
        out.push_back('A'); // __cdecl on x64
        return out;
    }

    std::string canonical_record_name_key(const RecordDecl& decl) const {
        if (decl.template_args.empty()) {
            return decl.name + "@";
        }
        MsvcEncoder tmp;
        std::string out = "?$" + decl.name + "@";
        for (const auto& arg : decl.template_args) {
            out += tmp.encode_template_arg(arg);
        }
        out += "@";
        return out;
    }

    std::string canonical_param_key(const Type& type) const {
        const TypeNode& node = *type.node();
        std::string cv_prefix;
        if (node.cv.is_const) {
            cv_prefix += "K";
        }
        if (node.cv.is_volatile) {
            cv_prefix += "V";
        }

        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            return cv_prefix + encode_primitive(prim->kind);
        }
        if (const auto* ptr = std::get_if<PointerType>(&node.payload)) {
            std::string key(1, encode_pointer_cv_prefix(node.cv));
            if (!std::holds_alternative<FunctionType>(ptr->pointee->payload)) {
                key.push_back('E');
            }
            return key + encode_pointee_canonical(Type(ptr->pointee));
        }
        if (const auto* ref = std::get_if<ReferenceType>(&node.payload)) {
            std::string key = (ref->kind == RefKind::LValue ? "A" : "$$Q");
            if (!std::holds_alternative<FunctionType>(ref->pointee->payload)) {
                key.push_back('E');
            }
            return key + encode_pointee_canonical(Type(ref->pointee));
        }
        if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            return cv_prefix + encode_array_canonical(Type(arr->element), arr->count, node.cv);
        }
        if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            if (!decl) {
                return cv_prefix + "UUnknown@@";
            }
            std::string key = cv_prefix + std::string(1, encode_record_tag(decl->kind)) +
                              canonical_record_name_key(*decl);
            for (auto it = decl->scopes.rbegin(); it != decl->scopes.rend(); ++it) {
                key += it->name + "@";
            }
            key += "@";
            return key;
        }
        if (const auto* fn = std::get_if<FunctionType>(&node.payload)) {
            std::string key = "6A" + canonical_param_key(Type(fn->return_type));
            if (fn->params.empty()) {
                key += fn->is_variadic ? "ZZ" : "XZ";
            } else {
                for (const auto& p : fn->params) {
                    key += canonical_param_key(Type(p));
                }
                key += fn->is_variadic ? "ZZ" : "@Z";
            }
            return key;
        }
        return "X";
    }

    std::string encode_array_canonical(const Type& element, std::size_t count, CvQualifiers outer_cv) const {
        std::vector<std::size_t> dims{count};
        Type cur = Type::with_cv(element, outer_cv);
        while (cur.is_array()) {
            const auto& arr = std::get<ArrayType>(cur.node()->payload);
            dims.push_back(arr.count);
            cur = Type::with_cv(Type(arr.element), cur.cv());
        }
        std::string out = "Y" + encode_msvc_number(dims.size());
        for (std::size_t d : dims) {
            out += encode_msvc_number(d);
        }
        out += encode_array_cv_prefix(cur.cv());
        out += canonical_param_key(cur.unqualified());
        return out;
    }

    std::string encode_pointee_canonical(const Type& pointee) const {
        const TypeNode& node = *pointee.node();
        if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            return "A" + encode_array_canonical(Type(arr->element), arr->count, node.cv);
        }
        if (std::holds_alternative<FunctionType>(node.payload)) {
            return canonical_param_key(pointee);
        }
        return std::string(1, encode_pointee_cv(node.cv)) + canonical_param_key(pointee.unqualified());
    }

    std::string encode_param_list(const std::vector<Type>& params, bool is_variadic) {
        if (params.empty()) {
            return is_variadic ? "ZZ" : "XZ";
        }
        std::string out;
        for (const Type& param : params) {
            out += encode_type(param, /*in_return=*/false, /*record_param_backref=*/true);
        }
        out += is_variadic ? "ZZ" : "@Z";
        return out;
    }

    std::string encode_array_chain(const Type& element, std::size_t count, CvQualifiers outer_cv) {
        std::vector<std::size_t> dims{count};
        Type cur = Type::with_cv(element, outer_cv);
        while (cur.is_array()) {
            const auto& arr = std::get<ArrayType>(cur.node()->payload);
            dims.push_back(arr.count);
            cur = Type::with_cv(Type(arr.element), cur.cv());
        }
        std::string out = "Y" + encode_msvc_number(dims.size());
        for (std::size_t d : dims) {
            out += encode_msvc_number(d);
        }
        out += encode_array_cv_prefix(cur.cv());
        out += encode_type(cur.unqualified(), /*in_return=*/false, /*record_param_backref=*/false);
        return out;
    }

    std::string encode_pointee_payload(const Type& pointee) {
        const TypeNode& node = *pointee.node();
        if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            return "A" + encode_array_chain(Type(arr->element), arr->count, node.cv);
        }
        if (std::holds_alternative<FunctionType>(node.payload)) {
            return encode_type(pointee, /*in_return=*/false, /*record_param_backref=*/false);
        }
        std::string out(1, encode_pointee_cv(node.cv));
        out += encode_type(pointee.unqualified(), /*in_return=*/false, /*record_param_backref=*/false);
        return out;
    }

    std::string encode_type(const Type& type, bool in_return, bool record_param_backref) {
        const TypeNode& node = *type.node();

        std::string param_key;
        const bool check_type_backref = record_param_backref && !in_return;
        if (check_type_backref) {
            param_key = canonical_param_key(type);
            const bool is_single_char_prim =
                std::holds_alternative<PrimitiveType>(node.payload) &&
                encode_primitive(std::get<PrimitiveType>(node.payload).kind).size() == 1;
            if (!is_single_char_prim) {
                for (std::size_t i = 0; i < type_backrefs_.size(); ++i) {
                    if (type_backrefs_[i] == param_key) {
                        return std::string(1, static_cast<char>('0' + i));
                    }
                }
            }
        }

        std::string encoded;
        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            encoded = encode_primitive(prim->kind);
        } else if (const auto* ptr = std::get_if<PointerType>(&node.payload)) {
            encoded.push_back(encode_pointer_cv_prefix(node.cv));
            if (!std::holds_alternative<FunctionType>(ptr->pointee->payload)) {
                encoded.push_back('E');
            }
            encoded += encode_pointee_payload(Type(ptr->pointee));
        } else if (const auto* ref = std::get_if<ReferenceType>(&node.payload)) {
            encoded = (ref->kind == RefKind::LValue ? "A" : "$$Q");
            if (!std::holds_alternative<FunctionType>(ref->pointee->payload)) {
                encoded.push_back('E');
            }
            encoded += encode_pointee_payload(Type(ref->pointee));
        } else if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            encoded = encode_array_chain(Type(arr->element), arr->count, node.cv);
        } else if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            if (!decl) {
                throw std::invalid_argument("RecordType holds expired or null RecordDecl");
            }
            if (in_return) {
                encoded = "?" + std::string(1, encode_pointee_cv(node.cv));
            }
            encoded.push_back(encode_record_tag(decl->kind));
            encoded += encode_record_scope_only(*decl);
        } else if (const auto* fn = std::get_if<FunctionType>(&node.payload)) {
            encoded = "6A";
            encoded += encode_type(Type(fn->return_type), /*in_return=*/true, /*record_param_backref=*/false);
            std::vector<Type> param_types;
            param_types.reserve(fn->params.size());
            for (const auto& p : fn->params) {
                param_types.emplace_back(p);
            }
            encoded += encode_param_list(param_types, fn->is_variadic);
        }

        if (check_type_backref) {
            const bool is_single_char_prim =
                std::holds_alternative<PrimitiveType>(node.payload) && encoded.size() == 1;
            if (!is_single_char_prim && type_backrefs_.size() < kMaxBackrefs) {
                type_backrefs_.push_back(std::move(param_key));
            }
        }
        return encoded;
    }
};

} // namespace

std::string MsvcMangler::mangle_function(const FunctionDecl& fn) const {
    MsvcEncoder encoder;
    return encoder.encode_function(fn);
}

std::string MsvcMangler::mangle_type(const Type& type) const {
    MsvcEncoder encoder;
    return encoder.encode_standalone_type(type);
}

std::string MsvcMangler::mangle_adjustor_thunk(
    const FunctionDecl& fn,
    std::int64_t this_adjustment,
    std::optional<std::int64_t> vtordisp_offset) const {
    MsvcEncoder encoder;
    return encoder.encode_function(fn, this_adjustment, vtordisp_offset);
}

std::string MsvcMangler::mangle_vtable(const RecordDecl& record) const {
    MsvcEncoder encoder;
    return encoder.encode_vtable(record);
}

std::string MsvcMangler::mangle_vtable_for_base(
    const RecordDecl& derived,
    const std::vector<std::string>& base_path) const {
    MsvcEncoder encoder;
    return encoder.encode_vtable(derived, base_path);
}

std::string MsvcMangler::mangle_vbtable(
    const RecordDecl& record,
    const std::vector<std::string>& base_path) const {
    MsvcEncoder encoder;
    return encoder.encode_vbtable(record, base_path);
}

std::string MsvcMangler::mangle_rtti_type_descriptor(const Type& type) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_type_descriptor(type);
}

std::string MsvcMangler::mangle_rtti_type_descriptor(const RecordDecl& record) const {
    const auto ptr = record.weak_from_this().lock();
    return mangle_rtti_type_descriptor(Type::record(ptr ? ptr : std::make_shared<RecordDecl>(record)));
}

std::string MsvcMangler::mangle_rtti_name_string(const Type& type) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_name_string(type);
}

std::string MsvcMangler::mangle_rtti_base_class_array(const RecordDecl& record) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_suffix_tag("??_R2", record);
}

std::string MsvcMangler::mangle_rtti_class_hierarchy(const RecordDecl& record) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_suffix_tag("??_R3", record);
}

std::string MsvcMangler::mangle_rtti_locator(const RecordDecl& record) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_locator(record);
}

std::string MsvcMangler::mangle_rtti_locator_for_base(
    const RecordDecl& derived,
    const std::vector<std::string>& base_path) const {
    MsvcEncoder encoder;
    return encoder.encode_rtti_locator(derived, base_path);
}

} // namespace cppabi
