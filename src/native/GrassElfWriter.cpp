#include "native/GrassElfWriter.h"

namespace grass::backend {

    std::vector<uint8_t> GrassElfWriter::generate_syscall_wrapper(LinuxSyscall sc) {
        std::vector<uint8_t> code;
        uint32_t num = static_cast<uint32_t>(sc);

        switch (sc) {
            case LinuxSyscall::SysWrite:
            case LinuxSyscall::SysOpen:
            case LinuxSyscall::SysClose:
            case LinuxSyscall::SysMunmap:
            case LinuxSyscall::SysExit: {
                // mov eax, num (B8 imm32)
                code.push_back(0xB8);
                code.push_back(static_cast<uint8_t>(num & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 16) & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 24) & 0xFF));
                // syscall (0F 05)
                code.push_back(0x0F);
                code.push_back(0x05);
                // ret (C3)
                code.push_back(0xC3);
                break;
            }
            case LinuxSyscall::SysMmap: {
                // SysV 4th argument is in RCX, while Linux syscall expects R10
                // mov r10, rcx (49 89 CA)
                code.push_back(0x49);
                code.push_back(0x89);
                code.push_back(0xCA);
                // mov eax, 9 (B8 09 00 00 00)
                code.push_back(0xB8);
                code.push_back(static_cast<uint8_t>(num & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 16) & 0xFF));
                code.push_back(static_cast<uint8_t>((num >> 24) & 0xFF));
                // syscall (0F 05)
                code.push_back(0x0F);
                code.push_back(0x05);
                // ret (C3)
                code.push_back(0xC3);
                break;
            }
            default:
                break;
        }
        return code;
    }

    bool GrassElfWriter::inject_syscall_wrapper(CompiledUnit& unit, LinuxSyscall sc, const std::string& name) {
        std::string sym_name = name;
        if (sym_name.empty()) {
            switch (sc) {
                case LinuxSyscall::SysWrite:  sym_name = "sys_write"; break;
                case LinuxSyscall::SysOpen:   sym_name = "sys_open"; break;
                case LinuxSyscall::SysClose:  sym_name = "sys_close"; break;
                case LinuxSyscall::SysMmap:   sym_name = "sys_mmap"; break;
                case LinuxSyscall::SysMunmap: sym_name = "sys_munmap"; break;
                case LinuxSyscall::SysExit:   sym_name = "sys_exit"; break;
            }
        }

        for (const auto& s : unit.symbols) {
            if (s.name == sym_name && s.section == SectionKind::Text) {
                return true;
            }
        }

        std::vector<uint8_t> wrapper = generate_syscall_wrapper(sc);
        if (wrapper.empty()) {
            return false;
        }

        // Align code to 16 bytes using NOP (0x90)
        while (unit.text.size() % 16 != 0) {
            unit.text.push_back(0x90);
        }

        uint64_t offset = unit.text.size();
        unit.text.insert(unit.text.end(), wrapper.begin(), wrapper.end());

        SymbolDef sym;
        sym.name = sym_name;
        sym.section = SectionKind::Text;
        sym.offset = offset;
        sym.size = wrapper.size();
        sym.is_global = true;
        sym.is_external = false;
        unit.symbols.push_back(sym);

        return true;
    }

    bool GrassElfWriter::inject_missing_syscalls(CompiledUnit& unit) {
        bool injected_any = true;
        while (injected_any) {
            injected_any = false;
            std::vector<RelocEntry> rels_snapshot = unit.relocations;
            for (const auto& rel : rels_snapshot) {
                bool defined = false;
                for (const auto& s : unit.symbols) {
                    if (s.name == rel.symbol_name) {
                        defined = true;
                        break;
                    }
                }
                if (defined) continue;
                injected_any = true;
                if (rel.symbol_name == "sys_write" || rel.symbol_name == "write") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysWrite, rel.symbol_name);
                } else if (rel.symbol_name == "sys_open" || rel.symbol_name == "open") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysOpen, rel.symbol_name);
                } else if (rel.symbol_name == "sys_close" || rel.symbol_name == "close") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysClose, rel.symbol_name);
                } else if (rel.symbol_name == "sys_mmap" || rel.symbol_name == "mmap") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysMmap, rel.symbol_name);
                } else if (rel.symbol_name == "sys_munmap" || rel.symbol_name == "munmap") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysMunmap, rel.symbol_name);
                } else if (rel.symbol_name == "sys_exit" || rel.symbol_name == "exit") {
                    inject_syscall_wrapper(unit, LinuxSyscall::SysExit, rel.symbol_name);
                } else if (rel.symbol_name == "system") {
                    auto add_ro_str = [&](const std::string& sname, const std::string& txt) {
                        for (const auto& s : unit.symbols) {
                            if (s.name == sname && !s.is_external) return;
                        }
                        while (unit.rodata.size() % 16 != 0) unit.rodata.push_back(0);
                        uint64_t off = unit.rodata.size();
                        unit.rodata.insert(unit.rodata.end(), txt.begin(), txt.end());
                        unit.rodata.push_back(0);
                        SymbolDef sym;
                        sym.name = sname;
                        sym.section = SectionKind::RoData;
                        sym.offset = off;
                        sym.size = txt.size() + 1;
                        sym.is_global = true;
                        sym.is_external = false;
                        unit.symbols.push_back(sym);
                    };
                    add_ro_str("__grass_sh_path", "/bin/sh");
                    add_ro_str("__grass_sh_c", "-c");

                    std::vector<uint8_t> code;
                    auto emit = [&](std::initializer_list<uint8_t> b) { code.insert(code.end(), b); };
                    emit({0x48, 0x85, 0xFF});                                     // test rdi, rdi
                    emit({0x74, 0x00}); size_t jz_null = code.size() - 1;         // jz .check_sh
                    emit({0x80, 0x3F, 0x00});                                     // cmp byte ptr [rdi], 0
                    emit({0x75, 0x00}); size_t jnz_fork = code.size() - 1;        // jnz .do_fork

                    size_t check_sh = code.size();
                    code[jz_null] = static_cast<uint8_t>(check_sh - (jz_null + 1));
                    size_t rel_sh1 = code.size() + 3;
                    emit({0x48, 0x8D, 0x3D, 0x00, 0x00, 0x00, 0x00});             // lea rdi, [rip + __grass_sh_path]
                    emit({0xBE, 0x01, 0x00, 0x00, 0x00});                         // mov esi, 1 (X_OK)
                    emit({0xB8, 0x15, 0x00, 0x00, 0x00});                         // mov eax, 21 (sys_access)
                    emit({0x0F, 0x05});                                           // syscall
                    emit({0x85, 0xC0});                                           // test eax, eax
                    emit({0x0F, 0x94, 0xC0});                                     // sete al
                    emit({0x0F, 0xB6, 0xC0});                                     // movzx eax, al
                    emit({0xC3});                                                 // ret

                    size_t do_fork = code.size();
                    code[jnz_fork] = static_cast<uint8_t>(do_fork - (jnz_fork + 1));
                    emit({0x53});                                                 // push rbx
                    emit({0x48, 0x83, 0xEC, 0x30});                               // sub rsp, 48
                    emit({0x48, 0x89, 0xFB});                                     // mov rbx, rdi
                    emit({0xB8, 0x39, 0x00, 0x00, 0x00});                         // mov eax, 57 (sys_fork)
                    emit({0x0F, 0x05});                                           // syscall
                    emit({0x48, 0x85, 0xC0});                                     // test rax, rax
                    emit({0x78, 0x00}); size_t js_err1 = code.size() - 1;         // js .err
                    emit({0x75, 0x00}); size_t jnz_par = code.size() - 1;         // jnz .parent

                    // Child: execve("/bin/sh", ["/bin/sh", "-c", cmd, NULL], NULL)
                    size_t rel_sh2 = code.size() + 3;
                    emit({0x48, 0x8D, 0x3D, 0x00, 0x00, 0x00, 0x00});             // lea rdi, [rip + __grass_sh_path]
                    size_t rel_c = code.size() + 3;
                    emit({0x48, 0x8D, 0x0D, 0x00, 0x00, 0x00, 0x00});             // lea rcx, [rip + __grass_sh_c]
                    emit({0x48, 0x89, 0x3C, 0x24});                               // mov [rsp + 0], rdi
                    emit({0x48, 0x89, 0x4C, 0x24, 0x08});                         // mov [rsp + 8], rcx
                    emit({0x48, 0x89, 0x5C, 0x24, 0x10});                         // mov [rsp + 16], rbx
                    emit({0x48, 0xC7, 0x44, 0x24, 0x18, 0x00, 0x00, 0x00, 0x00}); // mov qword ptr [rsp + 24], 0
                    emit({0x48, 0x89, 0xE6});                                     // mov rsi, rsp
                    emit({0x31, 0xD2});                                           // xor edx, edx
                    emit({0xB8, 0x3B, 0x00, 0x00, 0x00});                         // mov eax, 59 (sys_execve)
                    emit({0x0F, 0x05});                                           // syscall
                    emit({0xBF, 0x7F, 0x00, 0x00, 0x00});                         // mov edi, 127
                    emit({0xB8, 0x3C, 0x00, 0x00, 0x00});                         // mov eax, 60 (sys_exit)
                    emit({0x0F, 0x05});                                           // syscall

                    size_t parent = code.size();
                    code[jnz_par] = static_cast<uint8_t>(parent - (jnz_par + 1));
                    emit({0x48, 0x89, 0xC7});                                     // mov rdi, rax
                    emit({0x48, 0x8D, 0x74, 0x24, 0x20});                         // lea rsi, [rsp + 32]
                    emit({0x31, 0xD2});                                           // xor edx, edx
                    emit({0x45, 0x31, 0xD2});                                     // xor r10d, r10d
                    emit({0xB8, 0x3D, 0x00, 0x00, 0x00});                         // mov eax, 61 (sys_wait4)
                    emit({0x0F, 0x05});                                           // syscall
                    emit({0x48, 0x85, 0xC0});                                     // test rax, rax
                    emit({0x78, 0x00}); size_t js_err2 = code.size() - 1;         // js .err
                    emit({0x8B, 0x44, 0x24, 0x20});                               // mov eax, [rsp + 32]
                    emit({0x89, 0xC1});                                           // mov ecx, eax
                    emit({0x83, 0xE1, 0x7F});                                     // and ecx, 0x7F
                    emit({0x75, 0x00}); size_t jnz_sig = code.size() - 1;         // jnz .err
                    emit({0xC1, 0xE8, 0x08});                                     // shr eax, 8
                    emit({0x25, 0xFF, 0x00, 0x00, 0x00});                         // and eax, 0xFF
                    emit({0xEB, 0x00}); size_t jmp_done = code.size() - 1;        // jmp .done

                    size_t err_lbl = code.size();
                    code[js_err1] = static_cast<uint8_t>(err_lbl - (js_err1 + 1));
                    code[js_err2] = static_cast<uint8_t>(err_lbl - (js_err2 + 1));
                    code[jnz_sig] = static_cast<uint8_t>(err_lbl - (jnz_sig + 1));
                    emit({0x48, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF});             // mov rax, -1

                    size_t done_lbl = code.size();
                    code[jmp_done] = static_cast<uint8_t>(done_lbl - (jmp_done + 1));
                    emit({0x48, 0x83, 0xC4, 0x30, 0x5B, 0xC3});                   // add rsp, 48; pop rbx; ret

                    while (unit.text.size() % 16 != 0) unit.text.push_back(0x90);
                    uint64_t fn_off = unit.text.size();
                    unit.text.insert(unit.text.end(), code.begin(), code.end());

                    SymbolDef fn_sym;
                    fn_sym.name = "system";
                    fn_sym.section = SectionKind::Text;
                    fn_sym.offset = fn_off;
                    fn_sym.size = code.size();
                    fn_sym.is_global = true;
                    fn_sym.is_external = false;
                    unit.symbols.push_back(fn_sym);

                    unit.relocations.push_back({ SectionKind::Text, fn_off + rel_sh1, "__grass_sh_path", RelocType::Rel32, -4 });
                    unit.relocations.push_back({ SectionKind::Text, fn_off + rel_sh2, "__grass_sh_path", RelocType::Rel32, -4 });
                    unit.relocations.push_back({ SectionKind::Text, fn_off + rel_c,   "__grass_sh_c",    RelocType::Rel32, -4 });
                } else if (rel.symbol_name == "grass_alloc" || rel.symbol_name == "alloc" || rel.symbol_name == "memory_alloc") {
                    std::vector<uint8_t> code;
                    auto emit = [&](std::initializer_list<uint8_t> b) { code.insert(code.end(), b); };
                    emit({0x48, 0x85, 0xFF});                                     // test rdi, rdi
                    emit({0x7E, 0x00}); size_t jle_err = code.size() - 1;         // jle .err
                    emit({0x48, 0xB8, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x7F, 0x00, 0x00}); // mov rax, 0x7FFFFFFF0000
                    emit({0x48, 0x39, 0xC7});                                     // cmp rdi, rax
                    emit({0x77, 0x00}); size_t ja_err = code.size() - 1;          // ja .err
                    emit({0x53});                                                 // push rbx
                    emit({0x48, 0x89, 0xFB});                                     // mov rbx, rdi (size)
                    emit({0x48, 0x8D, 0x77, 0x10});                               // lea rsi, [rdi + 16]
                    emit({0x31, 0xFF});                                           // xor edi, edi
                    emit({0xBA, 0x03, 0x00, 0x00, 0x00});                         // mov edx, 3 (PROT_READ|PROT_WRITE)
                    emit({0x41, 0xBA, 0x22, 0x00, 0x00, 0x00});                   // mov r10d, 0x22 (MAP_PRIVATE|MAP_ANONYMOUS)
                    emit({0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF});             // mov r8, -1
                    emit({0x45, 0x31, 0xC9});                                     // xor r9d, r9d
                    emit({0xB8, 0x09, 0x00, 0x00, 0x00});                         // mov eax, 9 (sys_mmap)
                    emit({0x0F, 0x05});                                           // syscall
                    emit({0x48, 0x3D, 0x01, 0xF0, 0xFF, 0xFF});                   // cmp rax, -4095
                    emit({0x73, 0x00}); size_t jae_perr = code.size() - 1;        // jae .pop_err
                    emit({0x48, 0x8D, 0x4B, 0x10});                               // lea rcx, [rbx + 16]
                    emit({0x48, 0x89, 0x08});                                     // mov [rax], rcx (total_bytes)
                    emit({0x48, 0x89, 0x58, 0x08});                               // mov [rax + 8], rbx (req_size)
                    emit({0x48, 0x83, 0xC0, 0x10});                               // add rax, 16
                    emit({0x5B, 0xC3});                                           // pop rbx; ret

                    size_t pop_err = code.size();
                    code[jae_perr] = static_cast<uint8_t>(pop_err - (jae_perr + 1));
                    emit({0x31, 0xC0, 0x5B, 0xC3});                               // xor eax, eax; pop rbx; ret

                    size_t err_lbl = code.size();
                    code[jle_err] = static_cast<uint8_t>(err_lbl - (jle_err + 1));
                    code[ja_err]  = static_cast<uint8_t>(err_lbl - (ja_err + 1));
                    emit({0x31, 0xC0, 0xC3});                                     // xor eax, eax; ret

                    while (unit.text.size() % 16 != 0) unit.text.push_back(0x90);
                    uint64_t off = unit.text.size();
                    unit.text.insert(unit.text.end(), code.begin(), code.end());
                    unit.symbols.push_back({ rel.symbol_name, SectionKind::Text, off, code.size(), true, false });
                } else if (rel.symbol_name == "grass_free" || rel.symbol_name == "free") {
                    std::vector<uint8_t> code = {
                        0x48, 0x85, 0xFF,                   // test rdi, rdi
                        0x74, 0x0E,                         // jz +14
                        0x48, 0x83, 0xEF, 0x10,             // sub rdi, 16
                        0x48, 0x8B, 0x37,                   // mov rsi, [rdi]
                        0xB8, 0x0B, 0x00, 0x00, 0x00,       // mov eax, 11 (sys_munmap)
                        0x0F, 0x05,                         // syscall
                        0xC3                                // ret
                    };
                    while (unit.text.size() % 16 != 0) unit.text.push_back(0x90);
                    uint64_t off = unit.text.size();
                    unit.text.insert(unit.text.end(), code.begin(), code.end());
                    unit.symbols.push_back({ rel.symbol_name, SectionKind::Text, off, code.size(), true, false });
                } else if (rel.symbol_name == "grass_realloc" || rel.symbol_name == "realloc") {
                    std::vector<uint8_t> code;
                    auto emit = [&](std::initializer_list<uint8_t> b) { code.insert(code.end(), b); };
                    emit({0x48, 0x85, 0xF6});                                     // test rsi, rsi
                    emit({0x7F, 0x03});                                           // jg +3
                    emit({0x31, 0xC0, 0xC3});                                     // xor eax, eax; ret
                    emit({0x48, 0x85, 0xFF});                                     // test rdi, rdi
                    emit({0x75, 0x08});                                           // jnz +8
                    emit({0x48, 0x89, 0xF7});                                     // mov rdi, rsi
                    size_t rel_alloc_jmp = code.size() + 1;
                    emit({0xE9, 0x00, 0x00, 0x00, 0x00});                         // jmp grass_alloc
                    emit({0x48, 0x8B, 0x47, 0xF8});                               // mov rax, [rdi - 8] (old_size)
                    emit({0x48, 0x39, 0xC6});                                     // cmp rsi, rax
                    emit({0x77, 0x04});                                           // ja +4
                    emit({0x48, 0x89, 0xF8, 0xC3});                               // mov rax, rdi; ret
                    emit({0x53, 0x41, 0x54, 0x41, 0x55});                         // push rbx; push r12; push r13
                    emit({0x48, 0x89, 0xFB});                                     // mov rbx, rdi (old_ptr)
                    emit({0x49, 0x89, 0xC4});                                     // mov r12, rax (old_size)
                    emit({0x48, 0x89, 0xF7});                                     // mov rdi, rsi (new_size)
                    size_t rel_alloc_call = code.size() + 1;
                    emit({0xE8, 0x00, 0x00, 0x00, 0x00});                         // call grass_alloc
                    emit({0x48, 0x85, 0xC0});                                     // test rax, rax
                    emit({0x74, 0x00}); size_t jz_fail = code.size() - 1;         // jz .done
                    emit({0x49, 0x89, 0xC5});                                     // mov r13, rax (new_ptr)
                    emit({0x48, 0x89, 0xC7});                                     // mov rdi, rax
                    emit({0x48, 0x89, 0xDE});                                     // mov rsi, rbx
                    emit({0x4C, 0x89, 0xE1});                                     // mov rcx, r12
                    emit({0xF3, 0xA4});                                           // rep movsb
                    emit({0x48, 0x89, 0xDF});                                     // mov rdi, rbx
                    size_t rel_free_call = code.size() + 1;
                    emit({0xE8, 0x00, 0x00, 0x00, 0x00});                         // call grass_free
                    emit({0x4C, 0x89, 0xE8});                                     // mov rax, r13
                    size_t done_lbl = code.size();
                    code[jz_fail] = static_cast<uint8_t>(done_lbl - (jz_fail + 1));
                    emit({0x41, 0x5D, 0x41, 0x5C, 0x5B, 0xC3});                   // pop r13; pop r12; pop rbx; ret

                    while (unit.text.size() % 16 != 0) unit.text.push_back(0x90);
                    uint64_t off = unit.text.size();
                    unit.text.insert(unit.text.end(), code.begin(), code.end());
                    unit.symbols.push_back({ rel.symbol_name, SectionKind::Text, off, code.size(), true, false });
                    unit.relocations.push_back({ SectionKind::Text, off + rel_alloc_jmp, "grass_alloc", RelocType::Rel32, -4 });
                    unit.relocations.push_back({ SectionKind::Text, off + rel_alloc_call, "grass_alloc", RelocType::Rel32, -4 });
                    unit.relocations.push_back({ SectionKind::Text, off + rel_free_call, "grass_free", RelocType::Rel32, -4 });
                } else {
                    injected_any = false;
                }
            }
        }
        return true;
    }

    Elf64_Ehdr GrassElfWriter::create_elf64_ehdr(uint64_t entry_point,
                                                uint64_t phoff,
                                                uint64_t shoff,
                                                uint16_t phnum,
                                                uint16_t shnum,
                                                uint16_t shstrndx) {
        Elf64_Ehdr ehdr{};
        ehdr.e_ident[0] = 0x7F;
        ehdr.e_ident[1] = 'E';
        ehdr.e_ident[2] = 'L';
        ehdr.e_ident[3] = 'F';
        ehdr.e_ident[4] = ELF_CLASS_64;
        ehdr.e_ident[5] = ELF_DATA_2LSB;
        ehdr.e_ident[6] = ELF_EV_CURRENT;
        ehdr.e_ident[7] = ELF_OSABI_SYSV;
        ehdr.e_ident[8] = 0;

        ehdr.e_type = ELF_ET_EXEC;
        ehdr.e_machine = ELF_EM_X86_64;
        ehdr.e_version = ELF_EV_CURRENT;
        ehdr.e_entry = entry_point;
        ehdr.e_phoff = phoff;
        ehdr.e_shoff = shoff;
        ehdr.e_flags = 0;
        ehdr.e_ehsize = sizeof(Elf64_Ehdr);
        ehdr.e_phentsize = sizeof(Elf64_Phdr);
        ehdr.e_phnum = phnum;
        ehdr.e_shentsize = sizeof(Elf64_Shdr);
        ehdr.e_shnum = shnum;
        ehdr.e_shstrndx = shstrndx;
        return ehdr;
    }

    Elf64_Phdr GrassElfWriter::create_elf64_phdr(uint32_t type,
                                                uint32_t flags,
                                                uint64_t offset,
                                                uint64_t vaddr,
                                                uint64_t filesz,
                                                uint64_t memsz,
                                                uint64_t align) {
        Elf64_Phdr phdr{};
        phdr.p_type = type;
        phdr.p_flags = flags;
        phdr.p_offset = offset;
        phdr.p_vaddr = vaddr;
        phdr.p_paddr = vaddr;
        phdr.p_filesz = filesz;
        phdr.p_memsz = memsz;
        phdr.p_align = align;
        return phdr;
    }

    Elf64_Shdr GrassElfWriter::create_elf64_shdr(uint32_t name,
                                                uint32_t type,
                                                uint64_t flags,
                                                uint64_t addr,
                                                uint64_t offset,
                                                uint64_t size,
                                                uint32_t link,
                                                uint32_t info,
                                                uint64_t addralign,
                                                uint64_t entsize) {
        Elf64_Shdr shdr{};
        shdr.sh_name = name;
        shdr.sh_type = type;
        shdr.sh_flags = flags;
        shdr.sh_addr = addr;
        shdr.sh_offset = offset;
        shdr.sh_size = size;
        shdr.sh_link = link;
        shdr.sh_info = info;
        shdr.sh_addralign = addralign;
        shdr.sh_entsize = entsize;
        return shdr;
    }

    bool GrassElfWriter::compute_layout(const CompiledUnit& unit,
                                       const ElfWriterConfig& config,
                                       ElfLayoutInfo& out_layout,
                                       std::string* /*out_error*/) {
        out_layout.base_address = config.base_address;
        out_layout.page_size = config.page_size > 0 ? config.page_size : 0x1000;

        // Code segment starts at file offset 0 and virtual address base_address
        out_layout.code_seg_offset = 0;
        out_layout.code_seg_vaddr = out_layout.base_address;

        // .text section is placed at page_size in file and base_address + page_size in memory
        out_layout.text_offset = out_layout.page_size;
        out_layout.text_vaddr = out_layout.base_address + out_layout.text_offset;
        out_layout.text_size = unit.text.size();

        out_layout.code_seg_filesz = out_layout.text_offset + out_layout.text_size;
        out_layout.code_seg_memsz = out_layout.code_seg_filesz;

        // Data segment starts at the next page boundary
        uint64_t data_off = ((out_layout.code_seg_filesz + out_layout.page_size - 1) / out_layout.page_size) * out_layout.page_size;
        if (data_off < out_layout.text_offset + out_layout.page_size) {
            data_off = out_layout.text_offset + out_layout.page_size;
        }

        out_layout.data_seg_offset = data_off;
        out_layout.data_seg_vaddr = out_layout.base_address + data_off;

        // .rodata section
        out_layout.rodata_offset = data_off;
        out_layout.rodata_vaddr = out_layout.data_seg_vaddr;
        out_layout.rodata_size = unit.rodata.size();

        // .data section
        out_layout.data_offset = out_layout.rodata_offset + out_layout.rodata_size;
        out_layout.data_vaddr = out_layout.rodata_vaddr + out_layout.rodata_size;
        out_layout.data_size = unit.data.size();

        // .bss section
        out_layout.bss_vaddr = out_layout.data_vaddr + out_layout.data_size;
        out_layout.bss_size = unit.bss_size;

        out_layout.data_seg_filesz = out_layout.rodata_size + out_layout.data_size;
        out_layout.data_seg_memsz = out_layout.rodata_size + out_layout.data_size + out_layout.bss_size;

        // .shstrtab section offset
        out_layout.shstrtab_offset = out_layout.data_offset + out_layout.data_size;

        // Map symbols to virtual addresses
        out_layout.symbol_addresses.clear();
        for (const auto& sym : unit.symbols) {
            uint64_t addr = 0;
            switch (sym.section) {
                case SectionKind::Text:
                    addr = out_layout.text_vaddr + sym.offset;
                    break;
                case SectionKind::RoData:
                    addr = out_layout.rodata_vaddr + sym.offset;
                    break;
                case SectionKind::Data:
                    addr = out_layout.data_vaddr + sym.offset;
                    break;
                case SectionKind::Bss:
                    addr = out_layout.bss_vaddr + sym.offset;
                    break;
            }
            out_layout.symbol_addresses[sym.name] = addr;
        }

        // Determine entry point
        if (out_layout.symbol_addresses.find(config.entry_symbol) != out_layout.symbol_addresses.end()) {
            out_layout.entry_point = out_layout.symbol_addresses[config.entry_symbol];
        } else if (out_layout.symbol_addresses.find("_start") != out_layout.symbol_addresses.end()) {
            out_layout.entry_point = out_layout.symbol_addresses["_start"];
        } else if (out_layout.symbol_addresses.find("main") != out_layout.symbol_addresses.end()) {
            out_layout.entry_point = out_layout.symbol_addresses["main"];
        } else {
            out_layout.entry_point = out_layout.text_vaddr;
        }

        return true;
    }

    bool GrassElfWriter::resolve_relocations(CompiledUnit& mutable_unit,
                                            const ElfLayoutInfo& layout,
                                            std::string* out_error) {
        for (const auto& reloc : mutable_unit.relocations) {
            std::vector<uint8_t>* target_buffer = nullptr;
            uint64_t section_vaddr = 0;

            switch (reloc.section) {
                case SectionKind::Text:
                    target_buffer = &mutable_unit.text;
                    section_vaddr = layout.text_vaddr;
                    break;
                case SectionKind::Data:
                    target_buffer = &mutable_unit.data;
                    section_vaddr = layout.data_vaddr;
                    break;
                case SectionKind::RoData:
                    target_buffer = &mutable_unit.rodata;
                    section_vaddr = layout.rodata_vaddr;
                    break;
                default:
                    if (out_error) {
                        *out_error = "Unsupported relocation section kind";
                    }
                    return false;
            }

            auto sym_it = layout.symbol_addresses.find(reloc.symbol_name);
            if (sym_it == layout.symbol_addresses.end()) {
                if (out_error) {
                    *out_error = "Unresolved symbol during relocation: " + reloc.symbol_name;
                }
                return false;
            }

            uint64_t sym_vaddr = sym_it->second;
            uint64_t site_vaddr = section_vaddr + reloc.offset;

            bool is_rel32 = (reloc.type == RelocType::Rel32 ||
                             reloc.type == RelocType::Plt32 ||
                             reloc.type == RelocType::GotPcRel ||
                             static_cast<uint8_t>(reloc.type) == ELF_R_X86_64_PLT32);
            bool is_abs64 = (reloc.type == RelocType::Abs64);
            bool is_abs32 = (reloc.type == RelocType::Abs32 ||
                             static_cast<uint8_t>(reloc.type) == ELF_R_X86_64_32 ||
                             static_cast<uint8_t>(reloc.type) == 11);

            if (reloc.type == RelocType::GotPcRel && reloc.section == SectionKind::Text && reloc.offset >= 2) {
                // Relax `mov reg, [rip + sym@GOTPCREL]` (0x8B) -> `lea reg, [rip + sym]` (0x8D)
                if ((*target_buffer)[reloc.offset - 2] == 0x8B) {
                    (*target_buffer)[reloc.offset - 2] = 0x8D;
                }
            }

            if (is_rel32) {
                if (reloc.offset + 4 > target_buffer->size()) {
                    if (out_error) {
                        *out_error = "Relocation offset out of bounds for " + reloc.symbol_name;
                    }
                    return false;
                }
                int32_t in_place = 0;
                std::memcpy(&in_place, target_buffer->data() + reloc.offset, 4);
                int64_t full_addend = reloc.addend + in_place;
                int64_t diff = static_cast<int64_t>(sym_vaddr) + full_addend - static_cast<int64_t>(site_vaddr);

                if (diff < INT32_MIN || diff > INT32_MAX) {
                    if (out_error) {
                        *out_error = "Relocation overflow (PC32) for " + reloc.symbol_name;
                    }
                    return false;
                }

                int32_t patched = static_cast<int32_t>(diff);
                std::memcpy(target_buffer->data() + reloc.offset, &patched, 4);
            } else if (is_abs64) {
                if (reloc.offset + 8 > target_buffer->size()) {
                    if (out_error) {
                        *out_error = "Relocation offset out of bounds for " + reloc.symbol_name;
                    }
                    return false;
                }
                int64_t in_place = 0;
                std::memcpy(&in_place, target_buffer->data() + reloc.offset, 8);
                uint64_t patched = sym_vaddr + reloc.addend + in_place;
                std::memcpy(target_buffer->data() + reloc.offset, &patched, 8);
            } else if (is_abs32) {
                if (reloc.offset + 4 > target_buffer->size()) {
                    if (out_error) {
                        *out_error = "Relocation offset out of bounds for " + reloc.symbol_name;
                    }
                    return false;
                }
                int32_t in_place = 0;
                std::memcpy(&in_place, target_buffer->data() + reloc.offset, 4);
                uint64_t val = sym_vaddr + reloc.addend + in_place;
                uint32_t patched = static_cast<uint32_t>(val);
                std::memcpy(target_buffer->data() + reloc.offset, &patched, 4);
            } else {
                if (out_error) {
                    *out_error = "Unknown relocation type for " + reloc.symbol_name;
                }
                return false;
            }
        }
        return true;
    }

    bool GrassElfWriter::write_elf_exe(const CompiledUnit& unit,
                                      std::vector<uint8_t>& out_bytes,
                                      const ElfWriterConfig& config,
                                      ElfLayoutInfo* out_layout,
                                      std::string* out_error) {
        CompiledUnit local_unit = unit;

        if (config.auto_inject_syscalls) {
            inject_missing_syscalls(local_unit);
        }

        ElfLayoutInfo layout;
        if (!compute_layout(local_unit, config, layout, out_error)) {
            return false;
        }

        if (!resolve_relocations(local_unit, layout, out_error)) {
            return false;
        }

        // Build .shstrtab section content
        std::vector<uint8_t> shstrtab;
        shstrtab.push_back(0); // Offset 0 is empty string

        auto add_str = [&](const std::string& str) -> uint32_t {
            if (str.empty()) return 0;
            uint32_t off = static_cast<uint32_t>(shstrtab.size());
            shstrtab.insert(shstrtab.end(), str.begin(), str.end());
            shstrtab.push_back(0);
            return off;
        };

        uint32_t name_text = add_str(".text");
        uint32_t name_rodata = add_str(".rodata");
        uint32_t name_data = add_str(".data");
        uint32_t name_bss = add_str(".bss");
        uint32_t name_shstrtab = add_str(".shstrtab");

        layout.shstrtab_size = shstrtab.size();

        // Align Section Header Table to 8 bytes
        layout.shoff = ((layout.shstrtab_offset + layout.shstrtab_size + 7) / 8) * 8;
        layout.shnum = 6;
        layout.shstrndx = 5;

        uint64_t total_file_size = layout.shoff + layout.shnum * sizeof(Elf64_Shdr);
        out_bytes.assign(total_file_size, 0);

        // 1. ELF Header
        Elf64_Ehdr ehdr = create_elf64_ehdr(
            layout.entry_point,
            sizeof(Elf64_Ehdr),
            layout.shoff,
            2,
            static_cast<uint16_t>(layout.shnum),
            static_cast<uint16_t>(layout.shstrndx)
        );
        std::memcpy(out_bytes.data(), &ehdr, sizeof(Elf64_Ehdr));

        // 2. Program Headers (PT_LOAD)
        Elf64_Phdr phdr_code = create_elf64_phdr(
            ELF_PT_LOAD,
            ELF_PF_R | ELF_PF_X,
            layout.code_seg_offset,
            layout.code_seg_vaddr,
            layout.code_seg_filesz,
            layout.code_seg_memsz,
            layout.page_size
        );
        std::memcpy(out_bytes.data() + sizeof(Elf64_Ehdr), &phdr_code, sizeof(Elf64_Phdr));

        Elf64_Phdr phdr_data = create_elf64_phdr(
            ELF_PT_LOAD,
            ELF_PF_R | ELF_PF_W,
            layout.data_seg_offset,
            layout.data_seg_vaddr,
            layout.data_seg_filesz,
            layout.data_seg_memsz,
            layout.page_size
        );
        std::memcpy(out_bytes.data() + sizeof(Elf64_Ehdr) + sizeof(Elf64_Phdr), &phdr_data, sizeof(Elf64_Phdr));

        // 3. Section Data
        if (!local_unit.text.empty()) {
            std::memcpy(out_bytes.data() + layout.text_offset, local_unit.text.data(), local_unit.text.size());
        }

        if (!local_unit.rodata.empty()) {
            std::memcpy(out_bytes.data() + layout.rodata_offset, local_unit.rodata.data(), local_unit.rodata.size());
        }

        if (!local_unit.data.empty()) {
            std::memcpy(out_bytes.data() + layout.data_offset, local_unit.data.data(), local_unit.data.size());
        }

        std::memcpy(out_bytes.data() + layout.shstrtab_offset, shstrtab.data(), shstrtab.size());

        // 4. Section Headers
        std::vector<Elf64_Shdr> shdrs(layout.shnum);

        // Section 0: NULL
        shdrs[0] = create_elf64_shdr(0, ELF_SHT_NULL, 0, 0, 0, 0, 0, 0, 0, 0);

        // Section 1: .text
        shdrs[1] = create_elf64_shdr(
            name_text,
            ELF_SHT_PROGBITS,
            ELF_SHF_ALLOC | ELF_SHF_EXECINSTR,
            layout.text_vaddr,
            layout.text_offset,
            local_unit.text.size(),
            0,
            0,
            16,
            0
        );

        // Section 2: .rodata
        shdrs[2] = create_elf64_shdr(
            name_rodata,
            ELF_SHT_PROGBITS,
            ELF_SHF_ALLOC,
            layout.rodata_vaddr,
            layout.rodata_offset,
            local_unit.rodata.size(),
            0,
            0,
            8,
            0
        );

        // Section 3: .data
        shdrs[3] = create_elf64_shdr(
            name_data,
            ELF_SHT_PROGBITS,
            ELF_SHF_ALLOC | ELF_SHF_WRITE,
            layout.data_vaddr,
            layout.data_offset,
            local_unit.data.size(),
            0,
            0,
            8,
            0
        );

        // Section 4: .bss
        shdrs[4] = create_elf64_shdr(
            name_bss,
            ELF_SHT_NOBITS,
            ELF_SHF_ALLOC | ELF_SHF_WRITE,
            layout.bss_vaddr,
            layout.data_offset + local_unit.data.size(),
            local_unit.bss_size,
            0,
            0,
            8,
            0
        );

        // Section 5: .shstrtab
        shdrs[5] = create_elf64_shdr(
            name_shstrtab,
            ELF_SHT_STRTAB,
            0,
            0,
            layout.shstrtab_offset,
            layout.shstrtab_size,
            0,
            0,
            1,
            0
        );

        std::memcpy(out_bytes.data() + layout.shoff, shdrs.data(), layout.shnum * sizeof(Elf64_Shdr));

        if (out_layout != nullptr) {
            *out_layout = layout;
        }

        return true;
    }

    bool GrassElfWriter::write_elf_exe_file(const CompiledUnit& unit,
                                          const std::string& filename,
                                          const ElfWriterConfig& config,
                                          ElfLayoutInfo* out_layout,
                                          std::string* out_error) {
        std::vector<uint8_t> bytes;
        if (!write_elf_exe(unit, bytes, config, out_layout, out_error)) {
            return false;
        }

        std::ofstream out(filename, std::ios::binary);
        if (!out) {
            if (out_error) {
                *out_error = "Failed to open file for writing: " + filename;
            }
            return false;
        }

        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) {
            if (out_error) {
                *out_error = "Failed to write complete binary to: " + filename;
            }
            return false;
        }

        return true;
    }

    bool GrassElfWriter::write_elf_shared(const CompiledUnit& unit,
                                          std::vector<uint8_t>& out_bytes,
                                          const ElfWriterConfig& config,
                                          ElfLayoutInfo* out_layout,
                                          std::string* out_error) {
        CompiledUnit local_unit = unit;
        if (config.auto_inject_syscalls) {
            inject_missing_syscalls(local_unit);
        }

        // Verify all relocated symbols are locally defined
        std::unordered_set<std::string> defined_syms;
        for (const auto& s : local_unit.symbols) {
            if (!s.is_external) defined_syms.insert(s.name);
        }
        for (const auto& r : local_unit.relocations) {
            if (defined_syms.find(r.symbol_name) == defined_syms.end()) {
                if (out_error) {
                    *out_error = "Unresolved external symbol in standalone ELF64 .so: '" + r.symbol_name + "' (use --use-gcc to link against system shared libraries)";
                }
                return false;
            }
        }

        auto align_up = [](uint64_t val, uint64_t align) -> uint64_t {
            return (val + align - 1) / align * align;
        };

        // 1. Collect exported symbols for .dynsym
        std::vector<SymbolDef> exported_syms;
        for (const auto& s : local_unit.symbols) {
            if (s.is_exported && !s.is_external) {
                exported_syms.push_back(s);
            }
        }

        // Build .dynstr and SysV .hash
        std::vector<uint8_t> dynstr;
        dynstr.push_back(0);
        auto add_dynstr = [&](const std::string& str) -> uint32_t {
            if (str.empty()) return 0;
            uint32_t off = static_cast<uint32_t>(dynstr.size());
            dynstr.insert(dynstr.end(), str.begin(), str.end());
            dynstr.push_back(0);
            return off;
        };
        std::vector<uint32_t> dyn_name_offs;
        dyn_name_offs.reserve(exported_syms.size());
        for (const auto& es : exported_syms) {
            dyn_name_offs.push_back(add_dynstr(es.name));
        }

        auto elf_hash = [](const std::string& name) -> uint32_t {
            uint32_t h = 0, g = 0;
            for (unsigned char c : name) {
                h = (h << 4) + c;
                if ((g = h & 0xF0000000U) != 0) h ^= (g >> 24);
                h &= ~g;
            }
            return h;
        };

        uint32_t nchain = static_cast<uint32_t>(1 + exported_syms.size());
        uint32_t nbucket = std::max<uint32_t>(1, static_cast<uint32_t>(exported_syms.size()));
        std::vector<uint32_t> buckets(nbucket, 0);
        std::vector<uint32_t> chains(nchain, 0);
        for (size_t i = 0; i < exported_syms.size(); ++i) {
            uint32_t sym_idx = static_cast<uint32_t>(i + 1);
            uint32_t h = elf_hash(exported_syms[i].name) % nbucket;
            chains[sym_idx] = buckets[h];
            buckets[h] = sym_idx;
        }
        std::vector<uint8_t> hash_bytes;
        auto push_u32 = [](std::vector<uint8_t>& buf, uint32_t v) {
            for (int b = 0; b < 4; ++b) buf.push_back(static_cast<uint8_t>((v >> (b * 8)) & 0xFF));
        };
        push_u32(hash_bytes, nbucket);
        push_u32(hash_bytes, nchain);
        for (uint32_t b : buckets) push_u32(hash_bytes, b);
        for (uint32_t c : chains) push_u32(hash_bytes, c);

        // Count R_X86_64_RELATIVE entries for Abs64 relocations
        std::vector<RelocEntry> rel_dyn_entries;
        for (const auto& r : local_unit.relocations) {
            if (r.type == RelocType::Abs64) {
                rel_dyn_entries.push_back(r);
            }
        }
        bool has_rela_dyn = !rel_dyn_entries.empty();

        // Section indices
        // 0: NULL
        // 1: .hash
        // 2: .dynsym
        // 3: .dynstr
        // 4: .rela.dyn (optional)
        // text_idx, rodata_idx, dynamic_idx, data_idx, bss_idx, symtab_idx, strtab_idx, shstrtab_idx
        uint32_t next_idx = 4;
        uint32_t rela_dyn_idx = has_rela_dyn ? next_idx++ : 0;
        uint32_t text_idx     = next_idx++;
        uint32_t rodata_idx   = next_idx++;
        uint32_t dynamic_idx  = next_idx++;
        uint32_t data_idx     = next_idx++;
        uint32_t bss_idx      = next_idx++;
        uint32_t symtab_idx   = next_idx++;
        uint32_t strtab_idx   = next_idx++;
        uint32_t shstrtab_idx = next_idx++;
        uint32_t total_shnum  = next_idx;

        // 2. Layout RX segment (base = 0)
        uint64_t page_size = config.page_size > 0 ? config.page_size : 0x1000;
        uint64_t phdr_end = sizeof(Elf64_Ehdr) + 3 * sizeof(Elf64_Phdr);

        uint64_t hash_off = align_up(phdr_end, 4);
        uint64_t dynsym_off = align_up(hash_off + hash_bytes.size(), 8);
        uint64_t dynsym_size = nchain * sizeof(Elf64_Sym);
        uint64_t dynstr_off = dynsym_off + dynsym_size;
        uint64_t rela_dyn_off = align_up(dynstr_off + dynstr.size(), 8);
        uint64_t rela_dyn_size = rel_dyn_entries.size() * sizeof(Elf64_Rela);
        uint64_t text_off = align_up(rela_dyn_off + rela_dyn_size, 16);
        uint64_t rodata_off = align_up(text_off + local_unit.text.size(), 16);
        uint64_t rx_end = rodata_off + local_unit.rodata.size();

        // 3. Layout RW segment (page-aligned, offset == vaddr)
        uint64_t rw_start = align_up(rx_end, page_size);
        if (rw_start == 0) rw_start = page_size;

        // Number of Elf64_Dyn entries: DT_HASH, DT_STRTAB, DT_SYMTAB, DT_STRSZ, DT_SYMENT, [DT_RELA, DT_RELASZ, DT_RELAENT], DT_NULL
        uint64_t dyn_entry_count = 6 + (has_rela_dyn ? 3 : 0);
        uint64_t dynamic_off = rw_start;
        uint64_t dynamic_size = dyn_entry_count * sizeof(Elf64_Dyn);
        uint64_t data_off = align_up(dynamic_off + dynamic_size, 16);
        uint64_t bss_off = data_off + local_unit.data.size();
        uint64_t rw_filesz = bss_off - rw_start;
        uint64_t rw_memsz = rw_filesz + local_unit.bss_size;

        // 4. Populate ElfLayoutInfo for relocation resolution
        ElfLayoutInfo layout;
        layout.base_address = 0;
        layout.page_size = page_size;
        layout.code_seg_offset = 0;
        layout.code_seg_vaddr = 0;
        layout.code_seg_filesz = rx_end;
        layout.code_seg_memsz = rx_end;
        layout.text_offset = text_off;
        layout.text_vaddr = text_off;
        layout.text_size = local_unit.text.size();
        layout.rodata_offset = rodata_off;
        layout.rodata_vaddr = rodata_off;
        layout.rodata_size = local_unit.rodata.size();
        layout.data_seg_offset = rw_start;
        layout.data_seg_vaddr = rw_start;
        layout.data_seg_filesz = rw_filesz;
        layout.data_seg_memsz = rw_memsz;
        layout.data_offset = data_off;
        layout.data_vaddr = data_off;
        layout.data_size = local_unit.data.size();
        layout.bss_vaddr = bss_off;
        layout.bss_size = local_unit.bss_size;
        layout.entry_point = 0;

        for (const auto& sym : local_unit.symbols) {
            if (sym.is_external) continue;
            uint64_t addr = 0;
            if (sym.section == SectionKind::Text) addr = layout.text_vaddr + sym.offset;
            else if (sym.section == SectionKind::RoData) addr = layout.rodata_vaddr + sym.offset;
            else if (sym.section == SectionKind::Data) addr = layout.data_vaddr + sym.offset;
            else if (sym.section == SectionKind::Bss) addr = layout.bss_vaddr + sym.offset;
            layout.symbol_addresses[sym.name] = addr;
        }

        if (!resolve_relocations(local_unit, layout, out_error)) {
            return false;
        }

        // 5. Build .dynsym
        std::vector<Elf64_Sym> dynsyms(nchain);
        dynsyms[0] = Elf64_Sym{};
        auto sec_to_shndx = [&](SectionKind k) -> uint16_t {
            if (k == SectionKind::Text) return static_cast<uint16_t>(text_idx);
            if (k == SectionKind::RoData) return static_cast<uint16_t>(rodata_idx);
            if (k == SectionKind::Data) return static_cast<uint16_t>(data_idx);
            if (k == SectionKind::Bss) return static_cast<uint16_t>(bss_idx);
            return 0;
        };
        for (size_t i = 0; i < exported_syms.size(); ++i) {
            const auto& es = exported_syms[i];
            Elf64_Sym sym{};
            sym.st_name = dyn_name_offs[i];
            sym.st_info = (ELF_STB_GLOBAL << 4) | ((es.section == SectionKind::Text) ? ELF_STT_FUNC : ELF_STT_OBJECT);
            sym.st_other = ELF_STV_DEFAULT;
            sym.st_shndx = sec_to_shndx(es.section);
            sym.st_value = layout.symbol_addresses[es.name];
            sym.st_size = es.size;
            dynsyms[i + 1] = sym;
        }

        // 6. Build .rela.dyn (R_X86_64_RELATIVE)
        std::vector<Elf64_Rela> rela_dyn_buf;
        for (const auto& r : rel_dyn_entries) {
            uint64_t sec_va = (r.section == SectionKind::Text) ? layout.text_vaddr :
                              (r.section == SectionKind::RoData) ? layout.rodata_vaddr : layout.data_vaddr;
            Elf64_Rela rela{};
            rela.r_offset = sec_va + r.offset;
            rela.r_info = ELF_R_X86_64_RELATIVE;
            rela.r_addend = static_cast<int64_t>(layout.symbol_addresses[r.symbol_name] + r.addend);
            rela_dyn_buf.push_back(rela);
        }

        // 7. Build .dynamic
        std::vector<Elf64_Dyn> dyn_entries;
        dyn_entries.push_back({ 4, hash_off });          // DT_HASH
        dyn_entries.push_back({ 5, dynstr_off });        // DT_STRTAB
        dyn_entries.push_back({ 6, dynsym_off });        // DT_SYMTAB
        dyn_entries.push_back({ 10, dynstr.size() });    // DT_STRSZ
        dyn_entries.push_back({ 11, sizeof(Elf64_Sym) }); // DT_SYMENT
        if (has_rela_dyn) {
            dyn_entries.push_back({ 7, rela_dyn_off });                 // DT_RELA
            dyn_entries.push_back({ 8, rela_dyn_size });                // DT_RELASZ
            dyn_entries.push_back({ 9, sizeof(Elf64_Rela) });           // DT_RELAENT
        }
        dyn_entries.push_back({ 0, 0 });                 // DT_NULL

        // 8. Build .symtab and .strtab (for debugging / nm / objdump)
        std::vector<uint8_t> strtab;
        strtab.push_back(0);
        auto add_strtab = [&](const std::string& str) -> uint32_t {
            if (str.empty()) return 0;
            uint32_t off = static_cast<uint32_t>(strtab.size());
            strtab.insert(strtab.end(), str.begin(), str.end());
            strtab.push_back(0);
            return off;
        };
        std::vector<Elf64_Sym> local_syms;
        std::vector<Elf64_Sym> global_syms;
        local_syms.push_back(Elf64_Sym{});
        for (const auto& s : local_unit.symbols) {
            if (s.is_external) continue;
            Elf64_Sym sym{};
            sym.st_name = add_strtab(s.name);
            uint8_t bind = !s.is_global ? ELF_STB_LOCAL : (s.is_weak ? ELF_STB_WEAK : ELF_STB_GLOBAL);
            sym.st_info = (bind << 4) | ((s.section == SectionKind::Text) ? ELF_STT_FUNC : ELF_STT_OBJECT);
            sym.st_other = s.is_hidden ? ELF_STV_HIDDEN : ELF_STV_DEFAULT;
            sym.st_shndx = sec_to_shndx(s.section);
            sym.st_value = layout.symbol_addresses[s.name];
            sym.st_size = s.size;
            if (s.is_global) global_syms.push_back(sym);
            else local_syms.push_back(sym);
        }
        uint32_t symtab_first_global = static_cast<uint32_t>(local_syms.size());
        std::vector<Elf64_Sym> all_syms = local_syms;
        all_syms.insert(all_syms.end(), global_syms.begin(), global_syms.end());

        // 9. Build .shstrtab
        std::vector<uint8_t> shstrtab;
        shstrtab.push_back(0);
        auto add_shstr = [&](const std::string& str) -> uint32_t {
            if (str.empty()) return 0;
            uint32_t off = static_cast<uint32_t>(shstrtab.size());
            shstrtab.insert(shstrtab.end(), str.begin(), str.end());
            shstrtab.push_back(0);
            return off;
        };
        uint32_t n_hash     = add_shstr(".hash");
        uint32_t n_dynsym   = add_shstr(".dynsym");
        uint32_t n_dynstr   = add_shstr(".dynstr");
        uint32_t n_reladyn  = has_rela_dyn ? add_shstr(".rela.dyn") : 0;
        uint32_t n_text     = add_shstr(".text");
        uint32_t n_rodata   = add_shstr(".rodata");
        uint32_t n_dynamic  = add_shstr(".dynamic");
        uint32_t n_data     = add_shstr(".data");
        uint32_t n_bss      = add_shstr(".bss");
        uint32_t n_symtab   = add_shstr(".symtab");
        uint32_t n_strtab   = add_shstr(".strtab");
        uint32_t n_shstrtab = add_shstr(".shstrtab");

        uint64_t symtab_off = align_up(bss_off, 8);
        uint64_t symtab_size = all_syms.size() * sizeof(Elf64_Sym);
        uint64_t strtab_off = symtab_off + symtab_size;
        uint64_t shstrtab_off = strtab_off + strtab.size();
        uint64_t shoff = align_up(shstrtab_off + shstrtab.size(), 8);
        uint64_t total_size = shoff + total_shnum * sizeof(Elf64_Shdr);

        out_bytes.assign(total_size, 0);

        // 10. Write ELF64 Header (ET_DYN)
        Elf64_Ehdr ehdr = create_elf64_ehdr(0, sizeof(Elf64_Ehdr), shoff, 3,
                                            static_cast<uint16_t>(total_shnum),
                                            static_cast<uint16_t>(shstrtab_idx));
        ehdr.e_type = ELF_ET_DYN;
        std::memcpy(out_bytes.data(), &ehdr, sizeof(Elf64_Ehdr));

        // 11. Write Program Headers
        Elf64_Phdr ph_rx = create_elf64_phdr(ELF_PT_LOAD, ELF_PF_R | ELF_PF_X, 0, 0, rx_end, rx_end, page_size);
        Elf64_Phdr ph_rw = create_elf64_phdr(ELF_PT_LOAD, ELF_PF_R | ELF_PF_W, rw_start, rw_start, rw_filesz, rw_memsz, page_size);
        Elf64_Phdr ph_dyn = create_elf64_phdr(ELF_PT_DYNAMIC, ELF_PF_R | ELF_PF_W, dynamic_off, dynamic_off, dynamic_size, dynamic_size, 8);
        std::memcpy(out_bytes.data() + sizeof(Elf64_Ehdr), &ph_rx, sizeof(Elf64_Phdr));
        std::memcpy(out_bytes.data() + sizeof(Elf64_Ehdr) + sizeof(Elf64_Phdr), &ph_rw, sizeof(Elf64_Phdr));
        std::memcpy(out_bytes.data() + sizeof(Elf64_Ehdr) + 2 * sizeof(Elf64_Phdr), &ph_dyn, sizeof(Elf64_Phdr));

        // 12. Write Section Contents
        if (!hash_bytes.empty()) std::memcpy(out_bytes.data() + hash_off, hash_bytes.data(), hash_bytes.size());
        if (!dynsyms.empty()) std::memcpy(out_bytes.data() + dynsym_off, dynsyms.data(), dynsym_size);
        if (!dynstr.empty()) std::memcpy(out_bytes.data() + dynstr_off, dynstr.data(), dynstr.size());
        if (has_rela_dyn && !rela_dyn_buf.empty()) std::memcpy(out_bytes.data() + rela_dyn_off, rela_dyn_buf.data(), rela_dyn_size);
        if (!local_unit.text.empty()) std::memcpy(out_bytes.data() + text_off, local_unit.text.data(), local_unit.text.size());
        if (!local_unit.rodata.empty()) std::memcpy(out_bytes.data() + rodata_off, local_unit.rodata.data(), local_unit.rodata.size());
        if (!dyn_entries.empty()) std::memcpy(out_bytes.data() + dynamic_off, dyn_entries.data(), dynamic_size);
        if (!local_unit.data.empty()) std::memcpy(out_bytes.data() + data_off, local_unit.data.data(), local_unit.data.size());
        if (!all_syms.empty()) std::memcpy(out_bytes.data() + symtab_off, all_syms.data(), symtab_size);
        if (!strtab.empty()) std::memcpy(out_bytes.data() + strtab_off, strtab.data(), strtab.size());
        if (!shstrtab.empty()) std::memcpy(out_bytes.data() + shstrtab_off, shstrtab.data(), shstrtab.size());

        // 13. Write Section Headers
        std::vector<Elf64_Shdr> shdrs(total_shnum);
        shdrs[0] = create_elf64_shdr(0, ELF_SHT_NULL, 0, 0, 0, 0, 0, 0, 0, 0);
        shdrs[1] = create_elf64_shdr(n_hash, ELF_SHT_HASH, ELF_SHF_ALLOC, hash_off, hash_off, hash_bytes.size(), 2, 0, 4, 4);
        shdrs[2] = create_elf64_shdr(n_dynsym, ELF_SHT_DYNSYM, ELF_SHF_ALLOC, dynsym_off, dynsym_off, dynsym_size, 3, 1, 8, sizeof(Elf64_Sym));
        shdrs[3] = create_elf64_shdr(n_dynstr, ELF_SHT_STRTAB, ELF_SHF_ALLOC, dynstr_off, dynstr_off, dynstr.size(), 0, 0, 1, 0);
        if (has_rela_dyn) {
            shdrs[rela_dyn_idx] = create_elf64_shdr(n_reladyn, ELF_SHT_RELA, ELF_SHF_ALLOC, rela_dyn_off, rela_dyn_off, rela_dyn_size, 2, 0, 8, sizeof(Elf64_Rela));
        }
        shdrs[text_idx]     = create_elf64_shdr(n_text, ELF_SHT_PROGBITS, ELF_SHF_ALLOC | ELF_SHF_EXECINSTR, text_off, text_off, local_unit.text.size(), 0, 0, 16, 0);
        shdrs[rodata_idx]   = create_elf64_shdr(n_rodata, ELF_SHT_PROGBITS, ELF_SHF_ALLOC, rodata_off, rodata_off, local_unit.rodata.size(), 0, 0, 16, 0);
        shdrs[dynamic_idx]  = create_elf64_shdr(n_dynamic, ELF_SHT_DYNAMIC, ELF_SHF_ALLOC | ELF_SHF_WRITE, dynamic_off, dynamic_off, dynamic_size, 3, 0, 8, sizeof(Elf64_Dyn));
        shdrs[data_idx]     = create_elf64_shdr(n_data, ELF_SHT_PROGBITS, ELF_SHF_ALLOC | ELF_SHF_WRITE, data_off, data_off, local_unit.data.size(), 0, 0, 16, 0);
        shdrs[bss_idx]      = create_elf64_shdr(n_bss, ELF_SHT_NOBITS, ELF_SHF_ALLOC | ELF_SHF_WRITE, bss_off, bss_off, local_unit.bss_size, 0, 0, 16, 0);
        shdrs[symtab_idx]   = create_elf64_shdr(n_symtab, ELF_SHT_SYMTAB, 0, 0, symtab_off, symtab_size, strtab_idx, symtab_first_global, 8, sizeof(Elf64_Sym));
        shdrs[strtab_idx]   = create_elf64_shdr(n_strtab, ELF_SHT_STRTAB, 0, 0, strtab_off, strtab.size(), 0, 0, 1, 0);
        shdrs[shstrtab_idx] = create_elf64_shdr(n_shstrtab, ELF_SHT_STRTAB, 0, 0, shstrtab_off, shstrtab.size(), 0, 0, 1, 0);

        std::memcpy(out_bytes.data() + shoff, shdrs.data(), total_shnum * sizeof(Elf64_Shdr));

        layout.shoff = shoff;
        layout.shnum = total_shnum;
        layout.shstrndx = shstrtab_idx;
        if (out_layout != nullptr) *out_layout = layout;
        return true;
    }

    bool GrassElfWriter::write_elf_shared_file(const CompiledUnit& unit,
                                               const std::string& filename,
                                               const ElfWriterConfig& config,
                                               ElfLayoutInfo* out_layout,
                                               std::string* out_error) {
        std::vector<uint8_t> bytes;
        if (!write_elf_shared(unit, bytes, config, out_layout, out_error)) {
            return false;
        }
        std::ofstream out(filename, std::ios::binary);
        if (!out) {
            if (out_error) *out_error = "Failed to open file for writing: " + filename;
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) {
            if (out_error) *out_error = "Failed to write complete shared object to: " + filename;
            return false;
        }
        return true;
    }

} // namespace grass::backend
