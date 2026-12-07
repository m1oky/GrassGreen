#include "native/GrassIR.h"
#include "native/GrassNativeCodegen.h"
#include "native/GrassNativeOOP.h"
#include "native/GrassObjWriter.h"
#include "native/GrassElfWriter.h"
#include "native/cpp_abi_bridge.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace grass;
using namespace grass::codegen;
using namespace grass::native;

namespace {

bool has_symbol(const CompiledUnit& unit, const std::string& name, backend::SectionKind* out_sec = nullptr) {
    for (const auto& s : unit.symbols) {
        if (s.name == name && !s.is_external) {
            if (out_sec) *out_sec = s.section;
            return true;
        }
    }
    return false;
}

bool has_reloc(const CompiledUnit& unit, backend::SectionKind sec, backend::RelocType type, const std::string& sym) {
    for (const auto& r : unit.relocations) {
        if (r.section == sec && r.type == type && r.symbol_name == sym) {
            return true;
        }
    }
    return false;
}

const backend::SymbolDef* find_symbol(const CompiledUnit& unit, const std::string& name) {
    for (const auto& s : unit.symbols) {
        if (s.name == name && !s.is_external) return &s;
    }
    return nullptr;
}

// 1. Test symbol mangling and calling convention rules across ItaniumX64, MsvcX64, and MinGWX64
void test_abi_mangling_and_sret_rules() {
    std::cout << "[RUN] test_abi_mangling_and_sret_rules...\n";

    // Build HasDtor8 { i32 a; i32 b; ~HasDtor8(); } and Pod8 { i32 a; i32 b; }
    auto has_dtor8 = cppabi::RecordDecl::create("HasDtor8", cppabi::RecordKind::Struct);
    has_dtor8->add_field("a", cppabi::Type::i32(), cppabi::AccessSpecifier::Public);
    has_dtor8->add_field("b", cppabi::Type::i32(), cppabi::AccessSpecifier::Public);
    cppabi::MethodDecl dtor("~HasDtor8", cppabi::FunctionKind::Destructor);
    has_dtor8->special_members.has_non_trivial_dtor = true;
    has_dtor8->add_method(dtor);

    auto pod8 = cppabi::RecordDecl::create("Pod8", cppabi::RecordKind::Struct);
    pod8->add_field("a", cppabi::Type::i32(), cppabi::AccessSpecifier::Public);
    pod8->add_field("b", cppabi::Type::i32(), cppabi::AccessSpecifier::Public);

    auto widget = cppabi::RecordDecl::create(
        "Widget",
        cppabi::RecordKind::Class,
        {cppabi::ScopeEntry{"ui", cppabi::ScopeKind::Namespace}});
    widget->add_field("id", cppabi::Type::i64(), cppabi::AccessSpecifier::Public);

    cppabi::MethodDecl make_dtor8(
        "make_dtor8",
        cppabi::FunctionKind::Member,
        cppabi::Type::record(has_dtor8),
        {cppabi::Type::i32()});
    widget->add_method(make_dtor8);

    cppabi::MethodDecl make_pod8(
        "make_pod8",
        cppabi::FunctionKind::Member,
        cppabi::Type::record(pod8),
        {cppabi::Type::i32()});
    widget->add_method(make_pod8);

    // Itanium x64 (Linux)
    {
        cppabi::AbiContext abi(cppabi::TargetAbi::ItaniumX64);
        auto fn_dtor8 = cppabi::FunctionDecl::from_method(widget, make_dtor8);
        auto lf = abi.lower_function(fn_dtor8);
        assert(lf.mangled_name == "_ZN2ui6Widget10make_dtor8Ei");
        assert(lf.uses_sret());
        assert(lf.call_abi.return_loc.size == 8);
        const auto* sret = lf.sret_arg();
        const auto* this_a = lf.this_arg();
        assert(sret != nullptr && !sret->registers.empty() && sret->registers[0] == cppabi::Register::RDI);
        assert(this_a != nullptr && !this_a->registers.empty() && this_a->registers[0] == cppabi::Register::RSI);
        assert(lf.call_abi.args.size() == 3);
        assert(lf.call_abi.args[0].role == cppabi::ArgRole::SRet);
        assert(lf.call_abi.args[1].role == cppabi::ArgRole::This);
        assert(lf.call_abi.args[2].role == cppabi::ArgRole::Explicit &&
               lf.call_abi.args[2].registers[0] == cppabi::Register::RDX);

        auto lf_pod = abi.lower_function(cppabi::FunctionDecl::from_method(widget, make_pod8));
        assert(!lf_pod.uses_sret());
        assert(lf_pod.call_abi.return_loc.registers[0] == cppabi::Register::RAX);
        assert(lf_pod.this_arg()->registers[0] == cppabi::Register::RDI);
    }

    // MSVC x64 (Windows)
    {
        cppabi::AbiContext abi(cppabi::TargetAbi::MsvcX64);
        auto fn_dtor8 = cppabi::FunctionDecl::from_method(widget, make_dtor8);
        auto lf = abi.lower_function(fn_dtor8);
        assert(lf.mangled_name == "?make_dtor8@Widget@ui@@QEAA?AUHasDtor8@@H@Z");
        assert(lf.uses_sret());
        const auto* this_a = lf.this_arg();
        const auto* sret = lf.sret_arg();
        assert(this_a != nullptr && this_a->registers[0] == cppabi::Register::RCX);
        assert(sret != nullptr && sret->registers[0] == cppabi::Register::RDX);
        assert(lf.call_abi.args[0].role == cppabi::ArgRole::This);
        assert(lf.call_abi.args[1].role == cppabi::ArgRole::SRet);
        assert(lf.call_abi.args[2].registers[0] == cppabi::Register::R8);

        // MSVC x64: even POD 8-byte struct returned from member method uses sret, while free fn uses RAX
        auto lf_pod_mem = abi.lower_function(cppabi::FunctionDecl::from_method(widget, make_pod8));
        assert(lf_pod_mem.uses_sret());
        auto free_pod = cppabi::FunctionDecl::free("free_pod8", cppabi::Type::record(pod8), {cppabi::Type::i32()});
        auto lf_pod_free = abi.lower_function(free_pod);
        assert(!lf_pod_free.uses_sret());
        assert(lf_pod_free.call_abi.return_loc.registers[0] == cppabi::Register::RAX);
    }

    // MinGW x64 (Windows + Itanium mangling/trivial-return rules)
    {
        cppabi::AbiContext abi(cppabi::TargetAbi::MinGWX64);
        auto lf_dtor = abi.lower_function(cppabi::FunctionDecl::from_method(widget, make_dtor8));
        assert(lf_dtor.mangled_name == "_ZN2ui6Widget10make_dtor8Ei");
        assert(lf_dtor.uses_sret());
        assert(lf_dtor.this_arg()->registers[0] == cppabi::Register::RCX);
        assert(lf_dtor.sret_arg()->registers[0] == cppabi::Register::RDX);

        auto lf_pod = abi.lower_function(cppabi::FunctionDecl::from_method(widget, make_pod8));
        assert(!lf_pod.uses_sret());
        assert(lf_pod.this_arg()->registers[0] == cppabi::Register::RCX);
    }

    std::cout << "[PASS] test_abi_mangling_and_sret_rules\n";
}

// 2. Test polymorphic layout, static vtables, multiple inheritance thunks, and codegen on Win64 & Linux x64
void test_polymorphic_layout_vtables_and_mi_thunks(TargetABI target_abi, CppAbiMode cpp_mode) {
    const std::string tag = (target_abi == TargetABI::SysV64) ? "ItaniumX64" : "MsvcX64";
    std::cout << "[RUN] test_polymorphic_layout_vtables_and_mi_thunks (" << tag << ")...\n";

    ir::IRModule mod("cpp_mi_test_" + tag);
    mod.abi = target_abi;
    mod.arch = TargetArch::X86_64;
    mod.cpp_abi_target = resolve_cppabi_target(target_abi, cpp_mode, false);

    GrassNativeOOP oop(mod);
    oop.set_cpp_abi_target(mod.cpp_abi_target);

    // Base1: vptr@0, a@8 (i32) -> size 16
    oop.begin_class("Left");
    oop.add_field("a", mod.context.get_i32_type());
    oop.add_method("left_val", mod.context.get_i32_type(), {}, {}, /*virtual=*/true, /*override=*/false);
    const OOPClassDef& left_def = oop.finalize_class();
    assert(left_def.has_vtable);
    assert(left_def.vptr_offset == 0);
    assert(left_def.find_field("__vptr") != nullptr && left_def.find_field("__vptr")->offset == 0);
    assert(left_def.find_field("a")->offset == 8);
    assert(left_def.total_size == 16);

    // Base2: vptr@0, b@8 (i32) -> size 16
    oop.begin_class("Right");
    oop.add_field("b", mod.context.get_i32_type());
    oop.add_method("right_val", mod.context.get_i32_type(), {}, {}, /*virtual=*/true, /*override=*/false);
    const OOPClassDef& right_def = oop.finalize_class();
    assert(right_def.has_vtable);
    assert(right_def.vptr_offset == 0);
    assert(right_def.total_size == 16);

    // Derived : Left, Right -> Left@0, Right@16, extra@28 (Wait: Left tail padding or Right@16, extra@32? Let's check ClassLayout!)
    oop.begin_class("Derived", std::vector<std::string>{"Left", "Right"});
    oop.add_field("extra", mod.context.get_i32_type());
    oop.add_method("left_val", mod.context.get_i32_type(), {}, {}, /*virtual=*/true, /*override=*/true);
    oop.add_method("right_val", mod.context.get_i32_type(), {}, {}, /*virtual=*/true, /*override=*/true);
    const OOPClassDef& der_def = oop.finalize_class();

    assert(der_def.vptr_offset == 0);
    assert(der_def.base_offsets.at("Left") == 0);
    assert(der_def.base_offsets.at("Right") == 16);
    assert(der_def.static_vtables.size() == 2); // primary (Left) + secondary (Right)
    assert(der_def.thunks.size() == 1);
    assert(der_def.thunks[0].this_adjustment == -16);

    const std::string expected_vtable = (target_abi == TargetABI::SysV64) ? "_ZTV7Derived" : "??_7Derived@@6BLeft@@@";
    assert(der_def.static_vtables[0].symbol_name == expected_vtable);
    if (target_abi == TargetABI::SysV64) {
        assert(der_def.static_vtables[0].metadata_prefix_slots == 2);
        assert(der_def.static_vtables[0].address_point_byte_offset == 16);
        assert(der_def.static_vtables[1].offset_to_top == -16);
        assert(der_def.static_vtables[1].symbol_name == "_ZTV7Derived");
    } else {
        assert(der_def.static_vtables[0].metadata_prefix_slots == 0);
        assert(der_def.static_vtables[0].address_point_byte_offset == 0);
        assert(der_def.static_vtables[1].symbol_name == "??_7Derived@@6BRight@@@");
    }

    // Build IR bodies for Left_left_val, Right_right_val, Derived_left_val, Derived_right_val
    auto emit_ret_const = [&](const std::string& cls, const std::string& m, int32_t val) {
        ir::IRFunction* fn = oop.create_method_function(cls, m);
        ir::IRBuilder b(fn);
        b.set_insert_point(fn->create_block("entry"));
        b.create_ret(b.create_const_i32(val));
    };
    emit_ret_const("Left", "left_val", 10);
    emit_ret_const("Right", "right_val", 20);
    emit_ret_const("Derived", "left_val", 111);

    // Derived::right_val reads `this->extra` (which requires `this` to be adjusted from Right* (+16) back to Derived* (+0) by thunk!)
    {
        ir::IRFunction* fn = oop.create_method_function("Derived", "right_val");
        ir::IRBuilder b(fn);
        b.set_insert_point(fn->create_block("entry"));
        ir::ValueId ep = oop.emit_field_gep(b, fn->arguments[0].id, "Derived", "extra", "extra_ptr");
        ir::ValueId ev = b.create_load(ep, "extra_val");
        b.create_ret(ev);
    }

    // Compile to object code
    NativeCodegenOptions nopt;
    nopt.abi = target_abi;
    nopt.arch = TargetArch::X86_64;
    nopt.cpp_abi = cpp_mode;
    NativeCompiler comp(nopt);
    CompiledUnit unit;
    std::string err;
    std::vector<uint8_t> rodata;
    std::unordered_map<std::string, uint64_t> rodata_syms;
    assert(comp.codegen_module(mod, rodata, rodata_syms, unit, err));

    // Verify symbols & relocations in CompiledUnit
    const auto* vt_sym = find_symbol(unit, expected_vtable);
    assert(vt_sym != nullptr && vt_sym->section == backend::SectionKind::RoData);
    if (target_abi == TargetABI::SysV64) {
        assert(has_symbol(unit, "_ZN7Derived8left_valEv"));
        assert(has_symbol(unit, "_ZN7Derived9right_valEv"));
        assert(has_symbol(unit, der_def.thunks[0].thunk_symbol));
        assert(has_reloc(unit, backend::SectionKind::RoData, backend::RelocType::Abs64, "_ZN7Derived8left_valEv"));
        assert(has_reloc(unit, backend::SectionKind::RoData, backend::RelocType::Abs64, der_def.thunks[0].thunk_symbol));
        // Primary vtable prefix: offset_to_top == 0, rtti == 0
        int64_t ott = 0;
        std::memcpy(&ott, unit.rodata.data() + vt_sym->offset, 8);
        assert(ott == 0);
    } else {
        assert(has_symbol(unit, "?left_val@Derived@@UEAAHXZ"));
        assert(has_symbol(unit, "?right_val@Derived@@UEAAHXZ"));
        assert(has_symbol(unit, der_def.thunks[0].thunk_symbol));
        assert(has_reloc(unit, backend::SectionKind::RoData, backend::RelocType::Abs64, "?left_val@Derived@@UEAAHXZ"));
        assert(has_reloc(unit, backend::SectionKind::RoData, backend::RelocType::Abs64, der_def.thunks[0].thunk_symbol));
    }

    // Also emit ELF64 .o or COFF .obj to disk in TEMP to ensure object writer serializes Abs64 in .rodata cleanly
    fs::path tmp_obj = fs::temp_directory_path() / ((target_abi == TargetABI::SysV64) ? "test_cpp_mi_elf.o" : "test_cpp_mi_coff.obj");
    bool wrote = (target_abi == TargetABI::SysV64)
        ? backend::GrassObjWriter::write_elf_obj_file(unit, tmp_obj.string(), &err)
        : backend::GrassObjWriter::write_coff_obj_file(unit, tmp_obj.string(), &err, true);
    assert(wrote);
    fs::remove(tmp_obj);

    std::cout << "[PASS] test_polymorphic_layout_vtables_and_mi_thunks (" << tag << ")\n";
}

// 3. Test sret codegen on Linux x64 (ELF64 .o) AND Windows x64 (live PE32+ executable execution!)
void test_sret_and_virtual_dispatch_codegen_execution() {
    std::cout << "[RUN] test_sret_and_virtual_dispatch_codegen_execution...\n";

    auto run_for_target = [&](TargetABI target_abi, CppAbiMode cpp_mode, bool execute_win64) {
        ir::IRModule mod("sret_live_mod");
        mod.abi = target_abi;
        mod.arch = TargetArch::X86_64;
        mod.cpp_abi_target = resolve_cppabi_target(target_abi, cpp_mode, false);

        GrassNativeOOP oop(mod);
        oop.set_cpp_abi_target(mod.cpp_abi_target);

        // HasDtor8: 8-byte struct with destructor -> MUST return via sret on both Linux & Windows
        oop.begin_struct("HasDtor8");
        oop.add_field("a", mod.context.get_i32_type());
        oop.add_field("b", mod.context.get_i32_type());
        oop.add_destructor(false);
        const OOPClassDef& dtor8_def = oop.finalize_class();
        assert(dtor8_def.total_size == 8);
        assert(oop.abi_bridge().return_type_uses_sret(dtor8_def.ir_struct_type, true));
        assert(oop.abi_bridge().return_type_uses_sret(dtor8_def.ir_struct_type, false));

        {
            ir::IRFunction* dtor_fn = oop.create_method_function("HasDtor8", "dtor");
            ir::IRBuilder b(dtor_fn);
            b.set_insert_point(dtor_fn->create_block("entry"));
            b.create_ret_void();
        }

        // Base + Derived polymorphic class with virtual method returning HasDtor8 and returning int
        oop.begin_class("BaseCalc");
        oop.add_field("bias", mod.context.get_i32_type());
        oop.add_method("eval", mod.context.get_i32_type(), {mod.context.get_i32_type()}, {"x"}, /*virtual=*/true, false);
        oop.add_method("make_pair", dtor8_def.ir_struct_type, {mod.context.get_i32_type()}, {"x"}, /*virtual=*/true, false);
        oop.finalize_class();

        oop.begin_class("DerivedCalc", "BaseCalc");
        oop.add_field("mult", mod.context.get_i32_type());
        oop.add_method("eval", mod.context.get_i32_type(), {mod.context.get_i32_type()}, {"x"}, /*virtual=*/true, /*override=*/true);
        oop.add_method("make_pair", dtor8_def.ir_struct_type, {mod.context.get_i32_type()}, {"x"}, /*virtual=*/true, /*override=*/true);
        const OOPClassDef& dc_def = oop.finalize_class();
        assert(dc_def.vptr_offset == 0);

        // Emit BaseCalc methods
        {
            ir::IRFunction* fn = oop.create_method_function("BaseCalc", "eval");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            b.create_ret(fn->arguments[1].id);
        }
        {
            ir::IRFunction* fn = oop.create_method_function("BaseCalc", "make_pair");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            ir::ValueId buf = b.create_alloca(dtor8_def.ir_struct_type, 1, 8, "tmp");
            b.create_ret(buf);
        }

        // DerivedCalc::eval(this, x) -> this->bias + this->mult * x
        {
            ir::IRFunction* fn = oop.create_method_function("DerivedCalc", "eval");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            ir::ValueId bias = oop.emit_load_field(b, fn->arguments[0].id, "DerivedCalc", "bias");
            ir::ValueId mult = oop.emit_load_field(b, fn->arguments[0].id, "DerivedCalc", "mult");
            ir::ValueId prod = b.create_mul(mult, fn->arguments[1].id);
            ir::ValueId sum = b.create_add(bias, prod);
            b.create_ret(sum);
        }

        // DerivedCalc::make_pair(this, x) -> HasDtor8 { a = this->bias + x, b = this->mult * x } via sret
        {
            ir::IRFunction* fn = oop.create_method_function("DerivedCalc", "make_pair");
            assert(fn->cpp_lowered != nullptr && fn->cpp_lowered->uses_sret());
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            ir::ValueId bias = oop.emit_load_field(b, fn->arguments[0].id, "DerivedCalc", "bias");
            ir::ValueId mult = oop.emit_load_field(b, fn->arguments[0].id, "DerivedCalc", "mult");
            ir::ValueId a_val = b.create_add(bias, fn->arguments[1].id);
            ir::ValueId b_val = b.create_mul(mult, fn->arguments[1].id);
            ir::ValueId out_buf = b.create_alloca(dtor8_def.ir_struct_type, 1, 8, "pair_ret");
            ir::ValueId a_ptr = oop.emit_field_gep(b, out_buf, "HasDtor8", "a");
            ir::ValueId b_ptr = oop.emit_field_gep(b, out_buf, "HasDtor8", "b");
            b.create_store(a_val, a_ptr);
            b.create_store(b_val, b_ptr);
            b.create_ret(out_buf);
        }

        // Multiple inheritance thunk runtime check classes
        oop.begin_class("MiL");
        oop.add_field("l", mod.context.get_i32_type());
        oop.add_method("l_get", mod.context.get_i32_type(), {}, {}, true, false);
        oop.finalize_class();

        oop.begin_class("MiR");
        oop.add_field("r", mod.context.get_i32_type());
        oop.add_method("r_get", mod.context.get_i32_type(), {}, {}, true, false);
        oop.finalize_class();

        oop.begin_class("MiBoth", std::vector<std::string>{"MiL", "MiR"});
        oop.add_field("extra", mod.context.get_i32_type());
        oop.add_method("r_get", mod.context.get_i32_type(), {}, {}, true, true);
        const OOPClassDef& mib_def = oop.finalize_class();

        {
            ir::IRFunction* fn = oop.create_method_function("MiL", "l_get");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            b.create_ret(b.create_const_i32(1));
        }
        {
            ir::IRFunction* fn = oop.create_method_function("MiR", "r_get");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            b.create_ret(b.create_const_i32(2));
        }
        {
            ir::IRFunction* fn = oop.create_method_function("MiBoth", "r_get");
            ir::IRBuilder b(fn);
            b.set_insert_point(fn->create_block("entry"));
            // Reads both l (at offset 8) and extra (past Right) so thunk -16 adjustment is proven!
            ir::ValueId lv = oop.emit_load_field(b, fn->arguments[0].id, "MiBoth", "l");
            ir::ValueId ev = oop.emit_load_field(b, fn->arguments[0].id, "MiBoth", "extra");
            b.create_ret(b.create_add(lv, ev));
        }

        // main(): allocates DerivedCalc(bias=5, mult=3) + MiBoth(l=11, extra=17),
        // dispatches BaseCalc::eval(obj, 4) -> 17, BaseCalc::make_pair(obj, 4) -> {a=9, b=12} -> 21,
        // and calls MiR::r_get through Right subobject pointer (+16) -> 28.
        // Total = 17 + 9 + 12 + 28 = 66.
        {
            ir::IRFunction* main_fn = mod.create_function("run_cpp_abi_test", mod.context.get_i32_type());
            main_fn->is_export_c = true;
            ir::IRBuilder b(main_fn);
            b.set_insert_point(main_fn->create_block("entry"));

            ir::ValueId dc = b.create_alloca(dc_def.ir_struct_type, 1, 8, "dc");
            oop.emit_vtable_init(b, dc, "DerivedCalc");
            oop.emit_store_field(b, dc, "DerivedCalc", "bias", b.create_const_i32(5));
            oop.emit_store_field(b, dc, "DerivedCalc", "mult", b.create_const_i32(3));

            ir::ValueId v1 = oop.emit_call_virtual(b, dc, "BaseCalc", "eval", {b.create_const_i32(4)}, "v1");
            ir::ValueId pair = oop.emit_call_virtual(b, dc, "BaseCalc", "make_pair", {b.create_const_i32(4)}, "pair");
            ir::ValueId pa = oop.emit_load_field(b, pair, "HasDtor8", "a", "pa");
            ir::ValueId pb = oop.emit_load_field(b, pair, "HasDtor8", "b", "pb");

            // Secondary subobject MiR* at &mib + 16, calling MiR::r_get through secondary vptr -> thunk -16 -> MiBoth_r_get
            ir::ValueId mib = b.create_alloca(mib_def.ir_struct_type, 1, 8, "mib");
            oop.emit_vtable_init(b, mib, "MiBoth");
            oop.emit_store_field(b, mib, "MiBoth", "l", b.create_const_i32(11));
            oop.emit_store_field(b, mib, "MiBoth", "extra", b.create_const_i32(17));
            ir::ValueId mib_int = b.create_ptrtoint(mib, mod.context.get_i64_type());
            ir::ValueId mir_sub_int = b.create_add(mib_int, b.create_const_i64(static_cast<int64_t>(mib_def.base_offsets.at("MiR"))));
            ir::ValueId mir_ptr = b.create_inttoptr(mir_sub_int, mod.context.get_ptr_type());
            ir::ValueId vr = oop.emit_call_virtual(b, mir_ptr, "MiR", "r_get", {}, "vr");

            ir::ValueId s1 = b.create_add(v1, pa);
            ir::ValueId s2 = b.create_add(s1, pb);
            ir::ValueId total = b.create_add(s2, vr);
            b.create_ret(total);
        }

        NativeCodegenOptions nopt;
        nopt.abi = target_abi;
        nopt.arch = TargetArch::X86_64;
        nopt.cpp_abi = cpp_mode;
        NativeCompiler comp(nopt);
        CompiledUnit unit;
        std::string err;
        std::vector<uint8_t> rodata;
        std::unordered_map<std::string, uint64_t> rodata_syms;
        assert(comp.codegen_module(mod, rodata, rodata_syms, unit, err));

        // Verify Linux ELF64 .o generation works cleanly
        if (!execute_win64) {
            fs::path elf_o = fs::temp_directory_path() / "test_cpp_abi_sret.o";
            assert(backend::GrassObjWriter::write_elf_obj_file(unit, elf_o.string(), &err));
            fs::remove(elf_o);
        } else {
#ifdef _WIN32
            // Execute live on Windows x64 via PE32+ DLL loaded dynamically with LoadLibraryA!
            fs::path win_dll = fs::temp_directory_path() /
                ((cpp_mode == CppAbiMode::MinGW) ? "test_cpp_abi_mingw.dll" : "test_cpp_abi_msvc.dll");
            assert(backend::GrassObjWriter::write_pe_dll_file(unit, win_dll.string(), &err));
            HMODULE hmod = LoadLibraryA(win_dll.string().c_str());
            assert(hmod != nullptr);
            using TestFn = int (*)();
            TestFn fn = reinterpret_cast<TestFn>(GetProcAddress(hmod, "run_cpp_abi_test"));
            assert(fn != nullptr);
            int rc = fn();
            FreeLibrary(hmod);
            fs::remove(win_dll);
            assert(rc == 66 && "Expected runtime result 66 (virtual eval=17 + sret HasDtor8(9+12)=21 + MI thunk(11+17)=28)!");
#endif
        }
    };

    run_for_target(TargetABI::SysV64, CppAbiMode::Itanium, false);
    run_for_target(TargetABI::Win64, CppAbiMode::Msvc, true);
    run_for_target(TargetABI::Win64, CppAbiMode::MinGW, true);

    std::cout << "[PASS] test_sret_and_virtual_dispatch_codegen_execution\n";
}

// 5. Test extern "C++" and export "C++" source-level syntax, namespaces, &, &&, const, ctors/dtors, and DLL/.so exports
void test_extern_and_export_cpp_syntax_and_shared_exports() {
    std::cout << "[RUN] test_extern_and_export_cpp_syntax_and_shared_exports...\n";

    // (a) extern "C++" source with namespace, &, &&, const, struct return (sret), and polymorphic class
    const std::string extern_src = R"(
extern "C++" {
    namespace Engine::Audio {
        struct Pair8 {
            int a;
            int b;
            ~Pair8();
        };

        int mix_values(const int& lhs, int& rhs, int&& rv);
        Pair8 make_pair(int base);

        class Synth {
        public:
            int gain;
            Synth(int g);
            virtual ~Synth();
            virtual int eval(int x) const;
            static int version();
        };
    }
}

int main() {
    int out_val = 4;
    int mixed = Engine::Audio::mix_values(10, out_val, 7);
    Engine::Audio::Synth s(3);
    int ev = s.eval(5);
    int ver = Engine::Audio::Synth::version();
    return mixed + ev + ver;
}
)";

    {
        NativeCodegenOptions nopt;
        nopt.abi = TargetABI::Win64;
        nopt.arch = TargetArch::X86_64;
        nopt.cpp_abi = CppAbiMode::MinGW;
        NativeCompiler comp(nopt);
        NativeCodegenResult res = comp.compile_source(extern_src, "extern_cpp_test.grass");
        assert(res.success && res.error_message.empty());

        auto has_ext_sym = [&](const std::string& name) {
            for (const auto& s : res.compiled_unit.symbols) {
                if (s.is_external && s.name == name) return true;
            }
            return false;
        };
        auto has_def_sym = [&](const std::string& name) {
            for (const auto& s : res.compiled_unit.symbols) {
                if (!s.is_external && s.name == name) return true;
            }
            return false;
        };

        // Check expected Itanium/MinGW extern C++ symbols
        assert(has_ext_sym("_ZN6Engine5Audio10mix_valuesERKijOi") == false); // note rhs is int&, rv is int&&:
        assert(has_ext_sym("_ZN6Engine5Audio10mix_valuesERKiRiOi"));
        assert(has_ext_sym("_ZN6Engine5Audio5SynthC1Ei"));
        assert(has_ext_sym("_ZN6Engine5Audio5SynthD1Ev"));
        assert(has_ext_sym("_ZN6Engine5Audio5Synth7versionEv"));
        // Virtual call goes through vptr table (slot 2), so no direct symbol needed for virtual eval
        // Crucial: extern "C++" classes must NOT emit local vtables!
        assert(!has_def_sym("_ZTVN6Engine5Audio5SynthE"));
    }

    // (b) export "C++" source compiled as shared library (.dll MinGW, .dll MSVC, and .so Itanium)
    const std::string export_src = R"(
export "C++" {
    namespace Engine::Math {
        int add_ref(const int& a, int b) {
            return a + b;
        }

        class Accum {
        public:
            int total;
            Accum(int init) {
                this.total = init;
            }
            virtual ~Accum() {
            }
            virtual int compute(int x) const {
                return this.total + x;
            }
            static int bias() {
                return 100;
            }
        };
    }
}
)";

    auto check_export_target = [&](TargetABI abi, CppAbiMode mode, const std::string& tag, bool is_linux) {
        NativeCodegenOptions nopt;
        nopt.abi = abi;
        nopt.arch = TargetArch::X86_64;
        nopt.cpp_abi = mode;
        nopt.emit_shared = true;
        if (is_linux) nopt.target = "linux";
        NativeCompiler comp(nopt);
        NativeCodegenResult res = comp.compile_source(export_src, "export_cpp_" + tag + ".grass");
        assert(res.success && res.error_message.empty());

        auto has_exported = [&](const std::string& name) {
            for (const auto& s : res.compiled_unit.symbols) {
                if (!s.is_external && s.is_exported && s.name == name) return true;
            }
            return false;
        };

        if (mode == CppAbiMode::Msvc) {
            assert(has_exported("?add_ref@Math@Engine@@YAHAEBHH@Z"));
            assert(has_exported("??0Accum@Math@Engine@@QEAA@H@Z"));
            assert(has_exported("??1Accum@Math@Engine@@UEAA@XZ"));
            assert(has_exported("??_GAccum@Math@Engine@@UEAAPEAXI@Z"));
            assert(has_exported("?compute@Accum@Math@Engine@@UEBAHH@Z"));
            assert(has_exported("?bias@Accum@Math@Engine@@SAHXZ"));
            assert(has_exported("??_7Accum@Math@Engine@@6B@"));
        } else {
            assert(has_exported("_ZN6Engine4Math7add_refERKiS1_") == false);
            assert(has_exported("_ZN6Engine4Math7add_refERKii"));
            assert(has_exported("_ZN6Engine4Math5AccumC1Ei"));
            assert(has_exported("_ZN6Engine4Math5AccumC2Ei"));
            assert(has_exported("_ZN6Engine4Math5AccumD1Ev"));
            assert(has_exported("_ZN6Engine4Math5AccumD2Ev"));
            assert(has_exported("_ZN6Engine4Math5AccumD0Ev"));
            assert(has_exported("_ZNK6Engine4Math5Accum7computeEi"));
            assert(has_exported("_ZN6Engine4Math5Accum4biasEv"));
            assert(has_exported("_ZTVN6Engine4Math5AccumE"));
        }

        // Verify COFF PE DLL or ELF64 SO image writes cleanly
        std::string err;
        if (is_linux) {
            fs::path so_p = fs::temp_directory_path() / ("test_export_cpp_" + tag + ".so");
            assert(backend::GrassElfWriter::write_elf_shared_file(res.compiled_unit, so_p.string(), {}, nullptr, &err));
            assert(fs::exists(so_p) && fs::file_size(so_p) > 0);
            fs::remove(so_p);
        } else {
            fs::path dll_p = fs::temp_directory_path() / ("test_export_cpp_" + tag + ".dll");
            assert(backend::GrassObjWriter::write_pe_dll_file(res.compiled_unit, dll_p.string(), &err));
            assert(fs::exists(dll_p) && fs::file_size(dll_p) > 0);
            fs::remove(dll_p);
        }
    };

    check_export_target(TargetABI::Win64, CppAbiMode::MinGW, "mingw", false);
    check_export_target(TargetABI::Win64, CppAbiMode::Msvc, "msvc", false);
    check_export_target(TargetABI::SysV64, CppAbiMode::Itanium, "linux", true);

    std::cout << "[PASS] test_extern_and_export_cpp_syntax_and_shared_exports\n";
}

} // namespace

int main() {
    std::cout << "========================================\n";
    std::cout << "  GrassGreen C++ ABI Test Suite\n";
    std::cout << "========================================\n";
    test_abi_mangling_and_sret_rules();
    test_polymorphic_layout_vtables_and_mi_thunks(TargetABI::SysV64, CppAbiMode::Itanium);
    test_polymorphic_layout_vtables_and_mi_thunks(TargetABI::Win64, CppAbiMode::Msvc);
    test_sret_and_virtual_dispatch_codegen_execution();
    test_extern_and_export_cpp_syntax_and_shared_exports();
    std::cout << "========================================\n";
    std::cout << "  ALL C++ ABI TESTS PASSED!\n";
    std::cout << "========================================\n";
    return 0;
}
