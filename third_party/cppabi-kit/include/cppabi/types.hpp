#ifndef CPPABI_TYPES_HPP
#define CPPABI_TYPES_HPP

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cppabi {

/// High-level ABI target combining mangling, class layout, data model, and calling convention.
enum class TargetAbi {
    ItaniumX64, ///< System V AMD64 calling convention + Itanium mangling/layout (LP64)
    MsvcX64,    ///< Windows x64 MSVC calling convention + MSVC mangling/layout (LLP64)
    MinGWX64    ///< Windows x64 MinGW calling convention + Itanium mangling/layout (LLP64)
};

/// Fundamental integer/pointer width model.
enum class DataModel {
    LP64,  ///< long and pointers are 64-bit (System V / Linux / macOS)
    LLP64  ///< long is 32-bit; long long and pointers are 64-bit (Windows x64)
};

/// Record layout and vtable ABI family.
enum class LayoutKind {
    Itanium,
    Msvc
};

/// Calling convention variant.
enum class CallingConvKind {
    SysVAMD64,
    Win64Msvc,
    Win64MinGW
};

/// Primitive C++ types supported by the ABI AST.
enum class PrimitiveKind {
    Void,
    Bool,
    Char,
    I8,
    I16,
    I32,
    I64,
    U8,
    U16,
    U32,
    U64,
    F32,
    F64,
    USize,
    ISize,
    Long,
    ULong,
    LongLong,
    ULongLong,
    WChar
};

enum class RefKind {
    LValue,
    RValue
};

enum class RefQualifier {
    None,
    LValue,
    RValue
};

enum class AccessSpecifier {
    Public,
    Protected,
    Private
};

enum class RecordKind {
    Struct,
    Class,
    Union
};

enum class ScopeKind {
    Namespace,
    Record
};

enum class FunctionKind {
    Free,
    Member,
    StaticMember,
    Constructor,
    Destructor
};

/// Constructor / destructor ABI variants.
enum class CtorDtorVariant {
    Complete,      ///< Itanium C1 / D1; MSVC ??0 / ??1
    BaseSubobject, ///< Itanium C2 / D2; MSVC ??0 / ??1
    Deleting       ///< Itanium D0; MSVC scalar deleting destructor (??_G)
};

/// Overloaded C++ operators supported for ABI mangling and virtual dispatch.
enum class OperatorKind {
    New,         ///< `operator new`
    Delete,      ///< `operator delete`
    NewArray,    ///< `operator new[]`
    DeleteArray, ///< `operator delete[]`
    Assign,      ///< `operator=`
    Plus,        ///< `operator+`
    Minus,       ///< `operator-`
    Mul,         ///< `operator*` (binary)
    Div,         ///< `operator/`
    Eq,          ///< `operator==`
    Ne,          ///< `operator!=`
    Lt,          ///< `operator<`
    Le,          ///< `operator<=`
    Gt,          ///< `operator>`
    Ge,          ///< `operator>=`
    Call,        ///< `operator()`
    Subscript,   ///< `operator[]`
    Arrow,       ///< `operator->`
    Deref,       ///< `operator*` (unary)
    AddrOf,      ///< `operator&` (unary)
    Cast         ///< `operator T()` conversion function
};

struct CvQualifiers {
    bool is_const = false;
    bool is_volatile = false;

    [[nodiscard]] constexpr bool empty() const noexcept {
        return !is_const && !is_volatile;
    }

    [[nodiscard]] constexpr CvQualifiers merged(CvQualifiers other) const noexcept {
        return CvQualifiers{is_const || other.is_const, is_volatile || other.is_volatile};
    }

    constexpr bool operator==(const CvQualifiers&) const noexcept = default;
};

struct ScopeEntry {
    std::string name;
    ScopeKind kind = ScopeKind::Namespace;

    bool operator==(const ScopeEntry&) const = default;
};

/// Helper to build a namespace scope path from plain names.
[[nodiscard]] inline std::vector<ScopeEntry> make_namespaces(std::initializer_list<std::string_view> names) {
    std::vector<ScopeEntry> result;
    result.reserve(names.size());
    for (std::string_view name : names) {
        result.push_back(ScopeEntry{std::string(name), ScopeKind::Namespace});
    }
    return result;
}

[[nodiscard]] constexpr DataModel data_model_for(TargetAbi target) noexcept {
    switch (target) {
    case TargetAbi::ItaniumX64:
        return DataModel::LP64;
    case TargetAbi::MsvcX64:
    case TargetAbi::MinGWX64:
        return DataModel::LLP64;
    }
    return DataModel::LP64;
}

[[nodiscard]] constexpr LayoutKind layout_kind_for(TargetAbi target) noexcept {
    switch (target) {
    case TargetAbi::ItaniumX64:
    case TargetAbi::MinGWX64:
        return LayoutKind::Itanium;
    case TargetAbi::MsvcX64:
        return LayoutKind::Msvc;
    }
    return LayoutKind::Itanium;
}

[[nodiscard]] constexpr CallingConvKind calling_conv_for(TargetAbi target) noexcept {
    switch (target) {
    case TargetAbi::ItaniumX64:
        return CallingConvKind::SysVAMD64;
    case TargetAbi::MsvcX64:
        return CallingConvKind::Win64Msvc;
    case TargetAbi::MinGWX64:
        return CallingConvKind::Win64MinGW;
    }
    return CallingConvKind::SysVAMD64;
}

[[nodiscard]] constexpr std::size_t primitive_size(PrimitiveKind kind, DataModel model) noexcept {
    switch (kind) {
    case PrimitiveKind::Void:
        return 0;
    case PrimitiveKind::Bool:
    case PrimitiveKind::Char:
    case PrimitiveKind::I8:
    case PrimitiveKind::U8:
        return 1;
    case PrimitiveKind::I16:
    case PrimitiveKind::U16:
        return 2;
    case PrimitiveKind::WChar:
        return model == DataModel::LLP64 ? 2 : 4;
    case PrimitiveKind::I32:
    case PrimitiveKind::U32:
    case PrimitiveKind::F32:
        return 4;
    case PrimitiveKind::Long:
    case PrimitiveKind::ULong:
        return model == DataModel::LP64 ? 8 : 4;
    case PrimitiveKind::I64:
    case PrimitiveKind::U64:
    case PrimitiveKind::F64:
    case PrimitiveKind::USize:
    case PrimitiveKind::ISize:
    case PrimitiveKind::LongLong:
    case PrimitiveKind::ULongLong:
        return 8;
    }
    return 0;
}

[[nodiscard]] constexpr std::size_t primitive_align(PrimitiveKind kind, DataModel model) noexcept {
    const std::size_t sz = primitive_size(kind, model);
    return sz == 0 ? 1 : sz;
}

struct RecordDecl;
struct TypeNode;

/// Reference handle to a RecordDecl supporting both owning and non-owning self-references.
class RecordRef {
public:
    RecordRef() = default;
    explicit RecordRef(std::shared_ptr<const RecordDecl> strong) noexcept : strong_(std::move(strong)) {}
    explicit RecordRef(std::weak_ptr<const RecordDecl> weak) noexcept : weak_(std::move(weak)) {}

    [[nodiscard]] std::shared_ptr<const RecordDecl> lock() const noexcept {
        return strong_ ? strong_ : weak_.lock();
    }

    [[nodiscard]] bool expired() const noexcept {
        return !strong_ && weak_.expired();
    }

private:
    std::shared_ptr<const RecordDecl> strong_;
    std::weak_ptr<const RecordDecl> weak_;
};

class Type;

struct PrimitiveType {
    PrimitiveKind kind = PrimitiveKind::Void;
    bool operator==(const PrimitiveType&) const noexcept = default;
};

struct PointerType {
    std::shared_ptr<const TypeNode> pointee;
};

struct ReferenceType {
    RefKind kind = RefKind::LValue;
    std::shared_ptr<const TypeNode> pointee;
};

struct ArrayType {
    std::shared_ptr<const TypeNode> element;
    std::size_t count = 0;
};

struct RecordType {
    RecordRef ref;
};

struct FunctionType {
    std::shared_ptr<const TypeNode> return_type;
    std::vector<std::shared_ptr<const TypeNode>> params;
    bool is_variadic = false;
};

using TypePayload = std::variant<
    PrimitiveType,
    PointerType,
    ReferenceType,
    ArrayType,
    RecordType,
    FunctionType>;

struct TypeNode {
    TypePayload payload;
    CvQualifiers cv{};
};

/// Value-semantic handle representing any C++ ABI type.
class Type {
public:
    Type() : node_(std::make_shared<TypeNode>(TypeNode{PrimitiveType{PrimitiveKind::Void}, {}})) {}
    explicit Type(std::shared_ptr<const TypeNode> node) noexcept
        : node_(node ? std::move(node) : void_t().node_) {}

    // Fundamental factories
    [[nodiscard]] static Type primitive(PrimitiveKind kind, CvQualifiers cv = {}) {
        return Type(std::make_shared<TypeNode>(TypeNode{PrimitiveType{kind}, cv}));
    }
    [[nodiscard]] static Type void_t() { return primitive(PrimitiveKind::Void); }
    [[nodiscard]] static Type bool_t() { return primitive(PrimitiveKind::Bool); }
    [[nodiscard]] static Type char_t() { return primitive(PrimitiveKind::Char); }
    [[nodiscard]] static Type i8() { return primitive(PrimitiveKind::I8); }
    [[nodiscard]] static Type i16() { return primitive(PrimitiveKind::I16); }
    [[nodiscard]] static Type i32() { return primitive(PrimitiveKind::I32); }
    [[nodiscard]] static Type i64() { return primitive(PrimitiveKind::I64); }
    [[nodiscard]] static Type u8() { return primitive(PrimitiveKind::U8); }
    [[nodiscard]] static Type u16() { return primitive(PrimitiveKind::U16); }
    [[nodiscard]] static Type u32() { return primitive(PrimitiveKind::U32); }
    [[nodiscard]] static Type u64() { return primitive(PrimitiveKind::U64); }
    [[nodiscard]] static Type f32() { return primitive(PrimitiveKind::F32); }
    [[nodiscard]] static Type f64() { return primitive(PrimitiveKind::F64); }
    [[nodiscard]] static Type usize() { return primitive(PrimitiveKind::USize); }
    [[nodiscard]] static Type isize() { return primitive(PrimitiveKind::ISize); }
    [[nodiscard]] static Type long_t() { return primitive(PrimitiveKind::Long); }
    [[nodiscard]] static Type ulong_t() { return primitive(PrimitiveKind::ULong); }
    [[nodiscard]] static Type long_long() { return primitive(PrimitiveKind::LongLong); }
    [[nodiscard]] static Type ulong_long() { return primitive(PrimitiveKind::ULongLong); }
    [[nodiscard]] static Type wchar_t_() { return primitive(PrimitiveKind::WChar); }

    // Compound factories
    [[nodiscard]] static Type pointer(const Type& pointee, CvQualifiers cv = {}) {
        return Type(std::make_shared<TypeNode>(TypeNode{PointerType{pointee.node_}, cv}));
    }
    [[nodiscard]] static Type lvalue_ref(const Type& pointee) {
        return Type(std::make_shared<TypeNode>(TypeNode{ReferenceType{RefKind::LValue, pointee.node_}, {}}));
    }
    [[nodiscard]] static Type rvalue_ref(const Type& pointee) {
        return Type(std::make_shared<TypeNode>(TypeNode{ReferenceType{RefKind::RValue, pointee.node_}, {}}));
    }
    [[nodiscard]] static Type array(const Type& element, std::size_t count, CvQualifiers cv = {}) {
        return Type(std::make_shared<TypeNode>(TypeNode{ArrayType{element.node_, count}, cv}));
    }
    [[nodiscard]] static Type record(std::shared_ptr<const RecordDecl> decl, CvQualifiers cv = {}) {
        return Type(std::make_shared<TypeNode>(TypeNode{RecordType{RecordRef(std::move(decl))}, cv}));
    }
    [[nodiscard]] static Type weak_record(std::weak_ptr<const RecordDecl> decl, CvQualifiers cv = {}) {
        return Type(std::make_shared<TypeNode>(TypeNode{RecordType{RecordRef(std::move(decl))}, cv}));
    }
    [[nodiscard]] static Type function(const Type& ret, std::vector<Type> params, bool is_variadic = false) {
        std::vector<std::shared_ptr<const TypeNode>> param_nodes;
        param_nodes.reserve(params.size());
        for (const auto& p : params) {
            param_nodes.push_back(p.node_);
        }
        return Type(std::make_shared<TypeNode>(
            TypeNode{FunctionType{ret.node_, std::move(param_nodes), is_variadic}, {}}));
    }

    // Qualifier transformations
    [[nodiscard]] static Type with_cv(const Type& base, CvQualifiers extra_cv) {
        if (base.is_reference() || base.is_function()) {
            return base; // Top-level cv qualifiers do not apply to references or function types.
        }
        if (extra_cv.empty()) {
            return base;
        }
        TypeNode copy = *base.node_;
        copy.cv = copy.cv.merged(extra_cv);
        return Type(std::make_shared<TypeNode>(std::move(copy)));
    }
    [[nodiscard]] static Type const_(const Type& base) {
        return with_cv(base, CvQualifiers{true, false});
    }
    [[nodiscard]] static Type volatile_(const Type& base) {
        return with_cv(base, CvQualifiers{false, true});
    }
    [[nodiscard]] Type unqualified() const {
        if (node_->cv.empty()) {
            return *this;
        }
        TypeNode copy = *node_;
        copy.cv = {};
        return Type(std::make_shared<TypeNode>(std::move(copy)));
    }

    // Queries
    [[nodiscard]] const std::shared_ptr<const TypeNode>& node() const noexcept { return node_; }
    [[nodiscard]] CvQualifiers cv() const noexcept { return node_->cv; }
    [[nodiscard]] bool is_primitive() const noexcept { return std::holds_alternative<PrimitiveType>(node_->payload); }
    [[nodiscard]] bool is_void() const noexcept {
        if (const auto* p = std::get_if<PrimitiveType>(&node_->payload)) {
            return p->kind == PrimitiveKind::Void;
        }
        return false;
    }
    [[nodiscard]] bool is_pointer() const noexcept { return std::holds_alternative<PointerType>(node_->payload); }
    [[nodiscard]] bool is_reference() const noexcept { return std::holds_alternative<ReferenceType>(node_->payload); }
    [[nodiscard]] bool is_lvalue_ref() const noexcept {
        if (const auto* r = std::get_if<ReferenceType>(&node_->payload)) {
            return r->kind == RefKind::LValue;
        }
        return false;
    }
    [[nodiscard]] bool is_rvalue_ref() const noexcept {
        if (const auto* r = std::get_if<ReferenceType>(&node_->payload)) {
            return r->kind == RefKind::RValue;
        }
        return false;
    }
    [[nodiscard]] bool is_array() const noexcept { return std::holds_alternative<ArrayType>(node_->payload); }
    [[nodiscard]] bool is_record() const noexcept { return std::holds_alternative<RecordType>(node_->payload); }
    [[nodiscard]] bool is_function() const noexcept { return std::holds_alternative<FunctionType>(node_->payload); }

    [[nodiscard]] std::shared_ptr<const RecordDecl> as_record() const noexcept {
        if (const auto* r = std::get_if<RecordType>(&node_->payload)) {
            return r->ref.lock();
        }
        return nullptr;
    }

    [[nodiscard]] Type pointee() const {
        if (const auto* p = std::get_if<PointerType>(&node_->payload)) {
            return Type(p->pointee);
        }
        if (const auto* r = std::get_if<ReferenceType>(&node_->payload)) {
            return Type(r->pointee);
        }
        return void_t();
    }

    [[nodiscard]] bool operator==(const Type& other) const noexcept;

private:
    std::shared_ptr<const TypeNode> node_;
};

struct FieldDecl {
    std::string name;
    Type type;
    AccessSpecifier access = AccessSpecifier::Public;
};

/// Template instantiation argument: type, integral constant, or pointer non-type argument.
struct TemplateArg {
    enum class Kind {
        Type,
        Int,
        Pointer
    };

    Kind kind = Kind::Type;
    Type type = Type::void_t();
    std::int64_t int_value = 0;
    std::string pointer_symbol;
    std::vector<ScopeEntry> pointer_scopes;
    bool pointer_is_null = false;
    bool pointer_symbol_is_mangled = false;

    [[nodiscard]] static TemplateArg type_arg(Type t) {
        TemplateArg arg;
        arg.kind = Kind::Type;
        arg.type = std::move(t);
        return arg;
    }

    [[nodiscard]] static TemplateArg int_arg(std::int64_t value, Type int_type = Type::i32()) {
        TemplateArg arg;
        arg.kind = Kind::Int;
        arg.type = std::move(int_type);
        arg.int_value = value;
        return arg;
    }

    [[nodiscard]] static TemplateArg null_ptr_arg(Type ptr_type) {
        TemplateArg arg;
        arg.kind = Kind::Pointer;
        arg.type = std::move(ptr_type);
        arg.pointer_is_null = true;
        return arg;
    }

    [[nodiscard]] static TemplateArg ptr_arg(
        std::string symbol,
        Type ptr_type,
        std::vector<ScopeEntry> scopes = {},
        bool already_mangled = false) {
        TemplateArg arg;
        arg.kind = Kind::Pointer;
        arg.type = std::move(ptr_type);
        arg.pointer_symbol = std::move(symbol);
        arg.pointer_scopes = std::move(scopes);
        arg.pointer_is_null = false;
        arg.pointer_symbol_is_mangled = already_mangled;
        return arg;
    }

    [[nodiscard]] bool operator==(const TemplateArg& other) const noexcept {
        if (kind != other.kind || !(type == other.type)) {
            return false;
        }
        switch (kind) {
        case Kind::Type:
            return true;
        case Kind::Int:
            return int_value == other.int_value;
        case Kind::Pointer:
            return pointer_is_null == other.pointer_is_null &&
                   pointer_symbol_is_mangled == other.pointer_symbol_is_mangled &&
                   pointer_symbol == other.pointer_symbol &&
                   pointer_scopes == other.pointer_scopes;
        }
        return false;
    }
};

/// Direct base class specifier supporting non-virtual and virtual inheritance.
struct BaseSpecifier {
    std::shared_ptr<const RecordDecl> base;
    AccessSpecifier access = AccessSpecifier::Public;
    bool is_virtual = false;
};

struct MethodDecl {
    std::string name;
    FunctionKind kind = FunctionKind::Member;
    Type return_type = Type::void_t();
    std::vector<Type> params;
    CvQualifiers this_cv{};
    RefQualifier ref_qualifier = RefQualifier::None;
    AccessSpecifier access = AccessSpecifier::Public;
    bool is_virtual = false;
    bool is_override = false;
    bool is_pure_virtual = false;
    bool is_user_provided = true;
    bool is_variadic = false;
    std::optional<OperatorKind> op_kind;
    std::vector<TemplateArg> template_args;

    MethodDecl() = default;

    MethodDecl(
        std::string method_name,
        FunctionKind method_kind,
        Type ret = Type::void_t(),
        std::vector<Type> param_types = {},
        CvQualifiers cv = {},
        RefQualifier ref_q = RefQualifier::None,
        AccessSpecifier acc = AccessSpecifier::Public,
        bool virt = false,
        bool ovr = false,
        bool pure_virt = false,
        bool user_prov = true,
        bool variadic = false,
        std::optional<OperatorKind> op = std::nullopt,
        std::vector<TemplateArg> targs = {})
        : name(std::move(method_name)),
          kind(method_kind),
          return_type(std::move(ret)),
          params(std::move(param_types)),
          this_cv(cv),
          ref_qualifier(ref_q),
          access(acc),
          is_virtual(virt),
          is_override(ovr),
          is_pure_virtual(pure_virt),
          is_user_provided(user_prov),
          is_variadic(variadic),
          op_kind(op),
          template_args(std::move(targs)) {}

    [[nodiscard]] bool same_virtual_signature(const MethodDecl& other) const noexcept {
        if (name != other.name || op_kind != other.op_kind ||
            template_args != other.template_args || this_cv != other.this_cv ||
            ref_qualifier != other.ref_qualifier || is_variadic != other.is_variadic ||
            params.size() != other.params.size()) {
            return false;
        }
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (!(params[i] == other.params[i])) {
                return false;
            }
        }
        return true;
    }
};

struct RecordSpecialMembers {
    bool has_non_trivial_ctor = false;
    bool has_non_trivial_copy_ctor = false;
    bool has_non_trivial_move_ctor = false;
    bool has_non_trivial_dtor = false;
    bool has_virtual_dtor = false;
};

/// AST description of a C++ struct, class, or union.
struct RecordDecl : public std::enable_shared_from_this<RecordDecl> {
    RecordKind kind = RecordKind::Struct;
    std::vector<ScopeEntry> scopes;
    std::string name;
    std::shared_ptr<const RecordDecl> base;
    AccessSpecifier base_access = AccessSpecifier::Public;
    std::vector<BaseSpecifier> bases;
    std::vector<TemplateArg> template_args;
    std::vector<FieldDecl> fields;
    std::vector<MethodDecl> methods;
    RecordSpecialMembers special_members{};

    [[nodiscard]] static std::shared_ptr<RecordDecl> create(
        std::string record_name,
        RecordKind record_kind = RecordKind::Struct,
        std::vector<ScopeEntry> scope_path = {}) {
        auto decl = std::make_shared<RecordDecl>();
        decl->kind = record_kind;
        decl->scopes = std::move(scope_path);
        decl->name = std::move(record_name);
        return decl;
    }

    [[nodiscard]] static std::shared_ptr<RecordDecl> create_template(
        std::string record_name,
        std::vector<TemplateArg> targs,
        RecordKind record_kind = RecordKind::Struct,
        std::vector<ScopeEntry> scope_path = {}) {
        auto decl = create(std::move(record_name), record_kind, std::move(scope_path));
        decl->template_args = std::move(targs);
        return decl;
    }

    [[nodiscard]] std::vector<BaseSpecifier> effective_bases() const {
        if (!bases.empty()) {
            return bases;
        }
        if (base) {
            return {BaseSpecifier{base, base_access, false}};
        }
        return {};
    }

    void add_base(
        std::shared_ptr<const RecordDecl> base_decl,
        bool is_virtual = false,
        AccessSpecifier access = AccessSpecifier::Public) {
        if (base_decl) {
            bases.push_back(BaseSpecifier{std::move(base_decl), access, is_virtual});
        }
    }

    [[nodiscard]] std::vector<ScopeEntry> full_scope_path() const {
        std::vector<ScopeEntry> path = scopes;
        path.push_back(ScopeEntry{name, ScopeKind::Record});
        return path;
    }

    /// Adds a field, automatically weakening any self-references to avoid shared_ptr cycles.
    void add_field(std::string field_name, const Type& field_type,
                   AccessSpecifier field_access = AccessSpecifier::Public);

    /// Adds a method, automatically weakening any self-references to avoid shared_ptr cycles.
    void add_method(MethodDecl method);

    [[nodiscard]] bool has_own_virtual_functions() const noexcept {
        if (special_members.has_virtual_dtor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.is_virtual) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool has_virtual_bases() const noexcept {
        for (const auto& b : effective_bases()) {
            if (b.is_virtual || (b.base && b.base->has_virtual_bases())) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool is_polymorphic() const noexcept {
        if (has_own_virtual_functions()) {
            return true;
        }
        for (const auto& b : effective_bases()) {
            if (b.base && b.base->is_polymorphic()) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool has_virtual_destructor() const noexcept {
        if (special_members.has_virtual_dtor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.kind == FunctionKind::Destructor && m.is_virtual) {
                return true;
            }
        }
        for (const auto& b : effective_bases()) {
            if (b.base && b.base->has_virtual_destructor()) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool has_non_trivial_ctor() const noexcept {
        if (special_members.has_non_trivial_ctor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.kind == FunctionKind::Constructor && m.is_user_provided) {
                return true;
            }
        }
        for (const auto& b : effective_bases()) {
            if (b.is_virtual || (b.base && b.base->has_non_trivial_ctor())) {
                return true;
            }
        }
        return any_field_record([](const RecordDecl& r) { return r.has_non_trivial_ctor(); });
    }

    [[nodiscard]] bool has_non_trivial_copy_ctor() const noexcept {
        if (special_members.has_non_trivial_copy_ctor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.kind == FunctionKind::Constructor && m.is_user_provided && m.params.size() == 1 &&
                m.params[0].is_lvalue_ref()) {
                const auto rec = m.params[0].pointee().as_record();
                if (rec && same_nominal_identity(*rec)) {
                    return true;
                }
            }
        }
        for (const auto& b : effective_bases()) {
            if (b.is_virtual || (b.base && b.base->has_non_trivial_copy_ctor())) {
                return true;
            }
        }
        return any_field_record([](const RecordDecl& r) { return r.has_non_trivial_copy_ctor(); });
    }

    [[nodiscard]] bool has_non_trivial_move_ctor() const noexcept {
        if (special_members.has_non_trivial_move_ctor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.kind == FunctionKind::Constructor && m.is_user_provided && m.params.size() == 1 &&
                m.params[0].is_rvalue_ref()) {
                const auto rec = m.params[0].pointee().as_record();
                if (rec && same_nominal_identity(*rec)) {
                    return true;
                }
            }
        }
        for (const auto& b : effective_bases()) {
            if (b.is_virtual || (b.base && b.base->has_non_trivial_move_ctor())) {
                return true;
            }
        }
        return any_field_record([](const RecordDecl& r) { return r.has_non_trivial_move_ctor(); });
    }

    [[nodiscard]] bool has_non_trivial_dtor() const noexcept {
        if (special_members.has_non_trivial_dtor || special_members.has_virtual_dtor) {
            return true;
        }
        for (const auto& m : methods) {
            if (m.kind == FunctionKind::Destructor && m.is_user_provided) {
                return true;
            }
        }
        for (const auto& b : effective_bases()) {
            if (b.base && b.base->has_non_trivial_dtor()) {
                return true;
            }
        }
        return any_field_record([](const RecordDecl& r) { return r.has_non_trivial_dtor(); });
    }

    [[nodiscard]] bool is_trivial_for_calls_itanium() const noexcept {
        return !has_non_trivial_copy_ctor() && !has_non_trivial_move_ctor() && !has_non_trivial_dtor();
    }

    [[nodiscard]] bool is_msvc_pod_for_return() const noexcept {
        if (!effective_bases().empty() || is_polymorphic() || has_non_trivial_ctor() ||
            has_non_trivial_copy_ctor() || has_non_trivial_move_ctor() || has_non_trivial_dtor()) {
            return false;
        }
        for (const auto& f : fields) {
            if (f.access != AccessSpecifier::Public) {
                return false;
            }
            if (f.type.is_reference()) {
                return false;
            }
            if (const auto rec = unwrap_array_record(f.type)) {
                if (!rec->is_msvc_pod_for_return()) {
                    return false;
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool is_pod_for_layout_itanium() const noexcept {
        if (kind == RecordKind::Union) {
            return !has_non_trivial_ctor() && !has_non_trivial_copy_ctor() &&
                   !has_non_trivial_move_ctor() && !has_non_trivial_dtor();
        }
        if (!effective_bases().empty() || is_polymorphic() || has_non_trivial_ctor() ||
            has_non_trivial_copy_ctor() || has_non_trivial_move_ctor() || has_non_trivial_dtor()) {
            return false;
        }
        for (const auto& f : fields) {
            if (f.access != AccessSpecifier::Public || f.type.is_reference()) {
                return false;
            }
            if (const auto rec = unwrap_array_record(f.type)) {
                if (!rec->is_pod_for_layout_itanium()) {
                    return false;
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool same_nominal_identity(const RecordDecl& other) const noexcept {
        return this == &other ||
               (kind == other.kind && scopes == other.scopes && name == other.name &&
                template_args == other.template_args);
    }

private:
    [[nodiscard]] static std::shared_ptr<const RecordDecl> unwrap_array_record(const Type& t) noexcept {
        std::shared_ptr<const TypeNode> cur = t.node();
        while (cur) {
            if (const auto* arr = std::get_if<ArrayType>(&cur->payload)) {
                cur = arr->element;
            } else if (const auto* rec = std::get_if<RecordType>(&cur->payload)) {
                return rec->ref.lock();
            } else {
                return nullptr;
            }
        }
        return nullptr;
    }

    template <typename Pred>
    [[nodiscard]] bool any_field_record(Pred&& pred) const noexcept {
        for (const auto& f : fields) {
            if (const auto rec = unwrap_array_record(f.type)) {
                if (pred(*rec)) {
                    return true;
                }
            }
        }
        return false;
    }
};

namespace detail {

[[nodiscard]] inline std::shared_ptr<const TypeNode> weaken_self_refs(
    const std::shared_ptr<const TypeNode>& node,
    const RecordDecl* self) {
    if (!node || !self) {
        return node;
    }
    if (const auto* ptr = std::get_if<PointerType>(&node->payload)) {
        auto inner = weaken_self_refs(ptr->pointee, self);
        if (inner == ptr->pointee) {
            return node;
        }
        return std::make_shared<TypeNode>(TypeNode{PointerType{std::move(inner)}, node->cv});
    }
    if (const auto* ref = std::get_if<ReferenceType>(&node->payload)) {
        auto inner = weaken_self_refs(ref->pointee, self);
        if (inner == ref->pointee) {
            return node;
        }
        return std::make_shared<TypeNode>(TypeNode{ReferenceType{ref->kind, std::move(inner)}, node->cv});
    }
    if (const auto* arr = std::get_if<ArrayType>(&node->payload)) {
        auto inner = weaken_self_refs(arr->element, self);
        if (inner == arr->element) {
            return node;
        }
        return std::make_shared<TypeNode>(TypeNode{ArrayType{std::move(inner), arr->count}, node->cv});
    }
    if (const auto* rec = std::get_if<RecordType>(&node->payload)) {
        auto locked = rec->ref.lock();
        if (locked.get() == self) {
            return std::make_shared<TypeNode>(
                TypeNode{RecordType{RecordRef(std::weak_ptr<const RecordDecl>(locked))}, node->cv});
        }
        return node;
    }
    if (const auto* fn = std::get_if<FunctionType>(&node->payload)) {
        bool changed = false;
        auto new_ret = weaken_self_refs(fn->return_type, self);
        changed = (new_ret != fn->return_type);
        std::vector<std::shared_ptr<const TypeNode>> new_params;
        new_params.reserve(fn->params.size());
        for (const auto& p : fn->params) {
            auto np = weaken_self_refs(p, self);
            if (np != p) {
                changed = true;
            }
            new_params.push_back(std::move(np));
        }
        if (!changed) {
            return node;
        }
        return std::make_shared<TypeNode>(
            TypeNode{FunctionType{std::move(new_ret), std::move(new_params), fn->is_variadic}, node->cv});
    }
    return node;
}

[[nodiscard]] inline bool equal_type_nodes(const TypeNode& a, const TypeNode& b) noexcept {
    if (a.cv != b.cv || a.payload.index() != b.payload.index()) {
        return false;
    }
    if (const auto* pa = std::get_if<PrimitiveType>(&a.payload)) {
        return *pa == std::get<PrimitiveType>(b.payload);
    }
    if (const auto* pa = std::get_if<PointerType>(&a.payload)) {
        const auto& pb = std::get<PointerType>(b.payload);
        return equal_type_nodes(*pa->pointee, *pb.pointee);
    }
    if (const auto* ra = std::get_if<ReferenceType>(&a.payload)) {
        const auto& rb = std::get<ReferenceType>(b.payload);
        return ra->kind == rb.kind && equal_type_nodes(*ra->pointee, *rb.pointee);
    }
    if (const auto* aa = std::get_if<ArrayType>(&a.payload)) {
        const auto& ab = std::get<ArrayType>(b.payload);
        return aa->count == ab.count && equal_type_nodes(*aa->element, *ab.element);
    }
    if (const auto* rca = std::get_if<RecordType>(&a.payload)) {
        const auto& rcb = std::get<RecordType>(b.payload);
        auto da = rca->ref.lock();
        auto db = rcb.ref.lock();
        if (!da || !db) {
            return da == db;
        }
        return da->same_nominal_identity(*db);
    }
    if (const auto* fa = std::get_if<FunctionType>(&a.payload)) {
        const auto& fb = std::get<FunctionType>(b.payload);
        if (fa->is_variadic != fb.is_variadic || fa->params.size() != fb.params.size()) {
            return false;
        }
        if (!equal_type_nodes(*fa->return_type, *fb.return_type)) {
            return false;
        }
        for (std::size_t i = 0; i < fa->params.size(); ++i) {
            if (!equal_type_nodes(*fa->params[i], *fb.params[i])) {
                return false;
            }
        }
        return true;
    }
    return false;
}

} // namespace detail

inline bool Type::operator==(const Type& other) const noexcept {
    if (node_ == other.node_) {
        return true;
    }
    if (!node_ || !other.node_) {
        return false;
    }
    return detail::equal_type_nodes(*node_, *other.node_);
}

inline void RecordDecl::add_field(std::string field_name, const Type& field_type, AccessSpecifier field_access) {
    Type safe_type(detail::weaken_self_refs(field_type.node(), this));
    fields.push_back(FieldDecl{std::move(field_name), std::move(safe_type), field_access});
}

inline void RecordDecl::add_method(MethodDecl method) {
    method.return_type = Type(detail::weaken_self_refs(method.return_type.node(), this));
    for (auto& p : method.params) {
        p = Type(detail::weaken_self_refs(p.node(), this));
    }
    for (auto& ta : method.template_args) {
        ta.type = Type(detail::weaken_self_refs(ta.type.node(), this));
    }
    methods.push_back(std::move(method));
}

/// Complete function or method call signature used by manglers, calling convention, and AbiContext.
struct FunctionDecl {
    FunctionKind kind = FunctionKind::Free;
    std::vector<ScopeEntry> scopes;
    std::shared_ptr<const RecordDecl> owner;
    std::string name;
    Type return_type = Type::void_t();
    std::vector<Type> params;
    CvQualifiers this_cv{};
    RefQualifier ref_qualifier = RefQualifier::None;
    AccessSpecifier access = AccessSpecifier::Public;
    bool is_virtual = false;
    bool is_variadic = false;
    CtorDtorVariant ctor_dtor_variant = CtorDtorVariant::Complete;
    std::optional<OperatorKind> op_kind;
    std::vector<TemplateArg> template_args;

    [[nodiscard]] static FunctionDecl free(
        std::string fn_name,
        Type ret,
        std::vector<Type> param_types = {},
        std::vector<ScopeEntry> scope_path = {},
        bool variadic = false) {
        FunctionDecl fd;
        fd.kind = FunctionKind::Free;
        fd.scopes = std::move(scope_path);
        fd.name = std::move(fn_name);
        fd.return_type = std::move(ret);
        fd.params = std::move(param_types);
        fd.is_variadic = variadic;
        return fd;
    }

    [[nodiscard]] static FunctionDecl template_free(
        std::string fn_name,
        std::vector<TemplateArg> targs,
        Type ret,
        std::vector<Type> param_types = {},
        std::vector<ScopeEntry> scope_path = {},
        bool variadic = false) {
        FunctionDecl fd = free(std::move(fn_name), std::move(ret), std::move(param_types), std::move(scope_path), variadic);
        fd.template_args = std::move(targs);
        return fd;
    }

    [[nodiscard]] static FunctionDecl operator_fn(
        OperatorKind op,
        Type ret,
        std::vector<Type> param_types = {},
        std::shared_ptr<const RecordDecl> owner_record = nullptr,
        CvQualifiers this_cv = {},
        AccessSpecifier access = AccessSpecifier::Public,
        bool is_virtual = false,
        bool is_static = false) {
        FunctionDecl fd;
        if (owner_record) {
            fd.kind = is_static ? FunctionKind::StaticMember : FunctionKind::Member;
            fd.owner = std::move(owner_record);
        } else {
            fd.kind = FunctionKind::Free;
        }
        fd.op_kind = op;
        fd.return_type = std::move(ret);
        fd.params = std::move(param_types);
        fd.this_cv = this_cv;
        fd.access = access;
        fd.is_virtual = is_virtual;
        return fd;
    }

    [[nodiscard]] static FunctionDecl from_method(
        std::shared_ptr<const RecordDecl> owner_record,
        const MethodDecl& method,
        CtorDtorVariant variant = CtorDtorVariant::Complete) {
        FunctionDecl fd;
        fd.kind = method.kind;
        fd.owner = std::move(owner_record);
        fd.name = method.name;
        fd.return_type = method.return_type;
        fd.params = method.params;
        fd.this_cv = method.this_cv;
        fd.ref_qualifier = method.ref_qualifier;
        fd.access = method.access;
        fd.is_virtual = method.is_virtual;
        fd.is_variadic = method.is_variadic;
        fd.ctor_dtor_variant = variant;
        fd.op_kind = method.op_kind;
        fd.template_args = method.template_args;
        return fd;
    }
};

} // namespace cppabi

#endif // CPPABI_TYPES_HPP
