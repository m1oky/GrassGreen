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

static bool isUIDSLContainerOrWidgetName(const std::string& t) {
    return t == "window" || t == "tabs" || t == "row" || t == "col" || t == "panel" ||
           t == "group" || t == "card" || t == "grid" || t == "vbox" || t == "hbox" ||
           t == "header-bar" || t == "tab" || t == "header" || t == "scene3d" ||
           t == "button" || t == "label" || t == "enter" || t == "icon" ||
           t == "video" || t == "svg" || t == "clock" || t == "progress" ||
           t == "slider" || t == "checkbox" || t == "list" || t == "scroll-box";
}

static bool isVdppOnly25DPropertyName(const std::string& t) {
    return t == "perspective" || t == "tilt" || t == "depth" ||
           t == "rotate-x" || t == "rotate_x" ||
           t == "rotate-y" || t == "rotate_y" ||
           t == "rotate-z" || t == "rotate_z" ||
           t == "hover-tilt" || t == "hover_tilt";
}

static bool isScene3DSubBlockName(const std::string& t) {
    return t == "camera" || t == "sun" || t == "light" ||
           t == "cube" || t == "sphere" || t == "plane" ||
           t == "cylinder" || t == "torus" || t == "cone" || t == "mesh";
}

static bool isUIDSLCallbackName(const std::string& t) {
    return t == "on_click" || t == "on-click" || t == "on_change" || t == "on-change" ||
           t == "every" || t == "on_timer" || t == "timer";
}

static bool isUIDSLPropertyName(const std::string& t) {
    if (t.find('-') != std::string::npos) return true;
    if (t.rfind("animate-", 0) == 0) return true;
    return t == "title" || t == "name" || t == "text" || t == "name_el" || t == "size" || t == "height" ||
           t == "color" || t == "bg" || t == "background" || t == "theme" || t == "fon" ||
           t == "header" || t == "iconP" || t == "id" || t == "pos" || t == "position" || t == "align" ||
           t == "radius" || t == "border_radius" || t == "pad" || t == "shadow" || t == "glass" || t == "topmost" ||
           t == "blur" || t == "blur_passes" || t == "blur_noise" || t == "blur_vibrancy" ||
           t == "blur_tint" || t == "backdrop_blur" || t == "blur_radius" ||
           t == "glass_preset" || t == "glass_material" || t == "glass_style" ||
           t == "refraction" || t == "glass_refraction" || t == "refraction_strength" ||
           t == "edge_thickness" || t == "bevel_width" ||
           t == "dispersion" || t == "chromatic_aberration" || t == "glass_dispersion" ||
           t == "specular" || t == "specular_intensity" || t == "glass_specular" ||
           t == "glass_flute" || t == "flute_frequency" || t == "flute_amplitude" || t == "flute_angle" ||
           t == "mica" || t == "smoked" || t == "fluted" || t == "prism" || t == "liquid" ||
           t == "tint_color" || t == "tint_opacity" || t == "border_color" ||
           t == "border_width" || t == "inner_highlight" || t == "corner_radius" ||
           t == "perspective" || t == "tilt" || t == "depth" ||
           t == "rotate_x" || t == "rotate_y" || t == "rotate_z" || t == "hover_tilt" ||
           t == "sky" || t == "fog" || t == "ambient" ||
           t == "layer" || t == "fullscreen" || t == "fullscrean" || t == "surface" ||
           t == "auto_size_display" || t == "layout" || t == "engine" || t == "vd_plus" ||
           t == "vdplus" || t == "vdpp" || t == "vd_pp" || t == "particles" || t == "animate" || t == "gradient" ||
           t == "glow" || t == "border" || t == "placeholder" || t == "tooltip" ||
           t == "font" || t == "font_file" || t == "font_family" ||
           t == "font_size" || t == "font_style" || t == "font_weight" ||
           t == "cursor" || t == "disabled" || t == "val" || t == "value" || t == "percent" ||
           t == "item" || t == "add_item" || t == "switch" || t == "switch_tab" ||
           t == "run" || t == "action" || t == "middle" || t == "center" || t == "center_x" || t == "center_y" || t == "center_xy" || t == "left" ||
           t == "right" || t == "clock" || t == "clear" || t == "show";
}

bool GrassParser::isUIDSLBlockStart() const {
    if (peek().kind != TOK_IDENT) return false;
    const std::string& cmd = peek().text;
    if (!isUIDSLContainerOrWidgetName(cmd)) return false;

    const GrassToken& t1 = peek(1);
    if (t1.kind == TOK_LBRACE) return true;
    if (t1.kind == TOK_STRING) return true;
    if (t1.kind == TOK_IDENT && peek(2).kind == TOK_ASSIGN) return true;
    if (t1.kind == TOK_ASSIGN && (cmd == "tab" || cmd == "button" || cmd == "label" ||
        cmd == "enter" || cmd == "slider" || cmd == "checkbox" || cmd == "progress" ||
        cmd == "clock" || cmd == "list")) {
        return true;
    }
    if (t1.kind == TOK_LPAREN) {
        size_t idx = cur + 2;
        int pdepth = 1;
        while (idx < tokens.size() && pdepth > 0 && tokens[idx].kind != TOK_EOF) {
            if (tokens[idx].kind == TOK_LPAREN) pdepth++;
            else if (tokens[idx].kind == TOK_RPAREN) pdepth--;
            idx++;
        }
        if (idx < tokens.size() && tokens[idx].kind == TOK_LBRACE) return true;
    }
    return false;
}

std::unique_ptr<StmtAST> GrassParser::parseUIDSLBlock(bool is_window) {
    std::string block_cmd = peek().text;
    SourceSpan start_sp = advance().span; // consume keyword
    SourceSpan end_sp = start_sp;
    while (!check(TOK_LBRACE) && !check(TOK_SEMI) && !isAtEnd()) {
        if (match(TOK_LPAREN)) {
            int pdepth = 1;
            while (pdepth > 0 && !isAtEnd()) {
                if (peek().kind == TOK_LPAREN) pdepth++;
                else if (peek().kind == TOK_RPAREN) pdepth--;
                end_sp = advance().span;
            }
        } else {
            end_sp = advance().span;
        }
    }

    std::vector<std::unique_ptr<StmtAST>> stmts;
    if (block_cmd == "scene3d") {
        std::vector<std::unique_ptr<ExprAST>> margs;
        stmts.push_back(std::make_unique<ExprStmtAST>(start_sp, std::make_unique<CallExprAST>(start_sp, "__vdpp_require_25d_3d__", std::move(margs))));
    }
    if (match(TOK_LBRACE)) {
        while (!check(TOK_RBRACE) && !isAtEnd()) {
            if (match(TOK_SEMI)) continue;

            if (peek().kind == TOK_IDENT && isUIDSLCallbackName(peek().text)) {
                advance();
                if (match(TOK_LPAREN)) {
                    int pdepth = 1;
                    while (pdepth > 0 && !isAtEnd()) {
                        if (peek().kind == TOK_LPAREN) pdepth++;
                        else if (peek().kind == TOK_RPAREN) pdepth--;
                        advance();
                    }
                } else if (peek().kind == TOK_NUMBER) {
                    advance();
                }
                if (check(TOK_LBRACE)) {
                    auto cb_block = parseBlock();
                    if (cb_block) stmts.push_back(std::move(cb_block));
                    match(TOK_SEMI);
                } else {
                    match(TOK_SEMI);
                }
                continue;
            }

            if (block_cmd == "scene3d" && peek().kind == TOK_IDENT && isScene3DSubBlockName(peek().text)) {
                advance();
                while (!check(TOK_LBRACE) && !check(TOK_SEMI) && !check(TOK_RBRACE) && !isAtEnd()) {
                    advance();
                }
                if (match(TOK_LBRACE)) {
                    int bdepth = 1;
                    while (bdepth > 0 && !isAtEnd()) {
                        if (peek().kind == TOK_LBRACE) bdepth++;
                        else if (peek().kind == TOK_RBRACE) bdepth--;
                        advance();
                    }
                    match(TOK_SEMI);
                } else {
                    match(TOK_SEMI);
                }
                continue;
            }

            if (isUIDSLBlockStart()) {
                bool sub_is_window = checkIdent("window");
                auto sub = parseUIDSLBlock(sub_is_window);
                if (sub) stmts.push_back(std::move(sub));
                continue;
            }

            if (peek().kind == TOK_IDENT &&
                (isUIDSLPropertyName(peek().text) ||
                 (peek().text == "liquid" && (peek(1).kind == TOK_SEMI || peek(1).kind == TOK_RBRACE || peek(1).kind == TOK_LPAREN)))) {
                SourceSpan prop_sp = peek().span;
                std::string prop = advance().text;
                if (isVdppOnly25DPropertyName(prop)) {
                    std::vector<std::unique_ptr<ExprAST>> margs;
                    stmts.push_back(std::make_unique<ExprStmtAST>(prop_sp, std::make_unique<CallExprAST>(prop_sp, "__vdpp_require_25d_3d__", std::move(margs))));
                }
                if (prop == "animate" && match(TOK_MINUS) && peek().kind == TOK_IDENT) {
                    advance();
                }
                if (match(TOK_LPAREN)) {
                    int pdepth = 1;
                    while (pdepth > 0 && !isAtEnd()) {
                        if (peek().kind == TOK_LPAREN) pdepth++;
                        else if (peek().kind == TOK_RPAREN) pdepth--;
                        advance();
                    }
                } else if (match(TOK_COLON) || match(TOK_ASSIGN)) {
                    while (!check(TOK_SEMI) && !check(TOK_RBRACE) && !isAtEnd()) {
                        advance();
                    }
                }
                match(TOK_SEMI);
                continue;
            }

            auto inner = parseStatement();
            if (inner) stmts.push_back(std::move(inner));
        }
        if (match(TOK_RBRACE)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E106",
                        tr("ожидалась закрывающая '}' в конце UI-блока '" + block_cmd + "'",
                           "expected '}' at end of UI block"),
                        tr("Закройте UI-блок фигурной скобкой '}'",
                           "Close UI block with '}'"));
        }
        match(TOK_SEMI);
    } else {
        if (match(TOK_SEMI)) end_sp = peek(-1).span;
    }

    if (is_window) {
        std::vector<std::unique_ptr<ExprAST>> args;
        stmts.push_back(std::make_unique<ExprStmtAST>(start_sp, std::make_unique<CallExprAST>(start_sp, "gui_show", std::move(args))));
    }
    return std::make_unique<BlockStmtAST>(SourceSpan::merge(start_sp, end_sp), std::move(stmts));
}

// Statements & Declarations
std::unique_ptr<StmtAST> GrassParser::parseStatement() {
    if (match(TOK_SEMI)) return nullptr;
    if (check(TOK_LBRACE)) return parseBlock();

    if (checkIdent("volatile")) {
        advance();
        auto inner = parseStatement();
        if (inner && inner->node_kind == NodeKind::VarDeclStmt) {
            auto* vd = static_cast<VarDeclStmtAST*>(inner.get());
            vd->is_volatile = true;
            vd->type_ref.is_volatile = true;
        }
        return inner;
    }
    if ((checkIdent("asm") || checkIdent("__asm__")) && (peek(1).kind == TOK_LBRACE || peek(1).kind == TOK_LPAREN)) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        std::vector<std::string> instrs;
        bool has_strings = false;
        if (match(TOK_LPAREN)) {
            while (!check(TOK_RPAREN) && !isAtEnd()) {
                if (peek().kind == TOK_STRING) {
                    has_strings = true;
                    instrs.push_back(advance().text);
                } else {
                    advance();
                }
                match(TOK_COMMA);
            }
            if (match(TOK_RPAREN)) end_sp = peek(-1).span;
            if (match(TOK_SEMI)) end_sp = peek(-1).span;
        } else if (match(TOK_LBRACE)) {
            int depth = 1;
            std::string cur_line;
            uint32_t last_line = start_sp.end_line;
            while (depth > 0 && !isAtEnd()) {
                const GrassToken& t = peek();
                if (t.kind == TOK_LBRACE) {
                    depth++;
                    advance();
                    continue;
                }
                if (t.kind == TOK_RBRACE) {
                    depth--;
                    end_sp = advance().span;
                    if (depth == 0) break;
                    continue;
                }
                if (t.kind == TOK_STRING && depth == 1) {
                    has_strings = true;
                    if (!cur_line.empty()) {
                        instrs.push_back(cur_line);
                        cur_line.clear();
                    }
                    instrs.push_back(advance().text);
                    match(TOK_SEMI);
                    last_line = peek(-1).span.end_line;
                    continue;
                }
                if (t.kind == TOK_SEMI) {
                    advance();
                    if (!cur_line.empty()) {
                        instrs.push_back(cur_line);
                        cur_line.clear();
                    }
                    last_line = peek(-1).span.end_line;
                    continue;
                }
                if (!cur_line.empty() && t.span.line != last_line) {
                    instrs.push_back(cur_line);
                    cur_line.clear();
                }
                if (!cur_line.empty() && t.kind != TOK_COMMA && t.kind != TOK_COLON &&
                    cur_line.back() != '[' && t.kind != TOK_RBRACKET && cur_line.back() != ':') {
                    cur_line += ' ';
                }
                cur_line += t.text;
                last_line = t.span.end_line;
                end_sp = advance().span;
            }
            if (!cur_line.empty()) instrs.push_back(cur_line);
            match(TOK_SEMI);
        }
        return std::make_unique<AsmStmtAST>(SourceSpan::merge(start_sp, end_sp), std::move(instrs), has_strings);
    }
    if (checkIdent("clear") && (peek(1).kind == TOK_SEMI || peek(1).kind == TOK_LPAREN)) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        if (match(TOK_LPAREN)) {
            if (match(TOK_RPAREN)) end_sp = peek(-1).span;
        }
        if (match(TOK_SEMI)) end_sp = peek(-1).span;
        std::vector<std::unique_ptr<ExprAST>> args;
        return std::make_unique<ExprStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                             std::make_unique<CallExprAST>(start_sp, "clear", std::move(args)));
    }
    if (checkIdent("not_clear")) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        if (check(TOK_LBRACE)) {
            return parseBlock();
        }
        if (match(TOK_LPAREN)) {
            if (!check(TOK_RPAREN)) parseExpression();
            if (match(TOK_RPAREN)) end_sp = peek(-1).span;
        }
        if (match(TOK_SEMI)) end_sp = peek(-1).span;
        std::vector<std::unique_ptr<ExprAST>> args;
        return std::make_unique<ExprStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                             std::make_unique<CallExprAST>(start_sp, "not_clear_on", std::move(args)));
    }
    if (isUIDSLBlockStart()) {
        return parseUIDSLBlock(checkIdent("window"));
    }
    if (checkIdent("agent") && peek(1).kind == TOK_LBRACE) {
        advance();
        advance(); // '{'
        int depth = 1;
        while (depth > 0 && !isAtEnd()) {
            if (peek().kind == TOK_LBRACE) depth++;
            else if (peek().kind == TOK_RBRACE) depth--;
            advance();
        }
        match(TOK_SEMI);
        return nullptr;
    }
    if (checkIdent("create_serv") && peek(1).kind == TOK_LPAREN) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = advance().span; // '('
        int pdepth = 1;
        while (pdepth > 0 && !isAtEnd()) {
            if (peek().kind == TOK_LPAREN) pdepth++;
            else if (peek().kind == TOK_RPAREN) pdepth--;
            end_sp = advance().span;
        }
        if (peek().kind == TOK_LBRACE) {
            end_sp = advance().span; // '{'
            int bdepth = 1;
            while (bdepth > 0 && !isAtEnd()) {
                if (peek().kind == TOK_LBRACE) bdepth++;
                else if (peek().kind == TOK_RBRACE) bdepth--;
                end_sp = advance().span;
            }
        }
        if (match(TOK_SEMI)) end_sp = peek(-1).span;
        std::vector<std::unique_ptr<ExprAST>> args;
        return std::make_unique<ExprStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                             std::make_unique<CallExprAST>(start_sp, "create_serv", std::move(args)));
    }
    if (checkIdent("async") && peek(1).kind == TOK_SEMI) {
        advance();
        match(TOK_SEMI);
        return nullptr;
    }
    if (checkIdent("async") && peek(1).kind == TOK_IDENT) {
        SourceSpan start_sp = advance().span;
        auto inner = parseExpression();
        SourceSpan end_sp = inner ? inner->span : start_sp;
        if (match(TOK_SEMI)) end_sp = peek(-1).span;
        std::vector<std::unique_ptr<ExprAST>> args;
        if (inner) args.push_back(std::move(inner));
        return std::make_unique<ExprStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                             std::make_unique<CallExprAST>(start_sp, "async", std::move(args)));
    }

    if (checkIdent("if") || checkIdent("check")) return parseIf();
    if (checkIdent("while") || checkIdent("loop")) return parseWhile();
    if (checkIdent("for") || checkIdent("again")) return parseFor();
    if (checkIdent("return")) return parseReturn();

    if (checkIdent("delete") && !(peek(1).kind == TOK_LPAREN && peek(2).kind == TOK_STRING)) {
        SourceSpan start_sp = advance().span;
        auto tgt = parseExpression();
        SourceSpan end_sp = tgt ? tgt->span : start_sp;
        if (match(TOK_SEMI)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E104",
                        tr("ожидалась точка с запятой ';' после оператора delete",
                           "expected ';' after delete statement"),
                        tr("Вставьте ';'", "Insert ';'"));
            synchronize();
        }
        SourceSpan sp = SourceSpan::merge(start_sp, end_sp);
        return std::make_unique<ExprStmtAST>(sp, std::make_unique<FreeExprAST>(sp, std::move(tgt)));
    }

    if (checkIdent("break")) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        if (match(TOK_SEMI)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E104",
                        tr("ожидалась точка с запятой ';' после break",
                           "expected ';' after break"),
                        tr("Вставьте ';'", "Insert ';'"));
            synchronize();
        }
        return std::make_unique<BreakStmtAST>(SourceSpan::merge(start_sp, end_sp));
    }
    if (checkIdent("continue")) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        if (match(TOK_SEMI)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E104",
                        tr("ожидалась точка с запятой ';' после continue",
                           "expected ';' after continue"),
                        tr("Вставьте ';'", "Insert ';'"));
            synchronize();
        }
        return std::make_unique<ContinueStmtAST>(SourceSpan::merge(start_sp, end_sp));
    }
    if (checkIdent("gout") || checkIdent("cout")) return parseStreamIO(true);
    if (checkIdent("gin") || checkIdent("cin")) return parseStreamIO(false);
    if (peek().kind == TOK_IDENT && peek().text == "std" && peek(1).kind == TOK_COLON_COLON) {
        if (peek(2).text == "gout" || peek(2).text == "cout") {
            advance(); advance();
            return parseStreamIO(true);
        }
        if (peek(2).text == "gin" || peek(2).text == "cin") {
            advance(); advance();
            return parseStreamIO(false);
        }
    }

    bool is_type = isTypeStart();

    if (is_type) {
        SourceSpan start_sp = peek().span;
        std::string tname;
        int ptr_depth = 0;
        TypeRef tref;
        parseTypeSpec(tname, ptr_depth, &tref);
        if (peek().kind == TOK_IDENT) {
            return parseVarDecl(tname, ptr_depth, false, start_sp, tref);
        }
        reportError(peek().span, "E103",
                    tr("ожидалось имя переменной после типа '" + tname + "'",
                       "expected identifier after type '" + tname + "'"),
                    tr("Укажите имя переменной", "Provide variable name"));
        synchronize();
        return nullptr;
    }

    if (isVarKeyword(peek().text)) {
        GrassToken kw_tok = advance();
        std::string kw = kw_tok.text;
        bool is_const = (kw == "const");
        std::string tname = "var";
        int ptr_depth = 0;
        TypeRef tref(tname, 0, kw_tok.span);
        if (isTypeStart()) {
            parseTypeSpec(tname, ptr_depth, &tref);
        }
        return parseVarDecl(tname, ptr_depth, is_const, kw_tok.span, tref);
    }

    // Assignment or expression statement
    auto expr = parseExpression();
    if (!expr) {
        synchronize();
        return nullptr;
    }

    if (peek().kind == TOK_ASSIGN ||
        peek().kind == TOK_PLUS_ASSIGN ||
        peek().kind == TOK_MINUS_ASSIGN ||
        peek().kind == TOK_MUL_ASSIGN ||
        peek().kind == TOK_DIV_ASSIGN) {
        auto op_tok = advance();
        auto val = parseExpression();
        SourceSpan end_sp = val ? val->span : op_tok.span;
        if (match(TOK_SEMI)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E104",
                        tr("ожидалась точка с запятой ';' после присваивания",
                           "expected ';' after assignment, found '" + peek().text + "'"),
                        tr("Поставьте ';' в конце присваивания",
                           "Insert ';' at end of assignment"));
            synchronize();
        }
        SourceSpan sp = SourceSpan::merge(expr->span, end_sp);
        return std::make_unique<AssignStmtAST>(sp, std::move(expr), op_tok.kind, op_tok.text, std::move(val));
    }

    SourceSpan end_sp = expr->span;
    if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E104",
                    tr("ожидалась точка с запятой ';' после выражения",
                       "expected ';' after expression statement, found '" + peek().text + "'"),
                    tr("Поставьте ';' в конце инструкции",
                       "Insert ';' at end of statement"));
        synchronize();
    }
    return std::make_unique<ExprStmtAST>(SourceSpan::merge(expr->span, end_sp), std::move(expr));
}

std::unique_ptr<BlockStmtAST> GrassParser::parseBlock() {
    SourceSpan start_sp = advance().span; // consume {
    SourceSpan end_sp = start_sp;
    std::vector<std::unique_ptr<StmtAST>> stmts;

    while (!check(TOK_RBRACE) && !isAtEnd()) {
        size_t before = cur;
        try {
            auto s = parseStatement();
            if (s) stmts.push_back(std::move(s));
        } catch (...) {
            synchronize();
        }
        if (cur == before && !check(TOK_RBRACE) && !isAtEnd()) {
            advance();
        }
    }

    if (match(TOK_RBRACE)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E106",
                    tr("ожидалась закрывающая фигурная скобка '}'",
                       "expected '}' to close block"),
                    tr("Добавьте '}' в конце блока",
                       "Insert '}' at the end of block"));
    }
    return std::make_unique<BlockStmtAST>(SourceSpan::merge(start_sp, end_sp), std::move(stmts));
}

std::unique_ptr<StmtAST> GrassParser::parseVarDecl(const std::string& type_name, int ptr_depth, bool is_const,
                                                   const SourceSpan& start_span, const TypeRef& tref) {
    if (peek().kind != TOK_IDENT) {
        reportError(peek().span, "E103",
                    tr("ожидалось имя переменной в объявлении",
                       "expected variable name in declaration"),
                    tr("Укажите идентификатор переменной",
                       "Provide variable identifier"));
        synchronize();
        return nullptr;
    }
    auto tok = advance();
    std::string vname = tok.text;
    SourceSpan decl_start = start_span.isValid() ? start_span : tok.span;
    SourceSpan decl_end = tok.span;
    std::unique_ptr<ExprAST> init = nullptr;
    bool is_direct_ctor = false;
    std::vector<std::unique_ptr<ExprAST>> ctor_args;

    if (match(TOK_ASSIGN)) {
        init = parseExpression();
        if (init) decl_end = init->span;
    } else if (ptr_depth == 0 && check(TOK_LPAREN)) {
        advance(); // '('
        if (!check(TOK_RPAREN) && !isAtEnd()) {
            do {
                ctor_args.push_back(parseExpression());
            } while (match(TOK_COMMA));
        }
        if (match(TOK_RPAREN)) {
            decl_end = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E105",
                        tr("ожидалась ')' после аргументов конструктора для '" + vname + "'",
                           "expected ')' after constructor arguments for '" + vname + "'"),
                        tr("Закройте аргументы конструктора символом ')'",
                           "Close constructor arguments with ')'"));
        }
        is_direct_ctor = true;
    }

    if (match(TOK_SEMI)) {
        decl_end = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E104",
                    tr("ожидалась точка с запятой ';' после объявления переменной '" + vname + "'",
                       "expected ';' after variable declaration of '" + vname + "', found '" + peek().text + "'"),
                    tr("Добавьте ';' в конце объявления переменной",
                       "Insert ';' to end declaration"));
        synchronize();
    }

    SourceSpan full_sp = SourceSpan::merge(decl_start, decl_end);
    return std::make_unique<VarDeclStmtAST>(full_sp, type_name, vname, ptr_depth, is_const,
                                            std::move(init), is_direct_ctor, std::move(ctor_args), tref);
}

std::unique_ptr<StmtAST> GrassParser::parseIf() {
    SourceSpan start_sp = advance().span;
    if (!match(TOK_LPAREN)) {
        reportError(peek().span, "E105",
                    tr("ожидалась '(' после 'if'",
                       "expected '(' after 'if'"),
                    tr("Заключите условие в круглые скобки '(' и ')'",
                       "Enclose condition in '(' and ')'"));
    }
    auto cond = parseExpression();
    if (!match(TOK_RPAREN)) {
        reportError(missingTokenSpanAfterPrev(), "E105",
                    tr("ожидалась ')' после условия 'if'",
                       "expected ')' after condition"),
                    tr("Закройте условие скобкой ')'", "Close condition with ')'"));
    }
    auto then_b = parseStatement();
    SourceSpan end_sp = then_b ? then_b->span : (cond ? cond->span : start_sp);
    std::unique_ptr<StmtAST> else_b = nullptr;
    if (checkIdent("else")) {
        advance();
        else_b = parseStatement();
        if (else_b) end_sp = else_b->span;
    }
    return std::make_unique<IfStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                       std::move(cond), std::move(then_b), std::move(else_b));
}

std::unique_ptr<StmtAST> GrassParser::parseWhile() {
    SourceSpan start_sp = advance().span;
    if (!match(TOK_LPAREN)) {
        reportError(peek().span, "E105",
                    tr("ожидалась '(' после 'while'",
                       "expected '(' after 'while'"),
                    tr("Заключите условие в круглые скобки '(' и ')'",
                       "Enclose condition in '(' and ')'"));
    }
    auto cond = parseExpression();
    if (!match(TOK_RPAREN)) {
        reportError(missingTokenSpanAfterPrev(), "E105",
                    tr("ожидалась ')' после условия 'while'",
                       "expected ')' after condition"),
                    tr("Закройте условие скобкой ')'", "Close condition with ')'"));
    }
    auto body = parseStatement();
    SourceSpan end_sp = body ? body->span : (cond ? cond->span : start_sp);
    return std::make_unique<WhileStmtAST>(SourceSpan::merge(start_sp, end_sp), std::move(cond), std::move(body));
}

std::unique_ptr<StmtAST> GrassParser::parseFor() {
    SourceSpan start_sp = advance().span;
    if (!match(TOK_LPAREN)) {
        reportError(peek().span, "E105",
                    tr("ожидалась '(' после 'for'",
                       "expected '(' after 'for'"),
                    tr("Заключите заголовок цикла в '(' и ')'",
                       "Enclose loop control in '(' and ')'"));
    }
    std::unique_ptr<StmtAST> init = nullptr;
    if (!check(TOK_SEMI)) {
        if (isTypeName(peek().text)) {
            SourceSpan init_start = peek().span;
            std::string tname;
            int ptr = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr, &tref);
            init = parseVarDecl(tname, ptr, false, init_start, tref);
        } else {
            auto e = parseExpression();
            if (e && (peek().kind == TOK_ASSIGN || peek().kind == TOK_PLUS_ASSIGN ||
                      peek().kind == TOK_MINUS_ASSIGN || peek().kind == TOK_MUL_ASSIGN ||
                      peek().kind == TOK_DIV_ASSIGN)) {
                auto op_tok = advance();
                auto val = parseExpression();
                SourceSpan sp = val ? SourceSpan::merge(e->span, val->span) : e->span;
                init = std::make_unique<AssignStmtAST>(sp, std::move(e), op_tok.kind, op_tok.text, std::move(val));
            } else if (e) {
                init = std::make_unique<ExprStmtAST>(e->span, std::move(e));
            }
            match(TOK_SEMI);
        }
    } else {
        advance();
    }

    std::unique_ptr<ExprAST> cond = nullptr;
    if (!check(TOK_SEMI)) {
        cond = parseExpression();
    }
    match(TOK_SEMI);

    std::unique_ptr<StmtAST> step = nullptr;
    if (!check(TOK_RPAREN)) {
        auto e = parseExpression();
        if (e && (peek().kind == TOK_ASSIGN || peek().kind == TOK_PLUS_ASSIGN ||
                  peek().kind == TOK_MINUS_ASSIGN || peek().kind == TOK_MUL_ASSIGN ||
                  peek().kind == TOK_DIV_ASSIGN)) {
            auto op_tok = advance();
            auto val = parseExpression();
            SourceSpan sp = val ? SourceSpan::merge(e->span, val->span) : e->span;
            step = std::make_unique<AssignStmtAST>(sp, std::move(e), op_tok.kind, op_tok.text, std::move(val));
        } else if (e) {
            step = std::make_unique<ExprStmtAST>(e->span, std::move(e));
        }
    }
    if (!match(TOK_RPAREN)) {
        reportError(missingTokenSpanAfterPrev(), "E105",
                    tr("ожидалась ')' после заголовка цикла for",
                       "expected ')' after for-loop clauses"),
                    tr("Закройте заголовок цикла скобкой ')'",
                       "Close for-loop clauses with ')'"));
    }
    auto body = parseStatement();
    SourceSpan end_sp = body ? body->span : start_sp;
    return std::make_unique<ForStmtAST>(SourceSpan::merge(start_sp, end_sp),
                                        std::move(init), std::move(cond), std::move(step), std::move(body));
}

std::unique_ptr<StmtAST> GrassParser::parseReturn() {
    SourceSpan start_sp = advance().span;
    SourceSpan end_sp = start_sp;
    std::unique_ptr<ExprAST> val = nullptr;
    if (!check(TOK_SEMI) && !check(TOK_RBRACE) && !isAtEnd()) {
        val = parseExpression();
        if (val) end_sp = val->span;
    }
    if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E104",
                    tr("ожидалась точка с запятой ';' после оператора return",
                       "expected ';' after return statement, found '" + peek().text + "'"),
                    tr("Поставьте ';' после возвращаемого значения",
                       "Insert ';' after return value"));
        synchronize();
    }
    return std::make_unique<ReturnStmtAST>(SourceSpan::merge(start_sp, end_sp), std::move(val));
}

std::unique_ptr<StmtAST> GrassParser::parseStreamIO(bool is_output) {
    SourceSpan start_sp = advance().span;
    SourceSpan end_sp = start_sp;
    std::vector<std::unique_ptr<ExprAST>> operands;
    GrassTokenKind op = is_output ? TOK_SHL : TOK_SHR;

    while (match(op)) {
        auto item = parseAdditive();
        if (item) end_sp = item->span;
        operands.push_back(std::move(item));
    }
    if (match(TOK_SEMI)) {
        end_sp = peek(-1).span;
    } else {
        reportError(missingTokenSpanAfterPrev(), "E104",
                    tr("ожидалась точка с запятой ';' после потокового ввода/вывода",
                       "expected ';' after stream IO statement"),
                    tr("Поставьте ';' в конце выражения ввода/вывода",
                       "Insert ';' at end of stream expression"));
        synchronize();
    }
    return std::make_unique<StreamIOStmtAST>(SourceSpan::merge(start_sp, end_sp), is_output, std::move(operands));
}
