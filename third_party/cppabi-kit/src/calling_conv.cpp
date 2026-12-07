#include "cppabi/calling_conv.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace cppabi {
namespace {

constexpr std::size_t kPointerSize = 8;
constexpr std::size_t kPointerAlign = 8;
constexpr std::size_t kWin64ShadowBytes = 32;

[[nodiscard]] constexpr std::size_t align_up(std::size_t value, std::size_t align) noexcept {
    if (align <= 1) {
        return value;
    }
    const std::size_t rem = value % align;
    return rem == 0 ? value : (value + (align - rem));
}

[[nodiscard]] constexpr bool is_win64_by_value_size(std::size_t size) noexcept {
    return size == 1 || size == 2 || size == 4 || size == 8;
}

[[nodiscard]] constexpr bool is_sse_primitive(PrimitiveKind kind) noexcept {
    return kind == PrimitiveKind::F32 || kind == PrimitiveKind::F64;
}

enum class EightbyteClass {
    NoClass,
    Integer,
    Sse
};

[[nodiscard]] constexpr EightbyteClass merge_eightbyte(EightbyteClass a, EightbyteClass b) noexcept {
    if (a == b) {
        return a;
    }
    if (a == EightbyteClass::NoClass) {
        return b;
    }
    if (b == EightbyteClass::NoClass) {
        return a;
    }
    if (a == EightbyteClass::Integer || b == EightbyteClass::Integer) {
        return EightbyteClass::Integer;
    }
    return EightbyteClass::Sse;
}

void classify_sysv_aggregate(
    const Type& type,
    std::size_t base_offset,
    LayoutKind layout_kind,
    DataModel data_model,
    std::array<EightbyteClass, 2>& eightbytes) {
    const TypeNode& node = *type.node();
    if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
        if (prim->kind == PrimitiveKind::Void) {
            return;
        }
        const std::size_t sz = primitive_size(prim->kind, data_model);
        const EightbyteClass cls = is_sse_primitive(prim->kind) ? EightbyteClass::Sse : EightbyteClass::Integer;
        const std::size_t start_eb = base_offset / 8;
        const std::size_t end_eb = (sz > 0) ? ((base_offset + sz - 1) / 8) : start_eb;
        for (std::size_t eb = start_eb; eb <= end_eb && eb < eightbytes.size(); ++eb) {
            eightbytes[eb] = merge_eightbyte(eightbytes[eb], cls);
        }
        return;
    }

    if (std::holds_alternative<PointerType>(node.payload) ||
        std::holds_alternative<ReferenceType>(node.payload) ||
        std::holds_alternative<FunctionType>(node.payload)) {
        const std::size_t eb = base_offset / 8;
        if (eb < eightbytes.size()) {
            eightbytes[eb] = merge_eightbyte(eightbytes[eb], EightbyteClass::Integer);
        }
        return;
    }

    if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
        const Type elem_type(arr->element);
        const auto [elem_sz, elem_al] = compute_type_size_align(elem_type, layout_kind, data_model);
        (void)elem_al;
        for (std::size_t i = 0; i < arr->count; ++i) {
            classify_sysv_aggregate(elem_type, base_offset + i * elem_sz, layout_kind, data_model, eightbytes);
        }
        return;
    }

    if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
        const auto decl = rec->ref.lock();
        if (!decl) {
            return;
        }
        const ClassLayout layout = compute_class_layout(*decl, layout_kind, data_model);
        if (layout.has_vptr) {
            const std::size_t eb = (base_offset + layout.vptr_offset) / 8;
            if (eb < eightbytes.size()) {
                eightbytes[eb] = merge_eightbyte(eightbytes[eb], EightbyteClass::Integer);
            }
        }
        for (const auto& bl : layout.base_layouts) {
            if (!bl.is_virtual && bl.base_decl) {
                classify_sysv_aggregate(
                    Type::record(bl.base_decl),
                    base_offset + bl.offset,
                    layout_kind,
                    data_model,
                    eightbytes);
            }
        }
        for (const auto& field : layout.fields) {
            classify_sysv_aggregate(field.type, base_offset + field.offset, layout_kind, data_model, eightbytes);
        }
    }
}

[[nodiscard]] bool has_implicit_this(const FunctionDecl& fn) noexcept {
    return fn.kind == FunctionKind::Member ||
           fn.kind == FunctionKind::Constructor ||
           fn.kind == FunctionKind::Destructor;
}

[[nodiscard]] Type make_this_pointer_type(const FunctionDecl& fn) {
    if (!fn.owner) {
        throw std::invalid_argument("Non-static method/constructor/destructor requires non-null owner");
    }
    return Type::pointer(Type::with_cv(Type::record(fn.owner), fn.this_cv));
}

[[nodiscard]] ReturnLocation compute_sysv_return(
    const FunctionDecl& fn,
    LayoutKind layout_kind,
    DataModel data_model) {
    ReturnLocation ret;
    if (fn.kind == FunctionKind::Constructor || fn.kind == FunctionKind::Destructor) {
        ret.kind = ReturnKind::Void;
        ret.type = Type::void_t();
        return ret;
    }

    ret.type = fn.return_type;
    if (fn.return_type.is_void()) {
        ret.kind = ReturnKind::Void;
        return ret;
    }

    const auto [sz, al] = compute_type_size_align(fn.return_type, layout_kind, data_model);
    ret.size = sz;
    ret.alignment = al;

    const TypeNode& node = *fn.return_type.node();
    if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
        ret.kind = ReturnKind::DirectRegister;
        ret.registers.push_back(is_sse_primitive(prim->kind) ? Register::XMM0 : Register::RAX);
        return ret;
    }

    if (std::holds_alternative<PointerType>(node.payload) ||
        std::holds_alternative<ReferenceType>(node.payload) ||
        std::holds_alternative<FunctionType>(node.payload)) {
        ret.kind = ReturnKind::DirectRegister;
        ret.registers.push_back(Register::RAX);
        return ret;
    }

    if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
        const auto decl = rec->ref.lock();
        if (!decl) {
            throw std::invalid_argument("Return RecordType holds expired or null RecordDecl");
        }
        if (!decl->is_trivial_for_calls_itanium() || sz > 16) {
            ret.kind = ReturnKind::IndirectSRet;
            ret.uses_sret = true;
            ret.registers.push_back(Register::RAX);
            return ret;
        }

        std::array<EightbyteClass, 2> ebs{EightbyteClass::NoClass, EightbyteClass::NoClass};
        classify_sysv_aggregate(fn.return_type, 0, layout_kind, data_model, ebs);

        std::vector<EightbyteClass> active;
        for (EightbyteClass c : ebs) {
            if (c != EightbyteClass::NoClass) {
                active.push_back(c);
            }
        }
        if (active.empty()) {
            ret.kind = ReturnKind::Void;
            return ret;
        }

        std::size_t gp_used = 0;
        std::size_t xmm_used = 0;
        constexpr std::array<Register, 2> gp_ret{Register::RAX, Register::RDX};
        constexpr std::array<Register, 2> xmm_ret{Register::XMM0, Register::XMM1};
        for (EightbyteClass c : active) {
            if (c == EightbyteClass::Integer) {
                ret.registers.push_back(gp_ret[gp_used++]);
            } else {
                ret.registers.push_back(xmm_ret[xmm_used++]);
            }
        }
        ret.kind = (ret.registers.size() == 1) ? ReturnKind::DirectRegister : ReturnKind::DirectSplitRegisters;
        return ret;
    }

    ret.kind = ReturnKind::DirectRegister;
    ret.registers.push_back(Register::RAX);
    return ret;
}

[[nodiscard]] CallAbiInfo compute_sysv_call_abi(
    const FunctionDecl& fn,
    LayoutKind layout_kind,
    DataModel data_model) {
    CallAbiInfo info;
    info.calling_conv = CallingConvKind::SysVAMD64;
    info.shadow_space_bytes = 0;
    info.return_loc = compute_sysv_return(fn, layout_kind, data_model);

    constexpr std::array<Register, 6> gp_regs{
        Register::RDI, Register::RSI, Register::RDX, Register::RCX, Register::R8, Register::R9};
    constexpr std::array<Register, 8> xmm_regs{
        Register::XMM0, Register::XMM1, Register::XMM2, Register::XMM3,
        Register::XMM4, Register::XMM5, Register::XMM6, Register::XMM7};

    std::size_t gp_idx = 0;
    std::size_t xmm_idx = 0;
    std::size_t stack_cursor = 0;

    auto assign_gp_or_stack = [&](ArgLocation& arg, std::size_t slot_align) {
        if (gp_idx < gp_regs.size()) {
            arg.registers.push_back(gp_regs[gp_idx++]);
        } else {
            arg.is_on_stack = true;
            stack_cursor = align_up(stack_cursor, std::max<std::size_t>(8, slot_align));
            arg.stack_offset = stack_cursor;
            stack_cursor += 8;
        }
    };

    // System V AMD64 hidden parameter order: `sret` first, `this` second.
    if (info.return_loc.uses_sret) {
        ArgLocation sret;
        sret.role = ArgRole::SRet;
        sret.name = "__sret";
        sret.type = Type::pointer(fn.return_type);
        sret.kind = ArgPassingKind::DirectRegister;
        sret.size = kPointerSize;
        sret.alignment = kPointerAlign;
        assign_gp_or_stack(sret, kPointerAlign);
        if (sret.is_on_stack) {
            sret.kind = ArgPassingKind::Stack;
        }
        info.args.push_back(std::move(sret));
    }

    if (has_implicit_this(fn)) {
        ArgLocation this_arg;
        this_arg.role = ArgRole::This;
        this_arg.name = "this";
        this_arg.type = make_this_pointer_type(fn);
        this_arg.kind = ArgPassingKind::DirectRegister;
        this_arg.size = kPointerSize;
        this_arg.alignment = kPointerAlign;
        assign_gp_or_stack(this_arg, kPointerAlign);
        if (this_arg.is_on_stack) {
            this_arg.kind = ArgPassingKind::Stack;
        }
        info.args.push_back(std::move(this_arg));
    }

    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const Type& param_type = fn.params[i];
        const auto [sz, al] = compute_type_size_align(param_type, layout_kind, data_model);

        ArgLocation arg;
        arg.role = ArgRole::Explicit;
        arg.source_param_index = i;
        arg.name = "arg" + std::to_string(i);
        arg.type = param_type;
        arg.size = sz;
        arg.alignment = al;

        const TypeNode& node = *param_type.node();
        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            if (is_sse_primitive(prim->kind)) {
                if (xmm_idx < xmm_regs.size()) {
                    arg.kind = ArgPassingKind::DirectRegister;
                    arg.registers.push_back(xmm_regs[xmm_idx++]);
                } else {
                    arg.kind = ArgPassingKind::Stack;
                    arg.is_on_stack = true;
                    stack_cursor = align_up(stack_cursor, 8);
                    arg.stack_offset = stack_cursor;
                    stack_cursor += 8;
                }
            } else {
                assign_gp_or_stack(arg, al);
                arg.kind = arg.is_on_stack ? ArgPassingKind::Stack : ArgPassingKind::DirectRegister;
            }
        } else if (std::holds_alternative<PointerType>(node.payload) ||
                   std::holds_alternative<ReferenceType>(node.payload) ||
                   std::holds_alternative<FunctionType>(node.payload) ||
                   std::holds_alternative<ArrayType>(node.payload)) {
            // Decayed arrays/pointers/references pass as 64-bit GP value.
            arg.size = kPointerSize;
            arg.alignment = kPointerAlign;
            assign_gp_or_stack(arg, kPointerAlign);
            arg.kind = arg.is_on_stack ? ArgPassingKind::Stack : ArgPassingKind::DirectRegister;
        } else if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            if (!decl) {
                throw std::invalid_argument("Parameter RecordType holds expired or null RecordDecl");
            }
            if (!decl->is_trivial_for_calls_itanium()) {
                arg.kind = ArgPassingKind::IndirectByPointer;
                assign_gp_or_stack(arg, kPointerAlign);
            } else if (sz > 16) {
                arg.kind = ArgPassingKind::Stack;
                arg.is_on_stack = true;
                stack_cursor = align_up(stack_cursor, std::max<std::size_t>(8, al));
                arg.stack_offset = stack_cursor;
                stack_cursor += align_up(sz, 8);
            } else {
                std::array<EightbyteClass, 2> ebs{EightbyteClass::NoClass, EightbyteClass::NoClass};
                classify_sysv_aggregate(param_type, 0, layout_kind, data_model, ebs);

                std::vector<EightbyteClass> active;
                std::size_t need_gp = 0;
                std::size_t need_xmm = 0;
                for (EightbyteClass c : ebs) {
                    if (c == EightbyteClass::Integer) {
                        active.push_back(c);
                        ++need_gp;
                    } else if (c == EightbyteClass::Sse) {
                        active.push_back(c);
                        ++need_xmm;
                    }
                }

                if (active.empty()) {
                    arg.kind = ArgPassingKind::EmptyIgnored;
                } else if (gp_idx + need_gp <= gp_regs.size() && xmm_idx + need_xmm <= xmm_regs.size()) {
                    for (EightbyteClass c : active) {
                        if (c == EightbyteClass::Integer) {
                            arg.registers.push_back(gp_regs[gp_idx++]);
                        } else {
                            arg.registers.push_back(xmm_regs[xmm_idx++]);
                        }
                    }
                    arg.kind = (arg.registers.size() == 1)
                                   ? ArgPassingKind::DirectRegister
                                   : ArgPassingKind::DirectSplitRegisters;
                } else {
                    arg.kind = ArgPassingKind::Stack;
                    arg.is_on_stack = true;
                    stack_cursor = align_up(stack_cursor, std::max<std::size_t>(8, al));
                    arg.stack_offset = stack_cursor;
                    stack_cursor += align_up(sz, 8);
                }
            }
        }

        info.args.push_back(std::move(arg));
    }

    info.stack_bytes_used = stack_cursor;
    return info;
}

[[nodiscard]] ReturnLocation compute_win64_return(
    const FunctionDecl& fn,
    CallingConvKind cc,
    LayoutKind layout_kind,
    DataModel data_model) {
    ReturnLocation ret;
    if (fn.kind == FunctionKind::Constructor) {
        if (cc == CallingConvKind::Win64Msvc) {
            ret.kind = ReturnKind::DirectRegister;
            ret.type = make_this_pointer_type(fn);
            ret.registers.push_back(Register::RAX);
            ret.size = kPointerSize;
            ret.alignment = kPointerAlign;
        } else {
            ret.kind = ReturnKind::Void;
            ret.type = Type::void_t();
        }
        return ret;
    }

    if (fn.kind == FunctionKind::Destructor) {
        if (cc == CallingConvKind::Win64Msvc && fn.ctor_dtor_variant == CtorDtorVariant::Deleting) {
            ret.kind = ReturnKind::DirectRegister;
            ret.type = Type::pointer(Type::void_t());
            ret.registers.push_back(Register::RAX);
            ret.size = kPointerSize;
            ret.alignment = kPointerAlign;
        } else {
            ret.kind = ReturnKind::Void;
            ret.type = Type::void_t();
        }
        return ret;
    }

    ret.type = fn.return_type;
    if (fn.return_type.is_void()) {
        ret.kind = ReturnKind::Void;
        return ret;
    }

    const auto [sz, al] = compute_type_size_align(fn.return_type, layout_kind, data_model);
    ret.size = sz;
    ret.alignment = al;

    const TypeNode& node = *fn.return_type.node();
    if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
        ret.kind = ReturnKind::DirectRegister;
        ret.registers.push_back(is_sse_primitive(prim->kind) ? Register::XMM0 : Register::RAX);
        return ret;
    }

    if (std::holds_alternative<PointerType>(node.payload) ||
        std::holds_alternative<ReferenceType>(node.payload) ||
        std::holds_alternative<FunctionType>(node.payload)) {
        ret.kind = ReturnKind::DirectRegister;
        ret.registers.push_back(Register::RAX);
        return ret;
    }

    if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
        const auto decl = rec->ref.lock();
        if (!decl) {
            throw std::invalid_argument("Return RecordType holds expired or null RecordDecl");
        }

        bool return_in_rax = false;
        if (is_win64_by_value_size(sz)) {
            if (cc == CallingConvKind::Win64Msvc) {
                // MSVC x64: non-static member functions always return user-defined types via sret;
                // free/static functions return POD structs of size 1/2/4/8 in RAX.
                if (fn.kind != FunctionKind::Member && decl->is_msvc_pod_for_return()) {
                    return_in_rax = true;
                }
            } else {
                // MinGW x64: uses Itanium triviality rules and allows small POD member returns in RAX.
                if (decl->is_trivial_for_calls_itanium()) {
                    return_in_rax = true;
                }
            }
        }

        if (return_in_rax) {
            ret.kind = ReturnKind::DirectRegister;
            ret.registers.push_back(Register::RAX);
        } else {
            ret.kind = ReturnKind::IndirectSRet;
            ret.uses_sret = true;
            ret.registers.push_back(Register::RAX); // Win64 guarantees callee returns sret ptr in RAX.
        }
        return ret;
    }

    ret.kind = ReturnKind::DirectRegister;
    ret.registers.push_back(Register::RAX);
    return ret;
}

[[nodiscard]] CallAbiInfo compute_win64_call_abi(
    const FunctionDecl& fn,
    CallingConvKind cc,
    LayoutKind layout_kind,
    DataModel data_model) {
    CallAbiInfo info;
    info.calling_conv = cc;
    info.shadow_space_bytes = kWin64ShadowBytes;
    info.return_loc = compute_win64_return(fn, cc, layout_kind, data_model);

    constexpr std::array<Register, 4> gp_regs{Register::RCX, Register::RDX, Register::R8, Register::R9};
    constexpr std::array<Register, 4> xmm_regs{Register::XMM0, Register::XMM1, Register::XMM2, Register::XMM3};

    std::size_t slot_idx = 0;
    std::size_t stack_cursor = kWin64ShadowBytes;

    auto assign_positional = [&](ArgLocation& arg, bool is_sse, ArgPassingKind reg_kind) {
        if (slot_idx < 4) {
            arg.kind = reg_kind;
            arg.registers.push_back(is_sse ? xmm_regs[slot_idx] : gp_regs[slot_idx]);
        } else {
            arg.kind = (reg_kind == ArgPassingKind::IndirectByPointer)
                           ? ArgPassingKind::IndirectByPointer
                           : ArgPassingKind::Stack;
            arg.is_on_stack = true;
            arg.stack_offset = stack_cursor;
            stack_cursor += 8;
        }
        ++slot_idx;
    };

    // Windows x64 hidden parameter order: `this` comes FIRST (RCX), `sret` comes SECOND (RDX).
    if (has_implicit_this(fn)) {
        ArgLocation this_arg;
        this_arg.role = ArgRole::This;
        this_arg.name = "this";
        this_arg.type = make_this_pointer_type(fn);
        this_arg.size = kPointerSize;
        this_arg.alignment = kPointerAlign;
        assign_positional(this_arg, /*is_sse=*/false, ArgPassingKind::DirectRegister);
        info.args.push_back(std::move(this_arg));
    }

    if (info.return_loc.uses_sret) {
        ArgLocation sret;
        sret.role = ArgRole::SRet;
        sret.name = "__sret";
        sret.type = Type::pointer(fn.return_type);
        sret.size = kPointerSize;
        sret.alignment = kPointerAlign;
        assign_positional(sret, /*is_sse=*/false, ArgPassingKind::DirectRegister);
        info.args.push_back(std::move(sret));
    }

    // Scalar deleting destructor in MSVC takes an implicit `unsigned int __flags` parameter.
    std::vector<Type> effective_params = fn.params;
    if (cc == CallingConvKind::Win64Msvc && fn.kind == FunctionKind::Destructor &&
        fn.ctor_dtor_variant == CtorDtorVariant::Deleting && effective_params.empty()) {
        effective_params.push_back(Type::u32());
    }

    for (std::size_t i = 0; i < effective_params.size(); ++i) {
        const Type& param_type = effective_params[i];
        const auto [sz, al] = compute_type_size_align(param_type, layout_kind, data_model);

        ArgLocation arg;
        arg.role = ArgRole::Explicit;
        arg.source_param_index = i;
        arg.name = "arg" + std::to_string(i);
        arg.type = param_type;
        arg.size = sz;
        arg.alignment = al;

        const TypeNode& node = *param_type.node();
        if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
            assign_positional(arg, is_sse_primitive(prim->kind), ArgPassingKind::DirectRegister);
        } else if (std::holds_alternative<PointerType>(node.payload) ||
                   std::holds_alternative<ReferenceType>(node.payload) ||
                   std::holds_alternative<FunctionType>(node.payload) ||
                   std::holds_alternative<ArrayType>(node.payload)) {
            arg.size = kPointerSize;
            arg.alignment = kPointerAlign;
            assign_positional(arg, /*is_sse=*/false, ArgPassingKind::DirectRegister);
        } else if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
            const auto decl = rec->ref.lock();
            if (!decl) {
                throw std::invalid_argument("Parameter RecordType holds expired or null RecordDecl");
            }
            bool pass_in_gp = false;
            if (is_win64_by_value_size(sz)) {
                if (cc == CallingConvKind::Win64Msvc) {
                    // MSVC x64 passes by value in GP register if size is 1/2/4/8 and trivially copy/move-able
                    // and non-polymorphic (a user destructor alone does NOT force indirect param passing).
                    pass_in_gp = !decl->has_non_trivial_copy_ctor() &&
                                 !decl->has_non_trivial_move_ctor() &&
                                 !decl->is_polymorphic();
                } else {
                    pass_in_gp = decl->is_trivial_for_calls_itanium();
                }
            }
            assign_positional(
                arg,
                /*is_sse=*/false,
                pass_in_gp ? ArgPassingKind::DirectRegister : ArgPassingKind::IndirectByPointer);
        }

        info.args.push_back(std::move(arg));
    }

    info.stack_bytes_used = stack_cursor;
    return info;
}

} // namespace

CallAbiInfo compute_call_abi(
    const FunctionDecl& fn,
    CallingConvKind cc,
    LayoutKind layout_kind,
    DataModel data_model) {
    if (cc == CallingConvKind::SysVAMD64) {
        return compute_sysv_call_abi(fn, layout_kind, data_model);
    }
    return compute_win64_call_abi(fn, cc, layout_kind, data_model);
}

CallAbiInfo compute_call_abi(const FunctionDecl& fn, TargetAbi target) {
    return compute_call_abi(
        fn,
        calling_conv_for(target),
        layout_kind_for(target),
        data_model_for(target));
}

} // namespace cppabi
