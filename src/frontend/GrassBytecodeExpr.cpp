#include "frontend/GrassSyntax.h"
#include <iostream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <set>

using namespace std;

extern std::unordered_map<std::string, GrassStructDef> g_struct_registry;

void BytecodeCompiler::parseExpression() {
    if (++recursion_depth > MAX_RECURSION_DEPTH) {
        reportError(peek().line, "Превышена максимальная глубина вложенности выражений (Stack Overflow Guard)!");
        --recursion_depth;
        return;
    }
    parseLogicalOr();
    --recursion_depth;
}

void BytecodeCompiler::parseLogicalOr() {
    parseLogicalAnd();
    while (match(TOK_OR) || matchIdent("or")) {
        parseLogicalAnd();
        emitByte(OP_OR);
    }
}

void BytecodeCompiler::parseLogicalAnd() {
    parseBitwiseOr();
    while (match(TOK_AND) || matchIdent("and")) {
        parseBitwiseOr();
        emitByte(OP_AND);
    }
}

void BytecodeCompiler::parseBitwiseOr() {
    parseBitwiseXor();
    while (match(TOK_PIPE)) {
        parseBitwiseXor();
        emitByte(OP_BIT_OR);
    }
}

void BytecodeCompiler::parseBitwiseXor() {
    parseBitwiseAnd();
    while (match(TOK_CARET)) {
        parseBitwiseAnd();
        emitByte(OP_BIT_XOR);
    }
}

void BytecodeCompiler::parseBitwiseAnd() {
    parseComparison();
    while (match(TOK_AMP)) {
        parseComparison();
        emitByte(OP_BIT_AND);
    }
}

void BytecodeCompiler::parseComparison() {
    parseShift();
    while (peek().kind == TOK_EQ || peek().kind == TOK_NEQ ||
           peek().kind == TOK_LT || peek().kind == TOK_GT ||
           peek().kind == TOK_LTE || peek().kind == TOK_GTE) {
        GrassTokenKind op = advance().kind;
        parseShift();
        if (op == TOK_EQ)  emitByte(OP_CMP_EQ);
        if (op == TOK_NEQ) emitByte(OP_CMP_NEQ);
        if (op == TOK_LT)  emitByte(OP_CMP_LT);
        if (op == TOK_GT)  emitByte(OP_CMP_GT);
        if (op == TOK_LTE) emitByte(OP_CMP_LTE);
        if (op == TOK_GTE) emitByte(OP_CMP_GTE);
    }
}

void BytecodeCompiler::parseShift() {
    parseTerm();
    if (!in_stream_io) {
        while (peek().kind == TOK_SHL || peek().kind == TOK_SHR) {
            GrassTokenKind op = advance().kind;
            parseTerm();
            emitByte(op == TOK_SHL ? OP_BIT_SHL : OP_BIT_SHR);
        }
    }
}

void BytecodeCompiler::parseTerm() {
    parseFactor();
    while (peek().kind == TOK_PLUS || peek().kind == TOK_MINUS) {
        GrassTokenKind op = advance().kind;
        parseFactor();
        emitByte(op == TOK_PLUS ? OP_ADD : OP_SUB);
    }
}

void BytecodeCompiler::parseFactor() {
    parseUnary();
    while (peek().kind == TOK_STAR || peek().kind == TOK_SLASH || peek().kind == TOK_MOD) {
        GrassTokenKind op = advance().kind;
        parseUnary();
        if (op == TOK_STAR) emitByte(OP_MUL);
        else if (op == TOK_SLASH) emitByte(OP_DIV);
        else emitByte(OP_MOD);
    }
}

void BytecodeCompiler::parseUnary() {
    // C-style pointer/type cast: (Type*)expr or (Type)expr
    if (peek().kind == TOK_LPAREN && peek(1).kind == TOK_IDENT &&
        (isTypeOrFuncKeyword(peek(1).text) || g_struct_registry.count(peek(1).text))) {
        int off = 2;
        while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) off += 2;
        while (peek(off).kind == TOK_STAR) off++;
        if (peek(off).kind == TOK_RPAREN) {
            auto nk = peek(off + 1).kind;
            if (nk == TOK_IDENT || nk == TOK_NUMBER || nk == TOK_STRING || nk == TOK_CHAR ||
                nk == TOK_LPAREN || nk == TOK_STAR || nk == TOK_AMP ||
                nk == TOK_MINUS || nk == TOK_NULLPTR) {
                advance(); // '('
                string cast_t = advance().text; // base type
                bool cast_ptr = false;
                while (match(TOK_COLON_COLON)) { if (peek().kind == TOK_IDENT) advance(); }
                while (match(TOK_STAR)) cast_ptr = true;
                match(TOK_RPAREN);
                parseUnary();
                if (cast_t == "char" && !cast_ptr) emitByte(OP_TO_CHAR);
                return;
            }
        }
    }
    if (match(TOK_MINUS)) { parseUnary(); emitByte(OP_NEG); return; }
    if (match(TOK_NOT))   { parseUnary(); emitByte(OP_NOT); return; }
    if (match(TOK_TILDE)) { parseUnary(); emitByte(OP_BIT_NOT); return; }
    if (match(TOK_STAR))  { parseUnary(); emitByte(OP_DEREF); return; }
    if (match(TOK_INC) || match(TOK_DEC)) {
        bool is_inc = (tokens[cur - 1].kind == TOK_INC);
        if (peek().kind == TOK_IDENT) {
            string name = advance().text;
            auto is_decl_local = [&](const string& id) -> bool {
                for (const auto& sc : vm_scopes_) {
                    for (const auto& dv : sc.declared_var_types) {
                        if (dv == id) return true;
                    }
                }
                return var_struct_types.count(id) > 0 || var_vec_types_.count(id) > 0;
            };
            if ((peek().kind == TOK_COLON_COLON || (peek().kind == TOK_DOT && !is_decl_local(name) && g_struct_registry.count(name))) &&
                peek(1).kind == TOK_IDENT) {
                string fld = peek(1).text;
                if (static_fields_.count(name) && static_fields_[name].count(fld)) {
                    advance(); advance();
                    string sv = static_fields_[name][fld];
                    string tv = "__vm_pre_" + to_string(vm_temp_counter_++);
                    emitByte(OP_LOAD_VAR); emitString(sv);
                    emitByte(OP_CONST_NUM); emitDouble(1.0);
                    emitByte(is_inc ? OP_ADD : OP_SUB);
                    if (static_char_vars_.count(sv)) emitByte(OP_TO_CHAR);
                    emitByte(OP_DEF_VAR); emitString(tv);
                    emitByte(OP_LOAD_VAR); emitString(tv);
                    emitByte(OP_STORE_VAR); emitString(sv);
                    emitByte(OP_LOAD_VAR); emitString(tv);
                    return;
                }
            }
            if (peek().kind == TOK_DOT || peek().kind == TOK_ARROW) {
                bool is_this_fld = (!current_struct_context.empty() && name != "this" && !is_decl_local(name) &&
                                    g_struct_registry.count(current_struct_context) &&
                                    g_struct_registry[current_struct_context].field_indices.count(name));
                if (is_this_fld) {
                    emitByte(OP_LOAD_VAR); emitString("this");
                    emitByte(OP_GET_FIELD); emitString(name);
                } else {
                    emitByte(OP_LOAD_VAR); emitString(name);
                }
                vector<string> chain;
                while ((match(TOK_DOT) || match(TOK_ARROW)) && peek().kind == TOK_IDENT) {
                    chain.push_back(advance().text);
                }
                for (size_t ci = 0; ci + 1 < chain.size(); ++ci) {
                    emitByte(OP_GET_FIELD); emitString(chain[ci]);
                }
                string last_fld = chain.back();
                string obj_t = "__vm_preo_" + to_string(vm_temp_counter_++);
                string val_t = "__vm_prev_" + to_string(vm_temp_counter_++);
                emitByte(OP_DEF_VAR); emitString(obj_t);
                emitByte(OP_LOAD_VAR); emitString(obj_t);
                emitByte(OP_GET_FIELD); emitString(last_fld);
                emitByte(OP_CONST_NUM); emitDouble(1.0);
                emitByte(is_inc ? OP_ADD : OP_SUB);
                emitByte(OP_DEF_VAR); emitString(val_t);
                emitByte(OP_LOAD_VAR); emitString(val_t);
                emitByte(OP_LOAD_VAR); emitString(obj_t);
                emitByte(OP_SET_FIELD); emitString(last_fld);
                emitByte(OP_LOAD_VAR); emitString(val_t);
                return;
            }
            bool is_this_fld = (!current_struct_context.empty() && name != "this" && !is_decl_local(name) &&
                                g_struct_registry.count(current_struct_context) &&
                                g_struct_registry[current_struct_context].field_indices.count(name));
            string tv = "__vm_pre_" + to_string(vm_temp_counter_++);
            if (is_this_fld) {
                emitByte(OP_LOAD_VAR); emitString("this");
                emitByte(OP_GET_FIELD); emitString(name);
                emitByte(OP_CONST_NUM); emitDouble(1.0);
                emitByte(is_inc ? OP_ADD : OP_SUB);
                emitByte(OP_DEF_VAR); emitString(tv);
                emitByte(OP_LOAD_VAR); emitString(tv);
                emitByte(OP_LOAD_VAR); emitString("this");
                emitByte(OP_SET_FIELD); emitString(name);
                emitByte(OP_LOAD_VAR); emitString(tv);
                return;
            }
            emitByte(OP_LOAD_VAR); emitString(name);
            emitByte(OP_CONST_NUM); emitDouble(1.0);
            emitByte(is_inc ? OP_ADD : OP_SUB);
            if (char_vars_.count(name)) emitByte(OP_TO_CHAR);
            emitByte(OP_DEF_VAR); emitString(tv);
            emitByte(OP_LOAD_VAR); emitString(tv);
            emitByte(OP_STORE_VAR); emitString(name);
            emitByte(OP_LOAD_VAR); emitString(tv);
            return;
        }
    }
    if (match(TOK_AMP)) {
        if (peek().kind == TOK_IDENT) {
            int line = peek().line;
            string name = advance().text;
            if (match(TOK_COLON_COLON) && peek().kind == TOK_IDENT && static_fields_.count(name)) {
                string fld = advance().text;
                if (static_fields_[name].count(fld)) {
                    emitByte(OP_ADDR_VAR); emitString(static_fields_[name][fld]);
                    return;
                }
            }
            size_t dot_pos = name.find('.');
            if (dot_pos != string::npos) {
                string obj_name = name.substr(0, dot_pos);
                string fld_name = name.substr(dot_pos + 1);
                if (static_fields_.count(obj_name) && static_fields_[obj_name].count(fld_name)) {
                    emitByte(OP_ADDR_VAR); emitString(static_fields_[obj_name][fld_name]);
                    return;
                }
                emitByte(OP_LOAD_VAR); emitString(obj_name);
                emitByte(OP_ADDR_FIELD); emitString(fld_name);
                return;
            }
            if (match(TOK_LBRACKET)) {
                parseExpression();
                consume(TOK_RBRACKET, "Ожидалась закрывающая ']' в &arr[i]!");
                emitByte(OP_ADDR_INDEX); emitString(name);
                return;
            }
            if (match(TOK_DOT) || match(TOK_ARROW)) {
                if (peek().kind != TOK_IDENT) {
                    reportError(line, "Ожидалось имя поля после '.' или '->' в '&'!");
                    emitByte(OP_CONST_NUM); emitDouble(0.0);
                    return;
                }
                emitByte(OP_LOAD_VAR); emitString(name);
                string fld = advance().text;
                while (match(TOK_DOT) || match(TOK_ARROW)) {
                    emitByte(OP_GET_FIELD); emitString(fld);
                    if (peek().kind != TOK_IDENT) {
                        reportError(line, "Ожидалось имя поля после '.' или '->'!");
                        return;
                    }
                    fld = advance().text;
                }
                emitByte(OP_ADDR_FIELD); emitString(fld);
                return;
            }
            emitByte(OP_ADDR_VAR); emitString(name);
            return;
        }
        reportError(peek().line, "Оператор '&' применим только к переменной, полю или элементу массива!");
        parseUnary();
        return;
    }
    if (match(TOK_PLUS))  { parseUnary(); return; }
    parsePrimary();
    while (match(TOK_AS)) {
        if (peek().kind == TOK_IDENT) {
            advance();
            while (match(TOK_COLON_COLON)) { if (peek().kind == TOK_IDENT) advance(); }
            while (match(TOK_STAR)) {}
        }
    }
}

void BytecodeCompiler::parsePrimary() {
    if (peek().kind == TOK_NUMBER) {
        double v = advance().num_val;
        emitByte(OP_CONST_NUM);
        emitDouble(v);
        return;
    }
    if (peek().kind == TOK_STRING) {
        string s = advance().text;
        emitByte(OP_CONST_STR);
        emitString(s);
        return;
    }
    if (peek().kind == TOK_CHAR) {
        auto tok = advance();
        uint8_t ch = tok.text.empty() ? (uint8_t)tok.num_val : (uint8_t)tok.text[0];
        emitByte(OP_CONST_CHAR);
        emitByte(ch);
        return;
    }
    if (match(TOK_LPAREN)) {
        bool prev_stream = in_stream_io;
        in_stream_io = false;
        parseExpression();
        in_stream_io = prev_stream;
        consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
        return;
    }
    if (match(TOK_LBRACKET)) {
        if (match(TOK_RBRACKET)) {
            emitByte(OP_NEW_ARRAY);
            emitU32(0);
            return;
        }
        uint32_t count = 0;
        do {
            parseExpression();
            count++;
        } while (match(TOK_COMMA));
        match(TOK_RBRACKET);
        emitByte(OP_NEW_ARRAY);
        emitU32(count);
        return;
    }
    if (match(TOK_SIZEOF)) {
        consume(TOK_LPAREN, "Ожидалась '(' после sizeof!");
        if (peek().kind == TOK_IDENT && isTypeOrFuncKeyword(peek().text)) {
            advance();
            while (match(TOK_STAR)) {}
        } else {
            parseExpression();
        }
        consume(TOK_RPAREN, "Ожидалась ')' после sizeof!");
        emitByte(OP_CONST_NUM);
        emitDouble(8.0);
        return;
    }
    if (peek().kind == TOK_NULLPTR) {
        advance();
        emitByte(OP_CONST_NUM);
        emitDouble(0.0);
        return;
    }
    if (peek().kind == TOK_IDENT && peek().text == "new" && peek(1).kind == TOK_IDENT) {
        advance(); // consume 'new'
        string cname = advance().text;
        while (match(TOK_COLON_COLON)) {
            if (peek().kind == TOK_IDENT) cname += "::" + advance().text;
        }
        if (g_struct_registry.count(cname)) {
            emitByte(OP_NEW_STRUCT);
            emitString(cname);
            size_t argc = 0;
            if (match(TOK_LPAREN)) {
                if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                    do {
                        parseExpression();
                        argc++;
                    } while (match(TOK_COMMA));
                }
                consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' в 'new " + cname + "'!");
            }
            string ctor_fn = cname + "__ctor_" + to_string(argc);
            if (user_functions.count(ctor_fn)) {
                emitByte(OP_CALL_USER);
                emitU32(user_functions[ctor_fn].entry_ip);
            } else {
                for (size_t k = 0; k < argc; ++k) emitByte(OP_POP);
            }
        } else {
            if (match(TOK_LPAREN)) {
                while (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) advance();
                match(TOK_RPAREN);
            }
            emitByte(OP_CONST_NUM); emitDouble(0.0);
        }
        return;
    }
    if (peek().kind == TOK_IDENT) {
        int tok_line = peek().line;
        string name = advance().text;
        while (match(TOK_COLON_COLON)) {
            if (peek().kind == TOK_IDENT) {
                name += "::" + advance().text;
            }
        }
        // Check enum constant or static class field/method: Name::Entry / ClassName::member
        {
            auto find_static_field_var = [&](const string& cls_name, const string& fld_name) -> string {
                string c = cls_name;
                for (int d = 0; !c.empty() && d < 16; ++d) {
                    auto sit = static_fields_.find(c);
                    if (sit != static_fields_.end()) {
                        auto fit = sit->second.find(fld_name);
                        if (fit != sit->second.end()) return fit->second;
                    }
                    auto bit = class_bases_.find(c);
                    c = (bit != class_bases_.end()) ? bit->second : "";
                }
                return "";
            };
            auto find_static_method_fn = [&](const string& cls_name, const string& m_name) -> string {
                string c = cls_name;
                for (int d = 0; !c.empty() && d < 16; ++d) {
                    auto smit = static_methods_.find(c);
                    if (smit != static_methods_.end() && smit->second.count(m_name)) {
                        return c + "_" + m_name;
                    }
                    if (user_functions.count(c + "_" + m_name)) return c + "_" + m_name;
                    auto bit = class_bases_.find(c);
                    c = (bit != class_bases_.end()) ? bit->second : "";
                }
                return "";
            };
            size_t col_pos = name.rfind("::");
            if (col_pos != string::npos) {
                string ename = name.substr(0, col_pos);
                string entry = name.substr(col_pos + 2);
                auto eit = enum_types_.find(ename);
                if (eit != enum_types_.end() && eit->second.count(entry)) {
                    emitByte(OP_CONST_NUM);
                    emitDouble(static_cast<double>(eit->second.at(entry)));
                    return;
                }
                if (g_struct_registry.count(ename)) {
                    if (match(TOK_LPAREN)) {
                        if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                            do {
                                parseExpression();
                            } while (match(TOK_COMMA));
                        }
                        consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у статического метода '" + entry + "'!");
                        string target_fn = find_static_method_fn(ename, entry);
                        if (target_fn.empty()) target_fn = ename + "_" + entry;
                        if (user_functions.count(target_fn)) {
                            emitByte(OP_CALL_USER);
                            emitU32(user_functions[target_fn].entry_ip);
                        } else {
                            emitByte(OP_CALL_USER);
                            method_call_fixups.push_back({ code.size(), target_fn });
                            emitU32(0);
                        }
                        return;
                    }
                    string sf_var = find_static_field_var(ename, entry);
                    if (!sf_var.empty()) {
                        emitByte(OP_LOAD_VAR); emitString(sf_var);
                        return;
                    }
                }
            }
        }
        auto is_declared_local_sym = [&](const string& id) -> bool {
            for (const auto& sc : vm_scopes_) {
                for (const auto& dv : sc.declared_var_types) {
                    if (dv == id) return true;
                }
            }
            return var_struct_types.count(id) > 0 || var_vec_types_.count(id) > 0;
        };
        auto find_implicit_static_field = [&](const string& id) -> string {
            if (current_struct_context.empty() || is_declared_local_sym(id)) return "";
            string c = current_struct_context;
            for (int d = 0; !c.empty() && d < 16; ++d) {
                auto sit = static_fields_.find(c);
                if (sit != static_fields_.end()) {
                    auto fit = sit->second.find(id);
                    if (fit != sit->second.end()) return fit->second;
                }
                auto bit = class_bases_.find(c);
                c = (bit != class_bases_.end()) ? bit->second : "";
            }
            return "";
        };
        auto is_implicit_field = [&](const string& id) -> bool {
            if (current_struct_context.empty() || id == "this") return false;
            if (!g_struct_registry.count(current_struct_context)) return false;
            if (!g_struct_registry[current_struct_context].field_indices.count(id)) return false;
            for (const auto& sc : vm_scopes_) {
                for (const auto& dv : sc.declared_var_types) {
                    if (dv == id) return false;
                }
            }
            return true;
        };
        auto emit_load_ident = [&](const string& id) {
            string sf_var = find_implicit_static_field(id);
            if (!sf_var.empty()) {
                emitByte(OP_LOAD_VAR); emitString(sf_var);
            } else if (is_implicit_field(id)) {
                emitByte(OP_LOAD_VAR); emitString("this");
                emitByte(OP_GET_FIELD); emitString(id);
            } else {
                emitByte(OP_LOAD_VAR); emitString(id);
            }
        };
        if (name == "true")  { emitByte(OP_CONST_NUM); emitDouble(1.0); return; }
        if (name == "false") { emitByte(OP_CONST_NUM); emitDouble(0.0); return; }
        if (name == "endl")  { emitByte(OP_CONST_STR); emitString("\n"); return; }
        if (name == "nullptr" || name == "null") { emitByte(OP_CONST_NUM); emitDouble(0.0); return; }

        auto is_declared_local = [&](const string& id) -> bool {
            for (const auto& sc : vm_scopes_) {
                for (const auto& dv : sc.declared_var_types) {
                    if (dv == id) return true;
                }
            }
            return var_struct_types.count(id) > 0 || var_vec_types_.count(id) > 0;
        };
        auto strip_ptr = [](string s) -> string {
            while (!s.empty() && s.back() == '*') s.pop_back();
            return s;
        };
        if (peek().kind != TOK_LPAREN && peek().kind != TOK_LBRACKET && peek().kind != TOK_DOT && peek().kind != TOK_ARROW) {
            if (!is_implicit_field(name) && !is_declared_local(name)) {
                auto ueit = unscoped_enum_vals_.find(name);
                if (ueit != unscoped_enum_vals_.end()) {
                    emitByte(OP_CONST_NUM);
                    emitDouble(static_cast<double>(ueit->second));
                    return;
                }
            }
        }

        // 16 цветов VGA для библиотеки !baremetal!
        if (name == "BLACK")         { emitByte(OP_CONST_NUM); emitDouble(0.0); return; }
        if (name == "BLUE")          { emitByte(OP_CONST_NUM); emitDouble(1.0); return; }
        if (name == "GREEN")         { emitByte(OP_CONST_NUM); emitDouble(2.0); return; }
        if (name == "CYAN")          { emitByte(OP_CONST_NUM); emitDouble(3.0); return; }
        if (name == "RED")           { emitByte(OP_CONST_NUM); emitDouble(4.0); return; }
        if (name == "MAGENTA")       { emitByte(OP_CONST_NUM); emitDouble(5.0); return; }
        if (name == "BROWN")         { emitByte(OP_CONST_NUM); emitDouble(6.0); return; }
        if (name == "LIGHT_GRAY")    { emitByte(OP_CONST_NUM); emitDouble(7.0); return; }
        if (name == "DARK_GRAY")     { emitByte(OP_CONST_NUM); emitDouble(8.0); return; }
        if (name == "LIGHT_BLUE")    { emitByte(OP_CONST_NUM); emitDouble(9.0); return; }
        if (name == "LIGHT_GREEN")   { emitByte(OP_CONST_NUM); emitDouble(10.0); return; }
        if (name == "LIGHT_CYAN")    { emitByte(OP_CONST_NUM); emitDouble(11.0); return; }
        if (name == "LIGHT_RED")     { emitByte(OP_CONST_NUM); emitDouble(12.0); return; }
        if (name == "LIGHT_MAGENTA") { emitByte(OP_CONST_NUM); emitDouble(13.0); return; }
        if (name == "YELLOW")        { emitByte(OP_CONST_NUM); emitDouble(14.0); return; }
        if (name == "WHITE")         { emitByte(OP_CONST_NUM); emitDouble(15.0); return; }

        // Индексация массива / вектора: myArray[1] или v[i].field
        if (match(TOK_LBRACKET)) {
            parseExpression();
            match(TOK_RBRACKET);
            emit_load_ident(name);
            emitByte(OP_GET_INDEX);
            string cur_struct;
            auto vit = var_vec_types_.find(name);
            if (vit != var_vec_types_.end()) {
                string base_elem = strip_ptr(vit->second);
                if (g_struct_registry.count(base_elem)) cur_struct = base_elem;
            } else if (is_implicit_field(name) && struct_field_vecs_.count(current_struct_context) &&
                       struct_field_vecs_[current_struct_context].count(name)) {
                string fe = strip_ptr(struct_field_vecs_[current_struct_context][name]);
                if (g_struct_registry.count(fe)) cur_struct = fe;
            } else if (is_implicit_field(name) && struct_field_ptr_vecs_.count(current_struct_context) &&
                       struct_field_ptr_vecs_[current_struct_context].count(name)) {
                string fe = strip_ptr(struct_field_ptr_vecs_[current_struct_context][name]);
                if (g_struct_registry.count(fe)) cur_struct = fe;
            }
            while (match(TOK_DOT) || match(TOK_ARROW)) {
                string member = advance().text;
                if (match(TOK_LPAREN)) {
                    uint8_t argc = 1;
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        do {
                            parseExpression();
                            argc++;
                        } while (match(TOK_COMMA));
                    }
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у метода '" + member + "'!");
                    (void)argc;
                    string target_fn = !cur_struct.empty() ? (cur_struct + "_" + member) : (name + "_" + member);
                    if (user_functions.count(target_fn)) {
                        emitByte(OP_CALL_USER);
                        emitU32(user_functions[target_fn].entry_ip);
                    } else {
                        emitByte(OP_CALL_USER);
                        method_call_fixups.push_back({ code.size(), target_fn });
                        emitU32(0);
                    }
                    cur_struct.clear();
                } else {
                    emitByte(OP_GET_FIELD); emitString(member);
                    if (!cur_struct.empty() && g_struct_registry.count(cur_struct)) {
                        const auto& sdef = g_struct_registry[cur_struct];
                        auto fit = sdef.field_indices.find(member);
                        cur_struct = (fit != sdef.field_indices.end()) ? sdef.fields[fit->second].struct_name : "";
                    }
                }
            }
            return;
        }

        // Вызов метода или доступ к полю с точкой в токене: myArray.push(10), myArray.pop(), player.name
        size_t dot_pos = name.find('.');
        if (dot_pos != string::npos) {
            string obj_name = name.substr(0, dot_pos);
            string member = name.substr(dot_pos + 1);

            if (!is_declared_local(obj_name) && g_struct_registry.count(obj_name)) {
                if (match(TOK_LPAREN)) {
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        do { parseExpression(); } while (match(TOK_COMMA));
                    }
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у статического метода '" + member + "'!");
                    string target_fn = obj_name + "_" + member;
                    if (user_functions.count(target_fn)) {
                        emitByte(OP_CALL_USER);
                        emitU32(user_functions[target_fn].entry_ip);
                    } else {
                        emitByte(OP_CALL_USER);
                        method_call_fixups.push_back({ code.size(), target_fn });
                        emitU32(0);
                    }
                    return;
                }
                if (static_fields_.count(obj_name) && static_fields_[obj_name].count(member)) {
                    emitByte(OP_LOAD_VAR); emitString(static_fields_[obj_name][member]);
                    return;
                }
            }

            if (match(TOK_LPAREN)) {
                if (member == "push") {
                    parseExpression();
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emitByte(OP_LOAD_VAR); emitString(obj_name);
                    emitByte(OP_ARRAY_PUSH);
                    return;
                } else if (member == "pop") {
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emitByte(OP_LOAD_VAR); emitString(obj_name);
                    emitByte(OP_ARRAY_POP);
                    return;
                } else {
                    // Вызов метода структуры: obj.method(args...) -> Struct_method(obj, args...)
                    emitByte(OP_LOAD_VAR); emitString(obj_name);
                    uint8_t argc = 1;
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        do {
                            parseExpression();
                            argc++;
                        } while (match(TOK_COMMA));
                    }
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у метода '" + member + "'!");

                    string target_fn;
                    if (var_struct_types.count(obj_name)) {
                        target_fn = var_struct_types[obj_name] + "_" + member;
                    } else if (obj_name == "this" && !current_struct_context.empty()) {
                        target_fn = current_struct_context + "_" + member;
                    } else if (method_to_structs.count(member) && !method_to_structs[member].empty()) {
                        target_fn = method_to_structs[member][0] + "_" + member;
                    } else {
                        target_fn = obj_name + "_" + member;
                    }

                    if (user_functions.count(target_fn)) {
                        emitByte(OP_CALL_USER);
                        emitU32(user_functions[target_fn].entry_ip);
                    } else {
                        emitByte(OP_CALL_USER);
                        method_call_fixups.push_back({code.size(), target_fn});
                        emitU32(0);
                    }
                    return;
                }
            } else {
                emitByte(OP_LOAD_VAR); emitString(obj_name);
                emitByte(OP_GET_FIELD); emitString(member);
                return;
            }
        }

        // Точка или стрелка как отдельный токен: Enum.VAL, ClassName.staticMember, obj.member, obj.vec_field.push(...), obj.method()
        if (match(TOK_DOT) || match(TOK_ARROW)) {
            string member = advance().text;
            if (enum_types_.count(name) && enum_types_[name].count(member)) {
                emitByte(OP_CONST_NUM);
                emitDouble(static_cast<double>(enum_types_[name][member]));
                return;
            }
            if (!is_declared_local(name) && g_struct_registry.count(name)) {
                if (match(TOK_LPAREN)) {
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        do { parseExpression(); } while (match(TOK_COMMA));
                    }
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у статического метода '" + member + "'!");
                    string target_fn = name + "_" + member;
                    if (user_functions.count(target_fn)) {
                        emitByte(OP_CALL_USER);
                        emitU32(user_functions[target_fn].entry_ip);
                    } else {
                        emitByte(OP_CALL_USER);
                        method_call_fixups.push_back({ code.size(), target_fn });
                        emitU32(0);
                    }
                    return;
                }
                if (static_fields_.count(name) && static_fields_[name].count(member)) {
                    emitByte(OP_LOAD_VAR); emitString(static_fields_[name][member]);
                    return;
                }
            }
            bool is_vec_var = (var_vec_types_.count(name) > 0) ||
                              (is_implicit_field(name) && struct_field_vecs_.count(current_struct_context) &&
                               struct_field_vecs_[current_struct_context].count(name) > 0) ||
                              (is_implicit_field(name) && struct_field_ptr_vecs_.count(current_struct_context) &&
                               struct_field_ptr_vecs_[current_struct_context].count(name) > 0);
            string direct_vec_elem;
            if (var_vec_types_.count(name)) direct_vec_elem = var_vec_types_[name];
            else if (is_implicit_field(name) && struct_field_vecs_.count(current_struct_context) &&
                     struct_field_vecs_[current_struct_context].count(name)) {
                direct_vec_elem = struct_field_vecs_[current_struct_context][name];
            } else if (is_implicit_field(name) && struct_field_ptr_vecs_.count(current_struct_context) &&
                       struct_field_ptr_vecs_[current_struct_context].count(name)) {
                direct_vec_elem = struct_field_ptr_vecs_[current_struct_context][name];
            }

            bool struct_has_method = false;
            if (var_struct_types.count(name) && g_struct_registry.count(var_struct_types[name])) {
                const auto& mlist = g_struct_registry[var_struct_types[name]].methods;
                for (const auto& mn : mlist) {
                    if (mn == member) { struct_has_method = true; break; }
                }
            }
            if ((is_vec_var || !struct_has_method) && peek().kind == TOK_LPAREN) {
                if (member == "push" || member == "push_back") {
                    advance(); // (
                    emit_load_ident(name);
                    parseExpression();
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_push"); emitByte(2);
                    return;
                } else if (member == "pop" || member == "pop_back") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    if (!is_vec_var && member == "pop") {
                        emit_load_ident(name);
                        emitByte(OP_ARRAY_POP);
                        return;
                    }
                    if (!direct_vec_elem.empty()) emitVMVecPopElemDtor(name, direct_vec_elem);
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_pop"); emitByte(1);
                    return;
                } else if (member == "size" || member == "len") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_size"); emitByte(1);
                    return;
                } else if (member == "capacity") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_capacity"); emitByte(1);
                    return;
                } else if (member == "empty") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_empty"); emitByte(1);
                    return;
                } else if (member == "clear") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    if (!direct_vec_elem.empty()) emitVMVecElemDtorLoop(name, direct_vec_elem);
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_clear"); emitByte(1);
                    return;
                } else if (member == "reserve") {
                    advance(); // (
                    emit_load_ident(name);
                    parseExpression();
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_reserve"); emitByte(2);
                    return;
                } else if (member == "data") {
                    advance(); // (
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    emit_load_ident(name);
                    emitByte(OP_CALL_BUILTIN); emitString("__vec_data"); emitByte(1);
                    if (match(TOK_LBRACKET)) {
                        string tmp_ptr = "__vec_dp_" + to_string(vm_temp_counter_++);
                        emitByte(OP_DEF_VAR); emitString(tmp_ptr);
                        parseExpression();
                        consume(TOK_RBRACKET, "Ожидалась ']'!");
                        emitByte(OP_LOAD_VAR); emitString(tmp_ptr);
                        emitByte(OP_GET_INDEX);
                    }
                    return;
                }
            }

            emit_load_ident(name);
            string cur_struct;
            string cur_vec_elem;
            if (var_struct_types.count(name)) {
                cur_struct = var_struct_types[name];
            } else if (name == "this" && !current_struct_context.empty()) {
                cur_struct = current_struct_context;
            } else if (is_implicit_field(name) && g_struct_registry.count(current_struct_context)) {
                const auto& sdef = g_struct_registry[current_struct_context];
                auto fit = sdef.field_indices.find(name);
                if (fit != sdef.field_indices.end()) {
                    const string& sn = sdef.fields[fit->second].struct_name;
                    if (sn.rfind("__vec__:", 0) == 0) cur_vec_elem = sn.substr(8);
                    else if (sn.rfind("__vec_ptr__:", 0) == 0) cur_vec_elem = sn.substr(12);
                    else cur_struct = sn;
                }
            }

            auto is_vec_method_name = [](const string& m) -> bool {
                return m == "push" || m == "push_back" || m == "pop" || m == "pop_back" ||
                       m == "size" || m == "len" || m == "capacity" || m == "empty" ||
                       m == "clear" || m == "reserve" || m == "data";
            };
            auto cur_struct_has_method = [&](const string& m) -> bool {
                if (cur_struct.empty() || !g_struct_registry.count(cur_struct)) return false;
                for (const auto& mn : g_struct_registry[cur_struct].methods) {
                    if (mn == m) return true;
                }
                return false;
            };

            while (true) {
                if (match(TOK_LPAREN)) {
                    if (!cur_vec_elem.empty() || (!cur_struct_has_method(member) && is_vec_method_name(member))) {
                        if (member == "push" || member == "push_back") {
                            parseExpression();
                            consume(TOK_RPAREN, "Ожидалась ')' у push!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_push"); emitByte(2);
                        } else if (member == "pop" || member == "pop_back") {
                            consume(TOK_RPAREN, "Ожидалась ')' у pop!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_pop"); emitByte(1);
                        } else if (member == "size" || member == "len") {
                            consume(TOK_RPAREN, "Ожидалась ')' у size!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_size"); emitByte(1);
                        } else if (member == "capacity") {
                            consume(TOK_RPAREN, "Ожидалась ')' у capacity!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_capacity"); emitByte(1);
                        } else if (member == "empty") {
                            consume(TOK_RPAREN, "Ожидалась ')' у empty!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_empty"); emitByte(1);
                        } else if (member == "clear") {
                            consume(TOK_RPAREN, "Ожидалась ')' у clear!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_clear"); emitByte(1);
                        } else if (member == "reserve") {
                            parseExpression();
                            consume(TOK_RPAREN, "Ожидалась ')' у reserve!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_reserve"); emitByte(2);
                        } else if (member == "data") {
                            consume(TOK_RPAREN, "Ожидалась ')' у data!");
                            emitByte(OP_CALL_BUILTIN); emitString("__vec_data"); emitByte(1);
                        }
                        cur_vec_elem.clear();
                        cur_struct.clear();
                    } else {
                        uint8_t argc = 1;
                        if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                            do {
                                parseExpression();
                                argc++;
                            } while (match(TOK_COMMA));
                        }
                        consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')' у метода '" + member + "'!");
                        (void)argc;

                        string target_fn;
                        if (!cur_struct.empty()) {
                            target_fn = cur_struct + "_" + member;
                        } else if (method_to_structs.count(member) && !method_to_structs[member].empty()) {
                            target_fn = method_to_structs[member][0] + "_" + member;
                        } else {
                            target_fn = name + "_" + member;
                        }

                        if (user_functions.count(target_fn)) {
                            emitByte(OP_CALL_USER);
                            emitU32(user_functions[target_fn].entry_ip);
                        } else {
                            emitByte(OP_CALL_USER);
                            method_call_fixups.push_back({code.size(), target_fn});
                            emitU32(0);
                        }
                        auto fn_vec_it = var_vec_types_.find("__fn_ret_vec_" + target_fn);
                        if (fn_vec_it != var_vec_types_.end()) {
                            cur_vec_elem = fn_vec_it->second;
                            cur_struct.clear();
                        } else if (var_struct_types.count("__fn_ret_" + target_fn)) {
                            cur_struct = var_struct_types["__fn_ret_" + target_fn];
                            cur_vec_elem.clear();
                        } else if (var_struct_types.count("__fn_ret_ptr_" + target_fn)) {
                            cur_struct = var_struct_types["__fn_ret_ptr_" + target_fn];
                            cur_vec_elem.clear();
                        } else {
                            cur_struct.clear();
                            cur_vec_elem.clear();
                        }
                    }
                } else {
                    if (peek().kind != TOK_DOT && peek().kind != TOK_ARROW && peek().kind != TOK_LBRACKET &&
                        (match(TOK_INC) || match(TOK_DEC))) {
                        bool is_inc = (tokens[cur - 1].kind == TOK_INC);
                        string pobj = "__vm_pobj_" + to_string(vm_temp_counter_++);
                        string pold = "__vm_pold_" + to_string(vm_temp_counter_++);
                        emitByte(OP_DEF_VAR); emitString(pobj);
                        emitByte(OP_LOAD_VAR); emitString(pobj);
                        emitByte(OP_GET_FIELD); emitString(member);
                        emitByte(OP_DEF_VAR); emitString(pold);
                        emitByte(OP_LOAD_VAR); emitString(pold);
                        emitByte(OP_CONST_NUM); emitDouble(1.0);
                        emitByte(is_inc ? OP_ADD : OP_SUB);
                        emitByte(OP_LOAD_VAR); emitString(pobj);
                        emitByte(OP_SET_FIELD); emitString(member);
                        emitByte(OP_LOAD_VAR); emitString(pold);
                        return;
                    }
                    emitByte(OP_GET_FIELD); emitString(member);
                    cur_vec_elem.clear();
                    string next_struct;
                    if (!cur_struct.empty() && g_struct_registry.count(cur_struct)) {
                        const auto& sdef = g_struct_registry[cur_struct];
                        auto fit = sdef.field_indices.find(member);
                        if (fit != sdef.field_indices.end()) {
                            const string& sn = sdef.fields[fit->second].struct_name;
                            if (sn.rfind("__vec__:", 0) == 0) cur_vec_elem = sn.substr(8);
                            else if (sn.rfind("__vec_ptr__:", 0) == 0) cur_vec_elem = sn.substr(12);
                            else next_struct = sn;
                        }
                    }
                    cur_struct = next_struct;
                }
                while (match(TOK_LBRACKET)) {
                    string idx_tmp = "__ch_idx_" + to_string(vm_temp_counter_++);
                    string obj_tmp = "__ch_obj_" + to_string(vm_temp_counter_++);
                    emitByte(OP_DEF_VAR); emitString(obj_tmp);
                    parseExpression();
                    consume(TOK_RBRACKET, "Ожидалась ']' в индексации члена!");
                    emitByte(OP_DEF_VAR); emitString(idx_tmp);
                    emitByte(OP_LOAD_VAR); emitString(idx_tmp);
                    emitByte(OP_LOAD_VAR); emitString(obj_tmp);
                    emitByte(OP_GET_INDEX);
                    if (!cur_vec_elem.empty()) {
                        string elem_base = strip_ptr(cur_vec_elem);
                        cur_struct = g_struct_registry.count(elem_base) ? elem_base : "";
                        cur_vec_elem.clear();
                    }
                }
                if (match(TOK_DOT) || match(TOK_ARROW)) {
                    member = advance().text;
                } else {
                    break;
                }
            }
            return;
        }

        // Конструктор структуры/класса: Token(...)
        if (g_struct_registry.count(name) && match(TOK_LPAREN)) {
            emitByte(OP_NEW_STRUCT);
            emitString(name);
            size_t argc = 0;
            if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                do {
                    parseExpression();
                    argc++;
                } while (match(TOK_COMMA));
            }
            consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
            string ctor_fn = name + "__ctor_" + to_string(argc);
            if (user_functions.count(ctor_fn)) {
                emitByte(OP_CALL_USER);
                emitU32(user_functions[ctor_fn].entry_ip);
            } else {
                for (size_t k = 0; k < argc; ++k) emitByte(OP_POP);
            }
            return;
        }

        // Создание потока или асинхронной задачи: thread(fn, args...) или async(fn, args...)
        if ((name == "thread" || name == "async") && match(TOK_LPAREN)) {
            requireLib("thread", "!thread!", name + "()", tok_line);
            string fn_target;
            if (peek().kind == TOK_IDENT || peek().kind == TOK_STRING) {
                fn_target = advance().text;
            } else {
                reportError(tok_line, "Ожидалось имя функции в качестве первого аргумента " + name + "()!");
            }
            uint8_t argc = 0;
            while (match(TOK_COMMA)) {
                parseExpression();
                argc++;
            }
            consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");

            emitByte(name == "thread" ? OP_THREAD_SPAWN : OP_ASYNC_SPAWN);
            if (user_functions.count(fn_target)) {
                emitU32(user_functions[fn_target].entry_ip);
            } else {
                thread_spawn_fixups.push_back({code.size(), fn_target});
                emitU32(0);
            }
            emitByte(argc);
            return;
        }

        if (match(TOK_LPAREN)) {
            if (!current_struct_context.empty() && g_struct_registry.count(current_struct_context)) {
                const auto& mlist = g_struct_registry[current_struct_context].methods;
                if (std::find(mlist.begin(), mlist.end(), name) != mlist.end()) {
                    bool is_stat = static_methods_.count(current_struct_context) &&
                                   static_methods_[current_struct_context].count(name);
                    if (!is_stat) {
                        emitByte(OP_LOAD_VAR); emitString("this");
                    }
                    if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                        do {
                            parseExpression();
                        } while (match(TOK_COMMA));
                    }
                    consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");
                    string target_fn = current_struct_context + "_" + name;
                    if (user_functions.count(target_fn)) {
                        emitByte(OP_CALL_USER);
                        emitU32(user_functions[target_fn].entry_ip);
                    } else {
                        emitByte(OP_CALL_USER);
                        method_call_fixups.push_back({code.size(), target_fn});
                        emitU32(0);
                    }
                    return;
                }
            }
            uint8_t argc = 0;
            if (peek().kind != TOK_RPAREN && peek().kind != TOK_EOF) {
                do {
                    parseExpression();
                    argc++;
                } while (match(TOK_COMMA));
            }
            consume(TOK_RPAREN, "Ожидалась закрывающая круглая скобка ')'!");

            std::string resolved_fn = resolveUserFunc(name);
            if (!resolved_fn.empty()) {
                emitByte(OP_CALL_USER);
                emitU32(user_functions.at(resolved_fn).entry_ip);
                return;
            }
            if (argc == 0 && func_table.count(name)) {
                emitByte(OP_CALL_FUNC);
                emitU32(func_table[name]);
                return;
            }

            if (name == "ls" && !has_filesystem_struct) {
                reportError(tok_line, "Ошибка компиляции: вызов 'ls()' требует предварительного объявления файловой структуры через virtual_struct { ... } или physical_struct('путь')!");
            }
            checkBuiltinLibraryRequirement(name, tok_line);
            emitByte(OP_CALL_BUILTIN);
            emitString(name);
            emitByte(argc);
            return;
        }

        if (match(TOK_INC) || match(TOK_DEC)) {
            bool is_inc = (tokens[cur - 1].kind == TOK_INC);
            if (is_implicit_field(name)) {
                string pold = "__vm_iold_" + to_string(vm_temp_counter_++);
                emitByte(OP_LOAD_VAR); emitString("this");
                emitByte(OP_GET_FIELD); emitString(name);
                emitByte(OP_DEF_VAR); emitString(pold);
                emitByte(OP_LOAD_VAR); emitString(pold);
                emitByte(OP_CONST_NUM); emitDouble(1.0);
                emitByte(is_inc ? OP_ADD : OP_SUB);
                emitByte(OP_LOAD_VAR); emitString("this");
                emitByte(OP_SET_FIELD); emitString(name);
                emitByte(OP_LOAD_VAR); emitString(pold);
                return;
            }
            emitByte(OP_LOAD_VAR); emitString(name);
            emitByte(OP_LOAD_VAR); emitString(name);
            emitByte(OP_CONST_NUM); emitDouble(1.0);
            emitByte(is_inc ? OP_ADD : OP_SUB);
            if (char_vars_.count(name)) emitByte(OP_TO_CHAR);
            emitByte(OP_STORE_VAR); emitString(name);
            return;
        }

        emit_load_ident(name);
        return;
    }

    if (peek().kind == TOK_EOF) {
        reportError(peek().line, "Непредвиденный конец файла: ожидалось выражение!");
    } else {
        reportError(peek().line, "Ожидалось выражение, но получен токен '" + peek().text + "'!");
        advance();
    }
    emitByte(OP_CONST_NUM);
    emitDouble(0.0);
}

