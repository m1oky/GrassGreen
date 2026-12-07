#include "native/GrassASTLowerer.h"
#include "frontend/GrassImport.h"
#include "frontend/GrassSema.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace grass::codegen {

    bool ASTLowerer::lower_declaration(std::string& error) {
        if (peek().kind == TOK_LIB) {
            std::string lib = advance().text;
            if (lib == "!vd++!") {
                uses_vdpp_ = true;
            }
            if (lib == "!GrassWeb!" || lib == "!GREEN_WWW1!") {
                while (peek().kind != TOK_EOF) advance();
                if (!module_.get_function("main")) {
                    ir::IRFunction* mfn = module_.create_function("main", ctx_.get_i32_type());
                    builder_.set_function(mfn);
                    builder_.set_insert_point(mfn->create_block("entry"));
                    ir::ValueId src_str = builder_.create_call(add_rodata_string(source_path_), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
                    builder_.create_call("web_start", ctx_.get_void_type(), { src_str });
                    builder_.create_ret(builder_.create_const_int(ctx_.get_i32_type(), 0));
                    mfn->rebuild_cfg();
                }
            }
            return true;
        }
        if (peek().kind == TOK_SEMI) {
            advance();
            return true;
        }
        if (peek().kind == TOK_IDENT && peek().text == "@strict") {
            advance();
            return true;
        }
        if (peek().kind == TOK_USING || (peek().kind == TOK_IDENT && peek().text == "using")) {
            advance();
            bool is_ns = false;
            if (peek().kind == TOK_NAMESPACE || (peek().kind == TOK_IDENT && peek().text == "namespace")) {
                advance();
                is_ns = true;
            }
            std::string path = advance().text;
            while (match(TOK_COLON_COLON)) {
                if (peek().kind == TOK_IDENT) path += "::" + advance().text;
            }
            match(TOK_SEMI);
            if (is_ns) {
                using_namespaces_.push_back(path);
            } else {
                size_t last_col = path.rfind("::");
                std::string sym = (last_col != std::string::npos) ? path.substr(last_col + 2) : path;
                using_symbols_[sym] = path;
            }
            return true;
        }
        if (peek().kind == TOK_NAMESPACE || (peek().kind == TOK_IDENT && peek().text == "namespace")) {
            advance();
            if (peek().kind != TOK_IDENT) {
                error = "Expected namespace name!";
                return false;
            }
            std::string ns_name = advance().text;
            while (match(TOK_COLON_COLON)) {
                if (peek().kind == TOK_IDENT) ns_name += "::" + advance().text;
            }
            if (!match(TOK_LBRACE)) {
                error = "Expected '{' after namespace name!";
                return false;
            }
            namespace_stack_.push_back(ns_name);
            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                if (!lower_declaration(error)) return false;
            }
            match(TOK_RBRACE);
            match(TOK_SEMI);
            namespace_stack_.pop_back();
            return true;
        }
        bool mod_extern_c = active_extern_c_;
        bool mod_export_c = active_export_c_;
        bool mod_extern_cpp = active_extern_cpp_;
        bool mod_export_cpp = active_export_cpp_;
        bool mod_packed = false;
        bool parsed_explicit_linkage = false;
        while (peek().kind == TOK_IDENT) {
            if (peek().text == "extern") {
                advance();
                if (peek().kind == TOK_STRING) {
                    if (peek().text == "C++") {
                        advance();
                        mod_extern_cpp = true;
                        mod_extern_c = false;
                    } else {
                        if (peek().text == "C") advance();
                        mod_extern_c = true;
                        mod_extern_cpp = false;
                    }
                } else {
                    mod_extern_c = true;
                }
                parsed_explicit_linkage = true;
            } else if (peek().text == "export") {
                advance();
                if (peek().kind == TOK_STRING) {
                    if (peek().text == "C++") {
                        advance();
                        mod_export_cpp = true;
                        mod_export_c = false;
                    } else {
                        if (peek().text == "C") advance();
                        mod_export_c = true;
                        mod_export_cpp = false;
                    }
                } else {
                    mod_export_c = true;
                }
                parsed_explicit_linkage = true;
            } else if (peek().text == "packed" && peek(1).kind == TOK_IDENT && peek(1).text == "struct") {
                advance();
                mod_packed = true;
            } else if (peek().text == "public" || peek().text == "private" || peek().text == "protected" ||
                       peek().text == "final" || peek().text == "abstract" || peek().text == "virtual" ||
                       peek().text == "override" || peek().text == "static" || peek().text == "inline") {
                advance();
            } else {
                break;
            }
        }
        struct LinkageGuard {
            bool& ext_c; bool& exp_c; bool& ext_cpp; bool& exp_cpp;
            bool s_ext_c; bool s_exp_c; bool s_ext_cpp; bool s_exp_cpp;
            ~LinkageGuard() {
                ext_c = s_ext_c; exp_c = s_exp_c;
                ext_cpp = s_ext_cpp; exp_cpp = s_exp_cpp;
            }
        };
        if (parsed_explicit_linkage &&
            (peek().kind == TOK_NAMESPACE || (peek().kind == TOK_IDENT && peek().text == "namespace"))) {
            LinkageGuard lg{ active_extern_c_, active_export_c_, active_extern_cpp_, active_export_cpp_,
                             active_extern_c_, active_export_c_, active_extern_cpp_, active_export_cpp_ };
            active_extern_c_ = mod_extern_c;
            active_export_c_ = mod_export_c;
            active_extern_cpp_ = mod_extern_cpp;
            active_export_cpp_ = mod_export_cpp;
            return lower_declaration(error);
        }
        if ((parsed_explicit_linkage || mod_extern_c || mod_export_c || mod_extern_cpp || mod_export_cpp) && match(TOK_LBRACE)) {
            LinkageGuard lg{ active_extern_c_, active_export_c_, active_extern_cpp_, active_export_cpp_,
                             active_extern_c_, active_export_c_, active_extern_cpp_, active_export_cpp_ };
            active_extern_c_ = mod_extern_c;
            active_export_c_ = mod_export_c;
            active_extern_cpp_ = mod_extern_cpp;
            active_export_cpp_ = mod_export_cpp;
            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                if (!lower_declaration(error)) return false;
            }
            match(TOK_RBRACE);
            match(TOK_SEMI);
            return true;
        }
        if (peek().kind == TOK_IDENT && peek().text == "enum") {
            return parse_enum_definition(error);
        }
        if (peek().kind == TOK_IDENT && (peek().text == "struct" || peek().text == "class")) {
            if (!parse_struct_definition(error, mod_packed, mod_extern_cpp, mod_export_cpp)) return false;
            return true;
        }
        bool is_fn = false;
        if (is_type_spec_start()) {
            int off = 0;
            while (peek(off).kind == TOK_IDENT && (peek(off).text == "volatile" || peek(off).text == "const")) off++;
            if ((peek(off).text == "ptr" || peek(off).text == "vec" || peek(off).text == "vector") && peek(off + 1).kind == TOK_LT) {
                off++;
                int d = 0;
                while (peek(off).kind != TOK_EOF) {
                    if (peek(off).kind == TOK_LT) d++;
                    else if (peek(off).kind == TOK_GT) { d--; if (d <= 0) { off++; break; } }
                    else if (peek(off).kind == TOK_SHR) { d -= 2; if (d <= 0) { off++; break; } }
                    off++;
                }
            } else if (peek(off).kind == TOK_IDENT) {
                off++;
                while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) off += 2;
            }
            while (peek(off).kind == TOK_STAR || peek(off).kind == TOK_AMP || peek(off).kind == TOK_AND ||
                   (peek(off).kind == TOK_IDENT && peek(off).text == "const")) off++;
            if (peek(off).kind == TOK_IDENT && peek(off + 1).kind == TOK_LPAREN) is_fn = true;
        }
        if (is_fn) {
            if (!parse_function(error, mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp)) return false;
            return true;
        }
        if (is_var_keyword(peek().text) || is_type_spec_start()) {
            ir::IRType* dt = nullptr;
            std::string tname, sname, ves;
            ir::IRType* ve = nullptr;
            bool is_explicit_ptr = false, is_vol = false, is_vec = false;
            if (!parse_ir_type_spec(dt, tname, sname, is_explicit_ptr, is_vol, is_vec, ve, ves, error)) return false;
            return lower_global_var_decl(mod_extern_c || mod_extern_cpp, mod_export_c || mod_export_cpp,
                                         is_vol, dt, tname, sname, is_explicit_ptr, error,
                                         mod_extern_cpp, mod_export_cpp);
        }
        advance();
        return true;
    }

    bool ASTLowerer::lower_global_var_decl(bool is_extern_c, bool is_export_c, bool is_volatile, ir::IRType* dt,
                                           const std::string& tname, const std::string& sname,
                                           bool is_explicit_ptr, std::string& error,
                                           bool is_extern_cpp, bool is_export_cpp) {
        (void)is_extern_cpp;
        (void)is_export_cpp;
        (void)error;
        while (peek().kind == TOK_IDENT) {
            std::string vname = advance().text;
            std::string gsym = (is_extern_c || is_export_c) ? vname : ("__grass_g_" + std::to_string(global_decls_.size()) + "_" + vname);
            if (is_extern_c) {
                module_.extern_globals.insert(gsym);
            } else {
                module_.data_globals[gsym] = module_.data_globals_size;
                module_.data_globals_size += 8;
                if (is_export_c) {
                    module_.export_globals.insert(gsym);
                }
            }

            GlobalDeclSpec spec;
            spec.global_sym = gsym;
            spec.var_name = vname;
            spec.type_name = tname;
            spec.is_explicit_ptr = is_explicit_ptr;
            spec.is_volatile = is_volatile;
            spec.is_extern = is_extern_c;
            spec.decl_type = dt;
            spec.struct_name = sname;

            VarBinding gvb;
            gvb.type = dt;
            gvb.struct_type_name = sname;
            gvb.is_global = true;
            gvb.is_volatile = is_volatile;
            gvb.is_extern = is_extern_c;
            gvb.global_sym = gsym;

            if (match(TOK_ASSIGN)) {
                spec.has_init = true;
                spec.init_start_pos = pos_;
                int bdepth = 0, pdepth = 0;
                while (peek().kind != TOK_EOF) {
                    if (bdepth == 0 && pdepth == 0 && (peek().kind == TOK_SEMI || peek().kind == TOK_COMMA)) break;
                    if (peek().kind == TOK_LBRACKET) bdepth++;
                    else if (peek().kind == TOK_RBRACKET && bdepth > 0) bdepth--;
                    else if (peek().kind == TOK_LPAREN) pdepth++;
                    else if (peek().kind == TOK_RPAREN && pdepth > 0) pdepth--;
                    advance();
                }
                spec.init_end_pos = pos_;
                if (!is_extern_c && spec.init_start_pos < spec.init_end_pos) {
                    size_t len = spec.init_end_pos - spec.init_start_pos;
                    bool neg = false;
                    size_t idx = spec.init_start_pos;
                    if (len == 2 && tokens_[idx].kind == TOK_MINUS) {
                        neg = true;
                        idx++;
                        len = 1;
                    }
                    if (len == 1) {
                        const auto& lit = tokens_[idx];
                        if (lit.kind == TOK_NUMBER) {
                            bool is_fp = (lit.text.find('.') != std::string::npos ||
                                          lit.text.find('e') != std::string::npos ||
                                          lit.text.find('E') != std::string::npos);
                            try {
                                if (is_fp || (dt && dt->is_floating_point())) {
                                    double d = std::stod(lit.text);
                                    if (neg) d = -d;
                                    uint64_t bits = 0;
                                    std::memcpy(&bits, &d, 8);
                                    module_.data_global_inits[gsym] = bits;
                                } else {
                                    int64_t v = static_cast<int64_t>(std::stoull(lit.text, nullptr, 0));
                                    if (neg) v = -v;
                                    module_.data_global_inits[gsym] = static_cast<uint64_t>(v);
                                }
                            } catch (...) {}
                        } else if (!neg && lit.kind == TOK_IDENT && (lit.text == "true" || lit.text == "false")) {
                            module_.data_global_inits[gsym] = (lit.text == "true") ? 1ULL : 0ULL;
                        }
                    }
                }
                if ((tname == "take" || tname == "var" || tname == "set") && spec.init_start_pos < spec.init_end_pos) {
                    const auto& first = tokens_[spec.init_start_pos];
                    if (first.kind == TOK_LBRACKET) {
                        gvb.type = ctx_.get_ptr_type();
                        gvb.is_array = true;
                        gvb.array_elem_type = predict_array_elem_from_tokens(tokens_, spec.init_start_pos, spec.init_end_pos);
                    } else if (first.kind == TOK_STRING) {
                        gvb.type = ctx_.get_ptr_type(ctx_.get_i8_type());
                    } else if (first.kind == TOK_NUMBER) {
                        bool is_fp = (first.text.find('.') != std::string::npos ||
                                      first.text.find('e') != std::string::npos ||
                                      first.text.find('E') != std::string::npos);
                        gvb.type = is_fp ? ctx_.get_f64_type() : ctx_.get_i64_type();
                    } else if (first.kind == TOK_IDENT && (first.text == "true" || first.text == "false")) {
                        gvb.type = ctx_.get_i1_type();
                    }
                }
            }
            global_vars_[vname] = gvb;
            global_decls_.push_back(std::move(spec));
            if (!match(TOK_COMMA)) break;
        }
        match(TOK_SEMI);
        return true;
    }

    bool ASTLowerer::lower(std::string& error) {
        if (oop_mgr_ && !oop_mgr_->has_class("Vec3")) {
            oop_mgr_->begin_struct("Vec3");
            oop_mgr_->add_field("x", ctx_.get_f64_type());
            oop_mgr_->add_field("y", ctx_.get_f64_type());
            oop_mgr_->add_field("z", ctx_.get_f64_type());
            oop_mgr_->finalize_class();
        }
        while (peek().kind != TOK_EOF) {
            if (!lower_declaration(error)) return false;
        }
        return true;
    }

    bool ASTLowerer::is_type_or_func_keyword(const std::string& s) {
        return s == "int" || s == "take" || s == "void" || s == "fn" || s == "fun" ||
               s == "double" || s == "float" || s == "string" || s == "bool" ||
               s == "uint8" || s == "uint16" || s == "uint32" || s == "uint64" ||
               s == "int8" || s == "int16" || s == "int32" || s == "int64" ||
               s == "uint8_t" || s == "uint16_t" || s == "uint32_t" || s == "uint64_t" ||
               s == "int8_t" || s == "int16_t" || s == "int32_t" || s == "int64_t" ||
               s == "u8" || s == "u16" || s == "u32" || s == "u64" ||
               s == "i8" || s == "i16" || s == "i32" || s == "i64" ||
               s == "f32" || s == "f64" || s == "char" || s == "byte" || s == "size_t" || s == "usize";
    }

    bool ASTLowerer::is_var_keyword(const std::string& s) {
        return s == "take" || s == "int" || s == "double" || s == "float" ||
               s == "string" || s == "bool" || s == "set" || s == "array" || s == "var" || s == "auto" ||
               s == "uint8" || s == "uint16" || s == "uint32" || s == "uint64" ||
               s == "int8" || s == "int16" || s == "int32" || s == "int64" ||
               s == "uint8_t" || s == "uint16_t" || s == "uint32_t" || s == "uint64_t" ||
               s == "int8_t" || s == "int16_t" || s == "int32_t" || s == "int64_t" ||
               s == "u8" || s == "u16" || s == "u32" || s == "u64" ||
               s == "i8" || s == "i16" || s == "i32" || s == "i64" ||
               s == "f32" || s == "f64" || s == "char" || s == "byte" || s == "size_t" || s == "usize";
    }

    bool ASTLowerer::is_known_user_type(const std::string& name) const {
        if (enum_defs_.count(name) > 0) return true;
        return !resolve_class_name(name).empty();
    }

    bool ASTLowerer::consume_closing_angle() {
        if (pending_gt_count_ > 0) {
            pending_gt_count_--;
            return true;
        }
        if (match(TOK_GT)) return true;
        if (match(TOK_SHR)) {
            pending_gt_count_++;
            return true;
        }
        return false;
    }

    bool ASTLowerer::is_type_spec_start(int offset) const {
        if (peek(offset).kind == TOK_IDENT &&
            (peek(offset).text == "volatile" || peek(offset).text == "const")) {
            return is_type_spec_start(offset + 1);
        }
        if (peek(offset).kind == TOK_IDENT && peek(offset).text == "ptr" && peek(offset + 1).kind == TOK_LT) {
            return true;
        }
        if (is_vec_type_start(offset)) return true;
        if (peek(offset).kind == TOK_IDENT) {
            if (is_type_or_func_keyword(peek(offset).text) || is_known_user_type(peek(offset).text)) {
                return true;
            }
            if (peek(offset + 1).kind == TOK_COLON_COLON) {
                std::string q = peek(offset).text;
                int o = offset + 1;
                while (peek(o).kind == TOK_COLON_COLON && peek(o + 1).kind == TOK_IDENT) {
                    q += "::" + peek(o + 1).text;
                    o += 2;
                    if (is_known_user_type(q)) return true;
                }
            }
        }
        return false;
    }

    bool ASTLowerer::is_cast_ahead(int start_off, int& out_rparen_off) const {
        int off = start_off;
        while (peek(off).kind == TOK_IDENT && (peek(off).text == "volatile" || peek(off).text == "const")) {
            off++;
        }
        if (peek(off).kind != TOK_IDENT) return false;
        if ((peek(off).text == "ptr" || peek(off).text == "vec" || peek(off).text == "vector") &&
            peek(off + 1).kind == TOK_LT) {
            int d = 0;
            off++;
            while (peek(off).kind != TOK_EOF) {
                if (peek(off).kind == TOK_LT) d++;
                else if (peek(off).kind == TOK_GT) { d--; if (d <= 0) { off++; break; } }
                else if (peek(off).kind == TOK_SHR) { d -= 2; if (d <= 0) { off++; break; } }
                off++;
            }
            if (d > 0) return false;
        } else {
            std::string q = peek(off).text;
            off++;
            while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) {
                q += "::" + peek(off + 1).text;
                off += 2;
            }
            if (!is_type_or_func_keyword(q) && !is_known_user_type(q)) {
                return false;
            }
        }
        while (peek(off).kind == TOK_STAR || peek(off).kind == TOK_AMP || peek(off).kind == TOK_AND ||
               (peek(off).kind == TOK_IDENT && peek(off).text == "const")) off++;
        if (peek(off).kind != TOK_RPAREN) return false;
        out_rparen_off = off;
        return true;
    }

    bool ASTLowerer::parse_ir_type_spec(ir::IRType*& out_type, std::string& out_type_name,
                                          std::string& out_struct_name, bool& out_is_explicit_ptr,
                                          bool& out_is_volatile, bool& out_is_vec,
                                          ir::IRType*& out_vec_elem, std::string& out_vec_elem_struct,
                                          std::string& error) {
        return parse_ir_type_spec(out_type, out_type_name, out_struct_name, out_is_explicit_ptr,
                                  out_is_volatile, out_is_vec, out_vec_elem, out_vec_elem_struct,
                                  nullptr, error);
    }

    bool ASTLowerer::parse_ir_type_spec(ir::IRType*& out_type, std::string& out_type_name,
                                          std::string& out_struct_name, bool& out_is_explicit_ptr,
                                          bool& out_is_volatile, bool& out_is_vec,
                                          ir::IRType*& out_vec_elem, std::string& out_vec_elem_struct,
                                          CppTypeQual* out_qual, std::string& error) {
        out_is_explicit_ptr = false;
        out_is_volatile = false;
        out_is_vec = false;
        out_vec_elem = nullptr;
        out_vec_elem_struct.clear();
        out_struct_name.clear();
        CppTypeQual q;

        while (peek().kind == TOK_IDENT && (peek().text == "volatile" || peek().text == "const")) {
            if (peek().text == "volatile") {
                out_is_volatile = true;
                q.is_volatile = true;
            }
            if (peek().text == "const") {
                q.is_const = true;
            }
            advance();
        }

        if (peek().kind == TOK_IDENT && peek().text == "ptr" && peek(1).kind == TOK_LT) {
            advance(); // ptr
            advance(); // <
            ir::IRType* inner_t = nullptr;
            std::string inner_tn, inner_sn, inner_ves;
            bool inner_eptr = false, inner_vol = false, inner_ivec = false;
            ir::IRType* inner_ve = nullptr;
            CppTypeQual inner_q;
            if (!parse_ir_type_spec(inner_t, inner_tn, inner_sn, inner_eptr, inner_vol, inner_ivec, inner_ve, inner_ves, &inner_q, error)) {
                return false;
            }
            if (!consume_closing_angle()) {
                error = "Line " + std::to_string(peek().span.line) + ": Expected '>' closing ptr<T>";
                return false;
            }
            out_type = ctx_.get_ptr_type(inner_t ? inner_t : ctx_.get_void_type());
            out_type_name = inner_tn;
            out_struct_name = inner_sn;
            out_is_explicit_ptr = true;
            out_is_volatile = out_is_volatile || inner_vol;
            q.is_pointee_const = q.is_const || inner_q.is_const;
            q.is_const = false;
            q.is_volatile = out_is_volatile;
            q.type_name = inner_q.type_name;
            while (match(TOK_STAR)) {
                out_type = ctx_.get_ptr_type(out_type);
            }
            while (peek().kind == TOK_IDENT && (peek().text == "const" || peek().text == "volatile")) {
                if (peek().text == "const") q.is_const = true;
                if (peek().text == "volatile") { out_is_volatile = true; q.is_volatile = true; }
                advance();
            }
            if (match(TOK_AND)) {
                q.ref_kind = 2;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
            } else if (match(TOK_AMP)) {
                q.ref_kind = 1;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
            }
            if (out_qual) *out_qual = q;
            return true;
        }

        if (is_vec_type_start()) {
            std::string vsn;
            out_type = parse_vec_ir_type(out_vec_elem, out_vec_elem_struct, vsn);
            out_type_name = vsn;
            out_struct_name = vsn;
            out_is_vec = true;
            q.type_name = vsn;
            while (match(TOK_STAR)) {
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                out_is_vec = false;
            }
            if (match(TOK_AND)) {
                q.ref_kind = 2;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                out_is_vec = false;
            } else if (match(TOK_AMP)) {
                q.ref_kind = 1;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                out_is_vec = false;
            }
            if (out_qual) *out_qual = q;
            return true;
        }

        if (peek().kind != TOK_IDENT) {
            error = "Line " + std::to_string(peek().span.line) + ": Expected type name";
            return false;
        }
        std::string tname = advance().text;
        while (match(TOK_COLON_COLON)) {
            if (peek().kind == TOK_IDENT) tname += "::" + advance().text;
        }
        while (peek().kind == TOK_IDENT && (peek().text == "const" || peek().text == "volatile")) {
            if (peek().text == "const") q.is_const = true;
            if (peek().text == "volatile") { out_is_volatile = true; q.is_volatile = true; }
            advance();
        }

        std::string resolved_cls = resolve_class_name(tname);
        out_type_name = resolved_cls.empty() ? tname : resolved_cls;
        q.type_name = out_type_name;
        if (tname == "fn" || tname == "fun") {
            out_type = ctx_.get_void_type();
        } else {
            out_type = parse_type_name(out_type_name);
        }
        if (!resolved_cls.empty()) {
            out_struct_name = resolved_cls;
        }
        bool had_indir = false;
        while (true) {
            if (match(TOK_STAR)) {
                if (!had_indir) {
                    q.is_pointee_const = q.is_const;
                    q.is_const = false;
                }
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                had_indir = true;
                while (peek().kind == TOK_IDENT && (peek().text == "const" || peek().text == "volatile")) {
                    if (peek().text == "const") q.is_const = true;
                    if (peek().text == "volatile") { out_is_volatile = true; q.is_volatile = true; }
                    advance();
                }
                continue;
            }
            if (match(TOK_AND)) {
                if (!had_indir) {
                    q.is_pointee_const = q.is_const;
                    q.is_const = false;
                }
                q.ref_kind = 2;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                had_indir = true;
                break;
            }
            if (match(TOK_AMP)) {
                if (!had_indir) {
                    q.is_pointee_const = q.is_const;
                    q.is_const = false;
                }
                q.ref_kind = 1;
                out_type = ctx_.get_ptr_type(out_type);
                out_is_explicit_ptr = true;
                had_indir = true;
                break;
            }
            break;
        }
        if (out_qual) *out_qual = q;
        return true;
    }

    ir::IRType* ASTLowerer::parse_type_name(const std::string& name) {
        if (name == "void") return ctx_.get_void_type();
        if (name == "bool") return ctx_.get_i1_type();
        if (name == "i8" || name == "u8" || name == "int8" || name == "uint8" || name == "int8_t" || name == "uint8_t" || name == "char" || name == "byte") return ctx_.get_i8_type();
        if (name == "i16" || name == "u16" || name == "int16" || name == "uint16" || name == "int16_t" || name == "uint16_t") return ctx_.get_i16_type();
        if (name == "i32" || name == "u32" || name == "int32" || name == "uint32" || name == "int32_t" || name == "uint32_t" || name == "int") return ctx_.get_i32_type();
        if (name == "usize") return (module_.arch == backend::TargetArch::X86_32) ? ctx_.get_i32_type() : ctx_.get_i64_type();
        if (name == "i64" || name == "u64" || name == "int64" || name == "uint64" || name == "int64_t" || name == "uint64_t" || name == "take" || name == "size_t" || name == "var" || name == "auto") return ctx_.get_i64_type();
        if (name == "float" || name == "double" || name == "f32" || name == "f64") return ctx_.get_f64_type();
        if (name == "string" || name == "String") return ctx_.get_ptr_type(ctx_.get_i8_type());
        if (name == "array") return ctx_.get_ptr_type(ctx_.get_void_type());
        if (name == "nullptr" || name == "null") return ctx_.get_ptr_type(ctx_.get_void_type());
        if (enum_defs_.count(name)) return ctx_.get_i64_type();
        if (oop_mgr_) {
            std::string rc = resolve_class_name(name);
            if (!rc.empty()) {
                const auto* cd = oop_mgr_->get_class(rc);
                return cd ? cd->ir_struct_type : ctx_.get_i64_type();
            }
        }
        return ctx_.get_i64_type();
    }

    bool ASTLowerer::parse_enum_definition(std::string& error) {
        advance(); // 'enum'
        bool is_scoped = match_ident("class") || match_ident("struct");
        if (peek().kind != TOK_IDENT) {
            error = "Line " + std::to_string(peek().span.line) + ": Expected enum name!";
            return false;
        }
        std::string ename = advance().text;
        if (!consume(TOK_LBRACE, "Expected '{' in enum definition!", error)) return false;
        std::unordered_map<std::string, int64_t> entries;
        int64_t next_val = 0;
        while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
            if (match(TOK_SEMI) || match(TOK_COMMA)) continue;
            if (peek().kind != TOK_IDENT) {
                advance();
                continue;
            }
            std::string entry = advance().text;
            int64_t val = next_val;
            if (match(TOK_ASSIGN)) {
                bool neg = match(TOK_MINUS);
                if (peek().kind == TOK_NUMBER) {
                    try { val = std::stoll(advance().text, nullptr, 0); } catch (...) {}
                    if (neg) val = -val;
                }
            }
            entries[entry] = val;
            if (!is_scoped) unscoped_enum_vals_[entry] = val;
            next_val = val + 1;
            match(TOK_COMMA);
            match(TOK_SEMI);
        }
        consume(TOK_RBRACE, "Expected '}' closing enum definition!", error);
        match(TOK_SEMI);
        enum_defs_[ename] = std::move(entries);
        return true;
    }

    void ASTLowerer::emit_ctor_call(ir::ValueId obj_ptr, const std::string& class_name, const std::vector<ir::ValueId>& args) {
        if (!oop_mgr_ || obj_ptr == ir::kInvalidValueId) return;
        const auto* cd = oop_mgr_->get_class(class_name);
        if (!cd) return;
        std::string ctor_name = "ctor_" + std::to_string(args.size());
        if (cd->find_method(ctor_name)) {
            oop_mgr_->emit_call_method(builder_, obj_ptr, class_name, ctor_name, args);
        } else if (args.empty() && cd->find_method("ctor")) {
            oop_mgr_->emit_call_method(builder_, obj_ptr, class_name, "ctor", {});
        }
    }

    struct PendingCtorInit {
        std::string target_name;
        std::vector<std::pair<size_t, size_t>> arg_spans;
    };

    struct PendingMethod {
        std::string name;
        ir::IRType* ret_type = nullptr;
        CppTypeQual ret_qual;
        std::vector<ir::IRType*> param_types;
        std::vector<std::string> param_names;
        std::vector<CppTypeQual> param_quals;
        std::vector<std::string> param_struct_names;
        std::vector<bool> param_is_vec;
        std::vector<ir::IRType*> param_vec_elem_types;
        std::vector<std::string> param_vec_elem_structs;
        size_t body_start_pos = 0;
        size_t body_end_pos = 0;
        bool is_dtor = false;
        bool is_ctor = false;
        bool is_virtual = false;
        bool is_static = false;
        bool is_const = false;
        bool is_decl = false;
        std::vector<PendingCtorInit> ctor_inits;
    };

    bool ASTLowerer::parse_struct_definition(std::string& error, bool is_packed,
                                             bool is_extern_cpp, bool is_export_cpp) {
        bool is_class = (advance().text == "class"); // consume 'struct' or 'class'
        if (peek().kind != TOK_IDENT) {
            error = "Line " + std::to_string(peek().span.line) + ": Expected " + (is_class ? "class" : "struct") + " name!";
            return false;
        }
        std::string raw_struct_name = advance().text;
        std::string struct_name = qualify_name(raw_struct_name);
        cpp_class_aliases_[raw_struct_name] = struct_name;
        cpp_class_aliases_[struct_name] = struct_name;
        auto parse_base_name = [&]() -> std::string {
            std::string b = advance().text;
            while (match(TOK_COLON_COLON)) {
                if (peek().kind == TOK_IDENT) b += "::" + advance().text;
            }
            std::string rb = resolve_class_name(b);
            return rb.empty() ? b : rb;
        };
        std::string base_class = "";
        std::vector<std::string> base_classes;
        if (match(TOK_COLON)) {
            if (peek().kind == TOK_IDENT &&
                (peek().text == "public" || peek().text == "private" || peek().text == "protected")) {
                advance();
            }
            if (peek().kind == TOK_IDENT) {
                base_class = parse_base_name();
                base_classes.push_back(base_class);
            }
            while (match(TOK_COMMA)) {
                if (peek().kind == TOK_IDENT &&
                    (peek().text == "public" || peek().text == "private" || peek().text == "protected")) {
                    advance();
                }
                if (peek().kind == TOK_IDENT) {
                    base_classes.push_back(parse_base_name());
                }
            }
        } else if (match_ident("extends")) {
            if (peek().kind == TOK_IDENT) {
                base_class = parse_base_name();
                base_classes.push_back(base_class);
            }
        }
        if (match_ident("implements")) {
            if (peek().kind == TOK_IDENT) (void)parse_base_name();
            while (match(TOK_COMMA)) {
                if (peek().kind == TOK_IDENT) (void)parse_base_name();
            }
        }
        if (!base_class.empty()) {
            class_base_names_[struct_name] = base_class;
        }
        if (!consume(TOK_LBRACE, "Expected '{' after name!", error)) return false;

        if (oop_mgr_) {
            if (is_class) {
                oop_mgr_->begin_class(struct_name, base_classes);
            } else {
                oop_mgr_->begin_struct(struct_name, is_packed);
            }
            oop_mgr_->set_current_class_linkage(build_namespace_scopes(), struct_name, is_extern_cpp, is_export_cpp);
        }

        std::vector<ir::IRType*> field_types;
        std::vector<std::string> field_names;
        std::vector<PendingMethod> pending_methods;
        std::vector<FieldDefaultInit> field_defaults;
        bool has_ctor_0 = false;

        auto parse_param_list_common = [&](std::vector<ir::IRType*>& p_types,
                                           std::vector<std::string>& p_names,
                                           std::vector<CppTypeQual>& p_quals,
                                           std::vector<std::string>& p_snames,
                                           std::vector<bool>& p_ivecs,
                                           std::vector<ir::IRType*>& p_velems,
                                           std::vector<std::string>& p_vestructs) -> bool {
            if (peek().kind == TOK_RPAREN || peek().kind == TOK_EOF) return true;
            while (true) {
                ir::IRType* ptype = ctx_.get_i64_type();
                std::string p_struct_name;
                bool p_is_vec = false;
                bool p_is_eptr = false;
                bool p_is_vol = false;
                ir::IRType* p_velem = nullptr;
                std::string p_vestruct, p_tname;
                CppTypeQual p_qual;
                if (is_type_spec_start() || (peek().kind == TOK_IDENT && is_var_keyword(peek().text))) {
                    if (!parse_ir_type_spec(ptype, p_tname, p_struct_name, p_is_eptr, p_is_vol,
                                            p_is_vec, p_velem, p_vestruct, &p_qual, error)) {
                        return false;
                    }
                    (void)p_is_vol;
                    if (!p_is_eptr && !p_is_vec && !p_struct_name.empty() && oop_mgr_ && oop_mgr_->has_class(p_struct_name)) {
                        ptype = ctx_.get_ptr_type(ptype);
                    }
                }
                if (ptype && ptype->is_void() && !p_is_eptr && peek().kind == TOK_RPAREN) {
                    break;
                }
                std::string pname;
                if (peek().kind == TOK_IDENT) {
                    pname = advance().text;
                } else if (peek().kind == TOK_COMMA || peek().kind == TOK_RPAREN) {
                    pname = "__param_" + std::to_string(p_names.size());
                } else {
                    error = "Line " + std::to_string(peek().span.line) + ": Expected parameter name!";
                    return false;
                }
                p_types.push_back(ptype);
                p_names.push_back(pname);
                p_quals.push_back(p_qual);
                p_snames.push_back(p_struct_name);
                p_ivecs.push_back(p_is_vec);
                p_velems.push_back(p_velem);
                p_vestructs.push_back(p_vestruct);
                if (!match(TOK_COMMA)) break;
            }
            return true;
        };

        while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
            if (match(TOK_SEMI)) continue;

            // Access section labels: public:, private:, protected:
            if (peek().kind == TOK_IDENT &&
                (peek().text == "public" || peek().text == "private" || peek().text == "protected") &&
                peek(1).kind == TOK_COLON) {
                advance();
                advance();
                continue;
            }

            // Inline member modifiers: public, private, protected, final, virtual, override, static, inline
            bool is_virtual_mod = false;
            bool is_override_mod = false;
            bool is_static_mod = false;
            while (peek().kind == TOK_IDENT &&
                   (peek().text == "public" || peek().text == "private" || peek().text == "protected" ||
                    peek().text == "final" || peek().text == "virtual" || peek().text == "override" ||
                    peek().text == "static" || peek().text == "inline")) {
                std::string mod = advance().text;
                if (mod == "virtual") is_virtual_mod = true;
                if (mod == "override") { is_override_mod = true; is_virtual_mod = true; }
                if (mod == "static") is_static_mod = true;
            }

            // Destructor: ~StructName() { ... } or ~StructName();
            if (match(TOK_TILDE)) {
                if (peek().kind != TOK_IDENT) {
                    error = "Line " + std::to_string(peek().span.line) + ": Expected destructor name after '~'!";
                    return false;
                }
                std::string dname = advance().text;
                if (dname != raw_struct_name) {
                    error = "Line " + std::to_string(peek().span.line) + ": Destructor name '~" + dname + "' does not match struct '" + raw_struct_name + "'!";
                    return false;
                }
                if (!consume(TOK_LPAREN, "Expected '(' in destructor declaration!", error)) return false;
                if (!consume(TOK_RPAREN, "Destructor cannot take parameters!", error)) return false;
                while (peek().kind == TOK_IDENT &&
                       (peek().text == "override" || peek().text == "final" || peek().text == "noexcept" || peek().text == "const")) {
                    if (peek().text == "override") is_virtual_mod = true;
                    advance();
                }

                size_t body_start = 0;
                size_t body_end = 0;
                bool is_decl = false;
                if (match(TOK_SEMI)) {
                    is_decl = true;
                } else {
                    if (!consume(TOK_LBRACE, "Expected '{' or ';' at destructor declaration!", error)) return false;
                    body_start = pos_;
                    int brace_depth = 1;
                    while (brace_depth > 0 && peek().kind != TOK_EOF) {
                        if (peek().kind == TOK_LBRACE) brace_depth++;
                        else if (peek().kind == TOK_RBRACE) {
                            brace_depth--;
                            if (brace_depth == 0) break;
                        }
                        advance();
                    }
                    body_end = pos_;
                    consume(TOK_RBRACE, "Expected '}' closing destructor body!", error);
                }

                PendingMethod dm;
                dm.name = "dtor";
                dm.ret_type = ctx_.get_void_type();
                dm.body_start_pos = body_start;
                dm.body_end_pos = body_end;
                dm.is_dtor = true;
                dm.is_virtual = is_virtual_mod;
                dm.is_decl = is_decl || is_extern_cpp;
                pending_methods.push_back(std::move(dm));
                if (oop_mgr_) {
                    oop_mgr_->add_destructor(is_virtual_mod);
                }
                continue;
            }

            // Constructor: ClassName(params...) [: member(val), ...] { ... } or ;
            if (peek().kind == TOK_IDENT && peek().text == raw_struct_name && peek(1).kind == TOK_LPAREN) {
                advance(); // ClassName
                advance(); // '('
                std::vector<ir::IRType*> param_types;
                std::vector<std::string> param_names;
                std::vector<CppTypeQual> param_quals;
                std::vector<std::string> param_struct_names;
                std::vector<bool> param_is_vec;
                std::vector<ir::IRType*> param_vec_elem_types;
                std::vector<std::string> param_vec_elem_structs;
                if (!parse_param_list_common(param_types, param_names, param_quals, param_struct_names,
                                             param_is_vec, param_vec_elem_types, param_vec_elem_structs)) {
                    return false;
                }
                if (!consume(TOK_RPAREN, "Expected ')' closing constructor parameters!", error)) return false;

                std::vector<PendingCtorInit> ctor_inits;
                if (match(TOK_COLON)) {
                    while (peek().kind == TOK_IDENT) {
                        PendingCtorInit ci;
                        ci.target_name = advance().text;
                        if (match(TOK_LPAREN)) {
                            while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                                size_t astart = pos_;
                                int pdepth = 0, bdepth = 0;
                                while (peek().kind != TOK_EOF) {
                                    if (peek().kind == TOK_LPAREN || peek().kind == TOK_LBRACKET || peek().kind == TOK_LBRACE) pdepth++;
                                    else if (peek().kind == TOK_RPAREN || peek().kind == TOK_RBRACKET || peek().kind == TOK_RBRACE) {
                                        if (pdepth == 0) break;
                                        pdepth--;
                                    } else if (peek().kind == TOK_COMMA && pdepth == 0 && bdepth == 0) {
                                        break;
                                    }
                                    advance();
                                }
                                size_t aend = pos_;
                                if (aend > astart) ci.arg_spans.push_back({astart, aend});
                                if (!match(TOK_COMMA)) break;
                            }
                            consume(TOK_RPAREN, "Expected ')' in member initializer!", error);
                        }
                        ctor_inits.push_back(std::move(ci));
                        if (!match(TOK_COMMA)) break;
                    }
                }

                size_t body_start = 0;
                size_t body_end = 0;
                bool is_decl = false;
                if (match(TOK_SEMI)) {
                    is_decl = true;
                } else {
                    if (!consume(TOK_LBRACE, "Expected '{' or ';' at constructor declaration!", error)) return false;
                    body_start = pos_;
                    int brace_depth = 1;
                    while (brace_depth > 0 && peek().kind != TOK_EOF) {
                        if (peek().kind == TOK_LBRACE) brace_depth++;
                        else if (peek().kind == TOK_RBRACE) {
                            brace_depth--;
                            if (brace_depth == 0) break;
                        }
                        advance();
                    }
                    body_end = pos_;
                    consume(TOK_RBRACE, "Expected '}' closing constructor body!", error);
                }

                std::string ctor_name = "ctor_" + std::to_string(param_types.size());
                if (param_types.empty()) has_ctor_0 = true;
                PendingMethod cm;
                cm.name = ctor_name;
                cm.ret_type = ctx_.get_void_type();
                cm.param_types = param_types;
                cm.param_names = param_names;
                cm.param_quals = param_quals;
                cm.param_struct_names = param_struct_names;
                cm.param_is_vec = param_is_vec;
                cm.param_vec_elem_types = param_vec_elem_types;
                cm.param_vec_elem_structs = param_vec_elem_structs;
                cm.body_start_pos = body_start;
                cm.body_end_pos = body_end;
                cm.is_ctor = true;
                cm.is_decl = is_decl || is_extern_cpp;
                cm.ctor_inits = std::move(ctor_inits);
                pending_methods.push_back(std::move(cm));
                if (oop_mgr_) {
                    oop_mgr_->add_method(ctor_name, ctx_.get_void_type(), param_types, param_names,
                                         false, false, false, false, is_decl || is_extern_cpp, {}, param_quals);
                }
                continue;
            }

            if (peek().kind == TOK_IDENT && (peek(1).kind == TOK_COLON || peek(1).kind == TOK_ASSIGN)) {
                std::string mname = advance().text;
                advance(); // ':' or '='
                ir::IRType* ftype = ctx_.get_i64_type();
                CppTypeQual fqual;
                if (is_type_spec_start()) {
                    std::string ftn, fsn, fves;
                    ir::IRType* fve = nullptr;
                    bool feptr = false, fvol = false, fvec = false;
                    if (!parse_ir_type_spec(ftype, ftn, fsn, feptr, fvol, fvec, fve, fves, &fqual, error)) return false;
                    if (fvec && !feptr && oop_mgr_) {
                        oop_mgr_->add_destructor();
                    }
                }
                field_types.push_back(ftype);
                field_names.push_back(mname);
                if (oop_mgr_) oop_mgr_->add_field(mname, ftype, fqual);
                match(TOK_COMMA);
                match(TOK_SEMI);
                continue;
            }
            if (is_type_spec_start() || (peek().kind == TOK_IDENT && is_var_keyword(peek().text))) {
                ir::IRType* ftype = nullptr;
                std::string ftn, fsn, fves;
                ir::IRType* fve = nullptr;
                CppTypeQual fqual;
                bool field_is_ptr = false, fvol = false, fvec = false;
                if (!parse_ir_type_spec(ftype, ftn, fsn, field_is_ptr, fvol, fvec, fve, fves, &fqual, error)) return false;
                (void)fvol;
                if (fvec && !field_is_ptr && oop_mgr_) {
                    oop_mgr_->add_destructor();
                }
                if (peek().kind != TOK_IDENT) {
                    error = "Line " + std::to_string(peek().span.line) + ": Expected field or method name!";
                    return false;
                }
                std::string mname = advance().text;

                if (peek().kind == TOK_LPAREN) {
                    advance(); // '('
                    std::vector<ir::IRType*> param_types;
                    std::vector<std::string> param_names;
                    std::vector<CppTypeQual> param_quals;
                    std::vector<std::string> param_struct_names;
                    std::vector<bool> param_is_vec;
                    std::vector<ir::IRType*> param_vec_elem_types;
                    std::vector<std::string> param_vec_elem_structs;
                    if (!parse_param_list_common(param_types, param_names, param_quals, param_struct_names,
                                                 param_is_vec, param_vec_elem_types, param_vec_elem_structs)) {
                        return false;
                    }
                    if (!consume(TOK_RPAREN, "Expected ')' closing method parameters!", error)) return false;
                    bool is_const_mod = false;
                    while (peek().kind == TOK_IDENT &&
                           (peek().text == "const" || peek().text == "override" ||
                            peek().text == "final" || peek().text == "noexcept")) {
                        if (peek().text == "const") is_const_mod = true;
                        if (peek().text == "override") { is_override_mod = true; is_virtual_mod = true; }
                        advance();
                    }

                    size_t body_start = 0;
                    size_t body_end = 0;
                    bool is_decl = false;
                    if (match(TOK_SEMI)) {
                        is_decl = true;
                    } else {
                        if (!consume(TOK_LBRACE, "Expected '{' or ';' at method declaration!", error)) return false;
                        body_start = pos_;
                        int brace_depth = 1;
                        while (brace_depth > 0 && peek().kind != TOK_EOF) {
                            if (peek().kind == TOK_LBRACE) brace_depth++;
                            else if (peek().kind == TOK_RBRACE) {
                                brace_depth--;
                                if (brace_depth == 0) break;
                            }
                            advance();
                        }
                        body_end = pos_;
                        consume(TOK_RBRACE, "Expected '}' closing method body!", error);
                    }

                    PendingMethod pm;
                    pm.name = mname;
                    pm.ret_type = ftype;
                    pm.ret_qual = fqual;
                    pm.param_types = param_types;
                    pm.param_names = param_names;
                    pm.param_quals = param_quals;
                    pm.param_struct_names = param_struct_names;
                    pm.param_is_vec = param_is_vec;
                    pm.param_vec_elem_types = param_vec_elem_types;
                    pm.param_vec_elem_structs = param_vec_elem_structs;
                    pm.body_start_pos = body_start;
                    pm.body_end_pos = body_end;
                    pm.is_virtual = is_virtual_mod;
                    pm.is_static = is_static_mod;
                    pm.is_const = is_const_mod;
                    pm.is_decl = is_decl || is_extern_cpp;
                    pending_methods.push_back(std::move(pm));
                    if (oop_mgr_) {
                        oop_mgr_->add_method(mname, ftype, param_types, param_names,
                                             is_virtual_mod, is_override_mod, is_static_mod,
                                             is_const_mod, is_decl || is_extern_cpp, fqual, param_quals);
                    }
                } else {
                    if (match(TOK_ASSIGN)) {
                        size_t dstart = pos_;
                        int depth = 0;
                        while (peek().kind != TOK_EOF) {
                            if (peek().kind == TOK_LPAREN || peek().kind == TOK_LBRACKET || peek().kind == TOK_LBRACE) depth++;
                            else if (peek().kind == TOK_RPAREN || peek().kind == TOK_RBRACKET || peek().kind == TOK_RBRACE) {
                                if (depth == 0) break;
                                depth--;
                            } else if (peek().kind == TOK_SEMI && depth == 0) {
                                break;
                            }
                            advance();
                        }
                        size_t dend = pos_;
                        if (dend > dstart) field_defaults.push_back({ mname, dstart, dend });
                    }
                    match(TOK_SEMI);
                    if (!ftype->is_struct() && !ftype->is_pointer() && ftype->is_i64() &&
                        (mname == "name" || mname == "title" || mname == "msg" || mname == "text" || mname == "path" || mname == "str")) {
                        ftype = ctx_.get_ptr_type(ctx_.get_i8_type());
                    }
                    field_types.push_back(ftype);
                    field_names.push_back(mname);
                    if (oop_mgr_) {
                        oop_mgr_->add_field(mname, ftype, fqual);
                    }
                }
            } else {
                advance();
            }
        }
        consume(TOK_RBRACE, "Expected '}' closing struct definition!", error);
        match(TOK_SEMI);

        class_field_defaults_[struct_name] = field_defaults;
        bool has_base_ctor_0 = false;
        if (!base_class.empty() && oop_mgr_) {
            const auto* bcd = oop_mgr_->get_class(base_class);
            if (bcd && (bcd->find_method("ctor_0") || bcd->find_method("ctor"))) has_base_ctor_0 = true;
        }
        if (oop_mgr_ && !is_extern_cpp && !has_ctor_0 && (!field_defaults.empty() || has_base_ctor_0)) {
            PendingMethod sc;
            sc.name = "ctor_0";
            sc.ret_type = ctx_.get_void_type();
            sc.is_ctor = true;
            pending_methods.push_back(std::move(sc));
            oop_mgr_->add_method("ctor_0", ctx_.get_void_type(), {}, {}, false, false);
        }

        if (oop_mgr_) {
            oop_mgr_->finalize_class();
        } else {
            ctx_.get_struct_type(struct_name, field_types, field_names, is_packed);
        }

        std::vector<ir::IRFunction*> method_fns;
        method_fns.reserve(pending_methods.size());
        for (const auto& pm : pending_methods) {
            ir::IRFunction* fn = nullptr;
            if (oop_mgr_) {
                fn = oop_mgr_->create_method_function(struct_name, pm.name);
            }
            if (!fn) {
                std::string mangled = pm.is_dtor ? (struct_name + "__dtor") : (struct_name + "_" + pm.name);
                fn = module_.create_function(mangled, pm.ret_type);
                ir::IRType* st_t = (oop_mgr_ && oop_mgr_->get_class(struct_name))
                    ? oop_mgr_->get_class(struct_name)->ir_struct_type
                    : ctx_.get_struct_type(struct_name, field_types, field_names, is_packed);
                if (!pm.is_static) {
                    ir::IRType* this_t = ctx_.get_ptr_type(st_t);
                    fn->add_argument("this", this_t);
                }
                for (size_t i = 0; i < pm.param_types.size(); ++i) {
                    fn->add_argument(pm.param_names[i], pm.param_types[i]);
                }
            }
            method_fns.push_back(fn);
        }

        bool generated_explicit_dtor = false;
        for (size_t mi = 0; mi < pending_methods.size(); ++mi) {
            const auto& pm = pending_methods[mi];
            if (pm.is_dtor) generated_explicit_dtor = true;
            ir::IRFunction* fn = method_fns[mi];
            if (pm.is_decl || is_extern_cpp) {
                if (fn) fn->is_declaration = true;
                continue;
            }

            ir::IRFunction* prev_fn = builder_.get_function();
            std::string prev_dtor_struct = current_dtor_struct_;
            std::string prev_class_ctx = current_class_context_;
            builder_.set_function(fn);
            if (pm.is_dtor) current_dtor_struct_ = struct_name;
            current_class_context_ = struct_name;
            scopes_.clear();
            expr_array_elem_types_.clear();
            expr_array_elem_structs_.clear();
            push_scope();

            ir::BasicBlock* entry_bb = builder_.create_block("entry");
            builder_.set_insert_point(entry_bb);

            ir::ValueId this_alloca = 0;
            size_t arg_start = 0;
            if (!pm.is_static && !fn->arguments.empty()) {
                this_alloca = builder_.create_alloca(fn->arguments[0].type, 1, 0, "this");
                builder_.create_store(fn->arguments[0].id, this_alloca);
                declare_var("this", this_alloca, fn->arguments[0].type, struct_name, false);
                arg_start = 1;
            }

            for (size_t i = arg_start; i < fn->arguments.size(); ++i) {
                ir::ValueId p_alloca = builder_.create_alloca(fn->arguments[i].type, 1, 0, fn->arguments[i].name);
                builder_.create_store(fn->arguments[i].id, p_alloca);
                size_t pi = i - arg_start;
                std::string sname = (pi < pm.param_struct_names.size()) ? pm.param_struct_names[pi] : "";
                bool pvec = (pi < pm.param_is_vec.size()) ? pm.param_is_vec[pi] : false;
                ir::IRType* pve = (pi < pm.param_vec_elem_types.size()) ? pm.param_vec_elem_types[pi] : nullptr;
                std::string pves = (pi < pm.param_vec_elem_structs.size()) ? pm.param_vec_elem_structs[pi] : "";
                declare_var(fn->arguments[i].name, p_alloca, fn->arguments[i].type, sname, false, pvec, pve, pves);
                if (pi < pm.param_quals.size() && pm.param_quals[pi].ref_kind != 0) {
                    if (VarBinding* vb = lookup_var_mut(fn->arguments[i].name)) vb->is_reference = true;
                }
            }

            size_t saved_pos = pos_;
            if (pm.is_ctor && oop_mgr_) {
                ir::ValueId this_val = builder_.create_load(this_alloca, "this_ctor");
                for (const auto& bname : base_classes) {
                    uint64_t boff = 0;
                    if (oop_mgr_) {
                        if (const auto* cd = oop_mgr_->get_class(struct_name)) {
                            auto boit = cd->base_offsets.find(bname);
                            if (boit != cd->base_offsets.end()) boff = boit->second;
                        }
                    }
                    ir::ValueId base_this = this_val;
                    if (boff != 0 && oop_mgr_ && oop_mgr_->get_memory_manager()) {
                        ir::ValueId off_c = builder_.create_const_i64(static_cast<int64_t>(boff));
                        base_this = oop_mgr_->get_memory_manager()->emit_ptr_add(builder_, this_val, off_c, "base_subobj");
                    }
                    bool explicit_base_ctor = false;
                    for (const auto& ci : pm.ctor_inits) {
                        if (ci.target_name == bname) {
                            explicit_base_ctor = true;
                            std::vector<ir::ValueId> bargs;
                            for (const auto& span : ci.arg_spans) {
                                pos_ = span.first;
                                ir::ValueId av = parse_expression(error);
                                if (av == ir::kInvalidValueId) { pos_ = saved_pos; current_dtor_struct_ = prev_dtor_struct; current_class_context_ = prev_class_ctx; return false; }
                                bargs.push_back(av);
                            }
                            emit_ctor_call(base_this, bname, bargs);
                            break;
                        }
                    }
                    if (!explicit_base_ctor) {
                        emit_ctor_call(base_this, bname, {});
                    }
                }
                if (oop_mgr_) {
                    const auto* cd = oop_mgr_->get_class(struct_name);
                    if (cd && cd->has_vtable) {
                        oop_mgr_->emit_vtable_init(builder_, this_val, struct_name);
                    }
                }
                for (const auto& fdef : field_defaults) {
                    pos_ = fdef.expr_start;
                    ir::ValueId dv = parse_expression(error);
                    if (dv == ir::kInvalidValueId) { pos_ = saved_pos; current_dtor_struct_ = prev_dtor_struct; current_class_context_ = prev_class_ctx; return false; }
                    const auto* cd = oop_mgr_->get_class(struct_name);
                    if (cd) {
                        auto fit = cd->field_indices.find(fdef.field_name);
                        if (fit != cd->field_indices.end()) {
                            dv = coerce_type(dv, cd->fields[fit->second].type);
                            oop_mgr_->emit_store_field(builder_, this_val, struct_name, fdef.field_name, dv);
                        }
                    }
                }
                for (const auto& ci : pm.ctor_inits) {
                    if (!base_class.empty() && ci.target_name == base_class) continue;
                    const auto* cd = oop_mgr_->get_class(struct_name);
                    if (!cd) continue;
                    auto fit = cd->field_indices.find(ci.target_name);
                    if (fit == cd->field_indices.end()) continue;
                    const auto& fld = cd->fields[fit->second];
                    std::vector<ir::ValueId> fargs;
                    for (const auto& span : ci.arg_spans) {
                        pos_ = span.first;
                        ir::ValueId av = parse_expression(error);
                        if (av == ir::kInvalidValueId) { pos_ = saved_pos; current_dtor_struct_ = prev_dtor_struct; current_class_context_ = prev_class_ctx; return false; }
                        fargs.push_back(av);
                    }
                    if (fld.type && fld.type->is_struct() && oop_mgr_->has_class(fld.type->struct_name) && !vec_struct_meta_.count(fld.type->struct_name)) {
                        ir::ValueId fptr = oop_mgr_->emit_field_gep(builder_, this_val, struct_name, ci.target_name);
                        emit_ctor_call(fptr, fld.type->struct_name, fargs);
                    } else if (!fargs.empty()) {
                        ir::ValueId fv = coerce_type(fargs[0], fld.type);
                        oop_mgr_->emit_store_field(builder_, this_val, struct_name, ci.target_name, fv);
                    }
                }
            }

            if (pm.body_end_pos > pm.body_start_pos) {
                pos_ = pm.body_start_pos;
                while (pos_ < pm.body_end_pos && peek().kind != TOK_EOF) {
                    if (!parse_statement(error)) {
                        pos_ = saved_pos;
                        current_dtor_struct_ = prev_dtor_struct;
                        current_class_context_ = prev_class_ctx;
                        return false;
                    }
                }
            }
            pos_ = saved_pos;

            ir::BasicBlock* cur_bb = builder_.get_insert_block();
            if (cur_bb && !cur_bb->has_terminator()) {
                pop_scope(true);
                if (pm.is_dtor) {
                    ir::ValueId this_val = builder_.create_load(this_alloca, "this_dtor");
                    emit_struct_field_dtors(this_val, struct_name);
                }
                cur_bb = builder_.get_insert_block();
                if (cur_bb && !cur_bb->has_terminator()) {
                    if (pm.ret_type->is_void()) {
                        builder_.create_ret_void();
                    } else {
                        ir::ValueId def_ret = builder_.create_const_int(pm.ret_type, 0);
                        builder_.create_ret(def_ret);
                    }
                }
            } else {
                pop_scope(false);
            }

            fn->rebuild_cfg();
            current_dtor_struct_ = prev_dtor_struct;
            current_class_context_ = prev_class_ctx;
            builder_.set_function(prev_fn);
        }

        if (!generated_explicit_dtor && !is_extern_cpp && oop_mgr_) {
            const auto* cd = oop_mgr_->get_class(struct_name);
            if (cd && cd->has_destructor) {
                ir::IRFunction* fn = oop_mgr_->create_method_function(struct_name, "dtor");
                if (fn) {
                    ir::IRFunction* prev_fn = builder_.get_function();
                    builder_.set_function(fn);
                    ir::BasicBlock* entry_bb = builder_.create_block("entry");
                    builder_.set_insert_point(entry_bb);
                    emit_struct_field_dtors(fn->arguments[0].id, struct_name);
                    ir::BasicBlock* cur_bb = builder_.get_insert_block();
                    if (cur_bb && !cur_bb->has_terminator()) {
                        builder_.create_ret_void();
                    }
                    fn->rebuild_cfg();
                    builder_.set_function(prev_fn);
                }
            }
        }

        return true;
    }

    bool ASTLowerer::parse_function(std::string& error, bool is_extern_c, bool is_export_c,
                                    bool is_extern_cpp, bool is_export_cpp) {
        ir::IRType* ret_type = nullptr;
        std::string ret_tn, ret_sn, ret_ves;
        ir::IRType* ret_ve = nullptr;
        CppTypeQual ret_qual;
        bool ret_eptr = false, ret_vol = false, ret_ivec = false;
        if (!parse_ir_type_spec(ret_type, ret_tn, ret_sn, ret_eptr, ret_vol, ret_ivec, ret_ve, ret_ves, &ret_qual, error)) {
            return false;
        }
        (void)ret_sn; (void)ret_vol; (void)ret_ivec; (void)ret_ve; (void)ret_ves;

        std::string raw_fn_name = advance().text;
        std::string qualified_name = (is_extern_c || is_export_c) ? raw_fn_name : qualify_name(raw_fn_name);
        std::string mangled_name = (is_extern_c || is_export_c)
            ? raw_fn_name
            : ((is_extern_cpp || is_export_cpp) ? qualified_name : grass::sema::GrassSema::mangleName(qualified_name));

        if (is_extern_c) extern_c_funcs_.insert(raw_fn_name);
        if (is_export_c) export_c_funcs_.insert(raw_fn_name);

        if (!consume(TOK_LPAREN, "Expected '(' in function signature!", error)) return false;

        struct ParamInfo {
            std::string name;
            ir::IRType* type;
            std::string struct_name;
            bool is_vec = false;
            bool is_volatile = false;
            bool is_unsigned = false;
            bool is_pointee_unsigned = false;
            bool is_reference = false;
            ir::IRType* vec_elem_t = nullptr;
            std::string vec_elem_struct;
            CppTypeQual qual;
        };
        std::vector<ParamInfo> params;
        bool is_variadic = false;

        if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
            while (true) {
                if (match(TOK_ELLIPSIS)) {
                    is_variadic = true;
                    break;
                }
                ir::IRType* ptype = ctx_.get_i64_type();
                std::string struct_name = "";
                bool p_is_vec = false;
                bool p_is_vol = false;
                bool p_is_eptr = false;
                ir::IRType* p_velem = nullptr;
                std::string p_vestruct, p_tname;
                CppTypeQual p_qual;
                if (is_type_spec_start() || (peek().kind == TOK_IDENT && is_var_keyword(peek().text))) {
                    if (!parse_ir_type_spec(ptype, p_tname, struct_name, p_is_eptr, p_is_vol, p_is_vec, p_velem, p_vestruct, &p_qual, error)) {
                        return false;
                    }
                    if (!p_is_eptr && !p_is_vec && !struct_name.empty() && oop_mgr_ && oop_mgr_->has_class(struct_name) &&
                        !is_extern_cpp && !is_export_cpp) {
                        ptype = ctx_.get_ptr_type(ptype);
                    }
                }
                if (ptype && ptype->is_void() && !p_is_eptr && peek().kind == TOK_RPAREN) {
                    break;
                }
                std::string pname;
                if (peek().kind == TOK_IDENT) {
                    pname = advance().text;
                } else if (peek().kind == TOK_COMMA || peek().kind == TOK_RPAREN) {
                    pname = "__arg_" + std::to_string(params.size());
                } else {
                    error = "Line " + std::to_string(peek().span.line) + ": Expected parameter name!";
                    return false;
                }
                bool p_is_unsigned = !p_is_eptr && is_unsigned_type_name(p_tname);
                bool p_is_pt_unsigned = p_is_eptr && is_unsigned_type_name(p_tname);
                params.push_back({ pname, ptype, struct_name, p_is_vec, p_is_vol, p_is_unsigned, p_is_pt_unsigned,
                                   p_qual.ref_kind != 0, p_velem, p_vestruct, p_qual });
                if (!match(TOK_COMMA)) break;
            }
        }
        if (!consume(TOK_RPAREN, "Expected ')' closing parameter list!", error)) return false;

        std::shared_ptr<cppabi::LoweredFunction> cpp_lowered_sp;
        if (oop_mgr_ && !is_variadic &&
            (is_extern_cpp || is_export_cpp || (ret_type && ret_type->is_struct()) || (!is_extern_c && !is_export_c && raw_fn_name != "main"))) {
            std::vector<const ir::IRType*> ptypes;
            std::vector<CppTypeQual> pquals;
            ptypes.reserve(params.size());
            pquals.reserve(params.size());
            for (const auto& p : params) {
                ptypes.push_back(p.type);
                pquals.push_back(p.qual);
            }
            auto scopes = (is_extern_cpp || is_export_cpp) ? build_namespace_scopes() : std::vector<cppabi::ScopeEntry>{};
            auto lf = oop_mgr_->abi_bridge().lower_free_function(
                raw_fn_name, ret_type, ptypes, scopes, is_variadic, &ret_qual, &pquals);
            if (is_extern_cpp || is_export_cpp) {
                mangled_name = lf.mangled_name;
                cpp_func_aliases_[qualified_name] = mangled_name;
                if (namespace_stack_.empty()) {
                    cpp_func_aliases_[raw_fn_name] = mangled_name;
                }
            } else if (is_extern_c || is_export_c || raw_fn_name == "main") {
                lf.mangled_name = mangled_name;
            }
            cpp_lowered_sp = std::make_shared<cppabi::LoweredFunction>(std::move(lf));
        }

        if (!ret_eptr && is_unsigned_type_name(ret_tn)) {
            unsigned_ret_funcs_.insert(mangled_name);
            unsigned_ret_funcs_.insert(qualified_name);
            unsigned_ret_funcs_.insert(raw_fn_name);
        } else if (ret_eptr && is_unsigned_type_name(ret_tn)) {
            unsigned_pointee_ret_funcs_.insert(mangled_name);
            unsigned_pointee_ret_funcs_.insert(qualified_name);
            unsigned_pointee_ret_funcs_.insert(raw_fn_name);
        }

        ir::IRFunction* fn = module_.get_function(mangled_name);
        if (fn && fn->is_declaration) {
            fn->return_type = ret_type;
            fn->arguments.clear();
            fn->values.clear();
            fn->next_value_id = 1;
        } else if (!fn) {
            fn = module_.create_function(mangled_name, ret_type);
        }
        fn->is_extern_c = fn->is_extern_c || is_extern_c;
        fn->is_export_c = fn->is_export_c || is_export_c;
        fn->is_extern_cpp = fn->is_extern_cpp || is_extern_cpp;
        fn->is_export_cpp = fn->is_export_cpp || is_export_cpp;
        fn->is_variadic = is_variadic;
        if (cpp_lowered_sp) {
            fn->cpp_lowered = cpp_lowered_sp;
        }
        if (fn->arguments.empty()) {
            for (const auto& p : params) {
                fn->add_argument(p.name, p.type);
            }
        }

        builder_.set_function(fn);
        scopes_.clear();
        expr_array_elem_types_.clear();
        expr_array_elem_structs_.clear();
        volatile_values_.clear();
        unsigned_values_.clear();
        unsigned_pointee_ptrs_.clear();
        push_scope();

        if (match(TOK_SEMI)) {
            fn->is_declaration = true;
            pop_scope(false);
            return true;
        }
        if (!consume(TOK_LBRACE, "Expected '{' at start of function body!", error)) return false;
        fn->is_declaration = false;

        // Если в теле функции есть UI-колбэки (on_click / on_change / every),
        // поднимаем верхнеуровневые переменные функции в .data, чтобы колбэки видели общее состояние.
        size_t body_scan_end = pos_;
        {
            int bdepth = 1;
            while (body_scan_end < tokens_.size() && bdepth > 0) {
                if (tokens_[body_scan_end].kind == TOK_LBRACE) bdepth++;
                else if (tokens_[body_scan_end].kind == TOK_RBRACE) bdepth--;
                body_scan_end++;
            }
        }
        struct PromoteScopeGuard {
            bool& flag;
            bool saved;
            ~PromoteScopeGuard() { flag = saved; }
        } promote_guard{ promote_locals_to_globals_, promote_locals_to_globals_ };
        if (function_has_ui_callbacks(pos_, body_scan_end)) {
            promote_locals_to_globals_ = true;
        }

        ir::BasicBlock* entry_bb = builder_.create_block("entry");
        builder_.set_insert_point(entry_bb);

        // Store arguments in stack allocas for SSA promotion
        for (size_t i = 0; i < params.size(); ++i) {
            ir::ValueId alloca_id = builder_.create_alloca(params[i].type, 1, 0, params[i].name);
            if (params[i].is_volatile && fn->has_value(alloca_id)) {
                mark_inst_volatile(fn->get_value(alloca_id).def_inst);
            }
            ir::IRInst* st = builder_.create_store(fn->arguments[i].id, alloca_id);
            if (params[i].is_volatile) mark_inst_volatile(st);
            declare_var(params[i].name, alloca_id, params[i].type, params[i].struct_name, false,
                        params[i].is_vec, params[i].vec_elem_t, params[i].vec_elem_struct);
            if (params[i].is_unsigned) {
                mark_val_unsigned(fn->arguments[i].id);
                if (VarBinding* vb = lookup_var_mut(params[i].name)) vb->is_unsigned = true;
            }
            if (params[i].is_pointee_unsigned) {
                mark_ptr_pointee_unsigned(fn->arguments[i].id);
                if (VarBinding* vb = lookup_var_mut(params[i].name)) vb->is_pointee_unsigned = true;
            }
            if (params[i].is_reference) {
                if (VarBinding* vb = lookup_var_mut(params[i].name)) vb->is_reference = true;
            }
            if (params[i].is_volatile) {
                if (VarBinding* vb = lookup_var_mut(params[i].name)) vb->is_volatile = true;
            }
        }

        if (mangled_name == "main" && !globals_initialized_ && !global_decls_.empty()) {
            globals_initialized_ = true;
            size_t saved_pos = pos_;
            for (const auto& gd : global_decls_) {
                VarBinding* gvb = lookup_var_mut(gd.var_name);
                if (!gvb) continue;
                if (gd.has_init && gd.init_start_pos < gd.init_end_pos) {
                    pos_ = gd.init_start_pos;
                    last_struct_name_.clear();
                    ir::ValueId init_val = parse_expression(error);
                    if (!init_val) {
                        pos_ = saved_pos;
                        return false;
                    }
                    if (gd.type_name == "take" || gd.type_name == "var" || gd.type_name == "set") {
                        ir::IRType* actual_t = builder_.get_function()->get_value(init_val).type;
                        if (actual_t && !actual_t->is_void()) gvb->type = actual_t;
                        auto arr_it = expr_array_elem_types_.find(init_val);
                        if (arr_it != expr_array_elem_types_.end()) {
                            gvb->is_array = true;
                            gvb->array_elem_type = arr_it->second;
                            if (expr_array_elem_structs_.count(init_val)) {
                                gvb->array_elem_struct = expr_array_elem_structs_[init_val];
                            }
                        }
                    } else {
                        init_val = coerce_type(init_val, gvb->type);
                    }
                    ir::ValueId gaddr = var_addr(gvb);
                    builder_.create_store(init_val, gaddr);
                }
            }
            pos_ = saved_pos;
        }

        while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
            if (!parse_statement(error)) {
                if (error.empty()) error = "Failed to parse statement in function '" + mangled_name + "' near token '" + peek().text + "' (line " + std::to_string(peek().span.line) + ")";
                return false;
            }
        }
        if (!consume(TOK_RBRACE, "Expected '}' closing function body!", error)) return false;

        // Ensure block ends with terminator
        ir::BasicBlock* current_bb = builder_.get_insert_block();
        if (current_bb && !current_bb->has_terminator()) {
            pop_scope(true);
            current_bb = builder_.get_insert_block();
            if (current_bb && !current_bb->has_terminator()) {
                if (ret_type->is_void()) {
                    builder_.create_ret_void();
                } else {
                    ir::ValueId default_ret = builder_.create_const_int(ret_type, 0);
                    builder_.create_ret(default_ret);
                }
            }
        } else {
            pop_scope(false);
        }

        fn->rebuild_cfg();
        return true;
    }

} // namespace grass::codegen
