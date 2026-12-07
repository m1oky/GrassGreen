#include "native/GrassNativeX86Ctx.h"
#include <algorithm>
#include <cstring>

namespace grass::codegen {

    backend::Reg cppabi_reg_to_backend_reg(cppabi::Register r) {
        switch (r) {
            case cppabi::Register::RAX: return backend::Reg::RAX;
            case cppabi::Register::RCX: return backend::Reg::RCX;
            case cppabi::Register::RDX: return backend::Reg::RDX;
            case cppabi::Register::RDI: return backend::Reg::RDI;
            case cppabi::Register::RSI: return backend::Reg::RSI;
            case cppabi::Register::R8:  return backend::Reg::R8;
            case cppabi::Register::R9:  return backend::Reg::R9;
            case cppabi::Register::R10: return backend::Reg::R10;
            case cppabi::Register::R11: return backend::Reg::R11;
            case cppabi::Register::XMM0: return backend::Reg::XMM0;
            case cppabi::Register::XMM1: return backend::Reg::XMM1;
            case cppabi::Register::XMM2: return backend::Reg::XMM2;
            case cppabi::Register::XMM3: return backend::Reg::XMM3;
            case cppabi::Register::XMM4: return backend::Reg::XMM4;
            case cppabi::Register::XMM5: return backend::Reg::XMM5;
            case cppabi::Register::XMM6: return backend::Reg::XMM6;
            case cppabi::Register::XMM7: return backend::Reg::XMM7;
        }
        return backend::Reg::None;
    }

    backend::Reg phys_reg_to_backend(ir::PhysReg pr, TargetArch arch) {
        if (pr == ir::PhysReg::None) return backend::Reg::None;
        int idx = static_cast<int>(pr);
        if (idx >= static_cast<int>(ir::PhysReg::RAX) && idx <= static_cast<int>(ir::PhysReg::R15)) {
            int gpr = idx - static_cast<int>(ir::PhysReg::RAX);
            return (arch == TargetArch::X86_64) ? static_cast<backend::Reg>(0x0030 + gpr)
                                                : static_cast<backend::Reg>(0x0020 + gpr);
        }
        if (idx >= static_cast<int>(ir::PhysReg::XMM0) && idx <= static_cast<int>(ir::PhysReg::XMM15)) {
            int xmm = idx - static_cast<int>(ir::PhysReg::XMM0);
            return static_cast<backend::Reg>(0x0050 + xmm);
        }
        return backend::Reg::None;
    }

    backend::CondCode icmp_to_cond_code(ir::ICmpCond cond) {
        switch (cond) {
            case ir::ICmpCond::EQ:  return backend::CondCode::E;
            case ir::ICmpCond::NE:  return backend::CondCode::NE;
            case ir::ICmpCond::SLT: return backend::CondCode::L;
            case ir::ICmpCond::SLE: return backend::CondCode::LE;
            case ir::ICmpCond::SGT: return backend::CondCode::G;
            case ir::ICmpCond::SGE: return backend::CondCode::GE;
            case ir::ICmpCond::ULT: return backend::CondCode::B;
            case ir::ICmpCond::ULE: return backend::CondCode::BE;
            case ir::ICmpCond::UGT: return backend::CondCode::A;
            case ir::ICmpCond::UGE: return backend::CondCode::AE;
        }
        return backend::CondCode::E;
    }

    backend::Reg X86FuncCodegen::get_loc_reg(ir::ValueId val) const {

        auto it = alloc_res.intervals.find(val);
        if (it != alloc_res.intervals.end() && !it->second.is_spilled) {
            return phys_reg_to_backend(it->second.reg, options.arch);
        }
        return backend::Reg::None;
    }

    int32_t X86FuncCodegen::get_spill_offset(ir::ValueId val) const {

        auto it = alloc_res.intervals.find(val);
        if (it != alloc_res.intervals.end() && it->second.is_spilled) {
            return spill_base_offset + it->second.stack_slot_offset;
        }
        return spill_base_offset + static_cast<int32_t>(val * 8);
    }

    backend::Reg X86FuncCodegen::to_vec_reg(backend::Reg xmm_r, ir::IRType* vtype) const {

        if (vtype && vtype->is_vector() && vtype->array_len == 4 && backend::reg_is_xmm(xmm_r)) {
            return static_cast<backend::Reg>(0x0070 | backend::reg_raw_index(xmm_r));
        }
        return xmm_r;
    }

    backend::Reg X86FuncCodegen::to_xmm_reg(backend::Reg r) const {

        if (backend::reg_is_ymm(r)) {
            return static_cast<backend::Reg>(0x0050 | backend::reg_raw_index(r));
        }
        return r;
    }

    backend::Reg X86FuncCodegen::load_val(ir::ValueId val, backend::Reg temp_reg) {

        backend::Reg r = get_loc_reg(val);
        ir::IRType* vtype = fn->get_value(val).type;
        if (r != backend::Reg::None) {
            return (vtype && vtype->is_vector()) ? to_vec_reg(r, vtype) : r;
        }
        int32_t off = get_spill_offset(val);
        if (vtype && vtype->is_vector()) {
            backend::Reg base_xmm = backend::reg_is_xmm(temp_reg) ? temp_reg : backend::Reg::XMM0;
            backend::Reg vtmp = to_vec_reg(base_xmm, vtype);
            if (vtype->array_len == 4) {
                encoder.vmovdqu_ym(vtmp, backend::mem(backend::Reg::RBP, -off, 32));
            } else {
                encoder.movdqu_xm(vtmp, backend::mem(backend::Reg::RBP, -off, 16));
            }
            return vtmp;
        }
        if (vtype && vtype->is_floating_point()) {
            if (backend::reg_is_xmm(temp_reg)) {
                encoder.movsd_xm(temp_reg, backend::mem(backend::Reg::RBP, -off, 8));
            } else {
                encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -off, 8));
                return backend::Reg::XMM0;
            }
        } else {
            encoder.mov_rm(temp_reg, backend::mem(backend::Reg::RBP, -off, 8));
        }
        return temp_reg;
    }

    void X86FuncCodegen::store_val(ir::ValueId val, backend::Reg src_reg) {

        backend::Reg r = get_loc_reg(val);
        ir::IRType* vtype = fn->get_value(val).type;

        if (vtype && vtype->is_vector()) {
            if (r != backend::Reg::None) {
                backend::Reg vr = to_vec_reg(r, vtype);
                if (vr != src_reg) {
                    if (vtype->array_len == 4) encoder.vmovdqu_yy(vr, src_reg);
                    else encoder.movdqu_xx(vr, src_reg);
                }
            } else {
                int32_t off = get_spill_offset(val);
                if (vtype->array_len == 4) {
                    encoder.vmovdqu_my(backend::mem(backend::Reg::RBP, -off, 32), src_reg);
                } else {
                    encoder.movdqu_mx(backend::mem(backend::Reg::RBP, -off, 16), src_reg);
                }
            }
            return;
        }

        if (r != backend::Reg::None) {
            if (r != src_reg) {
                if (backend::reg_is_xmm(r) && backend::reg_is_xmm(src_reg)) {
                    encoder.movsd_xx(r, src_reg);
                } else if (backend::reg_is_gpr(r) && backend::reg_is_gpr(src_reg)) {
                    encoder.mov_rr(r, src_reg);
                } else if (backend::reg_is_gpr(r) && backend::reg_is_xmm(src_reg)) {
                    encoder.cvttsd2si_rx(r, src_reg);
                } else if (backend::reg_is_xmm(r) && backend::reg_is_gpr(src_reg)) {
                    encoder.cvtsi2sd_xr(r, src_reg);
                }
            }
        } else {
            int32_t off = get_spill_offset(val);
            if (backend::reg_is_xmm(src_reg)) {
                encoder.movsd_mx(backend::mem(backend::Reg::RBP, -off, 8), src_reg);
            } else {
                encoder.mov_mr(backend::mem(backend::Reg::RBP, -off, 8), src_reg);
            }
        }
    }

    void X86FuncCodegen::load_binary_fp(ir::ValueId v0, ir::ValueId v1, backend::Reg& out_lhs, backend::Reg& out_rhs) {

        backend::Reg r0 = get_loc_reg(v0);
        backend::Reg r1 = get_loc_reg(v1);

        if (r0 != backend::Reg::None && r1 != backend::Reg::None) {
            out_lhs = r0;
            out_rhs = r1;
            return;
        }
        if (r0 != backend::Reg::None && r1 == backend::Reg::None) {
            out_lhs = r0;
            backend::Reg tmp = (r0 == backend::Reg::XMM1) ? backend::Reg::XMM2 : backend::Reg::XMM1;
            int32_t off = get_spill_offset(v1);
            encoder.movsd_xm(tmp, backend::mem(backend::Reg::RBP, -off, 8));
            out_rhs = tmp;
            return;
        }
        if (r0 == backend::Reg::None && r1 != backend::Reg::None) {
            out_rhs = r1;
            backend::Reg tmp = (r1 == backend::Reg::XMM0) ? backend::Reg::XMM2 : backend::Reg::XMM0;
            int32_t off = get_spill_offset(v0);
            encoder.movsd_xm(tmp, backend::mem(backend::Reg::RBP, -off, 8));
            out_lhs = tmp;
            return;
        }
        int32_t off0 = get_spill_offset(v0);
        int32_t off1 = get_spill_offset(v1);
        encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -off0, 8));
        encoder.movsd_xm(backend::Reg::XMM1, backend::mem(backend::Reg::RBP, -off1, 8));
        out_lhs = backend::Reg::XMM0;
        out_rhs = backend::Reg::XMM1;
    }

    void X86FuncCodegen::load_binary_gpr(ir::ValueId v0, ir::ValueId v1, backend::Reg& out_lhs, backend::Reg& out_rhs) {

        backend::Reg r0 = get_loc_reg(v0);
        backend::Reg r1 = get_loc_reg(v1);

        if (r0 != backend::Reg::None && r1 != backend::Reg::None) {
            out_lhs = r0;
            out_rhs = r1;
            return;
        }
        if (r0 != backend::Reg::None && r1 == backend::Reg::None) {
            out_lhs = r0;
            backend::Reg tmp = (r0 == backend::Reg::R10) ? backend::Reg::R11 : backend::Reg::R10;
            int32_t off = get_spill_offset(v1);
            encoder.mov_rm(tmp, backend::mem(backend::Reg::RBP, -off, 8));
            out_rhs = tmp;
            return;
        }
        if (r0 == backend::Reg::None && r1 != backend::Reg::None) {
            out_rhs = r1;
            backend::Reg tmp = (r1 == backend::Reg::R11) ? backend::Reg::R10 : backend::Reg::R11;
            int32_t off = get_spill_offset(v0);
            encoder.mov_rm(tmp, backend::mem(backend::Reg::RBP, -off, 8));
            out_lhs = tmp;
            return;
        }
        int32_t off0 = get_spill_offset(v0);
        int32_t off1 = get_spill_offset(v1);
        encoder.mov_rm(backend::Reg::R11, backend::mem(backend::Reg::RBP, -off0, 8));
        encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, -off1, 8));
        out_lhs = backend::Reg::R11;
        out_rhs = backend::Reg::R10;
    }

    void X86FuncCodegen::emit_phi_copies(ir::BasicBlock* from_bb, ir::BasicBlock* to_bb) {

        if (!to_bb) return;
        struct PhiMove {
            ir::ValueId src_val;
            ir::ValueId dst_val;
            bool is_fp;
            uint8_t vec_lanes;
        };
        std::vector<PhiMove> moves;
        for (const auto& phi_inst : to_bb->instructions) {
            if (phi_inst->op != ir::IROp::Phi) break;
            ir::ValueId in_val = phi_inst->get_phi_incoming_value(from_bb);
            if (in_val != ir::kInvalidValueId) {
                ir::IRType* vt = phi_inst->type;
                bool fp = vt && vt->is_floating_point();
                uint8_t vlanes = (vt && vt->is_vector()) ? static_cast<uint8_t>(vt->array_len) : 0;
                moves.push_back({ in_val, phi_inst->result_id, fp, vlanes });
            }
        }
        if (moves.empty()) return;

        // Pass 1: save all source values into stack scratch slots
        int32_t scratch_base = phi_scratch_base;
        for (size_t i = 0; i < moves.size(); ++i) {
            int32_t off = scratch_base + static_cast<int32_t>(i * 32);
            if (moves[i].vec_lanes == 4) {
                backend::Reg r = load_val(moves[i].src_val, backend::Reg::XMM0);
                encoder.vmovdqu_my(backend::mem(backend::Reg::RBP, -off, 32), r);
            } else if (moves[i].vec_lanes == 2) {
                backend::Reg r = load_val(moves[i].src_val, backend::Reg::XMM0);
                encoder.movdqu_mx(backend::mem(backend::Reg::RBP, -off, 16), r);
            } else if (moves[i].is_fp) {
                backend::Reg r = load_val(moves[i].src_val, backend::Reg::XMM0);
                encoder.movsd_mx(backend::mem(backend::Reg::RBP, -off, 8), r);
            } else {
                backend::Reg r = load_val(moves[i].src_val, backend::Reg::R10);
                encoder.mov_mr(backend::mem(backend::Reg::RBP, -off, 8), r);
            }
        }

        // Pass 2: load from scratch slots into destination values
        for (size_t i = 0; i < moves.size(); ++i) {
            int32_t off = scratch_base + static_cast<int32_t>(i * 32);
            if (moves[i].vec_lanes == 4) {
                encoder.vmovdqu_ym(backend::Reg::YMM0, backend::mem(backend::Reg::RBP, -off, 32));
                store_val(moves[i].dst_val, backend::Reg::YMM0);
            } else if (moves[i].vec_lanes == 2) {
                encoder.movdqu_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -off, 16));
                store_val(moves[i].dst_val, backend::Reg::XMM0);
            } else if (moves[i].is_fp) {
                encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -off, 8));
                store_val(moves[i].dst_val, backend::Reg::XMM0);
            } else {
                encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, -off, 8));
                store_val(moves[i].dst_val, backend::Reg::R10);
            }
        }
    }

    bool NativeCompiler::codegen_module(ir::IRModule& module,
                                        const std::vector<uint8_t>& rodata,
                                        const std::unordered_map<std::string, uint64_t>& rodata_symbols,
                                        CompiledUnit& unit,
                                        std::string& error) {
        (void)error;
        unit.arch = options_.arch;
        unit.abi = options_.abi;
        unit.text.clear();
        unit.rodata = rodata;
        unit.data.assign(static_cast<size_t>(module.data_globals_size), 0);
        unit.bss_size = 0;
        unit.symbols.clear();
        unit.relocations.clear();

        // Register rodata symbols (mutable copy so static vtable address points are included)
        std::unordered_map<std::string, uint64_t> all_rodata_symbols = rodata_symbols;
        for (const auto& [name, off] : all_rodata_symbols) {
            backend::SymbolDef sym;
            sym.name = name;
            sym.section = backend::SectionKind::RoData;
            sym.offset = off;
            sym.size = 0;
            sym.is_global = false;
            sym.is_external = false;
            unit.symbols.push_back(sym);
        }

        // Emit C++ ABI static vtables into .rodata
        struct PendingVTableDtorSlot {
            std::string symbol_name;
            std::string defining_class;
            cppabi::VTableSlotKind kind;
            bool is_export = false;
            std::string target_sym;
        };
        std::vector<backend::RelocEntry> rodata_relocs;
        std::vector<PendingVTableDtorSlot> pending_vtable_dtors;
        std::unordered_map<std::string, size_t> emitted_vt_sym_idx;
        for (const auto& vt : module.static_vtables) {
            while ((unit.rodata.size() & 7ULL) != 0) {
                unit.rodata.push_back(0);
            }
            const uint64_t vt_start = unit.rodata.size();
            const uint64_t prefix_bytes = static_cast<uint64_t>(vt.metadata_prefix_slots) * 8ULL;
            const uint64_t total_vt_bytes = prefix_bytes + static_cast<uint64_t>(vt.slots.size()) * 8ULL;

            auto push_u64_le = [&](uint64_t v) {
                for (int b = 0; b < 8; ++b) {
                    unit.rodata.push_back(static_cast<uint8_t>((v >> (b * 8)) & 0xFF));
                }
            };

            if (vt.metadata_prefix_slots >= 1) {
                push_u64_le(static_cast<uint64_t>(vt.offset_to_top));
            }
            if (vt.metadata_prefix_slots >= 2) {
                push_u64_le(0); // RTTI slot placeholder (0 when RTTI disabled)
            }
            for (std::size_t extra = 2; extra < vt.metadata_prefix_slots; ++extra) {
                push_u64_le(0);
            }

            for (const auto& slot : vt.slots) {
                const uint64_t slot_off = unit.rodata.size();
                push_u64_le(0);
                std::string target_sym = !slot.thunk_symbol.empty() ? slot.thunk_symbol : slot.mangled_symbol;
                if (!target_sym.empty()) {
                    backend::RelocEntry re;
                    re.section = backend::SectionKind::RoData;
                    re.offset = slot_off;
                    re.type = backend::RelocType::Abs64;
                    re.symbol_name = target_sym;
                    re.addend = 0;
                    rodata_relocs.push_back(std::move(re));

                    if (slot.thunk_symbol.empty() &&
                        (slot.kind == cppabi::VTableSlotKind::CompleteDtor ||
                         slot.kind == cppabi::VTableSlotKind::DeletingDtor ||
                         slot.kind == cppabi::VTableSlotKind::ScalarDeletingDtor)) {
                        pending_vtable_dtors.push_back({target_sym, slot.defining_class_name, slot.kind, vt.is_export, ""});
                    } else if (!vt.is_export) {
                        // noop
                    }
                } else if (slot.kind == cppabi::VTableSlotKind::CompleteDtor ||
                           slot.kind == cppabi::VTableSlotKind::DeletingDtor ||
                           slot.kind == cppabi::VTableSlotKind::ScalarDeletingDtor) {
                    // Track export attribute for already-added pending dtor slots matching vt.symbol_name
                }
            }

            auto prev_it = emitted_vt_sym_idx.find(vt.symbol_name);
            if (prev_it == emitted_vt_sym_idx.end()) {
                emitted_vt_sym_idx[vt.symbol_name] = unit.symbols.size();
                backend::SymbolDef vt_sym;
                vt_sym.name = vt.symbol_name;
                vt_sym.section = backend::SectionKind::RoData;
                vt_sym.offset = vt_start;
                vt_sym.size = total_vt_bytes;
                vt_sym.is_global = true;
                vt_sym.is_exported = vt.is_export;
                vt_sym.is_external = false;
                unit.symbols.push_back(std::move(vt_sym));
            } else {
                unit.symbols[prev_it->second].size = unit.rodata.size() - unit.symbols[prev_it->second].offset;
            }

            if (!vt.address_point_symbol.empty()) {
                uint64_t ap_off = vt_start + vt.address_point_byte_offset;
                all_rodata_symbols[vt.address_point_symbol] = ap_off;
                backend::SymbolDef ap_sym;
                ap_sym.name = vt.address_point_symbol;
                ap_sym.section = backend::SectionKind::RoData;
                ap_sym.offset = ap_off;
                ap_sym.size = 0;
                ap_sym.is_global = false;
                ap_sym.is_external = false;
                unit.symbols.push_back(std::move(ap_sym));
            }
        }

        // Register writable global data symbols
        for (const auto& [name, off] : module.data_globals) {
            auto init_it = module.data_global_inits.find(name);
            if (init_it != module.data_global_inits.end() && off + 8 <= unit.data.size()) {
                uint64_t val = init_it->second;
                std::memcpy(unit.data.data() + off, &val, 8);
            }
            backend::SymbolDef sym;
            sym.name = name;
            sym.section = backend::SectionKind::Data;
            sym.offset = off;
            sym.size = 8;
            bool is_exp = (module.export_globals.count(name) > 0);
            sym.is_global = is_exp;
            sym.is_exported = is_exp;
            sym.is_external = false;
            unit.symbols.push_back(sym);
        }

        // Register extern "C" global symbols
        for (const auto& name : module.extern_globals) {
            backend::SymbolDef sym;
            sym.name = name;
            sym.section = backend::SectionKind::Data;
            sym.offset = 0;
            sym.size = 0;
            sym.is_global = true;
            sym.is_external = true;
            unit.symbols.push_back(sym);
        }

        backend::ABISpec abi_spec = backend::ABISpec::for_abi(options_.abi);
        ir::LinearScanAllocator allocator(options_.abi);

        backend::GrassX86Encoder encoder(options_.arch);
        encoder.set_pic_mode(options_.emit_shared && options_.abi == TargetABI::SysV64 && options_.arch == TargetArch::X86_64);
        grass::debug::GrassDebugTableBuilder debug_builder;

        for (auto& fn : module.functions) {
            if (fn->is_declaration || fn->blocks.empty()) {
                backend::SymbolDef ext_sym;
                ext_sym.name = fn->name;
                ext_sym.section = backend::SectionKind::Text;
                ext_sym.offset = 0;
                ext_sym.size = 0;
                ext_sym.is_global = true;
                ext_sym.is_external = true;
                ext_sym.is_extern_c = fn->is_extern_c;
                unit.symbols.push_back(ext_sym);
                continue;
            }

            ir::AllocationResult alloc_res = allocator.allocate(*fn);

            // Function symbol in text section
            backend::SymbolDef fn_sym;
            fn_sym.name = fn->name;
            fn_sym.section = backend::SectionKind::Text;
            fn_sym.offset = encoder.code_size();
            const bool direct_mangled_export = fn->is_export_c ||
                (fn->is_export_cpp && (!fn->cpp_lowered || fn->cpp_lowered->mangled_name.empty() || fn->cpp_lowered->mangled_name == fn->name));
            fn_sym.is_exported = direct_mangled_export;
            if (options_.emit_shared && !direct_mangled_export) {
                if (options_.abi == TargetABI::SysV64) {
                    fn_sym.is_global = false;
                    fn_sym.is_hidden = true;
                } else {
                    fn_sym.is_global = (fn->name == "DllMain");
                }
            } else {
                fn_sym.is_global = true;
            }
            fn_sym.is_external = false;
            fn_sym.is_weak = fn->is_weak;

            int32_t callee_saved_size = static_cast<int32_t>(alloc_res.used_callee_saved.size() * 8);
            int32_t spill_base_offset = callee_saved_size + 16;
            int32_t alloca_stack_cursor = spill_base_offset + alloc_res.stack_frame_size + 32;
            std::unordered_map<ir::ValueId, int32_t> alloca_offsets;
            for (const auto& bb : fn->blocks) {
                for (const auto& inst : bb->instructions) {
                    if (inst->op == ir::IROp::Alloca) {
                        uint32_t bytes = 8;
                        if (inst->type && inst->type->element_type) {
                            if (inst->type->element_type->is_struct()) {
                                bytes = static_cast<uint32_t>(inst->type->element_type->size());
                                if (bytes == 0) bytes = 8;
                            } else {
                                uint64_t esz = inst->type->element_type->size();
                                if (esz > bytes) bytes = static_cast<uint32_t>(esz);
                            }
                        }
                        if (inst->alloca_count > 1) {
                            bytes *= inst->alloca_count;
                        }
                        alloca_stack_cursor = (alloca_stack_cursor + bytes + 15) & ~15;
                        alloca_offsets[inst->result_id] = alloca_stack_cursor;
                    }
                }
            }

            std::vector<backend::Reg> used_callee_xmm;
            if (options_.abi == TargetABI::Win64 && options_.arch == TargetArch::X86_64) {
                for (ir::PhysReg pr : alloc_res.used_callee_saved) {
                    backend::Reg r = phys_reg_to_backend(pr, options_.arch);
                    if (r != backend::Reg::None && backend::reg_is_xmm(r)) {
                        used_callee_xmm.push_back(r);
                    }
                }
            }

            int32_t xmm_save_base = alloca_stack_cursor + 16;
            std::unordered_map<backend::Reg, int32_t> xmm_save_offsets;
            for (backend::Reg xr : used_callee_xmm) {
                xmm_save_base = (xmm_save_base + 15) & ~15;
                xmm_save_offsets[xr] = xmm_save_base;
                xmm_save_base += 16;
            }

            int32_t sret_save_offset = 0;
            if (fn->cpp_lowered && fn->cpp_lowered->uses_sret()) {
                xmm_save_base = (xmm_save_base + 7) & ~7;
                xmm_save_base += 8;
                sret_save_offset = xmm_save_base;
            }

            std::unordered_map<const ir::IRInst*, int32_t> call_sret_offsets;
            size_t max_call_args = 0;
            for (const auto& bb : fn->blocks) {
                for (const auto& inst : bb->instructions) {
                    if (inst->op == ir::IROp::Call) {
                        max_call_args = std::max(max_call_args, inst->operands.size());
                        const cppabi::LoweredFunction* lf = inst->cpp_lowered_call
                            ? inst->cpp_lowered_call.get()
                            : nullptr;
                        if (!lf && !inst->is_indirect_call) {
                            if (const auto* cfn = module.get_function(inst->callee_name)) {
                                lf = cfn->cpp_lowered.get();
                            }
                        }
                        if (lf) {
                            max_call_args = std::max(max_call_args, lf->call_abi.args.size() + (inst->is_indirect_call ? 1 : 0));
                        }
                        if ((lf && lf->uses_sret()) || (inst->type && inst->type->is_struct())) {
                            uint64_t rsz = (lf && lf->call_abi.return_loc.size > 0)
                                ? lf->call_abi.return_loc.size
                                : (inst->type ? inst->type->size() : 16);
                            uint32_t alloc_sz = static_cast<uint32_t>(std::max<uint64_t>(16, (rsz + 15) & ~uint64_t(15)));
                            xmm_save_base = (xmm_save_base + 15) & ~15;
                            xmm_save_base += static_cast<int32_t>(alloc_sz);
                            call_sret_offsets[inst.get()] = xmm_save_base;
                        }
                    }
                }
            }

            int32_t phi_scratch_base = xmm_save_base + 16;

            // Compute stack frame
            backend::StackFrameRequest req;
            req.local_vars_size = phi_scratch_base + std::max<int32_t>(512, static_cast<int32_t>(max_call_args + 8) * 16);
            req.has_calls = true;
            if (options_.abi == TargetABI::Win64) {
                uint32_t out_args = (max_call_args > 4) ? static_cast<uint32_t>(32 + (max_call_args - 4) * 8) : 32;
                req.max_outgoing_args_size = (out_args + 15) & ~15;
            } else {
                uint32_t out_args = (max_call_args > 6) ? static_cast<uint32_t>((max_call_args - 6) * 8) : 0;
                req.max_outgoing_args_size = (out_args + 15) & ~15;
            }
            req.use_frame_pointer = true;
            for (ir::PhysReg pr : alloc_res.used_callee_saved) {
                backend::Reg r = phys_reg_to_backend(pr, options_.arch);
                if (r != backend::Reg::None && backend::reg_is_gpr(r)) {
                    req.callee_saved_regs.push_back(r);
                }
            }
            backend::StackFrameInfo frame_info = abi_spec.compute_stack_frame(req);

            // Block labels
            std::unordered_map<ir::BasicBlock*, backend::LabelId> bb_labels;
            for (const auto& bb : fn->blocks) {
                bb_labels[bb.get()] = encoder.create_label();
            }

            backend::LabelId epilogue_label = encoder.create_label();

            // Emit function prologue
            if (options_.arch == TargetArch::X86_64) {
                encoder.push_r(backend::Reg::RBP);
                encoder.mov_rr(backend::Reg::RBP, backend::Reg::RSP);
                for (backend::Reg r : frame_info.callee_saved_regs) encoder.push_r(r);
                if (frame_info.total_frame_size > 0) encoder.sub_ri(backend::Reg::RSP, frame_info.total_frame_size);
                for (backend::Reg xr : used_callee_xmm) {
                    int32_t off = xmm_save_offsets[xr];
                    encoder.movdqu_mx(backend::mem(backend::Reg::RBP, -off, 16), xr);
                }
                if (fn->name == "main" && !options_.freestanding && !options_.emit_shared) {
                    encoder.call_extern("grass_install_runtime_crash_handler");
                }
            } else {
                encoder.push_r(backend::Reg::EBP);
                encoder.mov_rr(backend::Reg::EBP, backend::Reg::ESP);
                for (backend::Reg r : frame_info.callee_saved_regs) encoder.push_r(r);
                if (frame_info.total_frame_size > 0) encoder.sub_ri(backend::Reg::ESP, frame_info.total_frame_size);
            }


            const auto& arg_regs = abi_spec.get_integer_arg_regs();
            X86FuncCodegen fcg{
                options_, module, all_rodata_symbols, abi_spec, arg_regs, encoder,
                fn.get(), alloc_res, alloca_offsets, spill_base_offset, phi_scratch_base,
                bb_labels, epilogue_label, sret_save_offset, call_sret_offsets
            };
            // Two-pass argument materialization prevents storing arg[i] from clobbering arg_regs[j] (j > i)
            if (fn->cpp_lowered) {
                const auto& cabi = fn->cpp_lowered->call_abi;
                const bool has_this = (fn->cpp_lowered->this_arg() != nullptr);
                if (const auto* sret_a = fn->cpp_lowered->sret_arg();
                    sret_a && !sret_a->registers.empty() && sret_save_offset > 0) {
                    backend::Reg sret_reg = cppabi_reg_to_backend_reg(sret_a->registers[0]);
                    if (sret_reg != backend::Reg::None) {
                        encoder.mov_mr(backend::mem(backend::Reg::RBP, -sret_save_offset, 8), sret_reg);
                    }
                }
                struct PendingCppArg {
                    size_t ir_idx;
                    bool is_fp;
                    bool is_on_stack;
                    int32_t stack_off;
                    int32_t scratch_off;
                };
                std::vector<PendingCppArg> cpp_args;
                for (const auto& a : cabi.args) {
                    if (a.role == cppabi::ArgRole::SRet) continue;
                    size_t ir_idx = 0;
                    if (a.role == cppabi::ArgRole::This) {
                        ir_idx = 0;
                    } else if (a.role == cppabi::ArgRole::Explicit && a.source_param_index.has_value()) {
                        ir_idx = (has_this ? 1 : 0) + *a.source_param_index;
                    } else {
                        continue;
                    }
                    if (ir_idx >= fn->arguments.size()) continue;
                    ir::IRType* arg_t = fn->arguments[ir_idx].type;
                    bool is_fp = arg_t && arg_t->is_floating_point();
                    if (!a.is_on_stack && !a.registers.empty()) {
                        backend::Reg areg = cppabi_reg_to_backend_reg(a.registers[0]);
                        int32_t sc_off = phi_scratch_base + static_cast<int32_t>(cpp_args.size() * 8);
                        if (backend::reg_is_xmm(areg)) {
                            encoder.movsd_mx(backend::mem(backend::Reg::RBP, -sc_off, 8), areg);
                        } else if (areg != backend::Reg::None) {
                            encoder.mov_mr(backend::mem(backend::Reg::RBP, -sc_off, 8), areg);
                        }
                        cpp_args.push_back({ir_idx, is_fp, false, 0, sc_off});
                    } else if (a.is_on_stack) {
                        cpp_args.push_back({ir_idx, is_fp, true, 16 + static_cast<int32_t>(a.stack_offset), 0});
                    }
                }
                for (const auto& pa : cpp_args) {
                    if (!pa.is_on_stack) {
                        if (pa.is_fp) {
                            encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -pa.scratch_off, 8));
                            fcg.store_val(fn->arguments[pa.ir_idx].id, backend::Reg::XMM0);
                        } else {
                            encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, -pa.scratch_off, 8));
                            fcg.store_val(fn->arguments[pa.ir_idx].id, backend::Reg::R10);
                        }
                    } else {
                        if (pa.is_fp) {
                            encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, pa.stack_off, 8));
                            fcg.store_val(fn->arguments[pa.ir_idx].id, backend::Reg::XMM0);
                        } else {
                            encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, pa.stack_off, 8));
                            fcg.store_val(fn->arguments[pa.ir_idx].id, backend::Reg::R10);
                        }
                    }
                }
            } else {
                for (size_t i = 0; i < fn->arguments.size() && i < arg_regs.size(); ++i) {
                    ir::IRType* arg_t = fn->arguments[i].type;
                    bool is_fp = arg_t && arg_t->is_floating_point();
                    int32_t scratch_off = phi_scratch_base + static_cast<int32_t>(i * 8);
                    if (is_fp) {
                        encoder.movsd_mx(backend::mem(backend::Reg::RBP, -scratch_off, 8), static_cast<backend::Reg>(0x0050 + i));
                    } else {
                        encoder.mov_mr(backend::mem(backend::Reg::RBP, -scratch_off, 8), arg_regs[i]);
                    }
                }
                for (size_t i = 0; i < fn->arguments.size(); ++i) {
                    ir::IRType* arg_t = fn->arguments[i].type;
                    bool is_fp = arg_t && arg_t->is_floating_point();
                    if (i < arg_regs.size()) {
                        int32_t scratch_off = phi_scratch_base + static_cast<int32_t>(i * 8);
                        if (is_fp) {
                            encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, -scratch_off, 8));
                            fcg.store_val(fn->arguments[i].id, backend::Reg::XMM0);
                        } else {
                            encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, -scratch_off, 8));
                            fcg.store_val(fn->arguments[i].id, backend::Reg::R10);
                        }
                    } else {
                        int32_t shadow_disp = (options_.abi == TargetABI::Win64) ? 32 : 0;
                        int32_t stack_off = 16 + shadow_disp + static_cast<int32_t>(i - arg_regs.size()) * 8;
                        if (is_fp) {
                            encoder.movsd_xm(backend::Reg::XMM0, backend::mem(backend::Reg::RBP, stack_off, 8));
                            fcg.store_val(fn->arguments[i].id, backend::Reg::XMM0);
                        } else {
                            encoder.mov_rm(backend::Reg::R10, backend::mem(backend::Reg::RBP, stack_off, 8));
                            fcg.store_val(fn->arguments[i].id, backend::Reg::R10);
                        }
                    }
                }
            }

            // Translate blocks
            for (const auto& bb : fn->blocks) {
                encoder.bind_label(bb_labels[bb.get()]);
                for (const auto& inst : bb->instructions) {
                    size_t inst_code_start = encoder.code_size();
                    try {
                        if (!fcg.emit_arith_mem(bb.get(), inst.get())) {
                            fcg.emit_ctrl_fp_vec(bb.get(), inst.get());
                        }
                        size_t inst_code_end = encoder.code_size();
                        if (inst_code_end > inst_code_start && inst->loc.line > 0) {
                            debug_builder.add_entry(static_cast<uint32_t>(inst_code_start),
                                                    static_cast<uint32_t>(inst_code_end),
                                                    inst->loc.file, fn->name, inst->loc.line, inst->loc.column);
                        }
                    } catch (const std::exception& ex) {
                        error = std::string("In block '") + bb->name + "' inst op=" + std::to_string(static_cast<int>(inst->op)) + ": " + ex.what();
                        return false;
                    }
                }
            }

            // Function epilogue
            encoder.bind_label(epilogue_label);
            if (fn->name == "main" && !options_.freestanding && !options_.emit_shared &&
                options_.arch == TargetArch::X86_64 && options_.abi == TargetABI::Win64) {
                encoder.push_r(backend::Reg::RAX);
                encoder.sub_ri(backend::Reg::RSP, 40);
                encoder.call_extern("gout_flush");
                encoder.add_ri(backend::Reg::RSP, 40);
                encoder.pop_r(backend::Reg::RAX);
            }
            for (backend::Reg xr : used_callee_xmm) {
                int32_t off = xmm_save_offsets[xr];
                encoder.movdqu_xm(xr, backend::mem(backend::Reg::RBP, -off, 16));
            }
            if (frame_info.total_frame_size > 0) {
                encoder.add_ri((options_.arch == TargetArch::X86_64) ? backend::Reg::RSP : backend::Reg::ESP,
                               frame_info.total_frame_size);
            }
            for (auto it = frame_info.callee_saved_regs.rbegin(); it != frame_info.callee_saved_regs.rend(); ++it) {
                if (backend::reg_is_gpr(*it)) encoder.pop_r(*it);
            }
            encoder.pop_r((options_.arch == TargetArch::X86_64) ? backend::Reg::RBP : backend::Reg::EBP);
            encoder.ret();

            fn_sym.size = encoder.code_size() - fn_sym.offset;
            unit.symbols.push_back(fn_sym);

            auto push_cpp_alias = [&](const std::string& alias_name) {
                if (alias_name.empty() || alias_name == fn->name) return;
                for (const auto& existing : unit.symbols) {
                    if (!existing.is_external && existing.name == alias_name) return;
                }
                backend::SymbolDef alias_sym = fn_sym;
                alias_sym.name = alias_name;
                alias_sym.is_global = true;
                alias_sym.is_hidden = false;
                alias_sym.is_exported = fn->is_export_cpp;
                unit.symbols.push_back(std::move(alias_sym));
            };

            if (fn->cpp_lowered && !fn->cpp_lowered->mangled_name.empty() &&
                !fn->is_export_c && !fn->is_extern_c && fn->name != "main") {
                push_cpp_alias(fn->cpp_lowered->mangled_name);
            }
            if (!fn->cpp_ctor_base_alias.empty() &&
                fn->cpp_ctor_base_alias != (fn->cpp_lowered ? fn->cpp_lowered->mangled_name : "")) {
                push_cpp_alias(fn->cpp_ctor_base_alias);
            }
            if (!fn->cpp_dtor_base_alias.empty() &&
                fn->cpp_dtor_base_alias != (fn->cpp_lowered ? fn->cpp_lowered->mangled_name : "")) {
                push_cpp_alias(fn->cpp_dtor_base_alias);
            }
            if (fn->is_export_cpp && fn->is_destructor) {
                if (!fn->cpp_dtor_deleting_alias.empty()) {
                    pending_vtable_dtors.push_back({fn->cpp_dtor_deleting_alias, fn->owner_class, cppabi::VTableSlotKind::DeletingDtor, true, fn->name});
                }
                if (!fn->cpp_dtor_scalar_deleting_alias.empty()) {
                    pending_vtable_dtors.push_back({fn->cpp_dtor_scalar_deleting_alias, fn->owner_class, cppabi::VTableSlotKind::ScalarDeletingDtor, true, fn->name});
                }
            }
        }

        // In --freestanding, provide weak default bump allocator for grass_alloc / grass_free
        // when not strongly defined by the user's kernel.
        if (options_.freestanding && options_.arch == TargetArch::X86_64) {
            auto has_strong_def = [&](const std::string& sname) {
                for (const auto& s : unit.symbols) {
                    if (s.name == sname && !s.is_external) return true;
                }
                return false;
            };
            bool need_alloc = !has_strong_def("grass_alloc");
            bool need_free = !has_strong_def("grass_free");
            if (need_alloc || need_free) {
                auto remove_ext_sym = [&](const std::string& sname) {
                    unit.symbols.erase(
                        std::remove_if(unit.symbols.begin(), unit.symbols.end(),
                                       [&](const backend::SymbolDef& s) { return s.is_external && s.name == sname; }),
                        unit.symbols.end());
                };
                if (need_alloc) {
                    unit.bss_size = (unit.bss_size + 15) & ~15ULL;
                    uint64_t cur_off = unit.bss_size;
                    unit.bss_size += 8;
                    unit.bss_size = (unit.bss_size + 15) & ~15ULL;
                    uint64_t pool_off = unit.bss_size;
                    constexpr uint64_t kPoolSize = 1024 * 1024;
                    unit.bss_size += kPoolSize;

                    backend::SymbolDef cur_sym;
                    cur_sym.name = "__grass_fs_heap_cur";
                    cur_sym.section = backend::SectionKind::Bss;
                    cur_sym.offset = cur_off;
                    cur_sym.size = 8;
                    cur_sym.is_global = false;
                    cur_sym.is_external = false;
                    unit.symbols.push_back(cur_sym);

                    backend::SymbolDef pool_sym;
                    pool_sym.name = "__grass_fs_heap_pool";
                    pool_sym.section = backend::SectionKind::Bss;
                    pool_sym.offset = pool_off;
                    pool_sym.size = kPoolSize;
                    pool_sym.is_global = false;
                    pool_sym.is_external = false;
                    unit.symbols.push_back(pool_sym);

                    remove_ext_sym("grass_alloc");
                    uint64_t fn_start = encoder.code_size();
                    backend::Reg arg0 = (options_.abi == TargetABI::Win64) ? backend::Reg::RCX : backend::Reg::RDI;
                    encoder.mov_rr(backend::Reg::RAX, arg0);
                    encoder.add_ri(backend::Reg::RAX, 15);
                    encoder.and_ri(backend::Reg::RAX, -16);
                    backend::LabelId nz_lbl = encoder.create_label();
                    backend::LabelId fail_lbl = encoder.create_label();
                    encoder.test_rr(backend::Reg::RAX, backend::Reg::RAX);
                    encoder.jcc_label(backend::CondCode::NZ, nz_lbl);
                    encoder.mov_ri32(backend::Reg::EAX, 16);
                    encoder.bind_label(nz_lbl);
                    encoder.lea_symbol(backend::Reg::R10, "__grass_fs_heap_cur");
                    encoder.mov_rm(backend::Reg::R11, backend::mem(backend::Reg::R10, 0, 8));
                    encoder.add_rr(backend::Reg::RAX, backend::Reg::R11);
                    encoder.mov_ri64(backend::Reg::R9, static_cast<int64_t>(kPoolSize));
                    encoder.cmp_rr(backend::Reg::RAX, backend::Reg::R9);
                    encoder.jcc_label(backend::CondCode::A, fail_lbl);
                    encoder.mov_mr(backend::mem(backend::Reg::R10, 0, 8), backend::Reg::RAX);
                    encoder.lea_symbol(backend::Reg::RAX, "__grass_fs_heap_pool");
                    encoder.add_rr(backend::Reg::RAX, backend::Reg::R11);
                    encoder.ret();
                    encoder.bind_label(fail_lbl);
                    encoder.mov_ri32(backend::Reg::EAX, 0);
                    encoder.ret();

                    backend::SymbolDef alloc_sym;
                    alloc_sym.name = "grass_alloc";
                    alloc_sym.section = backend::SectionKind::Text;
                    alloc_sym.offset = fn_start;
                    alloc_sym.size = encoder.code_size() - fn_start;
                    alloc_sym.is_global = true;
                    alloc_sym.is_external = false;
                    alloc_sym.is_weak = true;
                    unit.symbols.push_back(alloc_sym);
                }
                if (need_free) {
                    remove_ext_sym("grass_free");
                    uint64_t free_start = encoder.code_size();
                    encoder.ret();
                    backend::SymbolDef free_sym;
                    free_sym.name = "grass_free";
                    free_sym.section = backend::SectionKind::Text;
                    free_sym.offset = free_start;
                    free_sym.size = encoder.code_size() - free_start;
                    free_sym.is_global = true;
                    free_sym.is_external = false;
                    free_sym.is_weak = true;
                    unit.symbols.push_back(free_sym);
                }
            }

            // Weak default kernel 4KB page allocator (alloc_page / free_page)
            auto remove_ext = [&](const std::string& sname) {
                unit.symbols.erase(
                    std::remove_if(unit.symbols.begin(), unit.symbols.end(),
                                   [&](const backend::SymbolDef& s) { return s.is_external && s.name == sname; }),
                    unit.symbols.end());
            };
            bool need_alloc_page = !has_strong_def("alloc_page");
            bool need_free_page  = !has_strong_def("free_page");
            if (need_alloc_page || need_free_page) {
                unit.bss_size = (unit.bss_size + 15) & ~15ULL;
                uint64_t pnext_off = unit.bss_size; unit.bss_size += 8;
                uint64_t phead_off = unit.bss_size; unit.bss_size += 8;
                unit.bss_size = (unit.bss_size + 15) & ~15ULL;
                uint64_t ppool_off = unit.bss_size;
                constexpr uint64_t kNumPages = 256;
                constexpr uint64_t kPagePoolBytes = (kNumPages + 1) * 4096ULL;
                unit.bss_size += kPagePoolBytes;

                auto add_bss_sym = [&](const std::string& nm, uint64_t off, uint64_t sz) {
                    backend::SymbolDef sd;
                    sd.name = nm;
                    sd.section = backend::SectionKind::Bss;
                    sd.offset = off;
                    sd.size = sz;
                    sd.is_global = false;
                    sd.is_external = false;
                    unit.symbols.push_back(sd);
                };
                add_bss_sym("__grass_fs_page_next", pnext_off, 8);
                add_bss_sym("__grass_fs_page_free_head", phead_off, 8);
                add_bss_sym("__grass_fs_page_pool", ppool_off, kPagePoolBytes);

                if (need_alloc_page) {
                    remove_ext("alloc_page");
                    uint64_t fn_start = encoder.code_size();
                    backend::LabelId fresh_lbl = encoder.create_label();
                    backend::LabelId fail_lbl = encoder.create_label();
                    encoder.lea_symbol(backend::Reg::R10, "__grass_fs_page_free_head");
                    encoder.mov_rm(backend::Reg::RAX, backend::mem(backend::Reg::R10, 0, 8));
                    encoder.test_rr(backend::Reg::RAX, backend::Reg::RAX);
                    encoder.jcc_label(backend::CondCode::Z, fresh_lbl);
                    encoder.mov_rm(backend::Reg::R11, backend::mem(backend::Reg::RAX, 0, 8));
                    encoder.mov_mr(backend::mem(backend::Reg::R10, 0, 8), backend::Reg::R11);
                    encoder.ret();
                    encoder.bind_label(fresh_lbl);
                    encoder.lea_symbol(backend::Reg::R10, "__grass_fs_page_pool");
                    encoder.add_ri(backend::Reg::R10, 4095);
                    encoder.and_ri(backend::Reg::R10, -4096);
                    encoder.lea_symbol(backend::Reg::R11, "__grass_fs_page_next");
                    encoder.mov_rm(backend::Reg::RAX, backend::mem(backend::Reg::R11, 0, 8));
                    encoder.mov_ri64(backend::Reg::R9, static_cast<int64_t>(kNumPages * 4096ULL));
                    encoder.cmp_rr(backend::Reg::RAX, backend::Reg::R9);
                    encoder.jcc_label(backend::CondCode::AE, fail_lbl);
                    encoder.mov_rr(backend::Reg::R9, backend::Reg::RAX);
                    encoder.add_ri(backend::Reg::R9, 4096);
                    encoder.mov_mr(backend::mem(backend::Reg::R11, 0, 8), backend::Reg::R9);
                    encoder.add_rr(backend::Reg::RAX, backend::Reg::R10);
                    encoder.ret();
                    encoder.bind_label(fail_lbl);
                    encoder.xor_rr(backend::Reg::RAX, backend::Reg::RAX);
                    encoder.ret();

                    backend::SymbolDef ap_sym;
                    ap_sym.name = "alloc_page";
                    ap_sym.section = backend::SectionKind::Text;
                    ap_sym.offset = fn_start;
                    ap_sym.size = encoder.code_size() - fn_start;
                    ap_sym.is_global = true;
                    ap_sym.is_external = false;
                    ap_sym.is_weak = true;
                    unit.symbols.push_back(ap_sym);
                }
                if (need_free_page) {
                    remove_ext("free_page");
                    uint64_t fn_start = encoder.code_size();
                    backend::Reg arg0 = (options_.abi == TargetABI::Win64) ? backend::Reg::RCX : backend::Reg::RDI;
                    backend::LabelId done_lbl = encoder.create_label();
                    encoder.test_rr(arg0, arg0);
                    encoder.jcc_label(backend::CondCode::Z, done_lbl);
                    encoder.test_ri(arg0, 0xFFF);
                    encoder.jcc_label(backend::CondCode::NZ, done_lbl);
                    encoder.lea_symbol(backend::Reg::R10, "__grass_fs_page_free_head");
                    encoder.mov_rm(backend::Reg::R11, backend::mem(backend::Reg::R10, 0, 8));
                    encoder.mov_mr(backend::mem(arg0, 0, 8), backend::Reg::R11);
                    encoder.mov_mr(backend::mem(backend::Reg::R10, 0, 8), arg0);
                    encoder.bind_label(done_lbl);
                    encoder.ret();

                    backend::SymbolDef fp_sym;
                    fp_sym.name = "free_page";
                    fp_sym.section = backend::SectionKind::Text;
                    fp_sym.offset = fn_start;
                    fp_sym.size = encoder.code_size() - fn_start;
                    fp_sym.is_global = true;
                    fp_sym.is_external = false;
                    fp_sym.is_weak = true;
                    unit.symbols.push_back(fp_sym);
                }
            }

            // Weak Multiboot2 info struct + accessors (overridable by bootloader/C kernel)
            if (!has_strong_def("grass_multiboot_info")) {
                while ((unit.data.size() & 7ULL) != 0) unit.data.push_back(0);
                uint64_t mb_off = unit.data.size();
                auto push_u32 = [&](uint32_t v) {
                    for (int i = 0; i < 4; ++i) unit.data.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
                };
                auto push_u64 = [&](uint64_t v) {
                    for (int i = 0; i < 8; ++i) unit.data.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
                };
                push_u64(0x00000000E0000000ULL); // +0: fb_addr (LFB default)
                push_u32(1024);                   // +8: fb_width
                push_u32(768);                    // +12: fb_height
                push_u32(4096);                   // +16: fb_pitch
                push_u32(32);                     // +20: fb_bpp (low byte) + pad
                push_u64(131072ULL);              // +24: mem_kb (128 MB default)

                remove_ext("grass_multiboot_info");
                backend::SymbolDef mb_sym;
                mb_sym.name = "grass_multiboot_info";
                mb_sym.section = backend::SectionKind::Data;
                mb_sym.offset = mb_off;
                mb_sym.size = 32;
                mb_sym.is_global = true;
                mb_sym.is_external = false;
                mb_sym.is_weak = true;
                unit.symbols.push_back(mb_sym);
            }

            auto emit_mb_getter = [&](const std::string& fn_name, int32_t field_off, uint8_t width) {
                if (has_strong_def(fn_name)) return;
                remove_ext(fn_name);
                uint64_t fn_start = encoder.code_size();
                encoder.lea_symbol(backend::Reg::R10, "grass_multiboot_info");
                if (width == 8) {
                    encoder.mov_rm(backend::Reg::RAX, backend::mem(backend::Reg::R10, field_off, 8));
                } else if (width == 4) {
                    encoder.mov_rm(backend::Reg::EAX, backend::mem(backend::Reg::R10, field_off, 4));
                } else {
                    encoder.movzx_rm8(backend::Reg::RAX, backend::mem(backend::Reg::R10, field_off, 1));
                }
                encoder.ret();

                backend::SymbolDef gs;
                gs.name = fn_name;
                gs.section = backend::SectionKind::Text;
                gs.offset = fn_start;
                gs.size = encoder.code_size() - fn_start;
                gs.is_global = true;
                gs.is_external = false;
                gs.is_weak = true;
                unit.symbols.push_back(gs);
            };
            emit_mb_getter("mb_fb_addr",   0, 8);
            emit_mb_getter("mb_fb_width",  8, 4);
            emit_mb_getter("mb_fb_height", 12, 4);
            emit_mb_getter("mb_fb_pitch",  16, 4);
            emit_mb_getter("mb_fb_bpp",    20, 1);
            emit_mb_getter("mb_mem_kb",    24, 8);
        }

        // Emit C++ ABI this-adjusting thunks and virtual dtor slot wrappers
        if (options_.arch == TargetArch::X86_64) {
            auto has_defined_sym = [&](const std::string& sname) {
                for (const auto& s : unit.symbols) {
                    if (s.name == sname && !s.is_external) return true;
                }
                return false;
            };
            cppabi::AbiContext abi_ctx(module.cpp_abi_target);
            for (const auto& td : module.cpp_thunks) {
                if (td.thunk_symbol.empty() || has_defined_sym(td.thunk_symbol)) continue;
                uint64_t t_start = encoder.code_size();
                backend::Reg this_reg = (options_.abi == TargetABI::Win64) ? backend::Reg::RCX : backend::Reg::RDI;
                auto owner_rec = cppabi::RecordDecl::create(td.subobject_name.empty() ? "ThunkTarget" : td.subobject_name);
                auto tfd = cppabi::FunctionDecl::from_method(owner_rec, td.target_method);
                cppabi::CallAbiInfo ca = abi_ctx.calling_convention(tfd);
                for (const auto& arg : ca.args) {
                    if (arg.role == cppabi::ArgRole::This && !arg.registers.empty()) {
                        this_reg = cppabi_reg_to_backend_reg(arg.registers[0]);
                        break;
                    }
                }
                if (td.this_adjustment != 0) {
                    encoder.add_ri(this_reg, static_cast<int32_t>(td.this_adjustment));
                }
                encoder.jmp_extern(td.target_symbol);

                backend::SymbolDef ts;
                ts.name = td.thunk_symbol;
                ts.section = backend::SectionKind::Text;
                ts.offset = t_start;
                ts.size = encoder.code_size() - t_start;
                ts.is_global = true;
                ts.is_hidden = false;
                bool target_exported = false;
                for (const auto& s : unit.symbols) {
                    if (!s.is_external && s.name == td.target_symbol && s.is_exported) {
                        target_exported = true;
                        break;
                    }
                }
                ts.is_exported = target_exported;
                ts.is_external = false;
                unit.symbols.push_back(std::move(ts));
            }

            for (const auto& dslot : pending_vtable_dtors) {
                if (has_defined_sym(dslot.symbol_name)) continue;
                std::string raw_dtor = !dslot.target_sym.empty() ? dslot.target_sym : (dslot.defining_class + "__dtor");
                bool has_raw = has_defined_sym(raw_dtor);
                backend::Reg arg0 = (options_.abi == TargetABI::Win64) ? backend::Reg::RCX : backend::Reg::RDI;
                uint64_t w_start = encoder.code_size();
                if (dslot.kind == cppabi::VTableSlotKind::ScalarDeletingDtor) {
                    if (has_raw) {
                        encoder.push_r(backend::Reg::RBX);
                        encoder.mov_rr(backend::Reg::RBX, arg0);
                        encoder.sub_ri(backend::Reg::RSP, 32);
                        encoder.call_extern(raw_dtor);
                        encoder.mov_rr(backend::Reg::RAX, backend::Reg::RBX);
                        encoder.add_ri(backend::Reg::RSP, 32);
                        encoder.pop_r(backend::Reg::RBX);
                        encoder.ret();
                    } else {
                        encoder.mov_rr(backend::Reg::RAX, arg0);
                        encoder.ret();
                    }
                } else {
                    if (has_raw) {
                        encoder.jmp_extern(raw_dtor);
                    } else {
                        encoder.ret();
                    }
                }
                backend::SymbolDef ws;
                ws.name = dslot.symbol_name;
                ws.section = backend::SectionKind::Text;
                ws.offset = w_start;
                ws.size = encoder.code_size() - w_start;
                ws.is_global = true;
                ws.is_hidden = false;
                ws.is_exported = dslot.is_export;
                ws.is_external = false;
                unit.symbols.push_back(std::move(ws));
            }
        }

        unit.text = encoder.code();
        unit.relocations = encoder.relocations();
        unit.relocations.insert(unit.relocations.end(), rodata_relocs.begin(), rodata_relocs.end());

        // Attach Grass debug table into .rodata
        debug_builder.set_text_bounds(0x1000, encoder.code_size());
        std::vector<uint8_t> debug_bytes = debug_builder.serialize();
        if (!debug_bytes.empty()) {
            uint64_t debug_table_offset = unit.rodata.size();
            while (debug_table_offset % 16 != 0) {
                unit.rodata.push_back(0);
                debug_table_offset++;
            }
            unit.rodata.insert(unit.rodata.end(), debug_bytes.begin(), debug_bytes.end());

            backend::SymbolDef debug_sym;
            debug_sym.name = "__grass_debug_table";
            debug_sym.section = backend::SectionKind::RoData;
            debug_sym.offset = debug_table_offset;
            debug_sym.size = debug_bytes.size();
            debug_sym.is_global = !options_.emit_shared;
            debug_sym.is_hidden = options_.emit_shared;
            debug_sym.is_external = false;
            unit.symbols.push_back(debug_sym);
        }
        return true;
    }
} // namespace grass::codegen
