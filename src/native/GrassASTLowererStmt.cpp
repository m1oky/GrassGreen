#include "native/GrassASTLowerer.h"
#include "frontend/GrassImport.h"
#include "frontend/GrassSema.h"
#include "baremetal/GrassASM.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace grass::codegen {

    bool ASTLowerer::parse_statement(std::string& error) {
        last_struct_name_.clear();
        if (match(TOK_SEMI)) return true;

        if (peek().kind == TOK_IDENT && (peek().text == "asm" || peek().text == "__asm__") &&
            (peek(1).kind == TOK_LBRACE || peek(1).kind == TOK_LPAREN)) {
            advance(); // asm
            std::string asm_code;
            if (match(TOK_LPAREN)) {
                while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                    if (peek().kind == TOK_STRING) {
                        if (!asm_code.empty()) asm_code += "\n";
                        asm_code += advance().text;
                    } else {
                        advance();
                    }
                    match(TOK_COMMA);
                }
                consume(TOK_RPAREN, "Expected ')' closing asm(...)", error);
                match(TOK_SEMI);
            } else if (match(TOK_LBRACE)) {
                int depth = 1;
                std::string cur_line;
                uint32_t last_line = peek().span.line;
                while (depth > 0 && peek().kind != TOK_EOF) {
                    const GrassToken& t = peek();
                    if (t.kind == TOK_LBRACE) { depth++; advance(); continue; }
                    if (t.kind == TOK_RBRACE) {
                        depth--;
                        advance();
                        if (depth == 0) break;
                        continue;
                    }
                    if (t.kind == TOK_STRING && depth == 1) {
                        if (!cur_line.empty()) {
                            if (!asm_code.empty()) asm_code += "\n";
                            asm_code += cur_line;
                            cur_line.clear();
                        }
                        if (!asm_code.empty()) asm_code += "\n";
                        asm_code += advance().text;
                        match(TOK_SEMI);
                        last_line = peek(-1).span.line;
                        continue;
                    }
                    if (t.kind == TOK_SEMI) {
                        advance();
                        if (!cur_line.empty()) {
                            if (!asm_code.empty()) asm_code += "\n";
                            asm_code += cur_line;
                            cur_line.clear();
                        }
                        last_line = peek(-1).span.line;
                        continue;
                    }
                    if (!cur_line.empty() && t.span.line != last_line) {
                        if (!asm_code.empty()) asm_code += "\n";
                        asm_code += cur_line;
                        cur_line.clear();
                    }
                    if (!cur_line.empty() && t.kind != TOK_COMMA && t.kind != TOK_COLON &&
                        cur_line.back() != '[' && t.kind != TOK_RBRACKET && cur_line.back() != ':') {
                        cur_line += ' ';
                    }
                    cur_line += t.text;
                    last_line = t.span.line;
                    advance();
                }
                if (!cur_line.empty()) {
                    if (!asm_code.empty()) asm_code += "\n";
                    asm_code += cur_line;
                }
                match(TOK_SEMI);
            }
            std::vector<uint8_t> asm_bytes;
            std::string asm_err;
            if (!asm_code.empty() && !GrassASM::assemble(asm_code, asm_bytes, asm_err)) {
                error = "Inline asm error: " + asm_err;
                return false;
            }
            builder_.create_inline_asm(asm_code, std::move(asm_bytes));
            return true;
        }

        if (match_ident("clear")) {
            if (match(TOK_LPAREN)) match(TOK_RPAREN);
            match(TOK_SEMI);
            builder_.create_call("clear", ctx_.get_void_type(), {});
            return true;
        }
        if (match_ident("not_clear")) {
            if (peek().kind == TOK_LBRACE) {
                builder_.create_call("not_clear_on", ctx_.get_void_type(), {});
                bool ok = parse_statement(error);
                builder_.create_call("not_clear_off", ctx_.get_void_type(), {});
                return ok;
            }
            if (match(TOK_LPAREN)) {
                if (peek().kind != TOK_RPAREN) parse_expression(error);
                match(TOK_RPAREN);
            }
            match(TOK_SEMI);
            builder_.create_call("not_clear_on", ctx_.get_void_type(), {});
            return true;
        }
        if (peek().kind == TOK_IDENT &&
            (peek().text == "window" || peek().text == "tabs" || peek().text == "row" ||
             peek().text == "col" || peek().text == "panel" || peek().text == "group" ||
             peek().text == "card" || peek().text == "grid" || peek().text == "vbox" ||
             peek().text == "hbox" || peek().text == "header-bar" || peek().text == "tab" ||
             peek().text == "button" || peek().text == "label" || peek().text == "slider" ||
             peek().text == "checkbox" || peek().text == "progress" || peek().text == "enter" ||
             peek().text == "clock" || peek().text == "list" || peek().text == "scroll-box") &&
            (peek(1).kind == TOK_LBRACE || peek(1).kind == TOK_STRING ||
             peek(1).kind == TOK_LPAREN || peek(1).kind == TOK_ASSIGN)) {
            bool is_win = (peek().text == "window");
            if (peek(1).kind == TOK_LPAREN && !is_win &&
                peek().text != "tabs" && peek().text != "row" && peek().text != "col" &&
                peek().text != "panel" && peek().text != "group" && peek().text != "card" &&
                peek().text != "tab") {
                // Only treat widget(params) { ... } as UI-DSL if '{' follows ')'
                size_t scan = 2;
                int pd = 1;
                while (pd > 0 && peek((int)scan).kind != TOK_EOF) {
                    if (peek((int)scan).kind == TOK_LPAREN) pd++;
                    else if (peek((int)scan).kind == TOK_RPAREN) pd--;
                    scan++;
                }
                if (peek((int)scan).kind != TOK_LBRACE) goto not_ui_dsl_block;
            }
            return lower_ui_dsl_block(is_win, error);
        }
        not_ui_dsl_block:
        if (peek().kind == TOK_IDENT && peek().text == "agent" && peek(1).kind == TOK_LBRACE) {
            advance(); advance(); // 'agent', '{'
            int depth = 1;
            while (depth > 0 && peek().kind != TOK_EOF) {
                if (peek().kind == TOK_LBRACE) depth++;
                else if (peek().kind == TOK_RBRACE) depth--;
                advance();
            }
            match(TOK_SEMI);
            return true;
        }
        if (peek().kind == TOK_IDENT && peek().text == "create_serv" && peek(1).kind == TOK_LPAREN) {
            advance(); advance(); // 'create_serv', '('
            int pdepth = 1;
            while (pdepth > 0 && peek().kind != TOK_EOF) {
                if (peek().kind == TOK_LPAREN) pdepth++;
                else if (peek().kind == TOK_RPAREN) pdepth--;
                advance();
            }
            if (peek().kind == TOK_LBRACE) {
                advance();
                int bdepth = 1;
                while (bdepth > 0 && peek().kind != TOK_EOF) {
                    if (peek().kind == TOK_LBRACE) bdepth++;
                    else if (peek().kind == TOK_RBRACE) bdepth--;
                    advance();
                }
            }
            match(TOK_SEMI);
            ir::ValueId ip_s = builder_.create_call(add_rodata_string("127.0.0.1"), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            ir::ValueId empty_s = builder_.create_call(add_rodata_string(""), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("create_serv", ctx_.get_i64_type(), { ip_s, builder_.create_const_i64(8443), empty_s, empty_s });
            return true;
        }
        if (peek().kind == TOK_IDENT && peek().text == "async" && peek(1).kind == TOK_SEMI) {
            advance();
            match(TOK_SEMI);
            return true;
        }
        if (peek().kind == TOK_IDENT && peek().text == "async" && peek(1).kind == TOK_IDENT) {
            advance();
            std::string expr_err;
            parse_expression(expr_err);
            if (!expr_err.empty()) { error = expr_err; return false; }
            match(TOK_SEMI);
            return true;
        }

        // Block { ... }
        if (match(TOK_LBRACE)) {
            push_scope();
            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                if (!parse_statement(error)) return false;
            }
            consume(TOK_RBRACE, "Expected '}' closing block!", error);
            pop_scope(true);
            return true;
        }

        // Stream Output: gout << expr << endl; or std::gout << expr << std::endl;
        bool is_stream_out = false;
        if (match_ident("gout") || match_ident("cout")) {
            is_stream_out = true;
        } else if (peek().kind == TOK_IDENT && peek().text == "std" &&
                   peek(1).kind == TOK_COLON_COLON &&
                   (peek(2).text == "gout" || peek(2).text == "cout")) {
            advance(); // std
            advance(); // ::
            advance(); // gout / cout
            is_stream_out = true;
        }

        if (is_stream_out) {
            bool prev_io = in_stream_io_;
            in_stream_io_ = true;
            while (match(TOK_SHL)) {
                bool is_endl = false;
                if (match_ident("endl")) {
                    is_endl = true;
                } else if (peek().kind == TOK_IDENT && peek().text == "std" &&
                           peek(1).kind == TOK_COLON_COLON && peek(2).text == "endl") {
                    advance(); // std
                    advance(); // ::
                    advance(); // endl
                    is_endl = true;
                }

                if (is_endl) {
                    builder_.create_call("grass_print_newline", ctx_.get_void_type(), {});
                } else if (peek().kind == TOK_STRING && peek().text == "\n" &&
                           (peek(1).kind == TOK_SHL || peek(1).kind == TOK_SEMI)) {
                    advance();
                    ir::ValueId nl_ch = builder_.create_const_int(ctx_.get_i64_type(), 10);
                    builder_.create_call("grass_print_char", ctx_.get_void_type(), { nl_ch });
                } else {
                    ir::ValueId val = parse_expression(error);
                    if (!error.empty()) {
                        in_stream_io_ = prev_io;
                        return false;
                    }
                    if (val != 0) {
                        ir::IRType* vtype = builder_.get_function()->get_value(val).type;
                        if (vtype->is_pointer()) {
                            if (vtype->element_type && vtype->element_type->is_i8()) {
                                // string / const char* / uint8*
                                ir::ValueId arg_val = coerce_type(val, ctx_.get_ptr_type());
                                builder_.create_call("grass_print_str", ctx_.get_void_type(), { arg_val });
                            } else {
                                // Pointer (T*) in hex format: 0x...
                                ir::ValueId arg_val = coerce_type(val, ctx_.get_i64_type());
                                builder_.create_call("grass_print_ptr", ctx_.get_void_type(), { arg_val });
                            }
                        } else if (vtype->is_floating_point()) {
                            ir::ValueId arg_val = coerce_type(val, ctx_.get_f64_type());
                            builder_.create_call("grass_print_double", ctx_.get_void_type(), { arg_val });
                        } else if (vtype->is_bool()) {
                            ir::ValueId arg_val = builder_.create_zext(val, ctx_.get_i64_type());
                            builder_.create_call("grass_print_bool", ctx_.get_void_type(), { arg_val });
                        } else {
                            // Integer (int, int64, int32, etc.)
                            ir::ValueId arg_val = coerce_type(val, ctx_.get_i64_type());
                            builder_.create_call("grass_print_int", ctx_.get_void_type(), { arg_val });
                        }
                    }
                }
            }
            in_stream_io_ = prev_io;
            match(TOK_SEMI);
            return true;
        }

        // Stream Input: gin >> var; or std::gin >> var;
        bool is_stream_in = false;
        if (match_ident("gin") || match_ident("cin")) {
            is_stream_in = true;
        } else if (peek().kind == TOK_IDENT && peek().text == "std" &&
                   peek(1).kind == TOK_COLON_COLON &&
                   (peek(2).text == "gin" || peek(2).text == "cin")) {
            advance(); // std
            advance(); // ::
            advance(); // gin / cin
            is_stream_in = true;
        }

        if (is_stream_in) {
            bool prev_io = in_stream_io_;
            in_stream_io_ = true;
            while (match(TOK_SHR)) {
                if (peek().kind == TOK_IDENT) {
                    std::string var_name = advance().text;
                    const VarBinding* b = lookup_var(var_name);
                    if (!b) {
                        error = "Line " + std::to_string(peek().span.line) + ": Undeclared variable '" + var_name + "' in stream input!";
                        in_stream_io_ = prev_io;
                        return false;
                    }
                    ir::ValueId read_val = builder_.create_call("grass_read_int", ctx_.get_i64_type(), {});
                    if (b->type->is_i32()) {
                        read_val = builder_.create_trunc(read_val, ctx_.get_i32_type());
                    }
                    builder_.create_store(read_val, var_addr(b));
                }
            }
            in_stream_io_ = prev_io;
            match(TOK_SEMI);
            return true;
        }

        // Local enum definition
        if (peek().kind == TOK_IDENT && peek().text == "enum") {
            return parse_enum_definition(error);
        }

        // OOP Heap Destructor: delete ptr; (keep !baremetal! delete("path") as function call)
        if (peek().kind == TOK_IDENT && peek().text == "delete" && peek(1).kind != TOK_LPAREN) {
            advance(); // 'delete'
            last_struct_name_.clear();
            ir::ValueId target_ptr = parse_expression(error);
            if (!target_ptr) return false;
            match(TOK_SEMI);
            if (oop_mgr_ && !last_struct_name_.empty() && oop_mgr_->has_class(last_struct_name_)) {
                oop_mgr_->emit_delete_object(builder_, target_ptr, last_struct_name_);
            } else {
                builder_.create_call("grass_free", ctx_.get_void_type(), { coerce_type(target_ptr, ctx_.get_ptr_type()) });
            }
            return true;
        }

        // Dynamic Vector Declaration: vec<T> v; / vector<T> v; / vec<T>* vp = &v;
        if (is_vec_type_start()) {
            ir::IRType* elem_t = nullptr;
            std::string elem_struct, vec_sname;
            ir::IRType* vst = parse_vec_ir_type(elem_t, elem_struct, vec_sname);
            bool is_explicit_ptr = false;
            ir::IRType* vtype = vst;
            while (match(TOK_STAR)) {
                vtype = ctx_.get_ptr_type(vtype);
                is_explicit_ptr = true;
            }
            while (peek().kind == TOK_IDENT) {
                std::string var_name = advance().text;
                ir::ValueId alloca_id = builder_.create_alloca(vtype, 1, 0, var_name);
                if (is_explicit_ptr) {
                    declare_var(var_name, alloca_id, vtype, vec_sname, false, true, elem_t, elem_struct);
                    if (match(TOK_ASSIGN)) {
                        ir::ValueId init_val = coerce_type(parse_expression(error), vtype);
                        if (!init_val) return false;
                        builder_.create_store(init_val, alloca_id);
                    } else {
                        builder_.create_store(builder_.create_const_int(vtype, 0), alloca_id);
                    }
                } else {
                    declare_var(var_name, alloca_id, vtype, vec_sname, true, true, elem_t, elem_struct);
                    emit_zero_struct(alloca_id, vst);
                    if (match(TOK_ASSIGN)) {
                        parse_expression(error);
                    }
                }
                if (!match(TOK_COMMA)) break;
            }
            match(TOK_SEMI);
            return true;
        }

        // Variable Declaration
        bool is_vdecl = false;
        if (is_var_keyword(peek().text) || is_type_spec_start()) {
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
            } else {
                off++;
                while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) off += 2;
            }
            while (peek(off).kind == TOK_STAR || peek(off).kind == TOK_AMP || peek(off).kind == TOK_AND ||
                   (peek(off).kind == TOK_IDENT && (peek(off).text == "const" || peek(off).text == "volatile"))) off++;
            if (peek(off).kind == TOK_IDENT) {
                is_vdecl = true;
            }
        }
        if (is_vdecl) {
            ir::IRType* vtype = nullptr;
            std::string type_name, struct_name, tmp_ves;
            ir::IRType* tmp_ve = nullptr;
            bool is_explicit_ptr = false, is_volatile_var = false, tmp_ivec = false;
            if (!parse_ir_type_spec(vtype, type_name, struct_name, is_explicit_ptr, is_volatile_var, tmp_ivec, tmp_ve, tmp_ves, error)) {
                return false;
            }
            bool is_struct_decl = !struct_name.empty();

            while (peek().kind == TOK_IDENT || peek().kind == TOK_STAR) {
                ir::IRType* cur_vtype = vtype;
                bool cur_explicit_ptr = is_explicit_ptr;
                while (match(TOK_STAR)) {
                    cur_vtype = ctx_.get_ptr_type(cur_vtype);
                    cur_explicit_ptr = true;
                }
                if (peek().kind != TOK_IDENT) break;
                std::string var_name = advance().text;

                auto has_raii_dtor = [&](const std::string& sname, bool explicit_ptr) -> bool {
                    if (explicit_ptr || sname.empty() || !oop_mgr_) return false;
                    const auto* cd = oop_mgr_->get_class(sname);
                    return cd && cd->has_destructor;
                };

                if (type_name == "take") {
                    if (!match(TOK_ASSIGN)) {
                        error = "Variable '" + var_name + "' declared with 'take' requires an explicit initializer!";
                        return false;
                    }
                    last_struct_name_.clear();
                    last_expr_is_borrowed_ptr_ = false;
                    ir::ValueId init_val = parse_expression(error);
                    if (!init_val) {
                        if (error.empty()) error = "Failed to evaluate initializer for variable '" + var_name + "'";
                        return false;
                    }
                    ir::IRType* actual_t = builder_.get_function()->get_value(init_val).type;
                    if (!actual_t || actual_t->is_void()) {
                        error = "Initializer for 'take " + var_name + "' cannot have void type!";
                        return false;
                    }
                    cur_vtype = actual_t;
                    if (cur_vtype->is_struct()) {
                        struct_name = cur_vtype->struct_name;
                    } else if (cur_vtype->is_pointer() && !last_struct_name_.empty() && oop_mgr_ && oop_mgr_->has_class(last_struct_name_)) {
                        struct_name = last_struct_name_;
                    }
                    bool is_ptr_or_borrowed = cur_vtype->is_pointer() || last_expr_is_borrowed_ptr_;
                    bool raii = has_raii_dtor(struct_name, is_ptr_or_borrowed);
                    bool is_arr = expr_array_elem_types_.count(init_val) > 0;
                    ir::IRType* arr_et = is_arr ? expr_array_elem_types_[init_val] : nullptr;
                    std::string arr_es = expr_array_elem_structs_.count(init_val) ? expr_array_elem_structs_[init_val] : "";
                    if (promote_locals_to_globals_ && scopes_.size() == 1 && (!cur_vtype || !cur_vtype->is_struct())) {
                        std::string gsym = "__grass_g_" + std::to_string(module_.data_globals_size) + "_" + var_name;
                        module_.data_globals[gsym] = module_.data_globals_size;
                        module_.data_globals_size += 8;
                        VarBinding gvb;
                        gvb.type = cur_vtype;
                        gvb.struct_type_name = struct_name;
                        gvb.is_global = true;
                        gvb.is_volatile = is_volatile_var;
                        gvb.global_sym = gsym;
                        gvb.is_array = is_arr;
                        gvb.array_elem_type = arr_et;
                        gvb.array_elem_struct = arr_es;
                        global_vars_[var_name] = gvb;
                        emit_store_maybe_volatile(init_val, var_addr(&gvb), is_volatile_var);
                    } else {
                        ir::ValueId alloca_id = builder_.create_alloca(cur_vtype, 1, 0, var_name);
                        if (is_volatile_var && builder_.get_function()->has_value(alloca_id)) {
                            mark_inst_volatile(builder_.get_function()->get_value(alloca_id).def_inst);
                        }
                        declare_var(var_name, alloca_id, cur_vtype, struct_name, raii, false, nullptr, "", is_arr, arr_et, arr_es);
                        if (is_volatile_var) {
                            if (VarBinding* vb = lookup_var_mut(var_name)) vb->is_volatile = true;
                        }
                        emit_store_maybe_volatile(init_val, alloca_id, is_volatile_var);
                    }
                } else if (is_struct_decl && !cur_explicit_ptr && match(TOK_LPAREN)) {
                    std::vector<ir::ValueId> ctor_args;
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        while (true) {
                            ir::ValueId arg = parse_expression(error);
                            if (!arg) return false;
                            ctor_args.push_back(arg);
                            if (!match(TOK_COMMA)) break;
                        }
                    }
                    if (!consume(TOK_RPAREN, "Expected ')' closing constructor arguments!", error)) return false;
                    bool raii = has_raii_dtor(struct_name, false);
                    ir::ValueId alloca_id = builder_.create_alloca(cur_vtype, 1, 0, var_name);
                    declare_var(var_name, alloca_id, cur_vtype, struct_name, raii);
                    emit_zero_struct(alloca_id, cur_vtype);
                    const auto* cd = oop_mgr_ ? oop_mgr_->get_class(struct_name) : nullptr;
                    if (cd && cd->has_vtable) {
                        oop_mgr_->emit_vtable_init(builder_, alloca_id, struct_name);
                    }
                    emit_ctor_call(alloca_id, struct_name, ctor_args);
                } else if (match(TOK_ASSIGN)) {
                    last_struct_name_.clear();
                    last_expr_is_borrowed_ptr_ = false;
                    ir::ValueId init_val = parse_expression(error);
                    if (!init_val) {
                        if (error.empty()) error = "Failed to evaluate initializer for variable '" + var_name + "'";
                        return false;
                    }
                    if (type_name == "var" || type_name == "set") {
                        ir::IRType* actual_t = builder_.get_function()->get_value(init_val).type;
                        if (actual_t && !actual_t->is_void()) {
                            cur_vtype = actual_t;
                        }
                        if (cur_vtype && cur_vtype->is_struct()) {
                            struct_name = cur_vtype->struct_name;
                        } else if (cur_vtype && cur_vtype->is_pointer() && !last_struct_name_.empty() && oop_mgr_ && oop_mgr_->has_class(last_struct_name_)) {
                            struct_name = last_struct_name_;
                        }
                    }
                    bool is_ptr_or_borrowed = cur_explicit_ptr || (cur_vtype && cur_vtype->is_pointer()) || last_expr_is_borrowed_ptr_;
                    bool raii = has_raii_dtor(struct_name, is_ptr_or_borrowed);
                    bool is_arr = expr_array_elem_types_.count(init_val) > 0;
                    ir::IRType* arr_et = is_arr ? expr_array_elem_types_[init_val] : nullptr;
                    std::string arr_es = expr_array_elem_structs_.count(init_val) ? expr_array_elem_structs_[init_val] : "";
                    if (promote_locals_to_globals_ && scopes_.size() == 1 && (!cur_vtype || !cur_vtype->is_struct())) {
                        std::string gsym = "__grass_g_" + std::to_string(module_.data_globals_size) + "_" + var_name;
                        module_.data_globals[gsym] = module_.data_globals_size;
                        module_.data_globals_size += 8;
                        VarBinding gvb;
                        gvb.type = cur_vtype;
                        gvb.struct_type_name = struct_name;
                        gvb.is_global = true;
                        gvb.is_volatile = is_volatile_var;
                        gvb.global_sym = gsym;
                        gvb.is_array = is_arr;
                        gvb.array_elem_type = arr_et;
                        gvb.array_elem_struct = arr_es;
                        global_vars_[var_name] = gvb;
                        init_val = coerce_type(init_val, cur_vtype);
                        emit_store_maybe_volatile(init_val, var_addr(&gvb), is_volatile_var);
                    } else {
                        ir::ValueId alloca_id = builder_.create_alloca(cur_vtype, 1, 0, var_name);
                        if (is_volatile_var && builder_.get_function()->has_value(alloca_id)) {
                            mark_inst_volatile(builder_.get_function()->get_value(alloca_id).def_inst);
                        }
                        declare_var(var_name, alloca_id, cur_vtype, struct_name, raii, false, nullptr, "", is_arr, arr_et, arr_es);
                        if (VarBinding* vb = lookup_var_mut(var_name)) {
                            if (is_volatile_var) vb->is_volatile = true;
                            bool is_ptr_decl = cur_explicit_ptr || (cur_vtype && cur_vtype->is_pointer());
                            if (!is_ptr_decl && (is_unsigned_type_name(type_name) ||
                                ((type_name == "var" || type_name == "set" || type_name == "auto") && is_val_unsigned(init_val)))) {
                                vb->is_unsigned = true;
                            }
                            if (is_ptr_decl && (is_unsigned_type_name(type_name) ||
                                ((type_name == "var" || type_name == "set" || type_name == "auto") && is_ptr_pointee_unsigned(init_val)))) {
                                vb->is_pointee_unsigned = true;
                            }
                        }
                        ir::IRType* init_t = builder_.get_function()->get_value(init_val).type;
                        if (cur_vtype && cur_vtype->is_struct() && init_t && (init_t->is_pointer() || init_t->is_struct())) {
                            emit_copy_struct(alloca_id, init_val, cur_vtype);
                        } else {
                            init_val = coerce_type(init_val, cur_vtype);
                            emit_store_maybe_volatile(init_val, alloca_id, is_volatile_var);
                        }
                    }
                } else {
                    bool raii = has_raii_dtor(struct_name, cur_explicit_ptr);
                    if (promote_locals_to_globals_ && scopes_.size() == 1 && (!cur_vtype || !cur_vtype->is_struct())) {
                        std::string gsym = "__grass_g_" + std::to_string(module_.data_globals_size) + "_" + var_name;
                        module_.data_globals[gsym] = module_.data_globals_size;
                        module_.data_globals_size += 8;
                        VarBinding gvb;
                        gvb.type = cur_vtype;
                        gvb.struct_type_name = struct_name;
                        gvb.is_global = true;
                        gvb.is_volatile = is_volatile_var;
                        gvb.global_sym = gsym;
                        global_vars_[var_name] = gvb;
                        ir::ValueId default_val = builder_.create_const_int(cur_vtype, 0);
                        emit_store_maybe_volatile(default_val, var_addr(&gvb), is_volatile_var);
                    } else {
                        ir::ValueId alloca_id = builder_.create_alloca(cur_vtype, 1, 0, var_name);
                        if (is_volatile_var && builder_.get_function()->has_value(alloca_id)) {
                            mark_inst_volatile(builder_.get_function()->get_value(alloca_id).def_inst);
                        }
                        declare_var(var_name, alloca_id, cur_vtype, struct_name, raii);
                        if (VarBinding* vb = lookup_var_mut(var_name)) {
                            if (is_volatile_var) vb->is_volatile = true;
                            bool is_ptr_decl = cur_explicit_ptr || (cur_vtype && cur_vtype->is_pointer());
                            if (!is_ptr_decl && is_unsigned_type_name(type_name)) vb->is_unsigned = true;
                            if (is_ptr_decl && is_unsigned_type_name(type_name)) vb->is_pointee_unsigned = true;
                        }
                        if (cur_vtype && cur_vtype->is_struct()) {
                            emit_zero_struct(alloca_id, cur_vtype);
                            if (!struct_name.empty() && !cur_explicit_ptr && oop_mgr_) {
                                const auto* cd = oop_mgr_->get_class(struct_name);
                                if (cd && cd->has_vtable) {
                                    oop_mgr_->emit_vtable_init(builder_, alloca_id, struct_name);
                                }
                                emit_ctor_call(alloca_id, struct_name, {});
                            }
                        } else {
                            ir::ValueId default_val = builder_.create_const_int(cur_vtype, 0);
                            emit_store_maybe_volatile(default_val, alloca_id, is_volatile_var);
                        }
                    }
                }
                if (!match(TOK_COMMA)) break;
            }
            match(TOK_SEMI);
            return true;
        }

        // If Statement
        if (match_ident("if") || match_ident("check")) {
            match(TOK_LPAREN);
            ir::ValueId cond = parse_expression(error);
            if (!cond) return false;
            match(TOK_RPAREN);

            ir::IRType* c_type = builder_.get_function()->get_value(cond).type;
            if (c_type && !c_type->is_bool()) {
                ir::ValueId zero = builder_.create_const_int(c_type, 0);
                cond = builder_.create_icmp_ne(cond, zero);
            }

            ir::BasicBlock* b_then = builder_.create_block("if_then");
            ir::BasicBlock* b_else = builder_.create_block("if_else");
            ir::BasicBlock* b_merge = builder_.create_block("if_merge");

            bool has_else = false;
            // Pre-check if else is coming
            // Emit branch
            builder_.create_branch(cond, b_then, b_else);

            // Then Block
            builder_.set_insert_point(b_then);
            push_scope();
            if (!parse_statement(error)) return false;
            if (!builder_.get_insert_block()->has_terminator()) {
                pop_scope(true);
                if (!builder_.get_insert_block()->has_terminator()) {
                    builder_.create_jump(b_merge);
                }
            } else {
                pop_scope(false);
            }

            // Else Block
            builder_.set_insert_point(b_else);
            if (match_ident("else")) {
                has_else = true;
                push_scope();
                if (!parse_statement(error)) return false;
                if (!builder_.get_insert_block()->has_terminator()) {
                    pop_scope(true);
                    if (!builder_.get_insert_block()->has_terminator()) {
                        builder_.create_jump(b_merge);
                    }
                } else {
                    pop_scope(false);
                }
            } else if (!builder_.get_insert_block()->has_terminator()) {
                builder_.create_jump(b_merge);
            }

            if (!has_else) {
                // Else block was just a jump to merge
                b_else->name = "if_skip";
            }

            builder_.set_insert_point(b_merge);
            return true;
        }

        // While Loop
        if (match_ident("while")) {
            match(TOK_LPAREN);
            ir::BasicBlock* b_cond = builder_.create_block("while_cond");
            ir::BasicBlock* b_body = builder_.create_block("while_body");
            ir::BasicBlock* b_exit = builder_.create_block("while_exit");

            builder_.create_jump(b_cond);

            // Condition block
            builder_.set_insert_point(b_cond);
            ir::ValueId cond = parse_expression(error);
            if (!cond) return false;
            match(TOK_RPAREN);

            ir::IRType* c_type = builder_.get_function()->get_value(cond).type;
            if (c_type && !c_type->is_bool()) {
                ir::ValueId zero = builder_.create_const_int(c_type, 0);
                cond = builder_.create_icmp_ne(cond, zero);
            }
            builder_.create_branch(cond, b_body, b_exit);

            // Body block
            size_t loop_depth = scopes_.size();
            loop_stack_.push_back({ b_cond, b_exit, loop_depth, loop_depth });
            builder_.set_insert_point(b_body);
            push_scope();
            if (!parse_statement(error)) return false;
            if (!builder_.get_insert_block()->has_terminator()) {
                pop_scope(true);
                if (!builder_.get_insert_block()->has_terminator()) {
                    builder_.create_jump(b_cond);
                }
            } else {
                pop_scope(false);
            }
            loop_stack_.pop_back();

            builder_.set_insert_point(b_exit);
            return true;
        }

        // For Loop
        if (match_ident("for")) {
            if (!consume(TOK_LPAREN, "Expected '(' in for loop!", error)) return false;

            push_scope(); // for loop init scope
            if (peek().kind != TOK_SEMI) {
                if (!parse_statement(error)) return false;
            } else {
                advance(); // skip ';'
            }

            ir::BasicBlock* b_cond = builder_.create_block("for_cond");
            ir::BasicBlock* b_body = builder_.create_block("for_body");
            ir::BasicBlock* b_step = builder_.create_block("for_step");
            ir::BasicBlock* b_exit = builder_.create_block("for_exit");

            builder_.create_jump(b_cond);

            // Cond Block
            builder_.set_insert_point(b_cond);
            ir::ValueId cond = 0;
            if (peek().kind != TOK_SEMI) {
                cond = parse_expression(error);
                if (!error.empty()) return false;
                ir::IRType* c_type = builder_.get_function()->get_value(cond).type;
                if (c_type && !c_type->is_bool()) {
                    ir::ValueId zero = builder_.create_const_int(c_type, 0);
                    cond = builder_.create_icmp_ne(cond, zero);
                }
            } else {
                cond = builder_.create_const_i1(true);
            }
            match(TOK_SEMI);
            builder_.create_branch(cond, b_body, b_exit);

            // Step Tokens Range
            size_t step_start = pos_;
            while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                advance();
            }
            size_t step_end = pos_;
            if (!consume(TOK_RPAREN, "Expected ')' closing for loop header!", error)) return false;

            // Body Block
            size_t body_depth = scopes_.size();
            loop_stack_.push_back({ b_step, b_exit, body_depth, body_depth });
            builder_.set_insert_point(b_body);
            push_scope();
            if (!parse_statement(error)) return false;
            if (!builder_.get_insert_block()->has_terminator()) {
                pop_scope(true);
                if (!builder_.get_insert_block()->has_terminator()) {
                    builder_.create_jump(b_step);
                }
            } else {
                pop_scope(false);
            }
            loop_stack_.pop_back();

            // Step Block
            builder_.set_insert_point(b_step);
            if (step_start < step_end) {
                size_t saved_pos = pos_;
                pos_ = step_start;
                std::string step_err;
                parse_expression(step_err);
                if (!step_err.empty()) {
                    error = step_err;
                    return false;
                }
                pos_ = saved_pos;
            }
            builder_.create_jump(b_cond);

            builder_.set_insert_point(b_exit);
            pop_scope(true);
            return true;
        }

        // Break / Continue
        if (match_ident("break") || match_ident("stop")) {
            match(TOK_SEMI);
            if (loop_stack_.empty()) {
                error = "Break statement outside loop!";
                return false;
            }
            emit_scopes_cleanup_to(loop_stack_.back().break_scope_depth);
            builder_.create_jump(loop_stack_.back().b_exit);
            return true;
        }

        if (match_ident("continue") || match_ident("next")) {
            match(TOK_SEMI);
            if (loop_stack_.empty()) {
                error = "Continue statement outside loop!";
                return false;
            }
            emit_scopes_cleanup_to(loop_stack_.back().continue_scope_depth);
            builder_.create_jump(loop_stack_.back().b_step);
            return true;
        }

        // Return Statement
        if (match_ident("return")) {
            if (peek().kind != TOK_SEMI) {
                ir::ValueId ret_val = parse_expression(error);
                if (!error.empty()) return false;
                ir::IRType* exp_t = builder_.get_function()->return_type;
                if (exp_t && !exp_t->is_void()) {
                    ret_val = coerce_type(ret_val, exp_t);
                }
                emit_scopes_cleanup_to(0);
                if (mem_mgr_) mem_mgr_->emit_all_cleanups(builder_);
                if (!current_dtor_struct_.empty()) {
                    const VarBinding* tv = lookup_var("this");
                    if (tv) {
                        ir::ValueId tptr = builder_.create_load(tv->alloca_id, "this_ret_dtor");
                        emit_struct_field_dtors(tptr, current_dtor_struct_);
                    }
                }
                builder_.create_ret(ret_val);
            } else {
                emit_scopes_cleanup_to(0);
                if (mem_mgr_) mem_mgr_->emit_all_cleanups(builder_);
                if (!current_dtor_struct_.empty()) {
                    const VarBinding* tv = lookup_var("this");
                    if (tv) {
                        ir::ValueId tptr = builder_.create_load(tv->alloca_id, "this_ret_dtor");
                        emit_struct_field_dtors(tptr, current_dtor_struct_);
                    }
                }
                builder_.create_ret_void();
            }
            match(TOK_SEMI);
            return true;
        }

        // Expression Statement / Assignment / Function Call
        std::string expr_err;
        parse_expression(expr_err);
        if (!expr_err.empty()) {
            error = expr_err;
            return false;
        }
        match(TOK_SEMI);
        return true;
    }

    bool ASTLowerer::function_has_ui_callbacks(size_t start_pos, size_t end_pos) const {
        size_t limit = std::min(end_pos, tokens_.size());
        for (size_t i = start_pos; i < limit; ++i) {
            if (tokens_[i].kind != TOK_IDENT) continue;
            const std::string& t = tokens_[i].text;
            if ((t == "on_click" || t == "on-click" || t == "on_change" || t == "on-change" ||
                 t == "every" || t == "on_timer" || t == "timer") &&
                i + 1 < limit &&
                (tokens_[i + 1].kind == TOK_LBRACE || tokens_[i + 1].kind == TOK_LPAREN ||
                 tokens_[i + 1].kind == TOK_NUMBER)) {
                return true;
            }
        }
        return false;
    }

    std::string ASTLowerer::extract_ui_paren_args() {
        std::string res;
        if (match(TOK_LPAREN)) {
            bool first = true;
            bool prev_minus = false;
            while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF && peek().kind != TOK_RBRACE) {
                if (peek().kind == TOK_COMMA) {
                    advance();
                    res += ", ";
                    first = true;
                    prev_minus = false;
                } else {
                    GrassToken tk = advance();
                    if (!first && !(prev_minus && tk.kind == TOK_NUMBER)) res += " ";
                    res += tk.text;
                    prev_minus = (tk.kind == TOK_MINUS && first);
                    first = false;
                }
            }
            match(TOK_RPAREN);
        } else {
            (void)(match(TOK_ASSIGN) || match(TOK_COLON));
            if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT || peek().kind == TOK_NUMBER) {
                res = advance().text;
            }
        }
        match(TOK_SEMI);
        return res;
    }

    bool ASTLowerer::lower_ui_dsl_block(bool is_window, std::string& error) {
        if (!is_window) {
            return lower_single_ui_directive(error);
        }
        advance(); // 'window'
        if (match(TOK_LPAREN)) {
            (void)extract_ui_paren_args();
        }
        builder_.create_call("gui_reset", ctx_.get_void_type(), {});
        if (gui_located_) {
            ir::ValueId loc_s = builder_.create_call(add_rodata_string("gui-located(1)"), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("gui_cmd", ctx_.get_void_type(), { loc_s });
        }
        if (!source_path_.empty()) {
            ir::ValueId src_s = builder_.create_call(add_rodata_string("source-file-hint(!!" + source_path_ + "!!)"), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("gui_cmd", ctx_.get_void_type(), { src_s });
        }
        if (uses_vdpp_ && !freestanding_) {
            ir::ValueId gpu_s = builder_.create_call(add_rodata_string("gpu"), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("gui_set_renderer", ctx_.get_void_type(), { gpu_s });
        } else if (freestanding_) {
            ir::ValueId cpu_s = builder_.create_call(add_rodata_string("cpu"), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("gui_set_renderer", ctx_.get_void_type(), { cpu_s });
        }
        if (match(TOK_LBRACE)) {
            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                if (!lower_single_ui_directive(error)) return false;
            }
            if (!consume(TOK_RBRACE, "Expected '}' closing window block!", error)) return false;
        }
        match(TOK_SEMI);
        builder_.create_call("gui_show", ctx_.get_void_type(), {});
        return true;
    }

    bool ASTLowerer::lower_single_ui_directive(std::string& error) {
        if (match(TOK_SEMI)) return true;
        if (peek().kind != TOK_IDENT) {
            advance();
            return true;
        }

        auto emit_gui_cmd = [&](const std::string& cmd_str) {
            ir::ValueId s = builder_.create_call(add_rodata_string(cmd_str), ctx_.get_ptr_type(ctx_.get_i8_type()), {});
            builder_.create_call("gui_cmd", ctx_.get_void_type(), { s });
        };

        auto lower_ui_callback_body = [&](std::string& out_cb_name) -> bool {
            out_cb_name = "__grass_ui_cb_" + std::to_string(ui_callback_counter_++);
            ir::IRFunction* saved_fn = builder_.get_function();
            ir::BasicBlock* saved_bb = builder_.get_insert_block();
            auto saved_scopes = std::move(scopes_);
            bool saved_promote = promote_locals_to_globals_;
            auto saved_arr_t = std::move(expr_array_elem_types_);
            auto saved_arr_s = std::move(expr_array_elem_structs_);

            scopes_.clear();
            promote_locals_to_globals_ = false;
            expr_array_elem_types_.clear();
            expr_array_elem_structs_.clear();

            ir::IRFunction* cb_fn = module_.create_function(out_cb_name, ctx_.get_void_type());
            builder_.set_function(cb_fn);
            builder_.set_insert_point(cb_fn->create_block("entry"));
            push_scope();

            bool ok = true;
            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                if (!parse_statement(error)) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                ok = consume(TOK_RBRACE, "Expected '}' closing UI callback body!", error);
            }
            match(TOK_SEMI);

            ir::BasicBlock* cur_bb = builder_.get_insert_block();
            if (cur_bb && !cur_bb->has_terminator()) {
                pop_scope(true);
                cur_bb = builder_.get_insert_block();
                if (cur_bb && !cur_bb->has_terminator()) {
                    builder_.create_ret_void();
                }
            } else {
                pop_scope(false);
            }
            cb_fn->rebuild_cfg();

            builder_.set_function(saved_fn);
            builder_.set_insert_point(saved_bb);
            scopes_ = std::move(saved_scopes);
            promote_locals_to_globals_ = saved_promote;
            expr_array_elem_types_ = std::move(saved_arr_t);
            expr_array_elem_structs_ = std::move(saved_arr_s);
            return ok;
        };

        std::string cmd = peek().text;

        if (cmd.rfind("animate-", 0) == 0) {
            advance();
            if (match(TOK_LPAREN)) match(TOK_RPAREN);
            match(TOK_SEMI);
            emit_gui_cmd(cmd);
            return true;
        }

        if (cmd == "show") {
            advance();
            if (match(TOK_LPAREN)) match(TOK_RPAREN);
            match(TOK_SEMI);
            return true;
        }

        if (cmd == "tabs" || cmd == "row" || cmd == "col" || cmd == "panel" ||
            cmd == "group" || cmd == "card" || cmd == "grid" || cmd == "vbox" ||
            cmd == "hbox" || cmd == "header-bar") {
            GrassToken el_tok = peek();
            advance();
            std::string container_arg;
            if (match(TOK_LPAREN)) {
                int pdepth = 1;
                while (pdepth > 0 && peek().kind != TOK_EOF) {
                    if (peek().kind == TOK_LPAREN) pdepth++;
                    else if (peek().kind == TOK_RPAREN) {
                        pdepth--;
                        if (pdepth == 0) { advance(); break; }
                    }
                    if (!container_arg.empty()) container_arg += " ";
                    container_arg += advance().text;
                }
            } else if (peek().kind == TOK_STRING) {
                container_arg = advance().text;
            }
            bool is_visual_container = (cmd == "panel" || cmd == "card" || cmd == "group");
            if (is_visual_container) {
                emit_gui_cmd("begin_container(" + cmd + (container_arg.empty() ? "" : ", " + container_arg) + ")");
                std::string el_file = el_tok.span.fileName();
                if (el_file.empty()) el_file = source_path_;
                emit_gui_cmd("source_loc(" + std::to_string((int)el_tok.span.line) + ", !!" + el_file + "!!)");
            }
            if (match(TOK_LBRACE)) {
                while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                    if (!lower_single_ui_directive(error)) return false;
                }
                if (!consume(TOK_RBRACE, "Expected '}' closing UI container!", error)) return false;
                match(TOK_SEMI);
                if (is_visual_container) emit_gui_cmd("end_container");
                return true;
            }
            match(TOK_SEMI);
            if (is_visual_container) emit_gui_cmd("end_container");
            return true;
        }

        if (cmd == "scene3d") {
            if (!uses_vdpp_) {
                error = "2.5D и 3D графика доступна только в библиотеке !vd++!";
                return false;
            }
            GrassToken el_tok = peek();
            advance();
            std::string scene_id = "default";
            if (match(TOK_LPAREN)) {
                if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) scene_id = advance().text;
                if (!consume(TOK_RPAREN, "Expected ')' after scene3d id!", error)) return false;
            } else if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) {
                if (peek().kind != TOK_LBRACE) scene_id = advance().text;
            }
            emit_gui_cmd("begin_scene3d(" + scene_id + ")");
            std::string el_file = el_tok.span.fileName();
            if (el_file.empty()) el_file = source_path_;
            emit_gui_cmd("source_loc(" + std::to_string((int)el_tok.span.line) + ", !!" + el_file + "!!)");
            if (match(TOK_LBRACE)) {
                while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                    if (match(TOK_SEMI)) continue;
                    if (peek().kind != TOK_IDENT) { advance(); continue; }
                    std::string scmd = peek().text;
                    if (scmd == "camera" || scmd == "sun" || scmd == "light" ||
                        scmd == "cube" || scmd == "sphere" || scmd == "plane" ||
                        scmd == "cylinder" || scmd == "torus" || scmd == "cone" || scmd == "mesh") {
                        advance();
                        std::string sarg1, sarg2;
                        if (match(TOK_LPAREN)) {
                            if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) sarg1 = advance().text;
                            if (match(TOK_COMMA) && (peek().kind == TOK_STRING || peek().kind == TOK_IDENT)) sarg2 = advance().text;
                            if (!consume(TOK_RPAREN, "Expected ')' in scene3d sub-block!", error)) return false;
                        } else {
                            if (peek().kind == TOK_STRING || (peek().kind == TOK_IDENT && peek().kind != TOK_LBRACE)) sarg1 = advance().text;
                            if (peek().kind == TOK_STRING) sarg2 = advance().text;
                        }
                        if (scmd == "camera") emit_gui_cmd("s3d_begin_camera");
                        else if (scmd == "sun") emit_gui_cmd("s3d_begin_sun");
                        else if (scmd == "light") emit_gui_cmd("s3d_begin_light(" + sarg1 + ")");
                        else emit_gui_cmd("s3d_begin_obj(" + scmd + (sarg1.empty() ? "" : ", " + sarg1) + (sarg2.empty() ? "" : ", " + sarg2) + ")");

                        std::string prefix = (scmd == "camera") ? "s3d_cam_" : (scmd == "sun") ? "s3d_sun_" : (scmd == "light") ? "s3d_light_" : "s3d_obj_";
                        if (match(TOK_LBRACE)) {
                            while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                                if (match(TOK_SEMI)) continue;
                                if (peek().kind != TOK_IDENT) { advance(); continue; }
                                std::string p = advance().text;
                                std::string parg = extract_ui_paren_args();
                                emit_gui_cmd(prefix + p + "(" + parg + ")");
                            }
                            if (!consume(TOK_RBRACE, "Expected '}' closing scene3d sub-block!", error)) return false;
                            match(TOK_SEMI);
                        } else {
                            match(TOK_SEMI);
                        }
                        if (scmd == "camera") emit_gui_cmd("s3d_end_camera");
                        else if (scmd == "sun") emit_gui_cmd("s3d_end_sun");
                        else if (scmd == "light") emit_gui_cmd("s3d_end_light");
                        else emit_gui_cmd("s3d_end_obj");
                        continue;
                    }
                    if (scmd == "sky" || scmd == "fog" || scmd == "ambient") {
                        advance();
                        std::string parg = extract_ui_paren_args();
                        emit_gui_cmd("s3d_" + scmd + "(" + parg + ")");
                        continue;
                    }
                    if (!lower_single_ui_directive(error)) return false;
                }
                if (!consume(TOK_RBRACE, "Expected '}' closing scene3d block!", error)) return false;
                match(TOK_SEMI);
            } else {
                match(TOK_SEMI);
            }
            emit_gui_cmd("end_scene3d");
            return true;
        }

        if (cmd == "every" || cmd == "on_timer" || cmd == "timer") {
            advance();
            int64_t interval_ms = 1000;
            if (match(TOK_LPAREN)) {
                if (peek().kind == TOK_NUMBER) {
                    interval_ms = static_cast<int64_t>(advance().num_val);
                } else if (peek().kind == TOK_IDENT) {
                    advance();
                }
                if (!consume(TOK_RPAREN, "Expected ')' after timer interval!", error)) return false;
            } else if (peek().kind == TOK_NUMBER) {
                interval_ms = static_cast<int64_t>(advance().num_val);
            }
            if (!consume(TOK_LBRACE, "Expected '{' for timer callback body!", error)) return false;
            std::string cb_name;
            if (!lower_ui_callback_body(cb_name)) return false;
            ir::ValueId fn_ptr = builder_.create_call("__get_fn_ptr_" + cb_name, ctx_.get_ptr_type(), {});
            builder_.create_call("gui_bind_timer", ctx_.get_void_type(), { builder_.create_const_i64(interval_ms), fn_ptr });
            return true;
        }

        if (cmd == "on_click" || cmd == "on-click") {
            advance();
            if (match(TOK_LPAREN)) match(TOK_RPAREN);
            if (!consume(TOK_LBRACE, "Expected '{' for on_click callback body!", error)) return false;
            std::string cb_name;
            if (!lower_ui_callback_body(cb_name)) return false;
            ir::ValueId fn_ptr = builder_.create_call("__get_fn_ptr_" + cb_name, ctx_.get_ptr_type(), {});
            builder_.create_call("gui_bind_on_click", ctx_.get_void_type(), { fn_ptr });
            return true;
        }

        if (cmd == "on_change" || cmd == "on-change") {
            advance();
            if (match(TOK_LPAREN)) match(TOK_RPAREN);
            if (!consume(TOK_LBRACE, "Expected '{' for on_change callback body!", error)) return false;
            std::string cb_name;
            if (!lower_ui_callback_body(cb_name)) return false;
            ir::ValueId fn_ptr = builder_.create_call("__get_fn_ptr_" + cb_name, ctx_.get_ptr_type(), {});
            builder_.create_call("gui_bind_on_change", ctx_.get_void_type(), { fn_ptr });
            return true;
        }

        if (cmd == "button" || cmd == "label" || cmd == "enter" || cmd == "icon" ||
            cmd == "video" || cmd == "svg" || cmd == "clock" || cmd == "progress" ||
            cmd == "slider" || cmd == "checkbox" || cmd == "list" || cmd == "scroll-box") {
            GrassToken el_tok = peek();
            advance();
            std::string inline_id;
            if (peek().kind == TOK_IDENT && peek(1).kind == TOK_ASSIGN) {
                inline_id = advance().text;
            }
            match(TOK_ASSIGN);

            std::string txt;
            std::vector<GrassToken> expr_tokens;
            bool has_text_expr = false;
            if (cmd == "clock" && peek().kind == TOK_LBRACE) {
                txt = "HH:mm:ss";
            } else if (cmd == "icon" || cmd == "video" || cmd == "svg") {
                if (match(TOK_LPAREN)) {
                    if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) txt = advance().text;
                    match(TOK_RPAREN);
                } else if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) {
                    txt = advance().text;
                }
            } else if (match(TOK_LPAREN)) {
                int paren_depth = 1;
                while (paren_depth > 0 && peek().kind != TOK_EOF) {
                    if (peek().kind == TOK_LPAREN) paren_depth++;
                    else if (peek().kind == TOK_RPAREN) {
                        paren_depth--;
                        if (paren_depth == 0) { advance(); break; }
                    }
                    expr_tokens.push_back(advance());
                }
                if (inline_id.empty() && expr_tokens.size() == 1 && expr_tokens[0].kind == TOK_IDENT &&
                    !is_known_interp_ident(expr_tokens[0].text)) {
                    inline_id = expr_tokens[0].text;
                } else {
                    has_text_expr = true;
                }
            } else {
                while (peek().kind != TOK_LBRACE && peek().kind != TOK_SEMI && peek().kind != TOK_EOF) {
                    expr_tokens.push_back(advance());
                }
                if (inline_id.empty() && expr_tokens.size() == 1 && expr_tokens[0].kind == TOK_IDENT &&
                    !is_known_interp_ident(expr_tokens[0].text)) {
                    inline_id = expr_tokens[0].text;
                } else {
                    has_text_expr = !expr_tokens.empty();
                }
            }

            if (cmd == "icon" || cmd == "video" || cmd == "svg") {
                emit_gui_cmd(cmd + "(" + txt + ")");
            } else if (has_text_expr) {
                if (!emit_ui_wrapped_cmd(cmd + " !!", expr_tokens, "!!", error)) return false;
            } else {
                emit_gui_cmd(cmd + " !!" + txt + "!!");
            }
            if (!inline_id.empty()) {
                emit_gui_cmd("id(" + inline_id + ")");
            }
            {
                std::string el_file = el_tok.span.fileName();
                if (el_file.empty()) el_file = source_path_;
                emit_gui_cmd("source_loc(" + std::to_string((int)el_tok.span.line) + ", !!" + el_file + "!!)");
            }
            if (match(TOK_LBRACE)) {
                while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                    if (!lower_single_ui_directive(error)) return false;
                }
                if (!consume(TOK_RBRACE, "Expected '}' closing UI element!", error)) return false;
                match(TOK_SEMI);
                emit_gui_cmd("end_elem");
                return true;
            }
            match(TOK_SEMI);
            return true;
        }

        if (cmd == "tab") {
            advance();
            match(TOK_ASSIGN);
            std::string tab_name = "main";
            if (match(TOK_LPAREN)) {
                if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) tab_name = advance().text;
                match(TOK_RPAREN);
            } else if (peek().kind == TOK_STRING || peek().kind == TOK_IDENT) {
                tab_name = advance().text;
            }
            emit_gui_cmd("tab(" + tab_name + ")");
            if (match(TOK_LBRACE)) {
                while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                    if (!lower_single_ui_directive(error)) return false;
                }
                if (!consume(TOK_RBRACE, "Expected '}' closing tab block!", error)) return false;
                match(TOK_SEMI);
                emit_gui_cmd("tab(__global__)");
                return true;
            }
            match(TOK_SEMI);
            return true;
        }

        if (cmd == "middle" || cmd == "center" || cmd == "left" || cmd == "right" ||
            cmd == "center-x" || cmd == "center_x" || cmd == "center-y" || cmd == "center_y" ||
            cmd == "center-xy" || cmd == "center_xy" ||
            cmd == "shadow" || cmd == "glass" || cmd == "clear" || cmd == "topmost" || cmd == "clock" ||
            ((cmd == "liquid" || cmd == "mica" || cmd == "smoked" || cmd == "fluted" || cmd == "prism") &&
             (peek(1).kind == TOK_SEMI || peek(1).kind == TOK_RBRACE || peek(1).kind == TOK_LPAREN))) {
            advance();
            std::string norm_cmd = cmd;
            if (cmd == "center") norm_cmd = "middle";
            else if (cmd == "center_x") norm_cmd = "center-x";
            else if (cmd == "center_y") norm_cmd = "center-y";
            else if (cmd == "center_xy") norm_cmd = "center-xy";
            std::string arg;
            if (match(TOK_LPAREN)) {
                while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                    if (!arg.empty()) arg += " ";
                    arg += advance().text;
                }
                match(TOK_RPAREN);
            }
            match(TOK_SEMI);
            if (norm_cmd == "liquid" || norm_cmd == "mica" || norm_cmd == "smoked" || norm_cmd == "fluted" || norm_cmd == "prism") {
                emit_gui_cmd("glass-preset(" + norm_cmd + ")");
            }
            else emit_gui_cmd(arg.empty() ? norm_cmd : (norm_cmd + "(" + arg + ")"));
            return true;
        }

        if (cmd == "surface" || cmd == "auto_size_display" || cmd == "auto-size-display" ||
            cmd == "border-radius-app" || cmd == "border_radius_app" ||
            cmd == "topmost" || cmd == "z-index" || cmd == "z_index" || cmd == "layer" || cmd == "z" ||
            cmd == "clock-format" || cmd == "clock_format" || cmd == "time-format" || cmd == "time_format" ||
            cmd == "header" || cmd == "header-color" || cmd == "header_color" ||
            cmd == "header-text-color" || cmd == "header_text_color" ||
            cmd == "header-height" || cmd == "header_height" ||
            cmd == "header-buttons" || cmd == "header_buttons" ||
            cmd == "header-buttons-pos" || cmd == "header_buttons_pos" ||
            cmd == "header-buttons-offset" || cmd == "header_buttons_offset" ||
            cmd == "header-title-align" || cmd == "header_title_align" ||
            cmd == "header-align" || cmd == "header_align" ||
            cmd == "window-border" || cmd == "window_border" ||
            cmd == "fullscreen" || cmd == "fullscrean" ||
            cmd == "layout" || cmd == "align-all" || cmd == "align_all" ||
            cmd == "center-all" || cmd == "center_all" ||
            cmd == "engine" || cmd == "vd_plus" || cmd == "vdplus" || cmd == "vdpp" || cmd == "vd_pp" ||
            cmd == "blur" || cmd == "blur-passes" || cmd == "blur_passes" ||
            cmd == "blur-noise" || cmd == "blur_noise" ||
            cmd == "glass-noise" || cmd == "glass_noise" ||
            cmd == "noise-scale" || cmd == "noise_scale" ||
            cmd == "luminosity-opacity" || cmd == "luminosity_opacity" ||
            cmd == "glass-luminosity" || cmd == "glass_luminosity" ||
            cmd == "blur-vibrancy" || cmd == "blur_vibrancy" ||
            cmd == "blur-tint" || cmd == "blur_tint" ||
            cmd == "backdrop-blur" || cmd == "backdrop_blur" ||
            cmd == "blur-radius" || cmd == "blur_radius" ||
            cmd == "glass-preset" || cmd == "glass_preset" ||
            cmd == "glass-material" || cmd == "glass_material" ||
            cmd == "glass-style" || cmd == "glass_style" ||
            cmd == "refraction" || cmd == "glass-refraction" || cmd == "glass_refraction" ||
            cmd == "refraction-strength" || cmd == "refraction_strength" ||
            cmd == "edge-thickness" || cmd == "edge_thickness" || cmd == "bevel-width" || cmd == "bevel_width" ||
            cmd == "dispersion" || cmd == "chromatic-aberration" || cmd == "chromatic_aberration" ||
            cmd == "glass-dispersion" || cmd == "glass_dispersion" ||
            cmd == "specular" || cmd == "specular-intensity" || cmd == "specular_intensity" ||
            cmd == "glass-specular" || cmd == "glass_specular" ||
            cmd == "glass-flute" || cmd == "glass_flute" ||
            cmd == "flute-frequency" || cmd == "flute_frequency" ||
            cmd == "flute-amplitude" || cmd == "flute_amplitude" ||
            cmd == "flute-angle" || cmd == "flute_angle" ||
            cmd == "thaw-radius" || cmd == "thaw_radius" ||
            cmd == "crt-curvature" || cmd == "crt_curvature" ||
            cmd == "hex-scale" || cmd == "hex_scale" ||
            cmd == "parallax-depth" || cmd == "parallax_depth" ||
            cmd == "tint-color" || cmd == "tint_color" ||
            cmd == "tint-opacity" || cmd == "tint_opacity" ||
            cmd == "border-color" || cmd == "border_color" ||
            cmd == "border-width" || cmd == "border_width" ||
            cmd == "inner-highlight" || cmd == "inner_highlight" ||
            cmd == "corner-radius" || cmd == "corner_radius" ||
            cmd == "perspective" || cmd == "tilt" || cmd == "depth" ||
            cmd == "rotate-x" || cmd == "rotate_x" || cmd == "rotate-y" || cmd == "rotate_y" ||
            cmd == "rotate-z" || cmd == "rotate_z" || cmd == "hover-tilt" || cmd == "hover_tilt" ||
            cmd == "border-radius" || cmd == "border_radius" ||
            cmd == "particles" || cmd == "animate" ||
            cmd == "gradient" || cmd == "glow" || cmd == "border" || cmd == "placeholder" ||
            cmd == "placeholder-color" || cmd == "placeholder_color" ||
            cmd == "hover-color" || cmd == "hover_color" || cmd == "active-color" || cmd == "active_color" ||
            cmd == "title" || cmd == "name" || cmd == "text" || cmd == "size" || cmd == "size-top" || cmd == "height" ||
            cmd == "color" || cmd == "bg" || cmd == "background" || cmd == "theme" || cmd == "fon" ||
            cmd == "iconP" || cmd == "id" || cmd == "name_el" || cmd == "window-ob" || cmd == "pos" ||
            cmd == "position" || cmd == "align" || cmd == "text-color" || cmd == "text_color" ||
            cmd == "button-color" || cmd == "button_color" || cmd == "font" ||
            cmd == "font-file" || cmd == "font_file" || cmd == "font-family" || cmd == "font_family" ||
            cmd == "font-size" || cmd == "font_size" ||
            cmd == "font-style" || cmd == "font_style" || cmd == "font-weight" || cmd == "font_weight" ||
            cmd == "radius" || cmd == "pad" ||
            cmd == "click-sound" || cmd == "click_sound" || cmd == "click-synth" || cmd == "click_synth" ||
            cmd == "hover-synth" || cmd == "hover_synth" || cmd == "hover-sound" || cmd == "hover_sound" ||
            cmd == "tooltip" || cmd == "cursor" || cmd == "disabled" ||
            cmd == "val" || cmd == "value" || cmd == "percent" || cmd == "item" || cmd == "add_item" ||
            cmd == "add-item" || cmd == "click-ob" || cmd == "click-switch" || cmd == "click_switch" ||
            cmd == "switch" || cmd == "switch_tab" || cmd == "run" || cmd == "action") {
            advance();
            if ((cmd == "perspective" || cmd == "tilt" || cmd == "depth" ||
                 cmd == "rotate-x" || cmd == "rotate_x" || cmd == "rotate-y" || cmd == "rotate_y" ||
                 cmd == "rotate-z" || cmd == "rotate_z" || cmd == "hover-tilt" || cmd == "hover_tilt") && !uses_vdpp_) {
                error = "2.5D и 3D графика доступна только в библиотеке !vd++!";
                return false;
            }
            auto extract_expr_toks = [&]() -> std::vector<GrassToken> {
                std::vector<GrassToken> vtoks;
                if (match(TOK_LPAREN)) {
                    int pdepth = 1;
                    while (pdepth > 0 && peek().kind != TOK_EOF && peek().kind != TOK_RBRACE) {
                        if (peek().kind == TOK_LPAREN) pdepth++;
                        else if (peek().kind == TOK_RPAREN) {
                            pdepth--;
                            if (pdepth == 0) { advance(); break; }
                        }
                        vtoks.push_back(advance());
                    }
                } else {
                    (void)(match(TOK_ASSIGN) || match(TOK_COLON));
                    while (peek().kind != TOK_SEMI && peek().kind != TOK_RBRACE && peek().kind != TOK_LBRACE && peek().kind != TOK_EOF) {
                        vtoks.push_back(advance());
                    }
                }
                match(TOK_SEMI);
                return vtoks;
            };
            if (cmd == "title" || cmd == "name" || cmd == "text" || cmd == "placeholder" || cmd == "tooltip") {
                std::vector<GrassToken> vtoks = extract_expr_toks();
                if (cmd == "title" || cmd == "name" || cmd == "text") {
                    if (!emit_ui_wrapped_cmd(cmd + "(!!", vtoks, "!!)", error)) return false;
                } else {
                    if (!emit_ui_wrapped_cmd(cmd + "(", vtoks, ")", error)) return false;
                }
                return true;
            }
            std::string arg = extract_ui_paren_args();

            if (cmd == "auto-size-display") cmd = "auto_size_display";
            else if (cmd == "border_radius_app") cmd = "border-radius-app";
            else if (cmd == "click_sound") cmd = "click-sound";
            else if (cmd == "click_synth") cmd = "click-synth";
            else if (cmd == "hover_synth") cmd = "hover-synth";
            else if (cmd == "hover_sound") cmd = "hover-sound";
            else if (cmd == "value" || cmd == "percent") cmd = "val";
            else if (cmd == "add_item" || cmd == "add-item") cmd = "item";
            else if (cmd == "fullscrean") cmd = "fullscreen";
            else if (cmd == "z_index" || cmd == "layer" || cmd == "z") cmd = "z-index";
            else if (cmd == "clock_format" || cmd == "time_format" || cmd == "time-format") cmd = "clock-format";
            else if (cmd == "align_all" || cmd == "align-all" || cmd == "center-all" || cmd == "center_all") cmd = "layout";
            else if (cmd == "click_switch") cmd = "click-switch";
            else if (cmd == "switch_tab") cmd = "switch";
            else if (cmd == "header_buttons_pos") cmd = "header-buttons-pos";
            else if (cmd == "header_buttons_offset") cmd = "header-buttons-offset";
            else if (cmd == "header_title_align" || cmd == "header_align" || cmd == "header-align") cmd = "header-title-align";
            else if (cmd == "height") cmd = "size-top";
            else if (cmd == "bg" || cmd == "background") cmd = "color";
            else if (cmd == "pos" || cmd == "position") cmd = "window-ob";
            else if (cmd == "text_color") cmd = "text-color";
            else if (cmd == "button_color") cmd = "button-color";
            else if (cmd == "hover_color") cmd = "hover-color";
            else if (cmd == "active_color") cmd = "active-color";
            else if (cmd == "header_color") cmd = "header-color";
            else if (cmd == "header_text_color") cmd = "header-text-color";
            else if (cmd == "header_height") cmd = "header-height";
            else if (cmd == "header_buttons") cmd = "header-buttons";
            else if (cmd == "window_border") cmd = "window-border";
            else if (cmd == "placeholder_color") cmd = "placeholder-color";
            else if (cmd == "font_file") cmd = "font-file";
            else if (cmd == "font_family") cmd = "font-family";
            else if (cmd == "font_size") cmd = "font-size";
            else if (cmd == "font_style") cmd = "font-style";
            else if (cmd == "font_weight") cmd = "font-weight";
            else if (cmd == "blur_passes") cmd = "blur-passes";
            else if (cmd == "blur_noise") cmd = "blur-noise";
            else if (cmd == "glass_noise") cmd = "glass-noise";
            else if (cmd == "noise_scale") cmd = "noise-scale";
            else if (cmd == "luminosity_opacity") cmd = "luminosity-opacity";
            else if (cmd == "glass_luminosity") cmd = "glass-luminosity";
            else if (cmd == "blur_vibrancy") cmd = "blur-vibrancy";
            else if (cmd == "blur_tint") cmd = "blur-tint";
            else if (cmd == "backdrop_blur") cmd = "backdrop-blur";
            else if (cmd == "blur_radius") cmd = "blur-radius";
            else if (cmd == "glass_preset") cmd = "glass-preset";
            else if (cmd == "glass_material") cmd = "glass-material";
            else if (cmd == "glass_style") cmd = "glass-style";
            else if (cmd == "refraction" || cmd == "glass_refraction" || cmd == "refraction-strength" || cmd == "refraction_strength") cmd = "glass-refraction";
            else if (cmd == "edge_thickness" || cmd == "bevel-width" || cmd == "bevel_width") cmd = "edge-thickness";
            else if (cmd == "dispersion" || cmd == "chromatic-aberration" || cmd == "chromatic_aberration" || cmd == "glass_dispersion") cmd = "glass-dispersion";
            else if (cmd == "specular" || cmd == "specular-intensity" || cmd == "specular_intensity" || cmd == "glass_specular") cmd = "glass-specular";
            else if (cmd == "glass_flute") cmd = "glass-flute";
            else if (cmd == "flute_frequency") cmd = "flute-frequency";
            else if (cmd == "flute_amplitude") cmd = "flute-amplitude";
            else if (cmd == "flute_angle") cmd = "flute-angle";
            else if (cmd == "thaw_radius") cmd = "thaw-radius";
            else if (cmd == "crt_curvature") cmd = "crt-curvature";
            else if (cmd == "hex_scale") cmd = "hex-scale";
            else if (cmd == "parallax_depth") cmd = "parallax-depth";
            else if (cmd == "tint_color") cmd = "tint-color";
            else if (cmd == "tint_opacity") cmd = "tint-opacity";
            else if (cmd == "border_color") cmd = "border-color";
            else if (cmd == "border_width") cmd = "border-width";
            else if (cmd == "inner_highlight") cmd = "inner-highlight";
            else if (cmd == "corner-radius" || cmd == "corner_radius") cmd = "radius";
            else if (cmd == "rotate_x") cmd = "rotate-x";
            else if (cmd == "rotate_y") cmd = "rotate-y";
            else if (cmd == "rotate_z") cmd = "rotate-z";
            else if (cmd == "hover_tilt") cmd = "hover-tilt";
            else if (cmd == "border-radius" || cmd == "border_radius") cmd = "radius";
            else if (cmd == "vdpp" || cmd == "vd_pp") cmd = "engine";
            else if (cmd == "action") cmd = "run";

            if (cmd == "align") {
                std::string a = arg;
                while (!a.empty() && (a.front() == ' ' || a.front() == '"' || a.front() == '\'')) a.erase(a.begin());
                while (!a.empty() && (a.back() == ' ' || a.back() == '"' || a.back() == '\'')) a.pop_back();
                for (char& c : a) c = (char)::tolower((unsigned char)c);
                if (a == "center" || a == "middle" || a == "center-xy" || a == "center_xy" || a == "both") emit_gui_cmd("align(center)");
                else if (a == "center-x" || a == "center_x") emit_gui_cmd("center-x");
                else if (a == "center-y" || a == "center_y") emit_gui_cmd("center-y");
                else if (a == "left") emit_gui_cmd("left");
                else if (a == "right") emit_gui_cmd("right");
            } else if (cmd == "title" || cmd == "name") {
                emit_gui_cmd(cmd + "(!!" + arg + "!!)");
            } else if (cmd == "header") {
                emit_gui_cmd("header(" + arg + ")");
                if (match(TOK_LBRACE)) {
                    while (peek().kind != TOK_RBRACE && peek().kind != TOK_EOF) {
                        if (peek().kind == TOK_IDENT) {
                            std::string hsub = peek().text;
                            if (hsub == "title" || hsub == "name" || hsub == "text") {
                                advance();
                                std::vector<GrassToken> htoks = extract_expr_toks();
                                if (!emit_ui_wrapped_cmd("header-title(!!", htoks, "!!)", error)) return false;
                                continue;
                            }
                            if (!lower_single_ui_directive(error)) return false;
                            continue;
                        }
                        advance();
                    }
                    if (!consume(TOK_RBRACE, "Expected '}' closing header block!", error)) return false;
                    match(TOK_SEMI);
                }
            } else {
                emit_gui_cmd(arg.empty() ? cmd : (cmd + "(" + arg + ")"));
            }
            return true;
        }

        // Неизвестная директива/выражение внутри UI-блока (например, take / вызов функции)
        return parse_statement(error);
    }

} // namespace grass::codegen
