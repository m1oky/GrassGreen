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

bool GrassParser::match(GrassTokenKind kind) {
    if (peek().kind == kind) {
        advance();
        return true;
    }
    return false;
}

bool GrassParser::matchIdent(const std::string& name) {
    if (peek().kind == TOK_IDENT && peek().text == name) {
        advance();
        return true;
    }
    return false;
}

bool GrassParser::check(GrassTokenKind kind) const {
    return peek().kind == kind;
}

bool GrassParser::checkIdent(const std::string& name) const {
    return peek().kind == TOK_IDENT && peek().text == name;
}

bool GrassParser::isAtEnd() const {
    return peek().kind == TOK_EOF;
}

SourceSpan GrassParser::missingTokenSpanAfterPrev() const {
    if (cur > 0) {
        const GrassToken& prev = peek(-1);
        const GrassToken& next = peek();
        if (next.kind == TOK_EOF || next.span.line > prev.span.end_line) {
            return prev.span.after();
        }
    }
    return peek().span;
}

bool GrassParser::isSyncBoundaryOnNewLine() const {
    if (isAtEnd()) return true;
    if (cur == 0) return false;
    const GrassToken& prev = peek(-1);
    const GrassToken& cur_tok = peek();
    if (cur_tok.span.line <= prev.span.end_line) return false;
    if (cur_tok.kind == TOK_RBRACE || cur_tok.kind == TOK_LIB) return true;
    if (cur_tok.kind == TOK_IDENT) {
        const std::string& txt = cur_tok.text;
        return isTypeName(txt) || isVarKeyword(txt) ||
               txt == "struct" || txt == "class" || txt == "enum" ||
               txt == "module" || txt == "namespace" || txt == "using" ||
               txt == "fn" || txt == "fun" ||
               txt == "if" || txt == "check" || txt == "while" || txt == "loop" ||
               txt == "for" || txt == "again" || txt == "return" ||
               txt == "break" || txt == "continue" ||
               txt == "gout" || txt == "cout" || txt == "gin" || txt == "cin";
    }
    return cur_tok.kind == TOK_NAMESPACE || cur_tok.kind == TOK_USING;
}

void GrassParser::reportError(const SourceSpan& span, const std::string& code, const std::string& msg, const std::string& hint) {
    if (error_count >= MAX_ERRORS) return;
    SourceSpan sp = span;
    if (sp.file_id == 0 && !filename.empty() && sm_) {
        sp.file_id = sm_->registerFile(filename);
    }
    Diagnostic d(DiagnosticSeverity::Error, DiagnosticStage::Syntax, code, sp, msg, hint, sm_);
    if (code == "E001") d.stage = DiagnosticStage::Lexer;
    diagnostics.push_back(d);
    if (diag_) {
        diag_->report(d);
    }
    error_count++;
}

void GrassParser::reportError(const SourceLocation& loc, const std::string& msg, const std::string& hint) {
    SourceSpan sp = loc.span;
    if (sp.file_id == 0 && !loc.file.empty() && sm_) {
        sp.file_id = sm_->registerFile(loc.file);
    }
    reportError(sp, "E101", msg, hint);
}

void GrassParser::synchronize() {
    if (isAtEnd()) return;
    if (isSyncBoundaryOnNewLine()) return;
    advance();

    while (!isAtEnd()) {
        if (peek(-1).kind == TOK_SEMI) return;

        switch (peek().kind) {
            case TOK_SEMI:
            case TOK_RBRACE:
            case TOK_LIB:
            case TOK_NAMESPACE:
            case TOK_USING:
                return;
            case TOK_IDENT: {
                const std::string& txt = peek().text;
                if (isTypeName(txt) || isVarKeyword(txt) ||
                    txt == "struct" || txt == "class" || txt == "enum" ||
                    txt == "module" || txt == "namespace" || txt == "using" ||
                    txt == "fn" || txt == "fun" ||
                    txt == "if" || txt == "check" || txt == "while" || txt == "loop" ||
                    txt == "for" || txt == "again" || txt == "return" ||
                    txt == "break" || txt == "continue" ||
                    txt == "gout" || txt == "cout" || txt == "gin" || txt == "cin") {
                    return;
                }
                break;
            }
            default:
                break;
        }
        advance();
    }
}

bool GrassParser::isTypeName(const std::string& s) const {
    if (custom_types.count(s)) return true;
    return s == "int" || s == "float" || s == "double" || s == "string" ||
           s == "bool" || s == "void" || s == "char" || s == "take" ||
           s == "vec" || s == "vector" ||
           s == "uint8" || s == "uint16" || s == "uint32" || s == "uint64" ||
           s == "int8" || s == "int16" || s == "int32" || s == "int64" ||
           s == "uint8_t" || s == "uint16_t" || s == "uint32_t" || s == "uint64_t" ||
           s == "int8_t" || s == "int16_t" || s == "int32_t" || s == "int64_t" ||
           s == "u8" || s == "u16" || s == "u32" || s == "u64" ||
           s == "i8" || s == "i16" || s == "i32" || s == "i64" ||
           s == "f32" || s == "f64" || s == "byte" || s == "size_t" || s == "usize";
}

bool GrassParser::isTypeStart(size_t offset) const {
    if (peek(offset).text == "volatile" || peek(offset).text == "const") {
        return isTypeStart(offset + 1);
    }
    if ((peek(offset).text == "ptr" || peek(offset).text == "vec" || peek(offset).text == "vector") &&
        peek(offset + 1).kind == TOK_LT) {
        return true;
    }
    if (isTypeName(peek(offset).text)) return true;
    if (peek(offset).kind == TOK_IDENT) {
        size_t off = offset + 1;
        std::string qn = peek(offset).text;
        while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) {
            qn += "::" + peek(off + 1).text;
            off += 2;
        }
        if (isTypeName(qn)) return true;
        if (off > offset + 1) {
            if (peek(off).kind == TOK_IDENT && peek(off).text == "const") off++;
            if (peek(off).kind == TOK_STAR || peek(off).kind == TOK_AMP || peek(off).kind == TOK_AND) return true;
            if (peek(off).kind == TOK_IDENT) return true;
        }
        while (peek(off).kind == TOK_STAR) off++;
        if (peek(off).kind == TOK_IDENT) return true;
    }
    return false;
}

bool GrassParser::consumeClosingAngle(SourceSpan& end_sp) {
    if (pending_gt_count_ > 0) {
        pending_gt_count_--;
        return true;
    }
    if (match(TOK_GT)) {
        end_sp = peek(-1).span;
        return true;
    }
    if (match(TOK_SHR)) {
        end_sp = peek(-1).span;
        pending_gt_count_++;
        return true;
    }
    return false;
}

bool GrassParser::isCastTypeAhead(size_t start_off, size_t& out_rparen_off) const {
    size_t off = start_off;
    while (peek(off).kind == TOK_IDENT &&
           (peek(off).text == "volatile" || peek(off).text == "const")) {
        off++;
    }
    if (peek(off).kind != TOK_IDENT) return false;
    if ((peek(off).text == "ptr" || peek(off).text == "vec" || peek(off).text == "vector") &&
        peek(off + 1).kind == TOK_LT) {
        int depth = 0;
        off++; // move to '<'
        while (peek(off).kind != TOK_EOF) {
            if (peek(off).kind == TOK_LT) depth++;
            else if (peek(off).kind == TOK_GT) {
                depth--;
                if (depth <= 0) { off++; break; }
            } else if (peek(off).kind == TOK_SHR) {
                depth -= 2;
                if (depth <= 0) { off++; break; }
            }
            off++;
        }
        if (depth > 0) return false;
    } else if (isTypeName(peek(off).text)) {
        off++;
        while (peek(off).kind == TOK_COLON_COLON && peek(off + 1).kind == TOK_IDENT) {
            off += 2;
        }
    } else {
        return false;
    }
    while (peek(off).kind == TOK_STAR) off++;
    if (peek(off).kind != TOK_RPAREN) return false;
    out_rparen_off = off;
    return true;
}

bool GrassParser::parseTypeSpec(std::string& out_type, int& out_ptr_depth, TypeRef* out_ref) {
    out_ptr_depth = 0;
    bool is_vol = false;
    bool is_const_qual = false;
    bool is_pointee_const = false;
    RefKind ref_kind = RefKind::None;
    SourceSpan mod_sp;
    bool has_mod_sp = false;
    while (peek().kind == TOK_IDENT && (peek().text == "volatile" || peek().text == "const")) {
        if (!has_mod_sp) { mod_sp = peek().span; has_mod_sp = true; }
        if (peek().text == "volatile") is_vol = true;
        if (peek().text == "const") is_const_qual = true;
        advance();
    }

    if (peek().text == "ptr" && peek(1).kind == TOK_LT) {
        SourceSpan start_sp = has_mod_sp ? mod_sp : peek().span;
        advance(); // ptr
        SourceSpan end_sp = advance().span; // <
        std::string inner_t;
        int inner_ptr = 0;
        TypeRef inner_ref;
        if (!parseTypeSpec(inner_t, inner_ptr, &inner_ref)) {
            return false;
        }
        if (consumeClosingAngle(end_sp)) {
            // consumed '>'
        } else {
            reportError(missingTokenSpanAfterPrev(), "E109",
                        tr("ожидалась закрывающая '>' в шаблонном типе ptr<T>",
                           "expected '>' closing ptr<T> type"),
                        tr("Закройте аргумент шаблона символом '>'",
                           "Close template argument with '>'"));
            end_sp = inner_ref.span;
        }
        out_type = inner_t;
        out_ptr_depth = inner_ptr + 1;
        while (match(TOK_STAR)) {
            out_ptr_depth++;
            end_sp = peek(-1).span;
        }
        if (checkIdent("const")) {
            is_const_qual = true;
            end_sp = advance().span;
        }
        if (match(TOK_AMP)) {
            ref_kind = RefKind::LValue;
            end_sp = peek(-1).span;
        } else if (match(TOK_AND)) {
            ref_kind = RefKind::RValue;
            end_sp = peek(-1).span;
        }
        if (out_ref) {
            *out_ref = TypeRef(out_type, out_ptr_depth, SourceSpan::merge(start_sp, end_sp),
                               is_vol || inner_ref.is_volatile,
                               is_const_qual, inner_ref.is_const || is_pointee_const, ref_kind);
        }
        return true;
    }

    if ((peek().text == "vec" || peek().text == "vector") && peek(1).kind == TOK_LT) {
        SourceSpan start_sp = has_mod_sp ? mod_sp : peek().span;
        advance(); // vec / vector
        SourceSpan end_sp = advance().span;   // <
        std::string inner_t;
        int inner_ptr = 0;
        TypeRef inner_ref;
        if (!parseTypeSpec(inner_t, inner_ptr, &inner_ref)) {
            return false;
        }
        for (int i = 0; i < inner_ptr; ++i) inner_t += "*";
        if (consumeClosingAngle(end_sp)) {
            // consumed '>'
        } else {
            reportError(missingTokenSpanAfterPrev(), "E109",
                        tr("ожидалась закрывающая '>' в шаблонном типе vec<T>",
                           "expected '>' closing vec<T> type"),
                        tr("Закройте аргумент шаблона символом '>'",
                           "Close template argument with '>'"));
            end_sp = inner_ref.span;
        }
        out_type = "vec<" + inner_t + ">";
        while (match(TOK_STAR)) {
            out_ptr_depth++;
            end_sp = peek(-1).span;
        }
        if (out_ref) {
            *out_ref = TypeRef(out_type, out_ptr_depth, SourceSpan::merge(start_sp, end_sp), is_vol);
        }
        return true;
    }
    if (peek().kind != TOK_IDENT) return false;
    GrassToken first_tok = advance();
    SourceSpan start_sp = has_mod_sp ? mod_sp : first_tok.span;
    SourceSpan end_sp = first_tok.span;
    out_type = first_tok.text;
    while (match(TOK_COLON_COLON)) {
        if (peek().kind == TOK_IDENT) {
            GrassToken part = advance();
            out_type += "::" + part.text;
            end_sp = part.span;
        } else {
            break;
        }
    }
    if (checkIdent("const")) {
        is_const_qual = true;
        end_sp = advance().span;
    }
    while (match(TOK_STAR)) {
        if (is_const_qual) {
            is_pointee_const = true;
            is_const_qual = false;
        }
        out_ptr_depth++;
        end_sp = peek(-1).span;
        if (checkIdent("const")) {
            is_const_qual = true;
            end_sp = advance().span;
        }
    }
    if (match(TOK_AMP)) {
        ref_kind = RefKind::LValue;
        if (is_const_qual) {
            is_pointee_const = true;
            is_const_qual = false;
        }
        end_sp = peek(-1).span;
    } else if (match(TOK_AND)) {
        ref_kind = RefKind::RValue;
        if (is_const_qual) {
            is_pointee_const = true;
            is_const_qual = false;
        }
        end_sp = peek(-1).span;
    }
    if (out_ref) {
        *out_ref = TypeRef(out_type, out_ptr_depth, SourceSpan::merge(start_sp, end_sp), is_vol,
                           is_const_qual, is_pointee_const, ref_kind);
    }
    return true;
}

bool GrassParser::isVarKeyword(const std::string& s) {
    return s == "var" || s == "auto" || s == "const" || s == "take";
}

// Expressions
std::unique_ptr<ExprAST> GrassParser::parseExpression() {
    if (parser_depth_ >= MAX_PARSER_DEPTH) {
        reportError(peek().span, "E110",
                    tr("превышена максимальная глубина вложенности выражений",
                       "expression nesting depth exceeds safety limit"),
                    tr("Упростите вложенное выражение",
                       "Simplify nested expression"));
        return nullptr;
    }
    parser_depth_++;
    auto res = parseLogicalOr();
    parser_depth_--;
    return res;
}

std::unique_ptr<ExprAST> GrassParser::parseLogicalOr() {
    auto expr = parseLogicalAnd();
    while (expr && match(TOK_OR)) {
        auto rhs = parseLogicalAnd();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, TOK_OR, "||", std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseLogicalAnd() {
    auto expr = parseBitwiseOr();
    while (expr && match(TOK_AND)) {
        auto rhs = parseBitwiseOr();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, TOK_AND, "&&", std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseBitwiseOr() {
    auto expr = parseBitwiseXor();
    while (expr && match(TOK_PIPE)) {
        auto rhs = parseBitwiseXor();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, TOK_PIPE, "|", std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseBitwiseXor() {
    auto expr = parseBitwiseAnd();
    while (expr && match(TOK_CARET)) {
        auto rhs = parseBitwiseAnd();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, TOK_CARET, "^", std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseBitwiseAnd() {
    auto expr = parseEquality();
    while (expr && match(TOK_AMP)) {
        auto rhs = parseEquality();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, TOK_AMP, "&", std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseEquality() {
    auto expr = parseRelational();
    while (expr && (peek().kind == TOK_EQ || peek().kind == TOK_NEQ)) {
        auto op_tok = advance();
        auto rhs = parseRelational();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, op_tok.kind, op_tok.text, std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseRelational() {
    auto expr = parseShift();
    while (expr && (peek().kind == TOK_LT || peek().kind == TOK_GT ||
                    peek().kind == TOK_LTE || peek().kind == TOK_GTE)) {
        auto op_tok = advance();
        auto rhs = parseShift();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, op_tok.kind, op_tok.text, std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseShift() {
    auto expr = parseAdditive();
    while (expr && (peek().kind == TOK_SHL || peek().kind == TOK_SHR)) {
        auto op_tok = advance();
        auto rhs = parseAdditive();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, op_tok.kind, op_tok.text, std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseAdditive() {
    auto expr = parseMultiplicative();
    while (expr && (peek().kind == TOK_PLUS || peek().kind == TOK_MINUS)) {
        auto op_tok = advance();
        auto rhs = parseMultiplicative();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, op_tok.kind, op_tok.text, std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseMultiplicative() {
    auto expr = parseUnary();
    while (expr && (peek().kind == TOK_STAR || peek().kind == TOK_SLASH || peek().kind == TOK_MOD)) {
        auto op_tok = advance();
        auto rhs = parseUnary();
        if (!rhs) return nullptr;
        SourceSpan sp = SourceSpan::merge(expr->span, rhs->span);
        expr = std::make_unique<BinaryExprAST>(sp, op_tok.kind, op_tok.text, std::move(expr), std::move(rhs));
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parseUnary() {
    if (parser_depth_ >= MAX_PARSER_DEPTH) {
        reportError(peek().span, "E110",
                    tr("превышена максимальная глубина вложенности унарных операций",
                       "unary nesting depth exceeds safety limit"),
                    tr("Упростите выражение", "Simplify expression"));
        return nullptr;
    }
    // Check for C-style cast: (Type)expr or (Type*)expr or (ptr<T>)expr
    if (check(TOK_LPAREN)) {
        size_t rparen_off = 0;
        if (isCastTypeAhead(1, rparen_off)) {
            auto next_tok = peek(rparen_off + 1);
            if (next_tok.kind == TOK_IDENT || next_tok.kind == TOK_NUMBER ||
                next_tok.kind == TOK_STRING || next_tok.kind == TOK_LPAREN ||
                next_tok.kind == TOK_STAR || next_tok.kind == TOK_AMP ||
                next_tok.kind == TOK_MINUS || next_tok.kind == TOK_TILDE ||
                next_tok.kind == TOK_NOT || next_tok.kind == TOK_NULLPTR ||
                next_tok.kind == TOK_SIZEOF) {
                SourceSpan lp_sp = advance().span; // consume '('
                TypeRef cast_tref;
                std::string parsed_t;
                int parsed_ptr = 0;
                parseTypeSpec(parsed_t, parsed_ptr, &cast_tref);
                match(TOK_RPAREN);
                parser_depth_++;
                auto operand = parseUnary();
                parser_depth_--;
                if (!operand) return nullptr;
                SourceSpan full_sp = SourceSpan::merge(lp_sp, operand->span);
                return std::make_unique<CastExprAST>(full_sp, parsed_t, parsed_ptr, std::move(operand), true, cast_tref);
            }
        }
    }

    if (peek().kind == TOK_MINUS || peek().kind == TOK_NOT ||
        peek().kind == TOK_TILDE || peek().kind == TOK_STAR ||
        peek().kind == TOK_AMP || peek().kind == TOK_INC || peek().kind == TOK_DEC) {
        auto op_tok = advance();
        parser_depth_++;
        auto operand = parseUnary();
        parser_depth_--;
        if (!operand) return nullptr;
        SourceSpan full_sp = SourceSpan::merge(op_tok.span, operand->span);
        return std::make_unique<UnaryExprAST>(full_sp, op_tok.kind, op_tok.text, std::move(operand), true);
    }
    return parsePostfix();
}

std::unique_ptr<ExprAST> GrassParser::parsePostfix() {
    auto expr = parsePrimary();
    if (!expr) return nullptr;

    while (true) {
        if (match(TOK_INC)) {
            SourceSpan sp = SourceSpan::merge(expr->span, peek(-1).span);
            expr = std::make_unique<PostfixExprAST>(sp, TOK_INC, "++", std::move(expr));
        } else if (match(TOK_DEC)) {
            SourceSpan sp = SourceSpan::merge(expr->span, peek(-1).span);
            expr = std::make_unique<PostfixExprAST>(sp, TOK_DEC, "--", std::move(expr));
        } else if (match(TOK_LBRACKET)) {
            auto idx = parseExpression();
            SourceSpan end_sp = idx ? idx->span : peek(-1).span;
            if (match(TOK_RBRACKET)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E107",
                            tr("ожидалась закрывающая ']' после выражения индекса",
                               "expected ']' after index expression"),
                            tr("Закройте индексацию массива символом ']'",
                               "Close array subscript with ']'"));
            }
            SourceSpan sp = SourceSpan::merge(expr->span, end_sp);
            expr = std::make_unique<IndexExprAST>(sp, std::move(expr), std::move(idx));
        } else if (match(TOK_ARROW)) {
            if (peek().kind == TOK_IDENT) {
                GrassToken mem_tok = advance();
                std::string member = mem_tok.text;
                if (match(TOK_LPAREN)) {
                    std::vector<std::unique_ptr<ExprAST>> args;
                    if (!check(TOK_RPAREN) && !isAtEnd()) {
                        do {
                            args.push_back(parseExpression());
                        } while (match(TOK_COMMA));
                    }
                    SourceSpan end_sp = mem_tok.span;
                    if (match(TOK_RPAREN)) {
                        end_sp = peek(-1).span;
                    } else {
                        reportError(missingTokenSpanAfterPrev(), "E105",
                                    tr("ожидалась ')' после аргументов метода '" + member + "'",
                                       "expected ')' after method arguments"),
                                    tr("Закройте список аргументов символом ')'",
                                       "Close argument list with ')'"));
                    }
                    SourceSpan sp = SourceSpan::merge(expr->span, end_sp);
                    auto mem_node = std::make_unique<MemberAccessExprAST>(sp, std::move(expr), member, true);
                    mem_node->is_method_call = true;
                    mem_node->method_args = std::move(args);
                    expr = std::move(mem_node);
                } else {
                    SourceSpan sp = SourceSpan::merge(expr->span, mem_tok.span);
                    expr = std::make_unique<MemberAccessExprAST>(sp, std::move(expr), member, true);
                }
            } else {
                reportError(peek().span, "E103",
                            tr("ожидался идентификатор поля или метода после '->'",
                               "expected identifier after '->'"),
                            tr("Укажите имя члена структуры или класса",
                               "Provide member name"));
                break;
            }
        } else if (match(TOK_AS)) {
            std::string tname = "";
            int ptr_depth = 0;
            TypeRef tref;
            SourceSpan end_sp = peek(-1).span;
            if (peek().kind == TOK_IDENT) {
                parseTypeSpec(tname, ptr_depth, &tref);
                end_sp = tref.span;
            } else {
                reportError(peek().span, "E109",
                            tr("ожидалось имя типа после оператора 'as'",
                               "expected type name after 'as'"),
                            tr("Укажите целевой тип приведения",
                               "Specify target type"));
            }
            SourceSpan sp = SourceSpan::merge(expr->span, end_sp);
            expr = std::make_unique<CastExprAST>(sp, tname, ptr_depth, std::move(expr), false, tref);
        } else if (match(TOK_DOT)) {
            if (peek().kind == TOK_IDENT) {
                GrassToken mem_tok = advance();
                std::string member = mem_tok.text;
                if (match(TOK_LPAREN)) {
                    std::vector<std::unique_ptr<ExprAST>> args;
                    if (!check(TOK_RPAREN) && !isAtEnd()) {
                        do {
                            args.push_back(parseExpression());
                        } while (match(TOK_COMMA));
                    }
                    SourceSpan end_sp = mem_tok.span;
                    if (match(TOK_RPAREN)) {
                        end_sp = peek(-1).span;
                    } else {
                        reportError(missingTokenSpanAfterPrev(), "E105",
                                    tr("ожидалась ')' после аргументов метода '" + member + "'",
                                       "expected ')' after method arguments"),
                                    tr("Закройте список аргументов символом ')'",
                                       "Close argument list with ')'"));
                    }
                    SourceSpan sp = SourceSpan::merge(expr->span, end_sp);
                    auto mem_node = std::make_unique<MemberAccessExprAST>(sp, std::move(expr), member, false);
                    mem_node->is_method_call = true;
                    mem_node->method_args = std::move(args);
                    expr = std::move(mem_node);
                } else {
                    SourceSpan sp = SourceSpan::merge(expr->span, mem_tok.span);
                    expr = std::make_unique<MemberAccessExprAST>(sp, std::move(expr), member, false);
                }
            } else {
                reportError(peek().span, "E103",
                            tr("ожидался идентификатор поля или метода после '.'",
                               "expected identifier after '.'"),
                            tr("Укажите имя члена структуры или класса",
                               "Provide member name"));
                break;
            }
        } else {
            break;
        }
    }
    return expr;
}

std::unique_ptr<ExprAST> GrassParser::parsePrimary() {
    if (peek().kind == TOK_NUMBER) {
        auto tok = advance();
        if (tok.text.find('.') == std::string::npos &&
            tok.text.find('e') == std::string::npos &&
            tok.text.find('E') == std::string::npos) {
            return std::make_unique<LiteralExprAST>(tok.span, (int64_t)tok.num_val);
        } else {
            return std::make_unique<LiteralExprAST>(tok.span, tok.num_val);
        }
    }
    if (peek().kind == TOK_STRING) {
        auto tok = advance();
        return std::make_unique<LiteralExprAST>(tok.span, tok.text);
    }
    if (checkIdent("true")) {
        auto tok = advance();
        return std::make_unique<LiteralExprAST>(tok.span, true);
    }
    if (checkIdent("false")) {
        auto tok = advance();
        return std::make_unique<LiteralExprAST>(tok.span, false);
    }
    if (checkIdent("nil")) {
        auto tok = advance();
        return std::make_unique<LiteralExprAST>(tok.span);
    }
    if (peek().kind == TOK_NULLPTR) {
        auto tok = advance();
        return std::make_unique<LiteralExprAST>(tok.span, nullptr);
    }
    if (match(TOK_SIZEOF)) {
        SourceSpan start_sp = peek(-1).span;
        if (!match(TOK_LPAREN)) {
            reportError(peek().span, "E105",
                        tr("ожидалась '(' после 'sizeof'",
                           "expected '(' after sizeof"),
                        tr("Возьмите операнд sizeof в круглые скобки '(' и ')'",
                           "Enclose sizeof operand in '(' and ')'"));
        }
        if (peek().kind == TOK_IDENT &&
            (isTypeName(peek().text) || ((peek().text == "ptr" || peek().text == "vec" || peek().text == "vector") && peek(1).kind == TOK_LT))) {
            std::string tname;
            int ptr_depth = 0;
            TypeRef tref;
            parseTypeSpec(tname, ptr_depth, &tref);
            SourceSpan end_sp = tref.span;
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после типа в sizeof",
                               "expected ')' after type in sizeof"),
                            tr("Закройте скобку ')'", "Close with ')'"));
            }
            return std::make_unique<SizeofExprAST>(SourceSpan::merge(start_sp, end_sp), tname, ptr_depth, nullptr, tref);
        } else {
            auto expr = parseExpression();
            SourceSpan end_sp = expr ? expr->span : start_sp;
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после выражения в sizeof",
                               "expected ')' after expression in sizeof"),
                            tr("Закройте скобку ')'", "Close with ')'"));
            }
            return std::make_unique<SizeofExprAST>(SourceSpan::merge(start_sp, end_sp), "", 0, std::move(expr));
        }
    }
    if (checkIdent("new")) {
        SourceSpan start_sp = advance().span;
        if (peek().kind != TOK_IDENT) {
            reportError(peek().span, "E109",
                        tr("ожидалось имя типа после 'new'",
                           "expected type name after 'new'"),
                        tr("Укажите имя класса или структуры после 'new'",
                           "Specify class or struct name after 'new'"));
            return nullptr;
        }
        GrassToken ttok = advance();
        std::string tname = ttok.text;
        SourceSpan end_sp = ttok.span;
        while (match(TOK_COLON_COLON)) {
            if (peek().kind == TOK_IDENT) {
                GrassToken part = advance();
                tname += "::" + part.text;
                end_sp = part.span;
            }
        }
        TypeRef tref(tname, 0, SourceSpan::merge(ttok.span, end_sp));
        std::vector<std::unique_ptr<ExprAST>> ctor_args;
        if (match(TOK_LPAREN)) {
            if (!check(TOK_RPAREN) && !isAtEnd()) {
                do {
                    ctor_args.push_back(parseExpression());
                } while (match(TOK_COMMA));
            }
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после аргументов конструктора 'new " + tname + "'",
                               "expected ')' after constructor arguments in 'new " + tname + "'"),
                            tr("Закройте список аргументов конструктора символом ')'",
                               "Close constructor arguments with ')'"));
            }
        }
        return std::make_unique<AllocExprAST>(SourceSpan::merge(start_sp, end_sp), tname, nullptr, std::move(ctor_args), true, tref);
    }
    if (checkIdent("alloc")) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        std::unique_ptr<ExprAST> sz = nullptr;
        if (match(TOK_LPAREN)) {
            sz = parseExpression();
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после аргумента alloc",
                               "expected ')' after alloc argument"),
                            tr("Закройте вызов alloc символом ')'",
                               "Close alloc call with ')'"));
            }
        }
        return std::make_unique<AllocExprAST>(SourceSpan::merge(start_sp, end_sp), "void", std::move(sz));
    }
    if (checkIdent("free")) {
        SourceSpan start_sp = advance().span;
        SourceSpan end_sp = start_sp;
        std::unique_ptr<ExprAST> tgt = nullptr;
        if (match(TOK_LPAREN)) {
            tgt = parseExpression();
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после аргумента free",
                               "expected ')' after free argument"),
                            tr("Закройте вызов free символом ')'",
                               "Close free call with ')'"));
            }
        }
        return std::make_unique<FreeExprAST>(SourceSpan::merge(start_sp, end_sp), std::move(tgt));
    }
    if (checkIdent("ptr") && peek(1).kind == TOK_LT) {
        SourceSpan start_sp = peek().span;
        std::string tname;
        int ptr_d = 0;
        TypeRef tref;
        if (parseTypeSpec(tname, ptr_d, &tref) && match(TOK_LPAREN)) {
            auto operand = parseExpression();
            SourceSpan end_sp = operand ? operand->span : tref.span;
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после аргумента приведения типа ptr<T>(...)",
                               "expected ')' after ptr<T>(...) cast"),
                            tr("Закройте скобку ')'", "Close with ')'"));
            }
            return std::make_unique<CastExprAST>(SourceSpan::merge(start_sp, end_sp), tname, ptr_d, std::move(operand), false, tref);
        }
    }
    if (peek().kind == TOK_IDENT) {
        auto tok = advance();
        SourceSpan start_sp = tok.span;
        SourceSpan end_sp = tok.span;
        std::string full_name = tok.text;
        while (match(TOK_COLON_COLON)) {
            if (peek().kind == TOK_IDENT) {
                GrassToken part = advance();
                full_name += "::" + part.text;
                end_sp = part.span;
            } else {
                reportError(peek().span, "E103",
                            tr("ожидался идентификатор после '::'",
                               "expected identifier after '::'"),
                            tr("Укажите имя символа", "Provide identifier"));
                break;
            }
        }
        if (match(TOK_LPAREN)) {
            std::vector<std::unique_ptr<ExprAST>> args;
            if (!check(TOK_RPAREN) && !isAtEnd()) {
                do {
                    args.push_back(parseExpression());
                } while (match(TOK_COMMA));
            }
            if (match(TOK_RPAREN)) {
                end_sp = peek(-1).span;
            } else {
                reportError(missingTokenSpanAfterPrev(), "E105",
                            tr("ожидалась ')' после аргументов вызова '" + full_name + "'",
                               "expected ')' after function arguments in call to '" + full_name + "'"),
                            tr("Закройте список аргументов символом ')'",
                               "Close call with ')'"));
            }
            return std::make_unique<CallExprAST>(SourceSpan::merge(start_sp, end_sp), full_name, std::move(args));
        }
        return std::make_unique<VariableExprAST>(SourceSpan::merge(start_sp, end_sp), full_name);
    }
    if (match(TOK_LBRACKET)) {
        SourceSpan start_sp = peek(-1).span;
        SourceSpan end_sp = start_sp;
        std::vector<std::unique_ptr<ExprAST>> elements;
        if (!check(TOK_RBRACKET) && !isAtEnd()) {
            do {
                elements.push_back(parseExpression());
            } while (match(TOK_COMMA));
        }
        if (match(TOK_RBRACKET)) {
            end_sp = peek(-1).span;
        } else {
            reportError(missingTokenSpanAfterPrev(), "E107",
                        tr("ожидалась закрывающая ']' в литерале массива",
                           "expected ']' at end of array literal"),
                        tr("Закройте массив символом ']'", "Close array with ']'"));
        }
        return std::make_unique<ArrayLiteralExprAST>(SourceSpan::merge(start_sp, end_sp), std::move(elements));
    }
    if (match(TOK_LPAREN)) {
        SourceSpan start_sp = peek(-1).span;
        auto expr = parseExpression();
        if (match(TOK_RPAREN)) {
            if (expr) expr->span = SourceSpan::merge(start_sp, peek(-1).span);
        } else {
            reportError(missingTokenSpanAfterPrev(), "E105",
                        tr("ожидалась закрывающая ')' после выражения",
                           "expected ')' after expression"),
                        tr("Закройте выражение скобкой ')'", "Close parentheses with ')'"));
        }
        return expr;
    }

    if (peek().kind == TOK_UNKNOWN) {
        reportError(peek().span, "E001",
                    tr("неизвестный символ '" + peek().text + "'",
                       "unexpected character '" + peek().text + "'"),
                    tr("Удалите недопустимый символ", "Remove invalid character"));
        advance();
        return nullptr;
    }

    if (peek().kind == TOK_EOF) {
        reportError(peek().span, "E102",
                    tr("непредвиденный конец файла: ожидалось выражение",
                       "unexpected end of file: expected expression"),
                    tr("Завершите выражение перед концом файла", "Expected expression"));
        return nullptr;
    }

    reportError(peek().span, "E108",
                tr("непредвиденный токен '" + peek().text + "' в выражении",
                   "unexpected token '" + peek().text + "' in expression"),
                tr("Ожидалось выражение", "Expected expression"));
    // Do not swallow statement/block delimiters so enclosing rules can recover cleanly
    if (peek().kind != TOK_SEMI && peek().kind != TOK_RPAREN &&
        peek().kind != TOK_RBRACE && peek().kind != TOK_RBRACKET &&
        peek().kind != TOK_COMMA) {
        advance();
    }
    return nullptr;
}
