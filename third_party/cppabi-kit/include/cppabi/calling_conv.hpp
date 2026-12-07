#ifndef CPPABI_CALLING_CONV_HPP
#define CPPABI_CALLING_CONV_HPP

#include "cppabi/layout.hpp"
#include "cppabi/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cppabi {

enum class Register {
    RAX,
    RCX,
    RDX,
    RDI,
    RSI,
    R8,
    R9,
    R10,
    R11,
    XMM0,
    XMM1,
    XMM2,
    XMM3,
    XMM4,
    XMM5,
    XMM6,
    XMM7
};

[[nodiscard]] constexpr std::string_view register_name(Register reg) noexcept {
    switch (reg) {
    case Register::RAX:
        return "rax";
    case Register::RCX:
        return "rcx";
    case Register::RDX:
        return "rdx";
    case Register::RDI:
        return "rdi";
    case Register::RSI:
        return "rsi";
    case Register::R8:
        return "r8";
    case Register::R9:
        return "r9";
    case Register::R10:
        return "r10";
    case Register::R11:
        return "r11";
    case Register::XMM0:
        return "xmm0";
    case Register::XMM1:
        return "xmm1";
    case Register::XMM2:
        return "xmm2";
    case Register::XMM3:
        return "xmm3";
    case Register::XMM4:
        return "xmm4";
    case Register::XMM5:
        return "xmm5";
    case Register::XMM6:
        return "xmm6";
    case Register::XMM7:
        return "xmm7";
    }
    return "unknown";
}

enum class ArgRole {
    SRet,     ///< Hidden pointer to caller-allocated return storage
    This,     ///< Implicit `this` object pointer for non-static methods / ctors / dtors
    Explicit  ///< Explicit user-declared parameter
};

enum class ArgPassingKind {
    DirectRegister,       ///< Value passed directly in 1 register
    DirectSplitRegisters, ///< SysV AMD64 aggregate (9..16 bytes) split across 2 registers
    IndirectByPointer,    ///< Value passed via hidden pointer in GP register or stack slot
    Stack,                ///< Value passed directly in outgoing stack memory
    EmptyIgnored          ///< SysV AMD64 empty C++ class (NO_CLASS) consuming 0 registers/stack
};

struct ArgLocation {
    ArgRole role = ArgRole::Explicit;
    std::optional<std::size_t> source_param_index;
    std::string name;
    Type type;
    ArgPassingKind kind = ArgPassingKind::DirectRegister;
    std::vector<Register> registers;
    bool is_on_stack = false;
    std::size_t stack_offset = 0; ///< Byte offset in caller outgoing frame (Win64 includes 32-byte shadow space)
    std::size_t size = 0;
    std::size_t alignment = 1;
};

enum class ReturnKind {
    Void,                 ///< No return value (`void` or SysV empty NO_CLASS struct)
    DirectRegister,       ///< Returned in 1 register (`RAX` or `XMM0`)
    DirectSplitRegisters, ///< SysV AMD64 aggregate (9..16 bytes) returned across 2 registers
    IndirectSRet          ///< Returned via hidden `sret` pointer (also echoed in `RAX`)
};

struct ReturnLocation {
    ReturnKind kind = ReturnKind::Void;
    Type type;
    std::vector<Register> registers;
    bool uses_sret = false;
    std::size_t size = 0;
    std::size_t alignment = 1;
};

struct CallAbiInfo {
    CallingConvKind calling_conv = CallingConvKind::SysVAMD64;
    ReturnLocation return_loc;
    std::vector<ArgLocation> args;
    std::size_t stack_bytes_used = 0;
    std::size_t shadow_space_bytes = 0;
};

/// Computes full low-level ABI call lowering (registers, stack slots, `this`, `sret`)
/// for a function or method under the requested calling convention.
[[nodiscard]] CallAbiInfo compute_call_abi(
    const FunctionDecl& fn,
    CallingConvKind cc,
    LayoutKind layout_kind,
    DataModel data_model);

/// Convenience overload deriving calling convention, layout, and data model from `TargetAbi`.
[[nodiscard]] CallAbiInfo compute_call_abi(const FunctionDecl& fn, TargetAbi target);

} // namespace cppabi

#endif // CPPABI_CALLING_CONV_HPP
