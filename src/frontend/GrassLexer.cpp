#include "frontend/GrassSyntax.h"
#include "baremetal/GrassKeyboard.h"
#include <iostream>
#include <cstring>
#include <cctype>

using namespace std;

// ============================================================================
// РЕАЛИЗАЦИЯ ЛЕКСЕРА С ТОЧНЫМИ UTF-8 КООРДИНАТАМИ SourceSpan
// ============================================================================
bool Lexer::isIdentStart(unsigned char c) {
    return isalpha(c) || c == '_' || c >= 128;
}

bool Lexer::isIdentCont(unsigned char c) {
    return isalnum(c) || c == '_' || c >= 128;
}

Lexer::Lexer(const string& source, const string& fname, SourceManager* sm,
             DiagnosticEngine* diag, bool lang_ru)
    : src(source),
      filename(fname),
      sm_(sm ? sm : &SourceManager::global()),
      diag_(diag),
      lang_ru_(lang_ru) {
    file_id_ = sm_->addFile(fname, source);
}

void Lexer::advanceTo(size_t target_pos) {
    if (target_pos > src.size()) target_pos = src.size();
    while (pos < target_pos) {
        unsigned char uc = static_cast<unsigned char>(src[pos]);
        pos++;
        if (uc == '\n') {
            line++;
            col = 1;
            line_start_pos = pos;
        } else if (uc != '\r' && (uc & 0xC0) != 0x80) {
            col++;
        }
    }
}

void Lexer::reportLexError(const std::string& code, const SourceSpan& sp,
                           const std::string& msg_ru, const std::string& msg_en,
                           const std::string& hint_ru, const std::string& hint_en) {
    std::string msg = lang_ru_ ? msg_ru : msg_en;
    std::string hint = lang_ru_ ? hint_ru : hint_en;
    Diagnostic d(DiagnosticSeverity::Error, DiagnosticStage::Lexer, code, sp, msg, hint, sm_);
    diagnostics_.push_back(d);
    if (diag_) {
        diag_->report(d);
    }
}

vector<GrassToken> Lexer::tokenize() {
    vector<GrassToken> tokens;
    diagnostics_.clear();
    pos = 0;
    line = 1;
    col = 1;
    line_start_pos = 0;
    at_line_start = true;

    if (src.size() >= 3 &&
        (unsigned char)src[0] == 0xEF &&
        (unsigned char)src[1] == 0xBB &&
        (unsigned char)src[2] == 0xBF) {
        pos = 3;
        line_start_pos = 3;
    }

    auto make_span = [&](uint32_t s_line, uint32_t s_col, uint32_t s_off) -> SourceSpan {
        uint32_t end_col = (line == s_line) ? col : col;
        uint32_t blen = (pos >= s_off) ? static_cast<uint32_t>(pos - s_off) : 0;
        return SourceSpan(file_id_, s_line, s_col, end_col, s_off, blen, line);
    };

    while (pos < src.size()) {
        char c = src[pos];

        if (c == '\r') {
            advanceTo(pos + 1);
            continue;
        }
        if (c == '\n') {
            advanceTo(pos + 1);
            at_line_start = true;
            continue;
        }
        if (c == ' ' || c == '\t') {
            advanceTo(pos + 1);
            continue;
        }

        uint32_t tok_line = line;
        uint32_t tok_col = col;
        uint32_t tok_off = static_cast<uint32_t>(pos);

        // Многострочный комментарий /* ... */
        if (c == '/' && pos + 1 < src.size() && src[pos + 1] == '*') {
            advanceTo(pos + 2);
            bool closed = false;
            while (pos + 1 < src.size()) {
                if (src[pos] == '*' && src[pos + 1] == '/') {
                    advanceTo(pos + 2);
                    closed = true;
                    break;
                }
                advanceTo(pos + 1);
            }
            if (!closed) {
                if (pos < src.size()) advanceTo(src.size());
                SourceSpan sp(file_id_, tok_line, tok_col, tok_col + 2, tok_off, 2, tok_line);
                reportLexError("E003", sp,
                               "незакрытый многострочный комментарий '/* ... */'",
                               "unterminated block comment '/* ... */'",
                               "Добавьте закрывающий маркер '*/'",
                               "Add closing '*/' marker");
            }
            continue;
        }

        // Однострочный комментарий // (игнорируем, если перед ними двоеточие, как в http:// и https://)
        if (c == '/' && pos + 1 < src.size() && src[pos + 1] == '/' && !(pos > 0 && src[pos - 1] == ':')) {
            size_t end_p = pos;
            while (end_p < src.size() && src[end_p] != '\n') end_p++;
            advanceTo(end_p);
            continue;
        }

        // Директивы #include
        if (c == '#' && pos + 7 < src.size() && src.compare(pos, 8, "#include") == 0) {
            advanceTo(pos + 8);
            tokens.emplace_back(TOK_IDENT, "include", 0.0, make_span(tok_line, tok_col, tok_off));
            continue;
        }

        // Директива @strict
        if (c == '@' && pos + 7 <= src.size() && src.compare(pos, 7, "@strict") == 0 &&
            (pos + 7 == src.size() || !isIdentCont((unsigned char)src[pos + 7]))) {
            size_t end_p = pos + 7;
            while (end_p < src.size() && src[end_p] != '\n') end_p++;
            advanceTo(end_p);
            tokens.emplace_back(TOK_IDENT, "@strict", 0.0,
                                SourceSpan(file_id_, tok_line, tok_col, tok_col + 7, tok_off, 7, tok_line));
            continue;
        }

        // Hex-цвета (#00ffcc)
        if (c == '#' && pos + 1 < src.size() && isalnum((unsigned char)src[pos + 1])) {
            size_t start = pos;
            size_t end_p = pos + 1;
            while (end_p < src.size() && isalnum((unsigned char)src[end_p])) end_p++;
            advanceTo(end_p);
            tokens.emplace_back(TOK_STRING, src.substr(start, end_p - start), 0.0, make_span(tok_line, tok_col, tok_off));
            at_line_start = false;
            continue;
        }

        // Библиотека !Name! или строка !!текст!!
        if (c == '!') {
            if (pos + 1 < src.size() && src[pos + 1] == '!') {
                advanceTo(pos + 2);
                string s;
                bool closed = false;
                while (pos + 1 < src.size()) {
                    if (src[pos] == '!' && src[pos + 1] == '!') {
                        advanceTo(pos + 2);
                        closed = true;
                        break;
                    }
                    s += src[pos];
                    advanceTo(pos + 1);
                }
                if (!closed) {
                    if (pos < src.size()) {
                        s += src[pos];
                        advanceTo(src.size());
                    }
                    SourceSpan sp(file_id_, tok_line, tok_col, tok_col + 2, tok_off, 2, tok_line);
                    reportLexError("E002", sp,
                                   "незакрытый строковый литерал '!!...!!'",
                                   "unterminated raw string literal '!!...!!'",
                                   "Добавьте закрывающие '!!'",
                                   "Add closing '!!'");
                }
                tokens.emplace_back(TOK_STRING, s, 0.0, make_span(tok_line, tok_col, tok_off));
                at_line_start = false;
                continue;
            }
            if (pos + 1 < src.size() && src[pos + 1] != '=') {
                size_t end_excl = src.find('!', pos + 1);
                size_t end_line_pos = src.find('\n', pos);
                if (end_excl != string::npos && (end_line_pos == string::npos || end_excl < end_line_pos)) {
                    string lib = src.substr(pos, end_excl - pos + 1);
                    if (lib.find(' ') == string::npos && lib.find('(') == string::npos) {
                        advanceTo(end_excl + 1);
                        tokens.emplace_back(TOK_LIB, lib, 0.0, make_span(tok_line, tok_col, tok_off));
                        at_line_start = false;
                        continue;
                    }
                }
            }
        }

        at_line_start = false;

        // Строковые литералы "..." или '...'
        if (c == '"' || c == '\'') {
            char quote = c;
            advanceTo(pos + 1);
            string s;
            bool closed = false;
            while (pos < src.size()) {
                if (src[pos] == quote) {
                    advanceTo(pos + 1);
                    closed = true;
                    break;
                }
                if (src[pos] == '\\' && pos + 1 < src.size()) {
                    advanceTo(pos + 1);
                    if (src[pos] == 'n') s += '\n';
                    else if (src[pos] == 't') s += '\t';
                    else if (src[pos] == 'r') s += '\r';
                    else s += src[pos];
                    advanceTo(pos + 1);
                } else if (src[pos] == '/' && pos + 1 < src.size() && src[pos + 1] == 'n' &&
                           (pos + 2 >= src.size() || !isalpha((unsigned char)src[pos + 2]))) {
                    s += '\n';
                    advanceTo(pos + 2);
                } else {
                    s += src[pos];
                    advanceTo(pos + 1);
                }
            }
            SourceSpan sp = make_span(tok_line, tok_col, tok_off);
            if (!closed) {
                SourceSpan err_sp(file_id_, tok_line, tok_col, tok_col + 1, tok_off, 1, tok_line);
                reportLexError("E002", err_sp,
                               std::string("незакрытый строковый литерал (ожидалась кавычка ") + quote + ")",
                               std::string("unterminated string literal (expected closing ") + quote + ")",
                               std::string("Закройте строку символом ") + quote,
                               std::string("Add closing ") + quote);
            }
            tokens.emplace_back(TOK_STRING, s, 0.0, sp);
            continue;
        }

        // 0x... (шестнадцатеричные числа)
        if (c == '0' && pos + 1 < src.size() && (src[pos + 1] == 'x' || src[pos + 1] == 'X')) {
            size_t start = pos;
            size_t end_p = pos + 2;
            while (end_p < src.size() && isxdigit((unsigned char)src[end_p])) end_p++;
            string hex_str = src.substr(start, end_p - start);
            advanceTo(end_p);
            SourceSpan sp = make_span(tok_line, tok_col, tok_off);
            if (end_p == start + 2) {
                reportLexError("E004", sp,
                               "некорректный шестнадцатеричный литерал '" + hex_str + "'",
                               "invalid hexadecimal literal '" + hex_str + "'",
                               "Добавьте хотя бы одну шестнадцатеричную цифру (0-9, a-f)",
                               "Add at least one hex digit (0-9, a-f)");
            }
            double val = 0.0;
            try { if (end_p > start + 2) val = (double)std::stoull(hex_str, nullptr, 16); } catch (...) {}
            tokens.emplace_back(TOK_NUMBER, hex_str, val, sp);
            continue;
        }

        // 0b... (двоичные числа)
        if (c == '0' && pos + 1 < src.size() && (src[pos + 1] == 'b' || src[pos + 1] == 'B')) {
            size_t start = pos;
            size_t end_p = pos + 2;
            while (end_p < src.size() && (src[end_p] == '0' || src[end_p] == '1')) end_p++;
            string bin_str = src.substr(start, end_p - start);
            advanceTo(end_p);
            SourceSpan sp = make_span(tok_line, tok_col, tok_off);
            if (end_p == start + 2) {
                reportLexError("E004", sp,
                               "некорректный двоичный литерал '" + bin_str + "'",
                               "invalid binary literal '" + bin_str + "'",
                               "Добавьте хотя бы одну двоичную цифру (0 или 1)",
                               "Add at least one binary digit (0 or 1)");
            }
            double val = 0.0;
            try { if (end_p > start + 2) val = (double)std::stoull(bin_str.substr(2), nullptr, 2); } catch (...) {}
            tokens.emplace_back(TOK_NUMBER, bin_str, val, sp);
            continue;
        }

        // Числа и IPv4 адреса (например 127.0.0.1)
        if (isdigit((unsigned char)c)) {
            size_t start = pos;
            size_t end_p = pos;
            int dot_count = 0;
            while (end_p < src.size() && (isdigit((unsigned char)src[end_p]) || src[end_p] == '.')) {
                if (src[end_p] == '.') dot_count++;
                end_p++;
            }
            string num_str = src.substr(start, end_p - start);
            advanceTo(end_p);
            SourceSpan sp = make_span(tok_line, tok_col, tok_off);
            if (dot_count > 1) {
                tokens.emplace_back(TOK_STRING, num_str, 0.0, sp);
            } else {
                double val = 0.0;
                try { val = stod(num_str); } catch (...) {}
                tokens.emplace_back(TOK_NUMBER, num_str, val, sp);
            }
            continue;
        }

        // Дефисные UI-директивы (docs/interface.md)
        static const char* const kHyphenKeywords[] = {
            "header-buttons-offset", "header-buttons-pos", "header-text-color",
            "header-title-align", "auto-size-display", "border-radius-app",
            "placeholder-color", "inner-highlight", "glass-material", "glass-preset",
            "glass-luminosity", "luminosity-opacity", "glass-noise", "noise-scale",
            "glass-refraction", "refraction-strength", "edge-thickness", "bevel-width",
            "chromatic-aberration", "glass-dispersion", "glass-specular", "specular-intensity",
            "glass-flute", "flute-frequency", "flute-amplitude", "flute-angle",
            "thaw-radius", "crt-curvature", "hex-scale", "parallax-depth",
            "header-buttons", "corner-radius", "border-color", "border-width",
            "tint-opacity", "glass-style", "blur-radius", "tint-color",
            "header-height", "header-color", "window-border", "border-radius",
            "active-color", "blur-vibrancy", "backdrop-blur", "blur-passes",
            "blur-noise", "blur-tint", "hover-color", "hover-tilt", "button-color",
            "click-switch", "click-synth", "click-sound", "hover-synth", "hover-sound",
            "header-align", "clock-format", "scroll-box", "font-weight", "time-format",
            "header-bar", "center-all", "center-x", "center-y", "center-xy", "font-file", "font-family", "font-style", "text-color",
            "fill-color", "font-size", "window-ob", "align-all",
            "on-change", "bar-color", "tab-color", "rotate-x", "rotate-y", "rotate-z",
            "bg-color", "add-item", "click-ob", "on-click", "on-timer",
            "size-top", "z-index"
        };
        bool matched_hk = false;
        for (const char* kw : kHyphenKeywords) {
            size_t klen = strlen(kw);
            if (pos + klen <= src.size() && src.compare(pos, klen, kw) == 0) {
                if (pos + klen == src.size() || (!isalnum((unsigned char)src[pos + klen]) && src[pos + klen] != '_' && src[pos + klen] != '-')) {
                    advanceTo(pos + klen);
                    tokens.emplace_back(TOK_IDENT, kw, 0.0, make_span(tok_line, tok_col, tok_off));
                    matched_hk = true;
                    break;
                }
            }
        }
        if (matched_hk) continue;

        // Идентификаторы
        if (isIdentStart((unsigned char)c)) {
            size_t start = pos;
            size_t end_p = pos;
            while (end_p < src.size() && isIdentCont((unsigned char)src[end_p])) {
                end_p++;
            }
            string ident = src.substr(start, end_p - start);
            advanceTo(end_p);
            SourceSpan sp = make_span(tok_line, tok_col, tok_off);
            if (ident == "namespace") {
                tokens.emplace_back(TOK_NAMESPACE, ident, 0.0, sp);
            } else if (ident == "using") {
                tokens.emplace_back(TOK_USING, ident, 0.0, sp);
            } else if (ident == "as") {
                tokens.emplace_back(TOK_AS, ident, 0.0, sp);
            } else if (ident == "sizeof") {
                tokens.emplace_back(TOK_SIZEOF, ident, 0.0, sp);
            } else if (ident == "nullptr" || ident == "null") {
                tokens.emplace_back(TOK_NULLPTR, ident, 0.0, sp);
            } else {
                tokens.emplace_back(TOK_IDENT, ident, 0.0, sp);
            }
            continue;
        }

        // Двухсимвольные операторы C++
        if (pos + 1 < src.size()) {
            string two = src.substr(pos, 2);
            GrassTokenKind two_kind = TOK_EOF;
            if (two == "::") two_kind = TOK_COLON_COLON;
            else if (two == "->") two_kind = TOK_ARROW;
            else if (two == "==") two_kind = TOK_EQ;
            else if (two == "!=") two_kind = TOK_NEQ;
            else if (two == "<=") two_kind = TOK_LTE;
            else if (two == ">=") two_kind = TOK_GTE;
            else if (two == "&&") two_kind = TOK_AND;
            else if (two == "||") two_kind = TOK_OR;
            else if (two == "++") two_kind = TOK_INC;
            else if (two == "--") two_kind = TOK_DEC;
            else if (two == "+=") two_kind = TOK_PLUS_ASSIGN;
            else if (two == "-=") two_kind = TOK_MINUS_ASSIGN;
            else if (two == "*=") two_kind = TOK_MUL_ASSIGN;
            else if (two == "/=") two_kind = TOK_DIV_ASSIGN;
            else if (two == "<<") two_kind = TOK_SHL;
            else if (two == ">>") two_kind = TOK_SHR;

            if (two_kind != TOK_EOF) {
                advanceTo(pos + 2);
                tokens.emplace_back(two_kind, two, 0.0, make_span(tok_line, tok_col, tok_off));
                continue;
            }
        }

        // Односимвольные операторы и скобки
        size_t next_pos = pos + 1;
        while (next_pos < src.size() && (static_cast<unsigned char>(src[next_pos]) & 0xC0) == 0x80) {
            next_pos++;
        }
        std::string ch_str = src.substr(pos, next_pos - pos);
        advanceTo(next_pos);
        SourceSpan sp = make_span(tok_line, tok_col, tok_off);

        switch (c) {
            case '{': tokens.emplace_back(TOK_LBRACE, "{", 0.0, sp); at_line_start = true; break;
            case '}': tokens.emplace_back(TOK_RBRACE, "}", 0.0, sp); at_line_start = true; break;
            case '(': tokens.emplace_back(TOK_LPAREN, "(", 0.0, sp); break;
            case ')': tokens.emplace_back(TOK_RPAREN, ")", 0.0, sp); break;
            case '[': tokens.emplace_back(TOK_LBRACKET, "[", 0.0, sp); break;
            case ']': tokens.emplace_back(TOK_RBRACKET, "]", 0.0, sp); break;
            case ',': tokens.emplace_back(TOK_COMMA, ",", 0.0, sp); break;
            case ';': tokens.emplace_back(TOK_SEMI, ";", 0.0, sp); break;
            case ':': tokens.emplace_back(TOK_COLON, ":", 0.0, sp); break;
            case '=': tokens.emplace_back(TOK_ASSIGN, "=", 0.0, sp); break;
            case '+': tokens.emplace_back(TOK_PLUS, "+", 0.0, sp); break;
            case '-': tokens.emplace_back(TOK_MINUS, "-", 0.0, sp); break;
            case '*': tokens.emplace_back(TOK_STAR, "*", 0.0, sp); break;
            case '/': tokens.emplace_back(TOK_SLASH, "/", 0.0, sp); break;
            case '%': tokens.emplace_back(TOK_MOD, "%", 0.0, sp); break;
            case '!': tokens.emplace_back(TOK_NOT, "!", 0.0, sp); break;
            case '<': tokens.emplace_back(TOK_LT, "<", 0.0, sp); break;
            case '>': tokens.emplace_back(TOK_GT, ">", 0.0, sp); break;
            case '.':
                if (pos + 1 < src.size() && src[pos] == '.' && src[pos + 1] == '.') {
                    advanceTo(pos + 2);
                    tokens.emplace_back(TOK_ELLIPSIS, "...", 0.0, make_span(tok_line, tok_col, tok_off));
                } else {
                    tokens.emplace_back(TOK_DOT, ".", 0.0, sp);
                }
                break;
            case '&': tokens.emplace_back(TOK_AMP, "&", 0.0, sp); break;
            case '|': tokens.emplace_back(TOK_PIPE, "|", 0.0, sp); break;
            case '^': tokens.emplace_back(TOK_CARET, "^", 0.0, sp); break;
            case '~': tokens.emplace_back(TOK_TILDE, "~", 0.0, sp); break;
            default:
                tokens.emplace_back(TOK_UNKNOWN, ch_str, 0.0, sp);
                break;
        }
    }

    SourceSpan eof_sp(file_id_, line, col, col, static_cast<uint32_t>(pos), 0, line);
    tokens.emplace_back(TOK_EOF, "", 0.0, eof_sp);
    return tokens;
}
