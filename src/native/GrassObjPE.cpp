#include "native/GrassObjWriter.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace grass::backend {

    std::vector<WinLibraryImport> GrassObjWriter::get_default_windows_imports() {
        return {
            {
                "KERNEL32.dll",
                {
                    "ExitProcess", "GetStdHandle", "WriteFile", "ReadFile",
                    "HeapAlloc", "HeapFree", "GetProcessHeap",
                    "QueryPerformanceCounter", "QueryPerformanceFrequency",
                    "Sleep", "LoadLibraryA", "GetProcAddress",
                    "GetLocalTime", "VirtualAlloc", "VirtualFree",
                    "GetLastError", "CreateFileA", "CloseHandle"
                }
            },
            {
                "USER32.dll",
                {
                    "MessageBoxA"
                }
            },
            {
                "WS2_32.dll",
                {
                    "WSAStartup", "WSACleanup", "socket", "connect", "send", "recv", "closesocket"
                }
            }
        };
    }

    bool GrassObjWriter::generate_import_table(const std::vector<WinLibraryImport>& imports,
                                              uint32_t idata_rva,
                                              BinaryBuffer& out_idata,
                                              std::unordered_map<std::string, uint32_t>& out_iat_offsets,
                                              std::string* out_error,
                                              uint32_t* out_iat_rva,
                                              uint32_t* out_iat_size) {
        (void)out_error;
        if (imports.empty()) {
            out_idata.clear();
            out_iat_offsets.clear();
            if (out_iat_rva) *out_iat_rva = 0;
            if (out_iat_size) *out_iat_size = 0;
            return true;
        }

        out_idata.clear();
        out_iat_offsets.clear();

        size_t num_dlls = imports.size();
        size_t dir_table_size = (num_dlls + 1) * 20;
        size_t current_offset = dir_table_size;

        std::vector<size_t> ilt_offsets(num_dlls);
        for (size_t i = 0; i < num_dlls; ++i) {
            ilt_offsets[i] = current_offset;
            current_offset += (imports[i].symbols.size() + 1) * 8;
        }

        std::vector<size_t> iat_offsets(num_dlls);
        for (size_t i = 0; i < num_dlls; ++i) {
            iat_offsets[i] = current_offset;
            current_offset += (imports[i].symbols.size() + 1) * 8;
        }

        size_t iat_start_off = iat_offsets.empty() ? 0 : iat_offsets[0];
        size_t iat_total_bytes = current_offset - iat_start_off;

        std::vector<size_t> name_offsets(num_dlls);
        for (size_t i = 0; i < num_dlls; ++i) {
            name_offsets[i] = current_offset;
            current_offset += imports[i].dll_name.size() + 1;
        }

        if (current_offset % 2 != 0) current_offset++;

        std::vector<std::vector<size_t>> hint_name_offsets(num_dlls);
        for (size_t i = 0; i < num_dlls; ++i) {
            hint_name_offsets[i].resize(imports[i].symbols.size());
            for (size_t s = 0; s < imports[i].symbols.size(); ++s) {
                hint_name_offsets[i][s] = current_offset;
                current_offset += 2 + imports[i].symbols[s].size() + 1;
                if (current_offset % 2 != 0) current_offset++;
            }
        }

        for (size_t i = 0; i < num_dlls; ++i) {
            uint32_t ilt_rva = static_cast<uint32_t>(idata_rva + ilt_offsets[i]);
            uint32_t name_rva = static_cast<uint32_t>(idata_rva + name_offsets[i]);
            uint32_t iat_rva = static_cast<uint32_t>(idata_rva + iat_offsets[i]);

            out_idata.emit_u32(ilt_rva);
            out_idata.emit_u32(0);
            out_idata.emit_u32(0);
            out_idata.emit_u32(name_rva);
            out_idata.emit_u32(iat_rva);
        }
        out_idata.emit_zeros(20);

        for (size_t i = 0; i < num_dlls; ++i) {
            for (size_t s = 0; s < imports[i].symbols.size(); ++s) {
                uint64_t hint_name_rva = idata_rva + hint_name_offsets[i][s];
                out_idata.emit_u64(hint_name_rva);
            }
            out_idata.emit_u64(0);
        }

        for (size_t i = 0; i < num_dlls; ++i) {
            for (size_t s = 0; s < imports[i].symbols.size(); ++s) {
                size_t entry_offset = out_idata.size();
                out_iat_offsets[imports[i].symbols[s]] = static_cast<uint32_t>(idata_rva + entry_offset);
                out_iat_offsets["__imp_" + imports[i].symbols[s]] = static_cast<uint32_t>(idata_rva + entry_offset);
                uint64_t hint_name_rva = idata_rva + hint_name_offsets[i][s];
                out_idata.emit_u64(hint_name_rva);
            }
            out_idata.emit_u64(0);
        }

        for (size_t i = 0; i < num_dlls; ++i) {
            out_idata.emit_cstring(imports[i].dll_name);
        }

        for (size_t i = 0; i < num_dlls; ++i) {
            for (size_t s = 0; s < imports[i].symbols.size(); ++s) {
                if (out_idata.size() % 2 != 0) out_idata.emit_u8(0);
                out_idata.emit_u16(static_cast<uint16_t>(s));
                out_idata.emit_cstring(imports[i].symbols[s]);
            }
        }

        if (out_iat_rva) *out_iat_rva = static_cast<uint32_t>(idata_rva + iat_start_off);
        if (out_iat_size) *out_iat_size = static_cast<uint32_t>(iat_total_bytes);

        return true;
    }

    std::string GrassObjWriter::detect_dll_for_symbol(const std::string& raw_name) {
        std::string s = raw_name;
        if (s.rfind("__imp_", 0) == 0) {
            s = s.substr(6);
        }

        static const std::unordered_set<std::string> k32_syms = {
            "ExitProcess", "GetStdHandle", "WriteFile", "ReadFile",
            "HeapAlloc", "HeapFree", "GetProcessHeap", "HeapReAlloc",
            "QueryPerformanceCounter", "QueryPerformanceFrequency",
            "GetTickCount64", "Sleep", "LoadLibraryA", "GetProcAddress",
            "FreeLibrary", "GetLocalTime", "GetSystemTime",
            "VirtualAlloc", "VirtualFree",
            "GetLastError", "SetLastError", "CreateFileA", "CloseHandle",
            "GetCommandLineA", "GetModuleHandleA", "RtlZeroMemory",
            "GetEnvironmentVariableA", "SetEnvironmentVariableA",
            "GetComputerNameA", "CreateProcessA", "WinExec",
            "CreateDirectoryA", "GetFileAttributesA", "CopyFileA",
            "CreateThread", "WaitForSingleObject", "CreateMutexA", "ReleaseMutex",
            "TlsAlloc", "TlsGetValue", "TlsSetValue", "TlsFree",
            "GetProcessAffinityMask", "SetProcessAffinityMask",
            "AddVectoredExceptionHandler", "RemoveVectoredExceptionHandler",
            "RtlCaptureContext", "RtlLookupFunctionEntry", "RtlVirtualUnwind",
            "RaiseException", "lstrlenA", "lstrlenW", "lstrcpyA", "lstrcatA",
            "lstrcmpA", "lstrcmpiA", "FormatMessageA",
            "GetFileSizeEx", "DeleteFileA", "SetConsoleTextAttribute"
        };
        if (k32_syms.find(s) != k32_syms.end()) return "KERNEL32.dll";

        static const std::unordered_set<std::string> u32_syms = {
            "MessageBoxA", "MessageBoxW", "GetDesktopWindow", "GetSystemMetrics",
            "OpenClipboard", "CloseClipboard", "GetClipboardData", "SetClipboardData",
            "EmptyClipboard", "GetAsyncKeyState"
        };
        if (u32_syms.find(s) != u32_syms.end()) return "USER32.dll";

        static const std::unordered_set<std::string> ws2_syms = {
            "WSAStartup", "WSACleanup", "socket", "connect", "send", "recv", "closesocket",
            "bind", "listen", "accept", "htons", "ntohs", "inet_addr", "gethostbyname",
            "WSAGetLastError"
        };
        if (ws2_syms.find(s) != ws2_syms.end()) return "WS2_32.dll";

        static const std::unordered_set<std::string> advapi_syms = {
            "GetUserNameA", "RegOpenKeyExA", "RegCloseKey", "RegQueryValueExA"
        };
        if (advapi_syms.find(s) != advapi_syms.end()) return "ADVAPI32.dll";

        static const std::unordered_set<std::string> crt_syms = {
            "printf", "puts", "putchar", "scanf", "sscanf", "getchar",
            "vprintf", "vfprintf", "vsprintf", "vsnprintf",
            "fopen", "fclose", "fread", "fwrite", "fgets", "fgetc", "fputc",
            "fseek", "ftell", "rewind", "fflush", "feof", "ferror", "perror", "strerror",
            "remove", "rename", "tmpfile",
            "malloc", "free", "calloc", "realloc",
            "exit", "_exit", "abort", "atexit", "system", "getenv",
            "memset", "memcpy", "memmove", "memcmp", "memchr",
            "strlen", "strcmp", "strncmp", "strcpy", "strncpy", "strcat", "strncat",
            "strchr", "strrchr", "strstr", "strpbrk", "strspn", "strcspn", "strtok",
            "strdup", "_strdup", "_stricmp", "_strnicmp",
            "sprintf", "snprintf", "fprintf", "fputs",
            "sin", "cos", "tan", "asin", "acos", "atan", "atan2",
            "sinh", "cosh", "tanh", "exp", "log", "log10", "sqrt", "pow",
            "floor", "ceil", "fabs", "fmod", "round", "trunc",
            "abs", "labs", "llabs", "atoi", "atof", "atol", "atoll",
            "strtol", "strtoul", "strtod", "strtof", "strtoll", "strtoull",
            "qsort", "bsearch", "rand", "srand", "time", "clock", "difftime",
            "isalnum", "isalpha", "iscntrl", "isdigit", "isgraph", "islower",
            "isprint", "ispunct", "isspace", "isupper", "isxdigit", "tolower", "toupper",
            "_getch", "_getche", "_kbhit"
        };
        if (crt_syms.find(s) != crt_syms.end()) return "msvcrt.dll";

        static const std::unordered_set<std::string> vm_dll_syms = {
            "create_canvas", "fill_color", "draw_rectangle", "draw_circle", "draw_line", "save_image",
            "audio_init", "synth_play", "synth", "tone", "beep", "sound_play", "sound_stop", "sound_pause",
            "sound_resume", "sound_volume", "sound_is_playing", "bind_synth", "bind_sound", "attach_sound",
            "pc_name", "user_name", "screen_w", "screen_h", "cpu_cores", "ram_total_mb", "ram_free_mb",
            "ram_used_mb", "uptime_sec", "clip_set", "clip_get", "get_env",
            "find", "kill", "mem", "list",
            "telegram_init", "send_message", "send_photo", "send_document",
            "local_ip", "resolve_ip", "ping", "net_status", "net_set_agent", "API", "create_serv",
            "net_connect_host", "net_accept_srv", "net_close_srv", "download",
            "fat_status", "ticks", "threads", "grass_sleep_sec", "clear", "cls", "clear_all", "cls_all",
            "not_clear", "not_clear_on", "not_clear_off",
            "color", "grass_bm_color_int", "grass_bm_color_str",
            "read_key", "draw_box", "menu", "progress_bar",
            "mouse_init", "mouse_x", "mouse_y", "mouse_btn", "mouse_down", "mouse_down_str",
            "mouse_poll", "mouse_cursor",
            "get_date", "get_time_str", "memory_usit", "memory_free", "memory_clean",
            "fs_mkdir", "fs_is_dir", "fs_size", "fs_copy", "fs_list", "fs_read", "fs_write", "fs_exists", "fs_remove",
            "inw", "inl", "ind", "outw", "outl", "outd", "inb", "outb", "io_wait",
            "alloc_page", "free_page", "mb_fb_addr", "mb_fb_width", "mb_fb_height", "mb_fb_pitch", "mb_fb_bpp", "mb_mem_kb",
            "cpuid", "lgdt", "lidt", "ltr", "nop", "pause", "rdtsc", "invlpg",
            "memory_barrier", "read_barrier", "write_barrier",
            "surface", "auto_size_display", "set_text", "get_text", "set_val", "set_val_num", "get_val",
            "set_color", "set_bg", "set_pos", "set_size",
            "set_glass", "set_glass_style", "set_glass_blur", "set_glass_tint", "set_glass_border", "set_glass_highlight",
            "set_glass_noise", "set_glass_luminosity",
            "set_glass_refraction", "set_glass_dispersion", "set_glass_specular",
            "set_glass_flute", "invalidate_mica_cache",
            "set_visible", "is_checked", "add_item", "clear_list",
            "get_selected", "switch_tab", "fullscreen", "web_start", "web_compile",
            "vdpp_info", "load_font", "blur", "blur_passes", "blur_noise", "blur_vibrancy", "blur_tint",
            "backdrop_blur", "border_radius_app",
            "obj_pos", "obj_rot", "obj_scale", "obj_color", "obj_visible",
            "cam_pos", "cam_look", "cam_fov", "light_pos", "light_color", "raycast_hit",
            "grass_native_thread_spawn", "grass_native_thread_id",
            "grass_float_to_str", "grass_to_upper", "grass_to_lower", "grass_trim",
            "grass_strlen", "grass_str_eq", "grass_substr", "grass_str_contains", "grass_str_replace",
            "grass_str_to_double"
        };
        if (s.rfind("g2d_", 0) == 0 || s.rfind("gfx_", 0) == 0 ||
            s.rfind("g3d_", 0) == 0 || s.rfind("phys_", 0) == 0 ||
            s.rfind("v3_", 0) == 0 || s.rfind("m4_", 0) == 0 ||
            s.rfind("hw_", 0) == 0 || s.rfind("json_", 0) == 0 ||
            s.rfind("proc_", 0) == 0 || s.rfind("tg_", 0) == 0 ||
            s.rfind("lang_", 0) == 0 || s.rfind("gui_", 0) == 0 ||
            s.rfind("mmio_", 0) == 0 || s.rfind("grass_display_", 0) == 0 ||
            vm_dll_syms.find(s) != vm_dll_syms.end()) {
            return "grassvm.dll";
        }

        return "KERNEL32.dll";
    }



    static const uint8_t s_pe_dos_stub[64] = {
        0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21, 0x54, 0x68,
        0x69, 0x73, 0x20, 0x70, 0x72, 0x6F, 0x67, 0x72, 0x61, 0x6D, 0x20, 0x63, 0x61, 0x6E, 0x6E, 0x6F,
        0x74, 0x20, 0x62, 0x65, 0x20, 0x72, 0x75, 0x6E, 0x20, 0x69, 0x6E, 0x20, 0x44, 0x4F, 0x53, 0x20,
        0x6D, 0x6F, 0x64, 0x65, 0x2E, 0x0D, 0x0D, 0x0A, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };

    static bool write_pe_image_impl(const CompiledUnit& unit,
                                    const std::vector<WinLibraryImport>& custom_imports,
                                    BinaryBuffer& out,
                                    std::string* out_error,
                                    const std::string& entry_point_name,
                                    bool is_dll,
                                    const std::string& dll_name) {
        CompiledUnit local_unit = unit;
        GrassObjWriter::inject_missing_win64_runtime(local_unit, is_dll);

        if (!GrassObjWriter::validate_compiled_unit(local_unit, out_error)) {
            return false;
        }
        if (local_unit.arch != TargetArch::X86_64) {
            if (out_error) *out_error = "PE32+ writer only supports X86_64 architecture";
            return false;
        }
        if (local_unit.text.empty()) {
            if (out_error) *out_error = "Cannot generate PE image with empty .text section";
            return false;
        }

        // 1. Locate entry point offset in .text
        uint32_t entry_offset = 0;
        bool entry_found = false;
        if (is_dll) {
            std::string dll_entry = entry_point_name.empty() ? "DllMain" : entry_point_name;
            for (const auto& s : local_unit.symbols) {
                if (!s.is_external && s.section == SectionKind::Text && s.name == dll_entry) {
                    entry_offset = static_cast<uint32_t>(s.offset);
                    entry_found = true;
                    break;
                }
            }
        } else {
            std::string target_entry = entry_point_name;
            if (target_entry.empty() || target_entry == "main") {
                for (const auto& s : local_unit.symbols) {
                    if (!s.is_external && s.section == SectionKind::Text && s.name == "_start") {
                        target_entry = "_start";
                        break;
                    }
                }
            }
            if (!target_entry.empty()) {
                for (const auto& s : local_unit.symbols) {
                    if (!s.is_external && s.section == SectionKind::Text && s.name == target_entry) {
                        entry_offset = static_cast<uint32_t>(s.offset);
                        entry_found = true;
                        break;
                    }
                }
            }
            if (!entry_found) {
                const char* candidates[] = {"_start", "main", "start", "WinMain"};
                for (const char* cand : candidates) {
                    for (const auto& s : local_unit.symbols) {
                        if (!s.is_external && s.section == SectionKind::Text && s.name == cand) {
                            entry_offset = static_cast<uint32_t>(s.offset);
                            entry_found = true;
                            break;
                        }
                    }
                    if (entry_found) break;
                }
            }
            if (!entry_found) {
                for (const auto& s : local_unit.symbols) {
                    if (!s.is_external && s.section == SectionKind::Text) {
                        entry_offset = static_cast<uint32_t>(s.offset);
                        entry_found = true;
                        break;
                    }
                }
            }
        }

        std::unordered_set<std::string> internal_syms;
        for (const auto& s : local_unit.symbols) {
            if (!s.is_external) internal_syms.insert(s.name);
        }

        // 2. Determine import libraries and symbols
        std::vector<WinLibraryImport> final_imports;
        if (!custom_imports.empty()) {
            final_imports = custom_imports;
        } else {
            std::unordered_set<std::string> needed_externals;
            for (const auto& r : local_unit.relocations) {
                if (internal_syms.find(r.symbol_name) == internal_syms.end()) {
                    std::string n = r.symbol_name;
                    if (n.rfind("__imp_", 0) == 0) n = n.substr(6);
                    if (internal_syms.find(n) == internal_syms.end()) {
                        needed_externals.insert(n);
                    }
                }
            }
            if (needed_externals.empty() && !is_dll) {
                needed_externals.insert("ExitProcess");
            }

            std::unordered_map<std::string, std::vector<std::string>> groups;
            std::vector<std::string> dlls;
            for (const auto& sym : needed_externals) {
                std::string dll = GrassObjWriter::detect_dll_for_symbol(sym);
                if (groups.find(dll) == groups.end()) {
                    dlls.push_back(dll);
                }
                groups[dll].push_back(sym);
            }
            std::sort(dlls.begin(), dlls.end(), [](const std::string& a, const std::string& b) {
                auto prio = [](const std::string& s) {
                    if (s == "KERNEL32.dll") return 0;
                    if (s == "USER32.dll") return 1;
                    if (s == "WS2_32.dll") return 2;
                    if (s == "ADVAPI32.dll") return 3;
                    if (s == "msvcrt.dll") return 4;
                    return 5;
                };
                int pa = prio(a), pb = prio(b);
                if (pa != pb) return pa < pb;
                return a < b;
            });
            for (const auto& dll : dlls) {
                WinLibraryImport imp;
                imp.dll_name = dll;
                imp.symbols = groups[dll];
                std::sort(imp.symbols.begin(), imp.symbols.end());
                final_imports.push_back(std::move(imp));
            }
        }

        // 3. Prepare section buffers
        std::vector<uint8_t> text_data = local_unit.text;
        std::unordered_map<std::string, uint32_t> thunk_offsets;
        for (const auto& imp : final_imports) {
            for (const auto& sym : imp.symbols) {
                uint32_t thunk_start = static_cast<uint32_t>(text_data.size());
                thunk_offsets[sym] = thunk_start;
                thunk_offsets["__imp_" + sym] = thunk_start;
                // Emit: FF 25 00 00 00 00 (jmp qword ptr [rip + disp32])
                text_data.push_back(0xFF);
                text_data.push_back(0x25);
                text_data.push_back(0x00);
                text_data.push_back(0x00);
                text_data.push_back(0x00);
                text_data.push_back(0x00);
            }
        }

        const uint64_t image_base = is_dll ? 0x180000000ULL : PE_DEFAULT_IMAGE_BASE;
        const uint32_t sec_align = PE_DEFAULT_SECTION_ALIGNMENT;
        const uint32_t file_align = PE_DEFAULT_FILE_ALIGNMENT;

        auto align_up = [](uint64_t val, uint64_t align) -> uint64_t {
            return (val + align - 1) / align * align;
        };

        bool has_base_relocs = false;
        if (is_dll) {
            for (const auto& r : local_unit.relocations) {
                if (r.type == RelocType::Abs64 || r.type == RelocType::Abs32) {
                    has_base_relocs = true;
                    break;
                }
            }
        }

        uint16_t num_sections = has_base_relocs ? 4 : 3;
        uint32_t raw_hdr_size = sizeof(PE_DosHeader) + sizeof(s_pe_dos_stub) + 4 +
                                sizeof(COFF_FileHeader) + sizeof(PE32Plus_OptionalHeader) +
                                num_sections * sizeof(COFF_SectionHeader);
        uint32_t size_of_headers = static_cast<uint32_t>(align_up(raw_hdr_size, file_align));

        // Layout RVAs and file offsets
        uint32_t text_rva = 0x1000;
        uint32_t text_file_offset = size_of_headers;
        uint32_t text_vsize = static_cast<uint32_t>(text_data.size());
        uint32_t text_raw_size = static_cast<uint32_t>(align_up(text_vsize, file_align));

        uint32_t rdata_rva = static_cast<uint32_t>(align_up(text_rva + text_vsize, sec_align));
        uint32_t rdata_file_offset = text_file_offset + text_raw_size;

        std::vector<uint8_t> rdata_data = local_unit.rodata;
        uint32_t idata_rva = 0;
        uint32_t iat_rva = 0;
        uint32_t iat_size = 0;
        if (!final_imports.empty()) {
            size_t idata_offset_in_rdata = align_up(rdata_data.size(), 16);
            idata_rva = static_cast<uint32_t>(rdata_rva + idata_offset_in_rdata);

            BinaryBuffer idata_buf;
            std::unordered_map<std::string, uint32_t> iat_offsets_tmp;
            if (!GrassObjWriter::generate_import_table(final_imports, idata_rva, idata_buf, iat_offsets_tmp, out_error, &iat_rva, &iat_size)) {
                return false;
            }
            if (idata_offset_in_rdata > rdata_data.size()) {
                rdata_data.resize(idata_offset_in_rdata, 0);
            }
            rdata_data.insert(rdata_data.end(), idata_buf.data(), idata_buf.data() + idata_buf.size());
        }

        // Collect exported symbols for DLL
        std::vector<SymbolDef> exported_syms;
        if (is_dll) {
            for (const auto& s : local_unit.symbols) {
                if (s.is_exported && !s.is_external) {
                    exported_syms.push_back(s);
                }
            }
            std::sort(exported_syms.begin(), exported_syms.end(), [](const SymbolDef& a, const SymbolDef& b) {
                return a.name < b.name;
            });
        }

        std::string mod_dll_name = dll_name;
        {
            size_t slash = mod_dll_name.find_last_of("/\\");
            if (slash != std::string::npos) mod_dll_name = mod_dll_name.substr(slash + 1);
            if (mod_dll_name.empty()) mod_dll_name = "library.dll";
        }

        uint32_t edata_rva = 0;
        uint32_t edata_size = 0;
        size_t edata_offset_in_rdata = 0;
        std::vector<uint32_t> sym_name_offs;
        uint32_t dll_name_off_in_edata = 0;
        uint32_t n_exports = static_cast<uint32_t>(exported_syms.size());
        if (is_dll && n_exports > 0) {
            edata_offset_in_rdata = align_up(rdata_data.size(), 16);
            edata_rva = static_cast<uint32_t>(rdata_rva + edata_offset_in_rdata);
            uint32_t cur_off = 40 + n_exports * 4 + n_exports * 4 + n_exports * 2;
            dll_name_off_in_edata = cur_off;
            cur_off += static_cast<uint32_t>(mod_dll_name.size() + 1);
            sym_name_offs.resize(n_exports);
            for (uint32_t i = 0; i < n_exports; ++i) {
                sym_name_offs[i] = cur_off;
                cur_off += static_cast<uint32_t>(exported_syms[i].name.size() + 1);
            }
            edata_size = cur_off;
            if (edata_offset_in_rdata > rdata_data.size()) {
                rdata_data.resize(edata_offset_in_rdata, 0);
            }
            rdata_data.resize(edata_offset_in_rdata + edata_size, 0);
        }

        // Recompute IAT offsets map cleanly if imports exist
        std::unordered_map<std::string, uint32_t> iat_offsets;
        if (!final_imports.empty()) {
            BinaryBuffer dummy_idata;
            if (!GrassObjWriter::generate_import_table(final_imports, idata_rva, dummy_idata, iat_offsets, out_error, &iat_rva, &iat_size)) {
                return false;
            }
        }

        uint32_t rdata_vsize = std::max<uint32_t>(16, static_cast<uint32_t>(rdata_data.size()));
        uint32_t rdata_raw_size = (!rdata_data.empty()) ? static_cast<uint32_t>(align_up(rdata_data.size(), file_align)) : file_align;

        uint32_t data_rva = static_cast<uint32_t>(align_up(rdata_rva + rdata_vsize, sec_align));
        uint32_t data_file_offset = rdata_file_offset + rdata_raw_size;
        std::vector<uint8_t> data_data = local_unit.data;
        uint32_t data_content_size = static_cast<uint32_t>(data_data.size());
        uint32_t data_vsize = std::max<uint32_t>(16, static_cast<uint32_t>(data_content_size + local_unit.bss_size));
        uint32_t data_raw_size = (data_content_size > 0) ? static_cast<uint32_t>(align_up(data_content_size, file_align)) : file_align;

        // Fill .edata now that all section RVAs (including data_rva) are known
        if (is_dll && n_exports > 0) {
            BinaryBuffer edata_buf;
            uint32_t eat_off = 40;
            uint32_t enpt_off = eat_off + n_exports * 4;
            uint32_t eot_off = enpt_off + n_exports * 4;

            edata_buf.emit_u32(0); // Characteristics
            edata_buf.emit_u32(0); // TimeDateStamp
            edata_buf.emit_u16(0); // MajorVersion
            edata_buf.emit_u16(0); // MinorVersion
            edata_buf.emit_u32(edata_rva + dll_name_off_in_edata); // Name RVA
            edata_buf.emit_u32(1); // Base ordinal
            edata_buf.emit_u32(n_exports); // NumberOfFunctions
            edata_buf.emit_u32(n_exports); // NumberOfNames
            edata_buf.emit_u32(edata_rva + eat_off);  // AddressOfFunctions
            edata_buf.emit_u32(edata_rva + enpt_off); // AddressOfNames
            edata_buf.emit_u32(edata_rva + eot_off);  // AddressOfNameOrdinals

            for (uint32_t i = 0; i < n_exports; ++i) {
                const auto& s = exported_syms[i];
                uint32_t sym_rva = 0;
                if (s.section == SectionKind::Text) sym_rva = text_rva + static_cast<uint32_t>(s.offset);
                else if (s.section == SectionKind::RoData) sym_rva = rdata_rva + static_cast<uint32_t>(s.offset);
                else if (s.section == SectionKind::Data) sym_rva = data_rva + static_cast<uint32_t>(s.offset);
                else if (s.section == SectionKind::Bss) sym_rva = data_rva + data_content_size + static_cast<uint32_t>(s.offset);
                edata_buf.emit_u32(sym_rva);
            }
            for (uint32_t i = 0; i < n_exports; ++i) {
                edata_buf.emit_u32(edata_rva + sym_name_offs[i]);
            }
            for (uint32_t i = 0; i < n_exports; ++i) {
                edata_buf.emit_u16(static_cast<uint16_t>(i));
            }
            edata_buf.emit_cstring(mod_dll_name);
            for (uint32_t i = 0; i < n_exports; ++i) {
                edata_buf.emit_cstring(exported_syms[i].name);
            }
            std::memcpy(rdata_data.data() + edata_offset_in_rdata, edata_buf.data(), edata_buf.size());
        }

        // Build .reloc section if needed
        std::vector<uint8_t> reloc_data;
        uint32_t reloc_rva = static_cast<uint32_t>(align_up(data_rva + data_vsize, sec_align));
        uint32_t reloc_file_offset = data_file_offset + data_raw_size;
        uint32_t reloc_vsize = 0;
        uint32_t reloc_raw_size = 0;
        if (has_base_relocs) {
            struct BaseRelocItem { uint32_t rva; uint16_t type; };
            std::vector<BaseRelocItem> items;
            for (const auto& r : local_unit.relocations) {
                if (r.type != RelocType::Abs64 && r.type != RelocType::Abs32) continue;
                uint32_t base_rva = 0;
                if (r.section == SectionKind::Text) base_rva = text_rva;
                else if (r.section == SectionKind::RoData) base_rva = rdata_rva;
                else if (r.section == SectionKind::Data) base_rva = data_rva;
                else continue;
                items.push_back({ base_rva + static_cast<uint32_t>(r.offset), static_cast<uint16_t>(r.type == RelocType::Abs64 ? 10 : 3) });
            }
            std::sort(items.begin(), items.end(), [](const BaseRelocItem& a, const BaseRelocItem& b) {
                return a.rva < b.rva;
            });
            BinaryBuffer rbuf;
            size_t idx = 0;
            while (idx < items.size()) {
                uint32_t page_rva = items[idx].rva & ~0xFFFU;
                size_t end_idx = idx;
                while (end_idx < items.size() && (items[end_idx].rva & ~0xFFFU) == page_rva) {
                    end_idx++;
                }
                size_t cnt = end_idx - idx;
                bool need_pad = (cnt % 2) != 0;
                uint32_t blk_sz = static_cast<uint32_t>(8 + (cnt + (need_pad ? 1 : 0)) * 2);
                rbuf.emit_u32(page_rva);
                rbuf.emit_u32(blk_sz);
                for (size_t k = idx; k < end_idx; ++k) {
                    uint16_t entry = static_cast<uint16_t>((items[k].type << 12) | (items[k].rva & 0xFFFU));
                    rbuf.emit_u16(entry);
                }
                if (need_pad) rbuf.emit_u16(0);
                idx = end_idx;
            }
            reloc_data = rbuf.get_bytes();
            reloc_vsize = static_cast<uint32_t>(reloc_data.size());
            reloc_raw_size = static_cast<uint32_t>(align_up(reloc_vsize, file_align));
        }

        uint32_t size_of_image = has_base_relocs
            ? static_cast<uint32_t>(align_up(reloc_rva + reloc_vsize, sec_align))
            : static_cast<uint32_t>(align_up(data_rva + data_vsize, sec_align));

        // 4. Patch thunk displacements to point to IAT slots
        for (const auto& imp : final_imports) {
            for (const auto& sym : imp.symbols) {
                uint32_t thunk_start = thunk_offsets[sym];
                uint32_t disp_off = thunk_start + 2;
                uint64_t disp_va = image_base + text_rva + disp_off;
                uint64_t next_rip = disp_va + 4;
                uint64_t slot_va = image_base + iat_offsets[sym];
                int32_t disp32 = static_cast<int32_t>(static_cast<int64_t>(slot_va) - static_cast<int64_t>(next_rip));
                text_data[disp_off]     = static_cast<uint8_t>(disp32 & 0xFF);
                text_data[disp_off + 1] = static_cast<uint8_t>((disp32 >> 8) & 0xFF);
                text_data[disp_off + 2] = static_cast<uint8_t>((disp32 >> 16) & 0xFF);
                text_data[disp_off + 3] = static_cast<uint8_t>((disp32 >> 24) & 0xFF);
            }
        }

        // 5. Build symbol address map
        std::unordered_map<std::string, uint64_t> sym_vas;
        for (const auto& s : local_unit.symbols) {
            if (s.is_external) continue;
            uint64_t va = 0;
            if (s.section == SectionKind::Text) va = image_base + text_rva + s.offset;
            else if (s.section == SectionKind::RoData) va = image_base + rdata_rva + s.offset;
            else if (s.section == SectionKind::Data) va = image_base + data_rva + s.offset;
            else if (s.section == SectionKind::Bss) va = image_base + data_rva + data_content_size + s.offset;
            sym_vas[s.name] = va;
        }
        for (const auto& [name, rva] : iat_offsets) {
            sym_vas["__imp_" + name] = image_base + rva;
            if (internal_syms.find(name) == internal_syms.end()) {
                auto it_thunk = thunk_offsets.find(name);
                if (it_thunk != thunk_offsets.end()) {
                    sym_vas[name] = image_base + text_rva + it_thunk->second;
                } else {
                    sym_vas[name] = image_base + rva;
                }
            }
        }

        // 6. Relocation patching
        for (const auto& rel : local_unit.relocations) {
            uint64_t site_va = 0;
            uint8_t* patch_ptr = nullptr;

            if (rel.section == SectionKind::Text) {
                if (rel.offset + 4 > text_data.size()) {
                    if (out_error) *out_error = "Relocation offset out of range in .text: " + std::to_string(rel.offset);
                    return false;
                }
                site_va = image_base + text_rva + rel.offset;
                patch_ptr = text_data.data() + rel.offset;
            } else if (rel.section == SectionKind::RoData) {
                if (rel.offset + 4 > rdata_data.size()) {
                    if (out_error) *out_error = "Relocation offset out of range in .rodata: " + std::to_string(rel.offset);
                    return false;
                }
                site_va = image_base + rdata_rva + rel.offset;
                patch_ptr = rdata_data.data() + rel.offset;
            } else if (rel.section == SectionKind::Data) {
                if (rel.offset + 4 > data_data.size()) {
                    if (out_error) *out_error = "Relocation offset out of range in .data: " + std::to_string(rel.offset);
                    return false;
                }
                site_va = image_base + data_rva + rel.offset;
                patch_ptr = data_data.data() + rel.offset;
            } else {
                if (out_error) *out_error = "Unsupported relocation section";
                return false;
            }

            // Direct CALL [rip + disp32] (FF 15) or JMP [rip + disp32] (FF 25)
            if (rel.section == SectionKind::Text && rel.offset >= 2 && patch_ptr) {
                uint8_t op0 = text_data[rel.offset - 2];
                uint8_t op1 = text_data[rel.offset - 1];
                if (op0 == 0xFF && (op1 == 0x15 || op1 == 0x25)) {
                    std::string clean = rel.symbol_name;
                    if (clean.rfind("__imp_", 0) == 0) clean = clean.substr(6);
                    auto it_iat = iat_offsets.find(clean);
                    if (it_iat != iat_offsets.end()) {
                        uint64_t slot_va = image_base + it_iat->second;
                        uint64_t next_rip = site_va + 4;
                        int32_t disp32 = static_cast<int32_t>(static_cast<int64_t>(slot_va) - static_cast<int64_t>(next_rip));
                        patch_ptr[0] = static_cast<uint8_t>(disp32 & 0xFF);
                        patch_ptr[1] = static_cast<uint8_t>((disp32 >> 8) & 0xFF);
                        patch_ptr[2] = static_cast<uint8_t>((disp32 >> 16) & 0xFF);
                        patch_ptr[3] = static_cast<uint8_t>((disp32 >> 24) & 0xFF);
                        continue;
                    }
                }
            }

            // Standard relocation target lookup
            auto it_sym = sym_vas.find(rel.symbol_name);
            if (it_sym == sym_vas.end()) {
                std::string clean = rel.symbol_name;
                if (clean.rfind("__imp_", 0) == 0) clean = clean.substr(6);
                it_sym = sym_vas.find(clean);
                if (it_sym == sym_vas.end()) {
                    if (out_error) *out_error = "Unresolved symbol in PE image: " + rel.symbol_name;
                    return false;
                }
            }
            uint64_t sym_va = it_sym->second;

            if (rel.type == RelocType::Rel32 || rel.type == RelocType::Plt32 || rel.type == RelocType::GotPcRel) {
                int64_t addend = (rel.addend == 0) ? -4 : rel.addend;
                int64_t disp = static_cast<int64_t>(sym_va + addend) - static_cast<int64_t>(site_va);
                int32_t disp32 = static_cast<int32_t>(disp);
                patch_ptr[0] = static_cast<uint8_t>(disp32 & 0xFF);
                patch_ptr[1] = static_cast<uint8_t>((disp32 >> 8) & 0xFF);
                patch_ptr[2] = static_cast<uint8_t>((disp32 >> 16) & 0xFF);
                patch_ptr[3] = static_cast<uint8_t>((disp32 >> 24) & 0xFF);
            } else if (rel.type == RelocType::Abs64) {
                const size_t sec_size = (rel.section == SectionKind::Data) ? data_data.size()
                                      : (rel.section == SectionKind::RoData) ? rdata_data.size()
                                      : text_data.size();
                if (rel.offset + 8 > sec_size) {
                    if (out_error) *out_error = "Abs64 relocation out of range";
                    return false;
                }
                uint64_t abs_val = sym_va + rel.addend;
                for (size_t i = 0; i < 8; ++i) {
                    patch_ptr[i] = static_cast<uint8_t>((abs_val >> (i * 8)) & 0xFF);
                }
            } else if (rel.type == RelocType::Abs32) {
                uint32_t abs_val = static_cast<uint32_t>(sym_va + rel.addend);
                patch_ptr[0] = static_cast<uint8_t>(abs_val & 0xFF);
                patch_ptr[1] = static_cast<uint8_t>((abs_val >> 8) & 0xFF);
                patch_ptr[2] = static_cast<uint8_t>((abs_val >> 16) & 0xFF);
                patch_ptr[3] = static_cast<uint8_t>((abs_val >> 24) & 0xFF);
            }
        }

        // 7. Assemble PE image file
        PE_DosHeader dos_hdr{};
        dos_hdr.e_magic = PE_DOS_MAGIC;
        dos_hdr.e_cblp = 0x0090;
        dos_hdr.e_cp = 0x0003;
        dos_hdr.e_cparhdr = 0x0004;
        dos_hdr.e_maxalloc = 0xFFFF;
        dos_hdr.e_sp = 0x00B8;
        dos_hdr.e_lfarlc = 0x0040;
        dos_hdr.e_lfanew = 0x0080;

        COFF_FileHeader file_hdr{};
        file_hdr.machine = COFF_MACHINE_AMD64;
        file_hdr.number_of_sections = num_sections;
        file_hdr.time_date_stamp = 0;
        file_hdr.pointer_to_symbol_table = 0;
        file_hdr.number_of_symbols = 0;
        file_hdr.size_of_optional_header = sizeof(PE32Plus_OptionalHeader);
        file_hdr.characteristics = is_dll ? 0x2022 : 0x0022; // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE | (DLL)

        PE32Plus_OptionalHeader opt_hdr{};
        opt_hdr.magic = PE_OPTIONAL_HDR64_MAGIC;
        opt_hdr.major_linker_version = 14;
        opt_hdr.minor_linker_version = 0;
        opt_hdr.size_of_code = text_raw_size;
        opt_hdr.size_of_initialized_data = rdata_raw_size + data_raw_size + reloc_raw_size;
        opt_hdr.size_of_uninitialized_data = static_cast<uint32_t>(local_unit.bss_size);
        opt_hdr.address_of_entry_point = (is_dll && !entry_found) ? 0 : (text_rva + entry_offset);
        opt_hdr.base_of_code = text_rva;
        opt_hdr.image_base = image_base;
        opt_hdr.section_alignment = sec_align;
        opt_hdr.file_alignment = file_align;
        opt_hdr.major_operating_system_version = 6;
        opt_hdr.minor_operating_system_version = 0;
        opt_hdr.major_image_version = 0;
        opt_hdr.minor_image_version = 0;
        opt_hdr.major_subsystem_version = 6;
        opt_hdr.minor_subsystem_version = 0;
        opt_hdr.win32_version_value = 0;
        opt_hdr.size_of_image = size_of_image;
        opt_hdr.size_of_headers = size_of_headers;
        opt_hdr.check_sum = 0;
        opt_hdr.subsystem = PE_SUBSYSTEM_WINDOWS_CUI;
        opt_hdr.dll_characteristics = has_base_relocs ? 0x8140 : 0x8100;
        opt_hdr.size_of_stack_reserve = 0x100000;
        opt_hdr.size_of_stack_commit = 0x1000;
        opt_hdr.size_of_heap_reserve = 0x100000;
        opt_hdr.size_of_heap_commit = 0x1000;
        opt_hdr.loader_flags = 0;
        opt_hdr.number_of_rva_and_sizes = 16;

        if (is_dll && n_exports > 0) {
            opt_hdr.data_directories[0].virtual_address = edata_rva;
            opt_hdr.data_directories[0].size = edata_size;
        }
        if (!final_imports.empty()) {
            opt_hdr.data_directories[1].virtual_address = idata_rva;
            opt_hdr.data_directories[1].size = static_cast<uint32_t>((final_imports.size() + 1) * 20);
            opt_hdr.data_directories[12].virtual_address = iat_rva;
            opt_hdr.data_directories[12].size = iat_size;
        }
        if (has_base_relocs) {
            opt_hdr.data_directories[5].virtual_address = reloc_rva;
            opt_hdr.data_directories[5].size = reloc_vsize;
        }

        COFF_SectionHeader sec_text{};
        std::memcpy(sec_text.name, ".text\0\0\0", 8);
        sec_text.virtual_size = text_vsize;
        sec_text.virtual_address = text_rva;
        sec_text.size_of_raw_data = text_raw_size;
        sec_text.pointer_to_raw_data = text_file_offset;
        sec_text.characteristics = COFF_SCN_CNT_CODE | COFF_SCN_MEM_EXECUTE | COFF_SCN_MEM_READ;

        COFF_SectionHeader sec_rdata{};
        std::memcpy(sec_rdata.name, ".rdata\0\0", 8);
        sec_rdata.virtual_size = rdata_vsize;
        sec_rdata.virtual_address = rdata_rva;
        sec_rdata.size_of_raw_data = rdata_raw_size;
        sec_rdata.pointer_to_raw_data = rdata_file_offset;
        sec_rdata.characteristics = COFF_SCN_CNT_INITIALIZED_DATA | COFF_SCN_MEM_READ;

        COFF_SectionHeader sec_data{};
        std::memcpy(sec_data.name, ".data\0\0\0", 8);
        sec_data.virtual_size = data_vsize;
        sec_data.virtual_address = data_rva;
        sec_data.size_of_raw_data = data_raw_size;
        sec_data.pointer_to_raw_data = data_file_offset;
        sec_data.characteristics = COFF_SCN_CNT_INITIALIZED_DATA | COFF_SCN_MEM_READ | COFF_SCN_MEM_WRITE;

        out.clear();
        out.emit_bytes(&dos_hdr, sizeof(dos_hdr));
        out.emit_bytes(s_pe_dos_stub, sizeof(s_pe_dos_stub));
        out.emit_u32(PE_SIGNATURE);
        out.emit_bytes(&file_hdr, sizeof(file_hdr));
        out.emit_bytes(&opt_hdr, sizeof(opt_hdr));
        out.emit_bytes(&sec_text, sizeof(sec_text));
        out.emit_bytes(&sec_rdata, sizeof(sec_rdata));
        out.emit_bytes(&sec_data, sizeof(sec_data));
        if (has_base_relocs) {
            COFF_SectionHeader sec_reloc{};
            std::memcpy(sec_reloc.name, ".reloc\0\0", 8);
            sec_reloc.virtual_size = reloc_vsize;
            sec_reloc.virtual_address = reloc_rva;
            sec_reloc.size_of_raw_data = reloc_raw_size;
            sec_reloc.pointer_to_raw_data = reloc_file_offset;
            sec_reloc.characteristics = COFF_SCN_CNT_INITIALIZED_DATA | COFF_SCN_MEM_DISCARDABLE | COFF_SCN_MEM_READ;
            out.emit_bytes(&sec_reloc, sizeof(sec_reloc));
        }
        out.align_to(file_align, 0);

        out.emit_bytes(text_data.data(), text_data.size());
        out.align_to(file_align, 0);

        if (!rdata_data.empty()) {
            out.emit_bytes(rdata_data.data(), rdata_data.size());
        }
        if (out.size() < rdata_file_offset + rdata_raw_size) {
            out.emit_zeros((rdata_file_offset + rdata_raw_size) - out.size());
        }

        if (!data_data.empty()) {
            out.emit_bytes(data_data.data(), data_data.size());
        }
        if (out.size() < data_file_offset + data_raw_size) {
            out.emit_zeros((data_file_offset + data_raw_size) - out.size());
        }

        if (has_base_relocs) {
            out.emit_bytes(reloc_data.data(), reloc_data.size());
            if (out.size() < reloc_file_offset + reloc_raw_size) {
                out.emit_zeros((reloc_file_offset + reloc_raw_size) - out.size());
            }
        }

        return true;
    }

    bool GrassObjWriter::write_pe_executable(const CompiledUnit& unit,
                                            BinaryBuffer& out,
                                            std::string* out_error,
                                            const std::string& entry_point_name) {
        std::vector<WinLibraryImport> empty_imports;
        return write_pe_image_impl(unit, empty_imports, out, out_error, entry_point_name, false, "");
    }

    bool GrassObjWriter::write_pe_executable(const CompiledUnit& unit,
                                            const std::vector<WinLibraryImport>& custom_imports,
                                            BinaryBuffer& out,
                                            std::string* out_error,
                                            const std::string& entry_point_name) {
        return write_pe_image_impl(unit, custom_imports, out, out_error, entry_point_name, false, "");
    }

    bool GrassObjWriter::write_pe_dll(const CompiledUnit& unit,
                                     const std::string& dll_name,
                                     BinaryBuffer& out,
                                     std::string* out_error) {
        std::vector<WinLibraryImport> empty_imports;
        return write_pe_image_impl(unit, empty_imports, out, out_error, "DllMain", true, dll_name);
    }

    bool GrassObjWriter::write_pe_dll_file(const CompiledUnit& unit,
                                          const std::string& filename,
                                          std::string* out_error) {
        BinaryBuffer buf;
        if (!write_pe_dll(unit, filename, buf, out_error)) {
            return false;
        }
        if (!buf.write_to_file(filename)) {
            if (out_error) *out_error = "Failed to write PE DLL to " + filename;
            return false;
        }
        return true;
    }

    bool GrassObjWriter::write_pe_executable_file(const CompiledUnit& unit,
                                                 const std::string& filename,
                                                 std::string* out_error,
                                                 const std::string& entry_point_name) {
        BinaryBuffer buf;
        if (!write_pe_executable(unit, buf, out_error, entry_point_name)) {
            return false;
        }
        if (!buf.write_to_file(filename)) {
            if (out_error) *out_error = "Failed to write PE executable to " + filename;
            return false;
        }
        return true;
    }

    bool GrassObjWriter::write_pe_executable_file(const CompiledUnit& unit,
                                                 const std::vector<WinLibraryImport>& custom_imports,
                                                 const std::string& filename,
                                                 std::string* out_error,
                                                 const std::string& entry_point_name) {
        BinaryBuffer buf;
        if (!write_pe_executable(unit, custom_imports, buf, out_error, entry_point_name)) {
            return false;
        }
        if (!buf.write_to_file(filename)) {
            if (out_error) *out_error = "Failed to write PE executable to " + filename;
            return false;
        }
        return true;
    }


} // namespace grass::backend
