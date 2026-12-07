#include "cppabi/itanium_mangler.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <unordered_map>

namespace cppabi {
namespace {

std::string encode_source_name(std::string_view name) {
    return std::to_string(name.size()) + std::string(name);
}

std::string encode_signed_decimal(std::int64_t value) {
    if (value >= 0) {
        return std::to_string(value);
    }
    const std::uint64_t abs_val = std::uint64_t{0} - static_cast<std::uint64_t>(value);
    return "n" + std::to_string(abs_val);
}

std::string encode_cv(CvQualifiers cv) {
    std::string out;
    // Itanium ABI §5.1.5: CV-qualifiers are ordered restrict ('r'), volatile ('V'), const ('K').
    if (cv.is_volatile) {
        out.push_back('V');
    }
    if (cv.is_const) {
        out.push_back('K');
    }
    return out;
}

std::string encode_ref_qualifier(RefQualifier rq) {
    switch (rq) {
    case RefQualifier::None:
        return {};
    case RefQualifier::LValue:
        return "R";
    case RefQualifier::RValue:
        return "O";
    }
    return {};
}

std::string encode_primitive(PrimitiveKind kind, DataModel model) {
    switch (kind) {
    case PrimitiveKind::Void:
        return "v";
    case PrimitiveKind::Bool:
        return "b";
    case PrimitiveKind::Char:
        return "c";
    case PrimitiveKind::I8:
        return "a";
    case PrimitiveKind::U8:
        return "h";
    case PrimitiveKind::I16:
        return "s";
    case PrimitiveKind::U16:
        return "t";
    case PrimitiveKind::I32:
        return "i";
    case PrimitiveKind::U32:
        return "j";
    case PrimitiveKind::I64:
    case PrimitiveKind::ISize:
        return model == DataModel::LP64 ? "l" : "x";
    case PrimitiveKind::U64:
    case PrimitiveKind::USize:
        return model == DataModel::LP64 ? "m" : "y";
    case PrimitiveKind::Long:
        return "l";
    case PrimitiveKind::ULong:
        return "m";
    case PrimitiveKind::LongLong:
        return "x";
    case PrimitiveKind::ULongLong:
        return "y";
    case PrimitiveKind::F32:
        return "f";
    case PrimitiveKind::F64:
        return "d";
    case PrimitiveKind::WChar:
        return "w";
    }
    return "v";
}

std::string encode_operator_code(OperatorKind op) {
    switch (op) {
    case OperatorKind::New:
        return "nw";
    case OperatorKind::Delete:
        return "dl";
    case OperatorKind::NewArray:
        return "na";
    case OperatorKind::DeleteArray:
        return "da";
    case OperatorKind::Assign:
        return "aS";
    case OperatorKind::Plus:
        return "pl";
    case OperatorKind::Minus:
        return "mi";
    case OperatorKind::Mul:
        return "ml";
    case OperatorKind::Div:
        return "dv";
    case OperatorKind::Eq:
        return "eq";
    case OperatorKind::Ne:
        return "ne";
    case OperatorKind::Lt:
        return "lt";
    case OperatorKind::Le:
        return "le";
    case OperatorKind::Gt:
        return "gt";
    case OperatorKind::Ge:
        return "ge";
    case OperatorKind::Call:
        return "cl";
    case OperatorKind::Subscript:
        return "ix";
    case OperatorKind::Arrow:
        return "pt";
    case OperatorKind::Deref:
        return "de";
    case OperatorKind::AddrOf:
        return "ad";
    case OperatorKind::Cast:
        return "cv";
    }
    return {};
}

std::string encode_ctor_dtor_code(FunctionKind kind, CtorDtorVariant variant) {
    if (kind == FunctionKind::Constructor) {
        switch (variant) {
        case CtorDtorVariant::Complete:
        case CtorDtorVariant::Deleting:
            return "C1";
        case CtorDtorVariant::BaseSubobject:
            return "C2";
        }
    } else if (kind == FunctionKind::Destructor) {
        switch (variant) {
        case CtorDtorVariant::Complete:
            return "D1";
        case CtorDtorVariant::BaseSubobject:
            return "D2";
        case CtorDtorVariant::Deleting:
            return "D0";
        }
    }
    return {};
}

bool starts_with_std(const std::vector<ScopeEntry>& scopes) {
    return !scopes.empty() && scopes.front().kind == ScopeKind::Namespace && scopes.front().name == "std";
}

class ItaniumEncoder {
public:
    explicit ItaniumEncoder(DataModel model) noexcept : model_(model) {}

    std::string encode_function(const FunctionDecl& fn) {
        std::string out = "_Z";
        out += encode_function_name(fn);
        if (!fn.template_args.empty()) {
            // Itanium ABI §5.1.1: function templates encode return type before parameter types.
            out += encode_type(fn.return_type);
        }
        out += encode_bare_function_type(fn.params, fn.is_variadic);
        return out;
    }

    std::string encode_standalone_type(const Type& type) {
        return encode_type(type);
    }

    std::string encode_record_tag(std::string_view prefix, const RecordDecl& record) {
        const auto ptr = record.weak_from_this().lock();
        const Type rec_type = Type::record(ptr ? ptr : std::make_shared<RecordDecl>(record));
        return std::string(prefix) + encode_type(rec_type);
    }

private:
    DataModel model_;
    std::unordered_map<std::string, std::size_t> substitutions_;
    std::size_t next_sub_index_ = 0;

    std::string* find_substitution(const std::string& canonical_key, std::string& formatted) {
        const auto it = substitutions_.find(canonical_key);
        if (it == substitutions_.end()) {
            return nullptr;
        }
        formatted = ItaniumMangler::format_substitution(it->second);
        return &formatted;
    }

    void add_substitution(const std::string& canonical_key) {
        if (substitutions_.find(canonical_key) == substitutions_.end()) {
            substitutions_.emplace(canonical_key, next_sub_index_++);
        }
    }

    static std::string canonical_scope_key(const std::vector<ScopeEntry>& path, std::size_t count) {
        if (count == 1) {
            return encode_source_name(path[0].name);
        }
        std::string key = "N";
        std::size_t i = 0;
        if (starts_with_std(path)) {
            key += "St";
            i = 1;
        }
        for (; i < count; ++i) {
            key += encode_source_name(path[i].name);
        }
        key += "E";
        return key;
    }

    std::string canonical_template_arg_key(const TemplateArg& arg) const {
        switch (arg.kind) {
        case TemplateArg::Kind::Type:
            return canonical_type_key(arg.type);
        case TemplateArg::Kind::Int: {
            PrimitiveKind pk = PrimitiveKind::I32;
            if (const auto* p = std::get_if<PrimitiveType>(&arg.type.node()->payload)) {
                pk = p->kind;
            }
            return "L" + encode_primitive(pk, model_) + encode_signed_decimal(arg.int_value) + "E";
        }
        case TemplateArg::Kind::Pointer:
            if (arg.pointer_is_null) {
                return "L" + canonical_type_key(arg.type) + "0E";
            }
            return "XadL" + canonical_pointer_target_symbol(arg) + "EE";
        }
        return {};
    }

    std::string canonical_template_args_key(const std::vector<TemplateArg>& args) const {
        std::string out = "I";
        for (const auto& arg : args) {
            out += canonical_template_arg_key(arg);
        }
        out += "E";
        return out;
    }

    std::string canonical_pointer_target_symbol(const TemplateArg& arg) const {
        if (arg.pointer_symbol_is_mangled) {
            return arg.pointer_symbol;
        }
        if (arg.pointer_scopes.empty()) {
            return "_Z" + encode_source_name(arg.pointer_symbol);
        }
        if (arg.pointer_scopes.size() == 1 && starts_with_std(arg.pointer_scopes)) {
            return "_ZSt" + encode_source_name(arg.pointer_symbol);
        }
        return "_Z" + canonical_scope_key(arg.pointer_scopes, arg.pointer_scopes.size())
                          .substr(0, canonical_scope_key(arg.pointer_scopes, arg.pointer_scopes.size()).size() - 1) +
               encode_source_name(arg.pointer_symbol) + "E";
    }

    std::string canonical_record_prefix_key(const RecordDecl& record) const {
        std::vector<ScopeEntry> path = record.full_scope_path();
        return canonical_scope_key(path, path.size());
    }

    std::string canonical_record_key(const RecordDecl& record) const {
        if (record.template_args.empty()) {
            return canonical_record_prefix_key(record);
        }
        std::vector<ScopeEntry> path = record.scopes;
        const std::string targs = canonical_template_args_key(record.template_args);
        if (path.empty()) {
            return encode_source_name(record.name) + targs;
        }
        std::string key = "N";
        std::size_t i = 0;
        if (starts_with_std(path)) {
            key += "St";
            i = 1;
        }
        for (; i < path.size(); ++i) {
            key += encode_source_name(path[i].name);
        }
        key += encode_source_name(record.name) + targs + "E";
        return key;
    }

    std::string canonical_type_key(const Type& type) const {
        const TypeNode& node = *type.node();
        if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            Type elem = Type::with_cv(Type(arr->element), node.cv);
            return "A" + std::to_string(arr->count) + "_" + canonical_type_key(elem);
        }

        std::string inner;
        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            inner = encode_primitive(prim->kind, model_);
        } else if (const auto* ptr = std::get_if<PointerType>(&node.payload)) {
            inner = "P" + canonical_type_key(Type(ptr->pointee));
        } else if (const auto* ref = std::get_if<ReferenceType>(&node.payload)) {
            inner = (ref->kind == RefKind::LValue ? "R" : "O") + canonical_type_key(Type(ref->pointee));
        } else if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            inner = decl ? canonical_record_key(*decl) : "7Unknown";
        } else if (const auto* fn = std::get_if<FunctionType>(&node.payload)) {
            inner = "F" + canonical_type_key(Type(fn->return_type));
            if (fn->params.empty()) {
                inner += fn->is_variadic ? "z" : "v";
            } else {
                for (const auto& p : fn->params) {
                    inner += canonical_type_key(Type(p).unqualified());
                }
                if (fn->is_variadic) {
                    inner += "z";
                }
            }
            inner += "E";
        }

        return encode_cv(node.cv) + inner;
    }

    std::string encode_scope_prefixes(const std::vector<ScopeEntry>& path, std::size_t prefix_count) {
        const bool has_std = starts_with_std(path);
        std::size_t matched_count = 0;
        std::string matched_sub;

        for (std::size_t k = prefix_count; k >= 1; --k) {
            if (has_std && k == 1) {
                break;
            }
            const std::string key = canonical_scope_key(path, k);
            if (find_substitution(key, matched_sub) != nullptr) {
                matched_count = k;
                break;
            }
        }

        std::string out;
        std::size_t idx = 0;
        if (matched_count > 0) {
            out += matched_sub;
            idx = matched_count;
        } else if (has_std) {
            out += "St";
            idx = 1;
        }

        for (; idx < prefix_count; ++idx) {
            out += encode_source_name(path[idx].name);
            add_substitution(canonical_scope_key(path, idx + 1));
        }
        return out;
    }

    std::string encode_template_arg(const TemplateArg& arg) {
        switch (arg.kind) {
        case TemplateArg::Kind::Type:
            return encode_type(arg.type);
        case TemplateArg::Kind::Int: {
            PrimitiveKind pk = PrimitiveKind::I32;
            if (const auto* p = std::get_if<PrimitiveType>(&arg.type.node()->payload)) {
                pk = p->kind;
            }
            return "L" + encode_primitive(pk, model_) + encode_signed_decimal(arg.int_value) + "E";
        }
        case TemplateArg::Kind::Pointer:
            if (arg.pointer_is_null) {
                // Null pointer literal uses raw pointer encoding inside L...0E without polluting substitutions.
                return "L" + canonical_type_key(arg.type) + "0E";
            }
            return "XadL" + canonical_pointer_target_symbol(arg) + "EE";
        }
        return {};
    }

    std::string encode_template_args(const std::vector<TemplateArg>& args) {
        std::string out = "I";
        for (const auto& arg : args) {
            out += encode_template_arg(arg);
        }
        out += "E";
        return out;
    }

    // Encodes a RecordDecl inside a nested name `N...E` (without outer `N`/`E`) or standalone.
    std::string encode_record_inside_nested(const RecordDecl& record) {
        if (record.template_args.empty()) {
            const auto path = record.full_scope_path();
            return encode_scope_prefixes(path, path.size());
        }

        std::string out;
        const std::string prefix_key = canonical_record_prefix_key(record);
        std::string sub;
        if (find_substitution(prefix_key, sub) != nullptr) {
            out = sub;
        } else {
            if (!record.scopes.empty()) {
                out += encode_scope_prefixes(record.scopes, record.scopes.size());
            }
            out += encode_source_name(record.name);
            add_substitution(prefix_key);
        }
        out += encode_template_args(record.template_args);
        add_substitution(canonical_record_key(record));
        return out;
    }

    std::string encode_terminal_function_name(const FunctionDecl& fn) {
        if (fn.kind == FunctionKind::Constructor || fn.kind == FunctionKind::Destructor) {
            return encode_ctor_dtor_code(fn.kind, fn.ctor_dtor_variant);
        }
        if (fn.op_kind.has_value()) {
            if (*fn.op_kind == OperatorKind::Cast) {
                return "cv" + encode_type(fn.return_type);
            }
            return encode_operator_code(*fn.op_kind);
        }
        return encode_source_name(fn.name);
    }

    std::string encode_function_name(const FunctionDecl& fn) {
        const std::string base_terminal = encode_terminal_function_name(fn);

        if (fn.kind == FunctionKind::Free) {
            if (fn.scopes.empty()) {
                if (fn.template_args.empty()) {
                    return base_terminal;
                }
                // Unscoped template function: prefix `name` enters substitutions before `I...E`.
                add_substitution(base_terminal);
                return base_terminal + encode_template_args(fn.template_args);
            }
            if (fn.scopes.size() == 1 && starts_with_std(fn.scopes) && fn.template_args.empty()) {
                return "St" + base_terminal;
            }
            std::string out = "N";
            out += encode_scope_prefixes(fn.scopes, fn.scopes.size());
            out += base_terminal;
            if (!fn.template_args.empty()) {
                std::vector<ScopeEntry> prefix_path = fn.scopes;
                prefix_path.push_back(ScopeEntry{fn.name, ScopeKind::Namespace});
                add_substitution(canonical_scope_key(prefix_path, prefix_path.size()));
                out += encode_template_args(fn.template_args);
            }
            out += "E";
            return out;
        }

        if (!fn.owner) {
            throw std::invalid_argument("Member/constructor/destructor FunctionDecl requires non-null owner");
        }

        std::string out = "N";
        if (fn.kind == FunctionKind::Member || fn.kind == FunctionKind::Constructor ||
            fn.kind == FunctionKind::Destructor) {
            out += encode_cv(fn.this_cv);
            out += encode_ref_qualifier(fn.ref_qualifier);
        }
        out += encode_record_inside_nested(*fn.owner);
        out += base_terminal;
        if (!fn.template_args.empty()) {
            std::vector<ScopeEntry> prefix_path = fn.owner->full_scope_path();
            prefix_path.push_back(ScopeEntry{fn.name, ScopeKind::Namespace});
            if (fn.owner->template_args.empty()) {
                add_substitution(canonical_scope_key(prefix_path, prefix_path.size()));
            } else {
                add_substitution(
                    "N" + canonical_record_key(*fn.owner).substr(
                              fn.owner->scopes.empty() ? 0 : 1,
                              canonical_record_key(*fn.owner).size() - (fn.owner->scopes.empty() ? 0 : 2)) +
                    base_terminal + "E");
            }
            out += encode_template_args(fn.template_args);
        }
        out += "E";
        return out;
    }

    std::string encode_bare_function_type(const std::vector<Type>& params, bool is_variadic) {
        if (params.empty()) {
            return is_variadic ? "z" : "v";
        }
        std::string out;
        for (const Type& param : params) {
            out += encode_type(param.unqualified());
        }
        if (is_variadic) {
            out += "z";
        }
        return out;
    }

    std::string encode_type(const Type& type) {
        const TypeNode& node = *type.node();

        if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
            Type elem = Type::with_cv(Type(arr->element), node.cv);
            const std::string key = "A" + std::to_string(arr->count) + "_" + canonical_type_key(elem);
            std::string sub;
            if (find_substitution(key, sub) != nullptr) {
                return sub;
            }
            std::string out = "A" + std::to_string(arr->count) + "_" + encode_type(elem);
            add_substitution(key);
            return out;
        }

        const std::string full_key = canonical_type_key(type);
        if (!node.cv.empty()) {
            std::string sub;
            if (find_substitution(full_key, sub) != nullptr) {
                return sub;
            }
        }

        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            const std::string code = encode_primitive(prim->kind, model_);
            if (node.cv.empty()) {
                return code;
            }
            std::string out = encode_cv(node.cv) + code;
            add_substitution(full_key);
            return out;
        }

        const Type unqual_type = type.unqualified();
        const std::string unqual_key = node.cv.empty() ? full_key : canonical_type_key(unqual_type);

        std::string inner_encoded;
        std::string sub;
        if (find_substitution(unqual_key, sub) != nullptr) {
            inner_encoded = sub;
        } else if (const auto* ptr = std::get_if<PointerType>(&node.payload)) {
            inner_encoded = "P" + encode_type(Type(ptr->pointee));
            add_substitution(unqual_key);
        } else if (const auto* ref = std::get_if<ReferenceType>(&node.payload)) {
            inner_encoded = (ref->kind == RefKind::LValue ? "R" : "O") + encode_type(Type(ref->pointee));
            add_substitution(unqual_key);
        } else if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            if (!decl) {
                throw std::invalid_argument("RecordType holds expired or null RecordDecl");
            }
            if (decl->scopes.empty() && decl->template_args.empty()) {
                inner_encoded = encode_source_name(decl->name);
                add_substitution(unqual_key);
            } else if (decl->scopes.empty() && !decl->template_args.empty()) {
                inner_encoded = encode_record_inside_nested(*decl);
            } else {
                inner_encoded = "N" + encode_record_inside_nested(*decl) + "E";
            }
        } else if (const auto* fn = std::get_if<FunctionType>(&node.payload)) {
            inner_encoded = "F";
            inner_encoded += encode_type(Type(fn->return_type));
            std::vector<Type> param_types;
            param_types.reserve(fn->params.size());
            for (const auto& p : fn->params) {
                param_types.emplace_back(p);
            }
            inner_encoded += encode_bare_function_type(param_types, fn->is_variadic);
            inner_encoded += "E";
            add_substitution(unqual_key);
        }

        if (node.cv.empty()) {
            return inner_encoded;
        }

        std::string qualified = encode_cv(node.cv) + inner_encoded;
        add_substitution(full_key);
        return qualified;
    }
};

} // namespace

std::string ItaniumMangler::mangle_function(const FunctionDecl& fn) const {
    ItaniumEncoder encoder(data_model_);
    return encoder.encode_function(fn);
}

std::string ItaniumMangler::mangle_type(const Type& type) const {
    ItaniumEncoder encoder(data_model_);
    return encoder.encode_standalone_type(type);
}

std::string ItaniumMangler::mangle_non_virtual_thunk(
    const FunctionDecl& fn,
    std::int64_t this_offset) const {
    std::string full = mangle_function(fn);
    if (full.size() >= 2 && full[0] == '_' && full[1] == 'Z') {
        full.erase(0, 2);
    }
    return "_ZTh" + encode_signed_decimal(this_offset) + "_" + full;
}

std::string ItaniumMangler::mangle_virtual_thunk(
    const FunctionDecl& fn,
    std::int64_t vcall_offset,
    std::int64_t this_offset) const {
    std::string full = mangle_function(fn);
    if (full.size() >= 2 && full[0] == '_' && full[1] == 'Z') {
        full.erase(0, 2);
    }
    return "_ZTv" + encode_signed_decimal(this_offset) + "_" +
           encode_signed_decimal(vcall_offset) + "_" + full;
}

std::string ItaniumMangler::mangle_vtable(const RecordDecl& record) const {
    ItaniumEncoder encoder(data_model_);
    return encoder.encode_record_tag("_ZTV", record);
}

std::string ItaniumMangler::mangle_typeinfo(const RecordDecl& record) const {
    ItaniumEncoder encoder(data_model_);
    return encoder.encode_record_tag("_ZTI", record);
}

std::string ItaniumMangler::mangle_typeinfo(const Type& type) const {
    return "_ZTI" + mangle_type(type);
}

std::string ItaniumMangler::mangle_typeinfo_name(const RecordDecl& record) const {
    ItaniumEncoder encoder(data_model_);
    return encoder.encode_record_tag("_ZTS", record);
}

std::string ItaniumMangler::mangle_typeinfo_name(const Type& type) const {
    return "_ZTS" + mangle_type(type);
}

std::string ItaniumMangler::mangle_rtti_name_string(const Type& type) const {
    return mangle_type(type);
}

std::string ItaniumMangler::format_substitution(std::size_t index) {
    if (index == 0) {
        return "S_";
    }
    std::size_t n = index - 1;
    std::string digits;
    do {
        const std::size_t rem = n % 36;
        if (rem < 10) {
            digits.push_back(static_cast<char>('0' + rem));
        } else {
            digits.push_back(static_cast<char>('A' + (rem - 10)));
        }
        n /= 36;
    } while (n > 0);
    std::reverse(digits.begin(), digits.end());
    return "S" + digits + "_";
}

} // namespace cppabi
