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

std::unique_ptr<FunctionDeclAST> GrassParser::parseFunction(const std::string& ret_type, int ret_ptr, const std::string& name,
                                                            const SourceSpan& decl_start, const TypeRef& ret_tref) {
    SourceSpan name_sp = peek(-1).span;
    SourceSpan start_sp = decl_start.isValid() ? decl_start : name_sp;
    SourceSpan end_sp = name_sp;

    if (!match(TOK_LPAREN)) {
        reportError(peek().span, "E105",
                    tr("ожидалась '(' после имени функции '" + name + "'",
                       "expected '(' after function name '" + name + "'"),
                    tr("Заключите параметры в круглые скобки '(' и ')'",
                       "Enclose parameters in '(' and ')'"));
    }

    bool is_varargs = false;
    std::vector<ParamDecl> params;
    if (!check(TOK_RPAREN) && !isAtEnd()) {
        do {
            if (match(TOK_ELLIPSIS)) {
                is_varargs = true;
                break;
            }
            std::string ptype = "var";
            int pptr = 0;
            TypeRef ptref;
            if (isTypeStart() || isTypeName(peek().text) || isVarKeyword(peek().text)) {
                parseTypeSpec(ptype, pptr, &ptref);
            }
            if (peek().kind == TOK_IDENT) {
                auto ptok = advance();
                SourceSpan pspan = ptref.span.isValid() ? SourceSpan::merge(ptref.span, ptok.span) : ptok.span;
                params.emplace_back(ptype, ptok.text, pptr, pspan, ptref);
            } else if (ptype == "void" && pptr == 0 && check(TOK_RPAREN)) {
                break;
            } else if (check(TOK_COMMA) || check(TOK_RPAREN)) {
                std::string anon = "_arg" + std::to_string(params.size());
                params.emplace_back(ptype, anon, pptr, ptref.span, ptref);
            } else {
                reportError(peek().span, "E103",
                            tr("ожидалось имя параметра функции '" + name + "'",
                               "expected parameter name"),
                            tr("Укажите идентификатор параметра",
                               "Provide identifier for parameter"));
                if (!check(TOK_COMMA) && !check(TOK_RPAREN) && !isAtEnd()) advance();
            }
        } while (match(TOK_COMMA));
    }

    if (match(TOK_RPAREN)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E105",
                    tr("ожидалась ')' после списка параметров функции '" + name + "'",
                       "expected ')' after parameter list in function '" + name + "'"),
                    tr("Закройте список параметров символом ')'",
                       "Close parameter list with ')'"));
    }

    bool is_const_method = false;
    bool is_override_kw = false;
    bool is_final_kw = false;
    while (peek().kind == TOK_IDENT &&
           (peek().text == "const" || peek().text == "override" || peek().text == "final" || peek().text == "noexcept")) {
        std::string kw = advance().text;
        end_sp = peek(-1).span;
        if (kw == "const") is_const_method = true;
        else if (kw == "override") is_override_kw = true;
        else if (kw == "final") is_final_kw = true;
    }

    std::unique_ptr<BlockStmtAST> body = nullptr;
    if (check(TOK_LBRACE)) {
        body = parseBlock();
        if (body) end_sp = body->span;
    } else if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' для тела функции или ';' для объявления '" + name + "'",
                       "expected '{' for function body or ';' for declaration"),
                    tr("Добавьте тело функции в фигурных скобках '{ ... }'",
                       "Provide function body block"));
        synchronize();
    }

    SourceSpan full_sp = SourceSpan::merge(start_sp, end_sp);
    auto fn_node = std::make_unique<FunctionDeclAST>(full_sp, ret_type, ret_ptr, name, std::move(params), std::move(body),
                                                     false, false, false, false, AccessLevel::Default, ret_tref);
    fn_node->is_variadic = is_varargs;
    fn_node->is_const_method = is_const_method;
    if (is_override_kw) { fn_node->is_override = true; fn_node->is_virtual = true; }
    if (is_final_kw) fn_node->is_final = true;
    return fn_node;
}

std::unique_ptr<FunctionDeclAST> GrassParser::parseConstructor(const std::string& class_name, AccessLevel access) {
    SourceSpan start_sp = peek(-1).span;
    SourceSpan end_sp = start_sp;
    if (!match(TOK_LPAREN)) {
        reportError(peek().span, "E105",
                    tr("ожидалась '(' в конструкторе '" + class_name + "'",
                       "expected '(' in constructor '" + class_name + "'"),
                    tr("Заключите параметры конструктора в '(' и ')'",
                       "Enclose constructor parameters in '(' and ')'"));
    }

    std::vector<ParamDecl> params;
    if (!check(TOK_RPAREN) && !isAtEnd()) {
        do {
            std::string ptype = "var";
            int pptr = 0;
            TypeRef ptref;
            if (isTypeStart() || isTypeName(peek().text) || isVarKeyword(peek().text)) {
                parseTypeSpec(ptype, pptr, &ptref);
            }
            if (peek().kind == TOK_IDENT) {
                auto ptok = advance();
                SourceSpan pspan = ptref.span.isValid() ? SourceSpan::merge(ptref.span, ptok.span) : ptok.span;
                params.emplace_back(ptype, ptok.text, pptr, pspan, ptref);
            } else if (check(TOK_COMMA) || check(TOK_RPAREN)) {
                std::string anon = "_arg" + std::to_string(params.size());
                params.emplace_back(ptype, anon, pptr, ptref.span, ptref);
            } else {
                reportError(peek().span, "E103",
                            tr("ожидалось имя параметра в конструкторе '" + class_name + "'",
                               "expected parameter name in constructor '" + class_name + "'"),
                            tr("Укажите имя параметра", "Provide parameter name"));
                if (!check(TOK_COMMA) && !check(TOK_RPAREN) && !isAtEnd()) advance();
            }
        } while (match(TOK_COMMA));
    }
    if (match(TOK_RPAREN)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E105",
                    tr("ожидалась ')' после списка параметров конструктора",
                       "expected ')' closing constructor parameter list"),
                    tr("Закройте список параметров символом ')'", "Close with ')'"));
    }

    // Optional C++ member initializer list: : field1(val1), field2(val2)
    std::vector<MemberInitAST> inits;
    if (match(TOK_COLON)) {
        do {
            if (peek().kind != TOK_IDENT) {
                reportError(peek().span, "E103",
                            tr("ожидалось имя поля в списке инициализации конструктора",
                               "expected member name in constructor initializer list"),
                            tr("Укажите имя поля", "Specify field name"));
                break;
            }
            MemberInitAST mi;
            mi.span = peek().span;
            mi.member_name = advance().text;
            if (match(TOK_LPAREN)) {
                if (!check(TOK_RPAREN) && !isAtEnd()) {
                    do {
                        mi.args.push_back(parseExpression());
                    } while (match(TOK_COMMA));
                }
                if (match(TOK_RPAREN)) {
                    mi.span = SourceSpan::merge(mi.span, peek(-1).span);
                    end_sp = mi.span;
                } else {
                    reportError(missingTokenSpanAfterPrev(), "E105",
                                tr("ожидалась ')' после инициализатора поля '" + mi.member_name + "'",
                                   "expected ')' after member initializer for '" + mi.member_name + "'"),
                                tr("Закройте скобку ')'", "Close with ')'"));
                }
            }
            inits.push_back(std::move(mi));
        } while (match(TOK_COMMA));
    }

    std::unique_ptr<BlockStmtAST> body = nullptr;
    if (check(TOK_LBRACE)) {
        body = parseBlock();
        if (body) end_sp = body->span;
    } else if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' для тела конструктора '" + class_name + "'",
                       "expected '{' for constructor body"),
                    tr("Добавьте тело конструктора", "Provide constructor body"));
        synchronize();
    }

    auto ctor = std::make_unique<FunctionDeclAST>(SourceSpan::merge(start_sp, end_sp), "void", 0, class_name,
                                                  std::move(params), std::move(body), true, false, false, true, access);
    ctor->member_inits = std::move(inits);
    return ctor;
}

std::unique_ptr<EnumDeclAST> GrassParser::parseEnum() {
    SourceSpan start_sp = advance().span; // consume 'enum'
    bool is_scoped = checkIdent("class") || checkIdent("struct");
    if (is_scoped) advance();

    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя перечисления после 'enum'",
                       "expected enum name after 'enum'"),
                    tr("Укажите идентификатор перечисления", "Provide enum identifier"));
        synchronize();
        return nullptr;
    }
    std::string ename = advance().text;
    custom_types.insert(ename);
    enum_types.insert(ename);

    if (match(TOK_COLON)) {
        if (peek().kind == TOK_IDENT) advance(); // underlying type
    }

    if (!match(TOK_LBRACE)) {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' после имени перечисления '" + ename + "'",
                       "expected '{' after enum name '" + ename + "'"),
                    tr("Откройте тело перечисления скобкой '{'", "Open enum body with '{'"));
        synchronize();
        return nullptr;
    }

    std::vector<EnumEntryAST> entries;
    int64_t next_val = 0;
    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_COMMA) || match(TOK_SEMI)) continue;
        if (peek().kind != TOK_IDENT) {
            reportError(peek().span, "E103",
                        tr("ожидался идентификатор константы в перечислении '" + ename + "'",
                           "expected enum constant identifier in '" + ename + "'"),
                        tr("Укажите имя константы", "Provide constant name"));
            synchronize();
            break;
        }
        EnumEntryAST entry;
        entry.span = peek().span;
        entry.name = advance().text;
        if (match(TOK_ASSIGN)) {
            bool neg = match(TOK_MINUS);
            if (peek().kind == TOK_NUMBER) {
                GrassToken ntok = advance();
                int64_t v = static_cast<int64_t>(ntok.num_val);
                next_val = neg ? -v : v;
                entry.span = SourceSpan::merge(entry.span, ntok.span);
            } else {
                reportError(peek().span, "E108",
                            tr("ожидался целочисленный литерал в инициализаторе перечисления",
                               "expected integer literal in enum initializer"),
                            tr("Присвойте целое число", "Assign integer value"));
            }
        }
        entry.value = next_val;
        next_val++;
        entries.push_back(std::move(entry));
        match(TOK_COMMA);
    }

    SourceSpan end_sp = start_sp;
    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась '}' в конце перечисления '" + ename + "'",
                       "expected '}' closing enum '" + ename + "'"),
                    tr("Закройте перечисление скобкой '}'", "Close enum with '}'"));
    }
    if (match(TOK_SEMI)) end_sp = peek(-1).span;
    return std::make_unique<EnumDeclAST>(SourceSpan::merge(start_sp, end_sp), ename, is_scoped, std::move(entries));
}

static bool isDeclModifierToken(const std::string& t) {
    return t == "public" || t == "private" || t == "protected" ||
           t == "final" || t == "abstract" || t == "static" ||
           t == "virtual" || t == "override" || t == "export" || t == "inline" ||
           t == "extern";
}

std::unique_ptr<StructDeclAST> GrassParser::parseStruct(bool is_packed) {
    SourceSpan start_sp = advance().span;
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя структуры после 'struct'",
                       "expected struct name after 'struct'"),
                    tr("Укажите имя структуры", "Provide struct identifier"));
        synchronize();
        return nullptr;
    }
    std::string sname = advance().text;
    custom_types.insert(sname);
    if (!match(TOK_LBRACE)) {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' после имени структуры '" + sname + "'",
                       "expected '{' after struct name"),
                    tr("Откройте тело структуры скобкой '{'", "Open struct body with '{'"));
        synchronize();
        return nullptr;
    }

    std::vector<FieldDecl> fields;
    std::vector<std::unique_ptr<FunctionDeclAST>> methods;

    AccessLevel cur_access = AccessLevel::Public;
    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_SEMI)) continue;
        if ((checkIdent("public") || checkIdent("private") || checkIdent("protected")) && peek(1).kind == TOK_COLON) {
            std::string sec = advance().text;
            advance(); // ':'
            cur_access = (sec == "private") ? AccessLevel::Private : (sec == "protected" ? AccessLevel::Protected : AccessLevel::Public);
            continue;
        }
        AccessLevel m_acc = cur_access;
        bool m_fin = false, m_virt = false, m_stat = false, m_over = false;
        SourceSpan mod_start = peek().span;
        bool has_mod = false;
        while (peek().kind == TOK_IDENT && isDeclModifierToken(peek().text)) {
            has_mod = true;
            std::string mod = advance().text;
            if (mod == "public") m_acc = AccessLevel::Public;
            else if (mod == "private") m_acc = AccessLevel::Private;
            else if (mod == "protected") m_acc = AccessLevel::Protected;
            else if (mod == "final") m_fin = true;
            else if (mod == "virtual") m_virt = true;
            else if (mod == "static") m_stat = true;
            else if (mod == "override") m_over = true;
        }
        if (match(TOK_TILDE)) {
            SourceSpan dspan = peek(-1).span;
            if (peek().kind != TOK_IDENT) {
                reportError(peek().span, "E103",
                            tr("ожидалось имя структуры после '~'",
                               "expected struct name after '~'"),
                            tr("Объявите деструктор как ~" + sname + "()",
                               "Declare destructor as ~" + sname + "()"));
                synchronize();
                continue;
            }
            std::string dname = advance().text;
            auto dtor = parseFunction("void", 0, "~" + dname, dspan);
            dtor->span = SourceSpan::merge(dspan, dtor->span);
            dtor->is_method = true;
            dtor->is_destructor = true;
            dtor->is_virtual = dtor->is_virtual || m_virt;
            dtor->access = m_acc;
            methods.push_back(std::move(dtor));
            continue;
        }
        if (peek().kind == TOK_IDENT && peek().text == sname && peek(1).kind == TOK_LPAREN) {
            advance(); // class name
            auto ctor = parseConstructor(sname, m_acc);
            ctor->is_final = m_fin;
            methods.push_back(std::move(ctor));
            continue;
        }
        if (checkIdent("fn")) {
            SourceSpan fn_kw_sp = advance().span;
            if (peek().kind != TOK_IDENT) {
                reportError(peek().span, "E103",
                            tr("ожидалось имя метода после 'fn' в структуре '" + sname + "'",
                               "expected method name after 'fn' in struct"),
                            tr("Укажите идентификатор метода", "Provide method identifier"));
                synchronize();
                continue;
            }
            std::string fname = advance().text;
            auto fn = parseFunction("auto", 0, fname, has_mod ? mod_start : fn_kw_sp);
            fn->is_method = true;
            fn->is_virtual = m_virt;
            fn->is_final = m_fin;
            fn->is_override = m_over;
            fn->is_static = m_stat;
            fn->access = m_acc;
            methods.push_back(std::move(fn));
            continue;
        }
        if (peek().kind == TOK_IDENT && (peek(1).kind == TOK_COLON || peek(1).kind == TOK_ASSIGN)) {
            GrassToken ftok = advance();
            std::string fname = ftok.text;
            advance(); // ':' or '='
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            SourceSpan fspan = SourceSpan::merge(ftok.span, tref.span);
            fields.emplace_back(tname, fname, ptr, fspan, m_acc, m_fin, m_stat, tref);
            match(TOK_COMMA);
            match(TOK_SEMI);
            continue;
        }
        if (isTypeStart()) {
            SourceSpan type_start = has_mod ? mod_start : peek().span;
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            if (peek().kind == TOK_IDENT) {
                GrassToken ntok = advance();
                std::string fname = ntok.text;
                if (check(TOK_LPAREN)) {
                    auto fn = parseFunction(tname, ptr, fname, type_start, tref);
                    fn->is_method = true;
                    fn->is_virtual = fn->is_virtual || m_virt;
                    fn->is_final = fn->is_final || m_fin;
                    fn->is_override = fn->is_override || m_over;
                    fn->is_static = m_stat;
                    fn->access = m_acc;
                    methods.push_back(std::move(fn));
                } else {
                    SourceSpan fspan = SourceSpan::merge(type_start, ntok.span);
                    if (match(TOK_ASSIGN)) {
                        auto def_expr = parseExpression();
                        if (def_expr) fspan = SourceSpan::merge(fspan, def_expr->span);
                    }
                    if (match(TOK_SEMI)) fspan = SourceSpan::merge(fspan, peek(-1).span);
                    fields.emplace_back(tname, fname, ptr, fspan, m_acc, m_fin, m_stat, tref);
                }
            } else {
                reportError(peek().span, "E103",
                            tr("ожидалось имя поля или метода в структуре '" + sname + "'",
                               "expected field or method name in struct"),
                            tr("Укажите корректный идентификатор", "Provide valid identifier"));
                synchronize();
            }
        } else {
            reportError(peek().span, "E101",
                        tr("непредвиденный токен '" + peek().text + "' в теле структуры '" + sname + "'",
                           "unexpected token '" + peek().text + "' in struct body"),
                        tr("Объявите поле или метод", "Declare field or method"));
            synchronize();
        }
    }

    SourceSpan end_sp = start_sp;
    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась '}' в конце определения структуры '" + sname + "'",
                       "expected '}' at end of struct definition"),
                    tr("Закройте определение структуры скобкой '}'",
                       "Close struct definition with '}'"));
    }
    if (match(TOK_SEMI)) end_sp = peek(-1).span;

    return std::make_unique<StructDeclAST>(SourceSpan::merge(start_sp, end_sp), sname, std::move(fields), std::move(methods), is_packed);
}

std::unique_ptr<ClassDeclAST> GrassParser::parseClass() {
    SourceSpan start_sp = advance().span;
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя класса после 'class'",
                       "expected class name after 'class'"),
                    tr("Укажите имя класса", "Provide class name"));
        synchronize();
        return nullptr;
    }
    std::string cname = advance().text;
    custom_types.insert(cname);
    if (checkIdent("final")) advance();
    std::string base_class;
    if (match(TOK_COLON)) {
        if (checkIdent("public") || checkIdent("private") || checkIdent("protected")) {
            advance();
        }
        if (peek().kind == TOK_IDENT) {
            base_class = advance().text;
            while (match(TOK_COLON_COLON)) {
                if (peek().kind == TOK_IDENT) base_class += "::" + advance().text;
                else break;
            }
            while (match(TOK_COMMA)) {
                if (checkIdent("public") || checkIdent("private") || checkIdent("protected")) advance();
                if (peek().kind == TOK_IDENT) {
                    advance();
                    while (match(TOK_COLON_COLON)) {
                        if (peek().kind == TOK_IDENT) advance();
                        else break;
                    }
                }
            }
        } else {
            reportError(peek().span, "E103",
                        tr("ожидалось имя базового класса после ':'",
                           "expected base class name after ':'"),
                        tr("Укажите имя наследуемого класса",
                           "Provide inherited class name"));
        }
    } else if (checkIdent("extends")) {
        advance();
        if (peek().kind == TOK_IDENT) {
            base_class = advance().text;
        } else {
            reportError(peek().span, "E103",
                        tr("ожидалось имя базового класса после 'extends'",
                           "expected base class name after 'extends'"),
                        tr("Укажите имя наследуемого класса",
                           "Provide inherited class name"));
        }
    }
    if (checkIdent("implements")) {
        advance();
        while (peek().kind == TOK_IDENT) {
            advance();
            if (!match(TOK_COMMA)) break;
        }
    }

    if (!match(TOK_LBRACE)) {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' после имени класса '" + cname + "'",
                       "expected '{' after class name"),
                    tr("Откройте тело класса скобкой '{'", "Open class body with '{'"));
        synchronize();
        return nullptr;
    }

    std::vector<FieldDecl> fields;
    std::vector<std::unique_ptr<FunctionDeclAST>> methods;
    AccessLevel cur_access = AccessLevel::Default;

    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_SEMI)) continue;
        if ((checkIdent("public") || checkIdent("private") || checkIdent("protected")) && peek(1).kind == TOK_COLON) {
            std::string sec = advance().text;
            advance(); // ':'
            cur_access = (sec == "private") ? AccessLevel::Private : (sec == "protected" ? AccessLevel::Protected : AccessLevel::Public);
            continue;
        }
        AccessLevel m_acc = cur_access;
        bool m_fin = false, m_virt = false, m_stat = false, m_over = false;
        SourceSpan mod_start = peek().span;
        bool has_mod = false;
        while (peek().kind == TOK_IDENT && isDeclModifierToken(peek().text)) {
            has_mod = true;
            std::string mod = advance().text;
            if (mod == "public") m_acc = AccessLevel::Public;
            else if (mod == "private") m_acc = AccessLevel::Private;
            else if (mod == "protected") m_acc = AccessLevel::Protected;
            else if (mod == "final") m_fin = true;
            else if (mod == "virtual") m_virt = true;
            else if (mod == "static") m_stat = true;
            else if (mod == "override") m_over = true;
        }
        if (match(TOK_TILDE)) {
            SourceSpan dspan = peek(-1).span;
            if (peek().kind != TOK_IDENT) {
                reportError(peek().span, "E103",
                            tr("ожидалось имя класса после '~'",
                               "expected class name after '~'"),
                            tr("Объявите деструктор как ~" + cname + "()",
                               "Declare destructor as ~" + cname + "()"));
                synchronize();
                continue;
            }
            std::string dname = advance().text;
            auto dtor = parseFunction("void", 0, "~" + dname, dspan);
            dtor->span = SourceSpan::merge(dspan, dtor->span);
            dtor->is_method = true;
            dtor->is_destructor = true;
            dtor->is_virtual = dtor->is_virtual || m_virt;
            dtor->access = m_acc;
            methods.push_back(std::move(dtor));
            continue;
        }
        if (peek().kind == TOK_IDENT && peek().text == cname && peek(1).kind == TOK_LPAREN) {
            advance(); // class name
            auto ctor = parseConstructor(cname, m_acc);
            ctor->is_final = m_fin;
            methods.push_back(std::move(ctor));
            continue;
        }
        if (checkIdent("fn")) {
            SourceSpan fn_kw_sp = advance().span;
            if (peek().kind != TOK_IDENT) {
                reportError(peek().span, "E103",
                            tr("ожидалось имя метода после 'fn' в классе '" + cname + "'",
                               "expected method name after 'fn' in class"),
                            tr("Укажите идентификатор метода", "Provide method identifier"));
                synchronize();
                continue;
            }
            std::string fname = advance().text;
            auto fn = parseFunction("auto", 0, fname, has_mod ? mod_start : fn_kw_sp);
            fn->is_method = true;
            fn->is_virtual = m_virt;
            fn->is_final = m_fin;
            fn->is_override = m_over;
            fn->is_static = m_stat;
            fn->access = m_acc;
            methods.push_back(std::move(fn));
            continue;
        }
        if (peek().kind == TOK_IDENT && (peek(1).kind == TOK_COLON || peek(1).kind == TOK_ASSIGN)) {
            GrassToken ftok = advance();
            std::string fname = ftok.text;
            advance(); // ':' or '='
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            SourceSpan fspan = SourceSpan::merge(ftok.span, tref.span);
            fields.emplace_back(tname, fname, ptr, fspan, m_acc, m_fin, m_stat, tref);
            match(TOK_COMMA);
            match(TOK_SEMI);
            continue;
        }
        if (isTypeStart() || isTypeName(peek().text)) {
            SourceSpan type_start = has_mod ? mod_start : peek().span;
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            if (peek().kind == TOK_IDENT) {
                GrassToken ntok = advance();
                std::string fname = ntok.text;
                if (check(TOK_LPAREN)) {
                    auto fn = parseFunction(tname, ptr, fname, type_start, tref);
                    fn->is_method = true;
                    fn->is_virtual = fn->is_virtual || m_virt;
                    fn->is_final = fn->is_final || m_fin;
                    fn->is_override = fn->is_override || m_over;
                    fn->is_static = m_stat;
                    fn->access = m_acc;
                    methods.push_back(std::move(fn));
                } else {
                    SourceSpan fspan = SourceSpan::merge(type_start, ntok.span);
                    if (match(TOK_ASSIGN)) {
                        auto def_expr = parseExpression();
                        if (def_expr) fspan = SourceSpan::merge(fspan, def_expr->span);
                    }
                    if (match(TOK_SEMI)) fspan = SourceSpan::merge(fspan, peek(-1).span);
                    fields.emplace_back(tname, fname, ptr, fspan, m_acc, m_fin, m_stat, tref);
                }
            } else {
                reportError(peek().span, "E103",
                            tr("ожидалось имя поля или метода в классе '" + cname + "'",
                               "expected field or method name in class"),
                            tr("Укажите корректный идентификатор", "Provide valid identifier"));
                synchronize();
            }
        } else {
            reportError(peek().span, "E101",
                        tr("непредвиденный токен '" + peek().text + "' в теле класса '" + cname + "'",
                           "unexpected token '" + peek().text + "' in class body"),
                        tr("Объявите поле или метод", "Declare field or method"));
            synchronize();
        }
    }

    SourceSpan end_sp = start_sp;
    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась '}' в конце определения класса '" + cname + "'",
                       "expected '}' at end of class definition"),
                    tr("Закройте определение класса скобкой '}'",
                       "Close class definition with '}'"));
    }
    if (match(TOK_SEMI)) end_sp = peek(-1).span;

    return std::make_unique<ClassDeclAST>(SourceSpan::merge(start_sp, end_sp), cname, base_class, std::move(fields), std::move(methods));
}

std::unique_ptr<ModuleDeclAST> GrassParser::parseModule() {
    SourceSpan start_sp = advance().span;
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя модуля после 'module'",
                       "expected module name after 'module'"),
                    tr("Укажите имя модуля", "Provide module name"));
        synchronize();
        return nullptr;
    }
    std::string mname = advance().text;
    if (!match(TOK_LBRACE)) {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' после имени модуля '" + mname + "'",
                       "expected '{' after module name"),
                    tr("Откройте тело модуля скобкой '{'", "Open module body with '{'"));
        synchronize();
        return nullptr;
    }

    auto mod = std::make_unique<ModuleDeclAST>(start_sp, mname);

    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_SEMI)) continue;
        while (peek().kind == TOK_IDENT && isDeclModifierToken(peek().text) &&
               !checkIdent("struct") && !checkIdent("class") && !checkIdent("enum")) {
            advance();
        }
        if (checkIdent("struct")) {
            auto st = parseStruct();
            if (st) mod->structs.push_back(std::move(st));
        } else if (checkIdent("class")) {
            auto cls = parseClass();
            if (cls) mod->classes.push_back(std::move(cls));
        } else if (checkIdent("enum")) {
            auto en = parseEnum();
            if (en) mod->enums.push_back(std::move(en));
        } else if (isTypeStart()) {
            SourceSpan type_start = peek().span;
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            if (peek().kind == TOK_IDENT && peek(1).kind == TOK_LPAREN) {
                std::string fname = advance().text;
                mod->functions.push_back(parseFunction(tname, ptr, fname, type_start, tref));
            } else {
                reportError(peek().span, "E101",
                            tr("ожидалось объявление функции в модуле",
                               "expected function declaration in module"),
                            tr("Внутри модуля допускаются только функции, структуры, классы и перечисления",
                               "Only functions, structs, and classes are allowed inside modules"));
                synchronize();
            }
        } else {
            reportError(peek().span, "E101",
                        tr("непредвиденный токен '" + peek().text + "' в модуле",
                           "unexpected token in module"),
                        tr("Внутри модуля допускаются только объявления",
                           "Only declarations allowed inside module"));
            synchronize();
        }
    }

    SourceSpan end_sp = start_sp;
    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась '}' для закрытия модуля '" + mname + "'",
                       "expected '}' to close module"),
                    tr("Закройте определение модуля скобкой '}'",
                       "Close module definition with '}'"));
    }
    mod->span = SourceSpan::merge(start_sp, end_sp);
    return mod;
}

static void applyLinkageFlags(DeclAST* decl, bool ext_c, bool exp_c, bool ext_cpp, bool exp_cpp) {
    if (!decl) return;
    if (decl->node_kind == NodeKind::FunctionDecl) {
        auto* fn = static_cast<FunctionDeclAST*>(decl);
        fn->is_extern_c = fn->is_extern_c || ext_c;
        fn->is_export_c = fn->is_export_c || exp_c;
        fn->is_extern_cpp = fn->is_extern_cpp || ext_cpp;
        fn->is_export_cpp = fn->is_export_cpp || exp_cpp;
    } else if (decl->node_kind == NodeKind::StructDecl) {
        auto* st = static_cast<StructDeclAST*>(decl);
        st->is_extern_c = st->is_extern_c || ext_c;
        st->is_export_c = st->is_export_c || exp_c;
        st->is_extern_cpp = st->is_extern_cpp || ext_cpp;
        st->is_export_cpp = st->is_export_cpp || exp_cpp;
        for (auto& m : st->methods) {
            applyLinkageFlags(m.get(), ext_c, exp_c, ext_cpp, exp_cpp);
        }
    } else if (decl->node_kind == NodeKind::ClassDecl) {
        auto* cls = static_cast<ClassDeclAST*>(decl);
        cls->is_extern_c = cls->is_extern_c || ext_c;
        cls->is_export_c = cls->is_export_c || exp_c;
        cls->is_extern_cpp = cls->is_extern_cpp || ext_cpp;
        cls->is_export_cpp = cls->is_export_cpp || exp_cpp;
        for (auto& m : cls->methods) {
            applyLinkageFlags(m.get(), ext_c, exp_c, ext_cpp, exp_cpp);
        }
    } else if (decl->node_kind == NodeKind::NamespaceDecl) {
        auto* ns = static_cast<NamespaceDeclAST*>(decl);
        for (auto& d : ns->declarations) {
            applyLinkageFlags(d.get(), ext_c, exp_c, ext_cpp, exp_cpp);
        }
        for (auto& s : ns->statements) {
            if (s && s->node_kind == NodeKind::VarDeclStmt) {
                auto* vd = static_cast<VarDeclStmtAST*>(s.get());
                vd->is_extern_c = vd->is_extern_c || ext_c;
                vd->is_export_c = vd->is_export_c || exp_c;
                vd->is_extern_cpp = vd->is_extern_cpp || ext_cpp;
                vd->is_export_cpp = vd->is_export_cpp || exp_cpp;
            }
        }
    }
}

void GrassParser::parseLinkageBlock(bool mod_extern_c, bool mod_export_c, bool mod_extern_cpp, bool mod_export_cpp,
                                    std::vector<std::unique_ptr<DeclAST>>& out_decls,
                                    std::vector<std::unique_ptr<StmtAST>>& out_stmts) {
    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_SEMI)) continue;
        SourceSpan mod_start = peek().span;
        bool has_mod = false;
        bool inner_ext_c = mod_extern_c, inner_exp_c = mod_export_c;
        bool inner_ext_cpp = mod_extern_cpp, inner_exp_cpp = mod_export_cpp;
        bool mod_packed = false;
        while (peek().kind == TOK_IDENT) {
            if (peek().text == "extern") {
                has_mod = true;
                advance();
                if (check(TOK_STRING) && peek().text == "C++") {
                    advance();
                    inner_ext_cpp = true;
                } else {
                    if (check(TOK_STRING) && peek().text == "C") advance();
                    inner_ext_c = true;
                }
            } else if (peek().text == "export") {
                has_mod = true;
                advance();
                if (check(TOK_STRING) && peek().text == "C++") {
                    advance();
                    inner_exp_cpp = true;
                } else {
                    if (check(TOK_STRING) && peek().text == "C") advance();
                    inner_exp_c = true;
                }
            } else if (peek().text == "packed" && peek(1).kind == TOK_IDENT && peek(1).text == "struct") {
                has_mod = true;
                advance();
                mod_packed = true;
            } else if (isDeclModifierToken(peek().text)) {
                has_mod = true;
                advance();
            } else {
                break;
            }
        }
        if (has_mod && match(TOK_LBRACE)) {
            parseLinkageBlock(inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp, out_decls, out_stmts);
            match(TOK_RBRACE);
            continue;
        }
        if (peek().kind == TOK_NAMESPACE || checkIdent("namespace")) {
            auto inner_ns = parseNamespace();
            if (inner_ns) {
                applyLinkageFlags(inner_ns.get(), inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp);
                out_decls.push_back(std::move(inner_ns));
            }
        } else if (checkIdent("struct")) {
            auto st = parseStruct(mod_packed);
            if (st) {
                applyLinkageFlags(st.get(), inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp);
                out_decls.push_back(std::move(st));
            }
        } else if (checkIdent("class")) {
            auto cls = parseClass();
            if (cls) {
                applyLinkageFlags(cls.get(), inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp);
                out_decls.push_back(std::move(cls));
            }
        } else if (checkIdent("enum")) {
            auto en = parseEnum();
            if (en) out_decls.push_back(std::move(en));
        } else if (checkIdent("fn") || checkIdent("fun")) {
            SourceSpan fn_sp = has_mod ? mod_start : peek().span;
            advance();
            if (peek().kind == TOK_IDENT) {
                std::string fname = advance().text;
                auto fn = parseFunction("auto", 0, fname, fn_sp);
                if (fn) {
                    applyLinkageFlags(fn.get(), inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp);
                    out_decls.push_back(std::move(fn));
                }
            }
        } else if (isTypeStart()) {
            SourceSpan ts = has_mod ? mod_start : peek().span;
            std::string tn; int pd = 0; TypeRef tr;
            parseTypeSpec(tn, pd, &tr);
            if (peek().kind == TOK_IDENT && peek(1).kind == TOK_LPAREN) {
                std::string fname = advance().text;
                auto fn = parseFunction(tn, pd, fname, ts, tr);
                if (fn) {
                    applyLinkageFlags(fn.get(), inner_ext_c, inner_exp_c, inner_ext_cpp, inner_exp_cpp);
                    out_decls.push_back(std::move(fn));
                }
            } else if (peek().kind == TOK_IDENT) {
                auto stmt = parseVarDecl(tn, pd, tr.is_const, ts, tr);
                if (stmt && stmt->node_kind == NodeKind::VarDeclStmt) {
                    auto* vd = static_cast<VarDeclStmtAST*>(stmt.get());
                    vd->is_extern_c = vd->is_extern_c || inner_ext_c;
                    vd->is_export_c = vd->is_export_c || inner_exp_c;
                    vd->is_extern_cpp = vd->is_extern_cpp || inner_ext_cpp;
                    vd->is_export_cpp = vd->is_export_cpp || inner_exp_cpp;
                }
                if (stmt) out_stmts.push_back(std::move(stmt));
            } else {
                synchronize();
            }
        } else {
            synchronize();
            if (!check(TOK_RBRACE) && !isAtEnd()) advance();
        }
    }
}

std::unique_ptr<NamespaceDeclAST> GrassParser::parseNamespace() {
    SourceSpan start_sp = advance().span; // consume 'namespace'
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя пространства имён после 'namespace'",
                       "expected namespace name after 'namespace'"),
                    tr("Укажите идентификатор пространства имён",
                       "Provide namespace identifier"));
        synchronize();
        return nullptr;
    }
    std::string ns_name = advance().text;
    while (match(TOK_COLON_COLON)) {
        if (peek().kind == TOK_IDENT) {
            ns_name += "::" + advance().text;
        } else {
            reportError(peek().span, "E103",
                        tr("ожидался идентификатор после '::'",
                           "expected identifier after '::'"),
                        tr("Укажите идентификатор", "Provide identifier"));
            break;
        }
    }
    if (!match(TOK_LBRACE)) {
        reportError(peek().span, "E106",
                    tr("ожидалась '{' после имени пространства имён '" + ns_name + "'",
                       "expected '{' after namespace name"),
                    tr("Откройте тело пространства имён скобкой '{'",
                       "Open namespace body with '{'"));
        synchronize();
        return nullptr;
    }

    std::vector<std::unique_ptr<DeclAST>> decls;
    std::vector<std::unique_ptr<StmtAST>> stmts;

    while (!check(TOK_RBRACE) && !isAtEnd()) {
        if (match(TOK_SEMI)) continue;
        SourceSpan mod_start = peek().span;
        bool has_mod = false;
        bool mod_extern_c = false;
        bool mod_export_c = false;
        bool mod_extern_cpp = false;
        bool mod_export_cpp = false;
        bool mod_packed = false;
        while (peek().kind == TOK_IDENT) {
            if (peek().text == "extern") {
                has_mod = true;
                advance();
                if (check(TOK_STRING) && peek().text == "C++") {
                    advance();
                    mod_extern_cpp = true;
                } else {
                    if (check(TOK_STRING) && peek().text == "C") advance();
                    mod_extern_c = true;
                }
            } else if (peek().text == "export") {
                has_mod = true;
                advance();
                if (check(TOK_STRING) && peek().text == "C++") {
                    advance();
                    mod_export_cpp = true;
                } else {
                    if (check(TOK_STRING) && peek().text == "C") advance();
                    mod_export_c = true;
                }
            } else if (peek().text == "packed" && peek(1).kind == TOK_IDENT && peek(1).text == "struct") {
                has_mod = true;
                advance();
                mod_packed = true;
            } else if (isDeclModifierToken(peek().text)) {
                has_mod = true;
                advance();
            } else {
                break;
            }
        }
        if ((mod_extern_c || mod_export_c || mod_extern_cpp || mod_export_cpp) && match(TOK_LBRACE)) {
            parseLinkageBlock(mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp, decls, stmts);
            match(TOK_RBRACE);
            continue;
        }
        if (peek().kind == TOK_NAMESPACE || checkIdent("namespace")) {
            auto inner_ns = parseNamespace();
            if (inner_ns) {
                applyLinkageFlags(inner_ns.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                decls.push_back(std::move(inner_ns));
            }
        } else if (peek().kind == TOK_USING || checkIdent("using")) {
            auto u = parseUsing();
            if (u) decls.push_back(std::move(u));
        } else if (checkIdent("struct")) {
            auto st = parseStruct(mod_packed);
            if (st) {
                applyLinkageFlags(st.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                decls.push_back(std::move(st));
            }
        } else if (checkIdent("class")) {
            auto cls = parseClass();
            if (cls) {
                applyLinkageFlags(cls.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                decls.push_back(std::move(cls));
            }
        } else if (checkIdent("enum")) {
            auto en = parseEnum();
            if (en) decls.push_back(std::move(en));
        } else if (checkIdent("module")) {
            auto mod = parseModule();
            if (mod) decls.push_back(std::move(mod));
        } else if (checkIdent("fn")) {
            SourceSpan fn_sp = has_mod ? mod_start : peek().span;
            advance();
            std::string fname = (peek().kind == TOK_IDENT) ? advance().text : "";
            auto fn = parseFunction("auto", 0, fname, fn_sp);
            if (fn) {
                applyLinkageFlags(fn.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                decls.push_back(std::move(fn));
            }
        } else {
            bool is_type = isTypeStart();
            if (is_type) {
                SourceSpan type_start = has_mod ? mod_start : peek().span;
                std::string type_name;
                int ptr_depth = 0;
                TypeRef tref;
                parseTypeSpec(type_name, ptr_depth, &tref);

                if (peek().kind == TOK_IDENT && peek(1).kind == TOK_LPAREN) {
                    std::string fname = advance().text;
                    auto fn = parseFunction(type_name, ptr_depth, fname, type_start, tref);
                    if (fn) {
                        applyLinkageFlags(fn.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                        decls.push_back(std::move(fn));
                    }
                } else if (peek().kind == TOK_IDENT) {
                    auto stmt = parseVarDecl(type_name, ptr_depth, false, type_start, tref);
                    if (stmt && stmt->node_kind == NodeKind::VarDeclStmt) {
                        auto* vd = static_cast<VarDeclStmtAST*>(stmt.get());
                        vd->is_extern_c = mod_extern_c;
                        vd->is_export_c = mod_export_c;
                        vd->is_extern_cpp = mod_extern_cpp;
                        vd->is_export_cpp = mod_export_cpp;
                    }
                    if (stmt) stmts.push_back(std::move(stmt));
                } else {
                    reportError(peek().span, "E103",
                                tr("ожидался идентификатор после типа '" + type_name + "'",
                                   "expected identifier after type '" + type_name + "'"),
                                tr("Укажите имя переменной или функции",
                                   "Provide variable or function name"));
                    synchronize();
                }
            } else {
                auto stmt = parseStatement();
                if (stmt) stmts.push_back(std::move(stmt));
            }
        }
    }

    SourceSpan end_sp = start_sp;
    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась '}' в конце пространства имён '" + ns_name + "'",
                       "expected '}' at end of namespace"),
                    tr("Закройте пространство имён скобкой '}'",
                       "Close namespace with '}'"));
    }
    if (match(TOK_SEMI)) end_sp = peek(-1).span;

    return std::make_unique<NamespaceDeclAST>(SourceSpan::merge(start_sp, end_sp), ns_name, std::move(decls), std::move(stmts));
}

std::unique_ptr<UsingDeclAST> GrassParser::parseUsing() {
    SourceSpan start_sp = advance().span; // consume 'using'
    bool is_ns = false;
    if (peek().kind == TOK_NAMESPACE || checkIdent("namespace")) {
        advance();
        is_ns = true;
    }
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидался идентификатор после 'using'",
                       "expected identifier after 'using'"),
                    tr("Укажите пространство имён или символ",
                       "Specify namespace or symbol"));
        synchronize();
        return nullptr;
    }
    GrassToken ptok = advance();
    SourceSpan end_sp = ptok.span;
    std::string path = ptok.text;
    while (match(TOK_COLON_COLON)) {
        if (peek().kind == TOK_IDENT) {
            GrassToken part = advance();
            path += "::" + part.text;
            end_sp = part.span;
        } else {
            reportError(peek().span, "E103",
                        tr("ожидался идентификатор после '::'",
                           "expected identifier after '::'"),
                        tr("Укажите идентификатор", "Provide identifier"));
            break;
        }
    }
    if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E104",
                    tr("ожидалась точка с запятой ';' после директивы using",
                       "expected ';' after using declaration"),
                    tr("Завершите директиву символом ';'", "Terminate with ';'"));
    }
    return std::make_unique<UsingDeclAST>(SourceSpan::merge(start_sp, end_sp), path, is_ns);
}

std::unique_ptr<ProgramAST> GrassParser::parseProgram() {
    uint32_t fid = (!tokens.empty() && tokens[0].span.file_id != 0)
                       ? tokens[0].span.file_id
                       : (sm_ && !filename.empty() ? sm_->registerFile(filename) : 0);
    auto program = std::make_unique<ProgramAST>(SourceSpan(fid, 1, 1, 1));

    // Pre-register custom type names so forward references and OOP types parse cleanly
    for (size_t ti = 0; ti + 1 < tokens.size(); ++ti) {
        if (tokens[ti].kind == TOK_IDENT &&
            (tokens[ti].text == "struct" || tokens[ti].text == "class" || tokens[ti].text == "enum")) {
            size_t ni = ti + 1;
            if (tokens[ti].text == "enum" && ni < tokens.size() &&
                tokens[ni].kind == TOK_IDENT && (tokens[ni].text == "class" || tokens[ni].text == "struct")) {
                ni++;
            }
            if (ni < tokens.size() && tokens[ni].kind == TOK_IDENT) {
                custom_types.insert(tokens[ni].text);
                if (tokens[ti].text == "enum") enum_types.insert(tokens[ni].text);
            }
        }
    }

    while (!isAtEnd()) {
        if (peek().kind == TOK_SEMI) {
            advance();
            continue;
        }
        if (peek().kind == TOK_RBRACE) {
            reportError(peek().span, "E106",
                        tr("непредвиденная закрывающая фигурная скобка '}'",
                           "unexpected closing brace '}'"),
                        tr("Проверьте парность фигурных скобок '{' и '}'",
                           "Check matching braces"));
            advance();
            continue;
        }
        if (peek().kind == TOK_LIB) {
            std::string lib = advance().text;
            program->included_libs.push_back(lib);
            if (lib == "!vd++!" || lib == "!VD++!") {
                program->uses_vdpp = true;
            }
            if (lib == "!GrassWeb!" || lib == "!GREEN_WWW1!") {
                while (!isAtEnd()) advance();
                break;
            }
            continue;
        }
        if (peek().kind == TOK_IDENT && peek().text == "@strict") {
            program->is_strict = true;
            advance();
            continue;
        }

        size_t before = cur;
        try {
            SourceSpan mod_start = peek().span;
            bool has_mod = false;
            bool mod_extern_c = false;
            bool mod_export_c = false;
            bool mod_extern_cpp = false;
            bool mod_export_cpp = false;
            bool mod_packed = false;
            while (peek().kind == TOK_IDENT) {
                if (peek().text == "extern") {
                    has_mod = true;
                    advance();
                    if (check(TOK_STRING) && peek().text == "C++") {
                        advance();
                        mod_extern_cpp = true;
                    } else {
                        if (check(TOK_STRING) && peek().text == "C") advance();
                        mod_extern_c = true;
                    }
                } else if (peek().text == "export") {
                    has_mod = true;
                    advance();
                    if (check(TOK_STRING) && peek().text == "C++") {
                        advance();
                        mod_export_cpp = true;
                    } else {
                        if (check(TOK_STRING) && peek().text == "C") advance();
                        mod_export_c = true;
                    }
                } else if (peek().text == "packed" && peek(1).kind == TOK_IDENT && peek(1).text == "struct") {
                    has_mod = true;
                    advance();
                    mod_packed = true;
                } else if (isDeclModifierToken(peek().text)) {
                    has_mod = true;
                    advance();
                } else {
                    break;
                }
            }
            if ((mod_extern_c || mod_export_c || mod_extern_cpp || mod_export_cpp) && match(TOK_LBRACE)) {
                parseLinkageBlock(mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp,
                                  program->declarations, program->statements);
                match(TOK_RBRACE);
                continue;
            }
            if (peek().kind == TOK_NAMESPACE || checkIdent("namespace")) {
                auto ns = parseNamespace();
                if (ns) {
                    applyLinkageFlags(ns.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                    program->declarations.push_back(std::move(ns));
                }
            } else if (peek().kind == TOK_USING || checkIdent("using")) {
                auto u = parseUsing();
                if (u) program->declarations.push_back(std::move(u));
            } else if (checkIdent("struct")) {
                auto st = parseStruct(mod_packed);
                if (st) {
                    applyLinkageFlags(st.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                    program->declarations.push_back(std::move(st));
                }
            } else if (checkIdent("class")) {
                auto cls = parseClass();
                if (cls) {
                    applyLinkageFlags(cls.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                    program->declarations.push_back(std::move(cls));
                }
            } else if (checkIdent("enum")) {
                auto en = parseEnum();
                if (en) program->declarations.push_back(std::move(en));
            } else if (checkIdent("module")) {
                auto mod = parseModule();
                if (mod) program->declarations.push_back(std::move(mod));
            } else if (checkIdent("fn") || checkIdent("fun")) {
                SourceSpan fn_sp = has_mod ? mod_start : peek().span;
                advance();
                if (peek().kind != TOK_IDENT) {
                    reportError(peek().span, "E103",
                                tr("ожидалось имя функции после 'fn'",
                                   "expected function name after 'fn'"),
                                tr("Укажите идентификатор функции", "Provide function identifier"));
                    synchronize();
                } else {
                    std::string fname = advance().text;
                    auto fn = parseFunction("auto", 0, fname, fn_sp);
                    if (fn) {
                        applyLinkageFlags(fn.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                        program->declarations.push_back(std::move(fn));
                    }
                }
            } else {
                bool is_type = isTypeStart();
                if (is_type) {
                    SourceSpan type_start = has_mod ? mod_start : peek().span;
                    std::string type_name;
                    int ptr_depth = 0;
                    TypeRef tref;
                    parseTypeSpec(type_name, ptr_depth, &tref);

                    if (peek().kind == TOK_IDENT && peek(1).kind == TOK_LPAREN) {
                        std::string fname = advance().text;
                        auto fn = parseFunction(type_name, ptr_depth, fname, type_start, tref);
                        if (fn) {
                            applyLinkageFlags(fn.get(), mod_extern_c, mod_export_c, mod_extern_cpp, mod_export_cpp);
                            program->declarations.push_back(std::move(fn));
                        }
                    } else if (peek().kind == TOK_IDENT) {
                        auto stmt = parseVarDecl(type_name, ptr_depth, false, type_start, tref);
                        if (stmt && stmt->node_kind == NodeKind::VarDeclStmt) {
                            auto* vd = static_cast<VarDeclStmtAST*>(stmt.get());
                            vd->is_extern_c = mod_extern_c;
                            vd->is_export_c = mod_export_c;
                            vd->is_extern_cpp = mod_extern_cpp;
                            vd->is_export_cpp = mod_export_cpp;
                        }
                        if (stmt) program->statements.push_back(std::move(stmt));
                    } else {
                        reportError(peek().span, "E103",
                                    tr("ожидался идентификатор после типа '" + type_name + "'",
                                       "expected identifier after type '" + type_name + "'"),
                                    tr("Укажите имя переменной или функции",
                                       "Provide variable or function name"));
                        synchronize();
                    }
                } else {
                    auto stmt = parseStatement();
                    if (stmt) program->statements.push_back(std::move(stmt));
                }
            }
        } catch (...) {
            synchronize();
        }
        if (cur == before && !isAtEnd()) {
            advance();
        }
    }

    program->diagnostics = diagnostics;
    return program;
}
